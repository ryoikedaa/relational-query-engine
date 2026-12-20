# Design notes

## Typed model

- Columns are named; values are signed 64-bit integers (`rqe::Value`), matching SQLite `INTEGER` used by the oracle.
- A `Table` owns a `Schema` and a `std::vector<Row>`. Operators **materialize** output rows (copy values). Result lifetimes do not depend on input tables after an operator returns.
- Initial scope excludes SQL parsing, persisted storage, NULLs, and outer joins.

## Operators

| Operator | Behavior |
| --- | --- |
| `scan` | Copy table |
| `filter` | Keep rows where `column op literal` |
| `project` | Emit selected columns; duplicate projected rows are preserved |
| `nested_loop_join` | Inner equijoin; left-outer × right-inner loops |
| `hash_join` | Inner equijoin; **build = right**, probe = left; buckets retain every matching row |

Both joins accept the same logical inputs and produce the same schema (`l_*` then `r_*`) and the same multiset of rows (order may differ).

## Validation

Invalid column names, duplicate schema names, and malformed row widths throw `rqe::ValidationError` with an actionable message. Oversized workload configs throw `rqe::ConfigError`.

## SQLite oracle

Identical rows are inserted with prepared statements inside a transaction. The reference SQL mirrors filter + inner equijoin + projection. Comparison is a typed multiset equality (not row-count/checksum alone).
