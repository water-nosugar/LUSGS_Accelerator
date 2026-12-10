#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
armcc=${ARM_CC:-aarch64-linux-gnu-gcc}
assembler=${LLVM_MC:-llvm-mc-15}
bin=${BIN_DIR:-.}
mkdir -p "$bin"
objects=$(mktemp -d)
trap 'rm -rf "$objects"' EXIT
"$assembler" -triple=aarch64 -mattr=+sve,+sme,+sme-f64 \
    -filetype=obj phase0_loops.S -o "$objects/phase0_loops.o"
"$armcc" -O3 -Wall -Wextra -Werror -std=c11 -march=armv8-a -static \
    phase0_measure.c "$objects/phase0_loops.o" -lm -o "$bin/phase0_measure"
