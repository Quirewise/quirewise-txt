/*
 * Optional M5-B Text/Markdown Flow -> QWIR dialect (experimental ABI 1).
 * Built separately with QUIREWISE_TXT_BUILD_M5_TEXT_IR=ON; default Txt and
 * TxtM5 targets are unaffected. This adapter stores legacy Flow blocks/runs
 * losslessly for the supported block kinds; table/figure structures are not
 * flattened and are rejected with QWIR_E_UNSUPPORTED.
 */
#ifndef QUIREWISE_TXT_M5_TEXT_IR_H
#define QUIREWISE_TXT_M5_TEXT_IR_H

#include <stddef.h>
#include <stdint.h>

#include "quirewise/ir/ir.h"

#if defined(_WIN32) && defined(QUIREWISE_TXT_M5_IR_SHARED)
#  if defined(QUIREWISE_TXT_M5_IR_EXPORTS)
#    define QWTXT_M5_IR_API __declspec(dllexport)
#  else
#    define QWTXT_M5_IR_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && defined(QUIREWISE_TXT_M5_IR_SHARED)
#  define QWTXT_M5_IR_API __attribute__((visibility("default")))
#else
#  define QWTXT_M5_IR_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define QWIR_TXT_DIALECT_NAMESPACE "org.quirewise.txt"
#define QWIR_TXT_DIALECT_VERSION 1u
#define QWTXT_M5_IR_ABI_VERSION 1u

typedef struct QwtxtM5IrIds {
    QwirTypeId document;
    QwirTypeId block;
    QwirTypeId run;
} QwtxtM5IrIds;

#define QWTXT_M5_IR_IDS_INIT { QWIR_TYPE_ID_NONE, QWIR_TYPE_ID_NONE, QWIR_TYPE_ID_NONE }

typedef enum QwtxtM5Flavor {
    QWTXT_M5_FLAVOR_PLAIN = 0,
    QWTXT_M5_FLAVOR_MARKDOWN = 1
} QwtxtM5Flavor;

typedef struct QwReport QwReport;
typedef struct QwDocument QwDocument;

/* Defines Document, Block and Run custom types. */
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_register_dialect(
    QwirContext *context, QwtxtM5IrIds *out_ids);

/* Project the Flow view of an immutable Core document without re-reading
 * Markdown. The caller retains the v1 envelope, section boundaries, source
 * metadata and any fields outside this dialect. The snapshot owns its data. */
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_from_document(
    QwirContext *context, const QwtxtM5IrIds *ids, const QwDocument *document,
    QwirSnapshot **out_snapshot);

/* Reads already-decoded UTF-8 through the locked TXT/Markdown provider and
 * stores Flow structure in a new revision-2 QWIR snapshot. `encoding` is
 * source metadata (e.g. "UTF-16LE"); replacements compares decoded U+FFFD
 * explicitly supplied by the caller. Malformed UTF-8/read errors fail with
 * no snapshot. `report` (optional) receives legacy read diagnostics. */
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_import(
    QwirContext *context, const QwtxtM5IrIds *ids, const uint8_t *utf8,
    size_t size, QwtxtM5Flavor flavor, const char *encoding,
    uint64_t replacements, uint64_t source_bytes, QwReport *report,
    QwirSnapshot **out_snapshot);

typedef enum QwtxtM5LossKind {
    QWTXT_M5_LOSS_HEADING = 1, QWTXT_M5_LOSS_LIST = 2,
    QWTXT_M5_LOSS_QUOTE = 3, QWTXT_M5_LOSS_CODE = 4,
    QWTXT_M5_LOSS_CAPTION = 5, QWTXT_M5_LOSS_FOOTNOTE = 6,
    QWTXT_M5_LOSS_HR = 7, QWTXT_M5_LOSS_PAGE_BREAK = 8,
    QWTXT_M5_LOSS_BOLD = 9, QWTXT_M5_LOSS_ITALIC = 10,
    QWTXT_M5_LOSS_STRIKE = 11, QWTXT_M5_LOSS_INLINE_CODE = 12,
    QWTXT_M5_LOSS_LINK = 13, QWTXT_M5_LOSS_OTHER_STYLE = 14,
    QWTXT_M5_LOSS_KIND_COUNT = 15
} QwtxtM5LossKind;

typedef struct QwtxtM5Loss {
    QwtxtM5LossKind kind;
    uint64_t count;
} QwtxtM5Loss;

typedef struct QwtxtM5LossDetail {
    QwtxtM5LossKind kind;
    QwirObjectId block;
    QwirObjectId run;      /* QWIR_OBJECT_ID_NONE for block-role losses */
    uint64_t block_order;
    uint64_t run_order;    /* 0 for block-role losses */
} QwtxtM5LossDetail;

/* Writes visible run text as UTF-8 plain text in block/run order, one LF per
 * nonempty block. It never invents Markdown markers. Every discarded heading,
 * list, quote, code/other block role, inline style and hyperlink is counted in
 * losses[0..min(capacity,count)-1] and *out_loss_count. A short capacity still
 * returns the text and full loss count. Release text with qwtxt_m5_ir_free. */
QWTXT_M5_IR_API const char *qwtxt_m5_loss_name(QwtxtM5LossKind kind);
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_to_plain(
    const QwirSnapshot *snapshot, const QwtxtM5IrIds *ids,
    uint8_t **out_text, size_t *out_size, QwtxtM5Loss *losses,
    size_t loss_capacity, size_t *out_loss_count);
QWTXT_M5_IR_API void qwtxt_m5_ir_free(void *data);

/* Same ordering/inventory as the aggregate list, expanded to one record per
 * discarded object role or run style/link. A short capacity retains the
 * reading-order prefix and still returns the full count. Pure query. */
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_loss_details(
    const QwirSnapshot *snapshot, const QwtxtM5IrIds *ids,
    QwtxtM5LossDetail *details, size_t capacity, size_t *out_count);

/* Reconstructs canonical Markdown from the structured dialect: ATX headings,
 * paragraphs, indented nested unordered/ordered list blocks with retained
 * markers/ordinals, blockquotes, fenced code and inline bold/italic/strike/
 * code/link wrappers. It adds no prose; re-import is the semantic round-trip
 * check. Caller frees output with qwtxt_m5_ir_free. Unsupported block kinds
 * fail without partial output. */
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_to_markdown(
    const QwirSnapshot *snapshot, const QwtxtM5IrIds *ids,
    uint8_t **out_text, size_t *out_size);

/* Deterministic, caller-measured reflow of structured TXT QWIR through the
 * standalone Layout library. The callback returns a finite advance >=0 in
 * points for one UTF-8 token. Space width and leading are explicit.
 * Non-ASCII blocks also wrap within tokens at Unicode line opportunities
 * that are extended grapheme boundaries, without inserting a space. An
 * indivisible group may exceed the column width. Offsets remain byte-based.
 * Widths below the margins or invalid metrics fail without a layout. Lines
 * are in reading order. List text is hanging-indented: on its first line the
 * marker occupies [marker_x, marker_x+marker_width] and text starts at x;
 * continuation lines keep x without a marker. source_offset/source_length
 * are byte ranges in the block's concatenated visible run text and
 * first_run names the run owning source_offset. */
typedef struct QwtxtM5Measure {
    void *userdata;
    double (*advance)(void *userdata, const uint8_t *utf8, size_t size,
                      double font_size);
} QwtxtM5Measure;

typedef struct QwtxtM5ReflowOptions {
    uint32_t struct_size;
    uint32_t abi_version;
    double width_pts;
    double height_pts;
    double margin_pts;
    double leading_pts;
    double space_width_pts;
    double font_size_pts;
    QwtxtM5Measure measure;
} QwtxtM5ReflowOptions;

enum {
    QWTXT_M5_LINE_END_INPUT = 0,
    QWTXT_M5_LINE_END_SOFT = 1,
    QWTXT_M5_LINE_END_HARD = 2,
    QWTXT_M5_LINE_MARKER = 4u,
    QWTXT_M5_LINE_PAGE_BREAK_BEFORE = 8u
};

typedef struct QwtxtM5Line {
    QwirObjectId block;
    QwirObjectId first_run;
    uint64_t block_order;
    uint64_t source_offset;
    uint64_t source_length;
    uint64_t item_first;
    uint64_t item_count;
    uint32_t page_index;
    uint32_t line_in_page;
    uint32_t end_flags;
    double x, y, width, leading;
    double marker_x, marker_width;
} QwtxtM5Line;

typedef struct QwtxtM5Layout {
    QwtxtM5Line *lines;
    size_t line_count;
    size_t page_count;
} QwtxtM5Layout;

QWTXT_M5_IR_API QwirStatus qwtxt_m5_reflow_ir(
    const QwirSnapshot *snapshot, const QwtxtM5IrIds *ids,
    const QwtxtM5ReflowOptions *options, QwtxtM5Layout *out_layout);
QWTXT_M5_IR_API void qwtxt_m5_layout_free(QwtxtM5Layout *layout);

/* Real scalar/cluster shaping through the standalone Shaping library for
 * words in structured TXT QWIR. The lookup supplies gid/advance_1000 per
 * Unicode scalar. Passing qwtxt_m5_ttf_lookup directly with a QwtxtM5TtfFont
 * enables font-backed substitutions in both shaping and measurement. Wrappers
 * and custom callbacks use scalar lookup only. Windows DLL callers must use
 * the installed target's QUIREWISE_TXT_M5_IR_SHARED definition so the imported
 * callback has the same address as the library function. Each returned glyph
 * names its source Run and scalar range (and corresponding block byte range)
 * so combining/cluster provenance is explicit. Whitespace is not shaped. */
typedef uint32_t (*QwtxtM5GlyphLookup)(void *user, uint32_t scalar,
                                       uint16_t *advance_1000);
typedef struct QwtxtM5ShapedGlyph {
    QwirObjectId block, run;
    uint64_t block_order, run_order;
    uint64_t source_offset, source_length;
    uint32_t source_first, source_count;
    uint32_t gid;
    uint16_t advance_1000;
    uint8_t rtl;
    double advance_pts;
} QwtxtM5ShapedGlyph;
QWTXT_M5_IR_API QwirStatus qwtxt_m5_shape_ir(
    const QwirSnapshot *snapshot, const QwtxtM5IrIds *ids,
    QwtxtM5GlyphLookup lookup, void *user, double font_size_pts,
    QwtxtM5ShapedGlyph **out_glyphs, size_t *out_count);
QWTXT_M5_IR_API void qwtxt_m5_clusters_free(void *glyphs);

typedef struct QwtxtM5ShapedMeasure {
    QwtxtM5GlyphLookup lookup;
    void *user;
} QwtxtM5ShapedMeasure;

/* Drop-in QwtxtM5Measure.advance callback backed by Shaping. It decodes one
 * UTF-8 word and sums shaped 1/1000 advances at the supplied point size.
 * Returns -1 without a glyph lookup or for malformed UTF-8, which Layout
 * rejects as an invalid measurement. */
QWTXT_M5_IR_API double qwtxt_m5_shaped_advance(
    void *userdata, const uint8_t *utf8, size_t size, double font_size_pts);

typedef struct QwtxtM5TtfFont {
    const uint8_t *data;
    size_t size;
} QwtxtM5TtfFont;

/* QwtxtM5GlyphLookup adapter for caller-owned plain TrueType sfnt bytes,
 * backed by the standalone Font library's cmap/hmtx readers. Missing or
 * malformed glyphs return 0 with *advance_1000=0; advances saturate uint16. */
QWTXT_M5_IR_API uint32_t qwtxt_m5_ttf_lookup(void *userdata, uint32_t scalar,
                                              uint16_t *advance_1000);

#ifdef __cplusplus
}
#endif
#endif
