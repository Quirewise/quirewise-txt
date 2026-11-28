/*
 * The only translation unit that includes the restored v0.3 text headers.
 */

#include <stdlib.h>
#include <string.h>

#include "quirewise/txt/internal/asciidoc.h"
#include "quirewise/txt/internal/latex.h"
#include "quirewise/txt/internal/man.h"
#include "quirewise/txt/internal/mediawiki.h"
#include "quirewise/txt/internal/org.h"
#include "quirewise/txt/internal/rst.h"
#include "quirewise/txt/internal/rtf.h"
#include "quirewise/txt/internal/textile.h"
#include "quirewise/txt/internal/typst.h"

#include "text_reader.h"

static int qwtext_reader_norm(int status, int ok, int oom, int resource,
                              int encoding, int unsupported, int format) {
    if (status == ok) {
        return QWTEXT_READER_OK;
    }
    if (status == oom) {
        return QWTEXT_READER_OUT_OF_MEMORY;
    }
    if (status == resource) {
        return QWTEXT_READER_RESOURCE_LIMIT;
    }
    if (status == encoding) {
        return QWTEXT_READER_ENCODING_ERROR;
    }
    if (status == unsupported) {
        return QWTEXT_READER_UNSUPPORTED;
    }
    if (status == format) {
        return QWTEXT_READER_FORMAT_ERROR;
    }
    return QWTEXT_READER_FORMAT_ERROR;
}

static int qwtext_reader_copy(QwTextReaderResult *out, const char *text,
                              size_t size, const char *title,
                              size_t title_size, int is_html) {
    memset(out, 0, sizeof(*out));
    out->output = (char *)malloc(size + 1u);
    if (out->output == NULL) {
        return QWTEXT_READER_OUT_OF_MEMORY;
    }
    if (size > 0u && text != NULL) {
        memcpy(out->output, text, size);
    }
    out->output[size] = '\0';
    out->output_size = size;
    out->output_is_html = is_html;
    if (title != NULL && title_size > 0u) {
        out->title = (char *)malloc(title_size + 1u);
        if (out->title == NULL) {
            free(out->output);
            memset(out, 0, sizeof(*out));
            return QWTEXT_READER_OUT_OF_MEMORY;
        }
        memcpy(out->title, title, title_size);
        out->title[title_size] = '\0';
        out->title_size = title_size;
    }
    return QWTEXT_READER_OK;
}

int qwtext_reader_convert(const void *data, size_t size, const char *format,
                          QwTextReaderResult *out_result) {
    if (data == NULL || size == 0u || format == NULL || out_result == NULL) {
        return QWTEXT_READER_INVALID_ARGUMENT;
    }
    memset(out_result, 0, sizeof(*out_result));

    if (strcmp(format, "rtf") == 0) {
        QwRtfDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_rtf_parse_html(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_RTF_OK,
                                        QW_RTF_ERR_OUT_OF_MEMORY,
                                        QW_RTF_ERR_RESOURCE_LIMIT,
                                        QW_RTF_ERR_ENCODING,
                                        QW_RTF_ERR_UNSUPPORTED,
                                        QW_RTF_ERR_FORMAT);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_rtf_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.html,
                                        document.html_size, NULL, 0u, 1);
        out_result->omitted_images = document.omitted_picture;
        out_result->skipped_constructs =
            document.saw_object + document.saw_header_footer +
            document.saw_footnote;
        qwtxt_rtf_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "man") == 0) {
        QwManDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_man_parse_html(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_MAN_OK,
                                        QW_MAN_ERR_OUT_OF_MEMORY,
                                        QW_MAN_ERR_RESOURCE_LIMIT,
                                        QW_MAN_ERR_INVALID_UTF8, -1,
                                        QW_MAN_ERR_FORMAT);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_man_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.html_utf8,
                                        document.html_size, NULL, 0u, 1);
        out_result->unsupported_macros = document.skipped_unsupported_macros;
        qwtxt_man_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "asciidoc") == 0) {
        QwAsciiDocDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_asciidoc_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_ASCIIDOC_OK,
                                        QW_ASCIIDOC_ERR_OUT_OF_MEMORY,
                                        QW_ASCIIDOC_ERR_RESOURCE_LIMIT,
                                        QW_ASCIIDOC_ERR_INVALID_UTF8, -1, -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_asciidoc_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, NULL, 0u, 0);
        out_result->omitted_images = document.omitted_images;
        out_result->skipped_constructs =
            document.skipped_directives + document.skipped_passthrough;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_asciidoc_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "latex") == 0) {
        QwLatexDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_latex_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_LATEX_OK,
                                        QW_LATEX_ERR_OUT_OF_MEMORY,
                                        QW_LATEX_ERR_RESOURCE_LIMIT,
                                        QW_LATEX_ERR_INVALID_UTF8, -1, -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_latex_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, document.title,
                                        document.title_size, 0);
        out_result->omitted_images = document.omitted_images;
        out_result->skipped_constructs =
            document.skipped_commands + document.omitted_tables +
            document.omitted_figures + document.reduced_math;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_latex_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "org") == 0) {
        QwOrgDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_org_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_ORG_OK,
                                        QW_ORG_ERR_OUT_OF_MEMORY,
                                        QW_ORG_ERR_RESOURCE_LIMIT, -1, -1, -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_org_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, NULL, 0u, 0);
        out_result->skipped_constructs = document.omitted_export_blocks;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_org_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "rst") == 0) {
        QwRstDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_rst_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_RST_OK,
                                        QW_RST_ERR_OUT_OF_MEMORY,
                                        QW_RST_ERR_RESOURCE_LIMIT, -1, -1, -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_rst_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, NULL, 0u, 0);
        out_result->omitted_images = document.omitted_images;
        out_result->skipped_constructs = document.ignored_directives;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_rst_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "textile") == 0) {
        QwTxtileDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_textile_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_TEXTILE_OK,
                                        QW_TEXTILE_ERR_OUT_OF_MEMORY,
                                        QW_TEXTILE_ERR_RESOURCE_LIMIT, -1, -1,
                                        -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_textile_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, NULL, 0u, 0);
        out_result->omitted_images = document.omitted_images;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_textile_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "typst") == 0) {
        QwTypstDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_typst_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_TYPST_OK,
                                        QW_TYPST_ERR_OUT_OF_MEMORY,
                                        QW_TYPST_ERR_RESOURCE_LIMIT,
                                        QW_TYPST_ERR_INVALID_UTF8, -1, -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_typst_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, NULL, 0u, 0);
        out_result->omitted_images = document.omitted_images;
        out_result->skipped_constructs =
            document.skipped_code_expressions + document.reduced_math;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_typst_document_free(&document);
        return normalized;
    }
    if (strcmp(format, "mediawiki") == 0) {
        QwMediaWikiDocument document;
        int status;
        int normalized;
        memset(&document, 0, sizeof(document));
        status = (int)qwtxt_mediawiki_parse_markdown(data, size, &document);
        normalized = qwtext_reader_norm(status, QW_MEDIAWIKI_OK,
                                        QW_MEDIAWIKI_ERR_OUT_OF_MEMORY,
                                        QW_MEDIAWIKI_ERR_RESOURCE_LIMIT, -1,
                                        -1, -1);
        if (normalized != QWTEXT_READER_OK) {
            qwtxt_mediawiki_document_free(&document);
            return normalized;
        }
        normalized = qwtext_reader_copy(out_result, document.markdown,
                                        document.markdown_size, NULL, 0u, 0);
        out_result->omitted_images = document.omitted_media;
        out_result->dropped_links = document.dropped_unsafe_links;
        qwtxt_mediawiki_document_free(&document);
        return normalized;
    }
    return QWTEXT_READER_UNSUPPORTED;
}

void qwtext_reader_result_free(QwTextReaderResult *result) {
    if (result == NULL) {
        return;
    }
    free(result->output);
    free(result->title);
    memset(result, 0, sizeof(*result));
}

