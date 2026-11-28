#ifndef QUIREWISE_TXT_TEXT_READER_H
#define QUIREWISE_TXT_TEXT_READER_H

#include <stddef.h>

/* Normalized text-converter statuses used by the internal reader. */
#define QWTEXT_READER_OK 0
#define QWTEXT_READER_INVALID_ARGUMENT 1
#define QWTEXT_READER_OUT_OF_MEMORY 2
#define QWTEXT_READER_FORMAT_ERROR 3
#define QWTEXT_READER_UNSUPPORTED 4
#define QWTEXT_READER_RESOURCE_LIMIT 5
#define QWTEXT_READER_ENCODING_ERROR 6

typedef struct QwTextReaderResult {
    char *output;        /* malloc-owned Markdown or HTML fragment */
    size_t output_size;
    int output_is_html;
    char *title;         /* optional, malloc-owned */
    size_t title_size;
    int omitted_images;
    int skipped_constructs;
    int dropped_links;
    int unsupported_macros;
} QwTextReaderResult;

int qwtext_reader_convert(const void *data, size_t size, const char *format,
                          QwTextReaderResult *out_result);
void qwtext_reader_result_free(QwTextReaderResult *result);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_TEXT_READER_H */


