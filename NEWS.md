# address_standardizer

## Version 4.0.0dev

2026/xx/xx

### New Features

- GH-11, Add `address_standardizer_data_br` with Brazilian lexicon,
  gazetteer, and address rules (Ruy França, Darafei Praliaskouski)

### Bug Fixes

- Mark `standardize_address()` and `debug_standardize_address()` as `STABLE`
  instead of `IMMUTABLE`; drop or redesign dependent expression indexes,
  stored generated columns, and partition keys before upgrading or restoring
  dumps (Darafei Praliaskouski)
- Keep lexicon priorities consistent across installations
  (Darafei Praliaskouski, ported from PostGIS)
- Accept rules with exactly 128 terms
  (Darafei Praliaskouski, ported from PostGIS)
- Free partially initialized rules and track allocated trie nodes
  (Darafei Praliaskouski, ported from PostGIS)
- Reject addresses with 64 or more lexemes to prevent buffer overruns
  and allow query cancellation during clause analysis
  (reported by Sang Nguyễn; fixed by Darafei Praliaskouski)
- GH-27, Fix leaks on allocation failure, check address field bounds,
  and initialize token selection state. Run `cppcheck` and `clang-tidy`
  in CI and with `make check-static-analysis`
  (Darafei Praliaskouski, ported from PostGIS)
- GH-23, Add `upgradeable_versions.mk` and `--ANY` upgrade scripts from
  PostGIS-bundled versions (`2.2.0` through `3.6.x`) and `3.7.0` for
  `address_standardizer` and `address_standardizer_data_us`
  (reported by Bradley Li; fixed by Darafei Praliaskouski)
- Reject out-of-range lexicon tokens before transducer lookup
  (reported by Dickson Wu; fixed by Darafei Praliaskouski)
- Reject addresses with too many morphemes before writing beyond the
  scanner array (reported by Zachariah Mithani, AploSec;
  fixed by Darafei Praliaskouski)
- Safely truncate full address fields (reported by Bill Sahar;
  fixed by Darafei Praliaskouski)
- Reject oversized rule strings before parsing can overrun the
  `address_standardizer` rule buffer
  (reported by Sarath Kumar, IITM Pravartak Security Team;
  fixed by Darafei Praliaskouski)
- Harden scanner and rule parsing bounds checks
  (reported by Eric Ridge, PlanetScale; rule-type fix by Mehmet Ince;
  fixed by Darafei Praliaskouski)
- Reject out-of-range rule weights before they can be used as load-value
  indexes (reported by Harsh Raj Singhania;
  fixed by Darafei Praliaskouski)
- Fix `rule_space` overflow bounds, NULL lexicon/rule handling, debug JSON
  escaping and empty-candidate state resets, `SPI_keepplan()` leak, quadratic
  country-suffix scanning, `def_block_table` isolation, UTF-8 truncation,
  `standardize_address` / `debug_standardize_address` `STABLE` volatility with
  OID/relcache cache keys, mismatched US rules, US sequence config dumps, and
  standalone `3.7` extension upgrades (Darafei Praliaskouski)

## Version 3.7.0

2026/07/10

### Breaking Changes

- #6053, `address_standardizer` moved out of the main PostGIS tree into its own
  repository (Paul Ramsey)

### Bug Fixes

- #1599, `parse_address()` and `normalize_address()` now canonicalize trailing
  country tokens to ISO 3166-1 alpha-2 codes and expose country on normalized
  addresses (Darafei Praliaskouski)
- Standardize parsed macro components for structured parser consumers
  (Darafei Praliaskouski)
- Harden `parse_address()` input handling and state/country extraction around
  split macro components (Darafei Praliaskouski)
- Avoid potential NULL dereferences in `std_free()` and portal cache lookups
  (Maksim Korotkov)
- Fix a memory leak in `address_standardizer` error handling paths
  (Maksim Korotkov)
- Add `PG_MODULE_MAGIC` for PostgreSQL < 18 and `PG_MODULE_MAGIC_EXT` for
  PostgreSQL >= 18 builds (Regina Obe, Paul Ramsey)
