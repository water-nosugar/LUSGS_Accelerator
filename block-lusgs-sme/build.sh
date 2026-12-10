#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
bin=${BIN_DIR:-bin}
mkdir -p "$bin"
common=(-O3 -std=c11 -Wall -Wextra -Werror -ffp-contract=off -fno-tree-vectorize)
driver=(src/cfd_bsr_lusgs.c src/test_cfd_bsr_lusgs.c)
cc "${common[@]}" "${driver[@]}" -lm -o "$bin"/host-scalar
armcc=${ARM_CC:-aarch64-linux-gnu-gcc}
assembler=${LLVM_MC:-llvm-mc-15}
objects=$(mktemp -d)
trap 'rm -rf "$objects"' EXIT
for asm in sme_opt_kernels cfd_bsr_sme residual probe_arm_caps_vl cfd_bsr_sme_opt cfd_bsr_sme_a; do
    "$armcc" -E -P "src/$asm.S" | "$assembler" -triple=aarch64 \
        -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/$asm.o"
done
for asm in cfd_bsr_sve cfd_bsr_sve_opt cfd_bsr_sve_a cfd_bsr_fast_vec; do
    "$armcc" -E -P -Isrc "src/$asm.S" | "$assembler" -triple=aarch64 \
        -mattr=+sve -filetype=obj -o "$objects/$asm.o"
done
arm=("$armcc" "${common[@]}" -static -march=armv8-a)
"${arm[@]}" src/probe_arm_caps.c "$objects/probe_arm_caps_vl.o" -o "$bin"/probe
"${arm[@]}" "${driver[@]}" -lm -o "$bin"/scalar
sve=("${driver[@]}" src/cfd_bsr_sve.c "$objects/cfd_bsr_sve.o")
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sve-sweep"' "${sve[@]}" -lm -o "$bin"/sve-sweep
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sve-full"' -DCFD_SME_RESIDUAL "${sve[@]}" -lm -o "$bin"/sve-full
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sve-opt"' -DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC \
    "${driver[@]}" src/cfd_bsr_sve_opt.c "$objects/cfd_bsr_sve.o" "$objects/cfd_bsr_sve_opt.o" \
    "$objects/cfd_bsr_fast_vec.o" -lm -o "$bin"/sve-opt
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sve-a"' -DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC -DCFD_BSR_ARM_FUSED_RESNORM \
    "${driver[@]}" src/cfd_bsr_sve_a.c "$objects/cfd_bsr_sve.o" "$objects/cfd_bsr_sve_a.o" \
    "$objects/cfd_bsr_fast_vec.o" -lm -o "$bin"/sve-a
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sve-a"' -DCFD_BSR_GEM5 -DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC \
    -DCFD_BSR_ARM_FUSED_RESNORM "${driver[@]}" src/cfd_bsr_sve_a.c "$objects/cfd_bsr_sve.o" \
    "$objects/cfd_bsr_sve_a.o" "$objects/cfd_bsr_fast_vec.o" -lm -o "$bin"/sve-a-gem5
sme=("${driver[@]}" src/cfd_bsr_sme.c "$objects/sme_opt_kernels.o" "$objects/cfd_bsr_sme.o")
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sme-sweep"' "${sme[@]}" -lm -o "$bin"/sme-sweep
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sme-full"' -DCFD_SME_RESIDUAL \
    "${sme[@]}" "$objects/residual.o" -lm -o "$bin"/sme-full
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sme-opt"' -DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC \
    "${driver[@]}" src/cfd_bsr_sme_opt.c "$objects/sme_opt_kernels.o" "$objects/cfd_bsr_sme.o" \
    "$objects/cfd_bsr_sme_opt.o" "$objects/cfd_bsr_fast_vec.o" -lm -o "$bin"/sme-opt
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sme-a"' -DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC -DCFD_BSR_ARM_FUSED_RESNORM \
    "${driver[@]}" src/cfd_bsr_sme_a.c "$objects/sme_opt_kernels.o" "$objects/cfd_bsr_sme.o" \
    "$objects/cfd_bsr_sme_opt.o" "$objects/cfd_bsr_sme_a.o" "$objects/cfd_bsr_fast_vec.o" -lm -o "$bin"/sme-a
# Simulation guest with identical arithmetic and gem5 timing hooks.
"${arm[@]}" '-DCFD_BSR_ARM_BACKEND="sme-full"' -DCFD_SME_RESIDUAL -DCFD_BSR_GEM5 \
    "${sme[@]}" "$objects/residual.o" -lm -o "$bin"/sme-full-gem5

# Phase 1 backends share pack, sparse MVM, residual and update paths.
za_flags=()
case "${ZA_IO:-direct}" in
    direct) ;;
    mova) za_flags=(-DCFD_ZA_MOVA_IO) ;;
    *) echo "ZA_IO must be direct or mova" >&2; exit 2 ;;
esac
"$armcc" -E -P "${za_flags[@]}" src/cfd_bsr_sme_prep8.S | "$assembler" -triple=aarch64 \
    -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_prep8.o"
route_a=("${driver[@]}" src/cfd_bsr_sme_a.c "$objects/cfd_bsr_sme.o"
    "$objects/cfd_bsr_sme_a.o" "$objects/cfd_bsr_fast_vec.o")
route_flags=(-DCFD_SME_RESIDUAL -DCFD_BSR_ARM_FAST_VEC -DCFD_BSR_ARM_FUSED_RESNORM)
phase1=(sme-a-prep8 sme-a-dinv sme-a-svetrsv)
for i in "${!phase1[@]}"; do
    backend=${phase1[i]}
    mode=$((i+1))
    "$armcc" -E -P -DCFD_SME_PHASE1="$mode" src/cfd_bsr_sme_opt.S | "$assembler" -triple=aarch64 \
        -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/$backend.o"
    for extension in "" -gem5; do
        timing=()
        if [[ -n $extension ]]; then
            timing=(-DCFD_BSR_GEM5)
        fi
        "${arm[@]}" "${route_flags[@]}" "${timing[@]}" "${za_flags[@]}" \
            "-DCFD_BSR_ARM_BACKEND=\"$backend\"" -DCFD_SME_PHASE1="$mode" "${route_a[@]}" \
            "$objects/cfd_bsr_sme_prep8.o" "$objects/$backend.o" -lm -o "$bin/$backend$extension"
    done
done
"${arm[@]}" "${route_flags[@]}" -DCFD_BSR_GEM5 '-DCFD_BSR_ARM_BACKEND="sme-a"' \
    "${route_a[@]}" "$objects/sme_opt_kernels.o" "$objects/cfd_bsr_sme_opt.o" -lm -o "$bin/sme-a-gem5"

phase2=(sme-a-dinv-pp8 sme-a-dinv-stream sme-a-dinv-align sme-a-dinv-pf)
for i in "${!phase2[@]}"; do
    backend=${phase2[i]}
    variant_def=(-DCFD_SME_PHASE1=2 -DCFD_SME_PHASE2="$((i+1))")
    "$armcc" -E -P "${variant_def[@]}" src/cfd_bsr_sme_opt.S | "$assembler" -triple=aarch64 \
        -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/$backend.o"
    for extension in "" -gem5; do
        timing=()
        if [[ -n $extension ]]; then
            timing=(-DCFD_BSR_GEM5)
        fi
        "${arm[@]}" "${route_flags[@]}" "${timing[@]}" "${za_flags[@]}" "${variant_def[@]}" \
            "-DCFD_BSR_ARM_BACKEND=\"$backend\"" "${route_a[@]}" \
            "$objects/cfd_bsr_sme_prep8.o" "$objects/sme-a-dinv.o" "$objects/$backend.o" \
            -lm -o "$bin/$backend$extension"
    done
done

# Phase 3 (S3: Dinv+B=2 FusedForward, S4: Pre-transformed+B=2) & Phase 4 (S5: SELL-4 AoSoA)
"$armcc" -E -P -Isrc "${za_flags[@]}" src/cfd_bsr_sme_p34_prep.S | "$assembler" -triple=aarch64 \
    -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p34_prep.o"
"$armcc" -E -P -Isrc src/cfd_bsr_sme_p34_solve.S | "$assembler" -triple=aarch64 \
    -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p34_solve.o"
p34=(sme-p3-s3 sme-p3-s4 sme-p4-s5)
for i in "${!p34[@]}"; do
    backend=${p34[i]}
    mode=$((i+1))
    for extension in "" -gem5; do
        timing=()
        if [[ -n $extension ]]; then
            timing=(-DCFD_BSR_GEM5)
        fi
        "${arm[@]}" "${route_flags[@]}" "${timing[@]}" "${za_flags[@]}" \
            "-DCFD_BSR_ARM_BACKEND=\"$backend\"" -DCFD_SME_P34="$mode" \
            "${driver[@]}" src/cfd_bsr_sme_p34.c \
            "$objects/cfd_bsr_sme.o" "$objects/cfd_bsr_fast_vec.o" \
            "$objects/cfd_bsr_sme_prep8.o" \
            "$objects/cfd_bsr_sme_p34_prep.o" "$objects/cfd_bsr_sme_p34_solve.o" \
            -lm -o "$bin/$backend$extension"
    done
done

"$armcc" -E -P -Isrc -DCFD_SME_P34_FP32=1 src/cfd_bsr_sme_p34_solve.S | "$assembler" \
    -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p35_solve.o"
"$armcc" -E -P -Isrc "${za_flags[@]}" -DCFD_SME_P34_FP32=1 src/cfd_bsr_sme_p34_prep.S | "$assembler" \
    -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p35_prep.o"
"$armcc" -E -P -Isrc "${za_flags[@]}" -DCFD_SME_P34_FP32=1 -DCFD_SME_P35_PREP_REUSE_INV=1 \
    src/cfd_bsr_sme_p34_prep.S | "$assembler" \
    -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p35_prep_reuse.o"
"$armcc" -E -P -Isrc "${za_flags[@]}" -DCFD_SME_P34_FP32=1 -DCFD_SME_P35_PREP_FACTOR=1 \
    src/cfd_bsr_sme_p34_prep.S | "$assembler" \
    -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p35_prep_factor.o"
"$armcc" -E -P -Isrc "${za_flags[@]}" -DCFD_SME_P34_FP32=1 \
    -DCFD_SME_P35_PREP_FACTOR=1 -DCFD_SME_P35_PREP_REUSE_INV=1 src/cfd_bsr_sme_p34_prep.S | "$assembler" \
    -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj -o "$objects/cfd_bsr_sme_p35_prep_combined.o"
phase5=(sme-p4-s5-res sme-p4-s5-pack sme-p5-s6-fixed sme-p5-s6-scratch
        sme-p5-s6 sme-p5-s6-factor sme-p5-s6-combined)
for backend in "${phase5[@]}"; do
    fast_pack=0
    fp32=0
    scratch=0
    prep="$objects/cfd_bsr_sme_p34_prep.o"
    extra=()
    if [[ $backend == sme-p4-s5-pack ]]; then
        fast_pack=1
    fi
    if [[ $backend == sme-p5-s6* ]]; then
        fp32=1
        prep="$objects/cfd_bsr_sme_p35_prep.o"
        extra=("$objects/cfd_bsr_sme_p35_solve.o")
        case "$backend" in
            sme-p5-s6) prep="$objects/cfd_bsr_sme_p35_prep_reuse.o" ;;
            sme-p5-s6-factor) prep="$objects/cfd_bsr_sme_p35_prep_factor.o" ;;
            sme-p5-s6-combined) prep="$objects/cfd_bsr_sme_p35_prep_combined.o" ;;
        esac
        if [[ $backend != sme-p5-s6-fixed ]]; then
            scratch=1
        fi
    fi
    for extension in "" -gem5; do
        timing=()
        if [[ -n $extension ]]; then
            timing=(-DCFD_BSR_GEM5)
        fi
        "${arm[@]}" "${route_flags[@]}" "${timing[@]}" "${za_flags[@]}" \
            "-DCFD_BSR_ARM_BACKEND=\"$backend\"" -DCFD_SME_P34=3 -DCFD_SME_P34_FAST_EXACT=1 \
            -DCFD_SME_P34_FAST_PACK="$fast_pack" -DCFD_SME_P34_FP32="$fp32" -DCFD_SME_P35_PREP_SCRATCH="$scratch" \
            "${driver[@]}" src/cfd_bsr_sme_p34.c \
            "$objects/cfd_bsr_sme.o" "$objects/cfd_bsr_fast_vec.o" "$objects/cfd_bsr_sme_prep8.o" \
            "$prep" "$objects/cfd_bsr_sme_p34_solve.o" "${extra[@]}" \
            -lm -o "$bin/$backend$extension"
    done
done
