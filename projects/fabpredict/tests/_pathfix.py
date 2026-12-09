"""Puts ../src on sys.path so `import fabpredict` works when a test file is
run directly or discovered by unittest, without installing the package --
the same sys.path convention tests/test_schema_conformance.py already uses
for its sibling jsonschema_mini module. Import this before any `fabpredict`
import, in every test file in this directory."""

import sys
from pathlib import Path

_SRC = Path(__file__).resolve().parent.parent / "src"
if str(_SRC) not in sys.path:
    sys.path.insert(0, str(_SRC))
