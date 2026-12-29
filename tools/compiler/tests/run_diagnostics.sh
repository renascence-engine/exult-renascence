#!/bin/sh
# Run the ucc diagnostics regression suite (tests/test_diagnostics.py) against $UCC. Exit 77 (skipped) without python3.
command -v python3 >/dev/null 2>&1 || exit 77
exec python3 "${srcdir:-.}/tests/test_diagnostics.py" "${UCC:-./ucc}"
