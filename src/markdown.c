#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"
#include "markdown_private.h"

/*
 * Markdown reader: a CommonMark subset plus GFM tables.
 *
 * The reader never guesses content and never touches the file system: it gets
 * the whole decoded source, builds flow blocks through the core IR builder and
 * records structure it could not honour in the report. All strings stored in
 * the document are copied into the builder arena, so two reads of the same
 * input produce byte identical IR JSON.
 */

#define QW_MD_CANCEL_INTERVAL 1024u
#define QW_MD_MAX_INLINE_DEPTH 64u

/* ------------------------------------------------------------ provider --- */

static const char *const qw_markdown_formats[] = {"md"};
static const QwExtension qw_markdown_extensions[] = {{".md", "md"},
                                                     {".markdown", "md"},
                                                     {".mdown", "md"}};
static const char *const qw_markdown_oracles[] = {"cmark", "pandoc"};

/* --------------------------------------------------------------- lines --- */







/* -------------------------------------------------------------- inline --- */





/* --------------------------------------------------------------- block --- */

typedef struct QwMdListMarker {
    size_t indent;
    size_t content_start;
    size_t content_length;
    unsigned long ordinal;
    int ordered;
    char bullet;
    char delimiter;
} QwMdListMarker;



/* --------------------------------------------------------- text helpers --- */

QW_TXT_LOCAL int qw_md_is_space(char character) {
    return character == ' ' || character == '\t';
}

QW_TXT_LOCAL int qw_md_is_alnum(char character) {
    return (character >= '0' && character <= '9') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= 'a' && character <= 'z');
}

QW_TXT_LOCAL int qw_md_is_escapable(char character) {
    if (character < 33 || character > 126) {
        return 0;
    }
    return strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", character) != NULL;
}

QW_TXT_LOCAL int qw_md_is_blank(const char *text, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        if (!qw_md_is_space(text[index])) {
            return 0;
        }
    }
    return 1;
}

QW_TXT_LOCAL void qw_md_trim(const char *text, size_t length, size_t *out_offset,
                       size_t *out_length) {
    size_t start = 0;
    size_t end = length;
    while (start < end && qw_md_is_space(text[start])) {
        start++;
    }
    while (end > start && qw_md_is_space(text[end - 1])) {
        end--;
    }
    *out_offset = start;
    *out_length = end - start;
}

/* Columns of leading indentation; a tab advances to the next 4-column stop. */
QW_TXT_LOCAL size_t qw_md_indent(const char *text, size_t length,
                           size_t *out_bytes) {
    size_t columns = 0;
    size_t index = 0;
    while (index < length) {
        if (text[index] == ' ') {
            columns++;
        } else if (text[index] == '\t') {
            columns = (columns / 4u + 1u) * 4u;
        } else {
            break;
        }
        index++;
    }
    if (out_bytes != NULL) {
        *out_bytes = index;
    }
    return columns;
}

/* Removes up to `columns` columns of leading indentation. */
QW_TXT_LOCAL size_t qw_md_strip_indent(const char *text, size_t length,
                                 size_t columns) {
    size_t consumed = 0;
    size_t index = 0;
    while (index < length && consumed < columns) {
        if (text[index] == ' ') {
            consumed++;
            index++;
        } else if (text[index] == '\t') {
            consumed = (consumed / 4u + 1u) * 4u;
            index++;
        } else {
            break;
        }
    }
    return index;
}

QW_TXT_LOCAL int qw_md_equals(const char *text, size_t length, const char *literal) {
    size_t literal_length = strlen(literal);
    return length == literal_length &&
           (length == 0 || memcmp(text, literal, length) == 0);
}

QW_TXT_LOCAL int qw_md_key_equals(const char *text, size_t length,
                            const char *literal) {
    size_t index;
    size_t literal_length = strlen(literal);
    if (length != literal_length) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        char character = text[index];
        if (character >= 'A' && character <= 'Z') {
            character = (char)(character - 'A' + 'a');
        }
        if (character != literal[index]) {
            return 0;
        }
    }
    return 1;
}

static int qw_md_has_pipe(const char *text, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        if (text[index] == '\\' && index + 1 < length) {
            index++;
            continue;
        }
        if (text[index] == '|') {
            return 1;
        }
    }
    return 0;
}

/* ---------------------------------------------------------- span lists --- */

static void qw_md_span_list_init(QwMdSpanList *list) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

static void qw_md_span_list_free(QwMdSpanList *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

static int qw_md_span_list_push(QwMdSpanList *list, size_t offset,
                                size_t length) {
    QwMdSpan *items;
    size_t capacity;
    if (list->count == list->capacity) {
        capacity = list->capacity == 0 ? 8u : list->capacity * 2u;
        items = (QwMdSpan *)realloc(list->items, capacity * sizeof(QwMdSpan));
        if (items == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        list->items = items;
        list->capacity = capacity;
    }
    list->items[list->count].offset = offset;
    list->items[list->count].length = length;
    list->count++;
    return QW_STATUS_OK;
}

/* Splits a table row on unescaped pipes, trimming every cell. */
static int qw_md_split_cells(const char *text, size_t length,
                             QwMdSpanList *out_cells) {
    size_t offset = 0;
    size_t trimmed = 0;
    size_t start;
    size_t end;
    size_t index;
    size_t cell_start;

    qw_md_trim(text, length, &offset, &trimmed);
    if (trimmed == 0) {
        return QW_STATUS_OK;
    }
    start = offset;
    end = offset + trimmed;
    if (text[start] == '|') {
        start++;
    }
    if (end > start && text[end - 1] == '|') {
        end--;
    }
    index = start;
    cell_start = start;
    while (index <= end) {
        int split = 0;
        if (index == end) {
            split = 1;
        } else if (text[index] == '\\' && index + 1 < end) {
            index += 2;
            continue;
        } else if (text[index] == '|') {
            split = 1;
        }
        if (split) {
            size_t cell_offset = 0;
            size_t cell_length = 0;
            int status;
            qw_md_trim(text + cell_start, index - cell_start, &cell_offset,
                       &cell_length);
            status = qw_md_span_list_push(out_cells, cell_start + cell_offset,
                                          cell_length);
            if (status != QW_STATUS_OK) {
                return status;
            }
            cell_start = index + 1;
        }
        index++;
    }
    return QW_STATUS_OK;
}

/* ---------------------------------------------------------- line split --- */

static int qw_md_split_lines(const uint8_t *data, size_t size,
                             QwMdLine **out_lines, size_t *out_count) {
    QwMdLine *lines;
    size_t count = 0;
    size_t start = 0;
    size_t index;
    size_t line = 0;

    for (index = 0; index < size; index++) {
        if (data[index] == '\n') {
            count++;
            start = index + 1;
        }
    }
    if (start < size) {
        count++;
    }
    lines = (QwMdLine *)calloc(count == 0 ? 1u : count, sizeof(QwMdLine));
    if (lines == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    start = 0;
    for (index = 0; index < size; index++) {
        if (data[index] == '\n') {
            lines[line].text = (const char *)(data + start);
            lines[line].length = index - start;
            line++;
            start = index + 1;
        }
    }
    if (start < size) {
        lines[line].text = (const char *)(data + start);
        lines[line].length = size - start;
        line++;
    }
    *out_lines = lines;
    *out_count = line;
    return QW_STATUS_OK;
}

/* --------------------------------------------------------- status/base --- */

static int qw_md_fail(QwMdCtx *ctx, QwStatus status, const char *code,
                      const char *message) {
    if (ctx->report != NULL) {
        qw_report_add_error(ctx->report, status, code, message);
    }
    return (int)status;
}

QW_TXT_LOCAL int qw_md_out_of_memory(QwMdCtx *ctx) {
    return qw_md_fail(ctx, QW_STATUS_ERR_OUT_OF_MEMORY, "md/out_of_memory",
                      "cannot allocate the Markdown document");
}

QW_TXT_LOCAL int qw_md_depth_fail(QwMdCtx *ctx) {
    return qw_md_fail(ctx, QW_STATUS_ERR_RESOURCE_LIMIT, "md/depth_budget",
                      "the Markdown document exceeds the configured nesting "
                      "depth");
}

QW_TXT_LOCAL void qw_md_warn(QwMdCtx *ctx, const char *code, const char *message,
                       size_t line_number) {
    char location[64];
    if (ctx->report == NULL) {
        return;
    }
    snprintf(location, sizeof(location), "line %llu",
             (unsigned long long)line_number);
    (void)qw_report_add_warning(ctx->report, code, message, location);
}

QW_TXT_LOCAL void qw_md_repair(QwMdCtx *ctx, QwRepairLevel level,
                         QwDamageKind damage, const char *code,
                         const char *detail) {
    if (ctx->report == NULL) {
        return;
    }
    (void)qw_report_add_repair_action(ctx->report, level, damage, code, detail,
                                      1.0, 1);
}

/* Cancellation is checked once per QW_MD_CANCEL_INTERVAL consumed lines. */
QW_TXT_LOCAL int qw_md_tick(QwMdCtx *ctx) {
    int cancelled;
    ctx->lines_scanned++;
    if ((ctx->lines_scanned % QW_MD_CANCEL_INTERVAL) != 0u) {
        return QW_STATUS_OK;
    }
    if (ctx->options == NULL || ctx->options->cancel == NULL) {
        return QW_STATUS_OK;
    }
    cancelled = ctx->options->cancel(ctx->options->cancel_context);
    if (cancelled == 0) {
        return QW_STATUS_OK;
    }
    return qw_md_fail(ctx, QW_STATUS_ERR_CANCELLED, "md/cancelled",
                      "the read was cancelled");
}

QW_TXT_LOCAL QwArena *qw_md_arena(QwMdCtx *ctx) {
    return qw_document_builder_arena(ctx->builder);
}

/* Copies a byte slice into the arena. Empty slices become "". */
QW_TXT_LOCAL char *qw_md_slice(QwArena *arena, const QwBuffer *buffer, size_t offset,
                         size_t length) {
    if (length == 0) {
        return qw_arena_strndup(arena, "", 0);
    }
    return qw_arena_strndup(arena, (const char *)buffer->data + offset, length);
}

QW_TXT_LOCAL void qw_md_reset_list(QwMdCtx *ctx) {
    ctx->list_depth = 0;
}

static int qw_md_list_level(QwMdCtx *ctx, size_t indent, int *out_level) {
    size_t *items;
    size_t capacity;
    while (ctx->list_depth > 0 &&
           indent < ctx->list_indents[ctx->list_depth - 1]) {
        ctx->list_depth--;
    }
    if (ctx->list_depth == 0 ||
        indent > ctx->list_indents[ctx->list_depth - 1]) {
        if (ctx->list_depth == ctx->list_capacity) {
            capacity = ctx->list_capacity == 0 ? 8u : ctx->list_capacity * 2u;
            items = (size_t *)realloc(ctx->list_indents,
                                      capacity * sizeof(size_t));
            if (items == NULL) {
                return qw_md_out_of_memory(ctx);
            }
            ctx->list_indents = items;
            ctx->list_capacity = capacity;
        }
        ctx->list_indents[ctx->list_depth] = indent;
        ctx->list_depth++;
    }
    if ((uint64_t)ctx->list_depth > ctx->limits.max_depth) {
        return qw_md_depth_fail(ctx);
    }
    *out_level = (int)ctx->list_depth;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_md_new_block(QwMdCtx *ctx, QwBlockKind kind,
                           QwBlock **out_block) {
    QwBlock *block;
    if ((uint64_t)ctx->block_count >= ctx->limits.max_blocks) {
        return qw_md_fail(ctx, QW_STATUS_ERR_RESOURCE_LIMIT, "md/block_budget",
                          "the Markdown document exceeds the configured block "
                          "budget");
    }
    block = qw_flow_section_add_block(ctx->section, kind);
    if (block == NULL) {
        return qw_md_out_of_memory(ctx);
    }
    ctx->block_count++;
    *out_block = block;
    return QW_STATUS_OK;
}



static int qw_md_emit_runs(QwMdCtx *ctx, QwBlock *block,
                           const QwMdInline *inline_text) {
    QwArena *arena = qw_md_arena(ctx);
    size_t index;
    for (index = 0; index < inline_text->run_count; index++) {
        const QwMdRunSpec *spec = &inline_text->runs[index];
        QwRun *run;
        if (spec->text_length == 0) {
            continue;
        }
        run = qw_block_add_run(block);
        if (run == NULL) {
            return qw_md_out_of_memory(ctx);
        }
        run->text = qw_md_slice(arena, &inline_text->texts, spec->text_offset,
                                spec->text_length);
        if (run->text == NULL) {
            return qw_md_out_of_memory(ctx);
        }
        run->style.flags = spec->flags;
        /* An inline image contributes its alt text only; its URL is not a link. */
        if (spec->has_href && !spec->is_image) {
            run->href = qw_md_slice(arena, &inline_text->hrefs,
                                    spec->href_offset, spec->href_length);
            if (run->href == NULL) {
                return qw_md_out_of_memory(ctx);
            }
        }
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_md_block_inline(QwMdCtx *ctx, QwBlock *block, const char *text,
                              size_t length) {
    QwMdInline inline_text;
    int status;
    qw_md_inline_init(&inline_text);
    status = qw_md_inline_parse(&inline_text, text, length, 0, NULL, 0, 0);
    if (status == QW_STATUS_OK) {
        status = qw_md_emit_runs(ctx, block, &inline_text);
    }
    qw_md_inline_free(&inline_text);
    if (status != QW_STATUS_OK && status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        return qw_md_out_of_memory(ctx);
    }
    return status;
}

/* A paragraph whose only child is an image becomes a figure block. */
static int qw_md_paragraph(QwMdCtx *ctx, const char *text, size_t length) {
    QwMdInline inline_text;
    QwBlock *block = NULL;
    QwArena *arena = qw_md_arena(ctx);
    int status;

    qw_md_inline_init(&inline_text);
    status = qw_md_inline_parse(&inline_text, text, length, 0, NULL, 0, 0);
    if (status != QW_STATUS_OK) {
        qw_md_inline_free(&inline_text);
        return qw_md_out_of_memory(ctx);
    }
    if (inline_text.run_count == 1 && inline_text.runs[0].is_image) {
        const QwMdRunSpec *spec = &inline_text.runs[0];
        QwImage image;
        char *href = qw_md_slice(arena, &inline_text.hrefs, spec->href_offset,
                                 spec->has_href ? spec->href_length : 0);
        char *alt = qw_md_slice(arena, &inline_text.texts, spec->text_offset,
                                spec->text_length);
        if (href == NULL || alt == NULL) {
            qw_md_inline_free(&inline_text);
            return qw_md_out_of_memory(ctx);
        }
        memset(&image, 0, sizeof(image));
        image.href = href;
        image.alt = alt;
        status = qw_md_new_block(ctx, QW_BLOCK_FIGURE, &block);
        if (status == QW_STATUS_OK) {
            status = qw_block_set_figure(block, &image, NULL);
            if (status != QW_STATUS_OK) {
                status = qw_md_out_of_memory(ctx);
            }
        }
        qw_md_inline_free(&inline_text);
        return status;
    }
    status = qw_md_new_block(ctx, QW_BLOCK_PARAGRAPH, &block);
    if (status == QW_STATUS_OK) {
        status = qw_md_emit_runs(ctx, block, &inline_text);
    }
    qw_md_inline_free(&inline_text);
    return status;
}

static int qw_md_table_cell(QwMdCtx *ctx, QwCell *cell, const char *text,
                            size_t length, int is_header) {
    QwArena *arena = qw_md_arena(ctx);
    QwMdInline inline_text;
    QwBuffer plain;
    QwRun *runs = NULL;
    size_t run_count = 0;
    size_t index;
    int status;

    qw_md_inline_init(&inline_text);
    qw_buffer_init(&plain);
    status = qw_md_inline_parse(&inline_text, text, length, 0, NULL, 0, 0);
    if (status != QW_STATUS_OK) {
        goto done;
    }
    for (index = 0; index < inline_text.run_count; index++) {
        const QwMdRunSpec *spec = &inline_text.runs[index];
        if (spec->text_length == 0) {
            continue;
        }
        run_count++;
        if (qw_buffer_append(&plain, inline_text.texts.data + spec->text_offset,
                             spec->text_length) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto done;
        }
    }
    if (run_count > 0) {
        runs = (QwRun *)qw_arena_zalloc(arena, run_count * sizeof(QwRun),
                                        sizeof(void *));
        if (runs == NULL) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto done;
        }
    }
    {
        size_t target = 0;
        for (index = 0; index < inline_text.run_count; index++) {
            const QwMdRunSpec *spec = &inline_text.runs[index];
            if (spec->text_length == 0) {
                continue;
            }
            runs[target].text =
                qw_md_slice(arena, &inline_text.texts, spec->text_offset,
                            spec->text_length);
            if (runs[target].text == NULL) {
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
                goto done;
            }
            runs[target].style.flags = spec->flags;
            if (spec->has_href && !spec->is_image) {
                runs[target].href =
                    qw_md_slice(arena, &inline_text.hrefs, spec->href_offset,
                                spec->href_length);
                if (runs[target].href == NULL) {
                    status = QW_STATUS_ERR_OUT_OF_MEMORY;
                    goto done;
                }
            }
            target++;
        }
    }
    cell->is_header = is_header ? 1 : 0;
    cell->text = qw_md_slice(arena, &plain, 0, plain.size);
    if (cell->text == NULL) {
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        goto done;
    }
    cell->runs = runs;
    cell->run_count = run_count;
    status = QW_STATUS_OK;
done:
    qw_buffer_free(&plain);
    qw_md_inline_free(&inline_text);
    if (status != QW_STATUS_OK) {
        return qw_md_out_of_memory(ctx);
    }
    return status;
}

/* ---------------------------------------------------------------- fence --- */

static int qw_md_fence_open(const char *text, size_t length, char *out_char,
                            size_t *out_count, size_t *out_info_start,
                            size_t *out_info_length) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index = bytes;
    size_t count = 0;
    size_t info_start;
    size_t info_length;
    char marker;

    if (indent > 3 || index >= length) {
        return 0;
    }
    marker = text[index];
    if (marker != '`' && marker != '~') {
        return 0;
    }
    while (index < length && text[index] == marker) {
        count++;
        index++;
    }
    if (count < 3) {
        return 0;
    }
    info_start = index;
    info_length = length - index;
    while (info_length > 0 && qw_md_is_space(text[info_start + info_length - 1])) {
        info_length--;
    }
    while (info_length > 0 && qw_md_is_space(text[info_start])) {
        info_start++;
        info_length--;
    }
    if (marker == '`' &&
        memchr(text + info_start, '`', info_length) != NULL) {
        return 0;
    }
    *out_char = marker;
    *out_count = count;
    *out_info_start = info_start;
    *out_info_length = info_length;
    return 1;
}

QW_TXT_LOCAL int qw_md_fence_close(const char *text, size_t length, char marker,
                             size_t opening_count) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index = bytes;
    size_t count = 0;
    if (indent > 3) {
        return 0;
    }
    while (index < length && text[index] == marker) {
        count++;
        index++;
    }
    if (count < opening_count) {
        return 0;
    }
    while (index < length) {
        if (!qw_md_is_space(text[index])) {
            return 0;
        }
        index++;
    }
    return 1;
}

/* ---------------------------------------------------------------- lists --- */

static int qw_md_list_marker(const char *text, size_t length,
                             QwMdListMarker *out_marker) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index = bytes;

    memset(out_marker, 0, sizeof(*out_marker));
    out_marker->indent = indent;
    if (index >= length) {
        return 0;
    }
    if (text[index] == '-' || text[index] == '*' || text[index] == '+') {
        if (index + 1 < length && !qw_md_is_space(text[index + 1])) {
            return 0;
        }
        out_marker->ordered = 0;
        out_marker->bullet = text[index];
        out_marker->ordinal = 1;
        index++;
    } else if (text[index] >= '0' && text[index] <= '9') {
        size_t digits = 0;
        unsigned long value = 0;
        while (index + digits < length && text[index + digits] >= '0' &&
               text[index + digits] <= '9') {
            if (digits < 9) {
                value = value * 10ul + (unsigned long)(text[index + digits] - '0');
            }
            digits++;
        }
        if (digits == 0 || digits > 9) {
            return 0;
        }
        index += digits;
        if (index >= length || (text[index] != '.' && text[index] != ')')) {
            return 0;
        }
        if (index + 1 < length && !qw_md_is_space(text[index + 1])) {
            return 0;
        }
        out_marker->ordered = 1;
        out_marker->delimiter = text[index];
        out_marker->ordinal = value;
        index++;
    } else {
        return 0;
    }
    while (index < length && qw_md_is_space(text[index])) {
        index++;
    }
    out_marker->content_start = index;
    out_marker->content_length = length - index;
    return 1;
}

QW_TXT_LOCAL int qw_md_quote_start(const char *text, size_t length,
                             size_t *out_content_start) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index;
    if (indent > 3) {
        return 0;
    }
    if (bytes >= length || text[bytes] != '>') {
        return 0;
    }
    index = bytes + 1;
    if (index < length && qw_md_is_space(text[index])) {
        index++;
    }
    *out_content_start = index;
    return 1;
}

static int qw_md_starts_block(const char *text, size_t length) {
    QwMdListMarker marker;
    size_t first = 0;
    size_t second = 0;
    size_t third = 0;
    int level = 0;
    char fence_marker = 0;
    size_t fence_count = 0;
    size_t info_start = 0;
    size_t info_length = 0;

    if (qw_md_atx(text, length, &level, &first, &second)) {
        (void)first;
        (void)second;
        return 1;
    }
    if (qw_md_fence_open(text, length, &fence_marker, &fence_count,
                         &info_start, &info_length)) {
        (void)fence_marker;
        (void)fence_count;
        (void)info_start;
        (void)info_length;
        return 1;
    }
    if (qw_md_quote_start(text, length, &third)) {
        (void)third;
        return 1;
    }
    if (qw_md_list_marker(text, length, &marker)) {
        return 1;
    }
    if (qw_md_thematic_break(text, length)) {
        return 1;
    }
    return 0;
}

static int qw_md_parse_list_item(QwMdCtx *ctx,
                                 const QwMdListMarker *marker) {
    const QwMdLine *line = &ctx->lines[ctx->line_index];
    QwBuffer item;
    QwBlock *block = NULL;
    QwListInfo list;
    QwArena *arena = qw_md_arena(ctx);
    size_t scan = ctx->line_index + 1;
    int level = 0;
    int status;

    qw_buffer_init(&item);
    memset(&list, 0, sizeof(list));
    status = qw_md_list_level(ctx, marker->indent, &level);
    if (status != QW_STATUS_OK) {
        goto done;
    }
    {
        size_t offset = 0;
        size_t trimmed = 0;
        qw_md_trim(line->text + marker->content_start, marker->content_length,
                   &offset, &trimmed);
        if (trimmed > 0 &&
            qw_buffer_append(&item, line->text + marker->content_start + offset,
                             trimmed) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto done;
        }
    }
    while (scan < ctx->line_count) {
        const QwMdLine *continuation = &ctx->lines[scan];
        size_t bytes = 0;
        size_t indent;
        size_t offset = 0;
        size_t trimmed = 0;
        QwMdListMarker nested;
        if (qw_md_is_blank(continuation->text, continuation->length)) {
            break;
        }
        if (qw_md_starts_block(continuation->text, continuation->length)) {
            break;
        }
        if (qw_md_list_marker(continuation->text, continuation->length,
                              &nested)) {
            break;
        }
        indent = qw_md_indent(continuation->text, continuation->length,
                              &bytes);
        if (indent <= marker->indent) {
            break;
        }
        qw_md_trim(continuation->text + bytes, continuation->length - bytes,
                   &offset, &trimmed);
        if (trimmed > 0) {
            if (item.size > 0 &&
                qw_buffer_append(&item, " ", 1) != QW_STATUS_OK) {
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
                goto done;
            }
            if (qw_buffer_append(&item, continuation->text + bytes + offset,
                                 trimmed) != QW_STATUS_OK) {
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
                goto done;
            }
        }
        scan++;
        status = qw_md_tick(ctx);
        if (status != QW_STATUS_OK) {
            goto done;
        }
    }
    ctx->line_index = scan;
    list.kind = marker->ordered ? QW_LIST_ORDERED : QW_LIST_UNORDERED;
    list.level = level;
    list.ordinal = marker->ordered ? (size_t)marker->ordinal : 1;
    if (marker->ordered) {
        list.marker = qw_arena_printf(arena, "%lu%c", marker->ordinal,
                                      marker->delimiter);
    } else {
        list.marker = qw_arena_printf(arena, "%c", marker->bullet);
    }
    if (list.marker == NULL) {
        status = qw_md_out_of_memory(ctx);
        goto done;
    }
    status = qw_md_new_block(ctx, QW_BLOCK_LIST, &block);
    if (status != QW_STATUS_OK) {
        goto done;
    }
    block->list = list;
    status = qw_md_block_inline(ctx, block, (const char *)item.data,
                                item.size);
    if (status == QW_STATUS_OK) {
        status = qw_md_tick(ctx);
    }
done:
    qw_buffer_free(&item);
    return status;
}

/* ------------------------------------------------------------ paragraphs --- */

static int qw_md_paragraph_lines(QwMdCtx *ctx) {
    QwBuffer text;
    size_t scan = ctx->line_index;
    int first = 1;
    int previous_hard = 0;
    int heading_level = 0;
    int status = QW_STATUS_OK;

    qw_md_reset_list(ctx);
    qw_buffer_init(&text);
    while (scan < ctx->line_count) {
        const QwMdLine *line = &ctx->lines[scan];
        size_t content_end;
        size_t content_start = 0;
        size_t content_length;
        int hard = 0;

        if (qw_md_is_blank(line->text, line->length)) {
            break;
        }
        if (qw_md_setext(line->text, line->length, &heading_level)) {
            if (!first) {
                scan++;
                status = qw_md_tick(ctx);
                break;
            }
            heading_level = 0;
        }
        if (!first && qw_md_starts_block(line->text, line->length)) {
            break;
        }
        content_end = line->length;
        {
            size_t spaces = 0;
            size_t backward = content_end;
            while (backward > 0 && line->text[backward - 1] == ' ') {
                backward--;
                spaces++;
            }
            if (spaces >= 2) {
                hard = 1;
            }
        }
        while (content_end > 0 &&
               qw_md_is_space(line->text[content_end - 1])) {
            content_end--;
        }
        if (content_end > 0 && line->text[content_end - 1] == '\\') {
            size_t backslashes = 0;
            size_t backward = content_end;
            while (backward > 0 && line->text[backward - 1] == '\\') {
                backslashes++;
                backward--;
            }
            if ((backslashes % 2u) == 1u) {
                hard = 1;
                content_end--;
            }
        }
        while (content_start < content_end &&
               qw_md_is_space(line->text[content_start])) {
            content_start++;
        }
        content_length = content_end - content_start;
        if (!first &&
            qw_buffer_append(&text, previous_hard ? "\n" : " ", 1) !=
                QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        if (content_length > 0 &&
            qw_buffer_append(&text, line->text + content_start,
                             content_length) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        previous_hard = hard;
        first = 0;
        scan++;
        status = qw_md_tick(ctx);
        if (status != QW_STATUS_OK) {
            break;
        }
    }
    ctx->line_index = scan;
    if (status == QW_STATUS_OK && heading_level > 0) {
        QwBlock *block = NULL;
        status = qw_md_new_block(ctx, QW_BLOCK_HEADING, &block);
        if (status == QW_STATUS_OK) {
            block->heading_level = heading_level;
            status = qw_md_block_inline(ctx, block, (const char *)text.data,
                                        text.size);
        }
    } else if (status == QW_STATUS_OK && text.size > 0) {
        status = qw_md_paragraph(ctx, (const char *)text.data, text.size);
    }
    if (status != QW_STATUS_OK &&
        status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        status = qw_md_out_of_memory(ctx);
    }
    qw_buffer_free(&text);
    return status;
}

/* --------------------------------------------------------------- tables --- */

static int qw_md_table_delimiter(const char *text, size_t length,
                                 size_t *out_columns) {
    QwMdSpanList cells;
    size_t index;
    int status;
    qw_md_span_list_init(&cells);
    status = qw_md_split_cells(text, length, &cells);
    if (status != QW_STATUS_OK) {
        qw_md_span_list_free(&cells);
        return status;
    }
    if (cells.count == 0) {
        qw_md_span_list_free(&cells);
        return 0;
    }
    for (index = 0; index < cells.count; index++) {
        const QwMdSpan *cell = &cells.items[index];
        const char *cell_text = text + cell->offset;
        size_t cell_length = cell->length;
        size_t position = 0;
        size_t dashes = 0;
        if (cell_length == 0) {
            qw_md_span_list_free(&cells);
            return 0;
        }
        if (cell_text[position] == ':') {
            position++;
        }
        while (position < cell_length && cell_text[position] == '-') {
            dashes++;
            position++;
        }
        if (dashes == 0) {
            qw_md_span_list_free(&cells);
            return 0;
        }
        if (position < cell_length && cell_text[position] == ':') {
            position++;
        }
        if (position != cell_length) {
            qw_md_span_list_free(&cells);
            return 0;
        }
    }
    *out_columns = cells.count;
    qw_md_span_list_free(&cells);
    return 1;
}

static int qw_md_table_start(QwMdCtx *ctx, size_t *out_columns) {
    const QwMdLine *header;
    QwMdSpanList header_cells;
    size_t columns = 0;
    int status;

    if (ctx->line_index + 1u >= ctx->line_count) {
        return 0;
    }
    header = &ctx->lines[ctx->line_index];
    if (!qw_md_has_pipe(header->text, header->length)) {
        return 0;
    }
    status = qw_md_table_delimiter(ctx->lines[ctx->line_index + 1].text,
                                   ctx->lines[ctx->line_index + 1].length,
                                   &columns);
    if (status < 0) {
        return status;
    }
    if (status == 0) {
        return 0;
    }
    qw_md_span_list_init(&header_cells);
    status = qw_md_split_cells(header->text, header->length, &header_cells);
    if (status != QW_STATUS_OK) {
        qw_md_span_list_free(&header_cells);
        return status;
    }
    if (header_cells.count != columns) {
        qw_md_span_list_free(&header_cells);
        return 0;
    }
    qw_md_span_list_free(&header_cells);
    *out_columns = columns;
    return 1;
}

static int qw_md_parse_table(QwMdCtx *ctx, size_t columns) {
    QwBlock *block = NULL;
    QwMdSpanList header_cells;
    size_t header_line = ctx->line_index;
    size_t scan;
    size_t row_count = 0;
    size_t row_index;
    size_t column;
    int status;

    qw_md_reset_list(ctx);
    qw_md_span_list_init(&header_cells);
    status = qw_md_split_cells(ctx->lines[header_line].text,
                               ctx->lines[header_line].length, &header_cells);
    if (status != QW_STATUS_OK) {
        qw_md_span_list_free(&header_cells);
        return qw_md_out_of_memory(ctx);
    }
    scan = header_line + 2u;
    while (scan < ctx->line_count) {
        const QwMdLine *row = &ctx->lines[scan];
        if (qw_md_is_blank(row->text, row->length)) {
            break;
        }
        if (!qw_md_has_pipe(row->text, row->length)) {
            break;
        }
        if (qw_md_starts_block(row->text, row->length)) {
            break;
        }
        row_count++;
        scan++;
    }
    status = qw_md_new_block(ctx, QW_BLOCK_TABLE, &block);
    if (status == QW_STATUS_OK) {
        status = qw_block_init_table(block, row_count + 1u, columns, 1);
        if (status == QW_STATUS_ERR_RESOURCE_LIMIT) {
            status = qw_md_fail(ctx, QW_STATUS_ERR_RESOURCE_LIMIT,
                                "md/block_budget",
                                "the Markdown table is too large");
        } else if (status != QW_STATUS_OK) {
            status = qw_md_out_of_memory(ctx);
        }
    }
    if (status == QW_STATUS_OK) {
        for (column = 0; column < columns; column++) {
            QwCell *cell = qw_table_cell(block, 0, column);
            QwMdSpan span;
            if (column < header_cells.count) {
                span = header_cells.items[column];
            } else {
                span.offset = 0;
                span.length = 0;
            }
            if (cell != NULL) {
                status = qw_md_table_cell(
                    ctx, cell, ctx->lines[header_line].text + span.offset,
                    span.length, 1);
            } else {
                status = qw_md_out_of_memory(ctx);
            }
            if (status != QW_STATUS_OK) {
                break;
            }
        }
    }
    for (row_index = 0; status == QW_STATUS_OK && row_index < row_count;
         row_index++) {
        const QwMdLine *row = &ctx->lines[header_line + 2u + row_index];
        QwMdSpanList cells;
        qw_md_span_list_init(&cells);
        status = qw_md_split_cells(row->text, row->length, &cells);
        if (status != QW_STATUS_OK) {
            qw_md_span_list_free(&cells);
            status = qw_md_out_of_memory(ctx);
            break;
        }
        for (column = 0; column < columns; column++) {
            QwCell *cell = qw_table_cell(block, row_index + 1u, column);
            QwMdSpan span;
            if (column < cells.count) {
                span = cells.items[column];
            } else {
                span.offset = 0;
                span.length = 0;
            }
            if (cell != NULL) {
                status = qw_md_table_cell(ctx, cell, row->text + span.offset,
                                          span.length, 0);
            } else {
                status = qw_md_out_of_memory(ctx);
            }
            if (status != QW_STATUS_OK) {
                break;
            }
        }
        qw_md_span_list_free(&cells);
    }
    if (status == QW_STATUS_OK) {
        ctx->line_index = scan;
        {
            size_t consumed;
            for (consumed = header_line; consumed < scan; consumed++) {
                status = qw_md_tick(ctx);
                if (status != QW_STATUS_OK) {
                    break;
                }
            }
        }
    }
    qw_md_span_list_free(&header_cells);
    return status;
}

/* --------------------------------------------------------------- parse --- */

static int qw_md_parse_next(QwMdCtx *ctx) {
    const QwMdLine *line;
    QwMdListMarker marker;
    char fence_marker = 0;
    size_t fence_count = 0;
    size_t info_start = 0;
    size_t info_length = 0;
    size_t heading_start = 0;
    size_t heading_length = 0;
    size_t quote_start = 0;
    size_t table_columns = 0;
    size_t indent_bytes = 0;
    int heading_level = 0;
    int table;
    int status;

    if (ctx->line_index >= ctx->line_count) {
        return QW_STATUS_OK;
    }
    line = &ctx->lines[ctx->line_index];
    if (qw_md_is_blank(line->text, line->length)) {
        ctx->line_index++;
        return qw_md_tick(ctx);
    }
    if (qw_md_atx(line->text, line->length, &heading_level, &heading_start,
                  &heading_length)) {
        QwBlock *block = NULL;
        qw_md_reset_list(ctx);
        status = qw_md_new_block(ctx, QW_BLOCK_HEADING, &block);
        if (status != QW_STATUS_OK) {
            return status;
        }
        block->heading_level = heading_level;
        ctx->line_index++;
        status = qw_md_block_inline(ctx, block, line->text + heading_start,
                                    heading_length);
        if (status != QW_STATUS_OK) {
            return status;
        }
        return qw_md_tick(ctx);
    }
    if (qw_md_fence_open(line->text, line->length, &fence_marker,
                         &fence_count, &info_start, &info_length)) {
        return qw_md_parse_fence(ctx, fence_marker, fence_count, info_start,
                                 info_length);
    }
    if (qw_md_thematic_break(line->text, line->length)) {
        return qw_md_parse_hr(ctx);
    }
    if (qw_md_quote_start(line->text, line->length, &quote_start)) {
        (void)quote_start;
        return qw_md_parse_quote(ctx);
    }
    if (qw_md_list_marker(line->text, line->length, &marker)) {
        return qw_md_parse_list_item(ctx, &marker);
    }
    if (qw_md_indent(line->text, line->length, &indent_bytes) >= 4u) {
        return qw_md_parse_indented_code(ctx);
    }
    table = qw_md_table_start(ctx, &table_columns);
    if (table == 1) {
        return qw_md_parse_table(ctx, table_columns);
    }
    if (table < 0) {
        return table;
    }
    if (qw_md_html_line(line->text, line->length)) {
        return qw_md_parse_html_block(ctx);
    }
    return qw_md_paragraph_lines(ctx);
}

/* ---------------------------------------------------------------- read --- */

static int qw_markdown_read(const QwProvider *provider, QwSource *source,
                            const QwReadOptions *options,
                            QwDocumentBuilder *builder, QwReport *report) {
    QwBuffer raw;
    QwBuffer decoded;
    QwMdLine *lines = NULL;
    size_t line_count = 0;
    QwMdCtx ctx;
    QwSection *section;
    size_t start = 0;
    int repair_level =
        options != NULL ? options->repair_level : (int)QW_REPAIR_NONE;
    int status;

    (void)provider;
    qw_document_builder_set_provenance_confidence(builder, 0.95, 1);
    qw_buffer_init(&raw);
    qw_buffer_init(&decoded);
    status = qw_text_read_source(source, options, &raw, report, "md");
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }
    status = qw_text_decode_utf8(raw.data, raw.size, repair_level, &decoded,
                                 report, "md");
    qw_buffer_free(&raw);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&decoded);
        return status;
    }
    decoded.size = qw_text_normalize_newlines(decoded.data, decoded.size);
    status = qw_md_split_lines(decoded.data, decoded.size, &lines, &line_count);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&decoded);
        if (report != NULL) {
            QwError error;
            qw_error_set(&error, QW_STATUS_ERR_OUT_OF_MEMORY, "md/out_of_memory",
                         "cannot allocate the Markdown line index");
            qw_report_set_error(report, &error);
        }
        return status;
    }
    section = qw_builder_add_flow_section(builder);
    if (section == NULL) {
        free(lines);
        qw_buffer_free(&decoded);
        if (report != NULL) {
            QwError error;
            qw_error_set(&error, QW_STATUS_ERR_OUT_OF_MEMORY, "md/out_of_memory",
                         "cannot allocate the Markdown flow section");
            qw_report_set_error(report, &error);
        }
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.lines = lines;
    ctx.line_count = line_count;
    ctx.builder = builder;
    ctx.section = section;
    ctx.report = report;
    ctx.options = options;
    qw_limits_init(&ctx.limits);
    if (options != NULL) {
        ctx.limits = options->limits;
    }
    qw_limits_apply_defaults(&ctx.limits);
    status = qw_md_front_matter(&ctx, &start);
    if (status == QW_STATUS_OK) {
        ctx.line_index = start;
        while (ctx.line_index < ctx.line_count) {
            status = qw_md_parse_next(&ctx);
            if (status != QW_STATUS_OK) {
                break;
            }
        }
    }
    free(ctx.list_indents);
    free(lines);
    qw_buffer_free(&decoded);
    return status;
}

/* ------------------------------------------------------------ descriptor -- */

static const char *const qw_markdown_targets[] = {"md"};

static const QwProvider qw_markdown_provider_descriptor = {
    "md",
    "1",
    qw_markdown_formats,
    1,
    qw_markdown_extensions,
    3,
    {QW_VIEW_MASK(QW_VIEW_FLOW), QW_TIER_T1, QW_QUALITY_A,
     QW_REPAIR_MASK_R1 | QW_REPAIR_MASK_R2, qw_markdown_read},
    {qw_markdown_targets, 1, QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_FEATURE_TEXT | QW_FEATURE_STYLE | QW_FEATURE_TABLE | QW_FEATURE_IMAGE |
         QW_FEATURE_LINK | QW_FEATURE_METADATA,
     QW_TIER_T1, QW_QUALITY_A, qw_markdown_write},
    {0, 0, 0, 0, 0, 0, 0},
    {"corpus/quirewise-txt/md@1.0", qw_markdown_oracles, 2, "reports/quirewise-txt/md.json"},
    NULL,
    0};

const QwProvider *quirewise_markdown_provider(void) {
    return &qw_markdown_provider_descriptor;
}

QwStatus quirewise_markdown_register(QwError *error) {
    return qw_registry_register(&qw_markdown_provider_descriptor, error);
}
