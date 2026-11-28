/* HTML and Markdown writer tests over a hand-built Flow document. */

#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/txt/txt.h"

static int g_failures;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

static QwRun *add_run(QwDocumentBuilder *builder, QwBlock *block,
                      const char *text) {
    QwRun *run = qw_block_add_run(block);
    if (run != NULL) {
        run->text = qw_arena_strdup(qw_document_builder_arena(builder), text);
    }
    return run;
}

static QwDocument *build_document(void) {
    QwError error;
    QwDocumentBuilder *builder;
    QwDocument *document = NULL;
    QwMetadata *metadata;
    QwSection *section;
    QwBlock *block;
    QwRun *run;
    QwImage image;

    qw_error_clear(&error);
    builder = qw_document_builder_create(&error);
    if (builder == NULL) {
        return NULL;
    }
    qw_document_builder_set_fingerprint(builder, "sha256:source",
                                        "sha256:options");
    qw_document_builder_set_source(builder, "html", 1024, "test.html");
    CHECK(qw_document_builder_set_provenance(builder, "html", "1",
                                             "sha256:options", 0.9, 1) ==
          QW_STATUS_OK);
    metadata = qw_document_builder_metadata(builder);
    metadata->title = qw_arena_strdup(qw_document_builder_arena(builder),
                                      "HTML Title");
    metadata->author = qw_arena_strdup(qw_document_builder_arena(builder),
                                       "Tester");
    metadata->language = qw_arena_strdup(qw_document_builder_arena(builder),
                                         "en");

    section = qw_builder_add_flow_section(builder);
    block = qw_flow_section_add_block(section, QW_BLOCK_HEADING);
    block->heading_level = 1;
    add_run(builder, block, "HTML Title");

    block = qw_flow_section_add_block(section, QW_BLOCK_PARAGRAPH);
    add_run(builder, block, "Plain ");
    run = add_run(builder, block, "bold");
    run->style.flags = QW_STYLE_BOLD;
    add_run(builder, block, " ");
    run = add_run(builder, block, "italic");
    run->style.flags = QW_STYLE_ITALIC;
    add_run(builder, block, " ");
    run = add_run(builder, block, "link");
    run->href = qw_arena_strdup(qw_document_builder_arena(builder),
                                "https://quirewise.example/write");

    block = qw_flow_section_add_block(section, QW_BLOCK_LIST);
    block->list.kind = QW_LIST_UNORDERED;
    block->list.level = 1;
    add_run(builder, block, "Item one");

    block = qw_flow_section_add_block(section, QW_BLOCK_LIST);
    block->list.kind = QW_LIST_ORDERED;
    block->list.level = 2;
    block->list.ordinal = 1;
    add_run(builder, block, "Nested item");

    block = qw_flow_section_add_block(section, QW_BLOCK_TABLE);
    CHECK(qw_block_init_table(block, 2, 2, 1) == QW_STATUS_OK);
    qw_table_cell(block, 0, 0)->text =
        qw_arena_strdup(qw_document_builder_arena(builder), "A");
    qw_table_cell(block, 0, 1)->text =
        qw_arena_strdup(qw_document_builder_arena(builder), "B");
    qw_table_cell(block, 1, 0)->text =
        qw_arena_strdup(qw_document_builder_arena(builder), "1");
    qw_table_cell(block, 1, 1)->text =
        qw_arena_strdup(qw_document_builder_arena(builder), "2");

    block = qw_flow_section_add_block(section, QW_BLOCK_CODE);
    block->language =
        qw_arena_strdup(qw_document_builder_arena(builder), "c");
    add_run(builder, block, "int main(void);");

    block = qw_flow_section_add_block(section, QW_BLOCK_FIGURE);
    memset(&image, 0, sizeof(image));
    image.href = qw_arena_strdup(qw_document_builder_arena(builder), "img.png");
    image.alt = qw_arena_strdup(qw_document_builder_arena(builder), "Pic");
    CHECK(qw_block_set_figure(block, &image, "Caption") == QW_STATUS_OK);

    block = qw_flow_section_add_block(section, QW_BLOCK_HR);
    (void)block;
    block = qw_flow_section_add_block(section, QW_BLOCK_PAGE_BREAK);
    (void)block;

    document = qw_document_builder_finish(builder, &error);
    return document;
}

static QwBuffer write_target(const QwDocument *document, const char *target,
                             int *status_out) {
    QwBuffer output;
    QwSink sink;
    QwWriteOptions options;
    int status;
    qw_buffer_init(&output);
    qw_write_options_init(&options);
    if (qw_sink_memory(&output, &sink) != QW_STATUS_OK) {
        status = QW_STATUS_ERR_IO;
    } else {
        status = qw_write(document, target, &options, &sink, NULL);
        qw_sink_close(&sink);
    }
    if (status_out != NULL) {
        *status_out = status;
    }
    return output;
}

static void check_html_writer(const QwDocument *document) {
    QwBuffer first;
    QwBuffer second;
    int status = 0;
    const char *text;
    first = write_target(document, "html", &status);
    CHECK(status == QW_STATUS_OK);
    text = first.data != NULL ? (const char *)first.data : "";
    CHECK(strstr(text, "<!DOCTYPE html>") != NULL);
    CHECK(strstr(text, "<title>HTML Title</title>") != NULL);
    CHECK(strstr(text, "<meta name=\"author\" content=\"Tester\">") != NULL);
    CHECK(strstr(text, "<h1>HTML Title</h1>") != NULL);
    CHECK(strstr(text, "<strong>bold</strong>") != NULL);
    CHECK(strstr(text, "<em>italic</em>") != NULL);
    CHECK(strstr(text, "<a href=\"https://quirewise.example/write\">link</a>") !=
          NULL);
    CHECK(strstr(text, "<ul>") != NULL);
    CHECK(strstr(text, "<ol>") != NULL);
    CHECK(strstr(text, "<table>") != NULL);
    CHECK(strstr(text, "<th>A</th>") != NULL);
    CHECK(strstr(text, "<pre><code class=\"language-c\">int main(void);") !=
          NULL);
    CHECK(strstr(text, "<figure><img src=\"img.png\" alt=\"Pic\">") != NULL);
    CHECK(strstr(text, "<figcaption>Caption</figcaption>") != NULL);
    CHECK(strstr(text, "<hr>") != NULL);
    CHECK(strstr(text, "page-break") != NULL);
    CHECK(strstr(text, "</html>") != NULL);
    second = write_target(document, "html", &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(first.size == second.size);
    CHECK(first.size == 0 || memcmp(first.data, second.data, first.size) == 0);
    qw_buffer_free(&first);
    qw_buffer_free(&second);
}

static void check_markdown_writer(const QwDocument *document) {
    QwBuffer first;
    QwBuffer second;
    int status = 0;
    const char *text;
    first = write_target(document, "md", &status);
    CHECK(status == QW_STATUS_OK);
    text = first.data != NULL ? (const char *)first.data : "";
    CHECK(strstr(text, "---\ntitle: \"HTML Title\"") != NULL);
    CHECK(strstr(text, "author: \"Tester\"") != NULL);
    CHECK(strstr(text, "# HTML Title") != NULL);
    CHECK(strstr(text, "**bold**") != NULL);
    CHECK(strstr(text, "*italic*") != NULL);
    CHECK(strstr(text, "[link](https://quirewise.example/write)") != NULL);
    CHECK(strstr(text, "- Item one") != NULL);
    CHECK(strstr(text, "  1. Nested item") != NULL);
    CHECK(strstr(text, "| A | B |") != NULL);
    CHECK(strstr(text, "| --- | --- |") != NULL);
    CHECK(strstr(text, "```c") != NULL);
    CHECK(strstr(text, "![Pic](img.png)") != NULL);
    CHECK(strstr(text, "*Caption*") != NULL);
    CHECK(strstr(text, "***") != NULL);
    CHECK(strstr(text, "page-break") != NULL);
    second = write_target(document, "md", &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(first.size == second.size);
    CHECK(first.size == 0 || memcmp(first.data, second.data, first.size) == 0);
    qw_buffer_free(&first);
    qw_buffer_free(&second);
}

static void check_html_roundtrip(const QwDocument *document) {
    QwBuffer html;
    QwBuffer txt;
    QwSink sink;
    QwSource source;
    QwConvertOptions options;
    int status = 0;
    html = write_target(document, "html", &status);
    CHECK(status == QW_STATUS_OK);
    qw_buffer_init(&txt);
    qw_convert_options_init(&options);
    options.format_hint = "html";
    CHECK(qw_source_memory(html.data, html.size, &source) == QW_STATUS_OK);
    CHECK(qw_sink_memory(&txt, &sink) == QW_STATUS_OK);
    status = qw_convert(&source, "txt", &options, &sink, NULL);
    qw_source_close(&source);
    CHECK(qw_sink_close(&sink) == QW_STATUS_OK);
    CHECK(status == QW_STATUS_OK);
    if (txt.data != NULL) {
        const char *text = (const char *)txt.data;
        CHECK(strstr(text, "HTML Title") != NULL);
        CHECK(strstr(text, "bold") != NULL);
        CHECK(strstr(text, "Item one") != NULL);
        CHECK(strstr(text, "Nested item") != NULL);
        CHECK(strstr(text, "A") != NULL && strstr(text, "2") != NULL);
        CHECK(strstr(text, "Caption") != NULL);
    }
    qw_buffer_free(&txt);
    qw_buffer_free(&html);
}

int main(void) {
    QwError error;
    QwDocument *document;

    qw_error_clear(&error);
    CHECK(qw_registry_register(quirewise_html_provider(), &error) ==
          QW_STATUS_OK);
    CHECK(qw_registry_register(quirewise_markdown_provider(), &error) ==
          QW_STATUS_OK);
    CHECK(qw_registry_register(quirewise_txt_provider(), &error) ==
          QW_STATUS_OK);

    document = build_document();
    CHECK(document != NULL);
    if (document != NULL) {
        check_html_writer(document);
        check_markdown_writer(document);
        check_html_roundtrip(document);
        qw_document_free(document);
    }
    if (g_failures != 0) {
        fprintf(stderr, "%d writer check(s) failed\n", g_failures);
        return 1;
    }
    printf("quirewise_text_write: all checks passed\n");
    return 0;
}
