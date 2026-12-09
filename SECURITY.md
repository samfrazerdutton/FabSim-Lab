# Security

## What this project is, and is not

FabSim-Lab is an **educational simulation platform**. It simulates a class of
semiconductor processing equipment in software.

It must not become anything else, and the following are hard boundaries rather
than current limitations:

* **It does not connect to real manufacturing equipment.** There is no device
  driver, no fieldbus, no SECS/GEM or EDA implementation, no serial or Ethernet
  equipment protocol, and none will be added.
* **It contains nothing that could bypass a real industrial safety system.**
  FabControl simulates interlocks so that the *software architecture* of an
  interlocked controller can be studied. It is not, and will not become, a
  description of how to defeat one.
* **Its physical models are uncalibrated and reproduce no vendor's tool.**
  Nothing here should be used to predict, diagnose or control real hardware.
  See [`projects/fabtwin/docs/MODELS.md`](projects/fabtwin/docs/MODELS.md) for
  what each model does and does not claim.
* **It contains no proprietary process recipe.** The recipes under
  `projects/fabtwin/config/` are plausible placeholders with illustrative
  setpoints.

If a contribution would move the project across any of those lines, it does not
belong here regardless of technical merit.

---

## Reporting a vulnerability

Open a GitHub issue for anything non-sensitive. For something you would rather
not post publicly, open a GitHub security advisory on the repository
(**Security → Advisories → Report a vulnerability**), which is private until
disclosed.

This is a personal portfolio project with no service attached and no users to
protect, so there is no formal SLA. Expect a response in days rather than
hours.

---

## Security posture

### Secrets

No credential, key, token or secret is committed, and none is needed to build,
test or run anything in the repository.

* `.gitignore` excludes `.env*`, `secrets/`, `*.pem`, `*.key`.
* `gitleaks` runs in CI against the full history.
* Nothing in the codebase reads an API key or contacts a network service.

### Input validation

Every external input is validated, and the project treats a silent default as a
bug rather than a convenience.

| Input | Validation |
|---|---|
| JSON (config, event logs) | hand-written parser with a 64-level nesting cap, explicit malformed-input tests including a nesting bomb, and byte-offset error reporting |
| Configuration files | strict typing — a present key of the wrong type is an error naming the path, never a fallback; numeric range checks; duplicate equipment ids rejected |
| Event envelopes | validated against the JSON Schema on construction; an incompatible schema major version is rejected rather than interpreted |
| Identifiers | pattern-checked (`^[A-Z0-9][A-Z0-9_-]{0,31}$`) at the emission site, so an unroutable id fails there rather than in a consumer |
| Numeric output | non-finite values are rejected at serialization — a simulation emitting NaN pressure is a bug, not something to encode as `null` |
| NDJSON logs on replay | a malformed line throws with its line number, so a truncated log is diagnosable rather than silently short |

### Memory safety

The C++ is written to avoid the usual classes rather than to catch them
afterwards:

* No raw `new`/`delete` and no manual buffer arithmetic in the simulation code.
  Owned resources use `std::unique_ptr` or `std::vector`.
* Container access in parsing and indexing paths is bounds-checked explicitly,
  and a violation throws.
* The warning set treated as errors in CI includes `-Wconversion`,
  `-Wsign-conversion`, `-Wshadow` and `-Wold-style-cast`; the tree is
  warning-free under gcc and clang.
* Known gap, stated rather than implied: **ASan, UBSan and Valgrind have not
  been run yet.** A sanitizer CI job is a Phase 7 item. Until it exists, memory
  safety here rests on construction and review, not on dynamic verification.

### Dependencies

The C++ core has **no third-party dependencies**
([ADR 0002](docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md)),
which removes transitive supply-chain risk from the part of the project that is
most of the code. That is a genuine security benefit of a decision taken for
other reasons, and it comes with the matching cost: bugs in the JSON parser,
the RNG and the config loader are ours.

Where dependencies do appear they are pinned to an exact version:
`clang-format==19.1.7`, `jsonschema==4.23.0`, `ruff==0.8.4`, `mypy==1.14.0`.
GitHub Actions are pinned to a major tag.

### CI permissions

The workflow declares `permissions: contents: read`. No job writes to the
repository, publishes a package, or needs a secret beyond the automatic
`GITHUB_TOKEN` that `gitleaks` uses.

---

## Threat model for FabCrypt

FabCrypt is implemented: genuine CKKS (OpenFHE 1.5.1), never plaintext
arithmetic substituted and relabelled. Its threat model is stated precisely
in
[`projects/fabcrypt/docs/THREAT_MODEL.md`](projects/fabcrypt/docs/THREAT_MODEL.md),
because the most common failure in a privacy-preserving demonstration is
overclaiming what the cryptography achieves — every claim there is checked
by `test_threat_model.cpp`, not just asserted in prose.

Fixed by the schema, and worth restating here so the design cannot drift:

* **Only ciphertext metadata is in the clear.** Metric *names*, slot count,
  ring dimension and scaling bits are public; metric *values* are not.
* **The SHA-256 digest on a ciphertext is an integrity check, not sender
  authentication.** The schema says so at the field, and a test
  (`a_substituted_ciphertext_gets_its_own_valid_looking_digest`) demonstrates
  it directly: anyone who can submit a request can compute a valid digest
  over an entirely different, fabricated ciphertext.
* **Aggregation weights are public by construction**, because the
  aggregator needs them to compute a weighted sum. A facility's wafer count
  is therefore disclosed.
* **CKKS alone does not guarantee privacy.** It protects the values during
  computation against an honest-but-curious aggregator. It does not address
  key custody beyond one shared Evaluator keypair, collusion between the
  evaluator and the aggregator, a malicious facility encrypting a false
  value, side channels, traffic analysis, or what a facility can infer
  about others from the aggregate it receives — each stated as explicitly
  out of scope in the threat model document, not silently unaddressed.

---

## What is deliberately absent

| Absent | Why |
|---|---|
| Any equipment protocol | see the boundary statement above |
| Encryption at rest | run logs are simulated data with no sensitive content |
| A sandbox for configuration files | a config is code you chose to run; treat an untrusted one as you would an untrusted script |

## Threat model for the dashboard

The dashboard (Phase 7, `dashboard/`) is the project's first network
surface: a FastAPI backend (default `127.0.0.1:8000`) and a Vite dev
server (default `localhost:5173`) that talks to it. Written for a single
developer running both on their own machine — **not designed, and not
hardened, for exposure beyond localhost or a trusted local network.**
Binding either to a public interface is a misuse this threat model does
not cover.

* **No authentication.** There is no login and no user concept. Anyone who
  can reach the backend's port can start a real simulation subprocess or
  trigger a real benchmark measurement. This is acceptable only because
  the intended deployment is one developer, one machine, localhost only.
* **CORS is an explicit localhost allowlist**
  (`dashboard/backend/app/main.py`), not a wildcard — but CORS protects
  browsers from cross-origin pages, not the API from a direct request from
  anywhere else that can reach the port.
* **`POST /api/runs` executes a real subprocess** (`build/bin/fabtwin_sim`)
  built from caller-supplied input (a config name, override key/value
  pairs). The real mitigations, not just intentions: the config name must
  match `^[A-Za-z0-9_.-]+\.json$` *and* resolve (after `Path.resolve()`) to
  a file whose parent is exactly `projects/fabtwin/config/` — rejecting
  `../../../etc/passwd` and any symlink escape, not just a naive substring
  check. Override keys must match `^[A-Za-z0-9_.]+$`. Every subprocess call
  passes an argv list to `subprocess.Popen`/`subprocess.run`, **never**
  `shell=True` and never a string a shell would re-interpret — so even a
  value containing shell metacharacters cannot escape its own argument.
  Verified directly: `dashboard/backend/tests/test_runs.py` asserts a path
  traversal attempt and a malformed override are both refused with 400,
  not executed.
* **No rate limiting, no request size limits beyond FastAPI's own
  defaults, no audit log of who started what.** Fine for one trusted local
  user; would need addressing before any wider exposure.

| Absent (dashboard-specific) | Why |
|---|---|
| Authentication or authorization | single-user local tool, not a multi-user service |
| TLS | localhost-only traffic; nothing here claims to be deployment-hardened |
