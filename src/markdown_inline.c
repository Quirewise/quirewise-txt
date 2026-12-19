/* Markdown inline parsing: emphasis, code spans, links, images, autolinks,
 * entities and escapes, producing positioned runs for the block emitter. */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "markdown_private.h"

/* -------------------------------------------------------- inline parser --- */

QW_TXT_LOCAL void qw_md_inline_init(QwMdInline *inline_text) {
    qw_buffer_init(&inline_text->texts);
    qw_buffer_init(&inline_text->hrefs);
    inline_text->runs = NULL;
    inline_text->run_count = 0;
    inline_text->run_capacity = 0;
}

QW_TXT_LOCAL void qw_md_inline_free(QwMdInline *inline_text) {
    qw_buffer_free(&inline_text->texts);
    qw_buffer_free(&inline_text->hrefs);
    free(inline_text->runs);
    inline_text->runs = NULL;
    inline_text->run_count = 0;
    inline_text->run_capacity = 0;
}

static int qw_md_inline_new_run(QwMdInline *inline_text, uint32_t flags,
                                int is_image, const char *href,
                                size_t href_length, size_t *out_index) {
    QwMdRunSpec *items;
    QwMdRunSpec *spec;
    size_t capacity;
    size_t index;

    if (inline_text->run_count == inline_text->run_capacity) {
        capacity = inline_text->run_capacity == 0
                       ? 8u
                       : inline_text->run_capacity * 2u;
        items = (QwMdRunSpec *)realloc(
            inline_text->runs, capacity * sizeof(QwMdRunSpec));
        if (items == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        inline_text->runs = items;
        inline_text->run_capacity = capacity;
    }
    index = inline_text->run_count++;
    spec = &inline_text->runs[index];
    memset(spec, 0, sizeof(*spec));
    spec->text_offset = inline_text->texts.size;
    spec->flags = flags;
    spec->is_image = is_image;
    if (href != NULL && href_length > 0) {
        spec->has_href = 1;
        spec->href_offset = inline_text->hrefs.size;
        spec->href_length = href_length;
        if (qw_buffer_append(&inline_text->hrefs, href, href_length) !=
            QW_STATUS_OK) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    *out_index = index;
    return QW_STATUS_OK;
}

static int qw_md_inline_append(QwMdInline *inline_text, size_t *current,
                               uint32_t flags, int is_image, const char *href,
                               size_t href_length, const char *text,
                               size_t length) {
    size_t index = 0;
    int status;
    if (length == 0) {
        return QW_STATUS_OK;
    }
    if (*current == SIZE_MAX) {
        status = qw_md_inline_new_run(inline_text, flags, is_image, href,
                                      href_length, &index);
        if (status != QW_STATUS_OK) {
            return status;
        }
        *current = index;
    }
    if (qw_buffer_append(&inline_text->texts, text, length) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    inline_text->runs[*current].text_length += length;
    return QW_STATUS_OK;
}

static int qw_md_inline_add_span(QwMdInline *inline_text, uint32_t flags,
                                 int is_image, const char *href,
                                 size_t href_length, const char *text,
                                 size_t length) {
    size_t index = 0;
    int status = qw_md_inline_new_run(inline_text, flags, is_image, href,
                                      href_length, &index);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (length > 0 &&
        qw_buffer_append(&inline_text->texts, text, length) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    inline_text->runs[index].text_length = length;
    return QW_STATUS_OK;
}

static int qw_md_code_span(const char *text, size_t length, size_t start,
                           size_t *out_content, size_t *out_length,
                           size_t *out_end) {
    size_t run = 1;
    size_t index;
    while (start + run < length && text[start + run] == '`') {
        run++;
    }
    index = start + run;
    while (index < length) {
        if (text[index] == '`') {
            size_t close_run = 1;
            while (index + close_run < length &&
                   text[index + close_run] == '`') {
                close_run++;
            }
            if (close_run == run) {
                *out_content = start + run;
                *out_length = index - (start + run);
                *out_end = index + run;
                return 1;
            }
            index += close_run;
        } else {
            index++;
        }
    }
    return 0;
}

static int qw_md_autolink(const char *text, size_t length, size_t start,
                          size_t *out_url, size_t *out_end) {
    size_t index = start + 1;
    size_t begin = index;
    while (index < length) {
        char character = text[index];
        if (character == '>') {
            break;
        }
        if (character == ' ' || character == '\t' || character == '\n') {
            return 0;
        }
        index++;
    }
    if (index >= length || index == begin) {
        return 0;
    }
    if (!((index - begin >= 7u && memcmp(text + begin, "http://", 7u) == 0) ||
          (index - begin >= 8u && memcmp(text + begin, "https://", 8u) == 0))) {
        return 0;
    }
    *out_url = begin;
    *out_end = index + 1;
    return 1;
}

static int qw_md_link(const char *text, size_t length, size_t open_bracket,
                      size_t *out_text, size_t *out_text_length,
                      size_t *out_url, size_t *out_url_length,
                      size_t *out_end) {
    size_t close = 0;
    size_t index;
    size_t url_start;
    size_t url_length;
    int found = 0;

    if (text[open_bracket] != '[') {
        return 0;
    }
    index = open_bracket + 1;
    while (index < length) {
        char character = text[index];
        if (character == '\\' && index + 1 < length) {
            index += 2;
            continue;
        }
        if (character == ']') {
            close = index;
            found = 1;
            break;
        }
        if (character == '[') {
            return 0;
        }
        index++;
    }
    if (!found || close + 1 >= length || text[close + 1] != '(') {
        return 0;
    }
    index = close + 2;
    while (index < length && qw_md_is_space(text[index])) {
        index++;
    }
    url_start = index;
    while (index < length && !qw_md_is_space(text[index]) &&
           text[index] != ')') {
        if (text[index] == '\\' && index + 1 < length) {
            index += 2;
        } else {
            index++;
        }
    }
    url_length = index - url_start;
    while (index < length && qw_md_is_space(text[index])) {
        index++;
    }
    if (index < length &&
        (text[index] == '"' || text[index] == '\'')) {
        char quote = text[index];
        index++;
        while (index < length && text[index] != quote) {
            if (text[index] == '\\' && index + 1 < length) {
                index += 2;
            } else {
                index++;
            }
        }
        if (index >= length) {
            return 0;
        }
        index++;
        while (index < length && qw_md_is_space(text[index])) {
            index++;
        }
    }
    if (index >= length || text[index] != ')') {
        return 0;
    }
    *out_text = open_bracket + 1;
    *out_text_length = close - (open_bracket + 1);
    *out_url = url_start;
    *out_url_length = url_length;
    *out_end = index + 1;
    return 1;
}

static int qw_md_emphasis_opener(const char *text, size_t length, size_t index,
                                 char character, size_t count) {
    if (index + count >= length) {
        return 0;
    }
    if (qw_md_is_space(text[index + count]) || text[index + count] == '\n') {
        return 0;
    }
    if (character == '_' && index > 0 && qw_md_is_alnum(text[index - 1])) {
        return 0;
    }
    return 1;
}

static int qw_md_find_closer(const char *text, size_t length, size_t from,
                             char character, size_t count,
                             size_t *out_index) {
    size_t index = from;
    while (index + count <= length) {
        size_t run = 0;
        if (text[index] == '\\' && index + 1 < length) {
            index += 2;
            continue;
        }
        if (text[index] != character) {
            index++;
            continue;
        }
        while (index + run < length && text[index + run] == character) {
            run++;
        }
        if (run == count) {
            int valid = 1;
            size_t close_end = index + run;
            if (index == from) {
                valid = 0;
            }
            if (index > 0 && (qw_md_is_space(text[index - 1]) ||
                              text[index - 1] == '\n')) {
                valid = 0;
            }
            if (character == '_' && close_end < length &&
                qw_md_is_alnum(text[close_end])) {
                valid = 0;
            }
            if (valid) {
                *out_index = index;
                return 1;
            }
            index += run;
            continue;
        }
        index += run;
    }
    return 0;
}

QW_TXT_LOCAL int qw_md_inline_parse(QwMdInline *inline_text, const char *text,
                              size_t length, uint32_t flags, const char *href,
                              size_t href_length, unsigned depth) {
    size_t index = 0;
    size_t current = SIZE_MAX;
    int status;

    while (index < length) {
        char character = text[index];

        if (character == '\\' && index + 1 < length &&
            qw_md_is_escapable(text[index + 1])) {
            status = qw_md_inline_append(inline_text, &current, flags, 0, href,
                                         href_length, text + index + 1, 1);
            if (status != QW_STATUS_OK) {
                return status;
            }
            index += 2;
            continue;
        }
        if (character == '`') {
            size_t content = 0;
            size_t content_length = 0;
            size_t end = 0;
            if (qw_md_code_span(text, length, index, &content, &content_length,
                                &end)) {
                current = SIZE_MAX;
                status = qw_md_inline_add_span(
                    inline_text, flags | (uint32_t)QW_STYLE_CODE, 0, href,
                    href_length, text + content, content_length);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                index = end;
                continue;
            }
        } else if (character == '!' && index + 1 < length &&
                   text[index + 1] == '[') {
            size_t alt = 0;
            size_t alt_length = 0;
            size_t url = 0;
            size_t url_length = 0;
            size_t end = 0;
            if (qw_md_link(text, length, index + 1, &alt, &alt_length, &url,
                           &url_length, &end)) {
                current = SIZE_MAX;
                status = qw_md_inline_add_span(inline_text, flags, 1,
                                               text + url, url_length,
                                               text + alt, alt_length);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                index = end;
                continue;
            }
        } else if (character == '[' && depth < QW_MD_MAX_INLINE_DEPTH) {
            size_t inner = 0;
            size_t inner_length = 0;
            size_t url = 0;
            size_t url_length = 0;
            size_t end = 0;
            if (qw_md_link(text, length, index, &inner, &inner_length, &url,
                           &url_length, &end)) {
                current = SIZE_MAX;
                status = qw_md_inline_parse(inline_text, text + inner,
                                            inner_length, flags, text + url,
                                            url_length, depth + 1u);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                index = end;
                continue;
            }
        } else if (character == '<') {
            size_t url = 0;
            size_t end = 0;
            if (qw_md_autolink(text, length, index, &url, &end)) {
                size_t url_length = end - 1u - url;
                current = SIZE_MAX;
                status = qw_md_inline_add_span(
                    inline_text, flags, 0, text + url, url_length, text + url,
                    url_length);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                index = end;
                continue;
            }
        } else if ((character == '*' || character == '_' ||
                    character == '~') &&
                   depth < QW_MD_MAX_INLINE_DEPTH) {
            size_t marker_count = 1;
            uint32_t style = (uint32_t)QW_STYLE_ITALIC;
            size_t close = 0;
            int recognised = 1;
            if (character == '~') {
                if (index + 1 >= length || text[index + 1] != '~') {
                    recognised = 0;
                } else {
                    marker_count = 2;
                    style = (uint32_t)QW_STYLE_STRIKETHROUGH;
                }
            } else if (index + 1 < length && text[index + 1] == character) {
                marker_count = 2;
                style = (uint32_t)QW_STYLE_BOLD;
            }
            if (recognised &&
                qw_md_emphasis_opener(text, length, index, character,
                                      marker_count) &&
                qw_md_find_closer(text, length, index + marker_count,
                                  character, marker_count, &close)) {
                current = SIZE_MAX;
                status = qw_md_inline_parse(
                    inline_text, text + index + marker_count,
                    close - index - marker_count, flags | style, href,
                    href_length, depth + 1u);
                if (status != QW_STATUS_OK) {
                    return status;
                }
                index = close + marker_count;
                continue;
            }
        }
        status = qw_md_inline_append(inline_text, &current, flags, 0, href,
                                     href_length, text + index, 1);
        if (status != QW_STATUS_OK) {
            return status;
        }
        index++;
    }
    return QW_STATUS_OK;
}

/* ---------------------------------------------------------- run output --- */
