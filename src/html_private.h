#ifndef QW_HTML_PRIVATE_H
#define QW_HTML_PRIVATE_H

/* Shared HTML reader vocabulary and tokenizer contracts. Package-internal,
 * not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_TXT_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_TXT_LOCAL
#endif

#define QW_HTML_MAX_ATTRS 16
#define QW_HTML_ENTITY_MAX 32

typedef enum QwHtmlTag {
    QW_HTML_TAG_UNKNOWN = 0,
    QW_HTML_TAG_A,
    QW_HTML_TAG_ADDRESS,
    QW_HTML_TAG_AREA,
    QW_HTML_TAG_ARTICLE,
    QW_HTML_TAG_ASIDE,
    QW_HTML_TAG_B,
    QW_HTML_TAG_BASE,
    QW_HTML_TAG_BLOCKQUOTE,
    QW_HTML_TAG_BODY,
    QW_HTML_TAG_BR,
    QW_HTML_TAG_CAPTION,
    QW_HTML_TAG_CODE,
    QW_HTML_TAG_COL,
    QW_HTML_TAG_DD,
    QW_HTML_TAG_DEL,
    QW_HTML_TAG_DIV,
    QW_HTML_TAG_DT,
    QW_HTML_TAG_EM,
    QW_HTML_TAG_EMBED,
    QW_HTML_TAG_FIGCAPTION,
    QW_HTML_TAG_FIGURE,
    QW_HTML_TAG_FOOTER,
    QW_HTML_TAG_H1,
    QW_HTML_TAG_H2,
    QW_HTML_TAG_H3,
    QW_HTML_TAG_H4,
    QW_HTML_TAG_H5,
    QW_HTML_TAG_H6,
    QW_HTML_TAG_HEAD,
    QW_HTML_TAG_HEADER,
    QW_HTML_TAG_HR,
    QW_HTML_TAG_HTML,
    QW_HTML_TAG_I,
    QW_HTML_TAG_IMG,
    QW_HTML_TAG_INPUT,
    QW_HTML_TAG_LI,
    QW_HTML_TAG_LINK,
    QW_HTML_TAG_MAIN,
    QW_HTML_TAG_META,
    QW_HTML_TAG_NAV,
    QW_HTML_TAG_NOSCRIPT,
    QW_HTML_TAG_OL,
    QW_HTML_TAG_P,
    QW_HTML_TAG_PARAM,
    QW_HTML_TAG_PRE,
    QW_HTML_TAG_S,
    QW_HTML_TAG_SCRIPT,
    QW_HTML_TAG_SECTION,
    QW_HTML_TAG_SOURCE,
    QW_HTML_TAG_SPAN,
    QW_HTML_TAG_STRIKE,
    QW_HTML_TAG_STRONG,
    QW_HTML_TAG_STYLE,
    QW_HTML_TAG_SUB,
    QW_HTML_TAG_SUP,
    QW_HTML_TAG_TABLE,
    QW_HTML_TAG_TBODY,
    QW_HTML_TAG_TD,
    QW_HTML_TAG_TFOOT,
    QW_HTML_TAG_TH,
    QW_HTML_TAG_THEAD,
    QW_HTML_TAG_TITLE,
    QW_HTML_TAG_TR,
    QW_HTML_TAG_TRACK,
    QW_HTML_TAG_U,
    QW_HTML_TAG_UL,
    QW_HTML_TAG_WBR
} QwHtmlTag;

typedef struct QwHtmlTagName {
    const char *name;
    QwHtmlTag tag;
} QwHtmlTagName;

typedef enum QwHtmlTokenType {
    QW_HTML_TOKEN_NONE = 0,
    QW_HTML_TOKEN_TEXT,
    QW_HTML_TOKEN_START,
    QW_HTML_TOKEN_END,
    QW_HTML_TOKEN_COMMENT,
    QW_HTML_TOKEN_DECLARATION
} QwHtmlTokenType;

typedef struct QwHtmlAttr {
    const char *name;
    size_t name_length;
    const char *value;
    size_t value_length;
    int has_value;
} QwHtmlAttr;

typedef struct QwHtmlToken {
    QwHtmlTokenType type;
    QwHtmlTag tag;
    const char *text;
    size_t text_length;
    int self_closing;
    QwHtmlAttr attrs[QW_HTML_MAX_ATTRS];
    size_t attr_count;
} QwHtmlToken;

typedef struct QwHtmlCursor {
    const uint8_t *data;
    size_t size;
    size_t position;
    int truncated;
} QwHtmlCursor;

QW_TXT_LOCAL int qw_html_ci_equals(const char *text, size_t length, const char *expected);
QW_TXT_LOCAL int qw_html_ci_match_at(const uint8_t *data, size_t size, size_t position, const char *needle);
QW_TXT_LOCAL int qw_html_collapse(QwBuffer *out, const uint8_t *data, size_t length);
QW_TXT_LOCAL int qw_html_decode_entities(QwBuffer *out, const uint8_t *data, size_t length);
QW_TXT_LOCAL int qw_html_entity_append(QwBuffer *out, const char *name, size_t length);
QW_TXT_LOCAL const QwHtmlAttr *qw_html_find_attr(const QwHtmlToken *token, const char *name);
QW_TXT_LOCAL int qw_html_is_alpha(uint8_t byte);
QW_TXT_LOCAL int qw_html_is_name_byte(uint8_t byte);
QW_TXT_LOCAL int qw_html_is_space(uint8_t byte);
QW_TXT_LOCAL uint8_t qw_html_lower(uint8_t byte);
QW_TXT_LOCAL char *qw_html_memdup_text(const char *data, size_t length);
QW_TXT_LOCAL int qw_html_next_token(QwHtmlCursor *cursor, QwHtmlToken *token);
QW_TXT_LOCAL size_t qw_html_parse_number(const char *text, size_t length, size_t fallback, size_t maximum);
QW_TXT_LOCAL const char *qw_html_raw_text_name(QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_skip_raw_element(QwHtmlCursor *cursor, const char *name);
QW_TXT_LOCAL uint32_t qw_html_tag_format_bits(QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_tag_heading_level(QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_tag_is_paragraph(QwHtmlTag tag);
QW_TXT_LOCAL QwHtmlTag qw_html_tag_lookup(const uint8_t *data, size_t length);
QW_TXT_LOCAL int qw_html_text_has_content(const uint8_t *data, size_t length);
QW_TXT_LOCAL void qw_html_token_clear(QwHtmlToken *token);

#define QW_HTML_MAX_FORMATS 64
#define QW_HTML_MAX_LINKS 64
#define QW_HTML_MAX_LISTS 128
#define QW_HTML_MARKER_SIZE 24
#define QW_HTML_LANGUAGE_SIZE 32
#define QW_HTML_MAX_SPAN 1024
#define QW_HTML_MAX_TABLE_COLUMNS 1024
#define QW_HTML_MAX_TABLE_CELLS 1000000
#define QW_HTML_TOKEN_CANCEL_INTERVAL 1024u

typedef struct QwHtmlPendingRun {
    QwBuffer text;
    uint32_t style;
    char *href;
} QwHtmlPendingRun;

typedef struct QwHtmlRunList {
    QwHtmlPendingRun *items;
    size_t count;
    size_t capacity;
    int has_content;
    int last_space;
} QwHtmlRunList;

typedef struct QwHtmlFormatFrame {
    QwHtmlTag tag;
    uint32_t bits;
} QwHtmlFormatFrame;

typedef struct QwHtmlLinkFrame {
    char *href;
} QwHtmlLinkFrame;

typedef struct QwHtmlListInfo {
    QwListKind kind;
    int level;
    size_t ordinal;
    char marker[QW_HTML_MARKER_SIZE];
} QwHtmlListInfo;

typedef struct QwHtmlElement {
    QwHtmlTag tag;
    int quote_pushed;
    int list_pushed;
    QwHtmlListInfo list;
} QwHtmlElement;

typedef struct QwHtmlListState {
    QwListKind kind;
    size_t items;
} QwHtmlListState;

typedef struct QwHtmlBlockState {
    int active;
    QwBlockKind kind;
    int heading_level;
    int separator_pending;
    QwListInfo list;
    char marker[QW_HTML_MARKER_SIZE];
    QwHtmlRunList runs;
} QwHtmlBlockState;

typedef struct QwHtmlCellBuffer {
    size_t row;
    size_t column;
    size_t row_span;
    size_t column_span;
    int is_header;
    QwHtmlRunList runs;
} QwHtmlCellBuffer;

typedef struct QwHtmlTableState {
    int depth;
    size_t row_count;
    size_t row_index;
    size_t row_element;
    int in_row;
    int in_cell;
    size_t cell_element;
    size_t cell_index;
    int has_header;
    QwHtmlCellBuffer *cells;
    size_t cell_count;
    size_t capacity;
} QwHtmlTableState;

typedef struct QwHtmlReader {
    QwDocumentBuilder *builder;
    QwArena *arena;
    QwSection *section;
    QwReport *report;
    const QwReadOptions *options;
    QwLimits limits;
    QwHtmlCursor cursor;
    QwHtmlToken token;

    QwHtmlElement *stack;
    size_t stack_count;
    size_t stack_capacity;

    QwHtmlFormatFrame formats[QW_HTML_MAX_FORMATS];
    size_t format_count;
    QwHtmlLinkFrame links[QW_HTML_MAX_LINKS];
    size_t link_count;

    size_t head_open;
    int capturing_title;
    QwBuffer title_text;
    int capturing_caption;
    QwBuffer caption_text;
    int figure_depth;
    char *pending_caption;
    QwImage pending_image;
    int pending_image_valid;

    int in_pre;
    int pre_skip_newline;
    QwBuffer pre_text;
    char pre_language[QW_HTML_LANGUAGE_SIZE];
    int has_pre_language;

    int quote_depth;

    QwHtmlListState lists[QW_HTML_MAX_LISTS];
    int list_depth;

    QwHtmlBlockState block;
    QwHtmlTableState table;

    QwBuffer scratch;

    size_t blocks_emitted;
    size_t token_count;
    int charset_warned;

    QwHtmlElement pending_element;
    int suppress_push;
} QwHtmlReader;

QW_TXT_LOCAL int qw_html_append_text(QwHtmlReader *reader, const uint8_t *data, size_t length);
QW_TXT_LOCAL int qw_html_charset_is_utf8(const char *text, size_t length);
QW_TXT_LOCAL void qw_html_check_charset(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL int qw_html_close_element(QwHtmlReader *reader, size_t index);
QW_TXT_LOCAL int qw_html_close_open_head(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_close_open_paragraph(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_close_tag(QwHtmlReader *reader, QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_emit_code(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_emit_hr(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_emit_pending_figure(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_extract_charset(const char *text, size_t length, char *out, size_t out_size, size_t *out_length);
QW_TXT_LOCAL int qw_html_fill_cell(QwHtmlReader *reader, QwCell *cell, QwHtmlCellBuffer *buffer);
QW_TXT_LOCAL int qw_html_handle_blockquote_start(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_handle_br(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_handle_figure_end(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_handle_figure_start(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_handle_hr(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_handle_image(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL int qw_html_handle_li_start(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_handle_list_start(QwHtmlReader *reader, QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_handle_pre_start(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL int qw_html_handle_start_heading(QwHtmlReader *reader, QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_handle_start_paragraph(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_image_capture(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL void qw_html_image_reset(QwHtmlReader *reader);
QW_TXT_LOCAL void qw_html_meta_metadata(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL int qw_html_on_end_tag(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL int qw_html_on_start_tag(QwHtmlReader *reader, const QwHtmlToken *token);
QW_TXT_LOCAL void qw_html_parse_language(QwHtmlReader *reader, const QwHtmlAttr *attr);
QW_TXT_LOCAL int qw_html_table_add_cell(QwHtmlReader *reader, const QwHtmlToken *token, int is_header);
QW_TXT_LOCAL void qw_html_table_clear(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_table_emit(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_table_start(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_table_start_row(QwHtmlReader *reader);


QW_TXT_LOCAL int qw_html_append_inline(QwHtmlReader *reader, QwHtmlRunList *list, const uint8_t *data, size_t length);
QW_TXT_LOCAL int qw_html_append_separator(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_assign_metadata_attr(QwHtmlReader *reader, const char **slot, const QwHtmlAttr *attr);
QW_TXT_LOCAL int qw_html_attr_dup_heap(QwHtmlReader *reader, const QwHtmlAttr *attr, int collapse, char **out);
QW_TXT_LOCAL int qw_html_begin_block(QwHtmlReader *reader, QwBlockKind kind);
QW_TXT_LOCAL int qw_html_boundary(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_budget_fail(QwHtmlReader *reader, const char *code, const char *message);
QW_TXT_LOCAL const char *qw_html_current_href(const QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_ensure_flow_block(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_finalize_caption(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_finalize_title(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_finish_scope(QwHtmlReader *reader, int flatten);
QW_TXT_LOCAL int qw_html_flush_block(QwHtmlReader *reader);
QW_TXT_LOCAL QwHtmlElement *qw_html_inner_list_item(QwHtmlReader *reader);
QW_TXT_LOCAL void qw_html_pop_format(QwHtmlReader *reader, QwHtmlTag tag);
QW_TXT_LOCAL void qw_html_pop_link(QwHtmlReader *reader);
QW_TXT_LOCAL void qw_html_push_format(QwHtmlReader *reader, QwHtmlTag tag);
QW_TXT_LOCAL void qw_html_push_link(QwHtmlReader *reader, char *href);
QW_TXT_LOCAL int qw_html_run_list_append_forced(QwHtmlReader *reader, QwHtmlRunList *list, uint32_t style, const char *href, const char *bytes, size_t length);
QW_TXT_LOCAL int qw_html_run_list_bounds(const QwHtmlRunList *list, size_t *first, size_t *first_offset, size_t *last, size_t *last_end);
QW_TXT_LOCAL void qw_html_run_list_init(QwHtmlRunList *list);
QW_TXT_LOCAL void qw_html_run_list_reset(QwHtmlRunList *list);
QW_TXT_LOCAL uint32_t qw_html_style_flags(const QwHtmlReader *reader);
QW_TXT_LOCAL void qw_html_warn(QwHtmlReader *reader, const char *code, const char *message, const char *location);

#endif /* QW_HTML_PRIVATE_H */
