# Reference documentation

Artery AT32F421 manuals used by this project. They are not stored in the
repository (see `.gitignore`); fetch them into `docs/datasheets/` with:

```sh
make fetch-docs
```

The script skips files that already exist. Pass `--force` to
`tools/fetch_docs.py` to re-download.

| Document | Version | Link / file |
|---|---|---|
| AT32F421 Series Datasheet | V2.03, English | <https://arterychip.com/download/DS/DS_AT32F421_V2.03_EN.pdf> |
| AT32F421 Reference Manual | V2.04, English | <https://arterychip.com/download/RM/RM_AT32F421_EN_V2.04.pdf> |
| AT32F421 Reference Manual | V2.05, Chinese | <https://arterychip.com/download/RM/RM_AT32F421_CH_V2.05.pdf> |

After fetching they live at:

```
docs/datasheets/DS_AT32F421_V2.03_EN.pdf
docs/datasheets/RM_AT32F421_EN_V2.04.pdf
docs/datasheets/RM_AT32F421_CH_V2.05.pdf
```

Use the English RM for register semantics. One finding recorded from it:
`TMR1_ISTS` is `rw0c` (RM 14.6.4.5, page 281 of V2.04), so writing `0` clears
the overflow flag; only `OVFIF` is consumed by `ow_hal_done()`.
