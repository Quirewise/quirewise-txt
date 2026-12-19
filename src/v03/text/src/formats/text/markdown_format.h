#ifndef QUIREWISE_TXT_MARKDOWN_FORMAT_INTERNAL_H
#define QUIREWISE_TXT_MARKDOWN_FORMAT_INTERNAL_H

#include "../../core/layout_document.h"
#include "../../core/format_registry.h"

extern const QwFormatDescriptor qwtxt_format_markdown;

int qwtxt_markdown_format_open_layout(const void *data,
                                   size_t size,
                                   QwInputFormat input_format,
                                   const QwLegacyConvertOptions *options,
                                   QwLayoutDocument *out_document,
                                   QwConvertReport *report);

#endif
