/* Quirewise::Txt Markdown reader contract tests. */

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

/* ------------------------------------------------------------- helpers --- */

static QwDocument *read_md_ex(const void *data, size_t size,
                              const QwReadOptions *options, QwReport *report,
                              int *status_out) {
    QwSource source;
    QwDocument *document = NULL;
    int status;

    CHECK(qw_source_memory(data, size, &source) == QW_STATUS_OK);
    status = qw_read(&source, options, &document, report);
    qw_source_close(&source);
    if (status_out != NULL) {
        *status_out = status;
    }
    return document;
}

static QwDocument *read_md(const void *data, size_t size, int repair_level,
                           QwReport *report, int *status_out) {
    QwReadOptions options;
    qw_read_options_init(&options);
    options.format_hint = "md";
    options.repair_level = repair_level;
    return read_md_ex(data, size, &options, report, status_out);
}

static void convert_md(const void *data, size_t size, QwBuffer *out,
                       QwReport *report, int *status_out) {
    QwConvertOptions options;
    QwSink sink;
    QwSource source;
    int status;

    qw_convert_options_init(&options);
    options.format_hint = "md";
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

static const QwSection *first_section(const QwDocument *document) {
    const QwFlowView *flow = qw_document_flow(document);
    if (flow == NULL || flow->section_count == 0) {
        return NULL;
    }
    return &flow->sections[0];
}

static size_t block_count_of(const QwDocument *document) {
    const QwSection *section = first_section(document);
    return section == NULL ? 0 : section->block_count;
}

static const QwBlock *block_at(const QwDocument *document, size_t index) {
    const QwSection *section = first_section(document);
    if (section == NULL || index >= section->block_count) {
        return NULL;
    }
    return &section->blocks[index];
}

/* Concatenates the run texts of one block into a static buffer. */
static const char *block_text(const QwBlock *block) {
    static char buffer[8192];
    size_t used = 0;
    size_t index;

    buffer[0] = '\0';
    if (block == NULL) {
        return buffer;
    }
    for (index = 0; index < block->run_count; index++) {
        const char *text =
            block->runs[index].text != NULL ? block->runs[index].text : "";
        size_t length = strlen(text);
        if (used + length + 1u > sizeof(buffer)) {
            break;
        }
        memcpy(buffer + used, text, length);
        used += length;
    }
    buffer[used] = '\0';
    return buffer;
}

static const QwRun *run_with_text(const QwBlock *block, const char *text) {
    size_t index;
    if (block == NULL) {
        return NULL;
    }
    for (index = 0; index < block->run_count; index++) {
        const QwRun *run = &block->runs[index];
        if (run->text != NULL && strcmp(run->text, text) == 0) {
            return run;
        }
    }
    return NULL;
}

static const QwRun *run_with_flags(const QwBlock *block, uint32_t flags) {
    size_t index;
    if (block == NULL) {
        return NULL;
    }
    for (index = 0; index < block->run_count; index++) {
        const QwRun *run = &block->runs[index];
        if ((run->style.flags & flags) == flags) {
            return run;
        }
    }
    return NULL;
}

static const QwCell *table_cell_at(const QwBlock *block, size_t row,
                                   size_t column) {
    if (block == NULL || block->kind != QW_BLOCK_TABLE) {
        return NULL;
    }
    if (row >= block->table.row_count || column >= block->table.column_count ||
        block->table.cells == NULL) {
        return NULL;
    }
    return &block->table.cells[row * block->table.column_count + column];
}

static void check_error_code(QwReport *report, const char *expected) {
    CHECK(qw_report_failed(report));
    CHECK(qw_report_error(report) != NULL);
    if (qw_report_error(report) != NULL) {
        CHECK(strcmp(qw_report_error(report)->code, expected) == 0);
    }
}

/* ------------------------------------------------------------ provider --- */

static void check_provider(void) {
    const QwProvider *provider = quirewise_markdown_provider();
    QwError error;
    QwBuffer json;

    qw_error_clear(&error);
    CHECK(provider != NULL);
    CHECK(provider != NULL && strcmp(provider->id, "md") == 0);
    CHECK(provider != NULL && strcmp(provider->version, "1") == 0);
    CHECK(provider != NULL && provider->format_count == 1);
    CHECK(provider != NULL && strcmp(provider->formats[0], "md") == 0);
    CHECK(provider != NULL && provider->extension_count == 3);
    CHECK(provider != NULL && strcmp(provider->extensions[0].extension, ".md") == 0);
    CHECK(provider != NULL &&
          strcmp(provider->extensions[1].extension, ".markdown") == 0);
    CHECK(provider != NULL &&
          strcmp(provider->extensions[2].extension, ".mdown") == 0);
    CHECK(provider != NULL && provider->read.run != NULL);
    CHECK(provider != NULL &&
          provider->read.views == QW_VIEW_MASK(QW_VIEW_FLOW));
    CHECK(provider != NULL && provider->read.tier == QW_TIER_T1);
    CHECK(provider != NULL && provider->read.quality == QW_QUALITY_A);
    CHECK(provider != NULL &&
          (provider->read.repair_levels & QW_REPAIR_MASK_R1) != 0);
    CHECK(provider != NULL &&
          (provider->read.repair_levels & QW_REPAIR_MASK_R2) != 0);
    CHECK(provider != NULL && provider->write.run != NULL);
    CHECK(provider != NULL && provider->write.target_count == 1 &&
          provider->write.targets != NULL &&
          strcmp(provider->write.targets[0], "md") == 0);
    CHECK(provider != NULL &&
          provider->write.accepts == QW_VIEW_MASK(QW_VIEW_FLOW));
    CHECK(provider != NULL && provider->write.tier == QW_TIER_T1);
    CHECK(provider != NULL &&
          (provider->write.preserves & QW_FEATURE_TEXT) != 0);

    qw_registry_clear();
    CHECK(quirewise_markdown_register(&error) == QW_STATUS_OK);
    CHECK(quirewise_markdown_register(&error) == QW_STATUS_OK);
    CHECK(qw_registry_provider_count() == 1);
    CHECK(qw_registry_find_reader_for_format("md") == provider);

    /* The capability matrix is generated from the descriptor. */
    qw_buffer_init(&json);
    CHECK(qw_registry_describe_json(&json, &error) == QW_STATUS_OK);
    CHECK(json.data != NULL);
    if (json.data != NULL) {
        CHECK(strstr((const char *)json.data, "\"id\":\"md\"") != NULL);
        CHECK(strstr((const char *)json.data, "\"tier\":\"T1\"") != NULL);
        CHECK(strstr((const char *)json.data, "\"quality\":\"A\"") != NULL);
        CHECK(strstr((const char *)json.data, "\"formats\":[\"md\"]") != NULL);
    }
    qw_buffer_free(&json);
}

/* ------------------------------------------------------------- headings --- */

static void check_headings(void) {
    const char *input = "# Title\n"
                        "\n"
                        "### Level three ###\n"
                        "\n"
                        "Setext one\n"
                        "===\n"
                        "\n"
                        "Setext two\n"
                        "---\n"
                        "\n"
                        "###### Level six\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block;
        CHECK(block_count_of(document) == 5);
        block = block_at(document, 0);
        CHECK(block != NULL && block->kind == QW_BLOCK_HEADING);
        CHECK(block != NULL && block->heading_level == 1);
        CHECK(block != NULL && strcmp(block_text(block), "Title") == 0);
        block = block_at(document, 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_HEADING);
        CHECK(block != NULL && block->heading_level == 3);
        CHECK(block != NULL && strcmp(block_text(block), "Level three") == 0);
        block = block_at(document, 2);
        CHECK(block != NULL && block->kind == QW_BLOCK_HEADING);
        CHECK(block != NULL && block->heading_level == 1);
        CHECK(block != NULL && strcmp(block_text(block), "Setext one") == 0);
        block = block_at(document, 3);
        CHECK(block != NULL && block->kind == QW_BLOCK_HEADING);
        CHECK(block != NULL && block->heading_level == 2);
        CHECK(block != NULL && strcmp(block_text(block), "Setext two") == 0);
        block = block_at(document, 4);
        CHECK(block != NULL && block->kind == QW_BLOCK_HEADING);
        CHECK(block != NULL && block->heading_level == 6);
        CHECK(block != NULL && strcmp(block_text(block), "Level six") == 0);
        CHECK(strcmp(qw_document_source(document)->format, "md") == 0);
        CHECK(qw_document_provenance(document)->has_confidence);
        CHECK(qw_document_provenance(document)->confidence > 0.9);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ----------------------------------------------------------- paragraphs --- */

static void check_paragraphs(void) {
    const char *soft = "first line\nsecond line\n";
    const char *hard_spaces = "hard line  \nnext line\n";
    const char *hard_backslash = "backslash line\\\nnext line\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(soft, strlen(soft), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_PARAGRAPH);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "first line second line") == 0);
        qw_document_free(document);
    }

    qw_report_reset(report);
    document = read_md(hard_spaces, strlen(hard_spaces), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "hard line\nnext line") == 0);
        qw_document_free(document);
    }

    qw_report_reset(report);
    document = read_md(hard_backslash, strlen(hard_backslash), QW_REPAIR_NONE,
                       report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "backslash line\nnext line") == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ---------------------------------------------------------------- lists --- */

static void check_lists(void) {
    const char *input = "- apple\n"
                        "- banana\n"
                        "  - cherry\n"
                        "    - date\n"
                        "- egg\n"
                        "\n"
                        "- joined\n"
                        "  continuation line\n"
                        "\n"
                        "1. one\n"
                        "2. two\n"
                        "3. three\n"
                        "\n"
                        "3. third\n"
                        "4. fourth\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block;
        CHECK(block_count_of(document) == 11);
        block = block_at(document, 0);
        CHECK(block != NULL && block->kind == QW_BLOCK_LIST);
        CHECK(block != NULL && block->list.kind == QW_LIST_UNORDERED);
        CHECK(block != NULL && block->list.level == 1);
        CHECK(block != NULL && strcmp(block->list.marker, "-") == 0);
        CHECK(block != NULL && strcmp(block_text(block), "apple") == 0);
        block = block_at(document, 1);
        CHECK(block != NULL && block->list.level == 1);
        CHECK(block != NULL && strcmp(block_text(block), "banana") == 0);
        block = block_at(document, 2);
        CHECK(block != NULL && block->list.level == 2);
        CHECK(block != NULL && block->list.kind == QW_LIST_UNORDERED);
        CHECK(block != NULL && strcmp(block_text(block), "cherry") == 0);
        block = block_at(document, 3);
        CHECK(block != NULL && block->list.level == 3);
        CHECK(block != NULL && strcmp(block_text(block), "date") == 0);
        block = block_at(document, 4);
        CHECK(block != NULL && block->list.level == 1);
        CHECK(block != NULL && strcmp(block_text(block), "egg") == 0);
        block = block_at(document, 5);
        CHECK(block != NULL && block->kind == QW_BLOCK_LIST);
        CHECK(block != NULL && block->list.level == 1);
        CHECK(block != NULL &&
              strcmp(block_text(block), "joined continuation line") == 0);
        block = block_at(document, 6);
        CHECK(block != NULL && block->list.kind == QW_LIST_ORDERED);
        CHECK(block != NULL && block->list.level == 1);
        CHECK(block != NULL && block->list.ordinal == 1);
        CHECK(block != NULL && strcmp(block->list.marker, "1.") == 0);
        CHECK(block != NULL && strcmp(block_text(block), "one") == 0);
        block = block_at(document, 7);
        CHECK(block != NULL && block->list.ordinal == 2);
        CHECK(block != NULL && strcmp(block->list.marker, "2.") == 0);
        block = block_at(document, 8);
        CHECK(block != NULL && block->list.ordinal == 3);
        CHECK(block != NULL && strcmp(block->list.marker, "3.") == 0);
        block = block_at(document, 9);
        CHECK(block != NULL && block->kind == QW_BLOCK_LIST);
        CHECK(block != NULL && block->list.level == 1);
        CHECK(block != NULL && block->list.kind == QW_LIST_ORDERED);
        CHECK(block != NULL && block->list.ordinal == 3);
        CHECK(block != NULL && strcmp(block->list.marker, "3.") == 0);
        CHECK(block != NULL && strcmp(block_text(block), "third") == 0);
        block = block_at(document, 10);
        CHECK(block != NULL && block->list.ordinal == 4);
        CHECK(block != NULL && strcmp(block->list.marker, "4.") == 0);
        CHECK(block != NULL && strcmp(block_text(block), "fourth") == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ----------------------------------------------------------- code blocks --- */

static void check_code(void) {
    const char *input = "```c\n"
                        "int main(void) {\n"
                        "    return 0;\n"
                        "}\n"
                        "```\n"
                        "\n"
                        "~~~\n"
                        "plain\n"
                        "~~~\n"
                        "\n"
                        "    indented\n"
                        "    code\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block;
        CHECK(block_count_of(document) == 3);
        block = block_at(document, 0);
        CHECK(block != NULL && block->kind == QW_BLOCK_CODE);
        CHECK(block != NULL && block->language != NULL &&
              strcmp(block->language, "c") == 0);
        CHECK(block != NULL &&
              strcmp(block_text(block),
                     "int main(void) {\n    return 0;\n}\n") == 0);
        block = block_at(document, 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_CODE);
        CHECK(block != NULL && block->language == NULL);
        CHECK(block != NULL && strcmp(block_text(block), "plain\n") == 0);
        block = block_at(document, 2);
        CHECK(block != NULL && block->kind == QW_BLOCK_CODE);
        CHECK(block != NULL && block->language == NULL);
        CHECK(block != NULL && strcmp(block_text(block), "indented\ncode\n") == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ------------------------------------------------------------ blockquote --- */

static void check_quote(void) {
    const char *input = "> quoted first\n"
                        "> continues\n"
                        ">\n"
                        "> second quote\n"
                        ">\n"
                        "> outer\n"
                        "> > inner\n"
                        "> after\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block;
        CHECK(block_count_of(document) == 3);
        block = block_at(document, 0);
        CHECK(block != NULL && block->kind == QW_BLOCK_QUOTE);
        CHECK(block != NULL &&
              strcmp(block_text(block), "quoted first continues") == 0);
        block = block_at(document, 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_QUOTE);
        CHECK(block != NULL && strcmp(block_text(block), "second quote") == 0);
        block = block_at(document, 2);
        CHECK(block != NULL && block->kind == QW_BLOCK_QUOTE);
        CHECK(block != NULL &&
              strcmp(block_text(block), "outer\ninner after") == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ---------------------------------------------------------------- table --- */

static void check_table(void) {
    const char *input = "| Name | Value |\n"
                        "|:-----|------:|\n"
                        "| alpha | 1 |\n"
                        "| beta | 2 |\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block = block_at(document, 0);
        CHECK(block_count_of(document) == 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_TABLE);
        if (block != NULL) {
            const QwCell *cell;
            CHECK(block->table.has_header == 1);
            CHECK(block->table.row_count == 3);
            CHECK(block->table.column_count == 2);
            CHECK(block->table.cell_count == 6);
            cell = table_cell_at(block, 0, 0);
            CHECK(cell != NULL && cell->is_header == 1);
            CHECK(cell != NULL && strcmp(cell->text, "Name") == 0);
            cell = table_cell_at(block, 0, 1);
            CHECK(cell != NULL && cell->is_header == 1);
            CHECK(cell != NULL && strcmp(cell->text, "Value") == 0);
            cell = table_cell_at(block, 1, 0);
            CHECK(cell != NULL && cell->is_header == 0);
            CHECK(cell != NULL && strcmp(cell->text, "alpha") == 0);
            cell = table_cell_at(block, 1, 1);
            CHECK(cell != NULL && strcmp(cell->text, "1") == 0);
            cell = table_cell_at(block, 2, 0);
            CHECK(cell != NULL && strcmp(cell->text, "beta") == 0);
            cell = table_cell_at(block, 2, 1);
            CHECK(cell != NULL && strcmp(cell->text, "2") == 0);
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* --------------------------------------------------------------- inline --- */

static void check_inline(void) {
    const char *input =
        "plain **bold** and *italic* and `code` and ~~strike~~ end\n"
        "\n"
        "__bold under__ _italic under_\n"
        "\n"
        "[Quirewise](https://example.com \"site\")\n"
        "\n"
        "<https://example.com>\n"
        "\n"
        "literal \\*not italic\\* and \\[not link\\]\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block;
        const QwRun *run;
        CHECK(block_count_of(document) == 5);
        block = block_at(document, 0);
        CHECK(block != NULL &&
              strcmp(block_text(block),
                     "plain bold and italic and code and strike end") == 0);
        run = run_with_flags(block, QW_STYLE_BOLD);
        CHECK(run != NULL && strcmp(run->text, "bold") == 0);
        run = run_with_flags(block, QW_STYLE_ITALIC);
        CHECK(run != NULL && strcmp(run->text, "italic") == 0);
        run = run_with_flags(block, QW_STYLE_CODE);
        CHECK(run != NULL && strcmp(run->text, "code") == 0);
        run = run_with_flags(block, QW_STYLE_STRIKETHROUGH);
        CHECK(run != NULL && strcmp(run->text, "strike") == 0);
        block = block_at(document, 1);
        run = run_with_flags(block, QW_STYLE_BOLD);
        CHECK(run != NULL && strcmp(run->text, "bold under") == 0);
        run = run_with_flags(block, QW_STYLE_ITALIC);
        CHECK(run != NULL && strcmp(run->text, "italic under") == 0);
        CHECK(strcmp(block_text(block), "bold under italic under") == 0);
        block = block_at(document, 2);
        run = run_with_text(block, "Quirewise");
        CHECK(run != NULL);
        CHECK(run != NULL && run->href != NULL &&
              strcmp(run->href, "https://example.com") == 0);
        CHECK(strcmp(block_text(block), "Quirewise") == 0);
        block = block_at(document, 3);
        run = run_with_text(block, "https://example.com");
        CHECK(run != NULL && run->href != NULL &&
              strcmp(run->href, "https://example.com") == 0);
        block = block_at(document, 4);
        CHECK(block != NULL &&
              strcmp(block_text(block),
                     "literal *not italic* and [not link]") == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* --------------------------------------------------------------- images --- */

static void check_images(void) {
    const char *input = "![The alt](images/pic.png)\n"
                        "\n"
                        "text ![inline alt](x.png) more\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block = block_at(document, 0);
        CHECK(block_count_of(document) == 2);
        CHECK(block != NULL && block->kind == QW_BLOCK_FIGURE);
        if (block != NULL) {
            CHECK(block->figure.image.href != NULL &&
                  strcmp(block->figure.image.href, "images/pic.png") == 0);
            CHECK(block->figure.image.alt != NULL &&
                  strcmp(block->figure.image.alt, "The alt") == 0);
        }
        block = block_at(document, 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_PARAGRAPH);
        CHECK(block != NULL &&
              strcmp(block_text(block), "text inline alt more") == 0);
        if (block != NULL) {
            const QwRun *run = run_with_text(block, "inline alt");
            CHECK(run != NULL && run->href == NULL);
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* --------------------------------------------------------- front matter --- */

static void check_front_matter(void) {
    const char *input = "---\n"
                        "title: My Document\n"
                        "author: \"Jane Doe\"\n"
                        "lang: en-US\n"
                        "description: A description\n"
                        "---\n"
                        "# Heading\n";
    const char *unclosed = "---\n"
                           "title: Broken\n"
                           "# Heading\n";
    const char *plain = "title: Not Front Matter\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwMetadata *metadata = qw_document_metadata(document);
        const QwBlock *block = block_at(document, 0);
        CHECK(block_count_of(document) == 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_HEADING);
        CHECK(block != NULL && strcmp(block_text(block), "Heading") == 0);
        CHECK(metadata->title != NULL &&
              strcmp(metadata->title, "My Document") == 0);
        CHECK(metadata->author != NULL &&
              strcmp(metadata->author, "Jane Doe") == 0);
        CHECK(metadata->language != NULL &&
              strcmp(metadata->language, "en-US") == 0);
        CHECK(metadata->subject != NULL &&
              strcmp(metadata->subject, "A description") == 0);
        qw_document_free(document);
    }

    /* Missing closing fence: a warning, and the text is normal content. */
    qw_report_reset(report);
    document = read_md(unclosed, strlen(unclosed), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(qw_report_warning_count(report) == 1);
    if (qw_report_warning_count(report) == 1) {
        CHECK(strcmp(qw_report_warning(report, 0)->code,
                     "md/unclosed_front_matter") == 0);
    }
    if (document != NULL) {
        const QwMetadata *metadata = qw_document_metadata(document);
        CHECK(metadata->title == NULL);
        CHECK(block_count_of(document) == 3);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_HR);
        CHECK(block_at(document, 1) != NULL &&
              block_at(document, 1)->kind == QW_BLOCK_PARAGRAPH);
        CHECK(block_at(document, 2) != NULL &&
              block_at(document, 2)->kind == QW_BLOCK_HEADING);
        qw_document_free(document);
    }

    /* Metadata never comes from ordinary content. */
    qw_report_reset(report);
    document = read_md(plain, strlen(plain), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(qw_document_metadata(document)->title == NULL);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* -------------------------------------------------------- unclosed fence --- */

static void check_unclosed_fence(void) {
    const char *input = "```c\n"
                        "int x;\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwBlock *block = block_at(document, 0);
        CHECK(block_count_of(document) == 1);
        CHECK(block != NULL && block->kind == QW_BLOCK_CODE);
        CHECK(block != NULL && block->language != NULL &&
              strcmp(block->language, "c") == 0);
        CHECK(block != NULL && strcmp(block_text(block), "int x;\n") == 0);
        qw_document_free(document);
    }
    CHECK(qw_report_warning_count(report) == 1);
    if (qw_report_warning_count(report) == 1) {
        CHECK(strcmp(qw_report_warning(report, 0)->code,
                     "md/unclosed_fence") == 0);
    }
    CHECK(qw_report_repair_action_count(report) == 1);
    if (qw_report_repair_action_count(report) == 1) {
        const QwRepairAction *action = qw_report_repair_action(report, 0);
        CHECK(action->level == QW_REPAIR_R1);
        CHECK(action->damage == QW_DAMAGE_TRUNCATED);
        CHECK(strcmp(action->code, "md/close_fence") == 0);
    }
    qw_report_destroy(report);
}

/* ---------------------------------------------------------------- misc --- */

static void check_misc(void) {
    const char *bom_crlf = "\xEF\xBB\xBF# Title\r\n\r\nbody\r\n";
    const char *hashtag = "#hashtag\n";
    const char *thematic = "***\n\n___\n";
    const char *escaped = "\\*\\*not bold\\*\\*\n";
    const char *unclosed = "**unclosed and *also\n";
    const char *underscores = "snake_case_name\n";
    const char *html = "<div>raw *text*</div>\n";
    const char *nested_four = "- a\n    - b\n";
    const char *tilde_info = "~~~python extra\nprint(1)\n~~~\n";
    const char *single_title = "[text](https://example.com 'title')\n";
    const char *empty_front_matter = "---\n---\n# H\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);

    /* BOM and CRLF are normalised before parsing. */
    document = read_md(bom_crlf, strlen(bom_crlf), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 2);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_HEADING);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)), "Title") == 0);
        CHECK(block_at(document, 1) != NULL &&
              strcmp(block_text(block_at(document, 1)), "body") == 0);
        qw_document_free(document);
    }

    /* A hash without a following space is not an ATX heading. */
    qw_report_reset(report);
    document = read_md(hashtag, strlen(hashtag), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_PARAGRAPH);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)), "#hashtag") == 0);
        qw_document_free(document);
    }

    /* Thematic breaks. */
    qw_report_reset(report);
    document = read_md(thematic, strlen(thematic), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 2);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_HR);
        CHECK(block_at(document, 1) != NULL &&
              block_at(document, 1)->kind == QW_BLOCK_HR);
        qw_document_free(document);
    }

    /* Escaped markers stay literal. */
    qw_report_reset(report);
    document = read_md(escaped, strlen(escaped), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "**not bold**") == 0);
        CHECK(block_at(document, 0) != NULL &&
              run_with_flags(block_at(document, 0), QW_STYLE_BOLD) == NULL);
        qw_document_free(document);
    }

    /* Unknown or unclosed markers are emitted literally. */
    qw_report_reset(report);
    document = read_md(unclosed, strlen(unclosed), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "**unclosed and *also") == 0);
        qw_document_free(document);
    }

    /* Intra-word underscores are not emphasis. */
    qw_report_reset(report);
    document = read_md(underscores, strlen(underscores), QW_REPAIR_NONE,
                       report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "snake_case_name") == 0);
        CHECK(block_at(document, 0) != NULL &&
              run_with_flags(block_at(document, 0), QW_STYLE_ITALIC) == NULL);
        qw_document_free(document);
    }

    /* HTML blocks are kept as raw paragraph text. */
    qw_report_reset(report);
    document = read_md(html, strlen(html), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_PARAGRAPH);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)),
                     "<div>raw *text*</div>") == 0);
        CHECK(block_at(document, 0) != NULL &&
              run_with_flags(block_at(document, 0), QW_STYLE_ITALIC) == NULL);
        qw_document_free(document);
    }

    /* Four space indentation nests a list one level. */
    qw_report_reset(report);
    document = read_md(nested_four, strlen(nested_four), QW_REPAIR_NONE,
                       report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 2);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->list.level == 1);
        CHECK(block_at(document, 1) != NULL &&
              block_at(document, 1)->list.level == 2);
        qw_document_free(document);
    }

    /* A tilde fence takes the first info token as the language. */
    qw_report_reset(report);
    document = read_md(tilde_info, strlen(tilde_info), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_CODE);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->language != NULL &&
              strcmp(block_at(document, 0)->language, "python") == 0);
        CHECK(block_at(document, 0) != NULL &&
              strcmp(block_text(block_at(document, 0)), "print(1)\n") == 0);
        qw_document_free(document);
    }

    /* Link titles may use single quotes and never enter the run text. */
    qw_report_reset(report);
    document = read_md(single_title, strlen(single_title), QW_REPAIR_NONE,
                       report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwRun *run = run_with_text(block_at(document, 0), "text");
        CHECK(run != NULL && run->href != NULL &&
              strcmp(run->href, "https://example.com") == 0);
        CHECK(strcmp(block_text(block_at(document, 0)), "text") == 0);
        qw_document_free(document);
    }

    /* An empty front matter block consumes nothing but the two fences. */
    qw_report_reset(report);
    document = read_md(empty_front_matter, strlen(empty_front_matter),
                       QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              block_at(document, 0)->kind == QW_BLOCK_HEADING);
        CHECK(qw_document_metadata(document)->title == NULL);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ------------------------------------------------------------ robustness --- */

static void check_robustness(void) {
    const char *weird = "**\n\n*\n\n[](\n\n![](\n\n![\n\n``\n\n>>\n\n|\n\n"
                        "||||\n\n######\n\n- \n\n1.\n\n\\\n\n"
                        "***bold missing\n\n[bad](url\n\n<div>\n\n&amp; <>\n\n"
                        "[a](b \"t\"\n\n![x](y\n\n~~\n\n___\n\n__\n\n_ _\n\n"
                        "````\nunterminated\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(weird, strlen(weird), QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        CHECK(qw_document_flow(document) != NULL);
        CHECK(block_count_of(document) > 0);
        qw_document_free(document);
    }
    CHECK(qw_report_failed(report) == 0);
    qw_report_destroy(report);
}

/* ------------------------------------------------------------- encoding --- */

static void check_encoding(void) {
    const char invalid[] = {'a', (char)0xC3, 'b', '\n'};
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);
    document = read_md(invalid, sizeof(invalid), QW_REPAIR_NONE, report,
                       &status);
    CHECK(status == QW_STATUS_ERR_FORMAT);
    CHECK(document == NULL);
    check_error_code(report, "md/encoding");
    qw_document_free(document);

    qw_report_reset(report);
    document = read_md(invalid, sizeof(invalid), QW_REPAIR_R2, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        CHECK(block_count_of(document) == 1);
        CHECK(block_at(document, 0) != NULL &&
              strstr(block_text(block_at(document, 0)), "\xEF\xBF\xBD") != NULL);
        qw_document_free(document);
    }
    CHECK(qw_report_warning_count(report) == 1);
    CHECK(qw_report_repair_action_count(report) == 1);
    qw_report_destroy(report);
}

/* --------------------------------------------------------------- limits --- */

typedef struct CancelCounter {
    int calls;
    int threshold;
} CancelCounter;

static int cancel_after(void *context) {
    CancelCounter *counter = (CancelCounter *)context;
    if (counter->calls >= counter->threshold) {
        return 1;
    }
    counter->calls++;
    return 0;
}

static void check_limits(void) {
    QwReport *report = qw_report_create();
    QwReadOptions options;
    QwDocument *document;
    int status = 0;

    CHECK(report != NULL);

    /* Block budget. */
    qw_read_options_init(&options);
    options.format_hint = "md";
    options.limits.max_blocks = 1;
    document = read_md_ex("# one\n\n# two\n", sizeof("# one\n\n# two\n") - 1u,
                          &options, report, &status);
    CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT);
    CHECK(document == NULL);
    check_error_code(report, "md/block_budget");
    qw_document_free(document);

    /* Nesting depth budget. */
    qw_report_reset(report);
    qw_read_options_init(&options);
    options.format_hint = "md";
    options.limits.max_depth = 1;
    document = read_md_ex("- a\n  - b\n", sizeof("- a\n  - b\n") - 1u, &options,
                          report, &status);
    CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT);
    CHECK(document == NULL);
    check_error_code(report, "md/depth_budget");
    qw_document_free(document);

    /* Cancellation, observed while parsing (checks happen every 1024 lines). */
    {
        static char big[5000 * 6];
        CancelCounter counter;
        size_t big_size = 0;
        int line;
        for (line = 0; line < 5000; line++) {
            memcpy(big + big_size, "line\n", 5);
            big_size += 5;
        }
        counter.calls = 0;
        counter.threshold = 5;
        qw_report_reset(report);
        qw_read_options_init(&options);
        options.format_hint = "md";
        options.cancel = cancel_after;
        options.cancel_context = &counter;
        document = read_md_ex(big, big_size, &options, report, &status);
        CHECK(status == QW_STATUS_ERR_CANCELLED);
        CHECK(document == NULL);
        qw_document_free(document);
    }

    /* Empty input is a document with an empty flow view, not an error. */
    qw_report_reset(report);
    qw_read_options_init(&options);
    options.format_hint = "md";
    document = read_md_ex("", 0, &options, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwFlowView *flow = qw_document_flow(document);
        CHECK(flow != NULL && flow->section_count == 1);
        CHECK(flow != NULL && flow->sections[0].block_count == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ---------------------------------------------------------- determinism --- */

static void serialize_json(const QwDocument *document, QwBuffer *out) {
    qw_buffer_init(out);
    CHECK(qw_document_serialize(document, "json", out) == QW_STATUS_OK);
}

static void check_determinism(void) {
    const char *input = "# Title\n"
                        "\n"
                        "intro **bold** [link](https://example.com)\n"
                        "\n"
                        "- one\n"
                        "- two\n"
                        "  - nested\n"
                        "\n"
                        "| A | B |\n"
                        "|---|---|\n"
                        "| 1 | 2 |\n"
                        "\n"
                        "```c\n"
                        "code\n"
                        "```\n"
                        "\n"
                        "![alt](img.png)\n"
                        "\n"
                        "> quote\n";
    QwReport *report = qw_report_create();
    QwReport *second_report = qw_report_create();
    QwDocument *first;
    QwDocument *second;
    QwBuffer first_json;
    QwBuffer second_json;
    QwBuffer first_txt;
    QwBuffer second_txt;
    int status = 0;
    int second_status = 0;

    CHECK(report != NULL);
    CHECK(second_report != NULL);
    qw_buffer_init(&first_json);
    qw_buffer_init(&second_json);
    qw_buffer_init(&first_txt);
    qw_buffer_init(&second_txt);
    first = read_md(input, strlen(input), QW_REPAIR_NONE, report, &status);
    second =
        read_md(input, strlen(input), QW_REPAIR_NONE, second_report,
                &second_status);
    CHECK(status == QW_STATUS_OK);
    CHECK(second_status == QW_STATUS_OK);
    CHECK(first != NULL);
    CHECK(second != NULL);
    if (first != NULL && second != NULL) {
        CHECK(strcmp(qw_document_id(first), qw_document_id(second)) == 0);
        serialize_json(first, &first_json);
        serialize_json(second, &second_json);
        CHECK(first_json.size > 0);
        CHECK(first_json.size == second_json.size);
        CHECK(first_json.data != NULL && second_json.data != NULL &&
              memcmp(first_json.data, second_json.data, first_json.size) == 0);
        CHECK(strstr((const char *)first_json.data, "\"type\": \"heading\"") !=
              NULL);
        CHECK(strstr((const char *)first_json.data, "\"type\": \"table\"") !=
              NULL);
        CHECK(strstr((const char *)first_json.data, "\"type\": \"figure\"") !=
              NULL);
        qw_document_free(first);
        qw_document_free(second);
    }
    qw_buffer_free(&first_json);
    qw_buffer_free(&second_json);

    /* Convert the same Markdown to plain text twice: deterministic bytes. */
    convert_md(input, strlen(input), &first_txt, report, &status);
    convert_md(input, strlen(input), &second_txt, report, &second_status);
    CHECK(status == QW_STATUS_OK);
    CHECK(second_status == QW_STATUS_OK);
    CHECK(first_txt.size > 0);
    CHECK(first_txt.size == second_txt.size);
    CHECK(first_txt.data != NULL && second_txt.data != NULL &&
          memcmp(first_txt.data, second_txt.data, first_txt.size) == 0);
    CHECK(strstr((const char *)first_txt.data, "Title") != NULL);
    CHECK(strstr((const char *)first_txt.data, "link") != NULL);
    CHECK(strstr((const char *)first_txt.data, "code") != NULL);
    CHECK(strstr((const char *)first_txt.data, "nested") != NULL);
    CHECK(qw_report_repair_action_count(report) == 0);
    qw_buffer_free(&first_txt);
    qw_buffer_free(&second_txt);
    qw_report_destroy(report);
    qw_report_destroy(second_report);
}

/* ----------------------------------------------------------------- main --- */

int main(void) {
    QwError error;

    check_provider();
    qw_error_clear(&error);
    CHECK(quirewise_txt_register(&error) == QW_STATUS_OK);
    check_headings();
    check_paragraphs();
    check_lists();
    check_code();
    check_quote();
    check_table();
    check_inline();
    check_images();
    check_front_matter();
    check_unclosed_fence();
    check_misc();
    check_robustness();
    check_encoding();
    check_limits();
    check_determinism();
    if (g_failures != 0) {
        fprintf(stderr, "%d markdown check(s) failed\n", g_failures);
        return 1;
    }
    printf("quirewise_markdown: all checks passed\n");
    return 0;
}
