#include <stdio.h>
#include <string.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"

/*
 * HTML writer: projects the Flow view to a self-contained HTML5 document.
 *
 * The output is deterministic: no timestamps, generator meta tags, ids or
 * random values. Sections become <section> elements; headings, paragraphs,
 * lists (nested), tables, code, block quotes, figures and rules map one to one.
 * Inline runs keep bold/italic/underline/strike/code/sub/sup and links.
 */

#define QW_HTML_WRITE_MAX_LIST_LEVEL 16u

typedef struct QwHtmlWriter {
    QwSink *sink;
    QwReport *report;
    int list_kind[QW_HTML_WRITE_MAX_LIST_LEVEL]; /* 1 = ul, 2 = ol, 0 = closed */
    int list_item_open[QW_HTML_WRITE_MAX_LIST_LEVEL];
    size_t list_level;
} QwHtmlWriter;

/* -------------------------------------------------------------- output --- */

static int qw_html_text(QwSink *sink, const char *text, int attribute) {
    const char *cursor;
    if (text == NULL) {
        return QW_STATUS_OK;
    }
    for (cursor = text; *cursor != '\0'; cursor++) {
        const char *replacement = NULL;
        switch (*cursor) {
        case '&': replacement = "&amp;"; break;
        case '<': replacement = "&lt;"; break;
        case '>': replacement = "&gt;"; break;
        case '"':
            if (attribute) {
                replacement = "&quot;";
            }
            break;
        case '\'':
            if (attribute) {
                replacement = "&#39;";
            }
            break;
        default: break;
        }
        if (replacement != NULL) {
            if (qw_sink_write_all(sink, replacement, strlen(replacement)) !=
                QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        } else if (qw_sink_write_all(sink, cursor, 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_html_puts(QwSink *sink, const char *text) {
    return qw_sink_write_all(sink, text, strlen(text));
}

/* --------------------------------------------------------------- runs --- */

static int qw_html_run_open(QwSink *sink, const QwRun *run) {
    uint32_t flags = run->style.flags;
    if (run->href != NULL && run->href[0] != '\0') {
        if (qw_html_puts(sink, "<a href=\"") != QW_STATUS_OK ||
            qw_html_text(sink, run->href, 1) != QW_STATUS_OK ||
            qw_html_puts(sink, "\">") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_BOLD) {
        if (qw_html_puts(sink, "<strong>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_ITALIC) {
        if (qw_html_puts(sink, "<em>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_UNDERLINE) {
        if (qw_html_puts(sink, "<u>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_STRIKETHROUGH) {
        if (qw_html_puts(sink, "<s>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_CODE) {
        if (qw_html_puts(sink, "<code>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_SUBSCRIPT) {
        if (qw_html_puts(sink, "<sub>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_SUPERSCRIPT) {
        if (qw_html_puts(sink, "<sup>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_html_run_close(QwSink *sink, const QwRun *run) {
    uint32_t flags = run->style.flags;
    if (flags & QW_STYLE_SUPERSCRIPT) {
        if (qw_html_puts(sink, "</sup>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_SUBSCRIPT) {
        if (qw_html_puts(sink, "</sub>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_CODE) {
        if (qw_html_puts(sink, "</code>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_STRIKETHROUGH) {
        if (qw_html_puts(sink, "</s>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_UNDERLINE) {
        if (qw_html_puts(sink, "</u>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_ITALIC) {
        if (qw_html_puts(sink, "</em>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (flags & QW_STYLE_BOLD) {
        if (qw_html_puts(sink, "</strong>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (run->href != NULL && run->href[0] != '\0') {
        if (qw_html_puts(sink, "</a>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_html_runs(QwSink *sink, const QwRun *runs, size_t count) {
    size_t i;
    for (i = 0; i < count; i++) {
        if (qw_html_run_open(sink, &runs[i]) != QW_STATUS_OK ||
            qw_html_text(sink, runs[i].text, 0) != QW_STATUS_OK ||
            qw_html_run_close(sink, &runs[i]) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_html_cell_text(QwSink *sink, const QwCell *cell) {
    if (cell->run_count > 0) {
        return qw_html_runs(sink, cell->runs, cell->run_count);
    }
    return qw_html_text(sink, cell->text, 0);
}

/* --------------------------------------------------------------- lists --- */

static int qw_html_open_list(QwHtmlWriter *writer, size_t level,
                             QwListKind kind) {
    if (level >= QW_HTML_WRITE_MAX_LIST_LEVEL) {
        return QW_STATUS_OK;
    }
    if (qw_html_puts(writer->sink,
                     kind == QW_LIST_ORDERED ? "<ol>\n" : "<ul>\n") !=
        QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    writer->list_kind[level] = kind == QW_LIST_ORDERED ? 2 : 1;
    writer->list_item_open[level] = 0;
    writer->list_level = level + 1u;
    return QW_STATUS_OK;
}

static int qw_html_close_item(QwHtmlWriter *writer, size_t level) {
    if (level < QW_HTML_WRITE_MAX_LIST_LEVEL &&
        writer->list_item_open[level]) {
        if (qw_html_puts(writer->sink, "</li>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        writer->list_item_open[level] = 0;
    }
    return QW_STATUS_OK;
}

static int qw_html_close_list(QwHtmlWriter *writer, size_t level) {
    if (level >= QW_HTML_WRITE_MAX_LIST_LEVEL) {
        return QW_STATUS_OK;
    }
    if (qw_html_close_item(writer, level) != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    if (writer->list_kind[level] != 0) {
        if (qw_html_puts(writer->sink,
                         writer->list_kind[level] == 2 ? "</ol>\n" : "</ul>\n") !=
            QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        writer->list_kind[level] = 0;
    }
    return QW_STATUS_OK;
}

static int qw_html_list_item(QwHtmlWriter *writer, const QwBlock *block) {
    size_t level = block->list.level > 0 ? block->list.level - 1u : 0;
    QwListKind kind = block->list.kind;
    size_t current = writer->list_level;
    int desired = kind == QW_LIST_ORDERED ? 2 : 1;
    if (level >= QW_HTML_WRITE_MAX_LIST_LEVEL) {
        level = QW_HTML_WRITE_MAX_LIST_LEVEL - 1u;
    }
    while (current > level + 1u) {
        if (qw_html_close_list(writer, current - 1u) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        current--;
    }
    while (current < level + 1u) {
        if (qw_html_open_list(writer, current, kind) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        current++;
    }
    if (current == 0) {
        if (qw_html_open_list(writer, 0, kind) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        current = 1;
    }
    if (writer->list_kind[current - 1u] != desired) {
        if (qw_html_close_list(writer, current - 1u) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        if (qw_html_open_list(writer, current - 1u, kind) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (qw_html_close_item(writer, current - 1u) != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    if (qw_html_puts(writer->sink, "<li>") != QW_STATUS_OK ||
        qw_html_runs(writer->sink, block->runs, block->run_count) !=
            QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    writer->list_item_open[current - 1u] = 1;
    return QW_STATUS_OK;
}

static int qw_html_close_lists(QwHtmlWriter *writer) {
    while (writer->list_level > 0) {
        if (qw_html_close_list(writer, writer->list_level - 1u) !=
            QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        writer->list_level--;
    }
    return QW_STATUS_OK;
}

/* --------------------------------------------------------------- table --- */

static int qw_html_table(QwSink *sink, const QwBlock *block) {
    size_t row;
    if (qw_html_puts(sink, "<table>\n") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    for (row = 0; row < block->table.row_count; row++) {
        size_t cell_index;
        int header_row = block->table.has_header && row == 0;
        if (row == 0 && block->table.has_header) {
            if (qw_html_puts(sink, "<thead>\n") != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        } else if (row == (block->table.has_header ? 1u : 0u)) {
            if (block->table.has_header &&
                qw_html_puts(sink, "</thead>\n<tbody>\n") != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_html_puts(sink, "<tr>") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        for (cell_index = 0; cell_index < block->table.cell_count;
             cell_index++) {
            const QwCell *cell = &block->table.cells[cell_index];
            if (cell->row != row) {
                continue;
            }
            if (qw_html_puts(sink, header_row ? "<th" : "<td") !=
                QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
            if (cell->column_span > 1) {
                char buffer[32];
                snprintf(buffer, sizeof(buffer), " colspan=\"%lu\"",
                         (unsigned long)cell->column_span);
                if (qw_html_puts(sink, buffer) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            }
            if (cell->row_span > 1) {
                char buffer[32];
                snprintf(buffer, sizeof(buffer), " rowspan=\"%lu\"",
                         (unsigned long)cell->row_span);
                if (qw_html_puts(sink, buffer) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            }
            if (qw_html_puts(sink, ">") != QW_STATUS_OK ||
                qw_html_cell_text(sink, cell) != QW_STATUS_OK ||
                qw_html_puts(sink, header_row ? "</th>" : "</td>") !=
                    QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_html_puts(sink, "</tr>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (block->table.has_header) {
        if (qw_html_puts(sink, "</tbody>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return qw_html_puts(sink, "</table>\n");
}

/* --------------------------------------------------------------- blocks -- */

static int qw_html_block(QwHtmlWriter *writer, const QwBlock *block,
                         const QwMetadata *metadata) {
    QwSink *sink = writer->sink;
    (void)metadata;
    switch (block->kind) {
    case QW_BLOCK_HEADING: {
        char tag[16];
        int level = block->heading_level;
        if (level < 1) {
            level = 1;
        }
        if (level > 6) {
            level = 6;
        }
        snprintf(tag, sizeof(tag), "<h%d>", level);
        if (qw_html_puts(sink, tag) != QW_STATUS_OK ||
            qw_html_runs(sink, block->runs, block->run_count) !=
                QW_STATUS_OK ||
            qw_html_puts(sink, "</") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        snprintf(tag, sizeof(tag), "h%d>\n", level);
        if (qw_html_puts(sink, tag) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        return QW_STATUS_OK;
    }
    case QW_BLOCK_PARAGRAPH:
        if (qw_html_puts(sink, "<p>") != QW_STATUS_OK ||
            qw_html_runs(sink, block->runs, block->run_count) !=
                QW_STATUS_OK ||
            qw_html_puts(sink, "</p>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        return QW_STATUS_OK;
    case QW_BLOCK_LIST:
        return qw_html_list_item(writer, block);
    case QW_BLOCK_TABLE:
        return qw_html_table(sink, block);
    case QW_BLOCK_CODE: {
        if (qw_html_puts(sink, "<pre><code") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        if (block->language != NULL && block->language[0] != '\0') {
            if (qw_html_puts(sink, " class=\"language-") != QW_STATUS_OK ||
                qw_html_text(sink, block->language, 1) != QW_STATUS_OK ||
                qw_html_puts(sink, "\"") != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_html_puts(sink, ">") != QW_STATUS_OK ||
            qw_html_runs(sink, block->runs, block->run_count) !=
                QW_STATUS_OK ||
            qw_html_puts(sink, "</code></pre>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        return QW_STATUS_OK;
    }
    case QW_BLOCK_QUOTE:
        if (qw_html_puts(sink, "<blockquote>") != QW_STATUS_OK ||
            qw_html_runs(sink, block->runs, block->run_count) !=
                QW_STATUS_OK ||
            qw_html_puts(sink, "</blockquote>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        return QW_STATUS_OK;
    case QW_BLOCK_FOOTNOTE:
        if (qw_html_puts(sink, "<aside class=\"footnote\">") != QW_STATUS_OK ||
            qw_html_runs(sink, block->runs, block->run_count) !=
                QW_STATUS_OK ||
            qw_html_puts(sink, "</aside>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        return QW_STATUS_OK;
    case QW_BLOCK_FIGURE: {
        if (qw_html_puts(sink, "<figure><img src=\"") != QW_STATUS_OK ||
            qw_html_text(sink, block->figure.image.href, 1) != QW_STATUS_OK ||
            qw_html_puts(sink, "\" alt=\"") != QW_STATUS_OK ||
            qw_html_text(sink, block->figure.image.alt, 1) != QW_STATUS_OK ||
            qw_html_puts(sink, "\">") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        if (block->figure.caption != NULL) {
            if (qw_html_puts(sink, "<figcaption>") != QW_STATUS_OK ||
                qw_html_text(sink, block->figure.caption, 0) != QW_STATUS_OK ||
                qw_html_puts(sink, "</figcaption>") != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        return qw_html_puts(sink, "</figure>\n");
    }
    case QW_BLOCK_HR:
        return qw_html_puts(sink, "<hr>\n");
    case QW_BLOCK_PAGE_BREAK:
        return qw_html_puts(sink, "<div class=\"page-break\"></div>\n");
    default:
        return QW_STATUS_OK;
    }
}

/* ----------------------------------------------------------------- run --- */

int qw_html_write(const QwProvider *provider, const QwDocument *document,
                  const QwWriteOptions *options, QwSink *sink,
                  QwReport *report) {
    const QwFlowView *flow = qw_document_flow(document);
    const QwMetadata *metadata = qw_document_metadata(document);
    QwHtmlWriter writer;
    size_t section_index;
    (void)provider;
    (void)options;
    (void)report;
    if (flow == NULL) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    memset(&writer, 0, sizeof(writer));
    writer.sink = sink;
    writer.report = report;
    if (qw_html_puts(sink, "<!DOCTYPE html>\n<html") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    if (metadata != NULL && metadata->language != NULL &&
        metadata->language[0] != '\0') {
        if (qw_html_puts(sink, " lang=\"") != QW_STATUS_OK ||
            qw_html_text(sink, metadata->language, 1) != QW_STATUS_OK ||
            qw_html_puts(sink, "\"") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (qw_html_puts(sink, ">\n<head>\n<meta charset=\"utf-8\">\n<title>") !=
        QW_STATUS_OK ||
        qw_html_text(sink,
                     metadata != NULL ? metadata->title : NULL, 0) !=
            QW_STATUS_OK ||
        qw_html_puts(sink, "</title>\n") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    if (metadata != NULL && metadata->author != NULL &&
        metadata->author[0] != '\0') {
        if (qw_html_puts(sink, "<meta name=\"author\" content=\"") !=
                QW_STATUS_OK ||
            qw_html_text(sink, metadata->author, 1) != QW_STATUS_OK ||
            qw_html_puts(sink, "\">\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    if (qw_html_puts(sink, "</head>\n<body>\n") != QW_STATUS_OK) {
        return QW_STATUS_ERR_IO;
    }
    for (section_index = 0; section_index < flow->section_count;
         section_index++) {
        const QwSection *section = &flow->sections[section_index];
        size_t block_index;
        if (qw_html_puts(sink, "<section>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        for (block_index = 0; block_index < section->block_count;
             block_index++) {
            const QwBlock *block = &section->blocks[block_index];
            if (block->kind != QW_BLOCK_LIST) {
                if (qw_html_close_lists(&writer) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            }
            if (qw_html_block(&writer, block, metadata) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_html_close_lists(&writer) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        if (qw_html_puts(sink, "</section>\n") != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return qw_html_puts(sink, "</body>\n</html>\n");
}
