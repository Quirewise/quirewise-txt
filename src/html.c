#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/txt/txt.h"
#include "text_internal.h"
#include "html_private.h"

/*
 * HTML reader (HTML 4/5 subset) over the shared text helpers.
 *
 * The reader is a hand written tokenizer plus an inline/flow state machine:
 *
 *   - the decoded UTF-8 bytes are tokenized into text, start/end tags,
 *     comments and declarations;
 *   - a small open element stack provides structure (nesting depth, implicit
 *     closes, unclosed-at-EOF diagnostics);
 *   - one pending block accumulator turns inline content into Flow blocks;
 *   - tables are captured in a side buffer and emitted as one grid at </table>.
 *
 * Everything is deterministic: the same bytes and options always produce the
 * same block order, block ids and warning/repair order. No time, random value
 * or pointer value ever reaches the IR.
 */

/* ------------------------------------------------------------ provider --- */

static const char *const qw_html_formats[] = {"html"};
static const QwExtension qw_html_extensions[] = {{".html", "html"},
                                                 {".htm", "html"},
                                                 {".xhtml", "html"}};
static const QwMagic qw_html_magic[] = {
    {(const uint8_t *)"<!DOCTYPE html", sizeof("<!DOCTYPE html") - 1u, 0u,
     "html", 90},
    {(const uint8_t *)"<!doctype html", sizeof("<!doctype html") - 1u, 0u,
     "html", 90},
    {(const uint8_t *)"<html", sizeof("<html") - 1u, 0u, "html", 80},
    {(const uint8_t *)"<HTML", sizeof("<HTML") - 1u, 0u, "html", 80},
};
static const char *const qw_html_oracles[] = {"libxml2", "tidy"};

/* -------------------------------------------------------------- limits --- */

#define QW_HTML_MAX_ATTRS 16
#define QW_HTML_MAX_FORMATS 64
#define QW_HTML_MAX_LINKS 64
#define QW_HTML_MAX_LISTS 128
#define QW_HTML_MARKER_SIZE 24
#define QW_HTML_LANGUAGE_SIZE 32
#define QW_HTML_ENTITY_MAX 32
#define QW_HTML_MAX_SPAN 1024
#define QW_HTML_MAX_TABLE_COLUMNS 1024
#define QW_HTML_MAX_TABLE_CELLS 1000000
#define QW_HTML_TOKEN_CANCEL_INTERVAL 1024u

/* ---------------------------------------------------------- run lists --- */





QW_TXT_LOCAL void qw_html_run_list_init(QwHtmlRunList *list) {
    memset(list, 0, sizeof(*list));
}

QW_TXT_LOCAL void qw_html_run_list_reset(QwHtmlRunList *list) {
    size_t index;
    for (index = 0; index < list->count; index++) {
        qw_buffer_free(&list->items[index].text);
        free(list->items[index].href);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

/* The reader type is completed below; a forward declaration is enough here. */

static int qw_html_run_list_current(QwHtmlReader *reader,
                                    QwHtmlRunList *list, uint32_t style,
                                    const char *href,
                                    QwHtmlPendingRun **out);

static int qw_html_run_list_append_collapsed(QwHtmlReader *reader,
                                             QwHtmlRunList *list,
                                             uint32_t style, const char *href,
                                             const uint8_t *data,
                                             size_t length);
QW_TXT_LOCAL int qw_html_run_list_append_forced(QwHtmlReader *reader,
                                          QwHtmlRunList *list, uint32_t style,
                                          const char *href, const char *bytes,
                                          size_t length);

/*
 * Trimmed span of a run list: [first, last] inclusive with byte offsets. Returns
 * 1 when the list has non-whitespace content, 0 when it is empty.
 */
QW_TXT_LOCAL int qw_html_run_list_bounds(const QwHtmlRunList *list, size_t *first,
                                   size_t *first_offset, size_t *last,
                                   size_t *last_end) {
    size_t index;
    size_t offset;
    size_t end;

    for (index = 0; index < list->count; index++) {
        offset = 0;
        while (offset < list->items[index].text.size &&
               qw_html_is_space(list->items[index].text.data[offset])) {
            offset++;
        }
        if (offset < list->items[index].text.size) {
            *first = index;
            *first_offset = offset;
            break;
        }
    }
    if (index >= list->count) {
        return 0;
    }
    for (index = list->count; index > 0; index--) {
        end = list->items[index - 1u].text.size;
        while (end > 0 &&
               qw_html_is_space(list->items[index - 1u].text.data[end - 1u])) {
            end--;
        }
        if (end > 0) {
            *last = index - 1u;
            *last_end = end;
            break;
        }
    }
    return 1;
}

static int qw_html_run_list_has_content(const QwHtmlRunList *list) {
    size_t first;
    size_t first_offset;
    size_t last;
    size_t last_end;
    return qw_html_run_list_bounds(list, &first, &first_offset, &last,
                                   &last_end);
}

/* ------------------------------------------------------------- reader --- */



















/* ------------------------------------------------------------ helpers --- */

static int qw_html_fail(QwHtmlReader *reader, int status, const char *code,
                        const char *message) {
    if (reader->report != NULL) {
        QwError error;
        qw_error_set(&error, (QwStatus)status, code, message);
        qw_report_set_error(reader->report, &error);
    }
    return status;
}

QW_TXT_LOCAL void qw_html_warn(QwHtmlReader *reader, const char *code,
                         const char *message, const char *location) {
    if (reader->report != NULL) {
        (void)qw_report_add_warning(reader->report, code, message, location);
    }
}

static void qw_html_add_repair(QwHtmlReader *reader, QwRepairLevel level,
                               QwDamageKind damage, const char *code,
                               const char *detail, double confidence) {
    if (reader->report != NULL) {
        (void)qw_report_add_repair_action(reader->report, level, damage, code,
                                          detail, confidence, 1);
    }
}

QW_TXT_LOCAL int qw_html_budget_fail(QwHtmlReader *reader, const char *code,
                               const char *message) {
    return qw_html_fail(reader, QW_STATUS_ERR_RESOURCE_LIMIT, code, message);
}

QW_TXT_LOCAL uint32_t qw_html_style_flags(const QwHtmlReader *reader) {
    uint32_t flags = 0;
    size_t index;
    for (index = 0; index < reader->format_count; index++) {
        flags |= reader->formats[index].bits;
    }
    return flags;
}

QW_TXT_LOCAL const char *qw_html_current_href(const QwHtmlReader *reader) {
    if (reader->link_count == 0) {
        return NULL;
    }
    return reader->links[reader->link_count - 1u].href;
}

QW_TXT_LOCAL void qw_html_push_format(QwHtmlReader *reader, QwHtmlTag tag) {
    uint32_t bits = qw_html_tag_format_bits(tag);
    if (bits == 0 || reader->format_count >= QW_HTML_MAX_FORMATS) {
        return;
    }
    reader->formats[reader->format_count].tag = tag;
    reader->formats[reader->format_count].bits = bits;
    reader->format_count++;
}

QW_TXT_LOCAL void qw_html_pop_format(QwHtmlReader *reader, QwHtmlTag tag) {
    size_t index;
    if (qw_html_tag_format_bits(tag) == 0) {
        return;
    }
    for (index = reader->format_count; index > 0; index--) {
        if (reader->formats[index - 1u].tag == tag) {
            size_t remaining = reader->format_count - index;
            if (remaining > 0) {
                memmove(&reader->formats[index - 1u], &reader->formats[index],
                        remaining * sizeof(QwHtmlFormatFrame));
            }
            reader->format_count--;
            return;
        }
    }
}

QW_TXT_LOCAL void qw_html_push_link(QwHtmlReader *reader, char *href) {
    if (reader->link_count >= QW_HTML_MAX_LINKS) {
        free(href);
        return;
    }
    reader->links[reader->link_count].href = href;
    reader->link_count++;
}

QW_TXT_LOCAL void qw_html_pop_link(QwHtmlReader *reader) {
    if (reader->link_count == 0) {
        return;
    }
    reader->link_count--;
    free(reader->links[reader->link_count].href);
    reader->links[reader->link_count].href = NULL;
}

static void qw_html_free_link_frames(QwHtmlReader *reader) {
    while (reader->link_count > 0) {
        qw_html_pop_link(reader);
    }
}

/*
 * Decodes an attribute value (entities) into `out`, optionally collapsing
 * whitespace. `out` is reset first and must be initialized by the caller.
 */
static int qw_html_attr_text(QwHtmlReader *reader, const QwHtmlAttr *attr,
                             int collapse, QwBuffer *out) {
    QwBuffer decoded;
    int status;

    qw_buffer_init(&decoded);
    out->size = 0;
    if (attr == NULL || !attr->has_value) {
        return QW_STATUS_OK;
    }
    status = qw_html_decode_entities(&decoded, (const uint8_t *)attr->value,
                                     attr->value_length);
    if (status == QW_STATUS_OK) {
        if (collapse) {
            status = qw_html_collapse(out, decoded.data, decoded.size);
        } else if (decoded.size > 0) {
            status = qw_buffer_append(out, decoded.data, decoded.size);
        }
    }
    qw_buffer_free(&decoded);
    (void)reader;
    return status;
}

QW_TXT_LOCAL int qw_html_attr_dup_heap(QwHtmlReader *reader, const QwHtmlAttr *attr,
                                 int collapse, char **out) {
    int status;

    *out = NULL;
    if (attr == NULL || !attr->has_value) {
        return QW_STATUS_OK;
    }
    if (collapse) {
        status = qw_html_attr_text(reader, attr, 1, &reader->scratch);
        if (status != QW_STATUS_OK) {
            return status;
        }
        if (reader->scratch.size == 0) {
            return QW_STATUS_OK;
        }
        *out = qw_html_memdup_text((const char *)reader->scratch.data,
                                   reader->scratch.size);
        return *out == NULL ? QW_STATUS_ERR_OUT_OF_MEMORY : QW_STATUS_OK;
    }
    {
        QwBuffer decoded;
        qw_buffer_init(&decoded);
        status = qw_html_decode_entities(
            &decoded, (const uint8_t *)attr->value, attr->value_length);
        if (status == QW_STATUS_OK && decoded.size > 0) {
            *out = qw_html_memdup_text((const char *)decoded.data, decoded.size);
            if (*out == NULL) {
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
        qw_buffer_free(&decoded);
        return status;
    }
}

static int qw_html_assign_metadata(QwHtmlReader *reader, const char **slot,
                                   const QwBuffer *text) {
    char *copy;

    if (slot == NULL || *slot != NULL || text->size == 0) {
        return QW_STATUS_OK;
    }
    copy = qw_arena_strndup(reader->arena, (const char *)text->data, text->size);
    if (copy == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    *slot = copy;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_assign_metadata_attr(QwHtmlReader *reader,
                                        const char **slot,
                                        const QwHtmlAttr *attr) {
    QwBuffer text;
    int status;

    if (slot == NULL || *slot != NULL || attr == NULL || !attr->has_value) {
        return QW_STATUS_OK;
    }
    qw_buffer_init(&text);
    status = qw_html_attr_text(reader, attr, 1, &text);
    if (status == QW_STATUS_OK) {
        status = qw_html_assign_metadata(reader, slot, &text);
    }
    qw_buffer_free(&text);
    return status;
}

static int qw_html_assign_metadata_raw(QwHtmlReader *reader,
                                       const char **slot,
                                       const QwBuffer *raw) {
    QwBuffer decoded;
    QwBuffer collapsed;
    int status;

    if (slot == NULL || *slot != NULL || raw->size == 0) {
        return QW_STATUS_OK;
    }
    qw_buffer_init(&decoded);
    qw_buffer_init(&collapsed);
    status = qw_html_decode_entities(&decoded, raw->data, raw->size);
    if (status == QW_STATUS_OK) {
        status = qw_html_collapse(&collapsed, decoded.data, decoded.size);
    }
    if (status == QW_STATUS_OK) {
        status = qw_html_assign_metadata(reader, slot, &collapsed);
    }
    qw_buffer_free(&decoded);
    qw_buffer_free(&collapsed);
    return status;
}

static int qw_html_push_element(QwHtmlReader *reader,
                                const QwHtmlElement *element) {
    if (reader->limits.max_depth > 0 &&
        (uint64_t)(reader->stack_count + 1u) > reader->limits.max_depth) {
        return qw_html_budget_fail(
            reader, "html/depth_budget",
            "the element nesting depth exceeds the configured budget");
    }
    if (reader->stack_count == reader->stack_capacity) {
        size_t capacity =
            reader->stack_capacity == 0 ? 16u : reader->stack_capacity * 2u;
        QwHtmlElement *grown = (QwHtmlElement *)realloc(
            reader->stack, capacity * sizeof(QwHtmlElement));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        reader->stack = grown;
        reader->stack_capacity = capacity;
    }
    reader->stack[reader->stack_count++] = *element;
    return QW_STATUS_OK;
}

QW_TXT_LOCAL QwHtmlElement *qw_html_inner_list_item(QwHtmlReader *reader) {
    size_t index = reader->stack_count;
    while (index > 0) {
        if (reader->stack[index - 1u].tag == QW_HTML_TAG_LI &&
            reader->stack[index - 1u].list.level > 0) {
            return &reader->stack[index - 1u];
        }
        index--;
    }
    return NULL;
}

/* ------------------------------------------------------- block control --- */

QW_TXT_LOCAL int qw_html_flush_block(QwHtmlReader *reader);
QW_TXT_LOCAL int qw_html_close_tag(QwHtmlReader *reader, QwHtmlTag tag);
QW_TXT_LOCAL int qw_html_close_element(QwHtmlReader *reader, size_t index);

static void qw_html_block_clear(QwHtmlBlockState *block) {
    qw_html_run_list_reset(&block->runs);
    block->active = 0;
    block->kind = QW_BLOCK_PARAGRAPH;
    block->heading_level = 0;
    block->separator_pending = 0;
    memset(&block->list, 0, sizeof(block->list));
    block->marker[0] = '\0';
}

QW_TXT_LOCAL int qw_html_begin_block(QwHtmlReader *reader, QwBlockKind kind) {
    QwHtmlBlockState *block = &reader->block;
    if (block->active) {
        int status = qw_html_flush_block(reader);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    qw_html_block_clear(block);
    block->active = 1;
    block->kind = kind;
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------ forward --- */

QW_TXT_LOCAL int qw_html_ensure_flow_block(QwHtmlReader *reader) {
    QwHtmlElement *item;
    if (reader->block.active) {
        return QW_STATUS_OK;
    }
    item = qw_html_inner_list_item(reader);
    if (item != NULL && reader->table.depth == 0) {
        QwHtmlBlockState *block;
        int status = qw_html_begin_block(reader, QW_BLOCK_LIST);
        if (status != QW_STATUS_OK) {
            return status;
        }
        block = &reader->block;
        block->list.kind = item->list.kind;
        block->list.level = item->list.level;
        block->list.ordinal = item->list.ordinal;
        block->list.marker = NULL;
        memcpy(block->marker, item->list.marker, sizeof(block->marker));
        return QW_STATUS_OK;
    }
    QwBlockKind kind =
        reader->quote_depth > 0 ? QW_BLOCK_QUOTE : QW_BLOCK_PARAGRAPH;
    return qw_html_begin_block(reader, kind);
}

static int qw_html_copy_runs_to_block(QwHtmlReader *reader, QwBlock *block,
                                      QwHtmlRunList *list) {
    size_t first = 0;
    size_t first_offset = 0;
    size_t last = 0;
    size_t last_end = 0;
    size_t index;

    if (!qw_html_run_list_bounds(list, &first, &first_offset, &last,
                                 &last_end)) {
        return QW_STATUS_OK;
    }
    for (index = first; index <= last; index++) {
        QwHtmlPendingRun *pending = &list->items[index];
        size_t start = index == first ? first_offset : 0;
        size_t end = index == last ? last_end : pending->text.size;
        QwRun *run;
        if (end <= start) {
            continue;
        }
        run = qw_text_add_run(reader->builder, block,
                              (const char *)(pending->text.data + start),
                              end - start);
        if (run == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        run->style.flags = pending->style;
        if (pending->href != NULL) {
            run->href = qw_arena_strdup(reader->arena, pending->href);
            if (run->href == NULL) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_flush_block(QwHtmlReader *reader) {
    QwHtmlBlockState *state = &reader->block;
    QwBlock *block;
    QwBlockKind kind;
    int status;

    if (!state->active) {
        return QW_STATUS_OK;
    }
    if (!qw_html_run_list_has_content(&state->runs)) {
        qw_html_block_clear(state);
        return QW_STATUS_OK;
    }
    if (reader->limits.max_blocks > 0 &&
        (uint64_t)reader->blocks_emitted >= reader->limits.max_blocks) {
        qw_html_block_clear(state);
        return qw_html_budget_fail(
            reader, "html/block_budget",
            "the document produces more blocks than the configured budget");
    }
    kind = state->kind;
    block = qw_flow_section_add_block(reader->section, kind);
    if (block == NULL) {
        qw_html_block_clear(state);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (kind == QW_BLOCK_HEADING) {
        block->heading_level = state->heading_level;
    } else if (kind == QW_BLOCK_LIST) {
        block->list.kind = state->list.kind;
        block->list.level = state->list.level;
        block->list.ordinal = state->list.ordinal;
        if (state->marker[0] != '\0') {
            block->list.marker = qw_arena_strdup(reader->arena, state->marker);
            if (block->list.marker == NULL) {
                qw_html_block_clear(state);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    status = qw_html_copy_runs_to_block(reader, block, &state->runs);
    qw_html_block_clear(state);
    if (status != QW_STATUS_OK) {
        return status;
    }
    reader->blocks_emitted++;
    return QW_STATUS_OK;
}

/*
 * Finishes the active scope. Inside a list item the inner blocks are flattened
 * into the list block text with a newline separator; everywhere else the block
 * is emitted.
 */
QW_TXT_LOCAL int qw_html_finish_scope(QwHtmlReader *reader, int flatten) {
    if (!reader->block.active) {
        return QW_STATUS_OK;
    }
    if (flatten && reader->block.kind == QW_BLOCK_LIST) {
        reader->block.separator_pending = 1;
        return QW_STATUS_OK;
    }
    return qw_html_flush_block(reader);
}

QW_TXT_LOCAL int qw_html_boundary(QwHtmlReader *reader) {
    return qw_html_finish_scope(reader, 1);
}

QW_TXT_LOCAL int qw_html_append_separator(QwHtmlReader *reader) {
    uint32_t style;
    const char *href;
    if (!reader->block.separator_pending) {
        return QW_STATUS_OK;
    }
    reader->block.separator_pending = 0;
    style = qw_html_style_flags(reader);
    href = qw_html_current_href(reader);
    return qw_html_run_list_append_forced(reader, &reader->block.runs, style,
                                          href, "\n", 1);
}

QW_TXT_LOCAL int qw_html_append_inline(QwHtmlReader *reader, QwHtmlRunList *list,
                                 const uint8_t *data, size_t length) {
    uint32_t style = qw_html_style_flags(reader);
    const char *href = qw_html_current_href(reader);
    return qw_html_run_list_append_collapsed(reader, list, style, href, data,
                                             length);
}

/* ------------------------------------------------------------- run list --- */

static int qw_html_run_list_current(QwHtmlReader *reader,
                                    QwHtmlRunList *list, uint32_t style,
                                    const char *href,
                                    QwHtmlPendingRun **out) {
    QwHtmlPendingRun *run;

    (void)reader;
    if (list->count > 0) {
        run = &list->items[list->count - 1u];
        if (run->style == style) {
            if (run->href == NULL && href == NULL) {
                *out = run;
                return QW_STATUS_OK;
            }
            if (run->href != NULL && href != NULL &&
                strcmp(run->href, href) == 0) {
                *out = run;
                return QW_STATUS_OK;
            }
        }
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 8u : list->capacity * 2u;
        QwHtmlPendingRun *grown = (QwHtmlPendingRun *)realloc(
            list->items, capacity * sizeof(QwHtmlPendingRun));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        list->items = grown;
        list->capacity = capacity;
    }
    run = &list->items[list->count++];
    memset(run, 0, sizeof(*run));
    qw_buffer_init(&run->text);
    run->style = style;
    if (href != NULL) {
        run->href = qw_html_memdup_text(href, strlen(href));
        if (run->href == NULL) {
            list->count--;
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    *out = run;
    return QW_STATUS_OK;
}

static int qw_html_run_list_append_collapsed(QwHtmlReader *reader,
                                             QwHtmlRunList *list,
                                             uint32_t style, const char *href,
                                             const uint8_t *data,
                                             size_t length) {
    size_t index = 0;

    while (index < length) {
        if (qw_html_is_space(data[index])) {
            if (list->has_content && !list->last_space) {
                QwHtmlPendingRun *run;
                int status = qw_html_run_list_current(reader, list, style, href,
                                                      &run);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                if (qw_buffer_append(&run->text, " ", 1) != QW_STATUS_OK) {
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                list->last_space = 1;
            }
            index++;
        } else {
            size_t start = index;
            QwHtmlPendingRun *run;
            int status;
            while (index < length && !qw_html_is_space(data[index])) {
                index++;
            }
            status =
                qw_html_run_list_current(reader, list, style, href, &run);
            if (status != QW_STATUS_OK) {
                return status;
            }
            if (qw_buffer_append(&run->text, data + start, index - start) !=
                QW_STATUS_OK) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            list->has_content = 1;
            list->last_space = 0;
        }
    }
    return QW_STATUS_OK;
}

QW_TXT_LOCAL int qw_html_run_list_append_forced(QwHtmlReader *reader,
                                          QwHtmlRunList *list, uint32_t style,
                                          const char *href, const char *bytes,
                                          size_t length) {
    QwHtmlPendingRun *run;
    int status;

    status = qw_html_run_list_current(reader, list, style, href, &run);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (qw_buffer_append(&run->text, bytes, length) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    list->last_space = 1;
    return QW_STATUS_OK;
}

/* --------------------------------------------------------- diagnostics --- */

QW_TXT_LOCAL int qw_html_finalize_title(QwHtmlReader *reader) {
    QwMetadata *metadata = qw_document_builder_metadata(reader->builder);
    int status = QW_STATUS_OK;

    if (metadata != NULL) {
        status = qw_html_assign_metadata_raw(reader, &metadata->title,
                                             &reader->title_text);
    }
    reader->title_text.size = 0;
    return status;
}

QW_TXT_LOCAL int qw_html_finalize_caption(QwHtmlReader *reader) {
    QwBuffer decoded;
    QwBuffer collapsed;
    int status;

    free(reader->pending_caption);
    reader->pending_caption = NULL;
    if (reader->caption_text.size == 0) {
        return QW_STATUS_OK;
    }
    qw_buffer_init(&decoded);
    qw_buffer_init(&collapsed);
    status = qw_html_decode_entities(&decoded, reader->caption_text.data,
                                     reader->caption_text.size);
    if (status == QW_STATUS_OK) {
        status = qw_html_collapse(&collapsed, decoded.data, decoded.size);
    }
    if (status == QW_STATUS_OK && collapsed.size > 0) {
        reader->pending_caption = qw_html_memdup_text(
            (const char *)collapsed.data, collapsed.size);
        if (reader->pending_caption == NULL) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    qw_buffer_free(&decoded);
    qw_buffer_free(&collapsed);
    reader->caption_text.size = 0;
    return status;
}

/* ----------------------------------------------------------- main read --- */

static void qw_html_reader_cleanup(QwHtmlReader *reader) {
    qw_html_block_clear(&reader->block);
    qw_html_table_clear(reader);
    qw_html_free_link_frames(reader);
    free(reader->stack);
    reader->stack = NULL;
    reader->stack_count = 0;
    reader->stack_capacity = 0;
    qw_buffer_free(&reader->title_text);
    qw_buffer_free(&reader->caption_text);
    qw_buffer_free(&reader->pre_text);
    qw_buffer_free(&reader->scratch);
    qw_html_image_reset(reader);
    free(reader->pending_caption);
    reader->pending_caption = NULL;
}

static int qw_html_read(const QwProvider *provider, QwSource *source,
                        const QwReadOptions *options, QwDocumentBuilder *builder,
                        QwReport *report) {
    QwHtmlReader reader;
    QwBuffer raw;
    QwBuffer decoded;
    QwLimits limits;
    int repair_level = QW_REPAIR_NONE;
    int status;
    size_t source_size = 0;
    size_t unclosed = 0;

    (void)provider;
    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
        repair_level = options->repair_level;
    }
    qw_limits_apply_defaults(&limits);

    memset(&reader, 0, sizeof(reader));
    reader.builder = builder;
    reader.arena = qw_document_builder_arena(builder);
    reader.section = NULL;
    reader.report = report;
    reader.options = options;
    reader.limits = limits;
    reader.table.cell_element = (size_t)-1;
    reader.table.row_element = (size_t)-1;
    qw_buffer_init(&reader.title_text);
    qw_buffer_init(&reader.caption_text);
    qw_buffer_init(&reader.pre_text);
    qw_buffer_init(&reader.scratch);
    qw_html_block_clear(&reader.block);

    qw_buffer_init(&raw);
    qw_buffer_init(&decoded);
    status = qw_text_read_source(source, options, &raw, report, "html");
    if (status == QW_STATUS_OK) {
        source_size = raw.size;
        status = qw_text_decode_utf8(raw.data, raw.size, repair_level, &decoded,
                                     report, "html");
    }
    qw_buffer_free(&raw);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&decoded);
        qw_html_reader_cleanup(&reader);
        return status;
    }
    decoded.size = qw_text_normalize_newlines(decoded.data, decoded.size);
    reader.cursor.data = decoded.data;
    reader.cursor.size = decoded.size;
    reader.cursor.position = 0;
    reader.cursor.truncated = 0;

    reader.section = qw_builder_add_flow_section(builder);
    if (reader.section == NULL) {
        qw_buffer_free(&decoded);
        qw_html_reader_cleanup(&reader);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    (void)qw_document_builder_set_provenance_confidence(builder, 0.95, 1);
    (void)qw_document_builder_add_provenance_range(
        builder, 0, (uint64_t)source_size);

    for (;;) {
        reader.token_count++;
        if (reader.token_count % QW_HTML_TOKEN_CANCEL_INTERVAL == 0 &&
            options != NULL && options->cancel != NULL &&
            options->cancel(options->cancel_context) != 0) {
            status = QW_STATUS_ERR_CANCELLED;
            break;
        }
        if (!qw_html_next_token(&reader.cursor, &reader.token)) {
            break;
        }
        switch (reader.token.type) {
        case QW_HTML_TOKEN_TEXT:
            status = qw_html_append_text(
                &reader, (const uint8_t *)reader.token.text,
                reader.token.text_length);
            break;
        case QW_HTML_TOKEN_START:
            status = qw_html_on_start_tag(&reader, &reader.token);
            if (status == QW_STATUS_OK && !reader.suppress_push) {
                status = qw_html_push_element(&reader, &reader.pending_element);
                if (status == QW_STATUS_OK && reader.token.self_closing) {
                    status = qw_html_close_tag(&reader, reader.token.tag);
                }
            }
            break;
        case QW_HTML_TOKEN_END:
            status = qw_html_on_end_tag(&reader, &reader.token);
            break;
        case QW_HTML_TOKEN_COMMENT:
        case QW_HTML_TOKEN_DECLARATION:
        default:
            status = QW_STATUS_OK;
            break;
        }
        if (status != QW_STATUS_OK) {
            break;
        }
    }

    if (status == QW_STATUS_OK) {
        while (reader.stack_count > 0) {
            status =
                qw_html_close_element(&reader, reader.stack_count - 1u);
            if (status != QW_STATUS_OK) {
                break;
            }
            unclosed++;
        }
    }
    if (status == QW_STATUS_OK) {
        status = qw_html_flush_block(&reader);
    }
    if (status == QW_STATUS_OK && unclosed > 0) {
        char detail[128];
        snprintf(detail, sizeof(detail),
                 "%lu unclosed element(s) closed at end of input",
                 (unsigned long)unclosed);
        qw_html_warn(&reader, "html/unclosed_tag", detail, NULL);
        qw_html_add_repair(&reader, QW_REPAIR_R1, QW_DAMAGE_STRUCTURE,
                           "html/close_unclosed_tags", detail, 1.0);
    }
    if (status == QW_STATUS_OK && reader.cursor.truncated) {
        char detail[128];
        snprintf(detail, sizeof(detail),
                 "salvaged the %lu block(s) parsed before the truncation",
                 (unsigned long)reader.blocks_emitted);
        qw_html_warn(&reader, "html/truncated",
                     "the input ends inside a tag or comment; the partial "
                     "markup was discarded",
                     NULL);
        qw_html_add_repair(&reader, QW_REPAIR_R2, QW_DAMAGE_TRUNCATED,
                           "html/salvage_truncated", detail, 1.0);
    }
    if (status == QW_STATUS_OK && report != NULL) {
        qw_report_metrics(report)->bytes_read = source_size;
    }
    qw_html_reader_cleanup(&reader);
    qw_buffer_free(&decoded);
    return status;
}

/* ------------------------------------------------------------ descriptor -- */

static const char *const qw_html_targets[] = {"html"};

static const QwProvider qw_html_provider_descriptor = {
    "html",
    "1",
    qw_html_formats,
    1,
    qw_html_extensions,
    3,
    {QW_VIEW_MASK(QW_VIEW_FLOW), QW_TIER_T1, QW_QUALITY_A,
     QW_REPAIR_MASK_R1 | QW_REPAIR_MASK_R2, qw_html_read},
    {qw_html_targets, 1, QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_VIEW_MASK(QW_VIEW_FLOW),
     QW_FEATURE_TEXT | QW_FEATURE_STYLE | QW_FEATURE_TABLE | QW_FEATURE_IMAGE |
         QW_FEATURE_LINK | QW_FEATURE_METADATA,
     QW_TIER_T1, QW_QUALITY_A, qw_html_write},
    {0, 0, 0, 0, 0, 0, 0},
    {"corpus/quirewise-txt/html@1.0", qw_html_oracles, 2, "reports/quirewise-txt/html.json"},
    qw_html_magic,
    sizeof(qw_html_magic) / sizeof(qw_html_magic[0])};

const QwProvider *quirewise_html_provider(void) {
    return &qw_html_provider_descriptor;
}

QwStatus quirewise_html_register(QwError *error) {
    return qw_registry_register(&qw_html_provider_descriptor, error);
}
