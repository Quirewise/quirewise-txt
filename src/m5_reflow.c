/* M5-B measured TXT QWIR reflow using the standalone Layout library. */
#include "quirewise/txt/m5_text_ir.h"

#include "quirewise/layout/layout.h"
#include "quirewise/unicode/unicode.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TXT_REFLOW_INVALID ((size_t)-1)

typedef struct RfRun {
    QwirObjectId block, id;
    const uint8_t *text;
    size_t size;
    int64_t order;
} RfRun;

typedef struct RfBlock {
    QwirObjectId id;
    const uint8_t *kind, *marker;
    size_t kind_size, marker_size;
    int64_t order;
} RfBlock;

typedef struct RfItem {
    QwlWrapItem layout;
    size_t start, length;
    QwirObjectId first_run;
} RfItem;

static int rf_str(const QwirSnapshot *s, QwirObjectId o, const char *k,
                  const uint8_t **d, size_t *n) {
    QwirValue v;
    if (qwir_snapshot_get_property(s, o, k, &v) != QWIR_OK ||
        v.kind != QWIR_VALUE_STRING) return 0;
    *d = (const uint8_t *)v.as.string.data; *n = v.as.string.size; return 1;
}

static int rf_int(const QwirSnapshot *s, QwirObjectId o, const char *k, int64_t *out) {
    QwirValue v;
    if (qwir_snapshot_get_property(s, o, k, &v) != QWIR_OK ||
        v.kind != QWIR_VALUE_INT) return 0;
    *out = v.as.integer; return 1;
}

static int rf_eq(const uint8_t *d, size_t n, const char *text) {
    size_t m = strlen(text);
    return n == m && memcmp(d, text, m) == 0;
}

/* Keep the ASCII path allocation-free here. For other blocks, intersect
 * scalar line opportunities and grapheme boundaries, then map to bytes. */
static QwirStatus rf_soft_breaks(const uint8_t *text, size_t size, uint8_t **out) {
    uint32_t *scalars;
    size_t *line, *cluster, count, nline, ncluster, i, l = 0, g = 0, offset = 0;
    uint8_t *allowed;
    *out = NULL;
    for (i = 0; i < size && text[i] < 0x80; ++i) {}
    if (i == size) return QWIR_OK;
    if (size > SIZE_MAX / sizeof(*scalars)) return QWIR_E_LIMIT;
    scalars = malloc(size * sizeof(*scalars));
    if (!scalars) return QWIR_E_NOMEM;
    if (!qwu_utf8_to_utf32(text, size, scalars, size, &count)) {
        free(scalars);
        return QWIR_E_CORRUPT;
    }
    if (count >= SIZE_MAX / sizeof(*cluster)) {
        free(scalars);
        return QWIR_E_LIMIT;
    }
    line = malloc(count * sizeof(*line));
    cluster = malloc((count + 1u) * sizeof(*cluster));
    allowed = calloc(size, 1);
    if (!line || !cluster || !allowed) {
        free(line); free(cluster); free(allowed); free(scalars);
        return QWIR_E_NOMEM;
    }
    nline = qwu_line_break_offsets(scalars, count, line, count);
    ncluster = qwu_grapheme_boundaries(scalars, count, cluster, count + 1u);
    for (i = 0; i < size; ++i) {
        if ((text[i] & 0xc0u) == 0x80u) continue;
        while (l < nline && line[l] < offset) ++l;
        while (g < ncluster && cluster[g] < offset) ++g;
        if (l < nline && g < ncluster && line[l] == offset && cluster[g] == offset)
            allowed[i] = 1;
        ++offset;
    }
    free(line); free(cluster); free(scalars);
    *out = allowed;
    return QWIR_OK;
}

static int rf_grow_items(RfItem **items, size_t *cap, size_t need) {
    size_t next;
    RfItem *p;
    if (need <= *cap) return 1;
    next = *cap == 0u ? 32u : *cap;
    while (next < need) {
        if (next > SIZE_MAX / 2u) return 0;
        next *= 2u;
    }
    if (next > SIZE_MAX / sizeof(*p)) return 0;
    p = (RfItem *)realloc(*items, next * sizeof(*p));
    if (p == NULL) return 0;
    *items = p; *cap = next; return 1;
}

void qwtxt_m5_layout_free(QwtxtM5Layout *layout) {
    if (layout == NULL) return;
    free(layout->lines);
    memset(layout, 0, sizeof(*layout));
}

QwirStatus qwtxt_m5_reflow_ir(const QwirSnapshot *snapshot,
                              const QwtxtM5IrIds *ids,
                              const QwtxtM5ReflowOptions *o,
                              QwtxtM5Layout *out) {
    RfBlock *blocks = NULL;
    RfRun *runs = NULL;
    QwtxtM5Line *lines = NULL;
    QwlPageSlice *slices = NULL;
    uint8_t *used = NULL;
    uint8_t *soft = NULL;
    uint32_t i, total, bc = 0u, rc = 0u;
    size_t bi, ri, line_count = 0u, page_count;
    int pending_break = 0;
    QwirStatus status = QWIR_OK;
    double column_width, column_height;
    if (out == NULL) return QWIR_E_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (snapshot == NULL || ids == NULL || o == NULL ||
        o->struct_size < (uint32_t)sizeof(*o) || o->abi_version != QWTXT_M5_IR_ABI_VERSION ||
        o->measure.advance == NULL || !isfinite(o->width_pts) || !isfinite(o->height_pts) ||
        !isfinite(o->margin_pts) || !isfinite(o->leading_pts) || !isfinite(o->space_width_pts) ||
        !isfinite(o->font_size_pts) || o->margin_pts < 0.0 || o->leading_pts <= 0.0 ||
        o->space_width_pts < 0.0 || o->font_size_pts <= 0.0 ||
        o->width_pts <= 2.0 * o->margin_pts || o->height_pts <= 2.0 * o->margin_pts)
        return QWIR_E_INVALID_ARGUMENT;
    column_width = o->width_pts - 2.0 * o->margin_pts;
    column_height = o->height_pts - 2.0 * o->margin_pts;
    total = qwir_snapshot_object_count(snapshot);
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) ++bc;
        else if (info.type == ids->run) ++rc;
    }
    blocks = (RfBlock *)calloc(bc == 0u ? 1u : bc, sizeof(*blocks));
    runs = (RfRun *)calloc(rc == 0u ? 1u : rc, sizeof(*runs));
    used = (uint8_t *)calloc(bc == 0u ? 1u : bc, 1u);
    if (blocks == NULL || runs == NULL || used == NULL) { status = QWIR_E_NOMEM; goto done; }
    bi = 0u; ri = 0u;
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) {
            RfBlock *b = &blocks[bi++];
            b->id = info.id;
            if (!rf_int(snapshot, info.id, "order", &b->order) || b->order < 0 ||
                !rf_str(snapshot, info.id, "kind", &b->kind, &b->kind_size) ||
                !rf_str(snapshot, info.id, "marker", &b->marker, &b->marker_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
        } else if (info.type == ids->run) {
            RfRun *r = &runs[ri++];
            QwirValue ref;
            r->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "block", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->block ||
                !rf_int(snapshot, info.id, "order", &r->order) || r->order < 0 ||
                !rf_str(snapshot, info.id, "text", &r->text, &r->size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
            r->block = ref.as.object;
        }
    }
    for (bi = 0u; bi < bc; ++bi) {
        RfBlock *b = NULL;
        RfItem *items = NULL;
        size_t item_count = 0u, cap = 0u, pos;
        size_t total_bytes = 0u, rcount = 0u;
        double indent = 0.0;
        QwirObjectId first_run = QWIR_OBJECT_ID_NONE;
        uint8_t *text = NULL;
        QwlLineBox *boxes = NULL;
        size_t nboxes, k;
    int is_list, is_break_block;
        double marker_width = 0.0;
        size_t rp;
        for (rp = 0u; rp < bc; ++rp)
            if (!used[rp] && blocks[rp].order == (int64_t)bi) { b = &blocks[rp]; used[rp] = 1u; break; }
        if (b == NULL) { status = QWIR_E_CORRUPT; goto done; }
        is_list = rf_eq(b->kind, b->kind_size, "list");
        is_break_block = !is_list && !rf_eq(b->kind, b->kind_size, "paragraph") &&
            !rf_eq(b->kind, b->kind_size, "heading") && !rf_eq(b->kind, b->kind_size, "quote") &&
            !rf_eq(b->kind, b->kind_size, "code");
        if (is_break_block) {
            if (!rf_eq(b->kind, b->kind_size, "page_break") && !rf_eq(b->kind, b->kind_size, "hr") &&
                !rf_eq(b->kind, b->kind_size, "caption") && !rf_eq(b->kind, b->kind_size, "footnote")) {
                status = QWIR_E_UNSUPPORTED; goto done;
            }
            if (rf_eq(b->kind, b->kind_size, "page_break")) pending_break = 1;
            continue;
        }
        for (rp = 0u; rp < rc; ++rp) {
            if (runs[rp].block != b->id) continue;
            if (first_run == QWIR_OBJECT_ID_NONE) first_run = runs[rp].id;
            if (runs[rp].size > SIZE_MAX - total_bytes) { status = QWIR_E_LIMIT; goto done; }
            total_bytes += runs[rp].size;
            ++rcount;
        }
        text = (uint8_t *)malloc(total_bytes == 0u ? 1u : total_bytes);
        if (text == NULL) { status = QWIR_E_NOMEM; goto done; }
        {
            size_t at = 0u;
            int64_t expected = 0;
            size_t got = 0u;
            while (got < rcount) {
                RfRun *found = NULL;
                for (rp = 0u; rp < rc; ++rp)
                    if (runs[rp].block == b->id && runs[rp].order == expected) { found = &runs[rp]; break; }
                if (found == NULL) { free(text); status = QWIR_E_CORRUPT; goto done; }
                if (found->size != 0u) memcpy(text + at, found->text, found->size);
                at += found->size; ++got; ++expected;
            }
        }
        if (is_list) {
            uint8_t *mb;
            size_t mn = b->marker_size == 0u ? 1u : b->marker_size;
            mb = (uint8_t *)malloc(mn + 1u);
            if (mb == NULL) { free(text); status = QWIR_E_NOMEM; goto done; }
            if (b->marker_size != 0u) memcpy(mb, b->marker, b->marker_size);
            else mb[0] = '-';
            mb[mn] = ' ';
            marker_width = o->measure.advance(o->measure.userdata, mb, mn + 1u, o->font_size_pts);
            free(mb);
            if (!isfinite(marker_width) || marker_width < 0.0 || marker_width >= column_width) {
                free(text); status = QWIR_E_CORRUPT; goto done;
            }
            indent = marker_width;
        }
        status = rf_soft_breaks(text, total_bytes, &soft);
        if (status != QWIR_OK) { free(text); goto done; }
        pos = 0u;
        while (pos < total_bytes) {
            size_t start = pos, len;
            int kind;
            double width = 0.0;
            QwirObjectId owner = QWIR_OBJECT_ID_NONE;
            if (text[pos] == '\n') { kind = QWL_WRAP_HARD_BREAK; len = 1u; ++pos; }
            else if (text[pos] == ' ' || text[pos] == '\t') {
                kind = QWL_WRAP_SPACE;
                while (pos < total_bytes && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
                len = pos - start;
            } else {
                kind = start && soft && soft[start] && text[start - 1u] != ' ' &&
                       text[start - 1u] != '\t' && text[start - 1u] != '\n'
                       ? QWL_WRAP_CONTINUATION : QWL_WRAP_WORD;
                do { ++pos; }
                while (pos < total_bytes && text[pos] != '\n' && text[pos] != ' ' &&
                       text[pos] != '\t' && (!soft || !soft[pos]));
                len = pos - start;
                width = o->measure.advance(o->measure.userdata, text + start, len, o->font_size_pts);
                if (!isfinite(width) || width < 0.0) { free(items); free(text); status = QWIR_E_CORRUPT; goto done; }
            }
            {
                size_t at = 0u, rq;
                int64_t expected = 0;
                for (rq = 0u; rq < rcount; ++rq) {
                    RfRun *found = NULL;
                    for (rp = 0u; rp < rc; ++rp) {
                        if (runs[rp].block == b->id && runs[rp].order == expected) { found = &runs[rp]; break; }
                    }
                    if (found == NULL) { free(items); free(text); status = QWIR_E_CORRUPT; goto done; }
                    if (start < at + found->size || (found->size != 0u && start == at)) {
                        owner = found->id; break;
                    }
                    at += found->size; ++expected;
                }
            }
            if (!rf_grow_items(&items, &cap, item_count + 1u)) {
                free(items); free(text); status = QWIR_E_NOMEM; goto done;
            }
            items[item_count].layout.width = width;
            items[item_count].layout.kind = kind;
            items[item_count].start = start;
            items[item_count].length = len;
            items[item_count].first_run = owner;
            ++item_count;
        }
        free(soft); soft = NULL;
        if (item_count != 0u) {
            QwlWrapItem *layout_items = (QwlWrapItem *)malloc(item_count * sizeof(*layout_items));
            if (layout_items == NULL) { free(text); free(items); status = QWIR_E_NOMEM; goto done; }
            for (k = 0u; k < item_count; ++k) layout_items[k] = items[k].layout;
            nboxes = qwl_wrap_measured_lines(layout_items, item_count, 0.0,
                column_width - indent, o->space_width_pts, NULL, 0u);
            if (nboxes == TXT_REFLOW_INVALID) {
                free(layout_items); free(text); free(items); status = QWIR_E_CORRUPT; goto done;
            }
            boxes = (QwlLineBox *)calloc(nboxes == 0u ? 1u : nboxes, sizeof(*boxes));
            if (boxes == NULL) {
                free(layout_items); free(text); free(items); status = QWIR_E_NOMEM; goto done;
            }
            if (qwl_wrap_measured_lines(layout_items, item_count, 0.0,
                    column_width - indent, o->space_width_pts, boxes, nboxes) != nboxes) {
                free(layout_items); free(boxes); free(text); free(items);
                status = QWIR_E_CORRUPT; goto done;
            }
            free(layout_items);
            {
                QwtxtM5Line *grown = (QwtxtM5Line *)realloc(lines,
                    (line_count + nboxes) * sizeof(*grown));
                if (grown == NULL) { free(boxes); free(text); free(items); status = QWIR_E_NOMEM; goto done; }
                lines = grown;
            }
            for (k = 0u; k < nboxes; ++k) {
                const QwlLineBox *box = &boxes[k];
                QwtxtM5Line *ln = &lines[line_count + k];
                const RfItem *first, *last;
                size_t start, end;
                memset(ln, 0, sizeof(*ln));
                ln->block = b->id; ln->block_order = (uint64_t)bi;
                ln->item_first = (uint64_t)box->first_item;
                ln->item_count = (uint64_t)box->item_count;
                ln->first_run = first_run;
                start = end = 0u;
                if (box->item_count != 0u) {
                    first = &items[box->first_item];
                    last = &items[box->first_item + box->item_count - 1u];
                    ln->first_run = first->first_run != QWIR_OBJECT_ID_NONE ? first->first_run : first_run;
                    start = first->start;
                    end = last->start + last->length;
                    if (last->layout.kind == QWL_WRAP_HARD_BREAK && last->length == 1u &&
                        text[last->start] == '\n') end = last->start;
                }
                ln->source_offset = (uint64_t)start;
                ln->source_length = (uint64_t)(end >= start ? end - start : 0u);
                ln->x = o->margin_pts + indent;
                ln->width = box->width;
                ln->leading = o->leading_pts;
                ln->end_flags = box->end == QWL_LINE_END_SOFT ? QWTXT_M5_LINE_END_SOFT :
                                box->end == QWL_LINE_END_HARD ? QWTXT_M5_LINE_END_HARD :
                                QWTXT_M5_LINE_END_INPUT;
                if (is_list && k == 0u) {
                    ln->end_flags |= QWTXT_M5_LINE_MARKER;
                    ln->marker_x = o->margin_pts;
                    ln->marker_width = marker_width;
                }
            }
            if (pending_break && nboxes != 0u) {
                lines[line_count].end_flags |= QWTXT_M5_LINE_PAGE_BREAK_BEFORE;
                pending_break = 0;
            }
            line_count += nboxes;
            free(boxes);
        }
        free(text); free(items);
    }
    if (line_count != 0u) {
        size_t segment = 0u;
        page_count = 0u;
        while (segment < line_count) {
            size_t segment_count = 1u, pages, page;
            while (segment + segment_count < line_count &&
                   (lines[segment + segment_count].end_flags & QWTXT_M5_LINE_PAGE_BREAK_BEFORE) == 0u)
                ++segment_count;
            pages = qwl_paginate_lines(segment_count, column_height, o->leading_pts, NULL, 0u);
            if (pages == TXT_REFLOW_INVALID) { status = QWIR_E_CORRUPT; goto done; }
            free(slices);
            slices = (QwlPageSlice *)calloc(pages, sizeof(*slices));
            if (slices == NULL) { status = QWIR_E_NOMEM; goto done; }
            if (qwl_paginate_lines(segment_count, column_height, o->leading_pts, slices, pages) != pages) {
                status = QWIR_E_CORRUPT; goto done;
            }
            for (page = 0u; page < pages; ++page) {
                size_t q;
                for (q = 0u; q < slices[page].line_count; ++q) {
                    QwtxtM5Line *ln = &lines[segment + slices[page].first_line + q];
                    ln->page_index = (uint32_t)(page_count + page);
                    ln->line_in_page = (uint32_t)q;
                    ln->y = o->margin_pts + (double)q * o->leading_pts;
                }
            }
            page_count += pages;
            segment += segment_count;
        }
    } else page_count = 0u;
    out->lines = lines; out->line_count = line_count; out->page_count = page_count;
    lines = NULL;

done:
    free(soft);
    free(lines); free(slices); free(blocks); free(runs); free(used);
    return status;
}
