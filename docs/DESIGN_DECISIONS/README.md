# Design decisions

Short architecture decision records. Each one states the decision, the forces
that led to it, what was rejected, and what would make us revisit it. They are
numbered in the order they were taken and are not rewritten after the fact — if
a decision is superseded, a later record supersedes it and says so.

| # | Decision |
|---|---|
| [0001](0001-wsl-is-the-reference-build-environment.md) | WSL Ubuntu is the reference build environment, not Windows |
| [0002](0002-no-third-party-cpp-dependencies.md) | The C++ core carries no third-party dependencies |
| [0003](0003-ndjson-event-log.md) | Newline-delimited JSON is the inter-project transport |
| [0004](0004-rust-as-a-differential-oracle.md) | Rust is a differential oracle for the state machine, not a linked dependency |
| [0005](0005-isolation-forest-from-scratch.md) | FabPredict's isolation forest is implemented from scratch, not taken from scikit-learn |
| [0006](0006-openfhe-cpu-backend-for-fabcrypt.md) | FabCrypt's genuine CKKS backend is OpenFHE (CPU), not a direct GPU-Resident-Library integration |
