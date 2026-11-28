#ifndef QUIREWISE_TXT_TEXT_INTERNAL_H
#define QUIREWISE_TXT_TEXT_INTERNAL_H

/*
 * Private helpers shared by the text-family providers. Not installed.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/core/core.h"

/* Writer entry points for the text family (Flow view). */
int qw_html_write(const QwProvider *provider, const QwDocument *document,
                  const QwWriteOptions *options, QwSink *sink,
                  QwReport *report);
int qw_markdown_write(const QwProvider *provider, const QwDocument *document,
                      const QwWriteOptions *options, QwSink *sink,
                      QwReport *report);

/* Reads the whole source, enforcing QwReadOptions.limits and mapping core
 * errors into the report. `domain` is used in error codes (e.g. "html"). */
int qw_text_read_source(QwSource *source, const QwReadOptions *options,
                        QwBuffer *out, QwReport *report, const char *domain);

/* Strips a UTF-8 BOM, validates UTF-8 and (when repair_level >= R2) replaces
 * malformed bytes with U+FFFD, adding a warning and a repair action. */
int qw_text_decode_utf8(const uint8_t *data, size_t size, int repair_level,
                        QwBuffer *out, QwReport *report, const char *domain);

/* Normalises CRLF and lone CR to LF in place; returns the new length. */
size_t qw_text_normalize_newlines(uint8_t *data, size_t size);

/* Appends one Unicode code point as UTF-8. Returns 0 on success. */
int qw_text_append_codepoint(QwBuffer *out, uint32_t codepoint);

/* Decodes one HTML entity whose name (without '&' and ';') is [name, name+n):
 * named entities (&amp; &lt; &gt; &quot; &apos; &nbsp; …) and numeric forms
 * (#123, #x1F600). Unknown entities are appended verbatim (including '&').
 * Returns 0 on success. */
int qw_text_decode_entity(QwBuffer *out, const char *name, size_t length);

/* Convenience: adds a paragraph block with a single run whose text is copied
 * into the document arena. Returns NULL on failure. */
QwBlock *qw_text_add_paragraph(QwDocumentBuilder *builder, QwSection *section,
                               const char *text, size_t length);

/* Convenience: adds one run to a block, copying text into the arena. */
QwRun *qw_text_add_run(QwDocumentBuilder *builder, QwBlock *block,
                       const char *text, size_t length);

/* Shorthand for the UTF-8 replacement character bytes. */
#define QW_TEXT_REPLACEMENT "\xEF\xBF\xBD"

#endif /* QUIREWISE_TXT_TEXT_INTERNAL_H */
