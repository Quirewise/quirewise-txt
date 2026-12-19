#ifndef QUIREWISE_TXT_TXT_FORMAT_INTERNAL_H
#define QUIREWISE_TXT_TXT_FORMAT_INTERNAL_H

#include "../../core/layout_document.h"
#include "../../core/format_registry.h"

#ifndef QUIREWISE_TXT_STANDALONE_PLAIN_TEXT_PARSER
extern const QwFormatDescriptor qwtxt_format_txt;
#endif

int qwtxt_txt_format_open_layout(const void *data,
                              size_t size,
                              QwInputFormat input_format,
                              const QwLegacyConvertOptions *options,
                              QwLayoutDocument *out_document,
                              QwConvertReport *report);

#ifdef QUIREWISE_TXT_STANDALONE_PLAIN_TEXT_PARSER
int qwtxt_txt_native_probe(const void *data, size_t size);
#endif

#endif
