#!/usr/bin/env bash
# Verify the versioned inputs before building or packaging. Never rewrite the lock.
set -euo pipefail
cd "$(dirname "$0")/../.."
version=phase22-k3-v1
base=baselines/$version
results=results/kp920-p22
sha256sum --quiet -c "$base/SHA256SUMS"
python3 -B "$results/verify.py"
case ${1:-check} in
    check) exit 0 ;;
    rebuild|package) ;;
    *) echo "usage: $0 [check|rebuild|package NEW_ARCHIVE.tar.xz]" >&2; exit 2 ;;
esac
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tree="$tmp/$version"
mkdir "$tree"
# Only listed files enter the build. Avoid stale binaries or untracked includes.
cut -c67- "$base/SHA256SUMS" | xargs -d '\n' cp --parents -t "$tree"
cp "$base/SHA256SUMS" "$tree/$base/"
(
    cd "$tree"
    sha256sum --quiet -c "$base/SHA256SUMS"
    bash build_phase22.sh ctrl b2-d1a-d2b b2-d2b d1a-d2b b2-d1a
    mkdir native
    cp "$results/run.sh" "$base/native.sha256" native/
    cp bin/p22/{probe,ctrl,b2-d1a-d2b,b2-d2b,d1a-d2b,b2-d1a,test-*} native/
    cd native
    # p18vm64 and ctrl were identical in both measured batches.
    cp ctrl frozen
    cp test-ctrl test-frozen
    grep -v '  data/' native.sha256 | sha256sum -c -
    sha256sum run.sh test-* > tests.sha256
)
echo PHASE22_REBUILD_VERIFIED
if [[ $1 == package ]]; then
    dest=${2:?specify a new .tar.xz path relative to block-lusgs-sme or absolute}
    [[ ! -e $dest && ! -e $dest.sha256 ]] || { echo "Refusing to replace $dest" >&2; exit 1; }
    rm -r "$tree/bin"
    tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner \
        --mode='u+rwX,go+rX,go-w' -C "$tmp" -cJf "$tmp/bundle.tar.xz" "$version"
    mv "$tmp/bundle.tar.xz" "$dest"
    (cd "$(dirname "$dest")" && sha256sum "$(basename "$dest")") > "$dest.sha256"
fi
