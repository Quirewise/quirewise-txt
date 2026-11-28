#ifndef QUIREWISE_TXT_RTF_PICTURE_PARSER_H
#define QUIREWISE_TXT_RTF_PICTURE_PARSER_H

#include "../../core/text_buffer.h"

#include <stddef.h>
#include <stdint.h>

int qwtxt_rtf_picture_group_probe(const uint8_t *data, size_t size);
int qwtxt_rtf_picture_group_parse(const uint8_t *data,
                               size_t size,
                               size_t *consumed,
                               QwTxtBuffer *html,
                               int *rendered);

#endif
