#!/usr/bin/env python3
"""Deterministic M5 TXT/Markdown encoding, list and inline-style fixtures."""
from pathlib import Path

HERE = Path(__file__).resolve().parent


def main():
    plain = ("Alpha\r\nBeta\rGamma\n\n"
             "Delta\fEpsilon \u4e2d\U0001f600\n")
    (HERE / "m5_plain.txt").write_bytes(b"\xef\xbb\xbf" + plain.encode("utf-8"))
    markdown = """# Heading One
## Heading Two

Paragraph **bold** and *italic* with ~~strike~~ and `code` plus [link](https://example.test/a).
Soft line
continues here.  
Hard break here.

- root one
  - nested two
    - nested three
- root again
  1. ordered child

1. first
2. second

> quote **emphasis**
"""
    (HERE / "m5_markdown.md").write_bytes(markdown.encode("utf-8"))
    (HERE / "m5_utf16le.txt").write_bytes(
        b"\xff\xfe" + "- caf\u00e9 \u4e2d\U0001f600\r\n".encode("utf-16-le"))
    (HERE / "m5_latin1.txt").write_bytes(b"Caf\xe9 \xb0\xff\r\n")
    (HERE / "m5_list_break.md").write_bytes(
        "Intro paragraph\n#not a heading\n- item with **bold**\n"
        "  continuation\n    nested deeper\n11. not ordinal?\n".encode("utf-8"))
    (HERE / "m5_literal.md").write_bytes(
        "Literal \\*star\\* and \\_under\\_ and \\`tick\\` and \\[bracket\\] and "
        "backslash \\\\ and \\~\\~tildes\\~\\~ and #hash at start of text.\n".encode("utf-8"))


if __name__ == "__main__":
    main()
