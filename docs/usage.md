# quirewise-txt usage

## Register

```c
#include "quirewise/txt/txt.h"

QwError error;
if (quirewise_txt_register_all(&error) != QW_STATUS_OK) {
    /* error.code / error.message */
}
```

Registration is idempotent and must happen before the first `qw_read` call that
touches a text-family format. `quirewise_txt_provider()`,
`quirewise_html_provider()` and `quirewise_markdown_provider()` return the static
descriptors for tests and generated documentation. A consumer that only wants
one provider can call `quirewise_txt_register`, `quirewise_html_register` or
`quirewise_markdown_register` individually.

## Reading behaviour

| Input | Flow blocks |
|---|---|
| `a\nb\n` | two paragraphs: `a`, `b` |
| `a\n\nb\n` | two paragraphs (blank lines do not create blocks) |
| `a\fb` | paragraph `a`, `page_break`, paragraph `b` |
| BOM + text | BOM stripped |
| `\r\n` / `\r` | normalised to `\n` |
| empty file | an empty Flow view (`block_count == 0`) |
| invalid UTF-8 | `FORMAT` error `txt/encoding`; with `--repair R2` each malformed byte becomes U+FFFD with a warning and a repair action |

The provider declares `read.views = flow`, `read.tier = T1`, `read.quality = A`,
`read.repair_levels = R1 | R2`. The core computes `Document.id` from the source
hash and the canonical options hash, so two reads of the same file and options
return the same id.

## Writing behaviour

| Flow block | Output |
|---|---|
| paragraph, heading, list, quote, code, caption, footnote | the concatenated run text followed by `\n` |
| `page_break` | a form feed |
| `table` | one line per row, cells separated by `\t` |
| `figure` | run text and the caption (image bytes are not representable) |
| empty blocks | skipped |

The writer declares `write.accepts = flow` and `write.preserves = text`; the core
declares `structural`/`content` losses for anything else (layout, images, table
structure, links, metadata). Conversion therefore never claims a fidelity it
does not have.


## HTML reading behaviour

| Input | Flow result |
|---|---|
| `h1`..`h6` | heading block, level 1..6 |
| `p`, `div`, `section`, `article`, … | paragraph block (only when non-empty) |
| `ul`/`ol` + `li` | list block per item, `kind`, `level`, `marker`, `ordinal` |
| `blockquote` | quote block per inner paragraph |
| `pre` | code block, whitespace preserved, language from `language-*` class |
| `table` | table block with `th`/`td`, `colspan`, `rowspan`, header flags |
| `img` | figure block (`src`, `alt`, width/height, `figcaption` as caption) |
| `hr` | thematic break block |
| inline `strong`/`em`/`u`/`s`/`del`/`sub`/`sup`/`code`/`a` | run styles and `href` |
| `script`, `style`, `noscript`, `head` (except `title`/`meta`) | skipped |
| entities `&amp;` `&#x4E2D;` `&nbsp;` | decoded; unknown entities pass through |

Metadata: `<title>`, `<html lang>`, `<meta name="author|description|keywords">`.
A `<meta charset>` other than UTF-8 is reported as `html/charset_ignored`
(content is still decoded as UTF-8). Unclosed elements produce
`html/unclosed_tag` with an R1 repair action; a document truncated inside a tag
produces `html/truncated` with an R2 repair action.

## Markdown reading behaviour

| Input | Flow result |
|---|---|
| `#`..`######`, setext `===`/`---` | heading block |
| paragraph lines | paragraph block; soft breaks join with a space, two trailing spaces or a trailing backslash force a newline |
| fenced/indented code | code block, verbatim text, info string as `language` |
| `>` blockquote | quote block per inner paragraph |
| `-`/`*`/`+`, `1.`/`1)` | list blocks with level and ordinal |
| GFM table | table block with header row |
| `---`/`***`/`___` | thematic break block |
| inline `**`/`__`, `*`/`_`, `~~`, backticks, links, images, autolinks, escapes | runs with styles/hrefs; a standalone image becomes a figure |

Optional YAML front matter maps `title`, `author`, `lang`/`language`,
`description` to metadata. An unclosed fence becomes a code block ending at EOF
with an `md/unclosed_fence` warning and an R2 repair action.

Both readers set `provenance.confidence = 0.95` and honour `--limits`
(`max_blocks`, `max_depth`) and cancellation.

## Repair

- **R1** — BOM and line-ending normalisation (always applied when reading).
- **R2** — malformed UTF-8 is replaced with U+FFFD, reported as
  `txt/invalid_utf8` plus a `repair[R2/encoding]` action.
- **R3** — not declared for plain text; requesting it yields the core warning
  `read/repair_unsupported` and proceeds with `none`.

## Limits and cancellation

`QwReadOptions.limits.max_bytes` bounds the input size; the core returns
`RESOURCE` instead of truncating. Cancellation is checked by the core's guarded
source on every read, so the provider needs no extra plumbing.

## Tests

`ctest` runs `quirewise_txt`, covering BOM/CRLF normalisation, blank lines, form
feeds, empty input, invalid UTF-8 with and without repair, deterministic
round-trip conversion, empty-output handling, table flattening and the declared
loss severity reported for tables.
