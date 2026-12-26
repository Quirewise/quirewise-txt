#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/ir/binary.h"
#include "quirewise/txt/m5_text_ir.h"
#include "quirewise/txt/m5_encoding.h"

#ifndef QWTXT_FIXTURE_DIR
#define QWTXT_FIXTURE_DIR "tests/fixtures"
#endif
static int checks, failures;
#define CHECK(c, msg) do { ++checks; if (!(c)) { ++failures; fprintf(stderr, "m5_text_ir_test: %s\n", msg); } } while (0)

static uint8_t *load(const char *name, size_t *size) {
    char path[1024];
    FILE *f;
    long n;
    uint8_t *data;
    snprintf(path, sizeof(path), "%s/%s", QWTXT_FIXTURE_DIR, name);
    f = fopen(path, "rb");
    if (f == NULL || fseek(f, 0L, SEEK_END) != 0) return NULL;
    n = ftell(f);
    if (n < 0 || fseek(f, 0L, SEEK_SET) != 0) { fclose(f); return NULL; }
    data = (uint8_t *)malloc((size_t)n + 1u);
    if (data == NULL || fread(data, 1u, (size_t)n, f) != (size_t)n) {
        free(data); fclose(f); return NULL;
    }
    fclose(f); *size = (size_t)n; return data;
}

static uint32_t count_type(const QwirSnapshot *s, QwirTypeId t) {
    uint32_t i, n = qwir_snapshot_object_count(s), c = 0u;
    for (i = 0u; i < n; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(s, i, &info) == QWIR_OK && info.type == t) ++c;
    }
    return c;
}

static QwirObjectId find_string(const QwirSnapshot *s, QwirTypeId type,
                                const char *key, const char *expected) {
    uint32_t i, n = qwir_snapshot_object_count(s);
    size_t len = strlen(expected);
    for (i = 0u; i < n; ++i) {
        QwirObjectInfo info;
        QwirValue v;
        if (qwir_snapshot_object_at(s, i, &info) == QWIR_OK && info.type == type &&
            qwir_snapshot_get_property(s, info.id, key, &v) == QWIR_OK &&
            v.kind == QWIR_VALUE_STRING && v.as.string.size == len &&
            memcmp(v.as.string.data, expected, len) == 0) return info.id;
    }
    return QWIR_OBJECT_ID_NONE;
}

static int has_style(const QwirSnapshot *s, QwirTypeId run_type, uint32_t flag) {
    uint32_t i, n = qwir_snapshot_object_count(s);
    for (i = 0u; i < n; ++i) {
        QwirObjectInfo info;
        QwirValue v;
        if (qwir_snapshot_object_at(s, i, &info) == QWIR_OK && info.type == run_type &&
            qwir_snapshot_get_property(s, info.id, "flags", &v) == QWIR_OK &&
            (v.as.integer & flag) != 0) return 1;
    }
    return 0;
}

static int has_list(const QwirSnapshot *s, QwirTypeId block_type, int ordered,
                    int level, int64_t ordinal, const char *marker) {
    uint32_t i, n = qwir_snapshot_object_count(s);
    for (i = 0u; i < n; ++i) {
        QwirObjectInfo info;
        QwirValue k, o, l, ord, m;
        if (qwir_snapshot_object_at(s, i, &info) != QWIR_OK || info.type != block_type ||
            qwir_snapshot_get_property(s, info.id, "kind", &k) != QWIR_OK ||
            k.as.string.size != 4u || memcmp(k.as.string.data, "list", 4u) != 0) continue;
        if (qwir_snapshot_get_property(s, info.id, "ordered", &o) != QWIR_OK ||
            qwir_snapshot_get_property(s, info.id, "level", &l) != QWIR_OK ||
            qwir_snapshot_get_property(s, info.id, "ordinal", &ord) != QWIR_OK ||
            qwir_snapshot_get_property(s, info.id, "marker", &m) != QWIR_OK) continue;
        if ((int)o.as.boolean == ordered && l.as.integer == level &&
            ord.as.integer == ordinal && m.as.string.size == strlen(marker) &&
            memcmp(m.as.string.data, marker, m.as.string.size) == 0) return 1;
    }
    return 0;
}

static double test_advance(void *userdata, const uint8_t *utf8, size_t size,
                           double font_size) {
    (void)userdata;
    (void)utf8;
    return (double)size * font_size * 0.5;
}

static uint32_t test_lookup(void *user, uint32_t scalar, uint16_t *advance) {
    (void)user;
    if (scalar == 0x301u) { *advance = 0u; return scalar; }
    *advance = 500u;
    return scalar == 0u ? 0u : scalar;
}

static uint32_t test_weighted_lookup(void *user, uint32_t scalar, uint16_t *advance) {
    (void)user;
    *advance = scalar == 'i' ? 200u : (scalar == 'm' ? 1000u : 500u);
    return scalar == 0u ? 0u : scalar;
}

static void check_unicode_wrap(QwirContext *ctx, const QwtxtM5IrIds *ids) {
    /* Han + variation selector, Han + full stop, woman scientist, Han. */
    static const uint8_t text[] =
        "\xe4\xb8\xad\xef\xb8\x80\xe6\x96\x87\xe3\x80\x82"
        "\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x94\xac\xe4\xb9\xa6";
    static const size_t offsets[] = {0, 6, 12, 23, 26};
    QwirSnapshot *snap = NULL;
    QwtxtM5ReflowOptions opts = {0};
    QwtxtM5Layout layout = {0};
    size_t i;
    CHECK(qwtxt_m5_ir_import(ctx, ids, text, sizeof(text)-1, QWTXT_M5_FLAVOR_PLAIN,
                              "UTF-8", 0, sizeof(text)-1, NULL, &snap) == QWIR_OK && snap,
          "mixed CJK and emoji import");
    if (!snap) return;
    opts.struct_size = (uint32_t)sizeof(opts);
    opts.abi_version = QWTXT_M5_IR_ABI_VERSION;
    opts.height_pts = 20;
    opts.leading_pts = 10;
    opts.font_size_pts = 2;
    opts.space_width_pts = 3;
    opts.measure.advance = test_advance; /* one point per UTF-8 byte */
    opts.width_pts = 26;
    CHECK(qwtxt_m5_reflow_ir(snap, ids, &opts, &layout) == QWIR_OK &&
          layout.line_count == 1 && layout.lines[0].width == 26,
          "no synthetic gaps between adjacent ideographs and emoji");
    qwtxt_m5_layout_free(&layout);
    opts.width_pts = 6;
    CHECK(qwtxt_m5_reflow_ir(snap, ids, &opts, &layout) == QWIR_OK &&
          layout.line_count == 4 && layout.page_count == 2,
          "CJK soft wraps respect variation selectors, closing punctuation and ZWJ");
    if (layout.line_count == 4) {
        for (i = 0; i < 4; ++i) {
            const QwtxtM5Line *line = &layout.lines[i];
            CHECK(line->source_offset == offsets[i] &&
                  line->source_length == offsets[i+1] - offsets[i] &&
                  line->width == (double)line->source_length &&
                  line->page_index == i / 2 && line->first_run == layout.lines[0].first_run &&
                  line->first_run != QWIR_OBJECT_ID_NONE, "exact cluster span, page and run");
        }
    }
    qwtxt_m5_layout_free(&layout);
    qwir_snapshot_release(snap);
}

static void check_document_projection(QwirContext *ctx, const QwtxtM5IrIds *ids) {
    QwError error = {0};
    QwDocumentBuilder *builder = qw_document_builder_create(&error);
    QwDocument *document;
    QwSection *section;
    QwBlock *block;
    QwRun *run;
    QwirSnapshot *snap = (QwirSnapshot *)(uintptr_t)1;
    CHECK(qwtxt_m5_ir_from_document(ctx, ids, NULL, &snap) == QWIR_E_INVALID_ARGUMENT && !snap,
          "absent document clears the output");
    CHECK(qwtxt_m5_ir_import(ctx, ids, NULL, 0, QWTXT_M5_FLAVOR_PLAIN, "UTF-8",
                           0, UINT64_MAX, NULL, &snap) == QWIR_E_OVERFLOW && !snap,
          "source length must fit an IR integer");
    if (!builder || qw_document_builder_set_source(builder, "md", 16, NULL) != QW_STATUS_OK ||
        !(section = qw_builder_add_flow_section(builder)) ||
        !(block = qw_flow_section_add_block(section, QW_BLOCK_PARAGRAPH)) ||
        !(run = qw_block_add_run(block))) {
        CHECK(0, "build a Core Flow document");
        if (builder) qw_document_builder_destroy(builder);
        return;
    }
    run->text = qw_arena_strdup(qw_document_builder_arena(builder), "**literal**");
    document = qw_document_builder_finish(builder, &error);
    CHECK(document && qwtxt_m5_ir_from_document(ctx, ids, document, &snap) == QWIR_OK && snap,
          "project the parsed Flow view");
    qw_document_free(document);
    CHECK(snap && find_string(snap, ids->run, "text", "**literal**") != QWIR_OBJECT_ID_NONE &&
          !has_style(snap, ids->run, QW_STYLE_BOLD), "no Markdown reparse or borrowed run data");
    qwir_snapshot_release(snap);
}

int main(void) {
    QwirContext *ctx = NULL, *decoder = NULL;
    QwtxtM5IrIds ids = QWTXT_M5_IR_IDS_INIT, dids = QWTXT_M5_IR_IDS_INIT;
    QwirSnapshot *snap = NULL, *empty = NULL, *roundtrip = NULL, *edited = NULL;
    uint8_t *plain, *markdown, *bytes = NULL, *flat = NULL;
    uint8_t *rebuilt = NULL;
    size_t plain_size = 0u, markdown_size = 0u, bytes_size = 0u, flat_size = 0u, loss_count = 0u;
    size_t rebuilt_size = 0u;
    QwtxtM5Loss loss[4];
    QwtxtM5LossDetail details[20];
    size_t detail_count = 0u;
    QwirObjectId bold;
    QwirTransaction *txn = NULL;
    QwirValue v;
    QwirStatus t_begin = QWIR_E_CORRUPT, t_set = QWIR_E_CORRUPT, t_commit = QWIR_E_CORRUPT;
    QwtxtM5Layout wide, narrow;
    QwtxtM5Layout shaped;
    QwtxtM5ShapedMeasure shaped_measure;
    QwtxtM5ReflowOptions ro;
    CHECK(qwir_context_create(NULL, &ctx) == QWIR_OK && ctx != NULL, "QWIR context create");
    CHECK(qwtxt_m5_ir_register_dialect(ctx, &ids) == QWIR_OK &&
              ids.document != QWIR_TYPE_ID_NONE && ids.block != QWIR_TYPE_ID_NONE &&
              ids.run != QWIR_TYPE_ID_NONE && ids.document != ids.block && ids.block != ids.run,
          "optional TXT QWIR dialect registers three object types");
    CHECK(qwtxt_m5_ir_register_dialect(ctx, &dids) == QWIR_E_DUPLICATE, "registration is not idempotent");
    check_unicode_wrap(ctx, &ids);
    check_document_projection(ctx, &ids);
    plain = load("m5_plain.txt", &plain_size);
    markdown = load("m5_markdown.md", &markdown_size);
    CHECK(plain != NULL && markdown != NULL && plain_size > 3u, "frozen fixtures load");
    if (plain != NULL) {
        QwTxtM5DecodeResult decoded;
        CHECK(qwtxt_m5_decode(plain, plain_size, NULL, &decoded) == QWTXT_M5_OK,
              "encoding preprocess handles UTF-8 BOM fixture");
        CHECK(qwtxt_m5_ir_import(ctx, &ids, decoded.utf8, decoded.size,
                  QWTXT_M5_FLAVOR_PLAIN, qwtxt_m5_encoding_name(decoded.encoding),
                  decoded.replacement_count, decoded.source_bytes, NULL, &snap) == QWIR_OK &&
                  snap != NULL && qwir_snapshot_revision(snap) == 2u,
              "decoded UTF-8 plain text imports as revision-2 QWIR");
        CHECK(snap != NULL && count_type(snap, ids.document) == 1u &&
                  count_type(snap, ids.block) == 6u && count_type(snap, ids.run) == 5u,
              "plain paragraphs, page break and Unicode run counts survive");
        CHECK(snap != NULL && find_string(snap, ids.run, "text", "Epsilon \xe4\xb8\xad\xf0\x9f\x98\x80") !=
                  QWIR_OBJECT_ID_NONE, "non-BMP and CJK run text stored losslessly");
        if (snap != NULL) {
            QwirObjectId doc = find_string(snap, ids.run, "text", "Alpha");
            CHECK(doc != QWIR_OBJECT_ID_NONE &&
                      qwir_snapshot_get_property(snap, doc, "flags", &v) == QWIR_OK &&
                      v.as.integer == 0, "plain runs carry explicit zero style flags");
            {
                QwtxtM5ReflowOptions po;
                QwtxtM5Layout pl;
                memset(&po, 0, sizeof(po));
                memset(&pl, 0, sizeof(pl));
                po.struct_size = (uint32_t)sizeof(po);
                po.abi_version = QWTXT_M5_IR_ABI_VERSION;
                po.width_pts = 400.0; po.height_pts = 100.0; po.margin_pts = 5.0;
                po.leading_pts = 10.0; po.space_width_pts = 5.0; po.font_size_pts = 10.0;
                po.measure.advance = test_advance;
                CHECK(qwtxt_m5_reflow_ir(snap, &ids, &po, &pl) == QWIR_OK &&
                          pl.line_count == 5u && pl.page_count == 2u &&
                          (pl.lines[4].end_flags & QWTXT_M5_LINE_PAGE_BREAK_BEFORE) != 0u &&
                          (pl.lines[3].end_flags & QWTXT_M5_LINE_PAGE_BREAK_BEFORE) == 0u &&
                          pl.lines[3].page_index == 0u && pl.lines[4].page_index == 1u &&
                          pl.lines[4].line_in_page == 0u && pl.lines[4].y == 5.0,
                      "explicit plain-text page_break starts a fresh page even when prior page has room");
                qwtxt_m5_layout_free(&pl);
            }
            CHECK(qwir_binary_encode(ctx, snap, &bytes, &bytes_size) == QWIR_OK && bytes != NULL &&
                      qwir_context_create(NULL, &decoder) == QWIR_OK &&
                      qwtxt_m5_ir_register_dialect(decoder, &dids) == QWIR_OK &&
                      qwir_binary_decode(decoder, bytes, bytes_size, &roundtrip) == QWIR_OK,
                  "TXT QWIR encodes QWB and decodes with dialect on new context");
            CHECK(roundtrip != NULL && qwir_snapshot_object_count(roundtrip) ==
                      qwir_snapshot_object_count(snap) &&
                      find_string(roundtrip, ids.run, "text", "Epsilon \xe4\xb8\xad\xf0\x9f\x98\x80") !=
                      QWIR_OBJECT_ID_NONE, "QWB round-trip preserves block/run identities and payload");
            qwir_snapshot_release(roundtrip); roundtrip = NULL;
            qwir_binary_free(ctx, bytes); bytes = NULL;
        }
        qwir_snapshot_release(snap); snap = NULL;
        qwtxt_m5_decode_result_clear(&decoded);
        free(plain);
    }
    if (markdown != NULL) {
        CHECK(qwtxt_m5_ir_import(ctx, &ids, markdown, markdown_size,
                  QWTXT_M5_FLAVOR_MARKDOWN, "UTF-8", 0u, markdown_size, NULL, &snap) == QWIR_OK &&
                  snap != NULL, "Markdown imports into structured QWIR");
        CHECK(snap != NULL && count_type(snap, ids.document) == 1u &&
                  count_type(snap, ids.block) == 11u && count_type(snap, ids.run) == 22u,
              "Markdown headings, paragraphs, nested lists, quote and inline runs all present");
        CHECK(snap != NULL && has_style(snap, ids.run, QW_STYLE_BOLD) &&
                  has_style(snap, ids.run, QW_STYLE_ITALIC) &&
                  has_style(snap, ids.run, QW_STYLE_STRIKETHROUGH) &&
                  has_style(snap, ids.run, QW_STYLE_CODE),
              "bold, italic, strike and inline code style bits survive");
        CHECK(snap != NULL && find_string(snap, ids.run, "text", "link") != QWIR_OBJECT_ID_NONE &&
                  find_string(snap, ids.run, "href", "https://example.test/a") != QWIR_OBJECT_ID_NONE,
              "inline link text and href separate fields survive");
        CHECK(snap != NULL && has_list(snap, ids.block, 0, 1, 1, "-") &&
                  has_list(snap, ids.block, 0, 2, 1, "-") &&
                  has_list(snap, ids.block, 0, 3, 1, "-") &&
                  has_list(snap, ids.block, 1, 2, 1, "1.") &&
                  has_list(snap, ids.block, 1, 1, 2, "2."),
              "nested unordered and ordered list levels, ordinals and markers preserved");
        bold = snap == NULL ? QWIR_OBJECT_ID_NONE : find_string(snap, ids.run, "text", "bold");
        if (bold != QWIR_OBJECT_ID_NONE) t_begin = qwir_txn_begin(ctx, snap, &txn);
        if (t_begin == QWIR_OK) {
            QwirValue edited_text = qwir_value_string("strong", 6u);
            t_set = qwir_txn_set_property(txn, bold, "text", &edited_text);
        }
        if (t_set == QWIR_OK) t_commit = qwir_txn_commit(txn, &edited);
        CHECK(bold != QWIR_OBJECT_ID_NONE && t_begin == QWIR_OK && t_set == QWIR_OK && t_commit == QWIR_OK,
              "transaction edits one inline run without rebuilding snapshot");
        txn = NULL;
        CHECK(edited != NULL && qwir_snapshot_revision(edited) == 3u &&
                  find_string(edited, ids.run, "text", "strong") != QWIR_OBJECT_ID_NONE &&
                  find_string(edited, ids.run, "text", "italic") != QWIR_OBJECT_ID_NONE &&
                  count_type(edited, ids.run) == 22u,
              "edited revision preserves neighboring styles, blocks and counts");
        {
            static const char expected_flat[] =
                "Heading One\nHeading Two\nParagraph strong and italic with strike and code plus link. "
                "Soft line continues here.\nHard break here.\n"
                "root one\nnested two\nnested three\nroot again\nordered child\nfirst\nsecond\nquote emphasis\n";
            CHECK(edited != NULL && qwtxt_m5_ir_to_plain(edited, &ids, &flat, &flat_size,
                      loss, 4u, &loss_count) == QWIR_OK && flat != NULL &&
                      flat_size == sizeof(expected_flat) - 1u &&
                      memcmp(flat, expected_flat, flat_size) == 0,
                  "flattened plain text preserves visible run order and edited text without markup");
            CHECK(loss_count == 8u && loss[0].kind == QWTXT_M5_LOSS_HEADING && loss[0].count == 2u &&
                      loss[1].kind == QWTXT_M5_LOSS_LIST && loss[1].count == 7u &&
                      loss[2].kind == QWTXT_M5_LOSS_QUOTE && loss[2].count == 1u &&
                      loss[3].kind == QWTXT_M5_LOSS_BOLD && loss[3].count == 2u,
                  "loss list reports full counts even when caller buffer is shorter");
            CHECK(strcmp(qwtxt_m5_loss_name(QWTXT_M5_LOSS_INLINE_CODE), "inline_code") == 0 &&
                      strcmp(qwtxt_m5_loss_name(QWTXT_M5_LOSS_OTHER_STYLE), "other_style") == 0,
                  "loss names are stable");
            qwtxt_m5_ir_free(flat); flat = NULL;
            flat = (uint8_t *)(uintptr_t)1u; flat_size = 99u; loss_count = 99u;
            CHECK(qwtxt_m5_ir_to_plain(NULL, &ids, &flat, &flat_size, NULL, 0u, &loss_count) ==
                      QWIR_E_INVALID_ARGUMENT && flat == NULL && flat_size == 0u && loss_count == 0u,
                  "invalid flatten arguments clear output");
        }
        {
            size_t di;
            int bold_detail = 0, link_detail = 0;
            QwirObjectId link_run = edited == NULL ? QWIR_OBJECT_ID_NONE :
                find_string(edited, ids.run, "text", "link");
            CHECK(edited != NULL && qwtxt_m5_ir_loss_details(edited, &ids,
                      details, 20u, &detail_count) == QWIR_OK && detail_count == 16u &&
                      details[0].kind == QWTXT_M5_LOSS_HEADING &&
                      details[0].block_order == 0u && details[0].run == QWIR_OBJECT_ID_NONE &&
                      details[1].kind == QWTXT_M5_LOSS_HEADING && details[1].block_order == 1u,
                  "detailed losses expand one record per discarded block role/style in reading order");
            for (di = 0u; di < detail_count; ++di) {
                if (details[di].kind == QWTXT_M5_LOSS_BOLD && details[di].run == bold &&
                    details[di].block_order == 2u && details[di].run_order == 1u) bold_detail = 1;
                if (details[di].kind == QWTXT_M5_LOSS_LINK && details[di].run == link_run &&
                    details[di].block_order == 2u && details[di].run_order == 9u) link_detail = 1;
            }
            CHECK(bold_detail != 0 && link_detail != 0 &&
                      details[detail_count - 1u].kind == QWTXT_M5_LOSS_BOLD &&
                      details[detail_count - 1u].block_order == 10u,
                  "detailed loss pinpoints edited bold/link runs by object id and order, ending with quote bold");
            detail_count = 99u;
            CHECK(qwtxt_m5_ir_loss_details(edited, &ids, details, 2u, &detail_count) == QWIR_OK &&
                      detail_count == 16u && details[0].kind == QWTXT_M5_LOSS_HEADING &&
                      details[1].kind == QWTXT_M5_LOSS_HEADING,
                  "short detail buffer preserves prefix and full loss total");
            detail_count = 99u;
            CHECK(qwtxt_m5_ir_loss_details(NULL, &ids, details, 20u, &detail_count) ==
                      QWIR_E_INVALID_ARGUMENT && detail_count == 0u,
                  "invalid detailed loss query clears count");
        }
        memset(&wide, 0, sizeof(wide)); memset(&narrow, 0, sizeof(narrow));
        memset(&ro, 0, sizeof(ro));
        ro.struct_size = (uint32_t)sizeof(ro); ro.abi_version = QWTXT_M5_IR_ABI_VERSION;
        ro.height_pts = 60.0; ro.margin_pts = 5.0; ro.leading_pts = 10.0;
        ro.space_width_pts = 5.0; ro.font_size_pts = 10.0; ro.measure.advance = test_advance;
        ro.width_pts = 220.0;
        CHECK(edited != NULL && qwtxt_m5_reflow_ir(edited, &ids, &ro, &wide) == QWIR_OK &&
                  wide.line_count > 10u && wide.page_count > 1u,
              "wide measured reflow produces ordered uniform-leading pages through Layout");
        ro.width_pts = 75.0;
        CHECK(edited != NULL && qwtxt_m5_reflow_ir(edited, &ids, &ro, &narrow) == QWIR_OK &&
                  narrow.line_count > wide.line_count &&
                  narrow.page_count >= wide.page_count && narrow.page_count > 1u,
              "narrow column wraps into strictly more lines and pages");
        memset(&shaped, 0, sizeof(shaped));
        shaped_measure.lookup = test_weighted_lookup;
        shaped_measure.user = NULL;
        ro.width_pts = 220.0;
        ro.measure.advance = qwtxt_m5_shaped_advance;
        ro.measure.userdata = &shaped_measure;
        CHECK(qwtxt_m5_reflow_ir(edited, &ids, &ro, &shaped) == QWIR_OK &&
                  shaped.line_count > 10u && shaped.page_count > 1u &&
                  shaped.lines[0].width != wide.lines[0].width &&
                  shaped.lines[0].width < wide.lines[0].width,
              "Shaping-weighted word advances drive Layout widths without stale cached metrics");
        CHECK(qwtxt_m5_shaped_advance(&shaped_measure, (const uint8_t *)"\xFF", 1u, 10.0) < 0.0 &&
                  qwtxt_m5_shaped_advance(&shaped_measure, (const uint8_t *)"A", 1u, 0.0) < 0.0,
              "shaped measure rejects malformed UTF-8 and invalid size");
        ro.measure.advance = test_advance;
        ro.measure.userdata = NULL;
        ro.width_pts = 75.0;
        qwtxt_m5_layout_free(&shaped);
        {
            uint8_t *ttf_data = load("demo.ttf", &plain_size);
            QwtxtM5TtfFont font;
            QwtxtM5ShapedMeasure ttf_measure;
            QwtxtM5ReflowOptions ttf_options;
            QwtxtM5ShapedGlyph *ttf_glyphs = NULL;
            QwirSnapshot *ttf_snap = NULL;
            QwtxtM5Line *dummy_unused = NULL;
            size_t ttf_glyph_count = 0u;
            uint16_t probe_advance = 99u;
            (void)dummy_unused;
            memset(&font, 0, sizeof(font));
            font.data = ttf_data; font.size = plain_size;
            CHECK(ttf_data != NULL &&
                      qwtxt_m5_ttf_lookup(&font, 'Z', &probe_advance) == 0u &&
                      probe_advance == 0u && qwtxt_m5_ttf_lookup(NULL, 'A', &probe_advance) == 0u,
                  "TrueType lookup returns missing for unmapped scalar and invalid font");
            CHECK(qwtxt_m5_ir_import(ctx, &ids, (const uint8_t *)"AA", 2u,
                      QWTXT_M5_FLAVOR_PLAIN, "UTF-8", 0u, 2u, NULL, &ttf_snap) == QWIR_OK &&
                      qwtxt_m5_shape_ir(ttf_snap, &ids, qwtxt_m5_ttf_lookup,
                          &font, 10.0, &ttf_glyphs, &ttf_glyph_count) == QWIR_OK &&
                      ttf_glyph_count == 2u && ttf_glyphs[0].gid == 1u &&
                      ttf_glyphs[0].advance_1000 == 700u && ttf_glyphs[0].advance_pts == 7.0 &&
                      ttf_glyphs[1].source_offset == 1u,
                  "real TrueType cmap/hmtx advances reach Shaping and source byte spans");
            memset(&shaped, 0, sizeof(shaped));
            ttf_measure.lookup = qwtxt_m5_ttf_lookup; ttf_measure.user = &font;
            memset(&ttf_options, 0, sizeof(ttf_options));
            ttf_options.struct_size = (uint32_t)sizeof(ttf_options);
            ttf_options.abi_version = QWTXT_M5_IR_ABI_VERSION;
            ttf_options.width_pts = 100.0; ttf_options.height_pts = 100.0;
            ttf_options.margin_pts = 5.0; ttf_options.leading_pts = 10.0;
            ttf_options.space_width_pts = 5.0; ttf_options.font_size_pts = 10.0;
            ttf_options.measure.advance = qwtxt_m5_shaped_advance;
            ttf_options.measure.userdata = &ttf_measure;
            CHECK(qwtxt_m5_reflow_ir(ttf_snap, &ids, &ttf_options, &shaped) == QWIR_OK &&
                      shaped.line_count == 1u && shaped.lines[0].width == 14.0,
                  "Font hmtx advances summed by Shaping directly determine Layout width");
            qwtxt_m5_layout_free(&shaped);
            qwtxt_m5_clusters_free(ttf_glyphs);
            qwir_snapshot_release(ttf_snap);
            free(ttf_data);
        }
        {
            size_t li;
            int geom = 1, markers = 0, marker_bad = 0, order_ok = 1, sources = 0;
            uint64_t last_block = 0u, last_offset = 0u;
            for (li = 0u; li < narrow.line_count; ++li) {
                const QwtxtM5Line *ln = &narrow.lines[li];
                if (ln->page_index >= narrow.page_count || ln->line_in_page >= 5u ||
                    ln->y != 5.0 + (double)ln->line_in_page * 10.0 || ln->width > 65.0 + 1e-9)
                    geom = 0;
                if (li != 0u && ln->block_order < last_block) order_ok = 0;
                if (li != 0u && ln->block_order == last_block &&
                    ln->source_offset < last_offset) order_ok = 0;
                last_block = ln->block_order; last_offset = ln->source_offset;
                if (ln->first_run != QWIR_OBJECT_ID_NONE) ++sources;
                if ((ln->end_flags & QWTXT_M5_LINE_MARKER) != 0u) {
                    ++markers;
                    if (ln->marker_x != 5.0 || (ln->marker_width != 10.0 && ln->marker_width != 15.0) ||
                        ln->x != 5.0 + ln->marker_width || ln->source_length == 0u) marker_bad = 1;
                } else if (ln->x == 15.0 || ln->x == 20.0) {
                    if (ln->marker_width != 0.0 || ln->width > 75.0 + 1e-9 - ln->x) marker_bad = 1;
                } else if (ln->x != 5.0) geom = 0;
            }
            CHECK(geom != 0, "line geometry fits margins/column on page grid");
            CHECK(order_ok != 0 && sources == (int)narrow.line_count,
                  "reading order is monotonic and every line names its source Run");
            CHECK(markers == 7 && marker_bad == 0,
                  "all seven lists hang markers at margin and align continuation text at marker+space");
            {
                int bold_line = 0;
                for (li = 0u; li < narrow.line_count; ++li)
                    if (narrow.lines[li].first_run == bold) bold_line = 1;
                CHECK(bold_line != 0, "narrow wrap records the bold Run as a line's source cluster owner");
            }
        }
        {
            QwtxtM5Layout badlayout;
            QwtxtM5ReflowOptions bad = ro;
            bad.width_pts = 0.0;
            CHECK(qwtxt_m5_reflow_ir(edited, &ids, &bad, &badlayout) == QWIR_E_INVALID_ARGUMENT &&
                      badlayout.lines == NULL && badlayout.line_count == 0u,
                  "degenerate width fails closed without a layout");
        }
        {
            QwtxtM5ShapedGlyph *glyphs = NULL;
            size_t glyph_count = 0u, gi, strong_count = 0u, offset = 10u;
            double strong_width = 0.0;
            int source_ok = 1;
            CHECK(edited != NULL && qwtxt_m5_shape_ir(edited, &ids, test_lookup,
                      NULL, 10.0, &glyphs, &glyph_count) == QWIR_OK &&
                      glyphs != NULL && glyph_count > 50u,
                  "standalone Shaping maps QWIR words to scalar glyphs");
            for (gi = 0u; gi < glyph_count; ++gi) {
                if (glyphs[gi].source_length == 0u || glyphs[gi].run == QWIR_OBJECT_ID_NONE ||
                    glyphs[gi].advance_pts < 0.0 || glyphs[gi].rtl != 0u) source_ok = 0;
                if (glyphs[gi].run == bold) {
                    if (glyphs[gi].source_offset != offset || glyphs[gi].source_length != 1u ||
                        glyphs[gi].source_count != 1u) source_ok = 0;
                    ++offset; ++strong_count; strong_width += glyphs[gi].advance_pts;
                }
            }
            CHECK(source_ok != 0 && strong_count == 6u && offset == 16u && strong_width == 30.0,
                  "clusters retain Run id, logical scalar scope and contiguous source bytes/advance");
            qwtxt_m5_clusters_free(glyphs);
            glyphs = (QwtxtM5ShapedGlyph *)(uintptr_t)1u; glyph_count = 99u;
            CHECK(qwtxt_m5_shape_ir(edited, &ids, NULL, NULL, 10.0, &glyphs, &glyph_count) ==
                      QWIR_E_INVALID_ARGUMENT && glyphs == NULL && glyph_count == 0u,
                  "missing glyph lookup fails closed and clears shaped output");
        }
        {
            static const char expected_md[] =
                "# Heading One\n\n## Heading Two\n\n"
                "Paragraph **strong** and *italic* with ~~strike~~ and `code` plus [link](https://example.test/a). "
                "Soft line continues here.\nHard break here.\n\n"
                "- root one\n  - nested two\n    - nested three\n- root again\n"
                "  1. ordered child\n1. first\n2. second\n\n> quote **emphasis**\n\n";
            QwirSnapshot *again = NULL;
            CHECK(edited != NULL && qwtxt_m5_ir_to_markdown(edited, &ids, &rebuilt, &rebuilt_size) ==
                      QWIR_OK && rebuilt_size == sizeof(expected_md) - 1u &&
                      memcmp(rebuilt, expected_md, rebuilt_size) == 0,
                  "edited QWIR reconstructs canonical Markdown with headings, nested markers and inline styles");
            CHECK(edited != NULL && rebuilt != NULL &&
                      qwtxt_m5_ir_import(ctx, &ids, rebuilt, rebuilt_size,
                          QWTXT_M5_FLAVOR_MARKDOWN, "UTF-8", 0u, rebuilt_size, NULL, &again) ==
                      QWIR_OK && again != NULL &&
                      count_type(again, ids.block) == 11u && count_type(again, ids.run) == 22u &&
                      find_string(again, ids.run, "text", "strong") != QWIR_OBJECT_ID_NONE &&
                      find_string(again, ids.run, "href", "https://example.test/a") != QWIR_OBJECT_ID_NONE &&
                      has_style(again, ids.run, QW_STYLE_BOLD) &&
                      has_list(again, ids.block, 1, 2, 1, "1.") &&
                      has_list(again, ids.block, 1, 1, 2, "2."),
                  "reconstructed Markdown re-imports with equivalent structured blocks, runs, styles and links");
            qwir_snapshot_release(again);
            qwtxt_m5_ir_free(rebuilt); rebuilt = NULL;
        }
        {
            static const char em[] = "A **bold \\*star\\*** and [x\\[y\\]](https://e.test) and `c\\d`.\n";
            QwirSnapshot *a = NULL, *b = NULL;
            uint8_t *out = NULL;
            size_t out_size = 0u;
            CHECK(edited != NULL &&
                      qwtxt_m5_ir_import(ctx, &ids, (const uint8_t *)em, sizeof(em) - 1u,
                          QWTXT_M5_FLAVOR_MARKDOWN, "UTF-8", 0u, sizeof(em) - 1u, NULL, &a) == QWIR_OK &&
                      a != NULL &&
                      find_string(a, ids.run, "text", "bold *star*") != QWIR_OBJECT_ID_NONE &&
                      has_style(a, ids.run, QW_STYLE_BOLD),
                  "legacy reader preserves literal star inside strong and link text");
            CHECK(a != NULL && qwtxt_m5_ir_to_markdown(a, &ids, &out, &out_size) == QWIR_OK &&
                      out != NULL && out_size > 0u &&
                      qwtxt_m5_ir_import(ctx, &ids, out, out_size, QWTXT_M5_FLAVOR_MARKDOWN,
                          "UTF-8", 0u, out_size, NULL, &b) == QWIR_OK && b != NULL &&
                      find_string(b, ids.run, "text", "bold *star*") != QWIR_OBJECT_ID_NONE &&
                      has_style(b, ids.run, QW_STYLE_BOLD) &&
                      find_string(b, ids.run, "href", "https://e.test") != QWIR_OBJECT_ID_NONE &&
                      has_style(b, ids.run, QW_STYLE_CODE),
                  "writer escapes literal emphasis/link/code markers and survives semantic re-import");
            qwtxt_m5_ir_free(out);
            qwir_snapshot_release(a); qwir_snapshot_release(b);
        }
        CHECK(edited != NULL && qwir_binary_encode(ctx, edited, &bytes, &bytes_size) == QWIR_OK &&
                  qwir_binary_decode(decoder, bytes, bytes_size, &roundtrip) == QWIR_OK &&
                  qwir_snapshot_revision(roundtrip) == 3u &&
                  find_string(roundtrip, ids.run, "text", "strong") != QWIR_OBJECT_ID_NONE &&
                  has_style(roundtrip, ids.run, QW_STYLE_ITALIC),
              "edited structured QWIR round-trips QWB with new revision");
        qwir_binary_free(ctx, bytes); bytes = NULL;
        qwir_snapshot_release(roundtrip); roundtrip = NULL;
        qwir_snapshot_release(edited); edited = NULL;
        qwir_snapshot_release(snap); snap = NULL;
        free(markdown);
    }
    {
        static const uint8_t bad[] = {0x41, 0xC3, 0x28};
        CHECK(qwtxt_m5_ir_import(ctx, &ids, bad, sizeof(bad), QWTXT_M5_FLAVOR_PLAIN,
                  "UTF-8", 0u, sizeof(bad), NULL, &snap) != QWIR_OK && snap == NULL,
              "malformed UTF-8 is rejected without a snapshot");
        CHECK(qwtxt_m5_ir_import(ctx, &ids, (const uint8_t *)"", 0u, QWTXT_M5_FLAVOR_PLAIN,
                  "UTF-8", 0u, 0u, NULL, &empty) == QWIR_OK && empty != NULL &&
                  count_type(empty, ids.document) == 1u && count_type(empty, ids.block) == 0u,
              "empty text still records source metadata document");
        qwtxt_m5_layout_free(&wide);
        qwtxt_m5_layout_free(&narrow);
        CHECK(empty != NULL && qwtxt_m5_reflow_ir(empty, &ids, &ro, &wide) == QWIR_OK &&
                  wide.lines == NULL && wide.line_count == 0u && wide.page_count == 0u &&
                  qwtxt_m5_reflow_ir(empty, &ids, &ro, &narrow) == QWIR_OK &&
                  narrow.line_count == 0u, "empty document yields no lines or pages");
        qwir_snapshot_release(empty);
    }
    qwtxt_m5_layout_free(&wide);
    qwtxt_m5_layout_free(&narrow);
    qwtxt_m5_layout_free(&shaped);
    qwtxt_m5_ir_free(rebuilt);
    qwir_binary_free(ctx, bytes);
    qwir_snapshot_release(snap);
    qwir_snapshot_release(edited);
    qwir_context_release(ctx);
    qwir_context_release(decoder);
    printf("m5_text_ir_test: checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
