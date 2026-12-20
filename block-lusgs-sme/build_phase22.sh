#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
out=${P22_OUT:-bin/p22}
mkdir -p "$out"
# The default is the best measured steady-state K=3 configuration.
if (( $# == 0 )); then set -- b2-d1a-d2b; fi
if [[ $1 != --one ]]; then
    # Recursive builds run from this directory even when invoked by absolute path.
    printf '%s\n' "$@" | xargs -P5 -n1 bash ./build_phase22.sh --one
    exit
fi
name=$2
defs='-DP22=1'
IFS=- read -ra features <<< "$name"
for f in "${features[@]}"; do
    case $f in
        ctrl) ;;
        b1[abc]) case $f in b1a) i=1;; b1b) i=2;; b1c) i=3;; esac; defs+=" -DP22_PAIR=$i";;
        b3a) defs+=" -DP22_G=1";;
        b3b) defs+=" -DP22_G=2";;
        c0|c1) defs+=" -DP22_B2=1 -DP22_TILE=$((1+${f:1}))";;
        t[012]) defs+=" -DP22_SIZE=${f:1}";;
        d1a) defs+=" -DP22_OFF=1";;
        d1b) defs+=" -DP22_OFF=1 -DP22_LOAD=1";;
        d1c) defs+=" -DP22_OFF=1 -DP22_LOAD=1 -DP22_DELAY=1";;
        d1s) defs+=" -DP22_STORE=1";;
        d2a) defs+=" -DP22_INV=1";;
        d2b) defs+=" -DP22_INV=2";;
        pmu[12]) defs+=" -DP22_PMU=${f:3}";;
        e0|e0r) defs+=" -DP22_LATE=1";;
        e1|e1r) defs+=" -DP22_LATE=2";;
        e2l) defs+=" -DP22_LATE=3";;
        e2u) defs+=" -DP22_LATE=4";;
        c2) defs+=" -DP22_B2=1 -DP22_TILE=2 -DP22_STREAM=1";;
        hotv|hotm|b2|hash) defs+=" -DP22_${f^^}=1";;
        *) echo "unknown $f"; exit 2;;
    esac
done
# The experimental encodings have distinct pointer/precision contracts.
if [[ $defs == *P22_LATE* && ! $name =~ ^e(0r?|1r?|2[lu])(-hash)?$ ]] ||
   [[ $defs == *P22_LATE* && $name =~ (d1|b3|b1|c[012]|hot) ]] ||
   [[ $defs == *P22_TILE* && $name =~ (b3|b1|d1[bc]) ]] ||
   [[ $defs == *P22_LOAD* && $defs == *P22_STORE* ]] ||
   [[ $name =~ hot[vm] && $name != hotv && $name != hotm ]] ||
   [[ $name == e0*-hash ]]; then
    echo "incompatible: $name" >&2; exit 2
fi
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
P22_FLAGS="$defs" BIN_DIR="$temp" P18_VARIANTS=p18vm64 bash build_phase8.sh --phase18
if [[ $name == ctrl ]]; then cp "$temp/probe" "$out/probe"; fi
for prefix in '' test-; do cp "$temp/$prefix"p18vm64 "$out/$prefix$name"; done
aarch64-linux-gnu-nm "$out/$name" | grep -E ' (sme_p14_t8|sve_p12_stagger|p18_f|p18_b|p18_last)$' > "$out/$name.addr"
echo "built $name"
