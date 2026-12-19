/* HTML tokenizer: character classes, the tag/attribute name tables, the
 * start/end tag scanner and character-entity decoding. */

#include <stdlib.h>
#include <string.h>

#include "html_private.h"

/* -------------------------------------------------------------- basics --- */

QW_TXT_LOCAL int qw_html_is_space(uint8_t byte) {
    return byte == 0x20u || byte == 0x09u || byte == 0x0Au ||
           byte == 0x0Du || byte == 0x0Cu;
}

QW_TXT_LOCAL uint8_t qw_html_lower(uint8_t byte) {
    if (byte >= (uint8_t)'A' && byte <= (uint8_t)'Z') {
        return (uint8_t)(byte + 32u);
    }
    return byte;
}

QW_TXT_LOCAL int qw_html_ci_equals(const char *text, size_t length,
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

QW_TXT_LOCAL int qw_html_ci_match_at(const uint8_t *data, size_t size,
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

QW_TXT_LOCAL int qw_html_is_name_byte(uint8_t byte) {
    return (byte >= (uint8_t)'a' && byte <= (uint8_t)'z') ||
           (byte >= (uint8_t)'A' && byte <= (uint8_t)'Z') ||
           (byte >= (uint8_t)'0' && byte <= (uint8_t)'9') ||
           byte == (uint8_t)'-' || byte == (uint8_t)'_' ||
           byte == (uint8_t)':' || byte == (uint8_t)'.';
}

QW_TXT_LOCAL int qw_html_is_alpha(uint8_t byte) {
    return (byte >= (uint8_t)'a' && byte <= (uint8_t)'z') ||
           (byte >= (uint8_t)'A' && byte <= (uint8_t)'Z');
}

QW_TXT_LOCAL size_t qw_html_parse_number(const char *text, size_t length,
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

QW_TXT_LOCAL char *qw_html_memdup_text(const char *data, size_t length) {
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

QW_TXT_LOCAL int qw_html_text_has_content(const uint8_t *data, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        if (!qw_html_is_space(data[index])) {
            return 1;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- tags --- */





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

QW_TXT_LOCAL QwHtmlTag qw_html_tag_lookup(const uint8_t *data, size_t length) {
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

QW_TXT_LOCAL const char *qw_html_raw_text_name(QwHtmlTag tag) {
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

QW_TXT_LOCAL uint32_t qw_html_tag_format_bits(QwHtmlTag tag) {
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

QW_TXT_LOCAL int qw_html_tag_is_paragraph(QwHtmlTag tag) {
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

QW_TXT_LOCAL int qw_html_tag_heading_level(QwHtmlTag tag) {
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









QW_TXT_LOCAL void qw_html_token_clear(QwHtmlToken *token) {
    memset(token, 0, sizeof(*token));
    token->tag = QW_HTML_TAG_UNKNOWN;
}

/*
 * Produces the next token. Returns 1 when a token was produced and 0 at end of
 * input. When the input ends in the middle of markup the cursor notes
 * `truncated` and the partial token is discarded (everything parsed before it
 * is kept).
 */
QW_TXT_LOCAL int qw_html_next_token(QwHtmlCursor *cursor, QwHtmlToken *token) {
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

QW_TXT_LOCAL const QwHtmlAttr *qw_html_find_attr(const QwHtmlToken *token,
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
QW_TXT_LOCAL int qw_html_skip_raw_element(QwHtmlCursor *cursor, const char *name) {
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

QW_TXT_LOCAL int qw_html_entity_append(QwBuffer *out, const char *name,
                                 size_t length) {
    return qw_text_decode_entity(out, name, length);
}

/*
 * Appends `data` to `out` with character references decoded. The output keeps
 * every other byte unchanged (whitespace handling is the caller's job).
 */
QW_TXT_LOCAL int qw_html_decode_entities(QwBuffer *out, const uint8_t *data,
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
QW_TXT_LOCAL int qw_html_collapse(QwBuffer *out, const uint8_t *data, size_t length) {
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
