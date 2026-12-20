#!/usr/bin/env bash
# Native K=3 benchmarks for one-shot and reusable workspaces.
set -euo pipefail
cd "$(dirname "$0")"
bin=${BIN_DIR:-bin}
mkdir -p "$bin"
obj=$(mktemp -d)
trap 'rm -rf "$obj"' EXIT
cc=${ARM_CC:-aarch64-linux-gnu-gcc}
asm() {
    local output=$1 input=$2
    shift 2
    "$cc" -E -P -Isrc ${P22_FLAGS:-} "$@" "src/$input.S" | "${LLVM_MC:-llvm-mc-15}" \
        -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$obj/$output.o"
}
asm base cfd_bsr_sme
asm vec cfd_bsr_fast_vec
asm prep8 cfd_bsr_sme_prep8
asm prep35 cfd_bsr_sme_p34_prep -DCFD_SME_P34_FP32=1 -DCFD_SME_P35_PREP_REUSE_INV=1
asm solve64 cfd_bsr_sme_p34_solve -DCFD_SME_P34_FP32=0 -DCFD_SME_P7_KERNEL
asm solve32 cfd_bsr_sme_p34_solve -DCFD_SME_P34_FP32=1 -DCFD_SME_P7_KERNEL -DCFD_SME_P8_KERNEL
asm caps probe_arm_caps_vl
common=(-O3 -std=c11 -Wall -Wextra -Werror -ffp-contract=off -fno-tree-vectorize -static -march=armv8-a)
"$cc" "${common[@]}" src/probe_arm_caps.c "$obj/caps.o" -o "$bin/probe"
flags=(-DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC -DCFD_BSR_ARM_FUSED_RESNORM
       -DCFD_BSR_WARM_PREPARE -DCFD_SME_P34=3 -DCFD_SME_P34_FAST_EXACT=1
       -DCFD_SME_P34_FP32=1 -DCFD_SME_P35_PREP_SCRATCH=1 -DCFD_SME_P6=9 -DCFD_SME_P7_FLAGS=7)
variants=(p7-once p8a p8b p8c p8d-a p8d-b p8d-g)
build_variant() {
    local mode=$1 name=$2 mask=$3
    local -a args
    args=("${common[@]}" "${flags[@]}" -DCFD_P9="$mask" -DCFD_P9_B2="${4:-0}" -DCFD_P9_C1="${5:-0}" "-DCFD_BSR_ARM_BACKEND=\"$name\"" -DCFD_SME_P8="$mode"
          src/cfd_bsr_lusgs.c src/cfd_bsr_sme_p34.c "$obj"/{base,vec,prep8,prep35,prep6,solve64,solve32}.o)
    "$cc" "${args[@]}" src/test_cfd_bsr_lusgs.c -lm -o "$bin/$name"
    if [[ $name == diag-* || $name == pack-* ]]; then return; fi
    "$cc" "${args[@]}" src/test_bsr_k3.c -lm -o "$bin/test-$name"
    if [[ $name == sme-p8d-g-a1-a2-b1-c1* ]]; then
        local -a check=()
        for arg in "${args[@]}"; do
            if [[ $arg != src/cfd_bsr_sme_p34.c ]]; then check+=("$arg"); fi
        done
        "$cc" "${check[@]}" src/test_sme_p9_cd.c -lm -o "$bin/check-$name"
    fi
}
if [[ ${1:-} == --phase10 ]]; then
    p10() {
        local name=$1 mode=$2
        shift 2
        local -a flags=("${flags[@]}" "-DCFD_P10=$mode" "$@")
        asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 \
            -DCFD_P9=7 -DCFD_P9_C1=1 "-DCFD_P10=$mode"
        asm solve32 cfd_bsr_sme_p34_solve -DCFD_SME_P34_FP32=1 -DCFD_SME_P7_KERNEL \
            -DCFD_SME_P8_KERNEL "-DCFD_P10=$mode" "$@"
        build_variant 6 "$name" 7 0 1
    }
    if [[ ${2:-} == trace ]]; then
        p10 diag-trace-b 5 -DCFD_P10_DIAG=1 -DCFD_P10_TRACE=1
        p10 diag-trace-c 6 -DCFD_P10_DIAG=1 -DCFD_P10_TRACE=1
        exit 0
    fi
    if [[ ${2:-} != diag ]]; then
        p10 sme-p10-b-l64 5
        p10 sme-p10-c-64 6
        p10 sme-p8d-g-a1-a2-b1-c1 0
    fi
    if [[ ${2:-} != main ]]; then
        for mode in 0 1 2 3; do
            p10 "pack-$mode" "$mode" -DCFD_P10_PACK=1
        done
        p10 diag-c1 0 -DCFD_P10_DIAG=1
        p10 diag-b 5 -DCFD_P10_DIAG=1
        p10 diag-c 6 -DCFD_P10_DIAG=1
        for r in 0 1; do
            for sve in 0 1; do
                p10 "diag-r$r-sve$sve" 5 -DCFD_P10_DIAG=1 -DCFD_P10_PROBE=1 \
                    "-DCFD_P10_R32=$r" "-DCFD_P10_SVE=$sve"
            done
        done
    fi
elif [[ ${1:-} == --phase21 ]]; then
    P18_VARIANTS=p21
    source ./build_phase18.inc
elif [[ ${1:-} == --phase20 ]]; then
    P18_VARIANTS="p20a p20b p20c p20d p20e"
    source ./build_phase18.inc
elif [[ ${1:-} == --phase18 ]]; then
    flags+=(${P22_FLAGS:-})
    source ./build_phase18.inc
elif [[ ${1:-} == --phase17 || ${1:-} == --phase17b ]]; then
    source ./build_phase17.inc
elif [[ ${1:-} == --phase15 || ${1:-} == --phase16 ]]; then
    source ./build_phase15.inc
elif [[ ${1:-} == --phase11 || ${1:-} == --phase12 || ${1:-} == --phase12-cd || ${1:-} == --phase12-cd-load || ${1:-} == --phase13 || ${1:-} == --phase13-bcd || ${1:-} == --phase14 ]]; then
    extra=()
    if [[ $1 == --phase13 || $1 == --phase13-bcd || ${1:-} == --phase14 ]]; then
        extra=(-DCFD_P12=1 -DCFD_P12_CD=1 -DCFD_P13=1)
        if [[ $1 == --phase13-bcd || ${1:-} == --phase14 ]]; then extra+=(-DCFD_P13_BCD=1); fi
        if [[ $1 == --phase14 ]]; then extra+=(-DCFD_P14=1); fi
    elif [[ $1 == --phase12* ]]; then
        extra=(-DCFD_P12=1)
        if [[ $1 == --phase12-cd* ]]; then extra+=(-DCFD_P12_CD=1); fi
        if [[ $1 == --phase12-cd-load ]]; then extra+=(-DCFD_P12_LOAD=1); fi
    fi
    asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 \
        -DCFD_P9=7 -DCFD_P9_C1=1 "${extra[@]}"
    if [[ $1 == --phase14 ]]; then
        "$cc" "${common[@]}" src/test_sme_p14_hints.c -o "$bin/test-p14-hints"
    fi
    if [[ $1 != --phase11 ]]; then
        asm tails cfd_bsr_sme_p12_tails
        asm solve32 cfd_bsr_sme_p34_solve -DCFD_SME_P34_FP32=1 -DCFD_SME_P7_KERNEL \
            -DCFD_SME_P8_KERNEL "${extra[@]}"
        "$cc" "${common[@]}" "${extra[@]}" src/test_sme_p9_layout.c "$obj/prep6.o" -lm -o "$bin/test-p12-layout"
        extra+=("$obj/tails.o")
    else
        build_variant 6 sme-p8d-g-a1-a2-b1-c1 7 0 1
    fi
    p11_args=("${extra[@]}" "${common[@]}" "${flags[@]}" -DCFD_P9=7 -DCFD_P9_B2=0 -DCFD_P9_C1=1
              '-DCFD_BSR_ARM_BACKEND="sme-p8d-g-a1-a2-b1-c1"' -DCFD_SME_P8=6
              src/cfd_bsr_lusgs.c src/cfd_bsr_sme_p34.c
              "$obj"/{base,vec,prep8,prep35,prep6,solve64,solve32}.o)
    "$cc" "${p11_args[@]}" src/test_bsr_k3_pool.c -lm -o "$bin/test-k3-pool"
    "$cc" "${p11_args[@]}" src/bench_k3_pool.c -lm -o "$bin/bench-k3-pool"
elif [[ ${1:-} == --phase10d ]]; then
    p10d() {
        local name=$1
        shift 1
        local -a flags=("${flags[@]}" "$@")
        asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 \
            -DCFD_P9=7 -DCFD_P9_C1=1 "$@"
        asm solve32 cfd_bsr_sme_p34_solve -DCFD_SME_P34_FP32=1 -DCFD_SME_P7_KERNEL \
            -DCFD_SME_P8_KERNEL "$@"
        build_variant 6 "$name" 7 0 1
    }
    if [[ ${2:-} == trace ]]; then
        p10d diag-trace-10d-l4 -DCFD_P10D=1 -DCFD_P10D_SIDES=1 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1 -DCFD_P10_TRACE=1
        p10d diag-trace-10d-u4 -DCFD_P10D=1 -DCFD_P10D_SIDES=2 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1 -DCFD_P10_TRACE=1
        p10d diag-trace-10d-lu4 -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1 -DCFD_P10_TRACE=1
        p10d diag-trace-10d-lu6 -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=6 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1 -DCFD_P10_TRACE=1
        exit 0
    fi
    if [[ ${2:-} != diag ]]; then
        p10d sme-p8d-g-a1-a2-b1-c1
        p10d sme-p10-d-detect -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10D_DETECT=1
        p10d sme-p10-d-l4     -DCFD_P10D=1 -DCFD_P10D_SIDES=1 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1
        p10d sme-p10-d-u4     -DCFD_P10D=1 -DCFD_P10D_SIDES=2 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1
        p10d sme-p10-d-lu4    -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1
        p10d sme-p10-d-lu6    -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=6 -DCFD_P10D_MIN_RUN=1
        p10d sme-p10-d-lu4-m4 -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=4
    fi
    if [[ ${2:-} != main ]]; then
        p10d diag-c1         -DCFD_P10_DIAG=1
        p10d diag-10d-detect -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10D_DETECT=1 -DCFD_P10_DIAG=1
        p10d diag-10d-l4     -DCFD_P10D=1 -DCFD_P10D_SIDES=1 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1
        p10d diag-10d-u4     -DCFD_P10D=1 -DCFD_P10D_SIDES=2 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1
        p10d diag-10d-lu4    -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1
        p10d diag-10d-lu6    -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=6 -DCFD_P10D_MIN_RUN=1 -DCFD_P10_DIAG=1
        p10d diag-10d-lu4-m4 -DCFD_P10D=1 -DCFD_P10D_SIDES=3 -DCFD_P10D_THRESH=4 -DCFD_P10D_MIN_RUN=4 -DCFD_P10_DIAG=1
    fi
elif [[ ${1:-} == --phase9-cd ]]; then
    asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1
    build_variant 2 sme-p8b 0
    build_variant 6 sme-p8d-g 0
    for span in -1 1 4 8 0; do
        flags+=("-DCFD_P9_C2=$span")
        asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 \
            -DCFD_P9=7 -DCFD_P9_C1=1 -DCFD_P9_C2="$span"
        tag="-c2-$span"
        if ((span == 0)); then tag=""; elif ((span < 0)); then tag=-detect; fi
        build_variant 6 "sme-p8d-g-a1-a2-b1-c1$tag" 7 0 1
        unset 'flags[-1]'
    done
    for mode in 1 2; do
        sizes=(0 512 1024 2048)
        if ((mode == 2)); then sizes=(256 384 512 1024 2048); fi
        for rows in "${sizes[@]}"; do
            tag="d$mode-$rows"
            if ((rows == 0)); then tag=index; fi
            flags+=("-DCFD_P9_D=$mode" "-DCFD_P9_BATCH=$rows")
            build_variant 6 "sme-p8d-g-a1-a2-b1-c1-$tag" 7 0 1
            unset 'flags[-1]'
            unset 'flags[-1]'
        done
    done
elif [[ ${1:-} == --phase9-bc ]]; then
    # Independent 3 x 2 factorial on the original and previous 9A1+A2+B1 schedules.
    rhs_tags=("" -b2a -b2b)
    for mask in 0 7; do
        stem=sme-p8d-g
        if ((mask)); then stem+=-a1-a2-b1; fi
        for rhs in 0 1 2; do
            for joint in 0 1; do
                suffix=${rhs_tags[rhs]}
                if ((joint)); then suffix+=-c1; fi
                asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 \
                    -DCFD_P9="$mask" -DCFD_P9_B2="$rhs" -DCFD_P9_C1="$joint"
                "$cc" "${common[@]}" src/test_sme_p9_layout.c "$obj/prep6.o" -lm -o "$bin/layout-$stem$suffix"
                build_variant 6 "$stem$suffix" "$mask" "$rhs" "$joint"
                if ((mask == 0 && rhs == 0)); then
                    build_variant 2 "sme-p8b$suffix" 0 0 "$joint"
                fi
            done
        done
    done
elif [[ ${1:-} == --phase9 ]]; then
    # Each bit toggles one independent change in the levels transform.
    tags=(base a1 a2 a1-a2 b1 a1-b1 a2-b1 a1-a2-b1)
    for mask in "${!tags[@]}"; do
        asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 -DCFD_P9="$mask"
        "$cc" "${common[@]}" src/test_sme_p6_fp32.c "$obj"/{prep6,prep35}.o -lm -o "$bin/test-p9-fp32-$mask"
        "$cc" "${common[@]}" src/test_sme_p9_layout.c "$obj/prep6.o" -lm -o "$bin/test-p9-layout-$mask"
        for mode in 2 6; do
            name=sme-${variants[mode]}
            if ((mask)); then name+=-${tags[mask]}; fi
            build_variant "$mode" "$name" "$mask"
        done
    done
    for distance in 2 4; do
        asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1 -DCFD_P9=1 -DCFD_P9_DISTANCE="$distance"
        "$cc" "${common[@]}" src/test_sme_p9_layout.c "$obj/prep6.o" -lm -o "$bin/test-p9-layout-pf$distance"
        for mode in 2 6; do
            build_variant "$mode" "sme-${variants[mode]}-a1-pf$distance" 1
        done
    done
elif (($# == 0)); then
    asm prep6 cfd_bsr_sme_p6_prep -DCFD_SME_P8_KERNEL -DCFD_SME_P34_FP32=1
    for mode in "${!variants[@]}"; do
        build_variant "$mode" "sme-${variants[mode]}" 0
    done
else
    echo "usage: $0 [--phase9|--phase9-bc|--phase9-cd|--phase10|--phase10d|--phase11|--phase12|--phase12-cd|--phase12-cd-load|--phase13|--phase13-bcd|--phase14|--phase15|--phase16|--phase17|--phase17b|--phase18|--phase20|--phase21]" >&2
    exit 2
fi
