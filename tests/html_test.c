/* Quirewise::Txt HTML reader contract tests. */

#include <stdio.h>
#include <string.h>

#include "quirewise/txt/txt.h"

static int g_failures;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,             \
                    #condition);                                                \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

/* ------------------------------------------------------------- helpers --- */

static QwDocument *read_html_options(const void *data, size_t size,
                                     const QwReadOptions *input,
                                     QwReport *report, int *status_out) {
    QwReadOptions options;
    QwSource source;
    QwDocument *document = NULL;
    int status;

    if (input != NULL) {
        options = *input;
    } else {
        qw_read_options_init(&options);
    }
    options.format_hint = "html";
    CHECK(qw_source_memory(data, size, &source) == QW_STATUS_OK);
    status = qw_read(&source, &options, &document, report);
    qw_source_close(&source);
    if (status_out != NULL) {
        *status_out = status;
    }
    return document;
}

static QwDocument *read_html(const void *data, size_t size, int repair_level,
                             QwReport *report, int *status_out) {
    QwReadOptions options;
    qw_read_options_init(&options);
    options.repair_level = repair_level;
    return read_html_options(data, size, &options, report, status_out);
}

static const QwSection *flow_section(const QwDocument *document) {
    const QwFlowView *flow = qw_document_flow(document);
    if (flow == NULL || flow->section_count == 0) {
        return NULL;
    }
    return &flow->sections[0];
}

static void block_text_into(const QwBlock *block, char *out, size_t out_size) {
    size_t index;
    size_t offset = 0;

    out[0] = '\0';
    if (block == NULL) {
        return;
    }
    for (index = 0; index < block->run_count && offset + 1u < out_size;
         index++) {
        const char *text =
            block->runs[index].text != NULL ? block->runs[index].text : "";
        size_t length = strlen(text);
        if (length > out_size - 1u - offset) {
            length = out_size - 1u - offset;
        }
        memcpy(out + offset, text, length);
        offset += length;
        out[offset] = '\0';
    }
}

static void expect_block_text(const QwBlock *block, const char *expected,
                              int line) {
    char actual[4096];
    block_text_into(block, actual, sizeof(actual));
    if (strcmp(actual, expected) != 0) {
        fprintf(stderr, "FAIL %s:%d: block text \"%s\" != \"%s\"\n", __FILE__,
                line, actual, expected);
        g_failures++;
    }
}

#define EXPECT_TEXT(block, expected) expect_block_text((block), (expected), __LINE__)

static const QwRun *find_run(const QwBlock *block, const char *text) {
    size_t index;
    if (block == NULL || text == NULL) {
        return NULL;
    }
    for (index = 0; index < block->run_count; index++) {
        if (block->runs[index].text != NULL &&
            strcmp(block->runs[index].text, text) == 0) {
            return &block->runs[index];
        }
    }
    return NULL;
}

static int report_has_warning(const QwReport *report, const char *code) {
    size_t index;
    for (index = 0; index < qw_report_warning_count(report); index++) {
        const QwWarning *warning = qw_report_warning(report, index);
        if (warning != NULL && warning->code != NULL &&
            strcmp(warning->code, code) == 0) {
            return 1;
        }
    }
    return 0;
}

static const QwRepairAction *report_find_repair(const QwReport *report,
                                                const char *code) {
    size_t index;
    for (index = 0; index < qw_report_repair_action_count(report); index++) {
        const QwRepairAction *action = qw_report_repair_action(report, index);
        if (action != NULL && action->code != NULL &&
            strcmp(action->code, code) == 0) {
            return action;
        }
    }
    return NULL;
}

static void serialize_document(const QwDocument *document, QwBuffer *out) {
    qw_buffer_init(out);
    CHECK(qw_document_serialize(document, QW_IR_FORMAT_JSON, out) ==
          QW_STATUS_OK);
}

/* ----------------------------------------------------------- provider --- */

static void check_provider(void) {
    const QwProvider *provider = quirewise_html_provider();
    QwError error;
    QwBuffer json;

    qw_error_clear(&error);
    CHECK(provider != NULL);
    if (provider == NULL) {
        return;
    }
    CHECK(strcmp(provider->id, "html") == 0);
    CHECK(strcmp(provider->version, "1") == 0);
    CHECK(provider->format_count == 1);
    CHECK(provider->formats != NULL &&
          strcmp(provider->formats[0], "html") == 0);
    CHECK(provider->extension_count == 3);
    CHECK(provider->read.run != NULL);
    CHECK(provider->read.tier == QW_TIER_T1);
    CHECK(provider->read.quality == QW_QUALITY_A);
    CHECK((provider->read.repair_levels & QW_REPAIR_MASK_R1) != 0);
    CHECK((provider->read.repair_levels & QW_REPAIR_MASK_R2) != 0);
    CHECK(provider->magic_count >= 2);
    CHECK(provider->write.run != NULL);
    CHECK(provider->write.target_count == 1);
    CHECK(provider->write.targets != NULL &&
          strcmp(provider->write.targets[0], "html") == 0);
    CHECK(provider->write.accepts == QW_VIEW_MASK(QW_VIEW_FLOW));
    CHECK(provider->write.tier == QW_TIER_T1);
    CHECK((provider->write.preserves & QW_FEATURE_TEXT) != 0);

    qw_registry_clear();
    CHECK(quirewise_html_register(&error) == QW_STATUS_OK);
    CHECK(quirewise_html_register(&error) == QW_STATUS_OK);
    CHECK(qw_registry_provider_count() == 1);
    CHECK(qw_registry_find_reader_for_format("html") == provider);

    qw_buffer_init(&json);
    CHECK(qw_registry_describe_json(&json, &error) == QW_STATUS_OK);
    CHECK(json.data != NULL);
    if (json.data != NULL) {
        CHECK(strstr((const char *)json.data, "\"html\"") != NULL);
        CHECK(strstr((const char *)json.data, "\"tier\":\"T1\"") != NULL);
        CHECK(strstr((const char *)json.data, "\"quality\":\"A\"") != NULL);
    }
    qw_buffer_free(&json);
}

/* ------------------------------------------------------- full document --- */

static void check_full_document(void) {
    static const char document_text[] =
        "<!DOCTYPE html>\n"
        "<html lang=\"zh\">\n"
        "<head><title>T</title></head>\n"
        "<body>\n"
        "<h1>One</h1>\n"
        "<h2>Two</h2>\n"
        "<p>Hello &amp; world &#x4E2D;&nbsp;end</p>\n"
        "</body>\n"
        "</html>\n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    const QwSection *section;
    const QwMetadata *metadata;
    const QwProvenance *provenance;
    int status = 0;
    size_t index;

    CHECK(report != NULL);
    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        section = flow_section(document);
        CHECK(section != NULL);
        if (section != NULL) {
            CHECK(section->block_count == 3);
            if (section->block_count == 3) {
                CHECK(section->blocks[0].kind == QW_BLOCK_HEADING);
                CHECK(section->blocks[0].heading_level == 1);
                EXPECT_TEXT(&section->blocks[0], "One");
                CHECK(section->blocks[1].kind == QW_BLOCK_HEADING);
                CHECK(section->blocks[1].heading_level == 2);
                EXPECT_TEXT(&section->blocks[1], "Two");
                CHECK(section->blocks[2].kind == QW_BLOCK_PARAGRAPH);
                EXPECT_TEXT(&section->blocks[2],
                            "Hello & world \xE4\xB8\xAD\xC2\xA0"
                            "end");
            }
            for (index = 0; index < section->block_count; index++) {
                char text[512];
                block_text_into(&section->blocks[index], text, sizeof(text));
                CHECK(strcmp(text, "T") != 0);
            }
        }
        metadata = qw_document_metadata(document);
        CHECK(metadata != NULL);
        if (metadata != NULL) {
            CHECK(metadata->title != NULL && strcmp(metadata->title, "T") == 0);
            CHECK(metadata->language != NULL &&
                  strcmp(metadata->language, "zh") == 0);
            CHECK(metadata->author == NULL);
        }
        provenance = qw_document_provenance(document);
        CHECK(provenance != NULL);
        if (provenance != NULL) {
            CHECK(provenance->has_confidence && provenance->confidence > 0.94 &&
                  provenance->confidence < 0.96);
            CHECK(provenance->reader_id != NULL &&
                  strcmp(provenance->reader_id, "html") == 0);
        }
        CHECK(qw_document_source(document) != NULL &&
              strcmp(qw_document_source(document)->format, "html") == 0);
        qw_document_free(document);
    }
    CHECK(qw_report_warning_count(report) == 0);
    qw_report_destroy(report);
}

/* ---------------------------------------------------------- headings --- */

static void check_headings(void) {
    static const char document_text[] =
        "<html><body><h1>H1</h1><h2>H2</h2><h3>H3</h3>"
        "<h4>H4</h4><h5>H5</h5><h6>H6</h6></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;
    int level;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 6);
        if (section != NULL && section->block_count == 6) {
            for (level = 1; level <= 6; level++) {
                char expected[4];
                snprintf(expected, sizeof(expected), "H%d", level);
                CHECK(section->blocks[level - 1].kind == QW_BLOCK_HEADING);
                CHECK(section->blocks[level - 1].heading_level == level);
                EXPECT_TEXT(&section->blocks[level - 1], expected);
            }
        }
        qw_document_free(document);
    }
    CHECK(qw_report_warning_count(report) == 0);
    qw_report_destroy(report);
}

/* ------------------------------------------------------------ inline --- */

static void check_inline(void) {
    static const char document_text[] =
        "<html><body><p>a <b>bold</b> <em>it</em> <code>code</code> "
        "<a href=\"https://example.test/x?y=1&amp;z=2\">link</a> "
        "<u>und</u> <s>strike</s> <del>deleted</del> "
        "<strong>strong</strong> <i>ital</i> <sub>sub</sub> "
        "<sup>sup</sup></p></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            const QwBlock *block = &section->blocks[0];
            const QwRun *run;
            CHECK(block->kind == QW_BLOCK_PARAGRAPH);
            EXPECT_TEXT(block,
                        "a bold it code link und strike deleted strong ital "
                        "sub sup");
            run = find_run(block, "bold");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_BOLD) != 0);
            run = find_run(block, "it");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_ITALIC) != 0);
            run = find_run(block, "code");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_CODE) != 0);
            run = find_run(block, "und");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_UNDERLINE) != 0);
            run = find_run(block, "strike");
            CHECK(run != NULL &&
                  (run->style.flags & QW_STYLE_STRIKETHROUGH) != 0);
            run = find_run(block, "deleted");
            CHECK(run != NULL &&
                  (run->style.flags & QW_STYLE_STRIKETHROUGH) != 0);
            run = find_run(block, "strong");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_BOLD) != 0);
            run = find_run(block, "ital");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_ITALIC) != 0);
            run = find_run(block, "sub");
            CHECK(run != NULL && (run->style.flags & QW_STYLE_SUBSCRIPT) != 0);
            run = find_run(block, "sup");
            CHECK(run != NULL &&
                  (run->style.flags & QW_STYLE_SUPERSCRIPT) != 0);
            run = find_run(block, "link");
            CHECK(run != NULL && run->href != NULL &&
                  strcmp(run->href, "https://example.test/x?y=1&z=2") == 0);
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* -------------------------------------------------- breaks and entities --- */

static void check_breaks_and_entities(void) {
    static const char document_text[] =
        "<html><body><p>line1<br>line2</p>"
        "<p>&amp; &#x4E2D; &nbsp;</p>"
        "<p>x &bogus; y</p></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 3);
        if (section != NULL && section->block_count == 3) {
            EXPECT_TEXT(&section->blocks[0], "line1\nline2");
            EXPECT_TEXT(&section->blocks[1], "& \xE4\xB8\xAD \xC2\xA0");
            EXPECT_TEXT(&section->blocks[2], "x &bogus; y");
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* -------------------------------------------------------------- lists --- */

static void check_lists(void) {
    static const char document_text[] =
        "<html><body><ul>"
        "<li>alpha</li>"
        "<li>beta<ul><li>beta-1</li></ul></li>"
        "</ul>"
        "<ol><li>first</li><li>second</li></ol>"
        "</body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 5);
        if (section != NULL && section->block_count == 5) {
            const QwBlock *block = &section->blocks[0];
            CHECK(block->kind == QW_BLOCK_LIST);
            CHECK(block->list.kind == QW_LIST_UNORDERED);
            CHECK(block->list.level == 1);
            CHECK(block->list.marker != NULL &&
                  strcmp(block->list.marker, "-") == 0);
            EXPECT_TEXT(block, "alpha");

            block = &section->blocks[1];
            CHECK(block->kind == QW_BLOCK_LIST);
            CHECK(block->list.kind == QW_LIST_UNORDERED);
            CHECK(block->list.level == 1);
            EXPECT_TEXT(block, "beta");

            block = &section->blocks[2];
            CHECK(block->kind == QW_BLOCK_LIST);
            CHECK(block->list.kind == QW_LIST_UNORDERED);
            CHECK(block->list.level == 2);
            CHECK(block->list.marker != NULL &&
                  strcmp(block->list.marker, "-") == 0);
            EXPECT_TEXT(block, "beta-1");

            block = &section->blocks[3];
            CHECK(block->kind == QW_BLOCK_LIST);
            CHECK(block->list.kind == QW_LIST_ORDERED);
            CHECK(block->list.level == 1);
            CHECK(block->list.ordinal == 1);
            CHECK(block->list.marker != NULL &&
                  strcmp(block->list.marker, "1.") == 0);
            EXPECT_TEXT(block, "first");

            block = &section->blocks[4];
            CHECK(block->kind == QW_BLOCK_LIST);
            CHECK(block->list.kind == QW_LIST_ORDERED);
            CHECK(block->list.ordinal == 2);
            CHECK(block->list.marker != NULL &&
                  strcmp(block->list.marker, "2.") == 0);
            EXPECT_TEXT(block, "second");
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* -------------------------------------------------------------- table --- */

static void check_table(void) {
    static const char document_text[] =
        "<html><body><table>"
        "<tr><th rowspan=\"2\">H1</th><th colspan=\"2\">H2</th></tr>"
        "<tr><td>a</td><td>b</td></tr>"
        "</table></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            const QwBlock *block = &section->blocks[0];
            CHECK(block->kind == QW_BLOCK_TABLE);
            CHECK(block->table.row_count == 2);
            CHECK(block->table.column_count == 3);
            CHECK(block->table.has_header == 1);
            CHECK(block->table.cell_count == 6);
            if (block->table.cell_count == 6) {
                const QwCell *cell = qw_table_cell(&section->blocks[0], 0, 0);
                CHECK(cell != NULL && cell->is_header);
                CHECK(cell != NULL && cell->row_span == 2);
                CHECK(cell != NULL && cell->text != NULL &&
                      strcmp(cell->text, "H1") == 0);
                cell = qw_table_cell(&section->blocks[0], 0, 1);
                CHECK(cell != NULL && cell->is_header);
                CHECK(cell != NULL && cell->column_span == 2);
                CHECK(cell != NULL && cell->text != NULL &&
                      strcmp(cell->text, "H2") == 0);
                cell = qw_table_cell(&section->blocks[0], 0, 2);
                CHECK(cell != NULL && cell->text == NULL);
                cell = qw_table_cell(&section->blocks[0], 1, 0);
                CHECK(cell != NULL && cell->text == NULL);
                cell = qw_table_cell(&section->blocks[0], 1, 1);
                CHECK(cell != NULL && !cell->is_header);
                CHECK(cell != NULL && cell->text != NULL &&
                      strcmp(cell->text, "a") == 0);
                cell = qw_table_cell(&section->blocks[0], 1, 2);
                CHECK(cell != NULL && cell->text != NULL &&
                      strcmp(cell->text, "b") == 0);
            }
            /* The canonical cell order is row major. */
            CHECK(section->blocks[0].table.cells[1].row == 0 &&
                  section->blocks[0].table.cells[1].column == 1);
            CHECK(section->blocks[0].table.cells[4].row == 1 &&
                  section->blocks[0].table.cells[4].column == 1 &&
                  section->blocks[0].table.cells[4].text != NULL &&
                  strcmp(section->blocks[0].table.cells[4].text, "a") == 0);
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ---------------------------------------------------------------- pre --- */

static void check_pre(void) {
    static const char document_text[] =
        "<html><body><pre class=\"language-c\">int main(void) {\n"
        "    return 0;\n}\n</pre>"
        "<pre><code class=\"lang-python\">x = 1</code></pre></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 2);
        if (section != NULL && section->block_count == 2) {
            const QwBlock *block = &section->blocks[0];
            CHECK(block->kind == QW_BLOCK_CODE);
            CHECK(block->language != NULL &&
                  strcmp(block->language, "c") == 0);
            CHECK(block->run_count == 1);
            EXPECT_TEXT(block, "int main(void) {\n    return 0;\n}\n");
            block = &section->blocks[1];
            CHECK(block->kind == QW_BLOCK_CODE);
            CHECK(block->language != NULL &&
                  strcmp(block->language, "python") == 0);
            EXPECT_TEXT(block, "x = 1");
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* --------------------------------------------------------- blockquote --- */

static void check_blockquote(void) {
    static const char document_text[] =
        "<html><body><blockquote><p>q1</p><p>q2</p></blockquote>"
        "<blockquote>bare</blockquote></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 3);
        if (section != NULL && section->block_count == 3) {
            CHECK(section->blocks[0].kind == QW_BLOCK_QUOTE);
            EXPECT_TEXT(&section->blocks[0], "q1");
            CHECK(section->blocks[1].kind == QW_BLOCK_QUOTE);
            EXPECT_TEXT(&section->blocks[1], "q2");
            CHECK(section->blocks[2].kind == QW_BLOCK_QUOTE);
            EXPECT_TEXT(&section->blocks[2], "bare");
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ------------------------------------------------------------- figure --- */

static void check_figure(void) {
    static const char document_text[] =
        "<html><body><figure>"
        "<img src=\"pic.png\" alt=\"A pic\" width=\"120\" height=\"80\">"
        "<figcaption>Caption here</figcaption>"
        "</figure>"
        "<img src=\"x.jpg\" alt=\"plain\"></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 2);
        if (section != NULL && section->block_count == 2) {
            const QwBlock *block = &section->blocks[0];
            CHECK(block->kind == QW_BLOCK_FIGURE);
            CHECK(block->figure.image.href != NULL &&
                  strcmp(block->figure.image.href, "pic.png") == 0);
            CHECK(block->figure.image.alt != NULL &&
                  strcmp(block->figure.image.alt, "A pic") == 0);
            CHECK(block->figure.image.pixel_width == 120 &&
                  block->figure.image.pixel_height == 80);
            CHECK(block->figure.caption != NULL &&
                  strcmp(block->figure.caption, "Caption here") == 0);
            block = &section->blocks[1];
            CHECK(block->kind == QW_BLOCK_FIGURE);
            CHECK(block->figure.image.href != NULL &&
                  strcmp(block->figure.image.href, "x.jpg") == 0);
            CHECK(block->figure.image.alt != NULL &&
                  strcmp(block->figure.image.alt, "plain") == 0);
            CHECK(block->figure.caption == NULL);
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ------------------------------------------------------------ excluded --- */

static void check_excluded_content(void) {
    static const char document_text[] =
        "<!DOCTYPE html><html><head><title>T</title>"
        "<style>body { color: red; }</style>"
        "<script>var x = 1;</script></head>"
        "<body><p>keep</p>"
        "<script>evil()</script><noscript>no js</noscript>"
        "</body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    QwBuffer json;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            EXPECT_TEXT(&section->blocks[0], "keep");
        }
        CHECK(qw_document_metadata(document) != NULL &&
              qw_document_metadata(document)->title != NULL &&
              strcmp(qw_document_metadata(document)->title, "T") == 0);
        serialize_document(document, &json);
        CHECK(json.data != NULL);
        if (json.data != NULL) {
            CHECK(strstr((const char *)json.data, "evil") == NULL);
            CHECK(strstr((const char *)json.data, "no js") == NULL);
            CHECK(strstr((const char *)json.data, "color: red") == NULL);
            CHECK(strstr((const char *)json.data, "var x") == NULL);
        }
        qw_buffer_free(&json);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ------------------------------------------------------------ metadata --- */

static void check_metadata(void) {
    static const char document_text[] =
        "<html lang=\"en-US\"><head><title>Doc Title</title>"
        "<meta name=\"author\" content=\"Alice\">"
        "<meta name=\"description\" content=\"A summary\">"
        "<meta name=\"keywords\" content=\"a,b\">"
        "<meta name=\"author\" content=\"Bob\">"
        "</head><body><p>x</p></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwMetadata *metadata = qw_document_metadata(document);
        const QwSection *section = flow_section(document);
        CHECK(metadata != NULL);
        if (metadata != NULL) {
            CHECK(metadata->title != NULL &&
                  strcmp(metadata->title, "Doc Title") == 0);
            CHECK(metadata->author != NULL &&
                  strcmp(metadata->author, "Alice") == 0);
            CHECK(metadata->subject != NULL &&
                  strcmp(metadata->subject, "A summary") == 0);
            CHECK(metadata->keywords != NULL &&
                  strcmp(metadata->keywords, "a,b") == 0);
            CHECK(metadata->language != NULL &&
                  strcmp(metadata->language, "en-US") == 0);
        }
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            EXPECT_TEXT(&section->blocks[0], "x");
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ----------------------------------------------- structure and quoting --- */

static void check_structure_extras(void) {
    static const char document_text[] =
        "<html><body>"
        "<p>  spaced  </p>"
        "<div>plain <span>inline</span></div>"
        "<p>a<!-- hidden -->b</p>"
        "<hr>"
        "<table><thead><tr><td>hd</td></tr></thead>"
        "<tbody><tr><td>x</td></tr></tbody></table>"
        "<ul><li><p>inner one</p><p>inner two</p></li></ul>"
        "<p><a href='single'>s</a> <a href=unquoted>u</a></p>"
        "</body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 7);
        if (section != NULL && section->block_count == 7) {
            CHECK(section->blocks[0].kind == QW_BLOCK_PARAGRAPH);
            EXPECT_TEXT(&section->blocks[0], "spaced");
            CHECK(section->blocks[1].kind == QW_BLOCK_PARAGRAPH);
            EXPECT_TEXT(&section->blocks[1], "plain inline");
            CHECK(section->blocks[2].kind == QW_BLOCK_PARAGRAPH);
            EXPECT_TEXT(&section->blocks[2], "ab");
            CHECK(section->blocks[3].kind == QW_BLOCK_HR);
            CHECK(section->blocks[4].kind == QW_BLOCK_TABLE);
            CHECK(section->blocks[4].table.row_count == 2);
            CHECK(section->blocks[4].table.column_count == 1);
            CHECK(section->blocks[4].table.has_header == 1);
            CHECK(qw_table_cell(&section->blocks[4], 0, 0) != NULL &&
                  qw_table_cell(&section->blocks[4], 0, 0)->is_header == 0);
            CHECK(qw_table_cell(&section->blocks[4], 0, 0) != NULL &&
                  qw_table_cell(&section->blocks[4], 0, 0)->text != NULL &&
                  strcmp(qw_table_cell(&section->blocks[4], 0, 0)->text,
                         "hd") == 0);
            CHECK(section->blocks[5].kind == QW_BLOCK_LIST);
            CHECK(section->blocks[5].list.level == 1);
            EXPECT_TEXT(&section->blocks[5], "inner one\ninner two");
            CHECK(section->blocks[6].kind == QW_BLOCK_PARAGRAPH);
            EXPECT_TEXT(&section->blocks[6], "s u");
            {
                const QwRun *run = find_run(&section->blocks[6], "s");
                CHECK(run != NULL && run->href != NULL &&
                      strcmp(run->href, "single") == 0);
                run = find_run(&section->blocks[6], "u");
                CHECK(run != NULL && run->href != NULL &&
                      strcmp(run->href, "unquoted") == 0);
            }
        }
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

/* ------------------------------------------------------------- repairs --- */
static void check_unclosed_tags(void) {
    static const char document_text[] = "<div><p>one<p>two";
    QwReport *report = qw_report_create();
    QwDocument *document;
    const QwRepairAction *action;
    int status = 0;

    document = read_html(document_text, strlen(document_text), QW_REPAIR_R1,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 2);
        if (section != NULL && section->block_count == 2) {
            EXPECT_TEXT(&section->blocks[0], "one");
            EXPECT_TEXT(&section->blocks[1], "two");
        }
        qw_document_free(document);
    }
    CHECK(report_has_warning(report, "html/unclosed_tag"));
    action = report_find_repair(report, "html/close_unclosed_tags");
    CHECK(action != NULL);
    if (action != NULL) {
        CHECK(action->level == QW_REPAIR_R1);
        CHECK(action->damage == QW_DAMAGE_STRUCTURE);
        CHECK(action->detail != NULL && action->detail[0] != '\0');
    }
    qw_report_destroy(report);
}

static void check_truncated(void) {
    static const char tag_text[] = "<html><body><p>hello</p><div class=\"x";
    static const char comment_text[] = "<html><body><p>x</p><!-- unfinished";
    QwReport *report = qw_report_create();
    QwDocument *document;
    const QwRepairAction *action;
    int status = 0;

    document = read_html(tag_text, strlen(tag_text), QW_REPAIR_R2, report,
                         &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            EXPECT_TEXT(&section->blocks[0], "hello");
        }
        qw_document_free(document);
    }
    CHECK(report_has_warning(report, "html/truncated"));
    action = report_find_repair(report, "html/salvage_truncated");
    CHECK(action != NULL);
    if (action != NULL) {
        CHECK(action->level == QW_REPAIR_R2);
        CHECK(action->damage == QW_DAMAGE_TRUNCATED);
    }

    qw_report_reset(report);
    document = read_html(comment_text, strlen(comment_text), QW_REPAIR_R2,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            EXPECT_TEXT(&section->blocks[0], "x");
        }
        qw_document_free(document);
    }
    CHECK(report_has_warning(report, "html/truncated"));
    qw_report_destroy(report);
}

static void check_invalid_utf8(void) {
    static const char document_text[] = "<p>ok\xFF</p>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    size_t index;
    int found_encoding_action = 0;
    int status = 0;

    document = read_html(document_text, sizeof(document_text) - 1u,
                         QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_ERR_FORMAT);
    CHECK(document == NULL);
    CHECK(qw_report_failed(report));
    CHECK(qw_report_error(report) != NULL &&
          strcmp(qw_report_error(report)->code, "html/encoding") == 0);

    qw_report_reset(report);
    document = read_html(document_text, sizeof(document_text) - 1u,
                         QW_REPAIR_R2, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 1);
        if (section != NULL && section->block_count == 1) {
            const char *text = section->blocks[0].run_count > 0
                                   ? section->blocks[0].runs[0].text
                                   : NULL;
            CHECK(text != NULL && strstr(text, "\xEF\xBF\xBD") != NULL);
        }
        qw_document_free(document);
    }
    CHECK(report_has_warning(report, "html/invalid_utf8"));
    for (index = 0; index < qw_report_repair_action_count(report); index++) {
        const QwRepairAction *action = qw_report_repair_action(report, index);
        if (action != NULL && action->level == QW_REPAIR_R2 &&
            action->damage == QW_DAMAGE_ENCODING) {
            found_encoding_action = 1;
        }
    }
    CHECK(found_encoding_action);
    qw_report_destroy(report);
}

/* ------------------------------------------------------------- charset --- */

static void check_charset(void) {
    static const char gbk_text[] =
        "<html><head><meta charset=\"gbk\"><title>T</title></head>"
        "<body><p>x</p></body></html>";
    static const char utf8_text[] =
        "<html><head><meta charset=\"UTF-8\"><title>T</title></head>"
        "<body><p>x</p></body></html>";
    static const char http_equiv_text[] =
        "<html><head><meta http-equiv=\"Content-Type\" "
        "content=\"text/html; charset=windows-1252\"><title>T</title></head>"
        "<body><p>x</p></body></html>";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html(gbk_text, strlen(gbk_text), QW_REPAIR_NONE, report,
                         &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    CHECK(report_has_warning(report, "html/charset_ignored"));
    if (document != NULL) {
        CHECK(qw_document_metadata(document) != NULL &&
              qw_document_metadata(document)->title != NULL &&
              strcmp(qw_document_metadata(document)->title, "T") == 0);
        qw_document_free(document);
    }

    qw_report_reset(report);
    document = read_html(utf8_text, strlen(utf8_text), QW_REPAIR_NONE, report,
                         &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(!report_has_warning(report, "html/charset_ignored"));
    qw_document_free(document);

    qw_report_reset(report);
    document = read_html(http_equiv_text, strlen(http_equiv_text),
                         QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(report_has_warning(report, "html/charset_ignored"));
    qw_document_free(document);
    qw_report_destroy(report);
}

/* ----------------------------------------------------------- determinism --- */

static void check_determinism(void) {
    static const char document_text[] =
        "<!DOCTYPE html><html lang=\"fr\"><head><title>Det</title></head>"
        "<body><h1>Title</h1><p>Some <b>bold</b> text &amp; more</p>"
        "<ul><li>one</li><li>two</li></ul>"
        "<table><tr><th>h</th></tr><tr><td>c</td></tr></table>"
        "<pre>code\n</pre></body></html>";
    QwReport *first_report = qw_report_create();
    QwReport *second_report = qw_report_create();
    QwDocument *first;
    QwDocument *second;
    QwBuffer first_json;
    QwBuffer second_json;
    int status = 0;

    first = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                      first_report, &status);
    CHECK(status == QW_STATUS_OK);
    second = read_html(document_text, strlen(document_text), QW_REPAIR_NONE,
                       second_report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(first != NULL && second != NULL);
    if (first != NULL && second != NULL) {
        serialize_document(first, &first_json);
        serialize_document(second, &second_json);
        CHECK(first_json.size == second_json.size);
        CHECK(first_json.data != NULL && second_json.data != NULL &&
              memcmp(first_json.data, second_json.data, first_json.size) == 0);
        CHECK(qw_document_id(first) != NULL && qw_document_id(second) != NULL &&
              strcmp(qw_document_id(first), qw_document_id(second)) == 0);
        qw_buffer_free(&first_json);
        qw_buffer_free(&second_json);
    }
    qw_document_free(first);
    qw_document_free(second);
    qw_report_destroy(first_report);
    qw_report_destroy(second_report);
}

/* -------------------------------------------------------------- limits --- */

static void check_limits(void) {
    static const char blocks_text[] = "<p>a</p><p>b</p><p>c</p>";
    static const char depth_text[] = "<div><div><div>x</div></div></div>";
    QwReport *report = qw_report_create();
    QwReadOptions options;
    QwDocument *document;
    int status = 0;

    qw_read_options_init(&options);
    options.limits.max_blocks = 2;
    document =
        read_html_options(blocks_text, strlen(blocks_text), &options, report,
                          &status);
    CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT);
    CHECK(document == NULL);
    CHECK(qw_report_failed(report));
    CHECK(qw_report_error(report) != NULL &&
          strcmp(qw_report_error(report)->code, "html/block_budget") == 0);

    qw_report_reset(report);
    qw_read_options_init(&options);
    options.limits.max_depth = 2;
    document =
        read_html_options(depth_text, strlen(depth_text), &options, report,
                          &status);
    CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT);
    CHECK(document == NULL);
    CHECK(qw_report_failed(report));
    CHECK(qw_report_error(report) != NULL &&
          strcmp(qw_report_error(report)->code, "html/depth_budget") == 0);
    qw_report_destroy(report);
}

/* ---------------------------------------------------------- cancellation --- */

static int cancel_immediately(void *context) {
    (void)context;
    return 1;
}

static void check_cancellation(void) {
    const QwProvider *provider = quirewise_html_provider();
    QwReadOptions options;
    QwDocumentBuilder *builder;
    QwSource source;
    QwReport *report = qw_report_create();
    QwError error;
    char document_text[500 * 8 + 1];
    size_t offset = 0;
    size_t index;
    int status;

    CHECK(provider != NULL && provider->read.run != NULL);
    if (provider == NULL || provider->read.run == NULL) {
        qw_report_destroy(report);
        return;
    }
    /* 500 items = 1500 tokens, enough to cross the 1024 token check. */
    for (index = 0; index < 500; index++) {
        memcpy(document_text + offset, "<p>x</p>", 8);
        offset += 8;
    }
    document_text[offset] = '\0';

    qw_error_clear(&error);
    builder = qw_document_builder_create(&error);
    CHECK(builder != NULL);
    if (builder == NULL) {
        qw_report_destroy(report);
        return;
    }
    qw_read_options_init(&options);
    options.format_hint = "html";
    options.cancel = cancel_immediately;
    options.cancel_context = NULL;
    CHECK(qw_source_memory(document_text, offset, &source) == QW_STATUS_OK);
    status = provider->read.run(provider, &source, &options, builder, report);
    qw_source_close(&source);
    CHECK(status == QW_STATUS_ERR_CANCELLED);
    qw_document_builder_destroy(builder);
    qw_report_destroy(report);
}

/* --------------------------------------------------------------- empty --- */

static void check_empty(void) {
    static const char markup_only[] = "<html><body></body></html>";
    static const char whitespace[] = " \n\t  \n";
    QwReport *report = qw_report_create();
    QwDocument *document;
    int status = 0;

    document = read_html("", 0u, QW_REPAIR_NONE, report, &status);
    CHECK(status == QW_STATUS_OK);
    CHECK(document != NULL);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 0);
        qw_document_free(document);
    }

    qw_report_reset(report);
    document = read_html(whitespace, strlen(whitespace), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 0);
        qw_document_free(document);
    }

    qw_report_reset(report);
    document = read_html(markup_only, strlen(markup_only), QW_REPAIR_NONE,
                         report, &status);
    CHECK(status == QW_STATUS_OK);
    if (document != NULL) {
        const QwSection *section = flow_section(document);
        CHECK(section != NULL && section->block_count == 0);
        qw_document_free(document);
    }
    qw_report_destroy(report);
}

int main(void) {
    check_provider();
    check_full_document();
    check_headings();
    check_inline();
    check_breaks_and_entities();
    check_lists();
    check_table();
    check_pre();
    check_blockquote();
    check_figure();
    check_excluded_content();
    check_metadata();
    check_structure_extras();
    check_unclosed_tags();
    check_truncated();
    check_invalid_utf8();
    check_charset();
    check_determinism();
    check_limits();
    check_cancellation();
    check_empty();
    if (g_failures != 0) {
        fprintf(stderr, "%d html check(s) failed\n", g_failures);
        return 1;
    }
    printf("quirewise_html: all checks passed\n");
    return 0;
}
