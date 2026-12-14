#ifndef QW_MARKDOWN_PRIVATE_H
#define QW_MARKDOWN_PRIVATE_H

/* Shared Markdown reader state and the block/inline contracts used across the
 * reader's translation units. Package-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_TXT_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_TXT_LOCAL
#endif

#define QW_MD_CANCEL_INTERVAL 1024u
#define QW_MD_MAX_INLINE_DEPTH 64u

typedef struct QwMdLine {
    const char *text;
    size_t length;
} QwMdLine;

typedef struct QwMdSpan {
    size_t offset;
    size_t length;
} QwMdSpan;

typedef struct QwMdSpanList {
    QwMdSpan *items;
    size_t count;
    size_t capacity;
} QwMdSpanList;

typedef struct QwMdRunSpec {
    size_t text_offset;
    size_t text_length;
    size_t href_offset;
    size_t href_length;
    uint32_t flags;
    int has_href;
    int is_image;
} QwMdRunSpec;

typedef struct QwMdInline {
    QwBuffer texts;
    QwBuffer hrefs;
    QwMdRunSpec *runs;
    size_t run_count;
    size_t run_capacity;
} QwMdInline;

typedef struct QwMdCtx {
    const QwMdLine *lines;
    size_t line_count;
    size_t line_index;
    QwDocumentBuilder *builder;
    QwSection *section;
    QwReport *report;
    const QwReadOptions *options;
    QwLimits limits;
    size_t block_count;
    size_t *list_indents;
    size_t list_depth;
    size_t list_capacity;
    size_t lines_scanned;
} QwMdCtx;

QW_TXT_LOCAL int qw_md_is_space(char character);
QW_TXT_LOCAL int qw_md_is_alnum(char character);
QW_TXT_LOCAL int qw_md_is_escapable(char character);
QW_TXT_LOCAL void qw_md_trim(const char *text, size_t length, size_t *out_offset, size_t *out_length);
QW_TXT_LOCAL int qw_md_out_of_memory(QwMdCtx *ctx);
QW_TXT_LOCAL QwArena *qw_md_arena(QwMdCtx *ctx);
QW_TXT_LOCAL char *qw_md_slice(QwArena *arena, const QwBuffer *buffer, size_t offset, size_t length);
QW_TXT_LOCAL int qw_md_new_block(QwMdCtx *ctx, QwBlockKind kind, QwBlock **out_block);
QW_TXT_LOCAL int qw_md_inline_parse(QwMdInline *inline_text, const char *text, size_t length, uint32_t flags, const char *href, size_t href_length, unsigned depth);
QW_TXT_LOCAL int qw_md_parse_html_block(QwMdCtx *ctx);
QW_TXT_LOCAL int qw_md_parse_fence(QwMdCtx *ctx, char marker, size_t opening_count, size_t info_start, size_t info_length);
QW_TXT_LOCAL int qw_md_parse_indented_code(QwMdCtx *ctx);
QW_TXT_LOCAL int qw_md_front_matter(QwMdCtx *ctx, size_t *out_start);


/* Heading, block-quote and thematic-break forms. */
QW_TXT_LOCAL int qw_md_block_inline(QwMdCtx *ctx, QwBlock *block, const char *text, size_t length);
QW_TXT_LOCAL int qw_md_depth_fail(QwMdCtx *ctx);
QW_TXT_LOCAL size_t qw_md_indent(const char *text, size_t length, size_t *out_bytes);
QW_TXT_LOCAL int qw_md_quote_start(const char *text, size_t length, size_t *out_content_start);
QW_TXT_LOCAL void qw_md_reset_list(QwMdCtx *ctx);
QW_TXT_LOCAL int qw_md_tick(QwMdCtx *ctx);
QW_TXT_LOCAL int qw_md_atx(const char *text, size_t length, int *out_level, size_t *out_text_start, size_t *out_text_length);
QW_TXT_LOCAL int qw_md_flush_quote(QwMdCtx *ctx, QwBuffer *paragraph);
QW_TXT_LOCAL int qw_md_parse_hr(QwMdCtx *ctx);
QW_TXT_LOCAL int qw_md_parse_quote(QwMdCtx *ctx);
QW_TXT_LOCAL int qw_md_setext(const char *text, size_t length, int *out_level);
QW_TXT_LOCAL int qw_md_thematic_break(const char *text, size_t length);


QW_TXT_LOCAL int qw_md_equals(const char *text, size_t length, const char *literal);
QW_TXT_LOCAL int qw_md_fence_close(const char *text, size_t length, char marker, size_t opening_count);
QW_TXT_LOCAL int qw_md_is_blank(const char *text, size_t length);
QW_TXT_LOCAL int qw_md_key_equals(const char *text, size_t length, const char *literal);
QW_TXT_LOCAL void qw_md_repair(QwMdCtx *ctx, QwRepairLevel level, QwDamageKind damage, const char *code, const char *detail);
QW_TXT_LOCAL size_t qw_md_strip_indent(const char *text, size_t length, size_t columns);
QW_TXT_LOCAL void qw_md_warn(QwMdCtx *ctx, const char *code, const char *message, size_t line_number);

QW_TXT_LOCAL void qw_md_inline_init(QwMdInline *inline_text);
QW_TXT_LOCAL void qw_md_inline_free(QwMdInline *inline_text);
QW_TXT_LOCAL int qw_md_html_line(const char *text, size_t length);

#endif /* QW_MARKDOWN_PRIVATE_H */
