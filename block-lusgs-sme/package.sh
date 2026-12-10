#!/usr/bin/env bash
# Build a portable archive from the project checkout.
set -euo pipefail
cd "$(dirname "$0")"
full=
phase01=
for arg in "$@"; do
    case "$arg" in
        --full) full=-full ;;
        --phase01) phase01=-phase01 ;;
        *) echo 'usage: ./package.sh [--phase01] [--full]' >&2; exit 2 ;;
    esac
done
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
kit="$stage/block-lusgs-sme"
mkdir -p "$kit/bin" "$kit/data"
BIN_DIR="$stage/bin" ./build.sh
cp -r src build.sh run.py README.md "$kit/"
cp "$stage/bin/"{probe,scalar,sme-sweep,sme-full} "$kit/bin/"
if [[ -n $phase01 ]]; then
    cp "$stage/bin/"{sve-a,sme-a,sme-a-prep8,sme-a-dinv,sme-a-svetrsv} "$kit/bin/"
    mkdir -p "$kit/spmv"
    BIN_DIR="$stage/spmv" bash ../spmv_test/build.sh
    BIN_DIR="$stage/spmv" bash ../spmv_test/fmopa/build.sh
    cp "$stage/spmv/"{bench,phase0_measure} "$kit/spmv/"
    cp ../spmv_test/{prepare.py,summarize.py,README.md} "$kit/spmv/"
fi
cp ../work/fastsolver-bsr-server-core0/smoke/mixed.cfd5bsr "$kit/data/smoke.cfd5bsr"
cp ../work/fastsolver-bsr-first-opt/solverfilename11-step10-4338.cfd5bsr "$kit/data/4338.cfd5bsr"
cp ../work/fastsolver-bsr-retest/4338.raw.bsr "$kit/data/"
if [[ -n $full ]]; then
    cp ../work/fastsolver-bsr-step1/solverfilename11-step10.cfd5bsr "$kit/data/112777.cfd5bsr"
    cp ../work/fastsolver-bsr-step1/solverfilename11-step10.raw.bsr "$kit/data/112777.raw.bsr"
fi
(
    cd "$kit"
    files=(bin/* data/*)
    if [[ -n $phase01 ]]; then
        files+=(spmv/*)
    fi
    sha256sum "${files[@]}" > SHA256SUMS
)
tar -C "$stage" -czf "$stage/package.tar.gz" block-lusgs-sme
mv "$stage/package.tar.gz" "${PACKAGE_DIR:-.}/block-lusgs-sme$phase01$full.tar.gz"
