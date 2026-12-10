#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
armcc=${ARM_CC:-aarch64-linux-gnu-gcc}
assembler=${LLVM_MC:-llvm-mc-15}
bin=${BIN_DIR:-.}
mkdir -p "$bin"
"$assembler" -triple=aarch64 -mattr=+sve,+sme,+sme-f64 -filetype=obj kernels.S -o "$bin/kernels.o"
"$armcc" -O3 -Wall -Wextra -Werror -std=c11 -march=armv8-a -static \
    bench.c "$bin/kernels.o" -lm -o "$bin/bench"
