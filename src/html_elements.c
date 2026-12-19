/* HTML element handling: images, tables, block/inline tag dispatch, character
 * set and meta handling, start/end tag processing and text emission. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "html_private.h"

/* ------------------------------------------------------------- image ---- */

QW_TXT_LOCAL void qw_html_image_reset(QwHtmlReader *reader) {
    free((void *)reader->pending_image.href);
    free((void *)reader->pending_image.alt);
    memset(&reader->pending_image, 0, sizeof(reader->pending_image));
    reader->pending_image_valid = 0;
}

QW_TXT_LOCAL int qw_html_image_capture(QwHtmlReader *reader,
                                 const QwHtmlToken *token) {
    const QwHtmlAttr *src = qw_html_find_attr(token, "src");
    const QwHtmlAttr *alt = qw_html_find_attr(token, "alt");
    const QwHtmlAttr *width = qw_html_find_attr(token, "width");
    const QwHtmlAttr *height = qw_html_find_attr(token, "height");
    char *src_text = NULL;
    char *alt_text = NULL;
    int status;

    status = qw_html_attr_dup_heap(reader, src, 0, &src_text);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_attr_dup_heap(reader, alt, 1, &alt_text);
    if (status != QW_STATUS_OK) {
        free(src_text);
        return status;
    }
    qw_html_image_reset(reader);
    reader->pending_image.href = src_text;
    reader->pending_image.alt = alt_text;
    if (width != NULL && width->has_value) {
        reader->pending_image.pixel_width = (uint32_t)qw_html_parse_number(
            width->value, width->value_length, 0u, 0xFFFFFFFFu);
    }
    if (height != NULL && height->has_value) {
        reader->pending_image.pixel_height = (uint32_t)qw_html_parse_number(
            height->value, height->value_length, 0u, 0xFFFFFFFFu);
    }
    reader->pending_image_valid =
        (src_text != NULL && src_text[0] != '\0') ||
        (alt_text != NULL && alt_text[0] != '\0');
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_emit_pending_figure(QwHtmlReader *reader) {
    QwBlock *block;

    if (!reader->pending_image_valid) {
        qw_html_image_reset(reader);
        free(reader->pending_caption);
        reader->pending_caption = NULL;
        return QW_STATUS_OK;
    }
    if (reader->limits.max_blocks > 0 &&
        (uint64_t)reader->blocks_emitted >= reader->limits.max_blocks) {
        return qw_html_budget_fail(
            reader, "html/block_budget",
            "the document produces more blocks than the configured budget");
    }
    block = qw_flow_section_add_block(reader->section, QW_BLOCK_FIGURE);
    if (block == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (qw_block_set_figure(block, &reader->pending_image,
                            reader->pending_caption) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    reader->blocks_emitted++;
    qw_html_image_reset(reader);
    free(reader->pending_caption);
    reader->pending_caption = NULL;
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------- tables --- */

QW_TXT_LOCAL void qw_html_table_clear(QwHtmlReader *reader) {
    size_t index;
    for (index = 0; index < reader->table.cell_count; index++) {
        qw_html_run_list_reset(&reader->table.cells[index].runs);
    }
    free(reader->table.cells);
    memset(&reader->table, 0, sizeof(reader->table));
    reader->table.cell_element = (size_t)-1;
    reader->table.row_element = (size_t)-1;
}

QW_TXT_LOCAL int qw_html_table_start(QwHtmlReader *reader) {
    int status;

    if (reader->table.depth > 0) {
        reader->table.depth++;
        return QW_STATUS_OK;
    }
    status = qw_html_flush_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    qw_html_table_clear(reader);
    reader->table.depth = 1;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_table_start_row(QwHtmlReader *reader) {
    int status;

    if (reader->table.depth != 1) {
        return QW_STATUS_OK;
    }
    if (reader->table.in_cell) {
        QwHtmlTag cell_tag = QW_HTML_TAG_TD;
        if (reader->table.cell_index < reader->table.cell_count &&
            reader->table.cells[reader->table.cell_index].is_header) {
            cell_tag = QW_HTML_TAG_TH;
        }
        status = qw_html_close_tag(reader, cell_tag);
        if (status != QW_STATUS_OK) {
            return status;
        }
        reader->table.in_cell = 0;
    }
    if (reader->table.in_row) {
        status = qw_html_close_tag(reader, QW_HTML_TAG_TR);
        if (status != QW_STATUS_OK) {
            return status;
        }
        reader->table.in_row = 0;
    }
    reader->table.row_index = reader->table.row_count;
    reader->table.row_count++;
    reader->table.in_row = 1;
    reader->table.row_element = reader->stack_count;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_table_add_cell(QwHtmlReader *reader, const QwHtmlToken *token,
                                  int is_header) {
    QwHtmlCellBuffer *cell;
    const QwHtmlAttr *rowspan = qw_html_find_attr(token, "rowspan");
    const QwHtmlAttr *colspan = qw_html_find_attr(token, "colspan");
    int status;

    if (reader->table.depth != 1) {
        return QW_STATUS_OK;
    }
    if (reader->table.in_cell) {
        QwHtmlTag cell_tag = QW_HTML_TAG_TD;
        if (reader->table.cell_index < reader->table.cell_count &&
            reader->table.cells[reader->table.cell_index].is_header) {
            cell_tag = QW_HTML_TAG_TH;
        }
        status = qw_html_close_tag(reader, cell_tag);
        if (status != QW_STATUS_OK) {
            return status;
        }
        reader->table.in_cell = 0;
    }
    if (!reader->table.in_row) {
        reader->table.row_index = reader->table.row_count;
        reader->table.row_count++;
        reader->table.in_row = 1;
    }
    if (reader->table.cell_count == reader->table.capacity) {
        size_t capacity =
            reader->table.capacity == 0 ? 16u : reader->table.capacity * 2u;
        QwHtmlCellBuffer *grown = (QwHtmlCellBuffer *)realloc(
            reader->table.cells, capacity * sizeof(QwHtmlCellBuffer));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        reader->table.cells = grown;
        reader->table.capacity = capacity;
    }
    cell = &reader->table.cells[reader->table.cell_count];
    memset(cell, 0, sizeof(*cell));
    qw_html_run_list_init(&cell->runs);
    cell->row = reader->table.row_index;
    cell->row_span = qw_html_parse_number(
        rowspan != NULL ? rowspan->value : NULL,
        rowspan != NULL ? rowspan->value_length : 0u, 1u, QW_HTML_MAX_SPAN);
    cell->column_span = qw_html_parse_number(
        colspan != NULL ? colspan->value : NULL,
        colspan != NULL ? colspan->value_length : 0u, 1u, QW_HTML_MAX_SPAN);
    if (cell->row_span == 0) {
        cell->row_span = 1;
    }
    if (cell->column_span == 0) {
        cell->column_span = 1;
    }
    cell->is_header = is_header ? 1 : 0;
    if (is_header) {
        reader->table.has_header = 1;
    }
    reader->table.cell_index = reader->table.cell_count;
    reader->table.cell_count++;
    reader->table.in_cell = 1;
    reader->table.cell_element = reader->stack_count;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_fill_cell(QwHtmlReader *reader, QwCell *cell,
                             QwHtmlCellBuffer *buffer) {
    size_t first = 0;
    size_t first_offset = 0;
    size_t last = 0;
    size_t last_end = 0;
    size_t index;
    size_t total = 0;
    size_t run_count = 0;
    char *text;

    if (!qw_html_run_list_bounds(&buffer->runs, &first, &first_offset, &last,
                                 &last_end)) {
        return QW_STATUS_OK;
    }
    for (index = first; index <= last; index++) {
        size_t start = index == first ? first_offset : 0;
        size_t end = index == last ? last_end : buffer->runs.items[index].text.size;
        if (end > start) {
            total += end - start;
            run_count++;
        }
    }
    if (total == 0) {
        return QW_STATUS_OK;
    }
    text = (char *)qw_arena_alloc(reader->arena, total + 1u, 1u);
    if (text == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    {
        size_t offset = 0;
        for (index = first; index <= last; index++) {
            size_t start = index == first ? first_offset : 0;
            size_t end =
                index == last ? last_end : buffer->runs.items[index].text.size;
            if (end > start) {
                memcpy(text + offset, buffer->runs.items[index].text.data + start,
                       end - start);
                offset += end - start;
            }
        }
        text[offset] = '\0';
    }
    cell->text = text;
    if (run_count > 0) {
        QwRun *runs = (QwRun *)qw_arena_zalloc(reader->arena,
                                               run_count * sizeof(QwRun),
                                               sizeof(void *));
        size_t target = 0;
        if (runs == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (index = first; index <= last; index++) {
            size_t start = index == first ? first_offset : 0;
            size_t end =
                index == last ? last_end : buffer->runs.items[index].text.size;
            QwHtmlPendingRun *pending = &buffer->runs.items[index];
            if (end <= start) {
                continue;
            }
            runs[target].text = qw_arena_strndup(
                reader->arena,
                (const char *)(pending->text.data + start), end - start);
            if (runs[target].text == NULL) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            runs[target].style.flags = pending->style;
            if (pending->href != NULL) {
                runs[target].href =
                    qw_arena_strdup(reader->arena, pending->href);
                if (runs[target].href == NULL) {
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
            }
            target++;
        }
        cell->runs = runs;
        cell->run_count = run_count;
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_table_emit(QwHtmlReader *reader) {
    QwHtmlTableState *table = &reader->table;
    size_t *pending = NULL;
    size_t pending_length = 0;
    size_t max_columns = 0;
    size_t rows;
    size_t index;
    size_t cell_cursor = 0;
    size_t row;
    QwBlock *block;
    int status = QW_STATUS_OK;

    if (table->row_count == 0 || table->cell_count == 0) {
        qw_html_table_clear(reader);
        return QW_STATUS_OK;
    }
    rows = table->row_count;
    for (row = 0; row < rows; row++) {
        size_t column = 0;
        while (cell_cursor < table->cell_count &&
               table->cells[cell_cursor].row == row) {
            QwHtmlCellBuffer *cell = &table->cells[cell_cursor];
            size_t span = cell->column_span;
            size_t needed;
            size_t fill;
            if (span == 0) {
                span = 1;
            }
            while (column < pending_length && pending[column] > 0) {
                column++;
            }
            if (column > QW_HTML_MAX_TABLE_COLUMNS - span) {
                status = qw_html_budget_fail(
                    reader, "html/block_budget",
                    "the table grid is wider than the implemented limit");
                goto done;
            }
            needed = column + span;
            if (needed > pending_length) {
                size_t capacity = pending_length == 0 ? 8u : pending_length;
                size_t *grown;
                while (capacity < needed) {
                    capacity *= 2u;
                }
                grown = (size_t *)realloc(pending, capacity * sizeof(size_t));
                if (grown == NULL) {
                    status = QW_STATUS_ERR_OUT_OF_MEMORY;
                    goto done;
                }
                pending = grown;
                for (fill = pending_length; fill < capacity; fill++) {
                    pending[fill] = 0;
                }
                pending_length = capacity;
            }
            for (fill = column; fill < needed; fill++) {
                if (pending[fill] < cell->row_span) {
                    pending[fill] = cell->row_span;
                }
            }
            cell->column = column;
            if (needed > max_columns) {
                max_columns = needed;
            }
            column = needed;
            cell_cursor++;
        }
        for (index = 0; index < pending_length; index++) {
            if (pending[index] > 0) {
                pending[index]--;
            }
        }
    }
    if (max_columns == 0) {
        qw_html_table_clear(reader);
        goto done;
    }
    if (rows > QW_HTML_MAX_TABLE_CELLS / max_columns) {
        status = qw_html_budget_fail(
            reader, "html/block_budget",
            "the table grid is larger than the implemented limit");
        goto done;
    }
    if (reader->limits.max_blocks > 0 &&
        (uint64_t)reader->blocks_emitted >= reader->limits.max_blocks) {
        status = qw_html_budget_fail(
            reader, "html/block_budget",
            "the document produces more blocks than the configured budget");
        goto done;
    }
    block = qw_flow_section_add_block(reader->section, QW_BLOCK_TABLE);
    if (block == NULL) {
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        goto done;
    }
    status = qw_block_init_table(block, rows, max_columns,
                                 table->has_header != 0);
    if (status != QW_STATUS_OK) {
        goto done;
    }
    for (index = 0; index < table->cell_count; index++) {
        QwHtmlCellBuffer *source = &table->cells[index];
        QwCell *cell = qw_table_cell(block, source->row, source->column);
        if (cell == NULL) {
            continue;
        }
        cell->row_span = source->row_span;
        cell->column_span = source->column_span;
        cell->is_header = source->is_header;
        status = qw_html_fill_cell(reader, cell, source);
        if (status != QW_STATUS_OK) {
            goto done;
        }
    }
    reader->blocks_emitted++;
done:
    free(pending);
    qw_html_table_clear(reader);
    return status;
}

/* -------------------------------------------------------------- blocks --- */

QW_TXT_LOCAL int qw_html_emit_code(QwHtmlReader *reader) {
    QwBlock *block;

    if (reader->pre_text.size == 0) {
        return QW_STATUS_OK;
    }
    if (reader->limits.max_blocks > 0 &&
        (uint64_t)reader->blocks_emitted >= reader->limits.max_blocks) {
        return qw_html_budget_fail(
            reader, "html/block_budget",
            "the document produces more blocks than the configured budget");
    }
    block = qw_flow_section_add_block(reader->section, QW_BLOCK_CODE);
    if (block == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (reader->has_pre_language) {
        block->language = qw_arena_strdup(reader->arena, reader->pre_language);
        if (block->language == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    if (qw_text_add_run(reader->builder, block,
                        (const char *)reader->pre_text.data,
                        reader->pre_text.size) == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    reader->pre_text.size = 0;
    reader->blocks_emitted++;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_emit_hr(QwHtmlReader *reader) {
    QwBlock *block;
    if (reader->limits.max_blocks > 0 &&
        (uint64_t)reader->blocks_emitted >= reader->limits.max_blocks) {
        return qw_html_budget_fail(
            reader, "html/block_budget",
            "the document produces more blocks than the configured budget");
    }
    block = qw_flow_section_add_block(reader->section, QW_BLOCK_HR);
    if (block == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    reader->blocks_emitted++;
    return QW_STATUS_OK;
}

/* --------------------------------------------------------- tag handling --- */

QW_TXT_LOCAL int qw_html_close_open_paragraph(QwHtmlReader *reader) {
    size_t index = reader->stack_count;
    while (index > 0) {
        if (reader->stack[index - 1u].tag == QW_HTML_TAG_P) {
            return qw_html_close_tag(reader, QW_HTML_TAG_P);
        }
        index--;
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_close_open_head(QwHtmlReader *reader) {
    size_t index = reader->stack_count;
    int status;

    while (index > 0) {
        if (reader->stack[index - 1u].tag == QW_HTML_TAG_HEAD) {
            break;
        }
        index--;
    }
    if (index == 0) {
        reader->head_open = 0;
        return QW_STATUS_OK;
    }
    while (reader->stack_count > index) {
        status = qw_html_close_element(reader, reader->stack_count - 1u);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return qw_html_close_element(reader, index - 1u);
}

QW_TXT_LOCAL void qw_html_parse_language(QwHtmlReader *reader,
                                   const QwHtmlAttr *attr) {
    size_t position;
    size_t length;

    if (attr == NULL || !attr->has_value || reader->has_pre_language) {
        return;
    }
    position = 0;
    length = attr->value_length;
    while (position < length) {
        size_t start;
        size_t end;
        const char *value;
        size_t token_length;
        while (position < length &&
               qw_html_is_space((uint8_t)attr->value[position])) {
            position++;
        }
        start = position;
        while (position < length &&
               !qw_html_is_space((uint8_t)attr->value[position])) {
            position++;
        }
        end = position;
        token_length = end - start;
        value = attr->value + start;
        if (token_length > 9u &&
            qw_html_ci_equals(value, 9u, "language-")) {
            value += 9;
            token_length -= 9u;
        } else if (token_length > 5u && qw_html_ci_equals(value, 5u, "lang-")) {
            value += 5;
            token_length -= 5u;
        } else {
            continue;
        }
        if (token_length == 0 || token_length >= QW_HTML_LANGUAGE_SIZE) {
            continue;
        }
        memcpy(reader->pre_language, value, token_length);
        reader->pre_language[token_length] = '\0';
        reader->has_pre_language = 1;
        return;
    }
}

QW_TXT_LOCAL int qw_html_handle_start_heading(QwHtmlReader *reader,
                                        QwHtmlTag tag) {
    int level = qw_html_tag_heading_level(tag);
    int status;

    status = qw_html_boundary(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_close_open_paragraph(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (qw_html_inner_list_item(reader) != NULL) {
        /* Headings inside a list item are flattened into the item text. */
        return QW_STATUS_OK;
    }
    status = qw_html_begin_block(reader, QW_BLOCK_HEADING);
    if (status != QW_STATUS_OK) {
        return status;
    }
    reader->block.heading_level = level;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_handle_start_paragraph(QwHtmlReader *reader) {
    int status = qw_html_boundary(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    return qw_html_close_open_paragraph(reader);
}

QW_TXT_LOCAL int qw_html_handle_list_start(QwHtmlReader *reader, QwHtmlTag tag) {
    int status = qw_html_boundary(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_close_open_paragraph(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (reader->list_depth < QW_HTML_MAX_LISTS) {
        reader->lists[reader->list_depth].kind =
            tag == QW_HTML_TAG_OL ? QW_LIST_ORDERED : QW_LIST_UNORDERED;
        reader->lists[reader->list_depth].items = 0;
        reader->list_depth++;
        reader->pending_element.list_pushed = 1;
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_handle_li_start(QwHtmlReader *reader) {
    QwHtmlElement *item;
    QwHtmlListInfo info;
    int status;

    if (reader->table.depth > 0) {
        return QW_STATUS_OK;
    }
    /* Close a previous item of the same list, flush a finished paragraph. */
    item = qw_html_inner_list_item(reader);
    if (item != NULL && reader->list_depth > 0 &&
        item->list.level == reader->list_depth) {
        status = qw_html_close_tag(reader, QW_HTML_TAG_LI);
        if (status != QW_STATUS_OK) {
            return status;
        }
    } else if (reader->block.active && reader->block.kind == QW_BLOCK_LIST) {
        status = qw_html_flush_block(reader);
        if (status != QW_STATUS_OK) {
            return status;
        }
    } else {
        status = qw_html_boundary(reader);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    if (reader->list_depth <= 0) {
        return QW_STATUS_OK;
    }
    memset(&info, 0, sizeof(info));
    info.kind = reader->lists[reader->list_depth - 1].kind;
    info.level = reader->list_depth;
    reader->lists[reader->list_depth - 1].items++;
    info.ordinal = reader->lists[reader->list_depth - 1].items;
    if (info.kind == QW_LIST_ORDERED) {
        snprintf(info.marker, sizeof(info.marker), "%lu.",
                 (unsigned long)info.ordinal);
    } else {
        snprintf(info.marker, sizeof(info.marker), "-");
    }
    reader->pending_element.list = info;
    status = qw_html_begin_block(reader, QW_BLOCK_LIST);
    if (status != QW_STATUS_OK) {
        return status;
    }
    reader->block.list.kind = info.kind;
    reader->block.list.level = info.level;
    reader->block.list.ordinal = info.ordinal;
    memcpy(reader->block.marker, info.marker, sizeof(reader->block.marker));
    reader->block.list.marker = NULL;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_handle_pre_start(QwHtmlReader *reader,
                                   const QwHtmlToken *token) {
    int status = qw_html_flush_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_close_open_paragraph(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    reader->in_pre = 1;
    reader->pre_skip_newline = 1;
    reader->pre_text.size = 0;
    reader->has_pre_language = 0;
    reader->pre_language[0] = '\0';
    qw_html_parse_language(reader, qw_html_find_attr(token, "class"));
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_handle_blockquote_start(QwHtmlReader *reader) {
    int status = qw_html_boundary(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_close_open_paragraph(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (reader->table.depth == 0 && qw_html_inner_list_item(reader) == NULL) {
        reader->quote_depth++;
        reader->pending_element.quote_pushed = 1;
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_handle_br(QwHtmlReader *reader) {
    int status;
    uint32_t style;
    const char *href;

    if (reader->table.depth > 0) {
        if (reader->table.in_cell) {
            QwHtmlCellBuffer *cell =
                &reader->table.cells[reader->table.cell_index];
            style = qw_html_style_flags(reader);
            href = qw_html_current_href(reader);
            return qw_html_run_list_append_forced(reader, &cell->runs, style,
                                                  href, "\n", 1);
        }
        return QW_STATUS_OK;
    }
    if (reader->in_pre) {
        return QW_STATUS_OK;
    }
    status = qw_html_ensure_flow_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_append_separator(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    style = qw_html_style_flags(reader);
    href = qw_html_current_href(reader);
    return qw_html_run_list_append_forced(reader, &reader->block.runs, style,
                                          href, "\n", 1);
}

QW_TXT_LOCAL int qw_html_handle_hr(QwHtmlReader *reader) {
    int status;
    if (reader->table.depth > 0) {
        return QW_STATUS_OK;
    }
    status = qw_html_flush_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    return qw_html_emit_hr(reader);
}

QW_TXT_LOCAL int qw_html_handle_image(QwHtmlReader *reader,
                                const QwHtmlToken *token) {
    int status;

    if (reader->figure_depth > 0) {
        if (!reader->pending_image_valid) {
            return qw_html_image_capture(reader, token);
        }
        return QW_STATUS_OK;
    }
    status = qw_html_flush_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_image_capture(reader, token);
    if (status != QW_STATUS_OK) {
        return status;
    }
    return qw_html_emit_pending_figure(reader);
}

QW_TXT_LOCAL int qw_html_handle_figure_start(QwHtmlReader *reader) {
    int status = qw_html_flush_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_close_open_paragraph(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    reader->figure_depth++;
    if (reader->figure_depth == 1) {
        qw_html_image_reset(reader);
        free(reader->pending_caption);
        reader->pending_caption = NULL;
        reader->caption_text.size = 0;
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_handle_figure_end(QwHtmlReader *reader) {
    int status = QW_STATUS_OK;
    if (reader->figure_depth == 1) {
        status = qw_html_emit_pending_figure(reader);
    }
    if (reader->figure_depth > 0) {
        reader->figure_depth--;
    }
    return status;
}

/* ------------------------------------------------------- charset/meta --- */

QW_TXT_LOCAL int qw_html_charset_is_utf8(const char *text, size_t length) {
    size_t start = 0;
    size_t end = length;

    while (start < end) {
        uint8_t byte = (uint8_t)text[start];
        if (qw_html_is_space(byte) || byte == (uint8_t)'"' ||
            byte == (uint8_t)'\'') {
            start++;
        } else {
            break;
        }
    }
    while (end > start) {
        uint8_t byte = (uint8_t)text[end - 1u];
        if (qw_html_is_space(byte) || byte == (uint8_t)'"' ||
            byte == (uint8_t)'\'') {
            end--;
        } else {
            break;
        }
    }
    return qw_html_ci_equals(text + start, end - start, "utf-8") ||
           qw_html_ci_equals(text + start, end - start, "utf8") ||
           qw_html_ci_equals(text + start, end - start, "us-ascii") ||
           qw_html_ci_equals(text + start, end - start, "ascii");
}

QW_TXT_LOCAL int qw_html_extract_charset(const char *text, size_t length, char *out,
                                   size_t out_size, size_t *out_length) {
    size_t index;
    for (index = 0; index + 7u <= length; index++) {
        size_t cursor;
        size_t end = 0;
        if (!qw_html_ci_match_at((const uint8_t *)text, length, index,
                                 "charset")) {
            continue;
        }
        cursor = index + 7u;
        while (cursor < length &&
               qw_html_is_space((uint8_t)text[cursor])) {
            cursor++;
        }
        if (cursor >= length || text[cursor] != '=') {
            continue;
        }
        cursor++;
        while (cursor < length &&
               qw_html_is_space((uint8_t)text[cursor])) {
            cursor++;
        }
        if (cursor >= length) {
            return 0;
        }
        if (text[cursor] == '"' || text[cursor] == '\'') {
            cursor++;
        }
        while (cursor + end < length && end + 1u < out_size) {
            uint8_t byte = (uint8_t)text[cursor + end];
            if (byte == (uint8_t)';' || qw_html_is_space(byte) ||
                byte == (uint8_t)'"' || byte == (uint8_t)'\'') {
                break;
            }
            out[end] = (char)byte;
            end++;
        }
        out[end] = '\0';
        *out_length = end;
        return end > 0;
    }
    return 0;
}

QW_TXT_LOCAL void qw_html_check_charset(QwHtmlReader *reader,
                                  const QwHtmlToken *token) {
    const QwHtmlAttr *charset = qw_html_find_attr(token, "charset");
    const QwHtmlAttr *http_equiv = qw_html_find_attr(token, "http-equiv");
    char value[64];
    size_t value_length = 0;

    if (reader->charset_warned) {
        return;
    }
    value[0] = '\0';
    if (charset != NULL && charset->has_value) {
        size_t index;
        for (index = 0;
             index < charset->value_length && index + 1u < sizeof(value);
             index++) {
            value[index] = charset->value[index];
        }
        value[index < sizeof(value) ? index : sizeof(value) - 1u] = '\0';
        value_length = index < sizeof(value) ? index : sizeof(value) - 1u;
    } else if (http_equiv != NULL && http_equiv->has_value &&
               qw_html_ci_equals(http_equiv->value, http_equiv->value_length,
                                 "content-type")) {
        const QwHtmlAttr *content = qw_html_find_attr(token, "content");
        if (content == NULL || !content->has_value) {
            return;
        }
        if (!qw_html_extract_charset(content->value, content->value_length,
                                     value, sizeof(value), &value_length)) {
            return;
        }
    } else {
        return;
    }
    if (value_length == 0 || qw_html_charset_is_utf8(value, value_length)) {
        return;
    }
    reader->charset_warned = 1;
    qw_html_warn(reader, "html/charset_ignored",
                 "the declared character set is not UTF-8; the input is "
                 "decoded as UTF-8",
                 "meta");
}

QW_TXT_LOCAL void qw_html_meta_metadata(QwHtmlReader *reader,
                                  const QwHtmlToken *token) {
    const QwHtmlAttr *name = qw_html_find_attr(token, "name");
    const QwHtmlAttr *content = qw_html_find_attr(token, "content");
    QwMetadata *metadata = qw_document_builder_metadata(reader->builder);

    if (metadata == NULL || name == NULL || !name->has_value ||
        content == NULL || !content->has_value) {
        return;
    }
    if (qw_html_ci_equals(name->value, name->value_length, "author")) {
        (void)qw_html_assign_metadata_attr(reader, &metadata->author, content);
    } else if (qw_html_ci_equals(name->value, name->value_length,
                                 "description")) {
        (void)qw_html_assign_metadata_attr(reader, &metadata->subject, content);
    } else if (qw_html_ci_equals(name->value, name->value_length,
                                 "keywords")) {
        (void)qw_html_assign_metadata_attr(reader, &metadata->keywords,
                                           content);
    }
}

/* -------------------------------------------------------- start/end tags --- */

QW_TXT_LOCAL int qw_html_on_start_tag(QwHtmlReader *reader,
                                const QwHtmlToken *token) {
    QwHtmlTag tag = token->tag;
    int status = QW_STATUS_OK;

    memset(&reader->pending_element, 0, sizeof(reader->pending_element));
    reader->pending_element.tag = tag;
    reader->suppress_push = 0;

    if (reader->capturing_title || reader->capturing_caption) {
        reader->suppress_push = 1;
        return QW_STATUS_OK;
    }
    if (reader->in_pre) {
        reader->suppress_push = 1;
        if (tag == QW_HTML_TAG_CODE) {
            qw_html_parse_language(reader, qw_html_find_attr(token, "class"));
        }
        return QW_STATUS_OK;
    }
    switch (tag) {
    case QW_HTML_TAG_HTML: {
        QwMetadata *metadata = qw_document_builder_metadata(reader->builder);
        if (metadata != NULL) {
            (void)qw_html_assign_metadata_attr(
                reader, &metadata->language,
                qw_html_find_attr(token, "lang"));
        }
        break;
    }
    case QW_HTML_TAG_HEAD:
        reader->head_open++;
        break;
    case QW_HTML_TAG_BODY:
        status = qw_html_close_open_head(reader);
        break;
    case QW_HTML_TAG_TITLE:
        if (!reader->capturing_title) {
            reader->capturing_title = 1;
            reader->title_text.size = 0;
        } else {
            reader->suppress_push = 1;
        }
        break;
    case QW_HTML_TAG_META:
        qw_html_meta_metadata(reader, token);
        qw_html_check_charset(reader, token);
        reader->suppress_push = 1;
        break;
    case QW_HTML_TAG_LINK:
    case QW_HTML_TAG_BASE:
    case QW_HTML_TAG_AREA:
    case QW_HTML_TAG_COL:
    case QW_HTML_TAG_EMBED:
    case QW_HTML_TAG_INPUT:
    case QW_HTML_TAG_PARAM:
    case QW_HTML_TAG_SOURCE:
    case QW_HTML_TAG_TRACK:
    case QW_HTML_TAG_WBR:
        reader->suppress_push = 1;
        break;
    case QW_HTML_TAG_SCRIPT:
    case QW_HTML_TAG_STYLE:
    case QW_HTML_TAG_NOSCRIPT: {
        const char *name = qw_html_raw_text_name(tag);
        if (token->self_closing) {
            /* <script/> stays empty instead of consuming the rest of the file. */
            reader->suppress_push = 1;
        } else if (name != NULL &&
                   qw_html_skip_raw_element(&reader->cursor, name)) {
            reader->suppress_push = 1;
        }
        break;
    }
    case QW_HTML_TAG_H1:
    case QW_HTML_TAG_H2:
    case QW_HTML_TAG_H3:
    case QW_HTML_TAG_H4:
    case QW_HTML_TAG_H5:
    case QW_HTML_TAG_H6:
        status = qw_html_handle_start_heading(reader, tag);
        break;
    case QW_HTML_TAG_BR:
        reader->suppress_push = 1;
        status = qw_html_handle_br(reader);
        break;
    case QW_HTML_TAG_HR:
        reader->suppress_push = 1;
        status = qw_html_handle_hr(reader);
        break;
    case QW_HTML_TAG_UL:
    case QW_HTML_TAG_OL:
        status = qw_html_handle_list_start(reader, tag);
        break;
    case QW_HTML_TAG_LI:
        status = qw_html_handle_li_start(reader);
        break;
    case QW_HTML_TAG_BLOCKQUOTE:
        status = qw_html_handle_blockquote_start(reader);
        break;
    case QW_HTML_TAG_PRE:
        status = qw_html_handle_pre_start(reader, token);
        break;
    case QW_HTML_TAG_TABLE:
        status = qw_html_table_start(reader);
        break;
    case QW_HTML_TAG_THEAD:
        if (reader->table.depth == 1) {
            reader->table.has_header = 1;
        }
        break;
    case QW_HTML_TAG_TBODY:
    case QW_HTML_TAG_TFOOT:
    case QW_HTML_TAG_CAPTION:
        break;
    case QW_HTML_TAG_TR:
        status = qw_html_table_start_row(reader);
        break;
    case QW_HTML_TAG_TD:
    case QW_HTML_TAG_TH:
        status = qw_html_table_add_cell(reader, token,
                                        tag == QW_HTML_TAG_TH);
        break;
    case QW_HTML_TAG_IMG:
        reader->suppress_push = 1;
        status = qw_html_handle_image(reader, token);
        break;
    case QW_HTML_TAG_FIGURE:
        status = qw_html_handle_figure_start(reader);
        break;
    case QW_HTML_TAG_FIGCAPTION:
        if (reader->figure_depth > 0) {
            if (!reader->capturing_caption) {
                reader->capturing_caption = 1;
                reader->caption_text.size = 0;
            } else {
                reader->suppress_push = 1;
            }
        }
        break;
    case QW_HTML_TAG_A:
        {
            char *href = NULL;
            status = qw_html_attr_dup_heap(
                reader, qw_html_find_attr(token, "href"), 0, &href);
            if (status == QW_STATUS_OK) {
                qw_html_push_link(reader, href);
            }
        }
        break;
    default:
        if (qw_html_tag_is_paragraph(tag)) {
            status = qw_html_handle_start_paragraph(reader);
        } else {
            qw_html_push_format(reader, tag);
        }
        break;
    }
    return status;
}

QW_TXT_LOCAL int qw_html_on_end_tag(QwHtmlReader *reader,
                              const QwHtmlToken *token) {
    QwHtmlTag tag = token->tag;

    if (reader->capturing_title) {
        if (tag == QW_HTML_TAG_TITLE) {
            return qw_html_close_tag(reader, tag);
        }
        return QW_STATUS_OK;
    }
    if (reader->capturing_caption) {
        if (tag == QW_HTML_TAG_FIGCAPTION) {
            return qw_html_close_tag(reader, tag);
        }
        return QW_STATUS_OK;
    }
    if (reader->in_pre) {
        if (tag == QW_HTML_TAG_PRE) {
            return qw_html_close_tag(reader, tag);
        }
        return QW_STATUS_OK;
    }
    return qw_html_close_tag(reader, tag);
}

/* ------------------------------------------------------------- closing --- */

QW_TXT_LOCAL int qw_html_close_element(QwHtmlReader *reader, size_t index) {
    QwHtmlElement *element = &reader->stack[index];
    QwHtmlTag tag = element->tag;
    int quote_pushed = element->quote_pushed;
    int status = QW_STATUS_OK;

    switch (tag) {
    case QW_HTML_TAG_TITLE:
        if (reader->capturing_title) {
            reader->capturing_title = 0;
            status = qw_html_finalize_title(reader);
        }
        break;
    case QW_HTML_TAG_FIGCAPTION:
        if (reader->capturing_caption) {
            reader->capturing_caption = 0;
            status = qw_html_finalize_caption(reader);
        }
        break;
    case QW_HTML_TAG_PRE:
        if (reader->in_pre) {
            reader->in_pre = 0;
            status = qw_html_emit_code(reader);
        }
        break;
    case QW_HTML_TAG_LI:
        if (reader->block.active && reader->block.kind == QW_BLOCK_LIST) {
            status = qw_html_flush_block(reader);
        }
        break;
    case QW_HTML_TAG_UL:
    case QW_HTML_TAG_OL:
        if (reader->block.active && reader->block.kind == QW_BLOCK_LIST) {
            status = qw_html_flush_block(reader);
            if (status != QW_STATUS_OK) {
                break;
            }
        }
        if (element->list_pushed && reader->list_depth > 0) {
            reader->list_depth--;
        }
        break;
    case QW_HTML_TAG_BLOCKQUOTE:
        if (quote_pushed && reader->quote_depth > 0) {
            reader->quote_depth--;
        }
        status = qw_html_finish_scope(reader, 1);
        break;
    case QW_HTML_TAG_H1:
    case QW_HTML_TAG_H2:
    case QW_HTML_TAG_H3:
    case QW_HTML_TAG_H4:
    case QW_HTML_TAG_H5:
    case QW_HTML_TAG_H6:
    case QW_HTML_TAG_P:
    case QW_HTML_TAG_DIV:
    case QW_HTML_TAG_SECTION:
    case QW_HTML_TAG_ARTICLE:
    case QW_HTML_TAG_HEADER:
    case QW_HTML_TAG_FOOTER:
    case QW_HTML_TAG_ASIDE:
    case QW_HTML_TAG_MAIN:
    case QW_HTML_TAG_NAV:
    case QW_HTML_TAG_ADDRESS:
    case QW_HTML_TAG_DD:
    case QW_HTML_TAG_DT:
        status = qw_html_finish_scope(reader, 1);
        break;
    case QW_HTML_TAG_TABLE:
        if (reader->table.depth > 0) {
            if (reader->table.depth > 1) {
                reader->table.depth--;
            } else {
                reader->table.in_cell = 0;
                reader->table.in_row = 0;
                status = qw_html_table_emit(reader);
            }
        }
        break;
    case QW_HTML_TAG_TR:
        if (reader->table.depth > 0 && reader->table.in_row &&
            reader->table.row_element == index) {
            reader->table.in_row = 0;
        }
        break;
    case QW_HTML_TAG_TD:
    case QW_HTML_TAG_TH:
        if (reader->table.depth > 0 && reader->table.in_cell &&
            reader->table.cell_element == index) {
            reader->table.in_cell = 0;
        }
        break;
    case QW_HTML_TAG_FIGURE:
        status = qw_html_handle_figure_end(reader);
        break;
    case QW_HTML_TAG_HEAD:
        if (reader->head_open > 0) {
            reader->head_open--;
        }
        break;
    default:
        break;
    }
    if (status == QW_STATUS_OK) {
        qw_html_pop_format(reader, tag);
        if (tag == QW_HTML_TAG_A) {
            qw_html_pop_link(reader);
        }
    }
    if (index + 1u == reader->stack_count) {
        reader->stack_count--;
    }
    return status;
}

QW_TXT_LOCAL int qw_html_close_tag(QwHtmlReader *reader, QwHtmlTag tag) {
    size_t index = reader->stack_count;
    int status;

    while (index > 0) {
        if (reader->stack[index - 1u].tag == tag) {
            break;
        }
        index--;
    }
    if (index == 0) {
        return QW_STATUS_OK;
    }
    while (reader->stack_count > index) {
        status = qw_html_close_element(reader, reader->stack_count - 1u);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return qw_html_close_element(reader, index - 1u);
}

/* ---------------------------------------------------------------- text --- */

QW_TXT_LOCAL int qw_html_append_text(QwHtmlReader *reader, const uint8_t *data,
                               size_t length) {
    int status;

    if (length == 0) {
        return QW_STATUS_OK;
    }
    if (reader->capturing_title) {
        return qw_buffer_append(&reader->title_text, data, length) ==
                       QW_STATUS_OK
                   ? QW_STATUS_OK
                   : QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (reader->capturing_caption) {
        return qw_buffer_append(&reader->caption_text, data, length) ==
                       QW_STATUS_OK
                   ? QW_STATUS_OK
                   : QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    reader->scratch.size = 0;
    status = qw_html_decode_entities(&reader->scratch, data, length);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (reader->scratch.size == 0) {
        return QW_STATUS_OK;
    }
    if (reader->in_pre) {
        size_t start = 0;
        if (reader->pre_skip_newline) {
            reader->pre_skip_newline = 0;
            if (reader->scratch.data[0] == (uint8_t)'\n') {
                start = 1;
            }
        }
        if (start < reader->scratch.size &&
            qw_buffer_append(&reader->pre_text, reader->scratch.data + start,
                             reader->scratch.size - start) != QW_STATUS_OK) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        return QW_STATUS_OK;
    }
    if (reader->table.depth > 0) {
        if (reader->table.in_cell) {
            QwHtmlCellBuffer *cell =
                &reader->table.cells[reader->table.cell_index];
            return qw_html_append_inline(reader, &cell->runs,
                                         reader->scratch.data,
                                         reader->scratch.size);
        }
        return QW_STATUS_OK;
    }
    if (reader->head_open > 0) {
        return QW_STATUS_OK;
    }
    if (!reader->block.active &&
        !qw_html_text_has_content(reader->scratch.data, reader->scratch.size)) {
        return QW_STATUS_OK;
    }
    status = qw_html_ensure_flow_block(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_html_append_separator(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    return qw_html_append_inline(reader, &reader->block.runs,
                                 reader->scratch.data, reader->scratch.size);
}
