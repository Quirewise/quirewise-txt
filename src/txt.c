#include <stdio.h>
#include <string.h>

#include "quirewise/txt/txt.h"

/* ------------------------------------------------------------- helpers --- */

static const char *const qw_txt_formats[] = {"txt"};
static const char *const qw_txt_targets[] = {"txt"};
static const char *const qw_txt_oracles[] = {"cmp"};
static const QwExtension qw_txt_extensions[] = {{".txt", "txt"},
                                                {".text", "txt"}};

/*
 * Returns the length of the valid UTF-8 sequence starting at `p`, or 0 when the
 * sequence is malformed, truncated, overlong or a surrogate.
 */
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
            return 0; /* overlong */
        }
        if (lead == 0xEDu && p[1] >= 0xA0u) {
            return 0; /* surrogate */
        }
    }
    if (length == 4) {
        if (lead == 0xF0u && p[1] < 0x90u) {
            return 0; /* overlong */
        }
        if (lead == 0xF4u && p[1] >= 0x90u) {
            return 0; /* above U+10FFFF */
        }
    }
    return length;
}

static size_t qw_txt_skip_bom(const uint8_t *data, size_t size) {
    if (size >= 3u && data[0] == 0xEFu && data[1] == 0xBBu && data[2] == 0xBFu) {
        return 3u;
    }
    return 0u;
}

/* Normalises CRLF and CR to LF in place; returns the new length. */
static size_t qw_txt_normalize_newlines(uint8_t *data, size_t size) {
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

static int qw_txt_decode(const uint8_t *data,
                         size_t size, int repair_level, QwBuffer *out,
                         QwReport *report) {
    size_t index = 0;
    size_t replaced = 0;
    size_t stripped = 0;


    while (index < size) {
        size_t length = qw_utf8_sequence(data + index, size - index);
        if (length > 0) {
            if (length == 1 && data[index] == 0 && repair_level >= QW_REPAIR_R1) {
                stripped++;
                index++;
                continue;
            }
            if (qw_buffer_append(out, data + index, length) != QW_STATUS_OK) {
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
            char location[64];
            QwError error;
            snprintf(location, sizeof(location), "byte %llu",
                     (unsigned long long)index);
            qw_error_set(&error, QW_STATUS_ERR_FORMAT, "txt/encoding",
                         "the input is not valid UTF-8");
            qw_error_set_location(&error, location);
            qw_error_set_remediation(
                &error, "convert the file to UTF-8 or read with repair level R2");
            qw_report_set_error(report, &error);
        }
        return QW_STATUS_ERR_FORMAT;
    }
    if (stripped > 0 && report != NULL) {
        char detail[96];
        snprintf(detail, sizeof(detail),
                 "%llu NUL byte(s) stripped from the text",
                 (unsigned long long)stripped);
        qw_report_add_warning(report, "txt/nul_bytes", detail, NULL);
        qw_report_add_repair_action(report, QW_REPAIR_R1, QW_DAMAGE_STRUCTURE,
                                    "txt/strip_nul", detail, 1.0, 1);
    }
    if (replaced > 0 && report != NULL) {
        char detail[96];
        snprintf(detail, sizeof(detail),
                 "%llu malformed byte(s) replaced with U+FFFD",
                 (unsigned long long)replaced);
        qw_report_add_warning(report, "txt/invalid_utf8", detail, NULL);
        qw_report_add_repair_action(report, QW_REPAIR_R2, QW_DAMAGE_ENCODING,
                                    "txt/replace_invalid_utf8", detail, 1.0, 1);
    }
    return QW_STATUS_OK;
}

static int qw_txt_add_line(QwDocumentBuilder *builder, QwSection *section,
                           const uint8_t *text, size_t length) {
    QwArena *arena = qw_document_builder_arena(builder);
    QwBlock *block;
    QwRun *run;

    if (length == 0) {
        return QW_STATUS_OK;
    }
    block = qw_flow_section_add_block(section, QW_BLOCK_PARAGRAPH);
    if (block == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    run = qw_block_add_run(block);
    if (run == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    run->text = qw_arena_strndup(arena, (const char *)text, length);
    return run->text == NULL ? QW_STATUS_ERR_OUT_OF_MEMORY : QW_STATUS_OK;
}

static int qw_txt_add_page_break(QwDocumentBuilder *builder,
                                 QwSection *section) {
    (void)builder;
    return qw_flow_section_add_block(section, QW_BLOCK_PAGE_BREAK) != NULL
               ? QW_STATUS_OK
               : QW_STATUS_ERR_OUT_OF_MEMORY;
}

/* ---------------------------------------------------------------- read --- */

static int qw_txt_read(const QwProvider *provider, QwSource *source,
                       const QwReadOptions *options, QwDocumentBuilder *builder,
                       QwReport *report) {
    QwBuffer raw;
    QwBuffer decoded;
    QwLimits limits;
    QwError error;
    QwSection *section;
    size_t offset;
    size_t start = 0;
    size_t index;
    int repair_level = options != NULL ? options->repair_level : QW_REPAIR_NONE;
    int status;

    (void)provider;
    if (options != NULL && options->has_page_range) {
        if (report != NULL) {
            QwError page_error;
            qw_error_set(&page_error, QW_STATUS_ERR_UNSUPPORTED,
                         "txt/page_range_unsupported",
                         "plain text has no pages; a page range does not apply");
            qw_error_set_remediation(&page_error,
                                     "drop --pages when reading plain text");
            qw_report_set_error(report, &page_error);
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
    }
    qw_limits_apply_defaults(&limits);

    qw_buffer_init(&raw);
    qw_buffer_init(&decoded);
    qw_error_clear(&error);
    status = qw_source_read_all(source, &raw, &limits, &error);
    if (status != QW_STATUS_OK) {
        if (report != NULL) {
            qw_report_set_error(report, &error);
        }
        qw_buffer_free(&raw);
        return status;
    }

    offset = qw_txt_skip_bom(raw.data, raw.size);
    status = qw_txt_decode(raw.data + offset, raw.size - offset,
                           repair_level, &decoded, report);
    qw_buffer_free(&raw);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&decoded);
        return status;
    }

    decoded.size = qw_txt_normalize_newlines(decoded.data, decoded.size);
    section = qw_builder_add_flow_section(builder);
    if (section == NULL) {
        qw_buffer_free(&decoded);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }

    for (index = 0; index <= decoded.size; index++) {
        int at_end = index == decoded.size;
        uint8_t byte = at_end ? (uint8_t)'\n' : decoded.data[index];
        if (byte == '\n' || byte == '\f') {
            status = qw_txt_add_line(builder, section, decoded.data + start,
                                     index - start);
            if (status == QW_STATUS_OK && byte == '\f') {
                status = qw_txt_add_page_break(builder, section);
            }
            start = index + 1;
            if (status != QW_STATUS_OK) {
                qw_buffer_free(&decoded);
                return status;
            }
        }
    }
    qw_buffer_free(&decoded);

    if (report != NULL) {
        qw_report_metrics(report)->bytes_read = raw.size;
    }
    return QW_STATUS_OK;
}

/* --------------------------------------------------------------- write --- */

static int qw_txt_write_runs(QwSink *sink, const QwRun *runs, size_t count,
                             int *wrote) {
    size_t i;
    for (i = 0; i < count; i++) {
        const char *text = runs[i].text != NULL ? runs[i].text : "";
        size_t length = strlen(text);
        if (length == 0) {
            continue;
        }
        if (qw_sink_write_all(sink, text, length) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
        *wrote = 1;
    }
    return QW_STATUS_OK;
}

static int qw_txt_write_table(QwSink *sink, const QwTable *table) {
    size_t row;
    size_t column;
    for (row = 0; row < table->row_count; row++) {
        for (column = 0; column < table->column_count; column++) {
            const QwCell *cell =
                &table->cells[row * table->column_count + column];
            int wrote = 0;
            if (column > 0 &&
                qw_sink_write_all(sink, "\t", 1) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
            if (cell->text != NULL && cell->text[0] != '\0') {
                if (qw_sink_write_all(sink, cell->text, strlen(cell->text)) !=
                    QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            } else if (qw_txt_write_runs(sink, cell->runs, cell->run_count,
                                         &wrote) != QW_STATUS_OK) {
                return QW_STATUS_ERR_IO;
            }
        }
        if (qw_sink_write_all(sink, "\n", 1) != QW_STATUS_OK) {
            return QW_STATUS_ERR_IO;
        }
    }
    return QW_STATUS_OK;
}

static int qw_txt_write(const QwProvider *provider, const QwDocument *document,
                        const QwWriteOptions *options, QwSink *sink,
                        QwReport *report) {
    const QwFlowView *flow;
    size_t section_index;
    size_t block_index;
    size_t run_index;

    (void)provider;
    (void)options;
    (void)report;
    flow = qw_document_flow(document);
    if (flow == NULL) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (section_index = 0; section_index < flow->section_count;
         section_index++) {
        const QwSection *section = &flow->sections[section_index];
        for (block_index = 0; block_index < section->block_count;
             block_index++) {
            const QwBlock *block = &section->blocks[block_index];
            if (block->kind == QW_BLOCK_PAGE_BREAK) {
                if (qw_sink_write_all(sink, "\f", 1) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                continue;
            }
            if (block->kind == QW_BLOCK_TABLE) {
                if (qw_txt_write_table(sink, &block->table) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
                continue;
            }
            {
                int wrote = 0;
                for (run_index = 0; run_index < block->run_count; run_index++) {
                    const char *text = block->runs[run_index].text != NULL
                                           ? block->runs[run_index].text
                                           : "";
                    size_t length = strlen(text);
                    if (length == 0) {
                        continue;
                    }
                    if (qw_sink_write_all(sink, text, length) != QW_STATUS_OK) {
                        return QW_STATUS_ERR_IO;
                    }
                    wrote = 1;
                }
                if (block->kind == QW_BLOCK_FIGURE) {
                    const char *figure_text =
                        block->figure.caption != NULL &&
                                block->figure.caption[0] != '\0'
                            ? block->figure.caption
                            : block->figure.image.alt;
                    if (figure_text != NULL && figure_text[0] != '\0') {
                        if (wrote &&
                            qw_sink_write_all(sink, "\n", 1) != QW_STATUS_OK) {
                            return QW_STATUS_ERR_IO;
                        }
                        if (qw_sink_write_all(sink, figure_text,
                                              strlen(figure_text)) !=
                            QW_STATUS_OK) {
                            return QW_STATUS_ERR_IO;
                        }
                        wrote = 1;
                    }
                }
                if (wrote &&
                    qw_sink_write_all(sink, "\n", 1) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_IO;
                }
            }
        }
    }
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------ provider --- */

static const QwProvider qw_txt_provider_descriptor = {
    "txt",
    "1",
    qw_txt_formats,
    1,
    qw_txt_extensions,
    2,
    {QW_VIEW_MASK(QW_VIEW_FLOW), QW_TIER_T1, QW_QUALITY_A,
     QW_REPAIR_MASK_R1 | QW_REPAIR_MASK_R2, qw_txt_read},
    {qw_txt_targets, 1, QW_VIEW_MASK(QW_VIEW_FLOW), QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_FEATURE_TEXT, QW_TIER_T1, QW_QUALITY_A, qw_txt_write},
    {0, 0, 0, 0, 0, 0, 0},
    {"corpus/quirewise-txt/txt@1.0", qw_txt_oracles, 1, "reports/quirewise-txt/txt.json"},
    NULL,
    0};

const QwProvider *quirewise_txt_provider(void) {
    return &qw_txt_provider_descriptor;
}

QwStatus quirewise_txt_register(QwError *error) {
    return qw_registry_register(&qw_txt_provider_descriptor, error);
}
