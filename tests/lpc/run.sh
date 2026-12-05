#!/bin/sh
# run.sh — lpc's cases, as `ninja test` runs them.
#
#   sh tests/lpc/run.sh build/lpc/lpc            check them all
#   sh tests/lpc/run.sh build/lpc/lpc --update   rewrite the .tree, .types and .report files
#
#   1. Every format in formats/ and formats/lib/ checks, and each of
#      formats/X.lps has the C types in tests/lpc/formats/X.types, as
#      `lpc --types` prints them, and the bounds in X.report, as
#      `lpc --report` prints them; tests/corpus/X.lps, a format made for the
#      corpus, has its bounds in tests/corpus/X.report.
#   2. Each tests/lpc/parse/X.lps parses to the tree in X.tree, as
#      `lpc --tree` prints it, and each tests/lpc/types/X.lps has the C
#      types in X.types. --update rewrites the .tree, .types and .report
#      files: read the diff.
#   3. Each tests/lpc/errors/X.lps fails with status 1, and the first line
#      lpc writes is the one its first line names:
#        # expect: LINE:COLUMN: MESSAGE
#      If X.err exists, all lpc writes must be what it holds.
#   4. The command line, imports and files lpc can't read.
#
# The paths are relative to the tree's root, as lpc's messages show them.

set -u

if [ $# -lt 1 ]; then
    echo "usage: sh tests/lpc/run.sh LPC [--update]" >&2
    exit 2
fi
case "$1" in
    /*) lpc=$1 ;;
    *)  lpc=$(pwd)/$1 ;;
esac
update=0
if [ "${2:-}" = --update ]; then
    update=1
fi

CDPATH= cd -- "$(dirname -- "$0")/../.." || exit 2

tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

checks=0
failures=0

fail() {
    echo "FAIL: $*"
    failures=$((failures + 1))
}

# expect_error NAME STATUS PATTERN COMMAND...: the command fails with STATUS
# and its first line of stderr matches the shell PATTERN.
expect_error() {
    name=$1 status=$2 pattern=$3
    shift 3
    checks=$((checks + 1))
    "$@" > "$tmp/out" 2> "$tmp/err"
    got=$?
    first=$(sed -n 1p "$tmp/err")
    if [ $got -ne "$status" ]; then
        fail "$name: exit status $got, not $status"
        sed 's/^/    /' "$tmp/err"
        return
    fi
    case "$first" in
        $pattern) ;;
        *) fail "$name: expected $pattern"
           echo "    got: $first" ;;
    esac
}

# expect_output OPTION SOURCE EXPECTED WHAT: `lpc OPTION SOURCE` succeeds and
# prints what the file EXPECTED holds, or with --update, writes it there.
expect_output() {
    option=$1 source=$2 expected=$3 what=$4
    checks=$((checks + 1))
    if ! "$lpc" "$option" "$source" > "$tmp/out" 2> "$tmp/err"; then
        fail "$source doesn't check"
        sed 's/^/    /' "$tmp/err"
        return
    fi
    if [ $update -eq 1 ]; then
        cp "$tmp/out" "$expected"
    elif [ ! -f "$expected" ]; then
        fail "$source has no $expected: write it with --update, and read it"
    elif ! cmp -s "$expected" "$tmp/out"; then
        fail "$source: the $what isn't $expected"
        diff -u "$expected" "$tmp/out" | sed 's/^/    /'
    fi
}

# --- 1. Every format checks ----------------------------------------------------

for f in formats/*.lps; do
    name=${f##*/}
    expect_output --types "$f" "tests/lpc/formats/${name%.lps}.types" types
    expect_output --report "$f" "tests/lpc/formats/${name%.lps}.report" bounds
done
for f in tests/corpus/*.lps; do
    expect_output --report "$f" "${f%.lps}.report" bounds
done
for f in formats/lib/*.lps; do
    checks=$((checks + 1))
    if ! "$lpc" "$f" > "$tmp/out" 2>&1; then
        fail "$f doesn't check"
        sed 's/^/    /' "$tmp/out"
    fi
done

# --- 2. Trees and types ----------------------------------------------------------

for f in tests/lpc/parse/*.lps; do
    expect_output --tree "$f" "${f%.lps}.tree" tree
done
for f in tests/lpc/types/*.lps; do
    expect_output --types "$f" "${f%.lps}.types" types
done

# --- 3. Errors ---------------------------------------------------------------

for f in tests/lpc/errors/*.lps; do
    checks=$((checks + 1))
    expect=$(sed -n '1s/^# expect: //p' "$f")
    if [ -z "$expect" ]; then
        fail "$f: its first line isn't '# expect: LINE:COLUMN: MESSAGE'"
        continue
    fi
    where=${expect%%: *}
    message=${expect#*: }
    "$lpc" "$f" > "$tmp/out" 2> "$tmp/err"
    status=$?
    first=$(sed -n 1p "$tmp/err")
    if [ $status -ne 1 ]; then
        fail "$f: exit status $status, not 1"
        sed 's/^/    /' "$tmp/err"
    elif [ "$first" != "$f:$where: error: $message" ]; then
        fail "$f"
        echo "    expected: $f:$where: error: $message"
        echo "    got:      $first"
    elif [ -f "${f%.lps}.err" ] && ! cmp -s "${f%.lps}.err" "$tmp/err"; then
        fail "$f: the output isn't ${f%.lps}.err"
        diff -u "${f%.lps}.err" "$tmp/err" | sed 's/^/    /'
    fi
done

# --- 4. The command line, imports and files ------------------------------------

i=tests/lpc/imports

expect_error "no arguments" 2 "usage: lpc *" "$lpc"
expect_error "an unknown option" 2 "lpc: an unknown option; lpc --help lists them" "$lpc" --frobnicate x.lps
expect_error "a missing file" 1 "lpc: $i/missing.lps: can't read it (*)" "$lpc" $i/missing.lps
expect_error "a directory" 1 "lpc: $i: can't read it (*)" "$lpc" $i
expect_error "a missing import" 1 \
    "$i/imports_missing.lps:3:1: error: can't read the file it imports: $i/missing.lps (*)" \
    "$lpc" $i/imports_missing.lps
expect_error "an error in an import" 1 \
    "$i/broken.lps:3:10: error: expected a term" "$lpc" $i/imports_broken.lps
expect_error "a name declared here and in an import" 1 \
    "$i/imports_duplicate.lps:5:1: error: a second declaration named b" "$lpc" $i/imports_duplicate.lps
expect_error "a NUL in an import's path" 1 \
    "$i/imports_nul.lps:3:1: error: an import whose path is too long, or holds a NUL" "$lpc" $i/imports_nul.lps

expect_error "two of --types, --report and --run" 2 \
    "lpc: --tree, --types, --report and --run or --counts: one of them" "$lpc" --types --report formats/pcap.lps
expect_error "--split without --run" 2 "lpc: --split goes with --run" "$lpc" --split formats/pcap.lps
expect_error "--split with --counts" 2 "lpc: --split goes with --run" \
    "$lpc" --counts --split formats/pcap.lps capture tests/corpus/pcap/capture/no_packets.in
expect_error "--counts without an input" 2 "lpc: --counts needs a format, a unit or protocol, and an input" \
    "$lpc" --counts formats/pcap.lps capture

# The first error ends the run: the second file isn't read.
expect_error "the first error" 1 "tests/lpc/errors/term_missing.lps:2:10: *" \
    "$lpc" tests/lpc/errors/term_missing.lps $i/missing.lps

# --help, and a cycle of imports: each file is read once.
checks=$((checks + 1))
if ! "$lpc" --help > "$tmp/out" 2>&1 || ! grep -q '^usage: lpc' "$tmp/out"; then
    fail "--help"
fi
checks=$((checks + 1))
if ! "$lpc" --tree $i/cycle_a.lps ./$i/cycle_b.lps $i/../imports/cycle_a.lps > "$tmp/out" 2>&1; then
    fail "a cycle of imports"
    sed 's/^/    /' "$tmp/out"
elif [ "$(cat "$tmp/out")" != "$(printf '(import "cycle_b.lps")\n(rule a u8)\n(import "cycle_a.lps")\n(rule b u8)\n(import "cycle_b.lps")\n(rule a u8)')" ]; then
    fail "a cycle of imports: each file is read once, and printed for each time it's named"
    sed 's/^/    /' "$tmp/out"
fi

# A source over 16 MiB is refused before it's parsed.
dd if=/dev/zero of="$tmp/big.lps" bs=1048576 count=16 2> /dev/null
printf '#' >> "$tmp/big.lps"
expect_error "a source over 16 MiB" 1 "lpc: $tmp/big.lps: over 16 MiB: *" "$lpc" "$tmp/big.lps"

echo "lpc: $((checks - failures)) of $checks checks passed"
[ $failures -eq 0 ]
