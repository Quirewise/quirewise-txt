#ifndef QUIREWISE_TEXT_TEXT_H
#define QUIREWISE_TEXT_TEXT_H

/*
 * Quirewise::Text - markup-language readers for the v0.4 contract.
 *
 * The implementation bridges the restored v0.3 text converters. Those
 * converters translate their source markup to Markdown or HTML; this provider
 * feeds that intermediate document through the v0.4 Markdown/HTML readers and
 * copies the resulting Flow view into the caller's builder. It is a T2/B
 * read-only provider.
 */

#include "quirewise/core/core.h"

#ifdef __cplusplus
extern "C" {
#endif

QW_API const QwProvider *quirewise_text_provider(void);
QW_API QwStatus quirewise_text_register(QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_TEXT_TEXT_H */
