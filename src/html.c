#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"

/*
 * HTML reader (HTML 4/5 subset) over the shared text helpers.
 *
 * The reader is a hand written tokenizer plus an inline/flow state machine:
 *
 *   - the decoded UTF-8 bytes are tokenized into text, start/end tags,
 *     comments and declarations;
 *   - a small open element stack provides structure (nesting depth, implicit
 *     closes, unclosed-at-EOF diagnostics);
 *   - one pending block accumulator turns inline content into Flow blocks;
 *   - tables are captured in a side buffer and emitted as one grid at </table>.
 *
 * Everything is deterministic: the same bytes and options always produce the
 * same block order, block ids and warning/repair order. No time, random value
 * or pointer value ever reaches the IR.
 */

/* ------------------------------------------------------------ provider --- */

static const char *const qw_html_formats[] = {"html"};
static const QwExtension qw_html_extensions[] = {{".html", "html"},
                                                 {".htm", "html"},
                                                 {".xhtml", "html"}};
static const QwMagic qw_html_magic[] = {
    {(const uint8_t *)"<!DOCTYPE html", sizeof("<!DOCTYPE html") - 1u, 0u,
     "html", 90},
    {(const uint8_t *)"<!doctype html", sizeof("<!doctype html") - 1u, 0u,
     "html", 90},
    {(const uint8_t *)"<html", sizeof("<html") - 1u, 0u, "html", 80},
    {(const uint8_t *)"<HTML", sizeof("<HTML") - 1u, 0u, "html", 80},
};
static const char *const qw_html_oracles[] = {"libxml2", "tidy"};

/* -------------------------------------------------------------- limits --- */

#define QW_HTML_MAX_ATTRS 16
#define QW_HTML_MAX_FORMATS 64
#define QW_HTML_MAX_LINKS 64
#define QW_HTML_MAX_LISTS 128
#define QW_HTML_MARKER_SIZE 24
#define QW_HTML_LANGUAGE_SIZE 32
#define QW_HTML_ENTITY_MAX 32
#define QW_HTML_MAX_SPAN 1024
#define QW_HTML_MAX_TABLE_COLUMNS 1024
#define QW_HTML_MAX_TABLE_CELLS 1000000
#define QW_HTML_TOKEN_CANCEL_INTERVAL 1024u

/* -------------------------------------------------------------- basics --- */

static int qw_html_is_space(uint8_t byte) {
    return byte == 0x20u || byte == 0x09u || byte == 0x0Au ||
           byte == 0x0Du || byte == 0x0Cu;
}

static uint8_t qw_html_lower(uint8_t byte) {
    if (byte >= (uint8_t)'A' && byte <= (uint8_t)'Z') {
        return (uint8_t)(byte + 32u);
    }
    return byte;
}

static int qw_html_ci_equals(const char *text, size_t length,
                             const char *expected) {
    size_t index;
    size_t expected_length;

    if (text == NULL || expected == NULL) {
        return 0;
    }
    expected_length = strlen(expected);
    if (length != expected_length) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (qw_html_lower((uint8_t)text[index]) != (uint8_t)expected[index]) {
            return 0;
        }
    }
    return 1;
}

static int qw_html_ci_match_at(const uint8_t *data, size_t size,
                               size_t position, const char *needle) {
    size_t index;
    size_t length;

    if (data == NULL || needle == NULL) {
        return 0;
    }
    length = strlen(needle);
    if (position > size || length > size - position) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (qw_html_lower(data[position + index]) != (uint8_t)needle[index]) {
            return 0;
        }
    }
    return 1;
}

static int qw_html_is_name_byte(uint8_t byte) {
    return (byte >= (uint8_t)'a' && byte <= (uint8_t)'z') ||
           (byte >= (uint8_t)'A' && byte <= (uint8_t)'Z') ||
           (byte >= (uint8_t)'0' && byte <= (uint8_t)'9') ||
           byte == (uint8_t)'-' || byte == (uint8_t)'_' ||
           byte == (uint8_t)':' || byte == (uint8_t)'.';
}

static int qw_html_is_alpha(uint8_t byte) {
    return (byte >= (uint8_t)'a' && byte <= (uint8_t)'z') ||
           (byte >= (uint8_t)'A' && byte <= (uint8_t)'Z');
}

static size_t qw_html_parse_number(const char *text, size_t length,
                                   size_t fallback, size_t maximum) {
    size_t index = 0;
    size_t value = 0;
    int any = 0;

    if (text == NULL) {
        return fallback;
    }
    while (index < length && qw_html_is_space((uint8_t)text[index])) {
        index++;
    }
    while (index < length && text[index] >= '0' && text[index] <= '9') {
        size_t digit = (size_t)(text[index] - '0');
        if (value > (maximum - digit) / 10u) {
            value = maximum;
        } else {
            value = value * 10u + digit;
        }
        any = 1;
        index++;
    }
    return any ? value : fallback;
}

static char *qw_html_memdup_text(const char *data, size_t length) {
    char *copy = (char *)malloc(length + 1u);
    if (copy == NULL) {
        return NULL;
    }
    if (length > 0 && data != NULL) {
        memcpy(copy, data, length);
    }
    copy[length] = '\0';
    return copy;
}

static int qw_html_text_has_content(const uint8_t *data, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        if (!qw_html_is_space(data[index])) {
            return 1;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- tags --- */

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

static const QwHtmlTagName qw_html_tag_names[] = {
    {"a", QW_HTML_TAG_A},
    {"address", QW_HTML_TAG_ADDRESS},
    {"area", QW_HTML_TAG_AREA},
    {"article", QW_HTML_TAG_ARTICLE},
    {"aside", QW_HTML_TAG_ASIDE},
    {"b", QW_HTML_TAG_B},
    {"base", QW_HTML_TAG_BASE},
    {"blockquote", QW_HTML_TAG_BLOCKQUOTE},
    {"body", QW_HTML_TAG_BODY},
    {"br", QW_HTML_TAG_BR},
    {"caption", QW_HTML_TAG_CAPTION},
    {"code", QW_HTML_TAG_CODE},
    {"col", QW_HTML_TAG_COL},
    {"dd", QW_HTML_TAG_DD},
    {"del", QW_HTML_TAG_DEL},
    {"div", QW_HTML_TAG_DIV},
    {"dt", QW_HTML_TAG_DT},
    {"em", QW_HTML_TAG_EM},
    {"embed", QW_HTML_TAG_EMBED},
    {"figcaption", QW_HTML_TAG_FIGCAPTION},
    {"figure", QW_HTML_TAG_FIGURE},
    {"footer", QW_HTML_TAG_FOOTER},
    {"h1", QW_HTML_TAG_H1},
    {"h2", QW_HTML_TAG_H2},
    {"h3", QW_HTML_TAG_H3},
    {"h4", QW_HTML_TAG_H4},
    {"h5", QW_HTML_TAG_H5},
    {"h6", QW_HTML_TAG_H6},
    {"head", QW_HTML_TAG_HEAD},
    {"header", QW_HTML_TAG_HEADER},
    {"hr", QW_HTML_TAG_HR},
    {"html", QW_HTML_TAG_HTML},
    {"i", QW_HTML_TAG_I},
    {"img", QW_HTML_TAG_IMG},
    {"input", QW_HTML_TAG_INPUT},
    {"li", QW_HTML_TAG_LI},
    {"link", QW_HTML_TAG_LINK},
    {"main", QW_HTML_TAG_MAIN},
    {"meta", QW_HTML_TAG_META},
    {"nav", QW_HTML_TAG_NAV},
    {"noscript", QW_HTML_TAG_NOSCRIPT},
    {"ol", QW_HTML_TAG_OL},
    {"p", QW_HTML_TAG_P},
    {"param", QW_HTML_TAG_PARAM},
    {"pre", QW_HTML_TAG_PRE},
    {"s", QW_HTML_TAG_S},
    {"script", QW_HTML_TAG_SCRIPT},
    {"section", QW_HTML_TAG_SECTION},
    {"source", QW_HTML_TAG_SOURCE},
    {"span", QW_HTML_TAG_SPAN},
    {"strike", QW_HTML_TAG_STRIKE},
    {"strong", QW_HTML_TAG_STRONG},
    {"style", QW_HTML_TAG_STYLE},
    {"sub", QW_HTML_TAG_SUB},
    {"sup", QW_HTML_TAG_SUP},
    {"table", QW_HTML_TAG_TABLE},
    {"tbody", QW_HTML_TAG_TBODY},
    {"td", QW_HTML_TAG_TD},
    {"tfoot", QW_HTML_TAG_TFOOT},
    {"th", QW_HTML_TAG_TH},
    {"thead", QW_HTML_TAG_THEAD},
    {"title", QW_HTML_TAG_TITLE},
    {"tr", QW_HTML_TAG_TR},
    {"track", QW_HTML_TAG_TRACK},
    {"u", QW_HTML_TAG_U},
    {"ul", QW_HTML_TAG_UL},
    {"wbr", QW_HTML_TAG_WBR},
};

static QwHtmlTag qw_html_tag_lookup(const uint8_t *data, size_t length) {
    char name[32];
    size_t index;

    if (data == NULL || length == 0 || length >= sizeof(name)) {
        return QW_HTML_TAG_UNKNOWN;
    }
    for (index = 0; index < length; index++) {
        name[index] = (char)qw_html_lower(data[index]);
    }
    name[length] = '\0';
    for (index = 0;
         index < sizeof(qw_html_tag_names) / sizeof(qw_html_tag_names[0]);
         index++) {
        if (strcmp(qw_html_tag_names[index].name, name) == 0) {
            return qw_html_tag_names[index].tag;
        }
    }
    return QW_HTML_TAG_UNKNOWN;
}

static const char *qw_html_raw_text_name(QwHtmlTag tag) {
    switch (tag) {
    case QW_HTML_TAG_SCRIPT:
        return "script";
    case QW_HTML_TAG_STYLE:
        return "style";
    case QW_HTML_TAG_NOSCRIPT:
        return "noscript";
    default:
        return NULL;
    }
}

static uint32_t qw_html_tag_format_bits(QwHtmlTag tag) {
    switch (tag) {
    case QW_HTML_TAG_STRONG:
    case QW_HTML_TAG_B:
        return QW_STYLE_BOLD;
    case QW_HTML_TAG_EM:
    case QW_HTML_TAG_I:
        return QW_STYLE_ITALIC;
    case QW_HTML_TAG_U:
        return QW_STYLE_UNDERLINE;
    case QW_HTML_TAG_S:
    case QW_HTML_TAG_STRIKE:
    case QW_HTML_TAG_DEL:
        return QW_STYLE_STRIKETHROUGH;
    case QW_HTML_TAG_SUB:
        return QW_STYLE_SUBSCRIPT;
    case QW_HTML_TAG_SUP:
        return QW_STYLE_SUPERSCRIPT;
    case QW_HTML_TAG_CODE:
        return QW_STYLE_CODE;
    default:
        return 0;
    }
}

static int qw_html_tag_is_paragraph(QwHtmlTag tag) {
    switch (tag) {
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
        return 1;
    default:
        return 0;
    }
}

static int qw_html_tag_heading_level(QwHtmlTag tag) {
    switch (tag) {
    case QW_HTML_TAG_H1:
        return 1;
    case QW_HTML_TAG_H2:
        return 2;
    case QW_HTML_TAG_H3:
        return 3;
    case QW_HTML_TAG_H4:
        return 4;
    case QW_HTML_TAG_H5:
        return 5;
    case QW_HTML_TAG_H6:
        return 6;
    default:
        return 0;
    }
}

/* ----------------------------------------------------------- tokenizer --- */

typedef struct QwHtmlAttr {
    const char *name;
    size_t name_length;
    const char *value;
    size_t value_length;
    int has_value;
} QwHtmlAttr;

typedef enum QwHtmlTokenType {
    QW_HTML_TOKEN_NONE = 0,
    QW_HTML_TOKEN_TEXT,
    QW_HTML_TOKEN_START,
    QW_HTML_TOKEN_END,
    QW_HTML_TOKEN_COMMENT,
    QW_HTML_TOKEN_DECLARATION
} QwHtmlTokenType;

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

static void qw_html_token_clear(QwHtmlToken *token) {
    memset(token, 0, sizeof(*token));
    token->tag = QW_HTML_TAG_UNKNOWN;
}

/*
 * Produces the next token. Returns 1 when a token was produced and 0 at end of
 * input. When the input ends in the middle of markup the cursor notes
 * `truncated` and the partial token is discarded (everything parsed before it
 * is kept).
 */
static int qw_html_next_token(QwHtmlCursor *cursor, QwHtmlToken *token) {
    const uint8_t *data = cursor->data;
    size_t size = cursor->size;
    size_t position = cursor->position;
    size_t start;
    size_t name_start;
    size_t name_end;

    qw_html_token_clear(token);
    if (position >= size) {
        return 0;
    }
    if (data[position] != (uint8_t)'<') {
        start = position;
        while (position < size && data[position] != (uint8_t)'<') {
            position++;
        }
        token->type = QW_HTML_TOKEN_TEXT;
        token->text = (const char *)(data + start);
        token->text_length = position - start;
        cursor->position = position;
        return 1;
    }
    if (position + 1u >= size) {
        cursor->position = size;
        cursor->truncated = 1;
        return 0;
    }
    if (data[position + 1u] == (uint8_t)'!') {
        if (position + 4u <= size &&
            memcmp(data + position, "<!--", 4u) == 0) {
            size_t end = position + 4u;
            while (end + 3u <= size &&
                   !(data[end] == (uint8_t)'-' &&
                     data[end + 1u] == (uint8_t)'-' &&
                     data[end + 2u] == (uint8_t)'>')) {
                end++;
            }
            if (end + 3u > size) {
                cursor->position = size;
                cursor->truncated = 1;
                return 0;
            }
            token->type = QW_HTML_TOKEN_COMMENT;
            token->text = (const char *)(data + position + 4u);
            token->text_length = end - (position + 4u);
            cursor->position = end + 3u;
            return 1;
        }
        {
            size_t end = position + 2u;
            while (end < size && data[end] != (uint8_t)'>') {
                end++;
            }
            if (end >= size) {
                cursor->position = size;
                cursor->truncated = 1;
                return 0;
            }
            token->type = QW_HTML_TOKEN_DECLARATION;
            token->text = (const char *)(data + position);
            token->text_length = end + 1u - position;
            cursor->position = end + 1u;
            return 1;
        }
    }
    if (data[position + 1u] == (uint8_t)'?') {
        size_t end = position + 2u;
        while (end < size && data[end] != (uint8_t)'>') {
            end++;
        }
        if (end >= size) {
            cursor->position = size;
            cursor->truncated = 1;
            return 0;
        }
        token->type = QW_HTML_TOKEN_DECLARATION;
        token->text = (const char *)(data + position);
        token->text_length = end + 1u - position;
        cursor->position = end + 1u;
        return 1;
    }
    if (data[position + 1u] == (uint8_t)'/') {
        size_t end;
        name_start = position + 2u;
        while (name_start < size && qw_html_is_space(data[name_start])) {
            name_start++;
        }
        if (name_start >= size || !qw_html_is_alpha(data[name_start])) {
            /* "</3" is not an end tag; keep the '<' as text. */
            token->type = QW_HTML_TOKEN_TEXT;
            token->text = (const char *)(data + position);
            token->text_length = 1;
            cursor->position = position + 1u;
            return 1;
        }
        name_end = name_start;
        while (name_end < size && qw_html_is_name_byte(data[name_end])) {
            name_end++;
        }
        end = name_end;
        while (end < size && data[end] != (uint8_t)'>') {
            end++;
        }
        if (end >= size) {
            cursor->position = size;
            cursor->truncated = 1;
            return 0;
        }
        token->type = QW_HTML_TOKEN_END;
        token->tag = qw_html_tag_lookup(data + name_start, name_end - name_start);
        token->text = (const char *)(data + name_start);
        token->text_length = name_end - name_start;
        cursor->position = end + 1u;
        return 1;
    }
    name_start = position + 1u;
    name_end = name_start;
    while (name_end < size && qw_html_is_name_byte(data[name_end])) {
        name_end++;
    }
    if (name_end == name_start || !qw_html_is_alpha(data[name_start])) {
        /* A '<' that cannot begin a tag is literal text. */
        token->type = QW_HTML_TOKEN_TEXT;
        token->text = (const char *)(data + position);
        token->text_length = 1;
        cursor->position = position + 1u;
        return 1;
    }
    token->type = QW_HTML_TOKEN_START;
    token->tag = qw_html_tag_lookup(data + name_start, name_end - name_start);
    token->text = (const char *)(data + name_start);
    token->text_length = name_end - name_start;
    position = name_end;
    for (;;) {
        size_t attr_start;
        size_t attr_end;
        size_t value_start = 0;
        size_t value_end = 0;
        uint8_t quote = 0;
        int has_value = 0;

        while (position < size && qw_html_is_space(data[position])) {
            position++;
        }
        if (position >= size) {
            cursor->position = size;
            cursor->truncated = 1;
            return 0;
        }
        if (data[position] == (uint8_t)'>') {
            position++;
            break;
        }
        if (data[position] == (uint8_t)'/' && position + 1u < size &&
            data[position + 1u] == (uint8_t)'>') {
            token->self_closing = 1;
            position += 2u;
            break;
        }
        attr_start = position;
        while (position < size && !qw_html_is_space(data[position]) &&
               data[position] != (uint8_t)'=' &&
               data[position] != (uint8_t)'>' &&
               data[position] != (uint8_t)'/') {
            position++;
        }
        if (position == attr_start) {
            position++;
            continue;
        }
        attr_end = position;
        while (position < size && qw_html_is_space(data[position])) {
            position++;
        }
        if (position >= size) {
            cursor->position = size;
            cursor->truncated = 1;
            return 0;
        }
        if (data[position] == (uint8_t)'=') {
            position++;
            while (position < size && qw_html_is_space(data[position])) {
                position++;
            }
            if (position >= size) {
                cursor->position = size;
                cursor->truncated = 1;
                return 0;
            }
            if (data[position] == (uint8_t)'"' ||
                data[position] == (uint8_t)'\'') {
                quote = data[position];
                position++;
                value_start = position;
                while (position < size && data[position] != quote) {
                    position++;
                }
                if (position >= size) {
                    cursor->position = size;
                    cursor->truncated = 1;
                    return 0;
                }
                value_end = position;
                position++;
            } else {
                value_start = position;
                while (position < size && !qw_html_is_space(data[position]) &&
                       data[position] != (uint8_t)'>') {
                    position++;
                }
                value_end = position;
            }
            has_value = 1;
        }
        if (token->attr_count < QW_HTML_MAX_ATTRS) {
            QwHtmlAttr *attr = &token->attrs[token->attr_count++];
            attr->name = (const char *)(data + attr_start);
            attr->name_length = attr_end - attr_start;
            attr->value =
                has_value ? (const char *)(data + value_start) : NULL;
            attr->value_length = has_value ? value_end - value_start : 0;
            attr->has_value = has_value;
        }
    }
    cursor->position = position;
    return 1;
}

static const QwHtmlAttr *qw_html_find_attr(const QwHtmlToken *token,
                                           const char *name) {
    size_t index;
    for (index = 0; index < token->attr_count; index++) {
        if (qw_html_ci_equals(token->attrs[index].name,
                              token->attrs[index].name_length, name)) {
            return &token->attrs[index];
        }
    }
    return NULL;
}

/*
 * Moves the cursor past the closing tag of a raw-text element (script, style,
 * noscript). Returns 1 when the closing tag was found; when it was not found the
 * cursor stops at end of input and the open element is reported as unclosed.
 */
static int qw_html_skip_raw_element(QwHtmlCursor *cursor, const char *name) {
    size_t position = cursor->position;
    size_t length = strlen(name);

    while (position + 2u + length <= cursor->size) {
        if (cursor->data[position] == (uint8_t)'<' &&
            cursor->data[position + 1u] == (uint8_t)'/' &&
            qw_html_ci_match_at(cursor->data, cursor->size, position + 2u,
                                name)) {
            size_t end = position + 2u + length;
            if (end < cursor->size &&
                qw_html_is_name_byte(cursor->data[end])) {
                /* "</scriptx" does not close a script element. */
                position++;
                continue;
            }
            while (end < cursor->size && cursor->data[end] != (uint8_t)'>') {
                end++;
            }
            cursor->position = end < cursor->size ? end + 1u : cursor->size;
            return 1;
        }
        position++;
    }
    cursor->position = cursor->size;
    return 0;
}

/* ------------------------------------------------------------ entities --- */

static int qw_html_entity_append(QwBuffer *out, const char *name,
                                 size_t length) {
    return qw_text_decode_entity(out, name, length);
}

/*
 * Appends `data` to `out` with character references decoded. The output keeps
 * every other byte unchanged (whitespace handling is the caller's job).
 */
static int qw_html_decode_entities(QwBuffer *out, const uint8_t *data,
                                   size_t length) {
    size_t index = 0;
    size_t span = 0;

    while (index < length) {
        size_t limit;
        size_t end;
        int status;

        if (data[index] != (uint8_t)'&') {
            index++;
            continue;
        }
        limit = index + 1u + QW_HTML_ENTITY_MAX;
        if (limit > length) {
            limit = length;
        }
        end = index + 1u;
        while (end < limit && data[end] != (uint8_t)';') {
            end++;
        }
        if (end >= limit || data[end] != (uint8_t)';' || end == index + 1u) {
            index++;
            continue;
        }
        if (index > span &&
            qw_buffer_append(out, data + span, index - span) != QW_STATUS_OK) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        status = qw_html_entity_append(out, (const char *)(data + index + 1u),
                                       end - index - 1u);
        if (status != QW_STATUS_OK) {
            return status;
        }
        index = end + 1u;
        span = index;
    }
    if (span < length &&
        qw_buffer_append(out, data + span, length - span) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    return QW_STATUS_OK;
}

/* Appends collapsed plain text (runs of whitespace become one space). */
static int qw_html_collapse(QwBuffer *out, const uint8_t *data, size_t length) {
    size_t index = 0;
    int has_content = 0;
    int last_space = 0;

    while (index < length) {
        if (qw_html_is_space(data[index])) {
            if (has_content && !last_space) {
                if (qw_buffer_append(out, " ", 1) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                last_space = 1;
            }
            index++;
        } else {
            size_t start = index;
            while (index < length && !qw_html_is_space(data[index])) {
                index++;
            }
            if (qw_buffer_append(out, data + start, index - start) !=
                QW_STATUS_OK) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            has_content = 1;
            last_space = 0;
        }
    }
    if (last_space && out->size > 0) {
        out->size--;
    }
    return QW_STATUS_OK;
}

/* ---------------------------------------------------------- run lists --- */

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

static void qw_html_run_list_init(QwHtmlRunList *list) {
    memset(list, 0, sizeof(*list));
}

static void qw_html_run_list_reset(QwHtmlRunList *list) {
    size_t index;
    for (index = 0; index < list->count; index++) {
        qw_buffer_free(&list->items[index].text);
        free(list->items[index].href);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

/* The reader type is completed below; a forward declaration is enough here. */
typedef struct QwHtmlReader QwHtmlReader;

static int qw_html_run_list_current(QwHtmlReader *reader,
                                    QwHtmlRunList *list, uint32_t style,
                                    const char *href,
                                    QwHtmlPendingRun **out);

static int qw_html_run_list_append_collapsed(QwHtmlReader *reader,
                                             QwHtmlRunList *list,
                                             uint32_t style, const char *href,
                                             const uint8_t *data,
                                             size_t length);
static int qw_html_run_list_append_forced(QwHtmlReader *reader,
                                          QwHtmlRunList *list, uint32_t style,
                                          const char *href, const char *bytes,
                                          size_t length);

/*
 * Trimmed span of a run list: [first, last] inclusive with byte offsets. Returns
 * 1 when the list has non-whitespace content, 0 when it is empty.
 */
static int qw_html_run_list_bounds(const QwHtmlRunList *list, size_t *first,
                                   size_t *first_offset, size_t *last,
                                   size_t *last_end) {
    size_t index;
    size_t offset;
    size_t end;

    for (index = 0; index < list->count; index++) {
        offset = 0;
        while (offset < list->items[index].text.size &&
               qw_html_is_space(list->items[index].text.data[offset])) {
            offset++;
        }
        if (offset < list->items[index].text.size) {
            *first = index;
            *first_offset = offset;
            break;
        }
    }
    if (index >= list->count) {
        return 0;
    }
    for (index = list->count; index > 0; index--) {
        end = list->items[index - 1u].text.size;
        while (end > 0 &&
               qw_html_is_space(list->items[index - 1u].text.data[end - 1u])) {
            end--;
        }
        if (end > 0) {
            *last = index - 1u;
            *last_end = end;
            break;
        }
    }
    return 1;
}

static int qw_html_run_list_has_content(const QwHtmlRunList *list) {
    size_t first;
    size_t first_offset;
    size_t last;
    size_t last_end;
    return qw_html_run_list_bounds(list, &first, &first_offset, &last,
                                   &last_end);
}

/* ------------------------------------------------------------- reader --- */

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

struct QwHtmlReader {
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
};

/* ------------------------------------------------------------ helpers --- */

static int qw_html_fail(QwHtmlReader *reader, int status, const char *code,
                        const char *message) {
    if (reader->report != NULL) {
        QwError error;
        qw_error_set(&error, (QwStatus)status, code, message);
        qw_report_set_error(reader->report, &error);
    }
    return status;
}

static void qw_html_warn(QwHtmlReader *reader, const char *code,
                         const char *message, const char *location) {
    if (reader->report != NULL) {
        (void)qw_report_add_warning(reader->report, code, message, location);
    }
}

static void qw_html_add_repair(QwHtmlReader *reader, QwRepairLevel level,
                               QwDamageKind damage, const char *code,
                               const char *detail, double confidence) {
    if (reader->report != NULL) {
        (void)qw_report_add_repair_action(reader->report, level, damage, code,
                                          detail, confidence, 1);
    }
}

static int qw_html_budget_fail(QwHtmlReader *reader, const char *code,
                               const char *message) {
    return qw_html_fail(reader, QW_STATUS_ERR_RESOURCE_LIMIT, code, message);
}

static uint32_t qw_html_style_flags(const QwHtmlReader *reader) {
    uint32_t flags = 0;
    size_t index;
    for (index = 0; index < reader->format_count; index++) {
        flags |= reader->formats[index].bits;
    }
    return flags;
}

static const char *qw_html_current_href(const QwHtmlReader *reader) {
    if (reader->link_count == 0) {
        return NULL;
    }
    return reader->links[reader->link_count - 1u].href;
}

static void qw_html_push_format(QwHtmlReader *reader, QwHtmlTag tag) {
    uint32_t bits = qw_html_tag_format_bits(tag);
    if (bits == 0 || reader->format_count >= QW_HTML_MAX_FORMATS) {
        return;
    }
    reader->formats[reader->format_count].tag = tag;
    reader->formats[reader->format_count].bits = bits;
    reader->format_count++;
}

static void qw_html_pop_format(QwHtmlReader *reader, QwHtmlTag tag) {
    size_t index;
    if (qw_html_tag_format_bits(tag) == 0) {
        return;
    }
    for (index = reader->format_count; index > 0; index--) {
        if (reader->formats[index - 1u].tag == tag) {
            size_t remaining = reader->format_count - index;
            if (remaining > 0) {
                memmove(&reader->formats[index - 1u], &reader->formats[index],
                        remaining * sizeof(QwHtmlFormatFrame));
            }
            reader->format_count--;
            return;
        }
    }
}

static void qw_html_push_link(QwHtmlReader *reader, char *href) {
    if (reader->link_count >= QW_HTML_MAX_LINKS) {
        free(href);
        return;
    }
    reader->links[reader->link_count].href = href;
    reader->link_count++;
}

static void qw_html_pop_link(QwHtmlReader *reader) {
    if (reader->link_count == 0) {
        return;
    }
    reader->link_count--;
    free(reader->links[reader->link_count].href);
    reader->links[reader->link_count].href = NULL;
}

static void qw_html_free_link_frames(QwHtmlReader *reader) {
    while (reader->link_count > 0) {
        qw_html_pop_link(reader);
    }
}

/*
 * Decodes an attribute value (entities) into `out`, optionally collapsing
 * whitespace. `out` is reset first and must be initialized by the caller.
 */
static int qw_html_attr_text(QwHtmlReader *reader, const QwHtmlAttr *attr,
                             int collapse, QwBuffer *out) {
    QwBuffer decoded;
    int status;

    qw_buffer_init(&decoded);
    out->size = 0;
    if (attr == NULL || !attr->has_value) {
        return QW_STATUS_OK;
    }
    status = qw_html_decode_entities(&decoded, (const uint8_t *)attr->value,
                                     attr->value_length);
    if (status == QW_STATUS_OK) {
        if (collapse) {
            status = qw_html_collapse(out, decoded.data, decoded.size);
        } else if (decoded.size > 0) {
            status = qw_buffer_append(out, decoded.data, decoded.size);
        }
    }
    qw_buffer_free(&decoded);
    (void)reader;
    return status;
}

static int qw_html_attr_dup_heap(QwHtmlReader *reader, const QwHtmlAttr *attr,
                                 int collapse, char **out) {
    int status;

    *out = NULL;
    if (attr == NULL || !attr->has_value) {
        return QW_STATUS_OK;
    }
    if (collapse) {
        status = qw_html_attr_text(reader, attr, 1, &reader->scratch);
        if (status != QW_STATUS_OK) {
            return status;
        }
        if (reader->scratch.size == 0) {
            return QW_STATUS_OK;
        }
        *out = qw_html_memdup_text((const char *)reader->scratch.data,
                                   reader->scratch.size);
        return *out == NULL ? QW_STATUS_ERR_OUT_OF_MEMORY : QW_STATUS_OK;
    }
    {
        QwBuffer decoded;
        qw_buffer_init(&decoded);
        status = qw_html_decode_entities(
            &decoded, (const uint8_t *)attr->value, attr->value_length);
        if (status == QW_STATUS_OK && decoded.size > 0) {
            *out = qw_html_memdup_text((const char *)decoded.data, decoded.size);
            if (*out == NULL) {
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
        qw_buffer_free(&decoded);
        return status;
    }
}

static int qw_html_assign_metadata(QwHtmlReader *reader, const char **slot,
                                   const QwBuffer *text) {
    char *copy;

    if (slot == NULL || *slot != NULL || text->size == 0) {
        return QW_STATUS_OK;
    }
    copy = qw_arena_strndup(reader->arena, (const char *)text->data, text->size);
    if (copy == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    *slot = copy;
    return QW_STATUS_OK;
}

static int qw_html_assign_metadata_attr(QwHtmlReader *reader,
                                        const char **slot,
                                        const QwHtmlAttr *attr) {
    QwBuffer text;
    int status;

    if (slot == NULL || *slot != NULL || attr == NULL || !attr->has_value) {
        return QW_STATUS_OK;
    }
    qw_buffer_init(&text);
    status = qw_html_attr_text(reader, attr, 1, &text);
    if (status == QW_STATUS_OK) {
        status = qw_html_assign_metadata(reader, slot, &text);
    }
    qw_buffer_free(&text);
    return status;
}

static int qw_html_assign_metadata_raw(QwHtmlReader *reader,
                                       const char **slot,
                                       const QwBuffer *raw) {
    QwBuffer decoded;
    QwBuffer collapsed;
    int status;

    if (slot == NULL || *slot != NULL || raw->size == 0) {
        return QW_STATUS_OK;
    }
    qw_buffer_init(&decoded);
    qw_buffer_init(&collapsed);
    status = qw_html_decode_entities(&decoded, raw->data, raw->size);
    if (status == QW_STATUS_OK) {
        status = qw_html_collapse(&collapsed, decoded.data, decoded.size);
    }
    if (status == QW_STATUS_OK) {
        status = qw_html_assign_metadata(reader, slot, &collapsed);
    }
    qw_buffer_free(&decoded);
    qw_buffer_free(&collapsed);
    return status;
}

static int qw_html_push_element(QwHtmlReader *reader,
                                const QwHtmlElement *element) {
    if (reader->limits.max_depth > 0 &&
        (uint64_t)(reader->stack_count + 1u) > reader->limits.max_depth) {
        return qw_html_budget_fail(
            reader, "html/depth_budget",
            "the element nesting depth exceeds the configured budget");
    }
    if (reader->stack_count == reader->stack_capacity) {
        size_t capacity =
            reader->stack_capacity == 0 ? 16u : reader->stack_capacity * 2u;
        QwHtmlElement *grown = (QwHtmlElement *)realloc(
            reader->stack, capacity * sizeof(QwHtmlElement));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        reader->stack = grown;
        reader->stack_capacity = capacity;
    }
    reader->stack[reader->stack_count++] = *element;
    return QW_STATUS_OK;
}

static QwHtmlElement *qw_html_inner_list_item(QwHtmlReader *reader) {
    size_t index = reader->stack_count;
    while (index > 0) {
        if (reader->stack[index - 1u].tag == QW_HTML_TAG_LI &&
            reader->stack[index - 1u].list.level > 0) {
            return &reader->stack[index - 1u];
        }
        index--;
    }
    return NULL;
}

/* ------------------------------------------------------- block control --- */

static int qw_html_flush_block(QwHtmlReader *reader);
static int qw_html_close_tag(QwHtmlReader *reader, QwHtmlTag tag);
static int qw_html_close_element(QwHtmlReader *reader, size_t index);

static void qw_html_block_clear(QwHtmlBlockState *block) {
    qw_html_run_list_reset(&block->runs);
    block->active = 0;
    block->kind = QW_BLOCK_PARAGRAPH;
    block->heading_level = 0;
    block->separator_pending = 0;
    memset(&block->list, 0, sizeof(block->list));
    block->marker[0] = '\0';
}

static int qw_html_begin_block(QwHtmlReader *reader, QwBlockKind kind) {
    QwHtmlBlockState *block = &reader->block;
    if (block->active) {
        int status = qw_html_flush_block(reader);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    qw_html_block_clear(block);
    block->active = 1;
    block->kind = kind;
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------ forward --- */

static int qw_html_ensure_flow_block(QwHtmlReader *reader) {
    QwHtmlElement *item;
    if (reader->block.active) {
        return QW_STATUS_OK;
    }
    item = qw_html_inner_list_item(reader);
    if (item != NULL && reader->table.depth == 0) {
        QwHtmlBlockState *block;
        int status = qw_html_begin_block(reader, QW_BLOCK_LIST);
        if (status != QW_STATUS_OK) {
            return status;
        }
        block = &reader->block;
        block->list.kind = item->list.kind;
        block->list.level = item->list.level;
        block->list.ordinal = item->list.ordinal;
        block->list.marker = NULL;
        memcpy(block->marker, item->list.marker, sizeof(block->marker));
        return QW_STATUS_OK;
    }
    QwBlockKind kind =
        reader->quote_depth > 0 ? QW_BLOCK_QUOTE : QW_BLOCK_PARAGRAPH;
    return qw_html_begin_block(reader, kind);
}

static int qw_html_copy_runs_to_block(QwHtmlReader *reader, QwBlock *block,
                                      QwHtmlRunList *list) {
    size_t first = 0;
    size_t first_offset = 0;
    size_t last = 0;
    size_t last_end = 0;
    size_t index;

    if (!qw_html_run_list_bounds(list, &first, &first_offset, &last,
                                 &last_end)) {
        return QW_STATUS_OK;
    }
    for (index = first; index <= last; index++) {
        QwHtmlPendingRun *pending = &list->items[index];
        size_t start = index == first ? first_offset : 0;
        size_t end = index == last ? last_end : pending->text.size;
        QwRun *run;
        if (end <= start) {
            continue;
        }
        run = qw_text_add_run(reader->builder, block,
                              (const char *)(pending->text.data + start),
                              end - start);
        if (run == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        run->style.flags = pending->style;
        if (pending->href != NULL) {
            run->href = qw_arena_strdup(reader->arena, pending->href);
            if (run->href == NULL) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    return QW_STATUS_OK;
}

static int qw_html_flush_block(QwHtmlReader *reader) {
    QwHtmlBlockState *state = &reader->block;
    QwBlock *block;
    QwBlockKind kind;
    int status;

    if (!state->active) {
        return QW_STATUS_OK;
    }
    if (!qw_html_run_list_has_content(&state->runs)) {
        qw_html_block_clear(state);
        return QW_STATUS_OK;
    }
    if (reader->limits.max_blocks > 0 &&
        (uint64_t)reader->blocks_emitted >= reader->limits.max_blocks) {
        qw_html_block_clear(state);
        return qw_html_budget_fail(
            reader, "html/block_budget",
            "the document produces more blocks than the configured budget");
    }
    kind = state->kind;
    block = qw_flow_section_add_block(reader->section, kind);
    if (block == NULL) {
        qw_html_block_clear(state);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (kind == QW_BLOCK_HEADING) {
        block->heading_level = state->heading_level;
    } else if (kind == QW_BLOCK_LIST) {
        block->list.kind = state->list.kind;
        block->list.level = state->list.level;
        block->list.ordinal = state->list.ordinal;
        if (state->marker[0] != '\0') {
            block->list.marker = qw_arena_strdup(reader->arena, state->marker);
            if (block->list.marker == NULL) {
                qw_html_block_clear(state);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    status = qw_html_copy_runs_to_block(reader, block, &state->runs);
    qw_html_block_clear(state);
    if (status != QW_STATUS_OK) {
        return status;
    }
    reader->blocks_emitted++;
    return QW_STATUS_OK;
}

/*
 * Finishes the active scope. Inside a list item the inner blocks are flattened
 * into the list block text with a newline separator; everywhere else the block
 * is emitted.
 */
static int qw_html_finish_scope(QwHtmlReader *reader, int flatten) {
    if (!reader->block.active) {
        return QW_STATUS_OK;
    }
    if (flatten && reader->block.kind == QW_BLOCK_LIST) {
        reader->block.separator_pending = 1;
        return QW_STATUS_OK;
    }
    return qw_html_flush_block(reader);
}

static int qw_html_boundary(QwHtmlReader *reader) {
    return qw_html_finish_scope(reader, 1);
}

static int qw_html_append_separator(QwHtmlReader *reader) {
    uint32_t style;
    const char *href;
    if (!reader->block.separator_pending) {
        return QW_STATUS_OK;
    }
    reader->block.separator_pending = 0;
    style = qw_html_style_flags(reader);
    href = qw_html_current_href(reader);
    return qw_html_run_list_append_forced(reader, &reader->block.runs, style,
                                          href, "\n", 1);
}

static int qw_html_append_inline(QwHtmlReader *reader, QwHtmlRunList *list,
                                 const uint8_t *data, size_t length) {
    uint32_t style = qw_html_style_flags(reader);
    const char *href = qw_html_current_href(reader);
    return qw_html_run_list_append_collapsed(reader, list, style, href, data,
                                             length);
}

/* ------------------------------------------------------------- run list --- */

static int qw_html_run_list_current(QwHtmlReader *reader,
                                    QwHtmlRunList *list, uint32_t style,
                                    const char *href,
                                    QwHtmlPendingRun **out) {
    QwHtmlPendingRun *run;

    (void)reader;
    if (list->count > 0) {
        run = &list->items[list->count - 1u];
        if (run->style == style) {
            if (run->href == NULL && href == NULL) {
                *out = run;
                return QW_STATUS_OK;
            }
            if (run->href != NULL && href != NULL &&
                strcmp(run->href, href) == 0) {
                *out = run;
                return QW_STATUS_OK;
            }
        }
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 8u : list->capacity * 2u;
        QwHtmlPendingRun *grown = (QwHtmlPendingRun *)realloc(
            list->items, capacity * sizeof(QwHtmlPendingRun));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        list->items = grown;
        list->capacity = capacity;
    }
    run = &list->items[list->count++];
    memset(run, 0, sizeof(*run));
    qw_buffer_init(&run->text);
    run->style = style;
    if (href != NULL) {
        run->href = qw_html_memdup_text(href, strlen(href));
        if (run->href == NULL) {
            list->count--;
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    *out = run;
    return QW_STATUS_OK;
}

static int qw_html_run_list_append_collapsed(QwHtmlReader *reader,
                                             QwHtmlRunList *list,
                                             uint32_t style, const char *href,
                                             const uint8_t *data,
                                             size_t length) {
    size_t index = 0;

    while (index < length) {
        if (qw_html_is_space(data[index])) {
            if (list->has_content && !list->last_space) {
                QwHtmlPendingRun *run;
                int status = qw_html_run_list_current(reader, list, style, href,
                                                      &run);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                if (qw_buffer_append(&run->text, " ", 1) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                list->last_space = 1;
            }
            index++;
        } else {
            size_t start = index;
            QwHtmlPendingRun *run;
            int status;
            while (index < length && !qw_html_is_space(data[index])) {
                index++;
            }
            status =
                qw_html_run_list_current(reader, list, style, href, &run);
            if (status != QW_STATUS_OK) {
                return status;
            }
            if (qw_buffer_append(&run->text, data + start, index - start) !=
                QW_STATUS_OK) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            list->has_content = 1;
            list->last_space = 0;
        }
    }
    return QW_STATUS_OK;
}

static int qw_html_run_list_append_forced(QwHtmlReader *reader,
                                          QwHtmlRunList *list, uint32_t style,
                                          const char *href, const char *bytes,
                                          size_t length) {
    QwHtmlPendingRun *run;
    int status;

    status = qw_html_run_list_current(reader, list, style, href, &run);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (qw_buffer_append(&run->text, bytes, length) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    list->last_space = 1;
    return QW_STATUS_OK;
}

/* --------------------------------------------------------- diagnostics --- */

static int qw_html_finalize_title(QwHtmlReader *reader) {
    QwMetadata *metadata = qw_document_builder_metadata(reader->builder);
    int status = QW_STATUS_OK;

    if (metadata != NULL) {
        status = qw_html_assign_metadata_raw(reader, &metadata->title,
                                             &reader->title_text);
    }
    reader->title_text.size = 0;
    return status;
}

static int qw_html_finalize_caption(QwHtmlReader *reader) {
    QwBuffer decoded;
    QwBuffer collapsed;
    int status;

    free(reader->pending_caption);
    reader->pending_caption = NULL;
    if (reader->caption_text.size == 0) {
        return QW_STATUS_OK;
    }
    qw_buffer_init(&decoded);
    qw_buffer_init(&collapsed);
    status = qw_html_decode_entities(&decoded, reader->caption_text.data,
                                     reader->caption_text.size);
    if (status == QW_STATUS_OK) {
        status = qw_html_collapse(&collapsed, decoded.data, decoded.size);
    }
    if (status == QW_STATUS_OK && collapsed.size > 0) {
        reader->pending_caption = qw_html_memdup_text(
            (const char *)collapsed.data, collapsed.size);
        if (reader->pending_caption == NULL) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    qw_buffer_free(&decoded);
    qw_buffer_free(&collapsed);
    reader->caption_text.size = 0;
    return status;
}

/* ------------------------------------------------------------- image ---- */

static void qw_html_image_reset(QwHtmlReader *reader) {
    free((void *)reader->pending_image.href);
    free((void *)reader->pending_image.alt);
    memset(&reader->pending_image, 0, sizeof(reader->pending_image));
    reader->pending_image_valid = 0;
}

static int qw_html_image_capture(QwHtmlReader *reader,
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

static int qw_html_emit_pending_figure(QwHtmlReader *reader) {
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

static void qw_html_table_clear(QwHtmlReader *reader) {
    size_t index;
    for (index = 0; index < reader->table.cell_count; index++) {
        qw_html_run_list_reset(&reader->table.cells[index].runs);
    }
    free(reader->table.cells);
    memset(&reader->table, 0, sizeof(reader->table));
    reader->table.cell_element = (size_t)-1;
    reader->table.row_element = (size_t)-1;
}

static int qw_html_table_start(QwHtmlReader *reader) {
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

static int qw_html_table_start_row(QwHtmlReader *reader) {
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

static int qw_html_table_add_cell(QwHtmlReader *reader, const QwHtmlToken *token,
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

static int qw_html_fill_cell(QwHtmlReader *reader, QwCell *cell,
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

static int qw_html_table_emit(QwHtmlReader *reader) {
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

static int qw_html_emit_code(QwHtmlReader *reader) {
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

static int qw_html_emit_hr(QwHtmlReader *reader) {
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

static int qw_html_close_open_paragraph(QwHtmlReader *reader) {
    size_t index = reader->stack_count;
    while (index > 0) {
        if (reader->stack[index - 1u].tag == QW_HTML_TAG_P) {
            return qw_html_close_tag(reader, QW_HTML_TAG_P);
        }
        index--;
    }
    return QW_STATUS_OK;
}

static int qw_html_close_open_head(QwHtmlReader *reader) {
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

static void qw_html_parse_language(QwHtmlReader *reader,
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

static int qw_html_handle_start_heading(QwHtmlReader *reader,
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

static int qw_html_handle_start_paragraph(QwHtmlReader *reader) {
    int status = qw_html_boundary(reader);
    if (status != QW_STATUS_OK) {
        return status;
    }
    return qw_html_close_open_paragraph(reader);
}

static int qw_html_handle_list_start(QwHtmlReader *reader, QwHtmlTag tag) {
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

static int qw_html_handle_li_start(QwHtmlReader *reader) {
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

static int qw_html_handle_pre_start(QwHtmlReader *reader,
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

static int qw_html_handle_blockquote_start(QwHtmlReader *reader) {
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

static int qw_html_handle_br(QwHtmlReader *reader) {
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

static int qw_html_handle_hr(QwHtmlReader *reader) {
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

static int qw_html_handle_image(QwHtmlReader *reader,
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

static int qw_html_handle_figure_start(QwHtmlReader *reader) {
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

static int qw_html_handle_figure_end(QwHtmlReader *reader) {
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

static int qw_html_charset_is_utf8(const char *text, size_t length) {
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

static int qw_html_extract_charset(const char *text, size_t length, char *out,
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

static void qw_html_check_charset(QwHtmlReader *reader,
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

static void qw_html_meta_metadata(QwHtmlReader *reader,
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

static int qw_html_on_start_tag(QwHtmlReader *reader,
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

static int qw_html_on_end_tag(QwHtmlReader *reader,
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

static int qw_html_close_element(QwHtmlReader *reader, size_t index) {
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

static int qw_html_close_tag(QwHtmlReader *reader, QwHtmlTag tag) {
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

static int qw_html_append_text(QwHtmlReader *reader, const uint8_t *data,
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

/* ----------------------------------------------------------- main read --- */

static void qw_html_reader_cleanup(QwHtmlReader *reader) {
    qw_html_block_clear(&reader->block);
    qw_html_table_clear(reader);
    qw_html_free_link_frames(reader);
    free(reader->stack);
    reader->stack = NULL;
    reader->stack_count = 0;
    reader->stack_capacity = 0;
    qw_buffer_free(&reader->title_text);
    qw_buffer_free(&reader->caption_text);
    qw_buffer_free(&reader->pre_text);
    qw_buffer_free(&reader->scratch);
    qw_html_image_reset(reader);
    free(reader->pending_caption);
    reader->pending_caption = NULL;
}

static int qw_html_read(const QwProvider *provider, QwSource *source,
                        const QwReadOptions *options, QwDocumentBuilder *builder,
                        QwReport *report) {
    QwHtmlReader reader;
    QwBuffer raw;
    QwBuffer decoded;
    QwLimits limits;
    int repair_level = QW_REPAIR_NONE;
    int status;
    size_t source_size = 0;
    size_t unclosed = 0;

    (void)provider;
    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
        repair_level = options->repair_level;
    }
    qw_limits_apply_defaults(&limits);

    memset(&reader, 0, sizeof(reader));
    reader.builder = builder;
    reader.arena = qw_document_builder_arena(builder);
    reader.section = NULL;
    reader.report = report;
    reader.options = options;
    reader.limits = limits;
    reader.table.cell_element = (size_t)-1;
    reader.table.row_element = (size_t)-1;
    qw_buffer_init(&reader.title_text);
    qw_buffer_init(&reader.caption_text);
    qw_buffer_init(&reader.pre_text);
    qw_buffer_init(&reader.scratch);
    qw_html_block_clear(&reader.block);

    qw_buffer_init(&raw);
    qw_buffer_init(&decoded);
    status = qw_text_read_source(source, options, &raw, report, "html");
    if (status == QW_STATUS_OK) {
        source_size = raw.size;
        status = qw_text_decode_utf8(raw.data, raw.size, repair_level, &decoded,
                                     report, "html");
    }
    qw_buffer_free(&raw);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&decoded);
        qw_html_reader_cleanup(&reader);
        return status;
    }
    decoded.size = qw_text_normalize_newlines(decoded.data, decoded.size);
    reader.cursor.data = decoded.data;
    reader.cursor.size = decoded.size;
    reader.cursor.position = 0;
    reader.cursor.truncated = 0;

    reader.section = qw_builder_add_flow_section(builder);
    if (reader.section == NULL) {
        qw_buffer_free(&decoded);
        qw_html_reader_cleanup(&reader);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    (void)qw_document_builder_set_provenance_confidence(builder, 0.95, 1);
    (void)qw_document_builder_add_provenance_range(
        builder, 0, (uint64_t)source_size);

    for (;;) {
        reader.token_count++;
        if (reader.token_count % QW_HTML_TOKEN_CANCEL_INTERVAL == 0 &&
            options != NULL && options->cancel != NULL &&
            options->cancel(options->cancel_context) != 0) {
            status = QW_STATUS_ERR_CANCELLED;
            break;
        }
        if (!qw_html_next_token(&reader.cursor, &reader.token)) {
            break;
        }
        switch (reader.token.type) {
        case QW_HTML_TOKEN_TEXT:
            status = qw_html_append_text(
                &reader, (const uint8_t *)reader.token.text,
                reader.token.text_length);
            break;
        case QW_HTML_TOKEN_START:
            status = qw_html_on_start_tag(&reader, &reader.token);
            if (status == QW_STATUS_OK && !reader.suppress_push) {
                status = qw_html_push_element(&reader, &reader.pending_element);
                if (status == QW_STATUS_OK && reader.token.self_closing) {
                    status = qw_html_close_tag(&reader, reader.token.tag);
                }
            }
            break;
        case QW_HTML_TOKEN_END:
            status = qw_html_on_end_tag(&reader, &reader.token);
            break;
        case QW_HTML_TOKEN_COMMENT:
        case QW_HTML_TOKEN_DECLARATION:
        default:
            status = QW_STATUS_OK;
            break;
        }
        if (status != QW_STATUS_OK) {
            break;
        }
    }

    if (status == QW_STATUS_OK) {
        while (reader.stack_count > 0) {
            status =
                qw_html_close_element(&reader, reader.stack_count - 1u);
            if (status != QW_STATUS_OK) {
                break;
            }
            unclosed++;
        }
    }
    if (status == QW_STATUS_OK) {
        status = qw_html_flush_block(&reader);
    }
    if (status == QW_STATUS_OK && unclosed > 0) {
        char detail[128];
        snprintf(detail, sizeof(detail),
                 "%lu unclosed element(s) closed at end of input",
                 (unsigned long)unclosed);
        qw_html_warn(&reader, "html/unclosed_tag", detail, NULL);
        qw_html_add_repair(&reader, QW_REPAIR_R1, QW_DAMAGE_STRUCTURE,
                           "html/close_unclosed_tags", detail, 1.0);
    }
    if (status == QW_STATUS_OK && reader.cursor.truncated) {
        char detail[128];
        snprintf(detail, sizeof(detail),
                 "salvaged the %lu block(s) parsed before the truncation",
                 (unsigned long)reader.blocks_emitted);
        qw_html_warn(&reader, "html/truncated",
                     "the input ends inside a tag or comment; the partial "
                     "markup was discarded",
                     NULL);
        qw_html_add_repair(&reader, QW_REPAIR_R2, QW_DAMAGE_TRUNCATED,
                           "html/salvage_truncated", detail, 1.0);
    }
    if (status == QW_STATUS_OK && report != NULL) {
        qw_report_metrics(report)->bytes_read = source_size;
    }
    qw_html_reader_cleanup(&reader);
    qw_buffer_free(&decoded);
    return status;
}

/* ------------------------------------------------------------ descriptor -- */

static const char *const qw_html_targets[] = {"html"};

static const QwProvider qw_html_provider_descriptor = {
    "html",
    "1",
    qw_html_formats,
    1,
    qw_html_extensions,
    3,
    {QW_VIEW_MASK(QW_VIEW_FLOW), QW_TIER_T1, QW_QUALITY_A,
     QW_REPAIR_MASK_R1 | QW_REPAIR_MASK_R2, qw_html_read},
    {qw_html_targets, 1, QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_FEATURE_TEXT | QW_FEATURE_STYLE | QW_FEATURE_TABLE | QW_FEATURE_IMAGE |
         QW_FEATURE_LINK | QW_FEATURE_METADATA,
     QW_TIER_T1, QW_QUALITY_A, qw_html_write},
    {0, 0, 0, 0, 0, 0, 0},
    {"conformance/html", qw_html_oracles, 2, "reports/html.json"},
    qw_html_magic,
    sizeof(qw_html_magic) / sizeof(qw_html_magic[0])};

const QwProvider *quirewise_html_provider(void) {
    return &qw_html_provider_descriptor;
}

QwStatus quirewise_html_register(QwError *error) {
    return qw_registry_register(&qw_html_provider_descriptor, error);
}
