#!/bin/sh
# tcc-win tests: C23 features and [[owner]] ownership checking.
#
#   tests/tccwin-tests.sh                 use win32/tcc.exe (compile and link only)
#   RUN=1 tests/tccwin-tests.sh           also run the programs
#   TCC="path/to/tcc.exe" tests/tccwin-tests.sh
#
# Files err_*.c must be rejected with the diagnostic given in the expect.txt
# of their directory; all other files must compile cleanly.

top=$(cd "$(dirname "$0")/.." && pwd)
# TCC may hold options ('TCC="sh tcc-retry.sh"'): it is split into words;
# the default is one path, which may contain spaces
if [ -n "$TCC" ]; then
    run_tcc() { $TCC "$@"; }
else
    run_tcc() { "$top/win32/tcc.exe" "$@"; }
fi
tmp=${TMPDIR:-/tmp}/tccwin-tests.$$
mkdir -p "$tmp"
fail=0

check_ok() { # dir file [flags]
    if out=$(cd "$1" && run_tcc $3 "$2" -o "$tmp/t.exe" 2>&1) && [ -z "$out" ]; then
        if [ -n "$RUN" ] && { "$tmp/t.exe" >"$tmp/out.txt" 2>&1; rc=$?; [ $rc -ne 0 ]; }; then
            echo "FAIL (run) $2 (exit code $rc)"; cat "$tmp/out.txt"; fail=1
        else
            echo "ok   $2"
        fi
    else
        echo "FAIL (compile) $2: $out"; fail=1
    fi
}

check_ok "$top/tests/c23" c23_features.c -w  # uses [[deprecated]] entities
check_ok "$top/tests/c23" c23_more.c -w
check_ok "$top/tests/c23" c23_bitint.c
check_ok "$top/tests/c23" c23_utf_literals.c -Wall
check_ok "$top/tests/c23" c23_vla_init.c -Wall
check_ok "$top/tests/c23" c23_lib_c99.c -Wall
check_ok "$top/tests/c23" c23_version_macros.c -Wall
check_ok "$top/tests/c23" c23_final_gaps.c -Wall
check_ok "$top/tests/c23" c23_ident_utf8.c -Wall
check_ok "$top/tests/c23" c23_ident_ucn.c -Wall
check_ok "$top/tests/c23" c23_utf_macros.c -Wall
check_ok "$top/tests/c23" c23_va_opt_paste.c -Wall
check_ok "$top/tests/c23" c23_has_attr_scoped.c -Wall
check_ok "$top/tests/c23" c23_constexpr.c
check_ok "$top/tests/c23" c23_audit_fixes.c -Wall
check_ok "$top/tests/c23" c23_runtime.c
check_ok "$top/tests/c23" c23_snan.c
check_ok "$top/tests/c23" c23_printf_b.c -Wall
check_ok "$top/tests/c23" c23_math2.c -Wall
check_ok "$top/tests/c23" c23_math3.c -Wall
check_ok "$top/tests/c23" c23_aligned.c -Wall
check_ok "$top/tests/c23" c23_attrs_ok.c -Wall
check_ok "$top/tests/c23" c23_final.c -Wall
check_ok "$top/tests/c23" c23_nan.c -Wall
check_ok "$top/tests/c23" knr_c17.c "-std=c17 -Wall"
# [[nodiscard]] / [[deprecated]] diagnostics (warnings, silenced by -w)
out=$(cd "$top/tests/c23" && run_tcc -c warn_attrs.c -o "$tmp/t.o" 2>&1)
want="8: warning: ignoring return value of 'f' declared with attribute 'nodiscard'
11: warning: ignoring return value of 'g' declared with attribute 'nodiscard'
12: warning: 'h' is deprecated: use h2
13: warning: 'OLD' is deprecated: old type
13: warning: 'gv' is deprecated"
if [ "$(echo "$out" | sed 's/^[^:]*:\([0-9]*:\)/\1/')" = "$want" ] \
   && [ -z "$(cd "$top/tests/c23" && run_tcc -w -c warn_attrs.c -o "$tmp/t.o" 2>&1)" ]; then
    echo "ok   warn_attrs.c (nodiscard/deprecated warnings)"
else
    echo "FAIL warn_attrs.c: got: $out"; fail=1
fi
# an [[owner]] result that is discarded is a leak: an error for each call,
# compilation goes on; '(void)' silences it
out=$(cd "$top/tests/ownership" && run_tcc -c err_discard.c -o "$tmp/t.o" 2>&1); rc=$?
m="is an owner and is discarded (leak): release or keep it, or cast it to void"
want="7: error: result of 'malloc' $m
8: error: result of 'strdup' $m
9: error: result of 'make' $m
10: error: result of 'realloc' $m"
if [ $rc -ne 0 ] && [ "$(echo "$out" | sed 's/^[^:]*:\([0-9]*:\)/\1/')" = "$want" ]; then
    echo "ok   err_discard.c (discarded owner results)"
else
    echo "FAIL err_discard.c: got: $out"; fail=1
fi
for f in "$top"/tests/ownership/ok_*.c; do
    check_ok "$top/tests/ownership" "$(basename "$f")"
done
for dir in c23 ownership; do
    while read -r name msg; do
        out=$(cd "$top/tests/$dir" && run_tcc -c "$name" -o "$tmp/t.o" 2>&1)
        case "$out" in
        *"error: $msg"*) echo "ok   $name (rejected)" ;;
        *) echo "FAIL $name: expected error '$msg', got: $out"; fail=1 ;;
        esac
    done < "$top/tests/$dir/expect.txt"
done

# all ownership errors of a file are reported in one run, one per variable
out=$(cd "$top/tests/ownership" && run_tcc -c err_multi.c -o "$tmp/t.o" 2>&1)
n=$(printf '%s\n' "$out" | grep -c "error:")
if [ "$n" = 4 ]; then
    echo "ok   err_multi.c (4 errors in one run)"
else
    echo "FAIL err_multi.c: expected 4 errors, got $n: $out"; fail=1
fi

rm -rf "$tmp"
[ $fail = 0 ] && echo "all tcc-win tests passed"
exit $fail
