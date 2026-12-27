# M5-B explicit text encoding preprocessing (optional slice)

Status: experimental opt-in target, **OFF by default**. The released
`Quirewise::Txt` provider, default ABI, reader behavior and tests are
unchanged. Build `-DQUIREWISE_TXT_BUILD_M5_ENCODING=ON` to obtain
`Quirewise::TxtM5` and `quirewise/txt/m5_encoding.h`.

`qwtxt_m5_decode` is a pure C11 byte-to-UTF-8 preprocessing step with no
locale or implicit legacy charset guess. Detection order is UTF-8 BOM
(`EF BB BF`), UTF-16LE BOM (`FF FE`), UTF-16BE BOM (`FE FF`), then the
explicit `QwTxtM5DecodeOptions.encoding_hint`. Unknown hint means strict
UTF-8. ISO-8859-1 is decoded only when explicitly requested. No BOM bytes or
decoded characters are discarded; UTF-8 BOM is metadata and removed from
payload, NUL code points remain in output.

- UTF-16 surrogate pairs become one scalar / four-byte UTF-8 sequence.
- Strict mode returns `QWTXT_M5_E_INVALID_ENCODING` with `error_offset` at
  the first malformed byte/code unit; no output is returned.
- `allow_replacement` substitutes U+FFFD for malformed UTF-8 maximal
  subparts, lone/unpaired UTF-16 surrogates and odd trailing bytes, counts
  them in `replacement_count` and retains first error offset. This is an
  explicit loss, not a silent encoding guess.
- `max_output_bytes` (0 unlimited) rejects output above budget with
  `QWTXT_M5_E_RESOURCE_LIMIT`; allocation/overflow fails closed.
- Result owns malloc storage; clear with `qwtxt_m5_decode_result_clear`.
  Clear is safe on NULL/zeroed results. Calls do not use global state.

Output is not line-ending normalized here; the existing TXT/Markdown reader
can consume the predecoded UTF-8 (as verified in the M5 test). QWIR dialect
storage, layout reflow, lossy plain-text conversion reports, CLI/Ebook
regression and full M5-B acceptance remain subsequent work; this slice only
closes explicit decoding of UTF-16 and ISO-8859-1 without mis-repairing
them as UTF-8.
