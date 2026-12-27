/* Optional M5-B Flow -> QWIR adapter; keeps structured blocks and inline runs. */
#include "quirewise/txt/m5_text_ir.h"

#include "quirewise/core/core.h"
#include "quirewise/txt/txt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const QwirPropertyDecl txt_document_props[] = {
    {"encoding", (QwirTypeId)QWIR_TYPE_STRING, QWIR_PROPERTY_REQUIRED},
    {"replacements", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
    {"source_bytes", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
};
static const QwirPropertyDecl txt_block_props[] = {
    {"document", QWIR_TYPE_ID_NONE, QWIR_PROPERTY_REQUIRED},
    {"order", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
    {"kind", (QwirTypeId)QWIR_TYPE_STRING, QWIR_PROPERTY_REQUIRED},
    {"level", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
    {"ordered", (QwirTypeId)QWIR_TYPE_BOOL, QWIR_PROPERTY_REQUIRED},
    {"ordinal", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
    {"marker", (QwirTypeId)QWIR_TYPE_STRING, QWIR_PROPERTY_REQUIRED},
    {"language", (QwirTypeId)QWIR_TYPE_STRING, QWIR_PROPERTY_REQUIRED},
};
static const QwirPropertyDecl txt_run_props[] = {
    {"block", QWIR_TYPE_ID_NONE, QWIR_PROPERTY_REQUIRED},
    {"order", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
    {"text", (QwirTypeId)QWIR_TYPE_STRING, QWIR_PROPERTY_REQUIRED},
    {"flags", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED},
    {"href", (QwirTypeId)QWIR_TYPE_STRING, QWIR_PROPERTY_REQUIRED},
};

static QwirStatus txt_define(QwirContext *context, const char *name,
                             const QwirPropertyDecl *props, uint32_t count,
                             QwirTypeId *out) {
    QwirTypeDecl decl;
    memset(&decl, 0, sizeof(decl));
    decl.struct_size = (uint32_t)sizeof(decl);
    decl.abi_version = QWIR_ABI_VERSION;
    decl.namespace_name = QWIR_TXT_DIALECT_NAMESPACE;
    decl.name = name;
    decl.version = QWIR_TXT_DIALECT_VERSION;
    decl.kind = QWIR_TYPE_KIND_OBJECT;
    decl.properties = props;
    decl.property_count = count;
    return qwir_context_define_type(context, &decl, out);
}

QwirStatus qwtxt_m5_ir_register_dialect(QwirContext *context,
                                        QwtxtM5IrIds *out_ids) {
    QwtxtM5IrIds ids = QWTXT_M5_IR_IDS_INIT;
    QwirPropertyDecl props[8];
    QwirStatus status;
    if (out_ids == NULL) return QWIR_E_INVALID_ARGUMENT;
    memset(out_ids, 0, sizeof(*out_ids));
    if (context == NULL) return QWIR_E_INVALID_ARGUMENT;
    status = txt_define(context, "Document", txt_document_props,
                        (uint32_t)(sizeof(txt_document_props) / sizeof(txt_document_props[0])),
                        &ids.document);
    if (status != QWIR_OK) goto failed;
    memcpy(props, txt_block_props, sizeof(txt_block_props));
    props[0].type = ids.document;
    status = txt_define(context, "Block", props,
                        (uint32_t)(sizeof(txt_block_props) / sizeof(txt_block_props[0])),
                        &ids.block);
    if (status != QWIR_OK) goto failed;
    memcpy(props, txt_run_props, sizeof(txt_run_props));
    props[0].type = ids.block;
    status = txt_define(context, "Run", props,
                        (uint32_t)(sizeof(txt_run_props) / sizeof(txt_run_props[0])),
                        &ids.run);
    if (status != QWIR_OK) goto failed;
    *out_ids = ids;
    return QWIR_OK;
failed:
    memset(out_ids, 0, sizeof(*out_ids));
    return status;
}

static QwirStatus txt_set(QwirTransaction *txn, QwirObjectId object,
                          const char *key, QwirValue value) {
    return qwir_txn_set_property(txn, object, key, &value);
}

static QwirStatus txt_string(QwirTransaction *txn, QwirObjectId object,
                             const char *key, const char *text) {
    size_t size = text == NULL ? 0u : strlen(text);
    return txt_set(txn, object, key, qwir_value_string(text == NULL ? "" : text, size));
}

static const char *txt_block_kind(QwBlockKind kind) {
    switch (kind) {
        case QW_BLOCK_PARAGRAPH: return "paragraph";
        case QW_BLOCK_HEADING: return "heading";
        case QW_BLOCK_LIST: return "list";
        case QW_BLOCK_CAPTION: return "caption";
        case QW_BLOCK_QUOTE: return "quote";
        case QW_BLOCK_CODE: return "code";
        case QW_BLOCK_FOOTNOTE: return "footnote";
        case QW_BLOCK_HR: return "hr";
        case QW_BLOCK_PAGE_BREAK: return "page_break";
        default: return NULL;
    }
}

static QwirStatus txt_project(QwirContext *context, const QwtxtM5IrIds *ids,
                              const QwFlowView *flow, const char *encoding,
                              uint64_t replacements, uint64_t source_bytes,
                              QwirSnapshot **out_snapshot);

QwirStatus qwtxt_m5_ir_from_document(QwirContext *context, const QwtxtM5IrIds *ids,
                                     const QwDocument *document, QwirSnapshot **out_snapshot) {
    const QwSourceInfo *source;
    const QwFlowView *flow;
    if (out_snapshot) *out_snapshot = NULL;
    if (!out_snapshot || !document || !context || !ids || !ids->document ||
        !ids->block || !ids->run) return QWIR_E_INVALID_ARGUMENT;
    flow = qw_document_flow(document);
    source = qw_document_source(document);
    if (!flow || !source) return QWIR_E_UNSUPPORTED;
    return txt_project(context, ids, flow, "UTF-8", 0, source->size, out_snapshot);
}

QwirStatus qwtxt_m5_ir_import(QwirContext *context, const QwtxtM5IrIds *ids,
                              const uint8_t *utf8, size_t size,
                              QwtxtM5Flavor flavor, const char *encoding,
                              uint64_t replacements, uint64_t source_bytes,
                              QwReport *report, QwirSnapshot **out_snapshot) {
    QwError error;
    QwReadOptions options;
    QwSource source;
    QwDocument *document = NULL;
    QwFlowView empty_flow;
    QwReport *owned_report = NULL;
    const QwFlowView *flow;
    QwirStatus status;
    QwStatus read_status;
    int opened = 0;
    if (out_snapshot != NULL) *out_snapshot = NULL;
    if (out_snapshot == NULL || context == NULL || ids == NULL ||
        ids->document == QWIR_TYPE_ID_NONE || ids->block == QWIR_TYPE_ID_NONE ||
        ids->run == QWIR_TYPE_ID_NONE || encoding == NULL ||
        (utf8 == NULL && size != 0u) ||
        (flavor != QWTXT_M5_FLAVOR_PLAIN && flavor != QWTXT_M5_FLAVOR_MARKDOWN))
        return QWIR_E_INVALID_ARGUMENT;
    qw_error_clear(&error);
    if (quirewise_txt_register_all(&error) != QW_STATUS_OK) return QWIR_E_INVALID_ARGUMENT;
    if (report == NULL) {
        owned_report = qw_report_create();
        if (owned_report == NULL) return QWIR_E_NOMEM;
        report = owned_report;
    }
    qw_read_options_init(&options);
    options.format_hint = flavor == QWTXT_M5_FLAVOR_MARKDOWN ? "md" : "txt";
    options.repair_level = QW_REPAIR_NONE;
    memset(&empty_flow, 0, sizeof(empty_flow));
    if (size == 0u) {
        flow = &empty_flow;
    } else {
        if (qw_source_memory(utf8, size, &source) != QW_STATUS_OK) {
            status = QWIR_E_NOMEM; goto done;
        }
        opened = 1;
        read_status = qw_read(&source, &options, &document, report);
        if (read_status != QW_STATUS_OK || document == NULL) {
            status = read_status == QW_STATUS_ERR_OUT_OF_MEMORY ? QWIR_E_NOMEM : QWIR_E_CORRUPT;
            goto done;
        }
        flow = qw_document_flow(document);
        if (flow == NULL) { status = QWIR_E_CORRUPT; goto done; }
    }
    status = txt_project(context, ids, flow, encoding, replacements, source_bytes, out_snapshot);
done:
    if (opened) qw_source_close(&source);
    qw_document_free(document);
    if (owned_report != NULL) qw_report_destroy(owned_report);
    return status;
}

static QwirStatus txt_project(QwirContext *context, const QwtxtM5IrIds *ids,
                              const QwFlowView *flow, const char *encoding,
                              uint64_t replacements, uint64_t source_bytes,
                              QwirSnapshot **out_snapshot) {
    QwirTransaction *txn = NULL;
    QwirSnapshot *base = NULL;
    QwirObjectId document_object = QWIR_OBJECT_ID_NONE;
    size_t section_index, block_index;
    uint64_t block_order = 0u, run_order = 0u;
    QwirStatus status;
    if (source_bytes > INT64_MAX || replacements > INT64_MAX) return QWIR_E_OVERFLOW;
    status = qwir_snapshot_create(context, &base);
    if (status != QWIR_OK) goto done;
    status = qwir_txn_begin(context, base, &txn);
    if (status != QWIR_OK) goto done;
    status = qwir_txn_add_object(txn, ids->document, "txt", "document-1", &document_object);
    if (status != QWIR_OK) goto done;
    status = txt_string(txn, document_object, "encoding", encoding);
    if (status == QWIR_OK) status = txt_set(txn, document_object, "replacements", qwir_value_int((int64_t)replacements));
    if (status == QWIR_OK) status = txt_set(txn, document_object, "source_bytes", qwir_value_int((int64_t)source_bytes));
    if (status != QWIR_OK) goto done;
    for (section_index = 0u; section_index < flow->section_count; ++section_index) {
        const QwSection *section = &flow->sections[section_index];
        for (block_index = 0u; block_index < section->block_count; ++block_index) {
            const QwBlock *block = &section->blocks[block_index];
            const char *kind = txt_block_kind(block->kind);
            QwirObjectId block_object;
            char symbol[48];
            size_t run_index;
            if (kind == NULL) { status = QWIR_E_UNSUPPORTED; goto done; }
            snprintf(symbol, sizeof(symbol), "block-%llu", (unsigned long long)(block_order + 1u));
            status = qwir_txn_add_object(txn, ids->block, "txt", symbol, &block_object);
            if (status == QWIR_OK) status = txt_set(txn, block_object, "document", qwir_value_object_ref(ids->document, document_object));
            if (status == QWIR_OK) status = txt_set(txn, block_object, "order", qwir_value_int((int64_t)block_order));
            if (status == QWIR_OK) status = txt_string(txn, block_object, "kind", kind);
            if (status == QWIR_OK) status = txt_set(txn, block_object, "level", qwir_value_int(
                block->kind == QW_BLOCK_HEADING ? (int64_t)block->heading_level :
                block->kind == QW_BLOCK_LIST ? (int64_t)block->list.level : 0));
            if (status == QWIR_OK) status = txt_set(txn, block_object, "ordered", qwir_value_bool(block->kind == QW_BLOCK_LIST && block->list.kind == QW_LIST_ORDERED));
            if (status == QWIR_OK) status = txt_set(txn, block_object, "ordinal", qwir_value_int(block->kind == QW_BLOCK_LIST ? (int64_t)block->list.ordinal : 0));
            if (status == QWIR_OK) status = txt_string(txn, block_object, "marker", block->kind == QW_BLOCK_LIST ? block->list.marker : "");
            if (status == QWIR_OK) status = txt_string(txn, block_object, "language", block->kind == QW_BLOCK_CODE ? block->language : "");
            if (status != QWIR_OK) goto done;
            for (run_index = 0u; run_index < block->run_count; ++run_index) {
                const QwRun *run = &block->runs[run_index];
                QwirObjectId run_object;
                ++run_order;
                snprintf(symbol, sizeof(symbol), "run-%llu", (unsigned long long)run_order);
                status = qwir_txn_add_object(txn, ids->run, "txt", symbol, &run_object);
                if (status == QWIR_OK) status = txt_set(txn, run_object, "block", qwir_value_object_ref(ids->block, block_object));
                if (status == QWIR_OK) status = txt_set(txn, run_object, "order", qwir_value_int((int64_t)run_index));
                if (status == QWIR_OK) status = txt_string(txn, run_object, "text", run->text);
                if (status == QWIR_OK) status = txt_set(txn, run_object, "flags", qwir_value_int((int64_t)run->style.flags));
                if (status == QWIR_OK) status = txt_string(txn, run_object, "href", run->href);
                if (status != QWIR_OK) goto done;
            }
            ++block_order;
        }
    }
    status = qwir_txn_commit(txn, out_snapshot);
    txn = NULL;

done:
    if (txn != NULL) qwir_txn_release(txn);
    qwir_snapshot_release(base);
    return status;
}

typedef struct TxtBlockEntry {
    QwirObjectId id;
    int64_t order;
    const char *kind;
    size_t kind_size;
} TxtBlockEntry;

typedef struct TxtRunEntry {
    QwirObjectId id;
    QwirObjectId block;
    int64_t order;
    const uint8_t *text;
    size_t text_size;
    int64_t flags;
    const uint8_t *href;
    size_t href_size;
} TxtRunEntry;

static int txt_str(const QwirSnapshot *s, QwirObjectId object, const char *key,
                   const uint8_t **data, size_t *size) {
    QwirValue v;
    if (qwir_snapshot_get_property(s, object, key, &v) != QWIR_OK ||
        v.kind != QWIR_VALUE_STRING) return 0;
    *data = (const uint8_t *)v.as.string.data;
    *size = v.as.string.size;
    return 1;
}

static int txt_int(const QwirSnapshot *s, QwirObjectId object, const char *key,
                   int64_t *out) {
    QwirValue v;
    if (qwir_snapshot_get_property(s, object, key, &v) != QWIR_OK ||
        v.kind != QWIR_VALUE_INT) return 0;
    *out = v.as.integer;
    return 1;
}

static int txt_has_string(const char *data, size_t size, const char *text) {
    size_t n = strlen(text);
    return size == n && memcmp(data, text, n) == 0;
}

static int txt_loss_value(QwtxtM5LossKind kind) {
    switch (kind) {
        case QWTXT_M5_LOSS_HEADING: return 1;
        case QWTXT_M5_LOSS_LIST: return 2;
        case QWTXT_M5_LOSS_QUOTE: return 3;
        case QWTXT_M5_LOSS_CODE: return 4;
        case QWTXT_M5_LOSS_CAPTION: return 5;
        case QWTXT_M5_LOSS_FOOTNOTE: return 6;
        case QWTXT_M5_LOSS_HR: return 7;
        case QWTXT_M5_LOSS_PAGE_BREAK: return 8;
        case QWTXT_M5_LOSS_BOLD: return 9;
        case QWTXT_M5_LOSS_ITALIC: return 10;
        case QWTXT_M5_LOSS_STRIKE: return 11;
        case QWTXT_M5_LOSS_INLINE_CODE: return 12;
        case QWTXT_M5_LOSS_LINK: return 13;
        case QWTXT_M5_LOSS_OTHER_STYLE: return 14;
        default: return 0;
    }
}

const char *qwtxt_m5_loss_name(QwtxtM5LossKind kind) {
    switch (kind) {
        case QWTXT_M5_LOSS_HEADING: return "heading";
        case QWTXT_M5_LOSS_LIST: return "list";
        case QWTXT_M5_LOSS_QUOTE: return "quote";
        case QWTXT_M5_LOSS_CODE: return "code";
        case QWTXT_M5_LOSS_CAPTION: return "caption";
        case QWTXT_M5_LOSS_FOOTNOTE: return "footnote";
        case QWTXT_M5_LOSS_HR: return "hr";
        case QWTXT_M5_LOSS_PAGE_BREAK: return "page_break";
        case QWTXT_M5_LOSS_BOLD: return "bold";
        case QWTXT_M5_LOSS_ITALIC: return "italic";
        case QWTXT_M5_LOSS_STRIKE: return "strikethrough";
        case QWTXT_M5_LOSS_INLINE_CODE: return "inline_code";
        case QWTXT_M5_LOSS_LINK: return "link";
        case QWTXT_M5_LOSS_OTHER_STYLE: return "other_style";
        default: return "unknown";
    }
}

void qwtxt_m5_ir_free(void *data) {
    free(data);
}

QwirStatus qwtxt_m5_ir_to_plain(const QwirSnapshot *snapshot,
                                const QwtxtM5IrIds *ids, uint8_t **out_text,
                                size_t *out_size, QwtxtM5Loss *losses,
                                size_t loss_capacity, size_t *out_loss_count) {
    QwirObjectId doc = QWIR_OBJECT_ID_NONE;
    TxtBlockEntry *blocks = NULL;
    TxtRunEntry *runs = NULL;
    uint8_t *block_used = NULL, *run_used = NULL;
    uint64_t loss_counts[QWIR_TXT_DIALECT_VERSION + 16u];
    uint32_t i, total, block_count = 0u, run_count = 0u, docs = 0u;
    size_t bi, ri, written = 0u, kind;
    QwBuffer output;
    QwirStatus status = QWIR_OK;
    qw_buffer_init(&output);
    if (out_text != NULL) *out_text = NULL;
    if (out_size != NULL) *out_size = 0u;
    if (out_loss_count != NULL) *out_loss_count = 0u;
    if (snapshot == NULL || ids == NULL || out_text == NULL || out_size == NULL ||
        out_loss_count == NULL || ids->document == QWIR_TYPE_ID_NONE ||
        ids->block == QWIR_TYPE_ID_NONE || ids->run == QWIR_TYPE_ID_NONE ||
        (losses == NULL && loss_capacity != 0u)) return QWIR_E_INVALID_ARGUMENT;
    memset(loss_counts, 0, sizeof(loss_counts));
    total = qwir_snapshot_object_count(snapshot);
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->document) { doc = info.id; ++docs; }
        else if (info.type == ids->block) ++block_count;
        else if (info.type == ids->run) ++run_count;
    }
    if (docs != 1u || block_count > (uint32_t)INT32_MAX || run_count > (uint32_t)INT32_MAX)
        return QWIR_E_CORRUPT;
    blocks = (TxtBlockEntry *)calloc(block_count == 0u ? 1u : block_count, sizeof(*blocks));
    runs = (TxtRunEntry *)calloc(run_count == 0u ? 1u : run_count, sizeof(*runs));
    block_used = (uint8_t *)calloc(block_count == 0u ? 1u : block_count, 1u);
    run_used = (uint8_t *)calloc(run_count == 0u ? 1u : run_count, 1u);
    if (blocks == NULL || runs == NULL || block_used == NULL || run_used == NULL) {
        status = QWIR_E_NOMEM; goto done;
    }
    bi = 0u; ri = 0u;
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) {
            QwirValue ref;
            size_t k;
            TxtBlockEntry *b = &blocks[bi++];
            b->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "document", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->document ||
                ref.as.object != doc || !txt_int(snapshot, info.id, "order", &b->order) ||
                b->order < 0 || !txt_str(snapshot, info.id, "kind", (const uint8_t **)&b->kind, &b->kind_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
            for (k = 0u; k < bi - 1u; ++k)
                if (blocks[k].order == b->order) { status = QWIR_E_CORRUPT; goto done; }
        } else if (info.type == ids->run) {
            QwirValue ref;
            TxtRunEntry *r = &runs[ri++];
            r->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "block", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->block ||
                !txt_int(snapshot, info.id, "order", &r->order) || r->order < 0 ||
                !txt_str(snapshot, info.id, "text", &r->text, &r->text_size) ||
                !txt_int(snapshot, info.id, "flags", &r->flags) ||
                !txt_str(snapshot, info.id, "href", &r->href, &r->href_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
            r->block = ref.as.object;
        }
    }
    for (bi = 0u; bi < block_count; ++bi) {
        TxtRunEntry *ordered = (TxtRunEntry *)calloc(run_count == 0u ? 1u : run_count, sizeof(*ordered));
        size_t out_runs = 0u, rpos, total_text = 0u;
        uint64_t block_loss = 0u;
        if (ordered == NULL) { status = QWIR_E_NOMEM; goto done; }
        for (rpos = 0u; rpos < block_count; ++rpos) {
            if (!block_used[rpos] && blocks[rpos].order == (int64_t)bi) { block_used[rpos] = 1u; break; }
        }
        if (rpos == block_count) { free(ordered); status = QWIR_E_CORRUPT; goto done; }
        if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "heading")) block_loss = QWTXT_M5_LOSS_HEADING;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "list")) block_loss = QWTXT_M5_LOSS_LIST;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "quote")) block_loss = QWTXT_M5_LOSS_QUOTE;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "code")) block_loss = QWTXT_M5_LOSS_CODE;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "caption")) block_loss = QWTXT_M5_LOSS_CAPTION;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "footnote")) block_loss = QWTXT_M5_LOSS_FOOTNOTE;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "hr")) block_loss = QWTXT_M5_LOSS_HR;
        else if (txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "page_break")) block_loss = QWTXT_M5_LOSS_PAGE_BREAK;
        else if (!txt_has_string(blocks[rpos].kind, blocks[rpos].kind_size, "paragraph")) {
            free(ordered); status = QWIR_E_UNSUPPORTED; goto done;
        }
        if (block_loss != 0u) ++loss_counts[txt_loss_value((QwtxtM5LossKind)block_loss)];
        for (ri = 0u; ri < run_count; ++ri) {
            if (runs[ri].block != blocks[rpos].id) continue;
            ++out_runs;
        }
        {
            size_t got = 0u;
            for (int64_t expected = 0; expected < (int64_t)out_runs; ++expected) {
                size_t found = run_count;
                for (ri = 0u; ri < run_count; ++ri) {
                    if (!run_used[ri] && runs[ri].block == blocks[rpos].id && runs[ri].order == expected) {
                        found = ri; break;
                    }
                }
                if (found == run_count) { free(ordered); status = QWIR_E_CORRUPT; goto done; }
                run_used[found] = 1u; ordered[got++] = runs[found];
            }
        }
        for (ri = 0u; ri < out_runs; ++ri) {
            const TxtRunEntry *r = &ordered[ri];
            uint32_t flags = (uint32_t)r->flags;
            if (r->text_size != 0u) {
                total_text += r->text_size;
                if (qw_buffer_append(&output, r->text, r->text_size) != QW_STATUS_OK) {
                    free(ordered); status = QWIR_E_NOMEM; goto done;
                }
            }
            if (flags & 1u) ++loss_counts[QWTXT_M5_LOSS_BOLD];
            if (flags & 2u) ++loss_counts[QWTXT_M5_LOSS_ITALIC];
            if (flags & 8u) ++loss_counts[QWTXT_M5_LOSS_STRIKE];
            if (flags & 128u) ++loss_counts[QWTXT_M5_LOSS_INLINE_CODE];
            if (flags & ~(uint32_t)255u) ++loss_counts[QWTXT_M5_LOSS_OTHER_STYLE];
            else if (flags & (4u | 16u | 32u | 64u)) ++loss_counts[QWTXT_M5_LOSS_OTHER_STYLE];
            if (r->href_size != 0u) ++loss_counts[QWTXT_M5_LOSS_LINK];
        }
        free(ordered);
        if (total_text != 0u) {
            if (qw_buffer_append_byte(&output, (uint8_t)'\n') != QW_STATUS_OK) { status = QWIR_E_NOMEM; goto done; }
        }
    }
    for (kind = 1u; kind <= (size_t)QWTXT_M5_LOSS_OTHER_STYLE; ++kind) {
        if (loss_counts[kind] == 0u) continue;
        if (written < loss_capacity) {
            losses[written].kind = (QwtxtM5LossKind)kind;
            losses[written].count = loss_counts[kind];
        }
        ++written;
    }
    *out_loss_count = written;
    *out_text = output.data;
    *out_size = output.size;
    qw_buffer_init(&output);

done:
    free(blocks); free(runs); free(block_used); free(run_used);
    qw_buffer_free(&output);
    return status;
}

static QwirStatus md_bytes(QwBuffer *b, const void *data, size_t size) {
    return size == 0u || qw_buffer_append(b, data, size) == QW_STATUS_OK
               ? QWIR_OK : QWIR_E_NOMEM;
}

static QwirStatus md_text(QwBuffer *b, const char *text) {
    return md_bytes(b, text, strlen(text));
}

static QwirStatus md_byte(QwBuffer *b, uint8_t byte) {
    return qw_buffer_append_byte(b, byte) == QW_STATUS_OK ? QWIR_OK : QWIR_E_NOMEM;
}

static QwirStatus md_escaped(QwBuffer *b, const uint8_t *data, size_t size) {
    static const char specials[] = "\\`*_{}[]#+-!~|<>";
    size_t i;
    for (i = 0u; i < size; ++i) {
        if (strchr(specials, (int)data[i]) != NULL && md_byte(b, '\\') != QWIR_OK)
            return QWIR_E_NOMEM;
        if (md_byte(b, data[i]) != QWIR_OK) return QWIR_E_NOMEM;
    }
    return QWIR_OK;
}

static QwirStatus md_inline(QwBuffer *b, const TxtRunEntry *r) {
    uint32_t flags = (uint32_t)r->flags;
    QwirStatus status = QWIR_OK;
    int link = r->href_size != 0u;
    int bold = (flags & 1u) != 0u, italic = (flags & 2u) != 0u;
    int strike = (flags & 8u) != 0u, code = (flags & 128u) != 0u;
    size_t backticks = 1u, i;
    if (code) {
        size_t run = 0u;
        for (i = 0u; i < r->text_size; ++i) {
            if (r->text[i] == '`') { ++run; if (run + 1u > backticks) backticks = run + 1u; }
            else run = 0u;
        }
    }
    if (link) status = md_byte(b, '[');
    if (status == QWIR_OK && bold) status = md_text(b, "**");
    if (status == QWIR_OK && italic) status = md_byte(b, '*');
    if (status == QWIR_OK && strike) status = md_text(b, "~~");
    if (status == QWIR_OK && code) {
        size_t n;
        for (n = 0u; n < backticks && status == QWIR_OK; ++n) status = md_byte(b, '`');
    }
    if (status == QWIR_OK && r->text != NULL)
        status = code ? md_bytes(b, r->text, r->text_size) : md_escaped(b, r->text, r->text_size);
    if (status == QWIR_OK && code) {
        size_t n;
        for (n = 0u; n < backticks && status == QWIR_OK; ++n) status = md_byte(b, '`');
    }
    if (status == QWIR_OK && strike) status = md_text(b, "~~");
    if (status == QWIR_OK && italic) status = md_byte(b, '*');
    if (status == QWIR_OK && bold) status = md_text(b, "**");
    if (status == QWIR_OK && link) status = md_byte(b, ']');
    if (status == QWIR_OK && link) status = md_byte(b, '(');
    if (status == QWIR_OK && link) status = md_bytes(b, r->href, r->href_size);
    if (status == QWIR_OK && link) status = md_byte(b, ')');
    return status;
}

QwirStatus qwtxt_m5_ir_to_markdown(const QwirSnapshot *snapshot,
                                   const QwtxtM5IrIds *ids, uint8_t **out_text,
                                   size_t *out_size) {
    TxtBlockEntry *blocks = NULL;
    TxtRunEntry *runs = NULL;
    uint8_t *used = NULL;
    QwBuffer out;
    uint32_t i, total, bc = 0u, rc = 0u;
    size_t bi, ri, previous_was_list = 0u, blocks_done = 0u;
    QwirStatus status = QWIR_OK;
    qw_buffer_init(&out);
    if (out_text != NULL) *out_text = NULL;
    if (out_size != NULL) *out_size = 0u;
    if (snapshot == NULL || ids == NULL || out_text == NULL || out_size == NULL ||
        ids->document == QWIR_TYPE_ID_NONE || ids->block == QWIR_TYPE_ID_NONE ||
        ids->run == QWIR_TYPE_ID_NONE) {
        qw_buffer_free(&out);
        return QWIR_E_INVALID_ARGUMENT;
    }
    total = qwir_snapshot_object_count(snapshot);
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) ++bc;
        else if (info.type == ids->run) ++rc;
    }
    blocks = (TxtBlockEntry *)calloc(bc == 0u ? 1u : bc, sizeof(*blocks));
    runs = (TxtRunEntry *)calloc(rc == 0u ? 1u : rc, sizeof(*runs));
    used = (uint8_t *)calloc(bc == 0u ? 1u : bc, 1u);
    if (blocks == NULL || runs == NULL || used == NULL) { status = QWIR_E_NOMEM; goto done; }
    bi = 0u; ri = 0u;
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        QwirValue ref;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) {
            TxtBlockEntry *b = &blocks[bi++];
            b->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "document", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->document ||
                !txt_int(snapshot, info.id, "order", &b->order) || b->order < 0 ||
                !txt_str(snapshot, info.id, "kind", (const uint8_t **)&b->kind, &b->kind_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
        } else if (info.type == ids->run) {
            TxtRunEntry *r = &runs[ri++];
            r->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "block", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->block ||
                !txt_int(snapshot, info.id, "order", &r->order) || r->order < 0 ||
                !txt_str(snapshot, info.id, "text", &r->text, &r->text_size) ||
                !txt_int(snapshot, info.id, "flags", &r->flags) ||
                !txt_str(snapshot, info.id, "href", &r->href, &r->href_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
            r->block = ref.as.object;
        }
    }
    for (bi = 0u; bi < bc; ++bi) {
        size_t pos = bc, rpos, nrun = 0u, k;
        const TxtBlockEntry *b;
        uint8_t *rused;
        int is_list, is_para, is_head, is_quote, is_code, is_other;
        const uint8_t *aux; size_t aux_size;
        int64_t level = 1;
        for (pos = 0u; pos < bc; ++pos)
            if (!used[pos] && blocks[pos].order == (int64_t)blocks_done) {
                b = &blocks[pos]; used[pos] = 1u; break;
            }
        if (pos == bc) { status = QWIR_E_CORRUPT; goto done; }
        is_list = txt_has_string(b->kind, b->kind_size, "list");
        is_para = txt_has_string(b->kind, b->kind_size, "paragraph");
        is_head = txt_has_string(b->kind, b->kind_size, "heading");
        is_quote = txt_has_string(b->kind, b->kind_size, "quote");
        is_code = txt_has_string(b->kind, b->kind_size, "code");
        is_other = !(is_list || is_para || is_head || is_quote || is_code);
        if (is_other) { status = QWIR_E_UNSUPPORTED; goto done; }
        for (rpos = 0u; rpos < rc; ++rpos) if (runs[rpos].block == b->id) ++nrun;
        rused = (uint8_t *)calloc(rc == 0u ? 1u : rc, 1u);
        if (rused == NULL) { status = QWIR_E_NOMEM; goto done; }
        if (previous_was_list && !is_list && out.size != 0u &&
            md_byte(&out, '\n') != QWIR_OK) { free(rused); status = QWIR_E_NOMEM; goto done; }
        if (is_head) {
            if (!txt_int(snapshot, b->id, "level", &level) || level < 1 || level > 6 ||
                md_bytes(&out, "######", (size_t)level) != QWIR_OK ||
                md_byte(&out, ' ') != QWIR_OK) { free(rused); status = QWIR_E_CORRUPT; goto done; }
        } else if (is_list) {
            size_t spaces;
            if (!txt_int(snapshot, b->id, "level", &level) || level < 1 || level > 64) {
                free(rused); status = QWIR_E_CORRUPT; goto done;
            }
            for (spaces = 0u; spaces < (size_t)(level - 1) * 2u; ++spaces)
                if (md_byte(&out, ' ') != QWIR_OK) { free(rused); status = QWIR_E_NOMEM; goto done; }
            if (!txt_str(snapshot, b->id, "marker", &aux, &aux_size) || aux_size == 0u) {
                free(rused); status = QWIR_E_CORRUPT; goto done;
            }
            if (md_bytes(&out, aux, aux_size) != QWIR_OK || md_byte(&out, ' ') != QWIR_OK) {
                free(rused); status = QWIR_E_NOMEM; goto done;
            }
        } else if (is_quote) {
            if (md_text(&out, "> ") != QWIR_OK) { free(rused); status = QWIR_E_NOMEM; goto done; }
        } else if (is_code) {
            if (!txt_str(snapshot, b->id, "language", &aux, &aux_size)) {
                free(rused); status = QWIR_E_CORRUPT; goto done;
            }
            if (md_text(&out, "```") != QWIR_OK || md_bytes(&out, aux, aux_size) != QWIR_OK ||
                md_byte(&out, '\n') != QWIR_OK) { free(rused); status = QWIR_E_NOMEM; goto done; }
        }
        for (k = 0u; k < nrun; ++k) {
            size_t found = rc;
            for (rpos = 0u; rpos < rc; ++rpos)
                if (!rused[rpos] && runs[rpos].block == b->id && runs[rpos].order == (int64_t)k) {
                    found = rpos; break;
                }
            if (found == rc) { free(rused); status = QWIR_E_CORRUPT; goto done; }
            rused[found] = 1u;
            if (is_code) status = md_bytes(&out, runs[found].text, runs[found].text_size);
            else status = md_inline(&out, &runs[found]);
            if (status != QWIR_OK) { free(rused); goto done; }
        }
        free(rused);
        if (is_list) {
            if (md_byte(&out, '\n') != QWIR_OK) { status = QWIR_E_NOMEM; goto done; }
        } else if (is_code) {
            if (md_text(&out, "\n```\n\n") != QWIR_OK) { status = QWIR_E_NOMEM; goto done; }
        } else {
            if (md_text(&out, "\n\n") != QWIR_OK) { status = QWIR_E_NOMEM; goto done; }
        }
        previous_was_list = is_list ? 1u : 0u;
        ++blocks_done;
    }
    *out_text = out.data; *out_size = out.size;
    qw_buffer_init(&out);
done:
    free(blocks); free(runs); free(used);
    qw_buffer_free(&out);
    return status;
}

static void detail_add(QwtxtM5LossDetail *out, size_t capacity, size_t *count,
                       QwtxtM5LossKind kind, QwirObjectId block, QwirObjectId run,
                       uint64_t block_order, uint64_t run_order) {
    if (*count < capacity) {
        out[*count].kind = kind;
        out[*count].block = block;
        out[*count].run = run;
        out[*count].block_order = block_order;
        out[*count].run_order = run_order;
    }
    ++*count;
}

QwirStatus qwtxt_m5_ir_loss_details(const QwirSnapshot *snapshot,
                                    const QwtxtM5IrIds *ids,
                                    QwtxtM5LossDetail *details, size_t capacity,
                                    size_t *out_count) {
    TxtBlockEntry *blocks = NULL;
    TxtRunEntry *runs = NULL;
    uint8_t *used;
    uint32_t i, total, bc = 0u, rc = 0u, docs = 0u;
    size_t bi, ri, written = 0u;
    QwirStatus status = QWIR_OK;
    if (out_count != NULL) *out_count = 0u;
    if (snapshot == NULL || ids == NULL || out_count == NULL ||
        ids->document == QWIR_TYPE_ID_NONE || ids->block == QWIR_TYPE_ID_NONE ||
        ids->run == QWIR_TYPE_ID_NONE || (details == NULL && capacity != 0u))
        return QWIR_E_INVALID_ARGUMENT;
    total = qwir_snapshot_object_count(snapshot);
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->document) ++docs;
        else if (info.type == ids->block) ++bc;
        else if (info.type == ids->run) ++rc;
    }
    if (docs != 1u) return QWIR_E_CORRUPT;
    blocks = (TxtBlockEntry *)calloc(bc == 0u ? 1u : bc, sizeof(*blocks));
    runs = (TxtRunEntry *)calloc(rc == 0u ? 1u : rc, sizeof(*runs));
    used = (uint8_t *)calloc(bc == 0u ? 1u : bc, 1u);
    if (blocks == NULL || runs == NULL || used == NULL) { status = QWIR_E_NOMEM; goto done; }
    bi = 0u; ri = 0u;
    for (i = 0u; i < total; ++i) {
        QwirObjectInfo info;
        QwirValue ref;
        if (qwir_snapshot_object_at(snapshot, i, &info) != QWIR_OK) continue;
        if (info.type == ids->block) {
            TxtBlockEntry *b = &blocks[bi++];
            b->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "document", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->document ||
                !txt_int(snapshot, info.id, "order", &b->order) || b->order < 0 ||
                !txt_str(snapshot, info.id, "kind", (const uint8_t **)&b->kind, &b->kind_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
        } else if (info.type == ids->run) {
            TxtRunEntry *r = &runs[ri++];
            r->id = info.id;
            if (qwir_snapshot_get_property(snapshot, info.id, "block", &ref) != QWIR_OK ||
                ref.kind != QWIR_VALUE_OBJECT_REF || ref.type != ids->block ||
                !txt_int(snapshot, info.id, "order", &r->order) || r->order < 0 ||
                !txt_int(snapshot, info.id, "flags", &r->flags) ||
                !txt_str(snapshot, info.id, "href", &r->href, &r->href_size)) {
                status = QWIR_E_CORRUPT; goto done;
            }
            r->block = ref.as.object;
        }
    }
    for (bi = 0u; bi < bc; ++bi) {
        size_t p = 0u;
        const TxtBlockEntry *b;
        QwtxtM5LossKind role = (QwtxtM5LossKind)0;
        for (p = 0u; p < bc; ++p)
            if (!used[p] && blocks[p].order == (int64_t)bi) { b = &blocks[p]; used[p] = 1u; break; }
        if (p == bc) { status = QWIR_E_CORRUPT; goto done; }
        if (txt_has_string(b->kind, b->kind_size, "heading")) role = QWTXT_M5_LOSS_HEADING;
        else if (txt_has_string(b->kind, b->kind_size, "list")) role = QWTXT_M5_LOSS_LIST;
        else if (txt_has_string(b->kind, b->kind_size, "quote")) role = QWTXT_M5_LOSS_QUOTE;
        else if (txt_has_string(b->kind, b->kind_size, "code")) role = QWTXT_M5_LOSS_CODE;
        else if (txt_has_string(b->kind, b->kind_size, "caption")) role = QWTXT_M5_LOSS_CAPTION;
        else if (txt_has_string(b->kind, b->kind_size, "footnote")) role = QWTXT_M5_LOSS_FOOTNOTE;
        else if (txt_has_string(b->kind, b->kind_size, "hr")) role = QWTXT_M5_LOSS_HR;
        else if (txt_has_string(b->kind, b->kind_size, "page_break")) role = QWTXT_M5_LOSS_PAGE_BREAK;
        else if (!txt_has_string(b->kind, b->kind_size, "paragraph")) {
            status = QWIR_E_UNSUPPORTED; goto done;
        }
        if (role != (QwtxtM5LossKind)0)
            detail_add(details, capacity, &written, role, b->id, QWIR_OBJECT_ID_NONE, (uint64_t)bi, 0u);
        for (;;) {
            size_t found = rc;
            int64_t expected;
            uint32_t flags;
            for (ri = 0u; ri < rc; ++ri)
                if (runs[ri].block == b->id) break;
            (void)ri;
            for (expected = 0;; ++expected) {
                size_t q;
                int exists = 0;
                for (q = 0u; q < rc; ++q) {
                    if (runs[q].block != b->id) continue;
                    if (runs[q].order == expected) { found = q; exists = 1; break; }
                }
                if (!exists) break;
                flags = (uint32_t)runs[found].flags;
                {
                    QwirObjectId rid = runs[found].id;
                    if (flags & 1u) detail_add(details, capacity, &written, QWTXT_M5_LOSS_BOLD, b->id, rid, (uint64_t)bi, (uint64_t)expected);
                    if (flags & 2u) detail_add(details, capacity, &written, QWTXT_M5_LOSS_ITALIC, b->id, rid, (uint64_t)bi, (uint64_t)expected);
                    if (flags & 8u) detail_add(details, capacity, &written, QWTXT_M5_LOSS_STRIKE, b->id, rid, (uint64_t)bi, (uint64_t)expected);
                    if (flags & 128u) detail_add(details, capacity, &written, QWTXT_M5_LOSS_INLINE_CODE, b->id, rid, (uint64_t)bi, (uint64_t)expected);
                    if ((flags & ~(uint32_t)255u) != 0u || (flags & (4u | 16u | 32u | 64u)) != 0u)
                        detail_add(details, capacity, &written, QWTXT_M5_LOSS_OTHER_STYLE, b->id, rid, (uint64_t)bi, (uint64_t)expected);
                    if (runs[found].href_size != 0u)
                        detail_add(details, capacity, &written, QWTXT_M5_LOSS_LINK, b->id, rid, (uint64_t)bi, (uint64_t)expected);
                }
            }
            break;
        }
    }
    *out_count = written;
done:
    free(blocks); free(runs); free(used);
    return status;
}
