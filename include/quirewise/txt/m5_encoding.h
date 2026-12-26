/*
 * Quirewise::TxtM5 - opt-in M5 encoding preprocessing for plain text.
 *
 * Built only with QUIREWISE_TXT_BUILD_M5_ENCODING=ON as the separate
 * Quirewise::TxtM5 target.  The released Text provider and its default
 * ABI/build are unchanged.  This pure C11 module decodes marked text into
 * UTF-8 without dropping NUL bytes or repairing UTF-16 as UTF-8.
 *
 * Detection order: UTF-8 BOM, UTF-16LE BOM, UTF-16BE BOM, then explicit
 * encoding_hint.  Unknown hint means strict UTF-8.  No locale/charset
 * guessing occurs.  Latin-1 is only decoded when explicitly requested.
 * Returned utf8 is malloc-owned and released with qwtxt_m5_decode_result_clear.
 * On failure *out is zeroed except detected/error_offset metadata, and no
 * output is retained.
 */
#ifndef QUIREWISE_TXT_M5_ENCODING_H
#define QUIREWISE_TXT_M5_ENCODING_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(QUIREWISE_TXT_M5_SHARED)
#  if defined(QUIREWISE_TXT_M5_EXPORTS)
#    define QWTXT_M5_API __declspec(dllexport)
#  else
#    define QWTXT_M5_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && defined(QUIREWISE_TXT_M5_SHARED)
#  define QWTXT_M5_API __attribute__((visibility("default")))
#else
#  define QWTXT_M5_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define QWTXT_M5_ENCODING_ABI_VERSION 1u

typedef enum QwTxtM5Encoding {
    QWTXT_M5_ENCODING_UNKNOWN = 0,
    QWTXT_M5_ENCODING_UTF8 = 1,
    QWTXT_M5_ENCODING_UTF16LE = 2,
    QWTXT_M5_ENCODING_UTF16BE = 3,
    QWTXT_M5_ENCODING_LATIN1 = 4
} QwTxtM5Encoding;

typedef enum QwTxtM5Status {
    QWTXT_M5_OK = 0,
    QWTXT_M5_E_INVALID_ARGUMENT = 1,
    QWTXT_M5_E_OUT_OF_MEMORY = 2,
    QWTXT_M5_E_INVALID_ENCODING = 3,
    QWTXT_M5_E_UNSUPPORTED_ENCODING = 4,
    QWTXT_M5_E_RESOURCE_LIMIT = 5
} QwTxtM5Status;

typedef struct QwTxtM5DecodeOptions {
    uint32_t struct_size;
    uint32_t abi_version;
    QwTxtM5Encoding encoding_hint; /* used only when no recognized BOM */
    int allow_replacement;         /* replace malformed units with U+FFFD */
    uint64_t max_output_bytes;     /* 0 = unlimited */
} QwTxtM5DecodeOptions;

typedef struct QwTxtM5DecodeResult {
    QwTxtM5Encoding encoding;
    uint32_t has_bom;
    uint64_t source_bytes;
    uint64_t bom_bytes;
    uint64_t replacement_count;
    uint64_t error_offset; /* source byte/code-unit offset on failure */
    uint8_t *utf8;
    size_t size;
} QwTxtM5DecodeResult;

QWTXT_M5_API const char *qwtxt_m5_encoding_name(QwTxtM5Encoding encoding);
QWTXT_M5_API const char *qwtxt_m5_status_name(QwTxtM5Status status);
QWTXT_M5_API QwTxtM5Status qwtxt_m5_decode(
    const uint8_t *source, size_t size, const QwTxtM5DecodeOptions *options,
    QwTxtM5DecodeResult *out);
QWTXT_M5_API void qwtxt_m5_decode_result_clear(QwTxtM5DecodeResult *result);

#ifdef __cplusplus
}
#endif
#endif
