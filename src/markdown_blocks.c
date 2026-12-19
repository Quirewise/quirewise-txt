/* Markdown block forms that carry inline content: ATX/setext headings, block
 * quotes and thematic breaks. */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "markdown_private.h"

/* ------------------------------------------------------------- headings --- */

QW_TXT_LOCAL int qw_md_atx(const char *text, size_t length, int *out_level,
                     size_t *out_text_start, size_t *out_text_length) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index = bytes;
    size_t hashes = 0;
    size_t start;
    size_t end;
    size_t hash_end;

    if (indent > 3) {
        return 0;
    }
    while (index < length && text[index] == '#') {
        hashes++;
        index++;
    }
    if (hashes == 0 || hashes > 6) {
        return 0;
    }
    if (index < length && !qw_md_is_space(text[index])) {
        return 0;
    }
    while (index < length && qw_md_is_space(text[index])) {
        index++;
    }
    start = index;
    end = length;
    while (end > start && qw_md_is_space(text[end - 1])) {
        end--;
    }
    hash_end = end;
    while (hash_end > start && text[hash_end - 1] == '#') {
        hash_end--;
    }
    if (hash_end < end &&
        (hash_end == start || qw_md_is_space(text[hash_end - 1]))) {
        end = hash_end;
        while (end > start && qw_md_is_space(text[end - 1])) {
            end--;
        }
    }
    *out_level = (int)hashes;
    *out_text_start = start;
    *out_text_length = end - start;
    return 1;
}

QW_TXT_LOCAL int qw_md_setext(const char *text, size_t length, int *out_level) {
    size_t offset = 0;
    size_t trimmed = 0;
    char marker;
    size_t index;
    qw_md_trim(text, length, &offset, &trimmed);
    if (trimmed == 0) {
        return 0;
    }
    marker = text[offset];
    if (marker != '=' && marker != '-') {
        return 0;
    }
    for (index = 1; index < trimmed; index++) {
        if (text[offset + index] != marker) {
            return 0;
        }
    }
    *out_level = marker == '=' ? 1 : 2;
    return 1;
}

QW_TXT_LOCAL int qw_md_thematic_break(const char *text, size_t length) {
    size_t bytes = 0;
    size_t indent = qw_md_indent(text, length, &bytes);
    size_t index;
    char marker = 0;
    size_t count = 0;
    if (indent > 3) {
        return 0;
    }
    for (index = bytes; index < length; index++) {
        char character = text[index];
        if (character == ' ' || character == '\t') {
            continue;
        }
        if (marker == 0) {
            if (character != '-' && character != '*' && character != '_') {
                return 0;
            }
            marker = character;
        }
        if (character != marker) {
            return 0;
        }
        count++;
    }
    return count >= 3;
}

/* -------------------------------------------------------------- quotes --- */

QW_TXT_LOCAL int qw_md_flush_quote(QwMdCtx *ctx, QwBuffer *paragraph) {
    QwBlock *block = NULL;
    int status;
    if (paragraph->size == 0) {
        return QW_STATUS_OK;
    }
    status = qw_md_new_block(ctx, QW_BLOCK_QUOTE, &block);
    if (status == QW_STATUS_OK) {
        status = qw_md_block_inline(ctx, block, (const char *)paragraph->data,
                                    paragraph->size);
    }
    paragraph->size = 0;
    return status;
}

QW_TXT_LOCAL int qw_md_parse_quote(QwMdCtx *ctx) {
    QwBuffer paragraph;
    int status;

    qw_md_reset_list(ctx);
    qw_buffer_init(&paragraph);
    status = QW_STATUS_OK;
    while (ctx->line_index < ctx->line_count) {
        const QwMdLine *line = &ctx->lines[ctx->line_index];
        size_t content_start = 0;
        size_t content_end;
        size_t nested = 0;
        size_t position;

        if (!qw_md_quote_start(line->text, line->length, &content_start)) {
            break;
        }
        content_end = line->length;
        while (content_end > content_start &&
               qw_md_is_space(line->text[content_end - 1])) {
            content_end--;
        }
        if (content_start >= content_end) {
            status = qw_md_flush_quote(ctx, &paragraph);
            if (status != QW_STATUS_OK) {
                break;
            }
        } else {
            position = content_start;
            while (position < content_end) {
                size_t next = 0;
                if (!qw_md_quote_start(line->text + position,
                                       content_end - position, &next)) {
                    break;
                }
                nested++;
                position += next;
            }
            if (nested > 0) {
                size_t offset = 0;
                size_t trimmed = 0;
                if (1u + nested > ctx->limits.max_depth) {
                    status = qw_md_depth_fail(ctx);
                    break;
                }
                qw_md_trim(line->text + position, content_end - position,
                           &offset, &trimmed);
                if (trimmed > 0) {
                    if (paragraph.size > 0 &&
                        qw_buffer_append(&paragraph, "\n", 1) != QW_STATUS_OK) {
                        status = QW_STATUS_ERR_OUT_OF_MEMORY;
                        break;
                    }
                    if (qw_buffer_append(&paragraph,
                                         line->text + position + offset,
                                         trimmed) != QW_STATUS_OK) {
                        status = QW_STATUS_ERR_OUT_OF_MEMORY;
                        break;
                    }
                }
            } else {
                size_t offset = 0;
                size_t trimmed = 0;
                qw_md_trim(line->text + content_start,
                           content_end - content_start, &offset, &trimmed);
                if (trimmed > 0) {
                    if (paragraph.size > 0 &&
                        qw_buffer_append(&paragraph, " ", 1) != QW_STATUS_OK) {
                        status = QW_STATUS_ERR_OUT_OF_MEMORY;
                        break;
                    }
                    if (qw_buffer_append(&paragraph,
                                         line->text + content_start + offset,
                                         trimmed) != QW_STATUS_OK) {
                        status = QW_STATUS_ERR_OUT_OF_MEMORY;
                        break;
                    }
                }
            }
        }
        ctx->line_index++;
        status = qw_md_tick(ctx);
        if (status != QW_STATUS_OK) {
            break;
        }
    }
    if (status == QW_STATUS_OK) {
        status = qw_md_flush_quote(ctx, &paragraph);
    }
    if (status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        status = qw_md_out_of_memory(ctx);
    }
    qw_buffer_free(&paragraph);
    return status;
}

/* ------------------------------------------------------- thematic break --- */

QW_TXT_LOCAL int qw_md_parse_hr(QwMdCtx *ctx) {
    QwBlock *block = NULL;
    int status;
    qw_md_reset_list(ctx);
    ctx->line_index++;
    status = qw_md_new_block(ctx, QW_BLOCK_HR, &block);
    if (status == QW_STATUS_OK) {
        status = qw_md_tick(ctx);
    }
    (void)block;
    return status;
}
