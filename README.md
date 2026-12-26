# quirewise-txt

The text-family providers of the Quirewise v0.4 contract, and the reference
implementation of the provider SDK: plain text (read/write), HTML (read/write) and
Markdown (read/write).

`Quirewise::Txt` is an independent, Apache-2.0-licensed C11 library. It depends only on
`Quirewise::Core`.

Public headers: `quirewise/txt/txt.h` (providers) and
`quirewise/txt/plain_text.h` (plain-text parser).

## What it does

| Provider | Formats | Read | Write | Tier / quality |
|---|---|---|---|---|
| `txt` | `.txt`, `.text` | T1/A | T1/A | R1 + R2 |
| `html` | `.html`, `.htm`, `.xhtml` | T1/A | T1/A | R1 + R2 |
| `md` | `.md`, `.markdown`, `.mdown` | T1/A | T1/A | R1 + R2 |

### Plain text

- **Read** — UTF-8 plain text (optional BOM) into the Flow view: one paragraph
  block per non-empty line, one `page_break` block per form feed. CRLF and lone
  CR are normalised to LF.
- **Write** — Flow view to UTF-8 plain text: text runs are preserved, tables
  are flattened to tab-separated lines, and page breaks are written as form
  feeds.
- **Repair** — R1 handles BOM and line-ending normalisation; R2 replaces
  malformed UTF-8 with U+FFFD, adds a warning and records a repair action. R3 is
  not promised for plain text.

### HTML (read)

Hand-written tolerant HTML 4/5 subset parser: headings, paragraphs, lists
(nested, ordered/unordered), tables (`th`/`td`, `colspan`/`rowspan`), code
blocks with a `language-*` class, blockquotes, figures and images, inline
styles (bold/italic/underline/strikethrough/sub/sup/code), links, entities,
`<title>`/`<html lang>`/`<meta>` metadata, skipped `script`/`style`/`noscript`
content, and repair (R1/R2) for unclosed or truncated markup. Non-UTF-8
`<meta charset>` declarations are reported as a warning; charset conversion
arrives with the core charset layer.

### Markdown (read)

Hand-written CommonMark subset + GFM tables: ATX and setext headings, fenced
and indented code, blockquotes, nested bullet/ordered lists, GFM tables,
thematic breaks, inline emphasis/strikethrough/code, links, images, autolinks,
backslash escapes, hard/soft line breaks, and optional YAML front matter mapped
to metadata. An unclosed code fence is closed at EOF with a warning and a
repair action.

Capability as declared by the plain text descriptor (HTML/Markdown declare the
same read tier and repair levels, without a writer):

| Direction | Views | Tier | Quality | Repair |
|---|---|---|---|---|
| read | flow | T1 | A | R1, R2 |
| write (txt) | flow | T1 | A | — |

The TXT writer preserves `text`; layout, styles, table structure, images, links
and metadata are declared lost by the core loss accounting. HTML and Markdown
are read-only until G3 adds their writers.

## Build and test

```powershell
# in the workspace, against the sibling core source tree
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core
cmake --build build
ctest --test-dir build --output-on-failure
```

Against an installed core:

```powershell
cmake -S . -B build -DCMAKE_PREFIX_PATH=<core-install-prefix>
```

## Use

```c
#include "quirewise/txt/txt.h"

int main(void)
{
    QwError error;
    if (quirewise_txt_register_all(&error) != QW_STATUS_OK) {
        return 1;
    }
    /* now the registry knows txt (read/write), html (read) and md (read) */

    QwReadOptions options;
    qw_read_options_init(&options);
    options.format_hint = "txt";

    QwSource source;
    QwDocument *document = NULL;
    QwReport *report = qw_report_create();
    qw_source_file("input.txt", &source, &error);
    int status = qw_read(&source, &options, &document, report);
    qw_source_close(&source);
    /* ... */
    qw_document_free(document);
    qw_report_destroy(report);
    return status == QW_STATUS_OK ? 0 : 1;
}
```

Registration is static and idempotent: call `quirewise_txt_register_all` once
from the composition root. Plain text and Markdown have no magic rule, so the
caller supplies a format hint or an extension hint; content detection still wins
whenever a provider recognises the bytes (HTML claims doctype/`<html` prefixes).

## Status

### M5-B optional encoding preprocessing

An experimental opt-in target `-DQUIREWISE_TXT_BUILD_M5_ENCODING=ON` builds
`Quirewise::TxtM5` (`quirewise/txt/m5_encoding.h`) for explicit UTF-16/UTF-8/
ISO-8859-1 decoding to UTF-8 with diagnostics and budgets. It is separate
from and does not alter the default TXT/Markdown providers. See
[docs/M5-ENCODING.md](docs/M5-ENCODING.md).

`-DQUIREWISE_TXT_BUILD_M5_TEXT_IR=ON` separately builds
`Quirewise::TxtM5Ir` (`quirewise/txt/m5_text_ir.h`): it reads decoded UTF-8
through the existing TXT/Markdown readers and stores Document/Block/Run
structure in an opt-in `org.quirewise.txt` QWIR dialect. Nested lists,
ordered markers, inline style bits, links and source encoding metadata
survive QWB save/reopen and single-run transactional edits. It does not
replace the Txt provider. `qwtxt_m5_ir_to_plain`
writes visible run text one LF per nonempty block and returns an explicit
counter inventory for discarded heading/list/quote/code/other block roles,
inline styles and links. `qwtxt_m5_ir_loss_details` expands that inventory to
per-block/per-run records carrying QWIR object ids and reading order.
`qwtxt_m5_reflow_ir` calls the standalone Layout library with caller-measured
tokens for greedy dual-width wrapping, fixed-leading pagination, hanging
first-line list markers and source run/byte spans.
Explicit plain-text page-break blocks force the following nonempty block onto
a fresh page through the same Layout pagination path.
`qwtxt_m5_ir_to_markdown` reconstructs canonical ATX headings, nested list
markers, blockquotes, fenced code, inline styles and links from the edited
snapshot; re-importing checks semantic round-trip.
Literal Markdown punctuation is backslash-escaped outside code spans, and
inline code selects a delimiter longer than any contained backtick run.
`qwtxt_m5_shape_ir` sends QWIR word scalars through the standalone Shaping
library with a caller glyph lookup and returns source Run, scalar span,
source-byte range, gid, RTL bit and advance for every shaped glyph.
`qwtxt_m5_shaped_advance` is a drop-in Layout measurement callback backed by
that shaping path, so reflow line widths can use shaped advances directly.
`qwtxt_m5_ttf_lookup` adapts caller-owned plain TrueType bytes through the
standalone Font cmap/hmtx readers into a real glyph-id/advance lookup.

G2 read providers: TXT is a T1 read and write target; HTML and Markdown are T1
read targets, with their writers scheduled for G3. The package is the seed of the
future `quirewise-text` family package, which will also own RTF (see
`docs/plan/v0.4/adr/ADR-0001-repository-topology-and-migration.md`).
