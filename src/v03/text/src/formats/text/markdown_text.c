/* Markdown text helpers: UTF-8 validation, entity lengths, HTML escaping,
 * URL safety and unescaped-character search. */

#include <stddef.h>
#include <string.h>

#include "quirewise/types/status.h"
#include "markdown_text_private.h"

QW_TXT_LOCAL int markdown_utf8_valid(const uint8_t *data, size_t size)
{
    size_t i = 0u;
    while (i < size) {
        uint8_t a = data[i];
        size_t length;
        if (a < 0x80u) {
            if (a == 0u || a < 0x09u ||
                (a > 0x0du && a < 0x20u)) return 0;
            ++i;
            continue;
        }
        if (a >= 0xc2u && a <= 0xdfu) length = 2u;
        else if (a >= 0xe0u && a <= 0xefu) length = 3u;
        else if (a >= 0xf0u && a <= 0xf4u) length = 4u;
        else return 0;
        if (length > size - i) return 0;
        if ((data[i + 1u] & 0xc0u) != 0x80u) return 0;
        if (length >= 3u && (data[i + 2u] & 0xc0u) != 0x80u) return 0;
        if (length == 4u && (data[i + 3u] & 0xc0u) != 0x80u) return 0;
        if (a == 0xe0u && data[i + 1u] < 0xa0u) return 0;
        if (a == 0xedu && data[i + 1u] >= 0xa0u) return 0;
        if (a == 0xf0u && data[i + 1u] < 0x90u) return 0;
        if (a == 0xf4u && data[i + 1u] >= 0x90u) return 0;
        i += length;
    }
    return 1;
}

QW_TXT_LOCAL int markdown_entity_length(const uint8_t *data, size_t size,
                                  size_t *out_length)
{
    size_t i = 1u;
    if (!data || size < 3u || data[0] != '&') return 0;
    if (data[i] == '#') {
        ++i;
        if (i < size && (data[i] == 'x' || data[i] == 'X')) ++i;
        if (i >= size || data[i] == ';') return 0;
    }
    for (; i < size && i <= 32u; ++i) {
        uint8_t byte = data[i];
        if (byte == ';') {
            if (i == 1u) return 0;
            *out_length = i + 1u;
            return 1;
        }
        if (!((byte >= 'a' && byte <= 'z') ||
              (byte >= 'A' && byte <= 'Z') ||
              (byte >= '0' && byte <= '9'))) return 0;
    }
    return 0;
}

QW_TXT_LOCAL int markdown_escape_html(QwTxtBuffer *buffer,
                                const uint8_t *data, size_t size,
                                int preserve_entities)
{
    size_t i = 0u;
    while (i < size) {
        const char *replacement = NULL;
        size_t replacement_size = 0u;
        size_t entity_size = 0u;
        if (preserve_entities && data[i] == '&' &&
            markdown_entity_length(data + i, size - i, &entity_size)) {
            int rc = markdown_append(buffer, (const char *)data + i,
                                     entity_size);
            if (rc != QW_STATUS_OK) return rc;
            i += entity_size;
            continue;
        }
        switch (data[i]) {
        case '&': replacement = "&amp;"; replacement_size = 5u; break;
        case '<': replacement = "&lt;"; replacement_size = 4u; break;
        case '>': replacement = "&gt;"; replacement_size = 4u; break;
        case '"': replacement = "&quot;"; replacement_size = 6u; break;
        case '\'': replacement = "&#39;"; replacement_size = 5u; break;
        default: break;
        }
        if (replacement) {
            int rc = markdown_append(buffer, replacement, replacement_size);
            if (rc != QW_STATUS_OK) return rc;
            ++i;
        } else {
            size_t chunk_start = i++;
            while (i < size && data[i] != '&' && data[i] != '<' &&
                   data[i] != '>' && data[i] != '"' && data[i] != '\'')
                ++i;
            {
                int rc = markdown_append(buffer,
                    (const char *)data + chunk_start, i - chunk_start);
                if (rc != QW_STATUS_OK) return rc;
            }
        }
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int markdown_url_safe(const uint8_t *url, size_t size)
{
    size_t scheme_end = SIZE_MAX;
    if (!url && size) return 0;
    for (size_t i = 0u; i < size; ++i) {
        uint8_t byte = url[i];
        if (byte <= 0x20u || byte == 0x7fu || byte == '"' ||
            byte == '\'' || byte == '<' || byte == '>') return 0;
    }
    for (size_t i = 0u; i < size; ++i) {
        uint8_t byte = url[i];
        if (byte == '/' || byte == '?' || byte == '#') break;
        if (byte == ':') {
            scheme_end = i;
            break;
        }
    }
    if (scheme_end == SIZE_MAX) return 1;
    if (scheme_end == 4u &&
        (url[0] == 'h' || url[0] == 'H') &&
        (url[1] == 't' || url[1] == 'T') &&
        (url[2] == 't' || url[2] == 'T') &&
        (url[3] == 'p' || url[3] == 'P')) return 1;
    if (scheme_end == 5u &&
        (url[0] == 'h' || url[0] == 'H') &&
        (url[1] == 't' || url[1] == 'T') &&
        (url[2] == 't' || url[2] == 'T') &&
        (url[3] == 'p' || url[3] == 'P') &&
        (url[4] == 's' || url[4] == 'S')) return 1;
    if (scheme_end == 6u &&
        (url[0] == 'm' || url[0] == 'M') &&
        (url[1] == 'a' || url[1] == 'A') &&
        (url[2] == 'i' || url[2] == 'I') &&
        (url[3] == 'l' || url[3] == 'L') &&
        (url[4] == 't' || url[4] == 'T') &&
        (url[5] == 'o' || url[5] == 'O')) return 1;
    if (scheme_end == 3u &&
        (url[0] == 't' || url[0] == 'T') &&
        (url[1] == 'e' || url[1] == 'E') &&
        (url[2] == 'l' || url[2] == 'L')) return 1;
    return 0;
}

QW_TXT_LOCAL size_t markdown_find_unescaped(const uint8_t *data, size_t size,
                                      size_t start, uint8_t marker)
{
    size_t i = start;
    while (i < size) {
        if (data[i] == '\\' && i + 1u < size) {
            i += 2u;
            continue;
        }
        if (data[i] == marker) return i;
        ++i;
    }
    return SIZE_MAX;
}
