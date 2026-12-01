#!/usr/bin/env bash
# Host-side tests for controller hotkey arbitration (no ESP-IDF required).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${REPO_DIR}/.tmp"
mkdir -p "$OUT_DIR"

: "${CC:=cc}"
"$CC" -std=c11 -Wall -Wextra -Werror -I"${REPO_DIR}/main" \
    "${REPO_DIR}/tests/test_hotkeys.c" -o "${OUT_DIR}/test_hotkeys"
"${OUT_DIR}/test_hotkeys"
