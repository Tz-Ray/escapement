#!/usr/bin/env bash
# Puts QEMU and the linker for RISC-V into ~/.cache/escapement, or $CACHE, where the Makefile looks for them. For Ubuntu 24.04
# on x86-64; needs no root. The compiler is clang-18 of Ubuntu, which has to be there already.
set -euo pipefail

cache=${CACHE:-$HOME/.cache/escapement}
mkdir -p "$cache/dl"

# fetch FILE SHA256 URL...: the first URL that works. A file that is there already is checked, not fetched.
fetch() {
    local file=$cache/dl/$1 hash=$2 url
    shift 2
    for url in "$@"; do
        [ -e "$file" ] && break
        curl --fail --location --silent --show-error --retry 3 --output "$file.part" "$url" && mv "$file.part" "$file"
    done
    echo "$hash  $file" | sha256sum --check --quiet
}

if [ ! -x "$cache/qemu/bin/qemu-system-riscv64" ]; then
    archive=xpack-qemu-riscv-9.2.4-1-linux-x64.tar.gz
    fetch "$archive" 7cd69277dcf32bb024351ea225d549577713302cc5141444bad12836d5967b8c \
        "https://github.com/xpack-dev-tools/qemu-riscv-xpack/releases/download/v9.2.4-1/$archive"
    mkdir -p "$cache/qemu"
    tar -xzf "$cache/dl/$archive" -C "$cache/qemu" --strip-components=1
fi

if [ ! -x "$cache/lld/usr/lib/llvm-18/bin/ld.lld" ] && ! command -v ld.lld-18 > /dev/null; then
    package=lld-18_18.1.3-1ubuntu1_amd64.deb
    fetch "$package" c574594d714bf445f4c2323fa99374c05b79be09a3899edbf9d4b7265c9ccc57 \
        "https://archive.ubuntu.com/ubuntu/pool/universe/l/llvm-toolchain-18/$package" \
        "https://launchpad.net/ubuntu/+archive/primary/+files/$package"
    dpkg -x "$cache/dl/$package" "$cache/lld"
fi

"$cache/qemu/bin/qemu-system-riscv64" --version | head -n 1
if [ -x "$cache/lld/usr/lib/llvm-18/bin/ld.lld" ]; then "$cache/lld/usr/lib/llvm-18/bin/ld.lld" --version; else ld.lld-18 --version; fi
