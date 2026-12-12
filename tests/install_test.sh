#!/bin/bash
# An install is relocatable: install to a prefix, move the prefix, and run
# it from elsewhere with no BEERPATH, directly and through a symlink.
set -u

BEER_ROOT=$(cd "$(dirname "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
PASS=0
FAIL=0

check() {
    local desc="$1" expected="$2" actual="$3"
    if [ "$actual" = "$expected" ]; then
        PASS=$((PASS + 1))
    else
        FAIL=$((FAIL + 1))
        echo "FAIL: $desc => '$actual' (expected '$expected')"
    fi
}

make -s -C "$BEER_ROOT" install PREFIX="$TMP/a" >/dev/null || { echo "FAIL: make install"; exit 1; }
mv "$TMP/a" "$TMP/b"
mkdir -p "$TMP/elsewhere"
cd "$TMP/elsewhere"

check "core macros" "3" \
    "$(env -u BEERPATH -u BEER_LIB_PATH "$TMP/b/bin/beerlang" -e '(when true (+ 1 2))' 2>/dev/null | tail -1)"
check "stdlib require" '"a-b"' \
    "$(env -u BEERPATH -u BEER_LIB_PATH "$TMP/b/bin/beerlang" -e "(require '[beer.string :as s]) (s/join \"-\" [\"a\" \"b\"])" 2>/dev/null | tail -1)"

ln -s "$TMP/b/bin/beerlang" "$TMP/link"
check "through a symlink" "3" \
    "$(env -u BEERPATH -u BEER_LIB_PATH "$TMP/link" -e '(when true (+ 1 2))' 2>/dev/null | tail -1)"

# BEERPATH entries come first; the bundled lib is still found after them
mkdir -p "$TMP/mylib/my"
echo '(ns my.lib) (defn hi [] :hi)' > "$TMP/mylib/my/lib.beer"
check "BEERPATH plus bundled lib" ":hi" \
    "$(BEERPATH="$TMP/mylib" "$TMP/b/bin/beerlang" -e "(require '[my.lib :as m]) (when true (m/hi))" 2>/dev/null | tail -1)"

# beer new / beer run use beer.tools from the bundled tools.tar
env -u BEERPATH -u BEER_LIB_PATH "$TMP/b/bin/beer" new proj >/dev/null 2>&1
check "beer new" "yes" "$([ -f proj/beer.edn ] && echo yes || echo no)"

echo "Install tests: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
