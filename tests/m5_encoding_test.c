#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/txt/m5_encoding.h"
#include "quirewise/txt/txt.h"

#ifndef QWTXT_FIXTURE_DIR
#define QWTXT_FIXTURE_DIR "tests/fixtures"
#endif

static int checks, failures;
#define CHECK(c, msg) do { ++checks; if (!(c)) { ++failures; fprintf(stderr, "m5_encoding_test: %s\n", msg); } } while (0)

static uint8_t *load(const char *name, size_t *size) {
    char path[1024];
    FILE *file;
    long length;
    uint8_t *data;
    snprintf(path, sizeof(path), "%s/%s", QWTXT_FIXTURE_DIR, name);
    file = fopen(path, "rb");
    if (file == NULL || fseek(file, 0L, SEEK_END) != 0) return NULL;
    length = ftell(file);
    if (length < 0 || fseek(file, 0L, SEEK_SET) != 0) { fclose(file); return NULL; }
    data = (uint8_t *)malloc((size_t)length + 1u);
    if (data == NULL || fread(data, 1u, (size_t)length, file) != (size_t)length) {
        free(data); fclose(file); return NULL;
    }
    fclose(file); *size = (size_t)length; return data;
}

static QwTxtM5DecodeOptions opts(QwTxtM5Encoding hint, int replace, uint64_t limit) {
    QwTxtM5DecodeOptions o = {sizeof(o), QWTXT_M5_ENCODING_ABI_VERSION, hint, replace, limit};
    return o;
}

static int bytes_are(const QwTxtM5DecodeResult *r, const char *text) {
    size_t n = strlen(text);
    return r->size == n && r->utf8 != NULL && memcmp(r->utf8, text, n) == 0;
}

static void read_legacy_txt(const uint8_t *data, size_t size, const char *expected) {
    QwReadOptions ro;
    QwSource source;
    QwReport *report = qw_report_create();
    QwDocument *doc = NULL;
    const QwFlowView *flow = NULL;
    QwError error;
    CHECK(quirewise_txt_register_all(&error) == QW_STATUS_OK, "legacy TXT registers");
    qw_read_options_init(&ro);
    ro.format_hint = "txt";
    CHECK(qw_source_memory(data, size, &source) == QW_STATUS_OK, "decoded UTF-8 memory source");
    CHECK(qw_read(&source, &ro, &doc, report) == QW_STATUS_OK && doc != NULL,
          "old TXT provider reads pre-decoded UTF-8 without repair");
    qw_source_close(&source);
    if (doc != NULL) flow = qw_document_flow(doc);
    CHECK(flow != NULL && flow->section_count == 1u &&
              flow->sections[0].block_count == 1u &&
              flow->sections[0].blocks[0].run_count == 1u &&
              strcmp(flow->sections[0].blocks[0].runs[0].text, expected) == 0,
          "decoded text preserves intended characters and new lines through legacy reader");
    CHECK(report != NULL && qw_report_warning_count(report) == 0u,
          "predecoded input needs no legacy byte repair");
    qw_document_free(doc);
    qw_report_destroy(report);
}

int main(void) {
    static const char latin1_utf8[] = "Caf\xc3\xa9 \xc2\xb0\xc3\xbf\r\n";
    static const char utf16le_utf8[] = "- caf\xc3\xa9 \xe4\xb8\xad\xf0\x9f\x98\x80\r\n";
    QwTxtM5DecodeOptions o;
    QwTxtM5DecodeResult r;
    uint8_t *file;
    size_t file_size = 0u;
    CHECK(strcmp(qwtxt_m5_encoding_name(QWTXT_M5_ENCODING_UTF16LE), "UTF-16LE") == 0 &&
              strcmp(qwtxt_m5_status_name(QWTXT_M5_E_INVALID_ENCODING), "invalid_encoding") == 0 &&
              strcmp(qwtxt_m5_status_name((QwTxtM5Status)99), "unknown") == 0, "name queries");
    CHECK(qwtxt_m5_decode(NULL, 1u, NULL, &r) == QWTXT_M5_E_INVALID_ARGUMENT, "NULL nonempty source rejected");
    r.utf8 = (uint8_t *)1;
    CHECK(qwtxt_m5_decode(NULL, 0u, NULL, &r) == QWTXT_M5_E_INVALID_ARGUMENT && r.utf8 == NULL,
          "invalid argument clears output");
    qwtxt_m5_decode_result_clear(NULL);

    file = load("m5_utf16le.txt", &file_size);
    CHECK(file != NULL && file_size > 4u, "UTF-16LE fixture loads");
    if (file != NULL) {
        CHECK(qwtxt_m5_decode(file, file_size, NULL, &r) == QWTXT_M5_OK &&
                  r.encoding == QWTXT_M5_ENCODING_UTF16LE && r.has_bom == 1u &&
                  r.bom_bytes == 2u && r.replacement_count == 0u && r.source_bytes == file_size &&
                  bytes_are(&r, utf16le_utf8), "UTF-16LE BOM decodes to exact UTF-8 including emoji");
        if (r.utf8 != NULL) read_legacy_txt(r.utf8, r.size, "- caf\xc3\xa9 \xe4\xb8\xad\xf0\x9f\x98\x80");
        qwtxt_m5_decode_result_clear(&r);
        CHECK(r.utf8 == NULL && r.size == 0u, "clear releases and zeroes result");
        free(file);
    }

    file = load("m5_latin1.txt", &file_size);
    if (file != NULL) {
        CHECK(qwtxt_m5_decode(file, file_size, NULL, &r) == QWTXT_M5_E_INVALID_ENCODING &&
                  r.encoding == QWTXT_M5_ENCODING_UTF8 && r.error_offset == 3u &&
                  r.utf8 == NULL && r.size == 0u, "Latin-1 bytes are not guessed as UTF-8");
        o = opts(QWTXT_M5_ENCODING_LATIN1, 0, 0u);
        CHECK(qwtxt_m5_decode(file, file_size, &o, &r) == QWTXT_M5_OK &&
                  r.encoding == QWTXT_M5_ENCODING_LATIN1 && r.has_bom == 0u &&
                  r.replacement_count == 0u && bytes_are(&r, latin1_utf8),
              "explicit ISO-8859-1 decodes every byte predictably");
        if (r.utf8 != NULL) read_legacy_txt(r.utf8, r.size, "Caf\xc3\xa9 \xc2\xb0\xc3\xbf");
        qwtxt_m5_decode_result_clear(&r);
        free(file);
    }

    file = load("m5_plain.txt", &file_size);
    if (file != NULL) {
        CHECK(qwtxt_m5_decode(file, file_size, NULL, &r) == QWTXT_M5_OK &&
                  r.encoding == QWTXT_M5_ENCODING_UTF8 && r.bom_bytes == 3u &&
                  r.utf8 != NULL && r.size == file_size - 3u &&
                  memcmp(r.utf8, file + 3u, r.size) == 0, "UTF-8 BOM stripped, payload exact");
        qwtxt_m5_decode_result_clear(&r);
        free(file);
    }

    {
        static const uint8_t bad_utf8[] = {'A', 0xC3, '(', 0xC0, 0xAF, 0xF0, 0x9F, 0x98};
        static const uint8_t be[] = {0x00, 'A', 0xD8, 0x3D, 0xDE, 0x00};
        static const uint8_t lone[] = {0xFF, 0xFE, 0x00, 0xD8, 'A', 0x00};
        static const uint8_t odd[] = {0xFF, 0xFE, 'A', 0x00, 'B'};
        static const uint8_t nul[] = {'A', 0u, 'B', 0xC4, 0x91};
        CHECK(qwtxt_m5_decode(bad_utf8, sizeof(bad_utf8), NULL, &r) ==
                  QWTXT_M5_E_INVALID_ENCODING && r.error_offset == 1u,
              "UTF-8 strict rejection reports offending byte offset");
        o = opts(QWTXT_M5_ENCODING_UNKNOWN, 1, 0u);
        CHECK(qwtxt_m5_decode(bad_utf8, sizeof(bad_utf8), &o, &r) == QWTXT_M5_OK &&
                  r.replacement_count == 4u && r.error_offset == 1u &&
                  bytes_are(&r, "A\xef\xbf\xbd(\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd"),
              "UTF-8 replacement is explicit per maximal invalid subpart");
        qwtxt_m5_decode_result_clear(&r);
        o = opts(QWTXT_M5_ENCODING_UTF16BE, 0, 0u);
        CHECK(qwtxt_m5_decode(be, sizeof(be), &o, &r) == QWTXT_M5_OK &&
                  r.has_bom == 0u && r.encoding == QWTXT_M5_ENCODING_UTF16BE &&
                  bytes_are(&r, "A\xf0\x9f\x98\x80"), "explicit UTF-16BE pairs surrogate scalars");
        qwtxt_m5_decode_result_clear(&r);
        o = opts(QWTXT_M5_ENCODING_UNKNOWN, 0, 0u);
        CHECK(qwtxt_m5_decode(lone, sizeof(lone), &o, &r) == QWTXT_M5_E_INVALID_ENCODING &&
                  r.error_offset == 2u, "lone UTF-16 high surrogate rejected with source offset");
        o.allow_replacement = 1;
        CHECK(qwtxt_m5_decode(lone, sizeof(lone), &o, &r) == QWTXT_M5_OK &&
                  r.replacement_count == 1u && bytes_are(&r, "\xef\xbf\xbd" "A"),
              "lone surrogate becomes one U+FFFD, following scalar continues");
        qwtxt_m5_decode_result_clear(&r);
        CHECK(qwtxt_m5_decode(odd, sizeof(odd), &o, &r) == QWTXT_M5_OK &&
                  r.replacement_count == 1u && r.error_offset == 4u &&
                  bytes_are(&r, "A\xef\xbf\xbd"), "odd UTF-16 trailing byte diagnosed as replacement");
        qwtxt_m5_decode_result_clear(&r);
        CHECK(qwtxt_m5_decode(nul, sizeof(nul), &o, &r) == QWTXT_M5_OK &&
                  r.size == 5u && r.utf8[1] == 0u && r.utf8[2] == 'B' &&
                  r.utf8[3] == 0xC4u && r.utf8[4] == 0x91u,
              "embedded NUL is not stripped");
        qwtxt_m5_decode_result_clear(&r);
        o = opts(QWTXT_M5_ENCODING_UNKNOWN, 0, 4u);
        CHECK(qwtxt_m5_decode(nul, sizeof(nul), &o, &r) == QWTXT_M5_E_RESOURCE_LIMIT &&
                  r.utf8 == NULL, "output byte budget fails closed");
        o = opts((QwTxtM5Encoding)99, 0, 0u);
        CHECK(qwtxt_m5_decode(nul, sizeof(nul), &o, &r) == QWTXT_M5_E_UNSUPPORTED_ENCODING,
              "unknown numeric encoding rejected");
        o = opts(QWTXT_M5_ENCODING_UNKNOWN, 0, 0u);
        o.abi_version = 99u;
        CHECK(qwtxt_m5_decode(nul, sizeof(nul), &o, &r) == QWTXT_M5_E_INVALID_ARGUMENT,
              "options ABI validated");
    }
    printf("m5_encoding_test: checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
