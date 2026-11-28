/* Quirewise::Txt contract tests. */

#include <stdio.h>
#include <string.h>

#include "quirewise/txt/txt.h"

static int g_failures;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

static QwDocument *read_text(const void *data, size_t size, int repair_level,
                             QwReport *report, int *status_out) {
    QwReadOptions options;
    QwSource source;
    QwDocument *document = NULL;
    int status;

    qw_read_options_init(&options);
    options.format_hint = "txt";
    options.repair_level = repair_level;
    CHECK(qw_source_memory(data, size, &source) == QW_STATUS_OK);
    status = qw_read(&source, &options, &document, report);
    qw_source_close(&source);
    if (status_out != NULL) {
        *status_out = status;
    }
    return document;
}

static void convert_text(const void *data, size_t size, QwBuffer *out,
                         QwReport *report, int *status_out) {
    QwConvertOptions options;
    QwSink sink;
    QwSource source;
    int status;

    qw_convert_options_init(&options);
    options.format_hint = "txt";
    qw_buffer_init(out);
    CHECK(qw_sink_memory(out, &sink) == QW_STATUS_OK);
    CHECK(qw_source_memory(data, size, &source) == QW_STATUS_OK);
    status = qw_convert(&source, "txt", &options, &sink, report);
    qw_source_close(&source);
    CHECK(qw_sink_close(&sink) == QW_STATUS_OK);
    if (status_out != NULL) {
        *status_out = status;
    }
}

static void check_provider(void) {
    const QwProvider *provider = quirewise_txt_provider();
    QwError error;
    QwBuffer json;

    qw_error_clear(&error);
    CHECK(provider != NULL);
    CHECK(provider != NULL && strcmp(provider->id, "txt") == 0);
    CHECK(provider != NULL && provider->read.tier == QW_TIER_T1);
    CHECK(provider != NULL && provider->read.quality == QW_QUALITY_A);
    CHECK(provider != NULL && provider->write.tier == QW_TIER_T1);
    CHECK(provider != NULL &&
          (provider->read.repair_levels & QW_REPAIR_MASK_R1) != 0);
    CHECK(provider != NULL &&
          (provider->read.repair_levels & QW_REPAIR_MASK_R2) != 0);

    qw_registry_clear();
    CHECK(quirewise_txt_register(&error) == QW_STATUS_OK);
    CHECK(quirewise_txt_register(&error) == QW_STATUS_OK);
    CHECK(qw_registry_provider_count() == 1);
    CHECK(qw_registry_find_reader_for_format("txt") == provider);
    CHECK(qw_registry_find_writer_for_target("txt") == provider);

    qw_buffer_init(&json);
    CHECK(qw_registry_describe_json(&json, &error) == QW_STATUS_OK);
    CHECK(strstr((const char *)json.data, "\"tier\":\"T1\"") != NULL);
    CHECK(strstr((const char *)json.data, "\"quality\":\"A\"") != NULL);
    qw_buffer_free(&json);
}

static void check_read(void) {
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;
    const char *bom_crlf = "\xEF\xBB\xBFh\xC3\xA9llo\r\nworld\r\n";
    const char *blanks = "a\n\nb\n\n\n";
    const char *formfeed = "page one\fpage two";

    CHECK(report != NULL);
    document = read_text(bom_crlf, strlen(bom_crlf), QW_REPAIR_NONE, report,
                         &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwFlowView *flow = qw_document_flow(document);
        CHECK(flow != NULL);
        CHECK(flow != NULL && flow->section_count == 1);
        CHECK(flow != NULL && flow->sections[0].block_count == 2);
        CHECK(flow != NULL &&
              strcmp(flow->sections[0].blocks[0].runs[0].text, "h\xC3\xA9llo") ==
                  0);
        CHECK(flow != NULL &&
              strcmp(flow->sections[0].blocks[1].runs[0].text, "world") == 0);
        CHECK(strcmp(qw_document_source(document)->format, "txt") == 0);
        CHECK(qw_document_source(document)->size == strlen(bom_crlf));
        CHECK(strncmp(qw_document_id(document), "sha256:", 7) == 0);
        qw_document_free(document);
    }

    document = read_text(blanks, strlen(blanks), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(qw_document_flow(document)->sections[0].block_count == 2);
        qw_document_free(document);
    }

    document =
        read_text(formfeed, strlen(formfeed), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = &qw_document_flow(document)->sections[0];
        CHECK(section->block_count == 3);
        CHECK(section->blocks[0].kind == QW_BLOCK_PARAGRAPH);
        CHECK(section->blocks[1].kind == QW_BLOCK_PAGE_BREAK);
        CHECK(section->blocks[2].kind == QW_BLOCK_PARAGRAPH);
        qw_document_free(document);
    }

    /* Empty input: an empty document, not an error. */
    document = read_text("", 0, QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(qw_document_flow(document)->sections[0].block_count == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

static void check_repair(void) {
    const char invalid[] = {'a', (char)0xC3, 'b', '\n'};
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_text(invalid, sizeof(invalid), QW_REPAIR_NONE, report,
                         &status);
    CHECK(status == QW_STATUS_ERR_FORMAT);
    CHECK(document == NULL);
    CHECK(qw_report_failed(report));
    CHECK(qw_report_error(report) != NULL &&
          strcmp(qw_report_error(report)->code, "txt/encoding") == 0);
    qw_document_free(document);

    qw_report_reset(report);
    document = read_text(invalid, sizeof(invalid), QW_REPAIR_R2, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwFlowView *flow = qw_document_flow(document);
        CHECK(flow != NULL && flow->sections[0].block_count == 1);
        CHECK(flow != NULL &&
              strstr(flow->sections[0].blocks[0].runs[0].text, "\xEF\xBF\xBD") !=
                  NULL);
        qw_document_free(document);
    }
    CHECK(qw_report_warning_count(report) == 1);
    CHECK(qw_report_repair_action_count(report) == 1);
    CHECK(qw_report_repair_action(report, 0) != NULL &&
          qw_report_repair_action(report, 0)->level == QW_REPAIR_R2);
    qw_report_destroy(report);
}

static void check_write(void) {
    const char *input = "alpha\n\nbeta\n";
    QwBuffer first;
    QwBuffer second;
    QwReport *report = qw_report_create();
    int status = 0;

    CHECK(report != NULL);
    convert_text(input, strlen(input), &first, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(first.size == 11);
    CHECK(first.data != NULL && memcmp(first.data, "alpha\nbeta\n", 11) == 0);

    /* Determinism: the same input converts to the same bytes. */
    qw_report_reset(report);
    convert_text(input, strlen(input), &second, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(first.size == second.size);
    CHECK(first.data != NULL && second.data != NULL &&
          memcmp(first.data, second.data, first.size) == 0);
    CHECK(qw_report_repair_action_count(report) == 0);
    qw_buffer_free(&first);
    qw_buffer_free(&second);

    /* Empty input converts to empty output. */
    convert_text("", 0, &first, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(first.size == 0);
    qw_buffer_free(&first);
    qw_report_destroy(report);
}

static void check_losses(void) {
    QwDocumentBuilder *builder;
    QwError error;
    QwDocument *document;
    QwArena *arena;
    QwSection *section;
    QwBlock *block;
    QwReport *report;
    QwBuffer output;
    QwSink sink;
    QwWriteOptions options;

    qw_error_clear(&error);
    builder = qw_document_builder_create(&error);
    CHECK(builder != NULL);
    if (builder == NULL) {
        return;
    }
    arena = qw_document_builder_arena(builder);
    section = qw_builder_add_flow_section(builder);
    block = qw_flow_section_add_block(section, QW_BLOCK_TABLE);
    CHECK(qw_block_init_table(block, 1, 2, 0) == QW_STATUS_OK);
    CHECK(qw_table_cell(block, 0, 0) != NULL);
    qw_table_cell(block, 0, 0)->text = qw_arena_strdup(arena, "left");
    qw_table_cell(block, 0, 1)->text = qw_arena_strdup(arena, "right");
    document = qw_document_builder_finish(builder, &error);
    CHECK(document != NULL);

    report = qw_report_create();
    qw_buffer_init(&output);
    CHECK(qw_sink_memory(&output, &sink) == QW_STATUS_OK);
    qw_write_options_init(&options);
    CHECK(qw_write(document, "txt", &options, &sink, report) == QW_STATUS_OK);
    CHECK(qw_sink_close(&sink) == QW_STATUS_OK);
    CHECK(output.size == 11);
    CHECK(output.data != NULL && memcmp(output.data, "left\tright\n", 11) == 0);
    CHECK(qw_report_loss_severity(report, QW_FEATURE_TABLE) ==
          QW_LOSS_CONTENT);
    qw_buffer_free(&output);
    qw_report_destroy(report);
    qw_document_free(document);
}

int main(void) {
    check_provider();
    check_read();
    check_repair();
    check_write();
    check_losses();
    if (g_failures != 0) {
        fprintf(stderr, "%d txt check(s) failed\n", g_failures);
        return 1;
    }
    printf("quirewise_txt: all checks passed\n");
    return 0;
}
