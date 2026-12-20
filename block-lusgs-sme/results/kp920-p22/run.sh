#!/bin/bash
set -euo pipefail
ulimit -c 0
exec 8>p22.lock
flock 8
stage=$1
rounds=$2
shift 2
mkdir "$stage"
exec >"$stage/order" 2>"$stage/error"
sha256sum "$@" probe data/{4338,112777}.{raw.bsr,cfd5bsr} > "$stage/hashes"
taskset -c 0 ./probe > "$stage/caps.json"
# Diagnostic variants deliberately change the operand set.
vs=()
for v; do
    case $v in
        hotv|hotm|e0|e0r) ;;
        *) if ! taskset -c 0 ./test-"$v" > "$stage/test-$v.log" || ! grep -qx MIXED_K3_POOL_PASS "$stage/test-$v.log"; then echo "TEST_FAIL $v" >&2; continue; fi;;
    esac
    vs+=("$v")
done
size=${#vs[@]}
for n in 4338 112777; do
    for ((r=0;r<=rounds;r++)); do
        order=()
        for ((j=0;j<size;j++)); do
            i=$((j%2 ? (j+1)/2 : -j/2))
            order+=("${vs[(r+i+size)%size]}")
        done
        echo "$n $r ${order[*]}"
        for v in "${order[@]}"; do
            log="$stage/$n-$r-$v.log"
            taskset -c 0 ./"$v" data/"$n".cfd5bsr --assembled-snapshot data/"$n".raw.bsr \
                --steps 11 --mode sym-fixed --mutate --schedule 16r1 --p17 10066 > "$log" || echo "RUN_FAIL $log" >&2
            case $v in hotv|hotm|e0|e0r) grep -qx P22_DIAGNOSTIC_ONLY "$log" || echo "DIAG_FAIL $log" >&2;;
              *) grep -qx P11_BENCH_PASS "$log" || echo "VERIFY_FAIL $log" >&2;;
            esac
            [[ $(grep -c '^P11_STEP .* retries=0 ' "$log") == 11 ]] || echo "RETRY $log" >&2
        done
    done
done
if [[ -s $stage/error ]]; then
    echo FAILED
    tar czf "$stage.tar.gz" "$stage"
    exit 1
fi
echo DONE
tar czf "$stage.tar.gz" "$stage"
