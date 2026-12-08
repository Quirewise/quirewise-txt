#include "quirewise/txt/txt.h"

/*
 * Registers the whole text family. Kept in a separate translation unit so the
 * composition root performs exactly one registration call per package and the
 * provider implementations stay independent.
 */
QwStatus quirewise_txt_register_all(QwError *error) {
    int status;
    status = quirewise_txt_register(error);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = quirewise_html_register(error);
    if (status != QW_STATUS_OK) {
        return status;
    }
    return quirewise_markdown_register(error);
}
