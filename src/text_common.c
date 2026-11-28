#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text_internal.h"

/* --------------------------------------------------------------- source -- */

int qw_text_read_source(QwSource *source, const QwReadOptions *options,
                        QwBuffer *out, QwReport *report, const char *domain) {
    QwLimits limits;
    QwError error;
    int status;

    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
    }
    qw_limits_apply_defaults(&limits);
    qw_error_clear(&error);
    status = qw_source_read_all(source, out, &limits, &error);
    if (status != QW_STATUS_OK && report != NULL) {
        qw_report_set_error(report, &error);
    }
    (void)domain;
    return status;
}

/* ---------------------------------------------------------------- utf8 --- */

static size_t qw_utf8_sequence(const unsigned char *p, size_t remaining) {
    unsigned char lead;
    size_t length;
    size_t i;

    if (remaining == 0) {
        return 0;
    }
    lead = p[0];
    if (lead < 0x80u) {
        return 1;
    }
    if ((lead & 0xE0u) == 0xC0u) {
        length = 2;
        if (lead < 0xC2u) {
            return 0;
        }
    } else if ((lead & 0xF0u) == 0xE0u) {
        length = 3;
    } else if ((lead & 0xF8u) == 0xF0u) {
        length = 4;
        if (lead > 0xF4u) {
            return 0;
        }
    } else {
        return 0;
    }
    if (length > remaining) {
        return 0;
    }
    for (i = 1; i < length; i++) {
        if ((p[i] & 0xC0u) != 0x80u) {
            return 0;
        }
    }
    if (length == 3) {
        if (lead == 0xE0u && p[1] < 0xA0u) {
            return 0;
        }
        if (lead == 0xEDu && p[1] >= 0xA0u) {
            return 0;
        }
    }
    if (length == 4) {
        if (lead == 0xF0u && p[1] < 0x90u) {
            return 0;
        }
        if (lead == 0xF4u && p[1] >= 0x90u) {
            return 0;
        }
    }
    return length;
}

int qw_text_append_codepoint(QwBuffer *out, uint32_t codepoint) {
    unsigned char bytes[4];
    size_t length;

    if (codepoint > 0x10FFFFu || (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) {
        codepoint = 0xFFFDu;
    }
    if (codepoint < 0x80u) {
        bytes[0] = (unsigned char)codepoint;
        length = 1;
    } else if (codepoint < 0x800u) {
        bytes[0] = (unsigned char)(0xC0u | (codepoint >> 6));
        bytes[1] = (unsigned char)(0x80u | (codepoint & 0x3Fu));
        length = 2;
    } else if (codepoint < 0x10000u) {
        bytes[0] = (unsigned char)(0xE0u | (codepoint >> 12));
        bytes[1] = (unsigned char)(0x80u | ((codepoint >> 6) & 0x3Fu));
        bytes[2] = (unsigned char)(0x80u | (codepoint & 0x3Fu));
        length = 3;
    } else {
        bytes[0] = (unsigned char)(0xF0u | (codepoint >> 18));
        bytes[1] = (unsigned char)(0x80u | ((codepoint >> 12) & 0x3Fu));
        bytes[2] = (unsigned char)(0x80u | ((codepoint >> 6) & 0x3Fu));
        bytes[3] = (unsigned char)(0x80u | (codepoint & 0x3Fu));
        length = 4;
    }
    return qw_buffer_append(out, bytes, length);
}

int qw_text_decode_utf8(const uint8_t *data, size_t size, int repair_level,
                        QwBuffer *out, QwReport *report, const char *domain) {
    size_t index = 0;
    size_t replaced = 0;
    size_t offset = 0;

    if (size >= 3u && data[0] == 0xEFu && data[1] == 0xBBu && data[2] == 0xBFu) {
        offset = 3u;
    }
    while (index + offset < size) {
        size_t length = qw_utf8_sequence(data + offset + index,
                                         size - offset - index);
        if (length > 0) {
            if (qw_buffer_append(out, data + offset + index, length) !=
                QW_STATUS_OK) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            index += length;
            continue;
        }
        if (repair_level >= QW_REPAIR_R2) {
            static const uint8_t replacement[3] = {0xEFu, 0xBFu, 0xBDu};
            if (qw_buffer_append(out, replacement, 3) != QW_STATUS_OK) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            replaced++;
            index++;
            continue;
        }
        if (report != NULL) {
            QwError error;
            char location[64];
            char code[64];
            snprintf(location, sizeof(location), "byte %llu",
                     (unsigned long long)(offset + index));
            snprintf(code, sizeof(code), "%s/encoding",
                     domain != NULL ? domain : "text");
            qw_error_set(&error, QW_STATUS_ERR_FORMAT, code,
                         "the input is not valid UTF-8");
            qw_error_set_location(&error, location);
            qw_error_set_remediation(
                &error, "convert the file to UTF-8 or read with repair level R2");
            qw_report_set_error(report, &error);
        }
        return QW_STATUS_ERR_FORMAT;
    }
    if (replaced > 0 && report != NULL) {
        char detail[96];
        char code[64];
        snprintf(detail, sizeof(detail),
                 "%llu malformed byte(s) replaced with U+FFFD",
                 (unsigned long long)replaced);
        snprintf(code, sizeof(code), "%s/invalid_utf8",
                 domain != NULL ? domain : "text");
        qw_report_add_warning(report, code, detail, NULL);
        qw_report_add_repair_action(report, QW_REPAIR_R2, QW_DAMAGE_ENCODING,
                                    "text/replace_invalid_utf8", detail, 1.0, 1);
    }
    return QW_STATUS_OK;
}

size_t qw_text_normalize_newlines(uint8_t *data, size_t size) {
    size_t read_index = 0;
    size_t write_index = 0;
    while (read_index < size) {
        uint8_t byte = data[read_index++];
        if (byte == '\r') {
            if (read_index < size && data[read_index] == '\n') {
                read_index++;
            }
            byte = '\n';
        }
        data[write_index++] = byte;
    }
    return write_index;
}

/* -------------------------------------------------------------- entities -- */

typedef struct QwEntity {
    const char *name;
    uint32_t codepoint;
} QwEntity;

static const QwEntity qw_entities[] = {
    {"amp", 0x26u},      {"lt", 0x3Cu},        {"gt", 0x3Eu},
    {"quot", 0x22u},     {"apos", 0x27u},      {"nbsp", 0x00A0u},
    {"copy", 0x00A9u},   {"reg", 0x00AEu},     {"trade", 0x2122u},
    {"hellip", 0x2026u}, {"mdash", 0x2014u},   {"ndash", 0x2013u},
    {"laquo", 0x00ABu},  {"raquo", 0x00BBu},   {"ldquo", 0x201Cu},
    {"rdquo", 0x201Du},  {"lsquo", 0x2018u},   {"rsquo", 0x2019u},
    {"times", 0x00D7u},  {"divide", 0x00F7u},  {"deg", 0x00B0u},
    {"plusmn", 0x00B1u}, {"frac12", 0x00BDu},  {"sup2", 0x00B2u},
    {"sup3", 0x00B3u},   {"euro", 0x20ACu},    {"pound", 0x00A3u},
    {"yen", 0x00A5u},    {"cent", 0x00A2u},    {"sect", 0x00A7u},
    {"para", 0x00B6u},   {"middot", 0x00B7u},  {"bull", 0x2022u},
    {"dagger", 0x2020u}, {"permil", 0x2030u},  {"prime", 0x2032u},
    {"larr", 0x2190u},   {"rarr", 0x2192u},    {"uarr", 0x2191u},
    {"darr", 0x2193u},   {"harr", 0x2194u},    {"check", 0x2713u},
    {"star", 0x2606u},   {"alpha", 0x03B1u},   {"beta", 0x03B2u},
    {"gamma", 0x03B3u},  {"delta", 0x03B4u},   {"pi", 0x03C0u},
    {"sigma", 0x03C3u},  {"omega", 0x03C9u},   {"mu", 0x03BCu},
};

static int qw_entity_raw(QwBuffer *out, const char *name, size_t length) {
    if (qw_buffer_append_byte(out, '&') != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (qw_buffer_append(out, name, length) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    return qw_buffer_append_byte(out, ';');
}

int qw_text_decode_entity(QwBuffer *out, const char *name, size_t length) {
    size_t i;

    if (out == NULL || name == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (length > 1 && name[0] == '#') {
        uint32_t value = 0;
        size_t index = 1;
        int hex = 0;
        if (name[1] == 'x' || name[1] == 'X') {
            hex = 1;
            index = 2;
        }
        if (index >= length) {
            return qw_entity_raw(out, name, length);
        }
        for (; index < length; index++) {
            unsigned char c = (unsigned char)name[index];
            uint32_t digit;
            if (hex) {
                if (c >= '0' && c <= '9') {
                    digit = (uint32_t)(c - '0');
                } else if (c >= 'a' && c <= 'f') {
                    digit = (uint32_t)(c - 'a' + 10);
                } else if (c >= 'A' && c <= 'F') {
                    digit = (uint32_t)(c - 'A' + 10);
                } else {
                    return qw_entity_raw(out, name, length);
                }
                value = value * 16u + digit;
            } else {
                if (c < '0' || c > '9') {
                    return qw_entity_raw(out, name, length);
                }
                value = value * 10u + (uint32_t)(c - '0');
            }
            if (value > 0x10FFFFu) {
                value = 0xFFFDu;
            }
        }
        return qw_text_append_codepoint(out, value);
    }
    for (i = 0; i < sizeof(qw_entities) / sizeof(qw_entities[0]); i++) {
        if (strlen(qw_entities[i].name) == length &&
            memcmp(qw_entities[i].name, name, length) == 0) {
            return qw_text_append_codepoint(out, qw_entities[i].codepoint);
        }
    }
    return qw_entity_raw(out, name, length);
}

/* --------------------------------------------------------------- builder -- */

QwRun *qw_text_add_run(QwDocumentBuilder *builder, QwBlock *block,
                       const char *text, size_t length) {
    QwRun *run;
    char *copy;
    if (builder == NULL || block == NULL) {
        return NULL;
    }
    run = qw_block_add_run(block);
    if (run == NULL) {
        return NULL;
    }
    copy = qw_arena_strndup(qw_document_builder_arena(builder), text, length);
    if (copy == NULL) {
        return NULL;
    }
    run->text = copy;
    return run;
}

QwBlock *qw_text_add_paragraph(QwDocumentBuilder *builder, QwSection *section,
                               const char *text, size_t length) {
    QwBlock *block;
    if (builder == NULL || section == NULL) {
        return NULL;
    }
    block = qw_flow_section_add_block(section, QW_BLOCK_PARAGRAPH);
    if (block == NULL) {
        return NULL;
    }
    if (length > 0 && qw_text_add_run(builder, block, text, length) == NULL) {
        return NULL;
    }
    return block;
}
