#!/usr/bin/env bash
# Host-Test der INFO-Anzeige (src/info.c). Braucht clang oder gcc (CC=gcc).
set -e
. "$(dirname "$0")/../lib.sh"
O=$(mktemp -d)
trap 'rm -rf "$O"' EXIT
${CC:-clang} -O1 -g -Wall -Wextra -fsanitize=undefined,address -I "$ROOT/firmware/src" \
  "$ROOT/tools/hosttest/info_test.c" "$ROOT/firmware/src/info.c" -o "$O/info_test"
"$O/info_test"
