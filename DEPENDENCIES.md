# Dependencies

## Runtime / build

| Dependency | Role | License (typical distribution) |
| --- | --- | --- |
| C++20 standard library | Engine implementation | Implementation-defined (libc++, libstdc++) |
| CMake ≥ 3.20 | Build system | BSD-3-Clause |
| SQLite 3 | Correctness oracle only (in-memory), not used by the join engine library path itself | [Blessing / public domain](https://www.sqlite.org/copyright.html) |

SQLite is linked into `rqe_correctness` and `rqe_benchmark` (pre-timing checks) via CMake `find_package(SQLite3)`. The in-memory operators under `include/rqe/` do not call SQLite.

## Fixtures

All tables used by demo, correctness, and benchmark are **synthetic** and generated in-process (or hand-written in tests). No third-party datasets are vendored.
