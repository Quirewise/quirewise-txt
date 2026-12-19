#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/text/text.h"

#include "text_reader.h"

/* --------------------------------------------------------------- formats --- */

static const char *const qw_text_formats[] = {
    "rtf", "asciidoc", "latex", "org", "rst",
    "textile", "typst", "mediawiki", "man"};

static const QwExtension qw_text_extensions[] = {
    {".rtf", "rtf"},       {".adoc", "asciidoc"}, {".asciidoc", "asciidoc"},
    {".asc", "asciidoc"},  {".tex", "latex"},     {".latex", "latex"},
    {".ltx", "latex"},     {".org", "org"},       {".rst", "rst"},
    {".textile", "textile"}, {".typ", "typst"},   {".wiki", "mediawiki"},
    {".mediawiki", "mediawiki"}, {".man", "man"}, {".roff", "man"},
    {".1", "man"},         {".2", "man"},         {".3", "man"},
    {".4", "man"},         {".5", "man"},         {".6", "man"},
    {".7", "man"},         {".8", "man"},         {".9", "man"}};

static const uint8_t qw_magic_rtf[] = {'{', '\\', 'r', 't', 'f'};
static const uint8_t qw_magic_latex[] = {'\\', 'd', 'o', 'c', 'u', 'm', 'e',
                                         'n', 't', 'c', 'l', 'a', 's', 's'};
static const uint8_t qw_magic_man[] = {'.', 'T', 'H', ' '};
static const uint8_t qw_magic_org[] = {'#', '+', 'T', 'I', 'T', 'L', 'E'};

static const QwMagic qw_text_magic[] = {
    {qw_magic_rtf, sizeof(qw_magic_rtf), 0, "rtf", 100},
    {qw_magic_latex, sizeof(qw_magic_latex), 0, "latex", 95},
    {qw_magic_man, sizeof(qw_magic_man), 0, "man", 90},
    {qw_magic_org, sizeof(qw_magic_org), 0, "org", 85}};

/* ---------------------------------------------------------------- helpers --- */

static const char *qw_text_basename(const char *path) {
    const char *slash;
    const char *backslash;
    const char *base;
    if (path == NULL) {
        return "text";
    }
    slash = strrchr(path, '/');
    backslash = strrchr(path, '\\');
    base = path;
    if (slash != NULL && slash + 1 > base) {
        base = slash + 1;
    }
    if (backslash != NULL && backslash + 1 > base) {
        base = backslash + 1;
    }
    return base[0] != '\0' ? base : "text";
}

static int qw_text_status_to_core(int reader_status, QwReport *report,
                                  const char *code) {
    QwStatus status;
    switch (reader_status) {
    case QWTEXT_READER_INVALID_ARGUMENT:
        status = QW_STATUS_ERR_INVALID_ARGUMENT;
        break;
    case QWTEXT_READER_OUT_OF_MEMORY:
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        break;
    case QWTEXT_READER_FORMAT_ERROR:
        status = QW_STATUS_ERR_FORMAT;
        break;
    case QWTEXT_READER_UNSUPPORTED:
        status = QW_STATUS_ERR_UNSUPPORTED;
        break;
    case QWTEXT_READER_RESOURCE_LIMIT:
        status = QW_STATUS_ERR_RESOURCE_LIMIT;
        break;
    case QWTEXT_READER_ENCODING_ERROR:
        status = QW_STATUS_ERR_DECODE;
        break;
    default:
        status = QW_STATUS_ERR_INTERNAL;
        break;
    }
    if (report != NULL) {
        qw_report_add_error(report, status, code,
                            "the text converter rejected the input");
    }
    return status;
}

static const char *qw_text_copy_string(QwArena *arena, const char *text) {
    return text != NULL ? qw_arena_strdup(arena, text) : NULL;
}

static int qw_text_copy_run(QwArena *arena, QwRun *dst, const QwRun *src) {
    dst->text = qw_arena_strdup(arena, src->text != NULL ? src->text : "");
    if (dst->text == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    dst->style = src->style;
    dst->style.font_family =
        qw_text_copy_string(arena, src->style.font_family);
    dst->style.font_name = qw_text_copy_string(arena, src->style.font_name);
    dst->style.language = qw_text_copy_string(arena, src->style.language);
    dst->href = qw_text_copy_string(arena, src->href);
    dst->bbox = src->bbox;
    dst->has_bbox = src->has_bbox;
    dst->confidence = src->confidence;
    dst->has_confidence = src->has_confidence;
    return QW_STATUS_OK;
}

static int qw_text_copy_cell(QwArena *arena, QwCell *dst, const QwCell *src) {
    size_t index;
    dst->row = src->row;
    dst->column = src->column;
    dst->row_span = src->row_span;
    dst->column_span = src->column_span;
    dst->is_header = src->is_header;
    dst->text = qw_text_copy_string(arena, src->text);
    dst->bbox = src->bbox;
    dst->has_bbox = src->has_bbox;
    if (src->run_count == 0u) {
        dst->runs = NULL;
        dst->run_count = 0u;
        return QW_STATUS_OK;
    }
    dst->runs = (QwRun *)qw_arena_alloc(arena,
                                        src->run_count * sizeof(QwRun), 8);
    if (dst->runs == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    dst->run_count = src->run_count;
    for (index = 0; index < src->run_count; index++) {
        int status = qw_text_copy_run(arena, &dst->runs[index],
                                      &src->runs[index]);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}

static int qw_text_copy_table(QwArena *arena, QwBlock *dst,
                              const QwBlock *src) {
    size_t index;
    int status = qw_block_init_table(dst, src->table.row_count,
                                     src->table.column_count,
                                     src->table.has_header);
    if (status != QW_STATUS_OK) {
        return status;
    }
    dst->table.bbox = src->table.bbox;
    dst->table.has_bbox = src->table.has_bbox;
    dst->table.confidence = src->table.confidence;
    dst->table.has_confidence = src->table.has_confidence;
    for (index = 0; index < src->table.cell_count; index++) {
        const QwCell *source_cell = &src->table.cells[index];
        QwCell *target_cell =
            qw_table_cell(dst, source_cell->row, source_cell->column);
        if (target_cell == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        status = qw_text_copy_cell(arena, target_cell, source_cell);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}

static int qw_text_copy_block(QwArena *arena, QwSection *section,
                              const QwBlock *src) {
    QwBlock *dst = qw_flow_section_add_block(section, src->kind);
    size_t index;
    int status;
    if (dst == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    dst->heading_level = src->heading_level;
    dst->list = src->list;
    dst->list.marker = qw_text_copy_string(arena, src->list.marker);
    dst->language = qw_text_copy_string(arena, src->language);
    dst->bbox = src->bbox;
    dst->has_bbox = src->has_bbox;
    dst->confidence = src->confidence;
    dst->has_confidence = src->has_confidence;
    if (src->kind == QW_BLOCK_TABLE) {
        status = qw_text_copy_table(arena, dst, src);
        if (status != QW_STATUS_OK) {
            return status;
        }
    } else if (src->kind == QW_BLOCK_FIGURE) {
        status = qw_block_set_figure(dst, &src->figure.image,
                                     src->figure.caption);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    for (index = 0; index < src->run_count; index++) {
        QwRun *run = qw_block_add_run(dst);
        if (run == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        status = qw_text_copy_run(arena, run, &src->runs[index]);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}

static int qw_text_copy_flow(QwDocumentBuilder *builder,
                             const QwDocument *parsed) {
    const QwFlowView *flow = qw_document_flow(parsed);
    QwArena *arena = qw_document_builder_arena(builder);
    size_t section_index;
    size_t block_index;
    if (flow == NULL) {
        return QW_STATUS_ERR_FORMAT;
    }
    for (section_index = 0; section_index < flow->section_count;
         section_index++) {
        const QwSection *source_section = &flow->sections[section_index];
        QwSection *target_section = qw_builder_add_flow_section(builder);
        if (target_section == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (block_index = 0; block_index < source_section->block_count;
             block_index++) {
            int status = qw_text_copy_block(
                arena, target_section, &source_section->blocks[block_index]);
            if (status != QW_STATUS_OK) {
                return status;
            }
        }
    }
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------------ read --- */

static int qw_text_read(const QwProvider *provider, QwSource *source,
                        const QwReadOptions *options,
                        QwDocumentBuilder *builder, QwReport *report) {
    QwBuffer raw;
    QwLimits limits;
    QwError error;
    QwTextReaderResult converted;
    QwSource nested;
    QwReadOptions nested_options;
    QwReport *nested_report = NULL;
    QwDocument *parsed = NULL;
    QwMetadata *metadata;
    const char *format;
    const char *path;
    const char *title;
    int status;

    (void)provider;
    if (options != NULL && options->has_page_range) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "text/page_range_unsupported",
                                "markup text has no pages; a page range does not apply");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    format = options != NULL && options->format_hint != NULL
                 ? options->format_hint
                 : "rtf";
    path = options != NULL ? options->source_path : NULL;

    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
    }
    qw_limits_apply_defaults(&limits);
    qw_buffer_init(&raw);
    qw_error_clear(&error);
    status = qw_source_read_all(source, &raw, &limits, &error);
    if (status != QW_STATUS_OK) {
        if (report != NULL) {
            qw_report_set_error(report, &error);
        }
        qw_buffer_free(&raw);
        return status;
    }

    memset(&converted, 0, sizeof(converted));
    status = qwtext_reader_convert(raw.data, raw.size, format, &converted);
    if (status != QWTEXT_READER_OK) {
        qw_buffer_free(&raw);
        return qw_text_status_to_core(status, report, "text/convert_failed");
    }

    status = qw_source_memory(converted.output, converted.output_size, &nested);
    if (status != QW_STATUS_OK) {
        qwtext_reader_result_free(&converted);
        qw_buffer_free(&raw);
        return status;
    }
    qw_read_options_init(&nested_options);
    nested_options.format_hint = converted.output_is_html ? "html" : "md";
    nested_options.source_path = path;
    nested_options.limits = limits;
    nested_report = qw_report_create();
    if (nested_report == NULL) {
        qw_source_close(&nested);
        qwtext_reader_result_free(&converted);
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    status = qw_read(&nested, &nested_options, &parsed, nested_report);
    qw_source_close(&nested);
    if (status != QW_STATUS_OK || parsed == NULL) {
        const QwError *nested_error = qw_report_error(nested_report);
        if (report != NULL && nested_error != NULL) {
            qw_report_set_error(report, nested_error);
        }
        qw_report_destroy(nested_report);
        qwtext_reader_result_free(&converted);
        qw_buffer_free(&raw);
        return status != QW_STATUS_OK ? status : QW_STATUS_ERR_FORMAT;
    }

    status = qw_document_builder_set_source(builder, format, raw.size, path);
    if (status != QW_STATUS_OK) {
        qw_document_free(parsed);
        qw_report_destroy(nested_report);
        qwtext_reader_result_free(&converted);
        qw_buffer_free(&raw);
        return status;
    }
    status = qw_document_builder_enable_view(builder, QW_VIEW_FLOW);
    if (status == QW_STATUS_OK) {
        title = converted.title != NULL ? converted.title
                                        : qw_text_basename(path);
        metadata = qw_document_builder_metadata(builder);
        if (metadata != NULL) {
            metadata->title = qw_arena_strdup(
                qw_document_builder_arena(builder), title);
        }
        status = qw_text_copy_flow(builder, parsed);
    }
    if (status == QW_STATUS_OK && converted.omitted_images) {
        (void)qw_document_builder_add_loss(
            builder, QW_FEATURE_IMAGE, QW_LOSS_CONTENT,
            "images were omitted by the markup converter");
    }
    if (status == QW_STATUS_OK && converted.dropped_links) {
        (void)qw_document_builder_add_loss(
            builder, QW_FEATURE_LINK, QW_LOSS_COSMETIC,
            "unsafe links were dropped by the markup converter");
    }
    if (status == QW_STATUS_OK &&
        (converted.skipped_constructs || converted.unsupported_macros)) {
        (void)qw_document_builder_add_loss(
            builder, QW_FEATURE_STYLE, QW_LOSS_COSMETIC,
            "some markup constructs were approximated or skipped");
        (void)qw_document_builder_add_warning(
            builder, "text/converter_notes",
            "the converter skipped or approximated constructs", NULL);
    }
    if (status == QW_STATUS_OK && report != NULL) {
        QwMetrics *metrics = qw_report_metrics(report);
        metrics->bytes_read = raw.size;
    }
    qw_document_free(parsed);
    qw_report_destroy(nested_report);
    qwtext_reader_result_free(&converted);
    qw_buffer_free(&raw);
    return status;
}

/* -------------------------------------------------------------- provider --- */

static const QwProvider qw_text_provider_descriptor = {
    "text",
    "1",
    qw_text_formats,
    sizeof(qw_text_formats) / sizeof(qw_text_formats[0]),
    qw_text_extensions,
    sizeof(qw_text_extensions) / sizeof(qw_text_extensions[0]),
    {QW_VIEW_MASK(QW_VIEW_FLOW), QW_TIER_T2, QW_QUALITY_B, 0, qw_text_read},
    {NULL, 0, QW_VIEW_MASK(QW_VIEW_FLOW), QW_VIEW_MASK(QW_VIEW_FLOW), 0,
     QW_TIER_T3, QW_QUALITY_C, NULL},
    {0, 0, 0, 0, 0, 0, 0},
    {"corpus/quirewise-txt/text@1.0", NULL, 0, "reports/quirewise-txt/text.json"},
    qw_text_magic,
    sizeof(qw_text_magic) / sizeof(qw_text_magic[0])};

const QwProvider *quirewise_text_provider(void) {
    return &qw_text_provider_descriptor;
}

QwStatus quirewise_text_register(QwError *error) {
    return qw_registry_register(&qw_text_provider_descriptor, error);
}


