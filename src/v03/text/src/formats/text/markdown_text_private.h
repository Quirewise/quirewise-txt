#ifndef MARKDOWN_TEXT_PRIVATE_H
#define MARKDOWN_TEXT_PRIVATE_H

/* Shared contracts for the absorbed v0.3 Markdown renderer: the parser keeps
 * line structure and block dispatch, this header exposes the text/escape
 * helpers used by the inline renderer. Package-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "markdown_parser.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_TXT_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_TXT_LOCAL
#endif

QW_TXT_LOCAL int markdown_append(QwTxtBuffer *buffer, const char *data,
                                 size_t size);
QW_TXT_LOCAL int markdown_entity_length(const uint8_t *data, size_t size, size_t *out_length);
QW_TXT_LOCAL int markdown_escape_html(QwTxtBuffer *buffer, const uint8_t *data, size_t size, int preserve_entities);
QW_TXT_LOCAL size_t markdown_find_unescaped(const uint8_t *data, size_t size, size_t start, uint8_t marker);
QW_TXT_LOCAL int markdown_url_safe(const uint8_t *url, size_t size);
QW_TXT_LOCAL int markdown_utf8_valid(const uint8_t *data, size_t size);

#endif /* MARKDOWN_TEXT_PRIVATE_H */
