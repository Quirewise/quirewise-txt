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

/* Defines Document, Block and Run custom types. */
QWTXT_M5_IR_API QwirStatus qwtxt_m5_ir_register_dialect(
    QwirContext *context, QwtxtM5IrIds *out_ids);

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

#ifdef __cplusplus
}
#endif
#endif
