/* Markdown pass-through blocks: raw HTML blocks, fenced/indented code and
 * front matter, which are emitted verbatim rather than parsed as inlines. */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "markdown_private.h"

/* ------------------------------------------------------------ html block --- */

QW_TXT_LOCAL int qw_md_html_line(const char *text, size_t length) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index;
    char character;
    if (indent > 3 || bytes >= length || text[bytes] != '<') {
        return 0;
    }
    index = bytes + 1;
    if (index < length && text[index] == '/') {
        index++;
    }
    if (index >= length) {
        return 0;
    }
    character = text[index];
    if (!((character >= 'A' && character <= 'Z') ||
          (character >= 'a' && character <= 'z'))) {
        return 0;
    }
    while (index < length) {
        character = text[index];
        if ((character >= 'A' && character <= 'Z') ||
            (character >= 'a' && character <= 'z') ||
            (character >= '0' && character <= '9') || character == '-') {
            index++;
            continue;
        }
        return character == '>' || character == '/' || character == ' ' ||
               character == '\t';
    }
    return 0;
}

QW_TXT_LOCAL int qw_md_parse_html_block(QwMdCtx *ctx) {
    QwBuffer raw;
    QwBlock *block = NULL;
    size_t scan = ctx->line_index;
    int status;

    qw_md_reset_list(ctx);
    qw_buffer_init(&raw);
    status = QW_STATUS_OK;
    while (scan < ctx->line_count) {
        const QwMdLine *line = &ctx->lines[scan];
        if (qw_md_is_blank(line->text, line->length)) {
            break;
        }
        if (raw.size > 0 && qw_buffer_append(&raw, "\n", 1) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        if (qw_buffer_append(&raw, line->text, line->length) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        scan++;
        status = qw_md_tick(ctx);
        if (status != QW_STATUS_OK) {
            break;
        }
    }
    ctx->line_index = scan;
    if (status == QW_STATUS_OK) {
        status = qw_md_new_block(ctx, QW_BLOCK_PARAGRAPH, &block);
    }
    if (status == QW_STATUS_OK) {
        QwRun *run = qw_block_add_run(block);
        if (run == NULL) {
            status = qw_md_out_of_memory(ctx);
        } else {
            run->text = qw_md_slice(qw_md_arena(ctx), &raw, 0, raw.size);
            if (run->text == NULL) {
                status = qw_md_out_of_memory(ctx);
            }
        }
    }
    if (status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        status = qw_md_out_of_memory(ctx);
    }
    qw_buffer_free(&raw);
    return status;
}

/* ----------------------------------------------------------- code blocks --- */

QW_TXT_LOCAL int qw_md_parse_fence(QwMdCtx *ctx, char marker, size_t opening_count,
                             size_t info_start, size_t info_length) {
    const QwMdLine *line = NULL;
    QwBuffer content;
    QwBlock *block = NULL;
    char *language = NULL;
    size_t opening_line = ctx->line_index;
    size_t language_end = info_start;
    int closed = 0;
    int status;

    qw_md_reset_list(ctx);
    qw_buffer_init(&content);
    if (info_length > 0) {
        const char *info = ctx->lines[opening_line].text;
        while (language_end < info_start + info_length &&
               !qw_md_is_space(info[language_end])) {
            language_end++;
        }
        if (language_end > info_start) {
            language = qw_arena_strndup(qw_md_arena(ctx), info + info_start,
                                        language_end - info_start);
            if (language == NULL) {
                qw_buffer_free(&content);
                return qw_md_out_of_memory(ctx);
            }
        }
    }
    ctx->line_index = opening_line + 1;
    status = qw_md_tick(ctx);
    while (status == QW_STATUS_OK && ctx->line_index < ctx->line_count) {
        line = &ctx->lines[ctx->line_index];
        if (qw_md_fence_close(line->text, line->length, marker,
                              opening_count)) {
            closed = 1;
            ctx->line_index++;
            status = qw_md_tick(ctx);
            break;
        }
        if (qw_buffer_append(&content, line->text, line->length) !=
            QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        if (qw_buffer_append(&content, "\n", 1) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        ctx->line_index++;
        status = qw_md_tick(ctx);
    }
    if (status == QW_STATUS_OK) {
        status = qw_md_new_block(ctx, QW_BLOCK_CODE, &block);
    }
    if (status == QW_STATUS_OK) {
        block->language = language;
        if (content.size > 0) {
            QwRun *run = qw_block_add_run(block);
            if (run == NULL) {
                status = qw_md_out_of_memory(ctx);
            } else {
                run->text =
                    qw_md_slice(qw_md_arena(ctx), &content, 0, content.size);
                if (run->text == NULL) {
                    status = qw_md_out_of_memory(ctx);
                }
            }
        }
    }
    if (!closed && status == QW_STATUS_OK) {
        qw_md_warn(ctx, "md/unclosed_fence",
                   "fenced code block is not terminated", opening_line + 1);
        qw_md_repair(ctx, QW_REPAIR_R1, QW_DAMAGE_TRUNCATED, "md/close_fence",
                     "fenced code block runs to the end of the file");
    }
    if (status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        status = qw_md_out_of_memory(ctx);
    }
    qw_buffer_free(&content);
    return status;
}

QW_TXT_LOCAL int qw_md_parse_indented_code(QwMdCtx *ctx) {
    QwBuffer content;
    QwBlock *block = NULL;
    int status;

    qw_md_reset_list(ctx);
    qw_buffer_init(&content);
    status = QW_STATUS_OK;
    while (ctx->line_index < ctx->line_count) {
        const QwMdLine *line = &ctx->lines[ctx->line_index];
        size_t bytes = 0;
        size_t indent;
        size_t start;
        if (qw_md_is_blank(line->text, line->length)) {
            break;
        }
        indent = qw_md_indent(line->text, line->length, &bytes);
        if (indent < 4) {
            break;
        }
        start = qw_md_strip_indent(line->text + bytes, line->length - bytes, 4u);
        if (qw_buffer_append(&content, line->text + bytes + start,
                             line->length - bytes - start) != QW_STATUS_OK ||
            qw_buffer_append(&content, "\n", 1) != QW_STATUS_OK) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        ctx->line_index++;
        status = qw_md_tick(ctx);
        if (status != QW_STATUS_OK) {
            break;
        }
    }
    if (status == QW_STATUS_OK) {
        status = qw_md_new_block(ctx, QW_BLOCK_CODE, &block);
    }
    if (status == QW_STATUS_OK) {
        QwRun *run = qw_block_add_run(block);
        if (run == NULL) {
            status = qw_md_out_of_memory(ctx);
        } else {
            run->text = qw_md_slice(qw_md_arena(ctx), &content, 0, content.size);
            if (run->text == NULL) {
                status = qw_md_out_of_memory(ctx);
            }
        }
    }
    if (status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        status = qw_md_out_of_memory(ctx);
    }
    qw_buffer_free(&content);
    return status;
}

/* ---------------------------------------------------------- front matter --- */

QW_TXT_LOCAL int qw_md_front_matter(QwMdCtx *ctx, size_t *out_start) {
    size_t close = 0;
    size_t index;
    QwMetadata *metadata;
    QwArena *arena = qw_md_arena(ctx);
    int status;

    *out_start = 0;
    if (ctx->line_count == 0) {
        return QW_STATUS_OK;
    }
    {
        const QwMdLine *first = &ctx->lines[0];
        size_t offset = 0;
        size_t trimmed = 0;
        qw_md_trim(first->text, first->length, &offset, &trimmed);
        if (!qw_md_equals(first->text + offset, trimmed, "---")) {
            return QW_STATUS_OK;
        }
    }
    for (index = 1; index < ctx->line_count; index++) {
        const QwMdLine *line = &ctx->lines[index];
        size_t offset = 0;
        size_t trimmed = 0;
        qw_md_trim(line->text, line->length, &offset, &trimmed);
        if (qw_md_equals(line->text + offset, trimmed, "---")) {
            close = index;
            break;
        }
    }
    if (close == 0) {
        qw_md_warn(ctx, "md/unclosed_front_matter",
                   "YAML front matter is not terminated", 1);
        return QW_STATUS_OK;
    }
    metadata = qw_document_builder_metadata(ctx->builder);
    for (index = 1; index < close; index++) {
        const QwMdLine *line = &ctx->lines[index];
        size_t line_offset = 0;
        size_t line_length = 0;
        size_t key_end;
        size_t key_offset = 0;
        size_t key_length = 0;
        size_t value_offset = 0;
        size_t value_length = 0;

        qw_md_trim(line->text, line->length, &line_offset, &line_length);
        if (line_length == 0) {
            continue;
        }
        for (key_end = 0; key_end < line_length; key_end++) {
            if (line->text[line_offset + key_end] == ':') {
                break;
            }
        }
        if (key_end >= line_length) {
            continue;
        }
        qw_md_trim(line->text + line_offset, key_end, &key_offset, &key_length);
        qw_md_trim(line->text + line_offset + key_end + 1u,
                   line_length - key_end - 1u, &value_offset, &value_length);
        if (value_length >= 2 &&
            ((line->text[line_offset + key_end + 1u + value_offset] == '"' &&
              line->text[line_offset + key_end + 1u + value_offset +
                         value_length - 1u] == '"') ||
             (line->text[line_offset + key_end + 1u + value_offset] == '\'' &&
              line->text[line_offset + key_end + 1u + value_offset +
                         value_length - 1u] == '\''))) {
            value_offset++;
            value_length -= 2u;
        }
        if (value_length == 0) {
            continue;
        }
        {
            const char *key = line->text + line_offset + key_offset;
            const char *value = line->text + line_offset + key_end + 1u +
                                value_offset;
            if (metadata->title == NULL &&
                qw_md_key_equals(key, key_length, "title")) {
                metadata->title = qw_arena_strndup(arena, value, value_length);
            } else if (metadata->author == NULL &&
                       qw_md_key_equals(key, key_length, "author")) {
                metadata->author = qw_arena_strndup(arena, value, value_length);
            } else if (metadata->language == NULL &&
                       (qw_md_key_equals(key, key_length, "lang") ||
                        qw_md_key_equals(key, key_length, "language"))) {
                metadata->language =
                    qw_arena_strndup(arena, value, value_length);
            } else if (metadata->subject == NULL &&
                       qw_md_key_equals(key, key_length, "description")) {
                metadata->subject =
                    qw_arena_strndup(arena, value, value_length);
            }
        }
    }
    *out_start = close + 1u;
    for (index = 0; index <= close; index++) {
        status = qw_md_tick(ctx);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}
