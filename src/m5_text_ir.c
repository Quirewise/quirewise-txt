/* Optional M5-B Flow -> QWIR adapter; keeps structured blocks and inline runs. */
#include "quirewise/txt/m5_text_ir.h"

#include "quirewise/core/core.h"
#include "quirewise/txt/txt.h"

#include <stdio.h>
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
    QwirTransaction *txn = NULL;
    QwirSnapshot *base = NULL;
    QwirObjectId document_object = QWIR_OBJECT_ID_NONE;
    QwirStatus status;
    QwStatus read_status;
    size_t section_index, block_index;
    uint64_t block_order = 0u, run_order = 0u;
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
    if (opened) qw_source_close(&source);
    qw_document_free(document);
    if (owned_report != NULL) qw_report_destroy(owned_report);
    return status;
}
