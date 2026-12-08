#ifndef QUIREWISE_TXT_TXT_H
#define QUIREWISE_TXT_TXT_H

/*
 * Quirewise::Txt - the text-family providers of the v0.4 contract.
 *
 * Providers in this package:
 *   txt       plain text          read T1/A + write T1/A (repair R1/R2)
 *   html      HTML 4/5 subset     read T1/A + write T1/A (repair R1/R2)
 *   markdown  Markdown subset     read T1/A + write T1/A (repair R1/R2)
 *
 * Every provider is a static descriptor registered by the composition root.
 * The package has no third-party runtime dependency.
 */

#include "quirewise/core/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Plain text. */
QW_API const QwProvider *quirewise_txt_provider(void);
QW_API QwStatus quirewise_txt_register(QwError *error);

/* HTML (UTF-8, entities, headings, paragraphs, lists, tables, figures, inline
 * styles and links). Read/write tier T1, quality A, repair R1/R2. */
QW_API const QwProvider *quirewise_html_provider(void);
QW_API QwStatus quirewise_html_register(QwError *error);

/* Markdown (ATX/setext headings, lists, fenced code, blockquotes, GFM tables,
 * emphasis, links and images). Read/write tier T1, quality A, repair R1/R2. */
QW_API const QwProvider *quirewise_markdown_provider(void);
QW_API QwStatus quirewise_markdown_register(QwError *error);

/* Registers every provider in the package. Idempotent. */
QW_API QwStatus quirewise_txt_register_all(QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_TXT_TXT_H */
