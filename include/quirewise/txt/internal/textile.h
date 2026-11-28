#ifndef QUIREWISE_TXT_TEXTILE_H
#define QUIREWISE_TXT_TEXTILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QW_TEXTILE_ABI_VERSION 1

typedef enum QwTxtileStatus {
    QW_TEXTILE_OK = 0,
    QW_TEXTILE_ERR_INVALID_ARGUMENT = 1,
    QW_TEXTILE_ERR_OUT_OF_MEMORY = 2,
    QW_TEXTILE_ERR_RESOURCE_LIMIT = 3
} QwTxtileStatus;

typedef struct QwTxtileDocument {
    char *markdown; /* NUL-terminated UTF-8 Markdown, owned by this structure */
    size_t markdown_size; /* Byte count excluding the trailing NUL */
    int omitted_images;
    int dropped_unsafe_links;
} QwTxtileDocument;

/*! Return the ABI version compiled into the installed text package. */
int qwtxt_textile_abi_version(void);

/* Parse the supported Textile subset into Markdown. The input is borrowed. */
QwTxtileStatus qwtxt_textile_parse_markdown(const void *data, size_t size,
                                         QwTxtileDocument *out_document);
/*! Release a document returned by the parser; NULL is accepted. */
void qwtxt_textile_document_free(QwTxtileDocument *document);
/*! Return a static human-readable name for a status code. */
const char *qwtxt_textile_status_string(QwTxtileStatus status);

#ifdef __cplusplus
}
#endif

#endif
