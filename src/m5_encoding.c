/* M5-B explicit plain-text encoding decoding; no locale or legacy fallback. */
#include "quirewise/txt/m5_encoding.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define QWTXT_FFFD 0xEFu, 0xBFu, 0xBDu

typedef struct QwTxtOut {
    uint8_t *data;
    size_t size;
    size_t capacity;
    uint64_t limit;
} QwTxtOut;

const char *qwtxt_m5_encoding_name(QwTxtM5Encoding encoding) {
    switch (encoding) {
        case QWTXT_M5_ENCODING_UTF8: return "UTF-8";
        case QWTXT_M5_ENCODING_UTF16LE: return "UTF-16LE";
        case QWTXT_M5_ENCODING_UTF16BE: return "UTF-16BE";
        case QWTXT_M5_ENCODING_LATIN1: return "ISO-8859-1";
        case QWTXT_M5_ENCODING_UNKNOWN: return "unknown";
        default: return "invalid";
    }
}

const char *qwtxt_m5_status_name(QwTxtM5Status status) {
    switch (status) {
        case QWTXT_M5_OK: return "ok";
        case QWTXT_M5_E_INVALID_ARGUMENT: return "invalid_argument";
        case QWTXT_M5_E_OUT_OF_MEMORY: return "out_of_memory";
        case QWTXT_M5_E_INVALID_ENCODING: return "invalid_encoding";
        case QWTXT_M5_E_UNSUPPORTED_ENCODING: return "unsupported_encoding";
        case QWTXT_M5_E_RESOURCE_LIMIT: return "resource_limit";
        default: return "unknown";
    }
}

void qwtxt_m5_decode_result_clear(QwTxtM5DecodeResult *result) {
    if (result == NULL) return;
    free(result->utf8);
    memset(result, 0, sizeof(*result));
}

static QwTxtM5Status txt_reserve(QwTxtOut *out, size_t extra) {
    size_t need, capacity;
    uint8_t *grown;
    if (extra > SIZE_MAX - out->size) return QWTXT_M5_E_RESOURCE_LIMIT;
    need = out->size + extra;
    if (out->limit != 0u && (uint64_t)need > out->limit) return QWTXT_M5_E_RESOURCE_LIMIT;
    if (need <= out->capacity) return QWTXT_M5_OK;
    capacity = out->capacity == 0u ? 64u : out->capacity;
    while (capacity < need) {
        size_t next = capacity * 2u;
        if (next < capacity) { capacity = need; break; }
        capacity = next;
    }
    if (out->limit != 0u && (uint64_t)capacity > out->limit) capacity = (size_t)out->limit;
    if (capacity < need) capacity = need;
    grown = (uint8_t *)realloc(out->data, capacity);
    if (grown == NULL) return QWTXT_M5_E_OUT_OF_MEMORY;
    out->data = grown;
    out->capacity = capacity;
    return QWTXT_M5_OK;
}

static QwTxtM5Status txt_append(QwTxtOut *out, const uint8_t *bytes, size_t count) {
    QwTxtM5Status status = txt_reserve(out, count);
    if (status != QWTXT_M5_OK) return status;
    if (count != 0u) memcpy(out->data + out->size, bytes, count);
    out->size += count;
    return QWTXT_M5_OK;
}

static QwTxtM5Status txt_append_cp(QwTxtOut *out, uint32_t cp) {
    uint8_t bytes[4];
    size_t count;
    if (cp <= 0x7Fu) {
        bytes[0] = (uint8_t)cp; count = 1u;
    } else if (cp <= 0x7FFu) {
        bytes[0] = (uint8_t)(0xC0u | (cp >> 6));
        bytes[1] = (uint8_t)(0x80u | (cp & 0x3Fu)); count = 2u;
    } else if (cp <= 0xFFFFu) {
        bytes[0] = (uint8_t)(0xE0u | (cp >> 12));
        bytes[1] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        bytes[2] = (uint8_t)(0x80u | (cp & 0x3Fu)); count = 3u;
    } else {
        bytes[0] = (uint8_t)(0xF0u | (cp >> 18));
        bytes[1] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
        bytes[2] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        bytes[3] = (uint8_t)(0x80u | (cp & 0x3Fu)); count = 4u;
    }
    return txt_append(out, bytes, count);
}

static QwTxtM5Status txt_replacement(QwTxtOut *out, uint64_t *count,
                                     uint64_t *first_offset, uint64_t offset) {
    static const uint8_t replacement[3] = {QWTXT_FFFD};
    QwTxtM5Status status = txt_append(out, replacement, sizeof(replacement));
    if (status == QWTXT_M5_OK) {
        if (*count == 0u) *first_offset = offset;
        ++*count;
    }
    return status;
}

static QwTxtM5Status txt_decode_utf8(const uint8_t *source, size_t size,
                                     size_t offset, int replace, QwTxtOut *out,
                                     uint64_t *replacements, uint64_t *first_offset) {
    size_t i = offset;
    while (i < size) {
        uint8_t first = source[i];
        size_t need, k;
        uint32_t cp, minimum;
        QwTxtM5Status status;
        if (first < 0x80u) {
            status = txt_append(out, &first, 1u);
            if (status != QWTXT_M5_OK) return status;
            ++i;
            continue;
        }
        if (first >= 0xC2u && first <= 0xDFu) { need = 1u; cp = first & 0x1Fu; minimum = 0x80u; }
        else if (first >= 0xE0u && first <= 0xEFu) { need = 2u; cp = first & 0x0Fu; minimum = 0x800u; }
        else if (first >= 0xF0u && first <= 0xF4u) { need = 3u; cp = first & 0x07u; minimum = 0x10000u; }
        else {
            if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
            status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
            if (status != QWTXT_M5_OK) return status;
            ++i;
            continue;
        }
        for (k = 0u; k < need; ++k) {
            uint8_t next;
            if (i + 1u + k >= size) {
                if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
                status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
                if (status != QWTXT_M5_OK) return status;
                i += 1u + k;
                k = need + 1u;
                break;
            }
            next = source[i + 1u + k];
            if ((next & 0xC0u) != 0x80u) {
                if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
                status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
                if (status != QWTXT_M5_OK) return status;
                i += 1u + k;
                k = need + 1u;
                break;
            }
            if (k == 0u &&
                ((first == 0xE0u && next < 0xA0u) || (first == 0xEDu && next >= 0xA0u) ||
                 (first == 0xF0u && next < 0x90u) || (first == 0xF4u && next >= 0x90u))) {
                if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
                status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
                if (status != QWTXT_M5_OK) return status;
                i += 1u;
                k = need + 1u;
                break;
            }
            cp = (cp << 6) | (uint32_t)(next & 0x3Fu);
        }
        if (k == need + 1u) continue;
        if (cp < minimum || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
            status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
            if (status != QWTXT_M5_OK) return status;
        } else {
            status = txt_append(out, source + i, 1u + need);
            if (status != QWTXT_M5_OK) return status;
        }
        i += 1u + need;
    }
    return QWTXT_M5_OK;
}

static QwTxtM5Status txt_decode_utf16(const uint8_t *source, size_t size,
                                      size_t offset, int little, int replace,
                                      QwTxtOut *out, uint64_t *replacements,
                                      uint64_t *first_offset) {
    size_t i = offset;
    while (i < size) {
        uint16_t unit, low;
        uint32_t cp;
        QwTxtM5Status status;
        if (size - i < 2u) {
            if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
            status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
            if (status != QWTXT_M5_OK) return status;
            ++i;
            continue;
        }
        unit = little ? (uint16_t)(source[i] | ((uint16_t)source[i + 1u] << 8))
                      : (uint16_t)(((uint16_t)source[i] << 8) | source[i + 1u]);
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
            if (size - i >= 4u) {
                low = little ? (uint16_t)(source[i + 2u] | ((uint16_t)source[i + 3u] << 8))
                             : (uint16_t)(((uint16_t)source[i + 2u] << 8) | source[i + 3u]);
                if (low >= 0xDC00u && low <= 0xDFFFu) {
                    cp = 0x10000u + (((uint32_t)unit - 0xD800u) << 10) +
                         ((uint32_t)low - 0xDC00u);
                    status = txt_append_cp(out, cp);
                    if (status != QWTXT_M5_OK) return status;
                    i += 4u;
                    continue;
                }
            }
            if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
            status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
            if (status != QWTXT_M5_OK) return status;
            i += 2u;
            continue;
        }
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            if (!replace) { *first_offset = (uint64_t)i; return QWTXT_M5_E_INVALID_ENCODING; }
            status = txt_replacement(out, replacements, first_offset, (uint64_t)i);
            if (status != QWTXT_M5_OK) return status;
            i += 2u;
            continue;
        }
        status = txt_append_cp(out, unit);
        if (status != QWTXT_M5_OK) return status;
        i += 2u;
    }
    return QWTXT_M5_OK;
}

QwTxtM5Status qwtxt_m5_decode(const uint8_t *source, size_t size,
                              const QwTxtM5DecodeOptions *options,
                              QwTxtM5DecodeResult *out) {
    QwTxtM5Encoding hint = QWTXT_M5_ENCODING_UNKNOWN;
    int replace = 0, little = 0;
    size_t offset = 0u, i;
    uint64_t limit = 0u, replacements = 0u, first_offset = UINT64_MAX;
    QwTxtOut buffer;
    QwTxtM5Status status;
    if (out == NULL) return QWTXT_M5_E_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (source == NULL) return QWTXT_M5_E_INVALID_ARGUMENT;
    if (options != NULL) {
        if (options->struct_size < (uint32_t)sizeof(*options) ||
            options->abi_version != QWTXT_M5_ENCODING_ABI_VERSION) return QWTXT_M5_E_INVALID_ARGUMENT;
        hint = options->encoding_hint;
        replace = options->allow_replacement != 0;
        limit = options->max_output_bytes;
        if ((unsigned)hint > (unsigned)QWTXT_M5_ENCODING_LATIN1) return QWTXT_M5_E_UNSUPPORTED_ENCODING;
    }
    out->source_bytes = (uint64_t)size;
    if (size >= 3u && source[0] == 0xEFu && source[1] == 0xBBu && source[2] == 0xBFu) {
        out->encoding = QWTXT_M5_ENCODING_UTF8;
        out->has_bom = 1u; out->bom_bytes = 3u; offset = 3u;
    } else if (size >= 2u && source[0] == 0xFFu && source[1] == 0xFEu) {
        out->encoding = QWTXT_M5_ENCODING_UTF16LE;
        out->has_bom = 1u; out->bom_bytes = 2u; offset = 2u;
    } else if (size >= 2u && source[0] == 0xFEu && source[1] == 0xFFu) {
        out->encoding = QWTXT_M5_ENCODING_UTF16BE;
        out->has_bom = 1u; out->bom_bytes = 2u; offset = 2u;
    } else {
        out->encoding = hint == QWTXT_M5_ENCODING_UNKNOWN ? QWTXT_M5_ENCODING_UTF8 : hint;
    }
    memset(&buffer, 0, sizeof(buffer));
    buffer.limit = limit;
    if (out->encoding == QWTXT_M5_ENCODING_UTF8) {
        status = txt_decode_utf8(source, size, offset, replace, &buffer,
                                 &replacements, &first_offset);
    } else if (out->encoding == QWTXT_M5_ENCODING_LATIN1) {
        status = QWTXT_M5_OK;
        for (i = 0u; i < size; ++i) {
            status = txt_append_cp(&buffer, source[i]);
            if (status != QWTXT_M5_OK) break;
        }
    } else {
        little = out->encoding == QWTXT_M5_ENCODING_UTF16LE;
        status = txt_decode_utf16(source, size, offset, little, replace, &buffer,
                                  &replacements, &first_offset);
    }
    out->replacement_count = replacements;
    if (status != QWTXT_M5_OK) {
        free(buffer.data);
        out->error_offset = first_offset == UINT64_MAX ? 0u : first_offset;
        return status;
    }
    if (replacements != 0u) out->error_offset = first_offset;
    out->utf8 = buffer.data;
    out->size = buffer.size;
    return QWTXT_M5_OK;
}
