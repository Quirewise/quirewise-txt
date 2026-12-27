/* M5-B: shape TXT QWIR word scalars with standalone Shaping, trace sources. */
#include "quirewise/txt/m5_text_ir.h"

#include "quirewise/font/font.h"
#include "quirewise/shaping/shaping.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct ClRun {
    QwirObjectId id;
    QwirObjectId block;
    const uint8_t *text;
    size_t size;
    int64_t order;
} ClRun;

typedef struct ClBlock {
    QwirObjectId id;
    const uint8_t *kind;
    size_t kind_size;
    int64_t order;
} ClBlock;

void qwtxt_m5_clusters_free(void *glyphs) { free(glyphs); }

static int cl_str(const QwirSnapshot *s, QwirObjectId o, const char *k,
                  const uint8_t **d, size_t *n) {
    QwirValue v;
    if (qwir_snapshot_get_property(s, o, k, &v) != QWIR_OK ||
        v.kind != QWIR_VALUE_STRING) return 0;
    *d = (const uint8_t *)v.as.string.data; *n = v.as.string.size; return 1;
}

static int cl_int(const QwirSnapshot *s, QwirObjectId o, const char *k,
                  int64_t *out) {
    QwirValue v;
    if (qwir_snapshot_get_property(s, o, k, &v) != QWIR_OK ||
        v.kind != QWIR_VALUE_INT) return 0;
    *out = v.as.integer; return 1;
}

static int cl_eq(const uint8_t *d, size_t n, const char *s) {
    size_t m = strlen(s);
    return n == m && memcmp(d, s, m) == 0;
}

static QwsStatus cl_shape(const uint32_t *scalars, size_t count,
                          QwsGlyphLookup lookup, void *user, QwsShapeWork work,
                          QwsGlyph *glyphs, size_t *written) {
    if (lookup == qwtxt_m5_ttf_lookup && user) {
        const QwtxtM5TtfFont *face = (const QwtxtM5TtfFont *)user;
        return qws_shape_truetype_run(scalars, count, lookup, user, face->data,
                                      face->size, qwf_truetype_advance_1000,
                                      work, glyphs, written);
    }
    return qws_shape_run(scalars, count, lookup, user, work, glyphs, written);
}

QwirStatus qwtxt_m5_shape_ir(const QwirSnapshot *snapshot,
                             const QwtxtM5IrIds *ids,
                             QwtxtM5GlyphLookup lookup, void *user,
                             double font_size_pts,
                             QwtxtM5ShapedGlyph **out_glyphs, size_t *out_count) {
    ClRun *runs = NULL;
    QwtxtM5ShapedGlyph *result = NULL;
    size_t result_count = 0u, bi, ri;
    uint32_t i, total, rc = 0u, bc = 0u;
    QwirStatus status = QWIR_OK;
    if (out_glyphs != NULL) *out_glyphs = NULL;
    if (out_count != NULL) *out_count = 0u;
    if (snapshot == NULL || ids == NULL || lookup == NULL || out_glyphs == NULL ||
        out_count == NULL || !isfinite(font_size_pts) || font_size_pts <= 0.0 ||
        ids->block == QWIR_TYPE_ID_NONE || ids->run == QWIR_TYPE_ID_NONE)
        return QWIR_E_INVALID_ARGUMENT;
    total = qwir_snapshot_object_count(snapshot);
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) ++bc;
        else if (info.type == ids->run) ++rc;
    }
    runs = (ClRun *)calloc(rc == 0u ? 1u : rc, sizeof(*runs));
    if (runs == NULL) return QWIR_E_NOMEM;
    ri = 0u;
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) == QWIR_OK &&
            info.type == ids->run) {
            QwirValue ref;
            ClRun *r = &runs[ri++];
            r->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "block", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->block ||
                !cl_int(snapshot, info.id, "order", &r->order) || r->order < 0 ||
                !cl_str(snapshot, info.id, "text", &r->text, &r->size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
            r->block = ref.as.object;
        }
    }
    for (bi = 0u; bi < bc; ++bi) {
        ClBlock b;
        size_t total_bytes = 0u, run_count = 0u, pos;
        size_t *base = NULL;
        ClRun **ordered = NULL;
        uint8_t *text = NULL;
        uint32_t *scalars = NULL, *order = NULL, *words = NULL;
        size_t *boundaries = NULL, *scalar_at = NULL, *out_n = NULL;
        QwsGlyph *glyphs = NULL;
        QwsCluster *clusters = NULL;
        size_t rp, at;
        int64_t expected;
        QwirObjectId found_block = QWIR_OBJECT_ID_NONE;
        memset(&b, 0, sizeof(b));
        for (i = 0u; i < total; ++i) {
            QwirObjectInfo info;
            int64_t block_order;
            if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK ||
                info.type != ids->block) continue;
            if (!cl_int(snapshot, info.id, "order", &block_order) || block_order != (int64_t)bi) continue;
            b.id = info.id;
            if (!cl_str(snapshot, info.id, "kind", &b.kind, &b.kind_size) || block_order < 0) {
                status = QWIR_E_CORRUPT; goto done;
            }
            b.order = block_order; found_block = info.id; break;
        }
        if (found_block == QWIR_OBJECT_ID_NONE) { status = QWIR_E_CORRUPT; goto done; }
        if (!cl_eq(b.kind, b.kind_size, "paragraph") && !cl_eq(b.kind, b.kind_size, "heading") &&
            !cl_eq(b.kind, b.kind_size, "list") && !cl_eq(b.kind, b.kind_size, "quote") &&
            !cl_eq(b.kind, b.kind_size, "code")) {
            if (cl_eq(b.kind, b.kind_size, "page_break") || cl_eq(b.kind, b.kind_size, "hr") ||
                cl_eq(b.kind, b.kind_size, "caption") || cl_eq(b.kind, b.kind_size, "footnote"))
                continue;
            status = QWIR_E_UNSUPPORTED; goto done;
        }
        for (rp = 0u; rp < rc; ++rp)
            if (runs[rp].block == b.id) {
                if (runs[rp].size > SIZE_MAX - total_bytes) { status = QWIR_E_LIMIT; goto done; }
                total_bytes += runs[rp].size; ++run_count;
            }
        if (total_bytes == 0u) continue;
        text = (uint8_t *)malloc(total_bytes);
        base = (size_t *)calloc(run_count, sizeof(*base));
        ordered = (ClRun **)calloc(run_count, sizeof(*ordered));
        scalars = (uint32_t *)calloc(total_bytes, sizeof(*scalars));
        order = (uint32_t *)calloc(total_bytes, sizeof(*order));
        words = (uint32_t *)calloc(total_bytes * 2u, sizeof(*words));
        boundaries = (size_t *)calloc(total_bytes + 1u, sizeof(*boundaries));
        scalar_at = (size_t *)calloc(total_bytes, sizeof(*scalar_at));
        out_n = (size_t *)calloc(total_bytes, sizeof(*out_n));
        glyphs = (QwsGlyph *)calloc(total_bytes, sizeof(*glyphs));
        clusters = (QwsCluster *)calloc(total_bytes, sizeof(*clusters));
        result = (QwtxtM5ShapedGlyph *)realloc(result, (result_count + total_bytes) *
                                                         sizeof(*result));
        if (text == NULL || base == NULL || ordered == NULL || scalars == NULL ||
            order == NULL || words == NULL || boundaries == NULL || scalar_at == NULL ||
            out_n == NULL || glyphs == NULL || clusters == NULL || result == NULL) {
            status = QWIR_E_NOMEM;
            free(text); free(base); free(ordered); free(scalars); free(order); free(words);
            free(boundaries); free(scalar_at); free(out_n); free(glyphs); free(clusters);
            goto done;
        }
        at = 0u;
        for (expected = 0; expected < (int64_t)run_count; ++expected) {
            ClRun *found = NULL;
            for (rp = 0u; rp < rc; ++rp)
                if (runs[rp].block == b.id && runs[rp].order == expected) { found = &runs[rp]; break; }
            if (found == NULL) {
                status = QWIR_E_CORRUPT;
                free(text); free(base); free(ordered); free(scalars); free(order); free(words);
                free(boundaries); free(scalar_at); free(out_n); free(glyphs); free(clusters);
                goto done;
            }
            ordered[expected] = found;
            base[expected] = at;
            if (found->size != 0u) memcpy(text + at, found->text, found->size);
            at += found->size;
        }
        pos = 0u;
        while (pos < total_bytes) {
            size_t wend, w, n = 0u, first, k;
            QwsGlyphLookup qlookup = NULL;
            QwsShapeWork work;
            size_t got = 0u;
            QwsStatus shaped;
            while (pos < total_bytes &&
                   (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n' || text[pos] == '\r'))
                ++pos;
            if (pos == total_bytes) break;
            wend = pos;
            while (wend < total_bytes && text[wend] != ' ' && text[wend] != '\t' &&
                   text[wend] != '\n' && text[wend] != '\r') ++wend;
            w = pos;
            while (w < wend) {
                uint32_t cp; size_t extra, q;
                if (text[w] < 0x80u) { cp = text[w]; extra = 0u; }
                else if ((text[w] & 0xE0u) == 0xC0u && w + 1u < wend) { cp = text[w] & 0x1Fu; extra = 1u; }
                else if ((text[w] & 0xF0u) == 0xE0u && w + 2u < wend) { cp = text[w] & 0x0Fu; extra = 2u; }
                else if ((text[w] & 0xF8u) == 0xF0u && w + 3u < wend) { cp = text[w] & 0x07u; extra = 3u; }
                else { status = QWIR_E_CORRUPT; goto word_done; }
                for (q = 1u; q <= extra; ++q) {
                    if ((text[w + q] & 0xC0u) != 0x80u) { status = QWIR_E_CORRUPT; goto word_done; }
                    cp = (cp << 6) | (text[w + q] & 0x3Fu);
                }
                scalars[n] = cp; scalar_at[n] = w; ++n; w += extra + 1u;
            }
            work.boundaries = boundaries;
            work.clusters = clusters;
            work.order = order;
            work.words = words;
            memcpy(&qlookup, &lookup, sizeof(qlookup));
            shaped = cl_shape(scalars, n, qlookup, user, work, glyphs, &got);
            if (shaped != QWS_OK || got > n) { status = QWIR_E_CORRUPT; goto word_done; }
            for (k = 0u; k < got; ++k) {
                const QwsGlyph *g = &glyphs[k];
                size_t global, end = wend, owner = run_count;
                uint64_t run_order = 0u;
                QwtxtM5ShapedGlyph *dest;
                if (g->source_count == 0u || g->source_first >= n ||
                    g->source_count > n - g->source_first) { status = QWIR_E_CORRUPT; goto word_done; }
                first = g->source_first;
                global = scalar_at[first];
                if (first + g->source_count < n) end = scalar_at[first + g->source_count];
                for (rp = 0u; rp < run_count; ++rp) {
                    if (global >= base[rp] && global < base[rp] + ordered[rp]->size) {
                        owner = rp; break;
                    }
                }
                if (owner == run_count) { status = QWIR_E_CORRUPT; goto word_done; }
                run_order = (uint64_t)ordered[owner]->order;
                dest = &result[result_count++];
                memset(dest, 0, sizeof(*dest));
                dest->block = b.id; dest->run = ordered[owner]->id;
                dest->block_order = (uint64_t)b.order; dest->run_order = run_order;
                dest->source_offset = (uint64_t)global;
                dest->source_length = (uint64_t)(end - global);
                dest->source_first = g->source_first; dest->source_count = g->source_count;
                dest->gid = g->gid; dest->advance_1000 = g->advance;
                dest->rtl = g->rtl;
                dest->advance_pts = ((double)g->advance / 1000.0) * font_size_pts;
            }
            pos = wend;
        }
        status = QWIR_OK;
word_done:
        free(text); free(base); free(ordered); free(scalars); free(order); free(words);
        free(boundaries); free(scalar_at); free(out_n); free(glyphs); free(clusters);
        if (status != QWIR_OK) goto done;
    }
    *out_glyphs = result; *out_count = result_count; result = NULL;
done:
    free(runs); free(result);
    return status;
}

double qwtxt_m5_shaped_advance(void *userdata, const uint8_t *utf8, size_t size,
                               double font_size_pts) {
    const QwtxtM5ShapedMeasure *measure = (const QwtxtM5ShapedMeasure *)userdata;
    uint32_t *scalars = NULL, *order = NULL, *words = NULL;
    size_t *boundaries = NULL, got = 0u, i, n = 0u;
    QwsCluster *clusters = NULL;
    QwsGlyph *glyphs = NULL;
    QwsShapeWork work;
    QwsGlyphLookup lookup = NULL;
    QwsStatus shaped;
    double total = 0.0;
    if (measure == NULL || measure->lookup == NULL || (utf8 == NULL && size != 0u) ||
        !isfinite(font_size_pts) || font_size_pts <= 0.0) return -1.0;
    if (size == 0u) return 0.0;
    scalars = (uint32_t *)calloc(size, sizeof(*scalars));
    order = (uint32_t *)calloc(size, sizeof(*order));
    words = (uint32_t *)calloc(size * 2u, sizeof(*words));
    boundaries = (size_t *)calloc(size + 1u, sizeof(*boundaries));
    clusters = (QwsCluster *)calloc(size, sizeof(*clusters));
    glyphs = (QwsGlyph *)calloc(size, sizeof(*glyphs));
    if (scalars == NULL || order == NULL || words == NULL || boundaries == NULL ||
        clusters == NULL || glyphs == NULL) goto failed;
    i = 0u;
    while (i < size) {
        uint32_t cp; size_t extra, q;
        uint8_t first = utf8[i];
        if (first < 0x80u) { cp = first; extra = 0u; }
        else if ((first & 0xE0u) == 0xC0u && i + 1u < size && first >= 0xC2u) { cp = first & 0x1Fu; extra = 1u; }
        else if ((first & 0xF0u) == 0xE0u && i + 2u < size) { cp = first & 0x0Fu; extra = 2u; }
        else if ((first & 0xF8u) == 0xF0u && i + 3u < size && first <= 0xF4u) { cp = first & 0x07u; extra = 3u; }
        else goto failed;
        for (q = 1u; q <= extra; ++q) {
            uint8_t next = utf8[i + q];
            if ((next & 0xC0u) != 0x80u) goto failed;
            if (q == 1u && ((first == 0xE0u && next < 0xA0u) ||
                (first == 0xEDu && next >= 0xA0u) || (first == 0xF0u && next < 0x90u) ||
                (first == 0xF4u && next >= 0x90u))) goto failed;
            cp = (cp << 6) | (next & 0x3Fu);
        }
        if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) goto failed;
        scalars[n++] = cp;
        i += extra + 1u;
    }
    work.boundaries = boundaries; work.clusters = clusters;
    work.order = order; work.words = words;
    memcpy(&lookup, &measure->lookup, sizeof(lookup));
    shaped = cl_shape(scalars, n, lookup, measure->user, work, glyphs, &got);
    if (shaped != QWS_OK || got > n) goto failed;
    for (i = 0u; i < got; ++i) total += (double)glyphs[i].advance / 1000.0 * font_size_pts;
    free(scalars); free(order); free(words); free(boundaries); free(clusters); free(glyphs);
    return isfinite(total) ? total : -1.0;
failed:
    free(scalars); free(order); free(words); free(boundaries); free(clusters); free(glyphs);
    return -1.0;
}

uint32_t qwtxt_m5_ttf_lookup(void *userdata, uint32_t scalar,
                             uint16_t *advance_1000) {
    const QwtxtM5TtfFont *font = (const QwtxtM5TtfFont *)userdata;
    uint32_t gid, advance;
    if (advance_1000 != NULL) *advance_1000 = 0u;
    if (font == NULL || font->data == NULL || font->size == 0u ||
        scalar == 0u || advance_1000 == NULL) return 0u;
    gid = qwf_truetype_gid_for_code(font->data, font->size, scalar);
    if (gid == 0u) return 0u;
    advance = qwf_truetype_advance_1000(font->data, font->size, gid);
    *advance_1000 = advance > 65535u ? 65535u : (uint16_t)advance;
    return gid;
}
