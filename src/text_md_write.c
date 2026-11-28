#include <stdio.h>
#include <string.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"

/*
 * Markdown writer (CommonMark + GFM tables).
 *
 * Flow blocks map to headings, paragraphs, lists (indented by level), GFM
 * tables, fenced code, block quotes, images and rules. Metadata is preserved in
 * a deterministic YAML front matter block. Inline formatting uses **bold**,
 * *italic*, ~~strike~~, `code`, [links](href); underline/sub/sup use inline
 * HTML because CommonMark has no native syntax for them.
 */

#define QW_MD_WRITE_MAX_LEVEL 12u

/* -------------------------------------------------------------- output --- */

static int qw_md_puts(QwSink *sink, const char *text) {
    return qw_sink_write_all(sink, text, strlen(text));
}

static int qw_md_escape(QwSink *sink, const char *text) {
    const char *cursor;
    if (text == NULL) {
        return QW_STATUS_OK;
    }
    for (cursor = text; *cursor != '\0'; cursor++) {
        char c = *cursor;
        if (c == '\\' || c == '*' || c == '_' || c == '`' || c == '[' ||
            c == ']' || c == '<' || c == '>' || c == '&' || c == '#' ||
            c == '|' || c == '~') {
            if (qw_sink_write_all(sink, "\\", 1) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_sink_write_all(sink, cursor, 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_md_escape_yaml(QwSink *sink, const char *text) {
    if (qw_sink_write_all(sink, "\"", 1) != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    while (text != NULL && *text != '\0') {
        if (*text == '"' || *text == '\\') {
            if (qw_sink_write_all(sink, "\\", 1) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_sink_write_all(sink, text, 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        text++;
    }
    return qw_sink_write_all(sink, "\"\n", 2);
}

/* --------------------------------------------------------------- inline -- */

static int qw_md_run(QwSink *sink, const QwRun *run) {
    uint32_t flags = run->style.flags;
    int has_href = run->href != NULL && run->href[0] != '\0';
    if (has_href) {
        if (qw_md_puts(sink, "[") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_BOLD) {
        if (qw_md_puts(sink, "**") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_ITALIC) {
        if (qw_md_puts(sink, "*") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_STRIKETHROUGH) {
        if (qw_md_puts(sink, "~~") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_CODE) {
        if (qw_md_puts(sink, "`") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_UNDERLINE) {
        if (qw_md_puts(sink, "<u>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_SUBSCRIPT) {
        if (qw_md_puts(sink, "<sub>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_SUPERSCRIPT) {
        if (qw_md_puts(sink, "<sup>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_CODE) {
        const char *text = run->text != NULL ? run->text : "";
        if (strchr(text, '`') != NULL) {
            if (qw_sink_write_all(sink, text, strlen(text)) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        } else if (qw_sink_write_all(sink, text, strlen(text)) !=
                   QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    } else if (qw_md_escape(sink, run->text) != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    if (flags & QW_STYLE_SUPERSCRIPT) {
        if (qw_md_puts(sink, "</sup>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_SUBSCRIPT) {
        if (qw_md_puts(sink, "</sub>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_UNDERLINE) {
        if (qw_md_puts(sink, "</u>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_CODE) {
        if (qw_md_puts(sink, "`") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_STRIKETHROUGH) {
        if (qw_md_puts(sink, "~~") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_ITALIC) {
        if (qw_md_puts(sink, "*") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_BOLD) {
        if (qw_md_puts(sink, "**") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (has_href) {
        if (qw_md_puts(sink, "](") != QW_STATUS_OK ||
            qw_md_escape(sink, run->href) != QW_STATUS_OK ||
            qw_md_puts(sink, ")") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_md_runs(QwSink *sink, const QwRun *runs, size_t count) {
    size_t i;
    for (i = 0; i < count; i++) {
        if (qw_md_run(sink, &runs[i]) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

/* Plain text for tables and captions (formatting is dropped). */
static int qw_md_plain_runs(QwSink *sink, const QwRun *runs, size_t count) {
    size_t i;
    for (i = 0; i < count; i++) {
        const char *text = runs[i].text != NULL ? runs[i].text : "";
        while (*text != '\0') {
            if (*text == '|') {
                if (qw_sink_write_all(sink, "\\|", 2) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            } else if (*text == '\n') {
                if (qw_sink_write_all(sink, "<br>", 4) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            } else if (*text == '\\' || *text == '`' || *text == '*' ||
                       *text == '_' || *text == '[' || *text == ']') {
                if (qw_sink_write_all(sink, "\\", 1) != QW_STATUS_OK ||
                    qw_sink_write_all(sink, text, 1) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            } else if (qw_sink_write_all(sink, text, 1) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
            text++;
        }
    }
    return QW_STATUS_OK;
}

/* --------------------------------------------------------------- blocks -- */

static int qw_md_list(QwSink *sink, const QwBlock *block) {
    size_t level = block->list.level > 0 ? block->list.level : 1;
    size_t indent = (level - 1u) * 2u;
    size_t i;
    for (i = 0; i < indent; i++) {
        if (qw_sink_write_all(sink, " ", 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (block->list.kind == QW_LIST_ORDERED) {
        char marker[32];
        snprintf(marker, sizeof(marker), "%lu. ",
                 (unsigned long)(block->list.ordinal > 0 ? block->list.ordinal
                                                         : 1));
        if (qw_md_puts(sink, marker) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    } else if (qw_md_puts(sink, "- ") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    return qw_md_runs(sink, block->runs, block->run_count);
}

static int qw_md_table_row(QwSink *sink, const QwBlock *block, size_t row) {
    size_t column;
    if (qw_md_puts(sink, "|") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    for (column = 0; column < block->table.column_count; column++) {
        size_t cell_index;
        const QwCell *cell = NULL;
        for (cell_index = 0; cell_index < block->table.cell_count;
             cell_index++) {
            if (block->table.cells[cell_index].row == row &&
                block->table.cells[cell_index].column == column) {
                cell = &block->table.cells[cell_index];
                break;
            }
        }
        if (qw_sink_write_all(sink, " ", 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        if (cell != NULL) {
            if (cell->run_count > 0) {
                if (qw_md_plain_runs(sink, cell->runs, cell->run_count) !=
                    QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            } else if (qw_md_escape(sink, cell->text) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_md_puts(sink, " |") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return qw_md_puts(sink, "\n");
}

static int qw_md_table(QwSink *sink, const QwBlock *block) {
    size_t column;
    size_t row;
    if (block->table.column_count == 0) {
        return QW_STATUS_OK;
    }
    if (block->table.has_header && block->table.row_count > 0) {
        if (qw_md_table_row(sink, block, 0) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    } else {
        if (qw_md_puts(sink, "|") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        for (column = 0; column < block->table.column_count; column++) {
            if (qw_md_puts(sink, "  |") != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_md_puts(sink, "\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (qw_md_puts(sink, "|") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    for (column = 0; column < block->table.column_count; column++) {
        if (qw_md_puts(sink, " --- |") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (qw_md_puts(sink, "\n") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    for (row = block->table.has_header ? 1u : 0u;
         row < block->table.row_count; row++) {
        if (qw_md_table_row(sink, block, row) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static size_t qw_md_backtick_run(const char *text) {
    size_t longest = 0;
    size_t current = 0;
    while (text != NULL && *text != '\0') {
        if (*text == '`') {
            current++;
            if (current > longest) {
                longest = current;
            }
        } else {
            current = 0;
        }
        text++;
    }
    return longest;
}

static int qw_md_code(QwSink *sink, const QwBlock *block) {
    size_t longest = 0;
    size_t i;
    size_t fence;
    for (i = 0; i < block->run_count; i++) {
        size_t run = qw_md_backtick_run(block->runs[i].text);
        if (run > longest) {
            longest = run;
        }
    }
    fence = longest + 1u;
    if (fence < 3u) {
        fence = 3u;
    }
    for (i = 0; i < fence; i++) {
        if (qw_sink_write_all(sink, "`", 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (block->language != NULL && block->language[0] != '\0') {
        if (qw_sink_write_all(sink, block->language,
                              strlen(block->language)) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (qw_md_puts(sink, "\n") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    for (i = 0; i < block->run_count; i++) {
        const char *text = block->runs[i].text != NULL ? block->runs[i].text
                                                       : "";
        if (qw_sink_write_all(sink, text, strlen(text)) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (block->run_count == 0 ||
        (block->runs[block->run_count - 1u].text != NULL &&
         block->runs[block->run_count - 1u].text[0] != '\0' &&
         block->runs[block->run_count - 1u]
                 .text[strlen(block->runs[block->run_count - 1u].text) - 1u] !=
             '\n')) {
        if (qw_md_puts(sink, "\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    for (i = 0; i < fence; i++) {
        if (qw_sink_write_all(sink, "`", 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return qw_md_puts(sink, "\n");
}

static int qw_md_quote(QwSink *sink, const QwBlock *block) {
    QwBuffer buffer;
    QwSink temp;
    size_t i;
    int at_line_start = 1;
    qw_buffer_init(&buffer);
    if (qw_sink_memory(&buffer, &temp) != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_IO;
    }
    if (qw_md_runs(&temp, block->runs, block->run_count) != QW_STATUS_OK ||
        qw_sink_close(&temp) != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_IO;
    }
    if (qw_md_puts(sink, "> ") != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_IO;
    }
    for (i = 0; i < buffer.size; i++) {
        if (buffer.data[i] == '\n') {
            if (qw_md_puts(sink, "\n> ") != QW_STATUS_OK) {
                qw_buffer_free(&buffer);
                return QW_STATUS_ERR_IO;
            }
            at_line_start = 1;
        } else {
            if (qw_sink_write_all(sink, &buffer.data[i], 1) != QW_STATUS_OK) {
                qw_buffer_free(&buffer);
                return QW_STATUS_ERR_IO;
            }
            at_line_start = 0;
        }
    }
    (void)at_line_start;
    qw_buffer_free(&buffer);
    return qw_md_puts(sink, "\n");
}

/* --------------------------------------------------------------- run ----- */

int qw_markdown_write(const QwProvider *provider, const QwDocument *document,
                      const QwWriteOptions *options, QwSink *sink,
                      QwReport *report) {
    const QwFlowView *flow = qw_document_flow(document);
    const QwMetadata *metadata = qw_document_metadata(document);
    size_t section_index;
    int in_list = 0;
    (void)provider;
    (void)options;
    (void)report;
    if (flow == NULL) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (metadata != NULL &&
        ((metadata->title != NULL && metadata->title[0] != '\0') ||
         (metadata->author != NULL && metadata->author[0] != '\0') ||
         (metadata->language != NULL && metadata->language[0] != '\0'))) {
        if (qw_md_puts(sink, "---\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        if (metadata->title != NULL && metadata->title[0] != '\0') {
            if (qw_md_puts(sink, "title: ") != QW_STATUS_OK ||
                qw_md_escape_yaml(sink, metadata->title) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (metadata->author != NULL && metadata->author[0] != '\0') {
            if (qw_md_puts(sink, "author: ") != QW_STATUS_OK ||
                qw_md_escape_yaml(sink, metadata->author) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (metadata->language != NULL && metadata->language[0] != '\0') {
            if (qw_md_puts(sink, "language: ") != QW_STATUS_OK ||
                qw_md_escape_yaml(sink, metadata->language) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_md_puts(sink, "---\n\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    for (section_index = 0; section_index < flow->section_count;
         section_index++) {
        const QwSection *section = &flow->sections[section_index];
        size_t block_index;
        for (block_index = 0; block_index < section->block_count;
             block_index++) {
            const QwBlock *block = &section->blocks[block_index];
            if (block->kind != QW_BLOCK_LIST && in_list) {
                if (qw_md_puts(sink, "\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                in_list = 0;
            }
            switch (block->kind) {
            case QW_BLOCK_HEADING: {
                int level = block->heading_level;
                int i;
                if (level < 1) {
                    level = 1;
                }
                if (level > 6) {
                    level = 6;
                }
                for (i = 0; i < level; i++) {
                    if (qw_sink_write_all(sink, "#", 1) != QW_STATUS_OK) {
                        return QW_STATUS_ERR_IO;
                    }
                }
                if (qw_sink_write_all(sink, " ", 1) != QW_STATUS_OK ||
                    qw_md_runs(sink, block->runs, block->run_count) !=
                        QW_STATUS_OK ||
                    qw_md_puts(sink, "\n\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            }
            case QW_BLOCK_PARAGRAPH:
                if (qw_md_runs(sink, block->runs, block->run_count) !=
                        QW_STATUS_OK ||
                    qw_md_puts(sink, "\n\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_LIST:
                if (qw_md_list(sink, block) != QW_STATUS_OK ||
                    qw_md_puts(sink, "\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                in_list = 1;
                break;
            case QW_BLOCK_TABLE:
                if (qw_md_table(sink, block) != QW_STATUS_OK ||
                    qw_md_puts(sink, "\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_CODE:
                if (qw_md_code(sink, block) != QW_STATUS_OK ||
                    qw_md_puts(sink, "\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_QUOTE:
                if (qw_md_quote(sink, block) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_FOOTNOTE:
                if (qw_md_quote(sink, block) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_FIGURE:
                if (qw_md_puts(sink, "![") != QW_STATUS_OK ||
                    qw_md_escape(sink, block->figure.image.alt) !=
                        QW_STATUS_OK ||
                    qw_md_puts(sink, "](") != QW_STATUS_OK ||
                    qw_md_escape(sink, block->figure.image.href) !=
                        QW_STATUS_OK ||
                    qw_md_puts(sink, ")") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                if (block->figure.caption != NULL) {
                    if (qw_md_puts(sink, "\n\n*") != QW_STATUS_OK ||
                        qw_md_escape(sink, block->figure.caption) !=
                            QW_STATUS_OK ||
                        qw_md_puts(sink, "*") != QW_STATUS_OK) {
                        return QW_STATUS_ERR_IO;
                    }
                }
                if (qw_md_puts(sink, "\n\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_HR:
                if (qw_md_puts(sink, "***\n\n") != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            case QW_BLOCK_PAGE_BREAK:
                if (qw_md_puts(sink, "<div class=\"page-break\"></div>\n\n") !=
                    QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                break;
            default:
                break;
            }
        }
    }
    return QW_STATUS_OK;
}
