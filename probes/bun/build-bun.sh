#!/usr/bin/env bash
# Cross-build Bun's windows-x64 release from source on x86_64 Linux.
#
#   probes/bun/build-bun.sh [WORK_DIR]       (default: build-output/bun)
#
# Prints the path of bun.exe. Needs Nix, rustup, and a system Bun to run Bun's
# build scripts; everything else comes from this flake's Nixpkgs or the web:
#   - LLVM 23 from Nixpkgs, with clang/clang++ wrapped so host links (Rust
#     build scripts) use the system loader instead of Nix's /lib/ld64.so.1;
#   - an xwin splat of SDK 10.0.26100 + CRT 14.44.17.14 + ATL, resolved
#     through nixbox's pinned VS channel manifest: the live manifest no longer
#     carries those SDK headers;
#   - the Rust nightly from Bun's rust-toolchain.toml and nasm.
# A cold build takes about six minutes on 32 cores.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
work=$(realpath -m "${1:-$repo/build-output/bun}")
tag=bun-v1.4.4
mkdir -p "$work"
cd "$work"

[[ -d src ]] || git clone --depth 1 --branch "$tag" https://github.com/oven-sh/bun src

pkgs="let f = builtins.getFlake \"git+file://$repo\"; in import f.inputs.nixpkgs { system = \"x86_64-linux\"; }"
nix build --impure -o llvm23 --expr "let pkgs = $pkgs; l = pkgs.llvmPackages_23; in
  pkgs.symlinkJoin { name = \"llvm23-bun\"; paths = [ l.clang-unwrapped l.clang-unwrapped.lib l.lld l.llvm l.llvm.dev ]; }"
nix build --impure -o nasm --expr "($pkgs).nasm"

rm -rf llvm && mkdir -p llvm/bin
for d in llvm23/*; do [[ $(basename "$d") == bin ]] || ln -s "$(readlink -f "$d")" llvm/; done
for f in llvm23/bin/*; do ln -s "$(readlink -f "$f")" "llvm/bin/$(basename "$f")"; done
for n in clang clang++; do
  real=$(readlink -f "llvm23/bin/$n")
  rm "llvm/bin/$n"
  cat >"llvm/bin/$n" <<EOF
#!/usr/bin/env bash
for a in "\$@"; do case "\$a" in -c|-E|-S|-M|-MM|-fsyntax-only|--target=*windows*|*-pc-windows-msvc) exec -a "\$0" $real "\$@";; esac; done
exec -a "\$0" $real "\$@" -Wl,-dynamic-linker,/lib64/ld-linux-x86-64.so.2
EOF
  chmod +x "llvm/bin/$n"
done

if [[ ! -d winsysroot/VC ]]; then
  xwin=xwin-0.9.0-x86_64-unknown-linux-musl
  [[ -x $xwin/xwin ]] || curl -sSL "https://github.com/Jake-Shadle/xwin/releases/download/0.9.0/$xwin.tar.gz" | tar xz
  "$xwin/xwin" --accept-license --manifest "$repo/nix/xwin-channel.json" --arch x86_64,aarch64 \
    --sdk-version 10.0.26100 --crt-version 14.44.17.14 --include-atl --cache-dir xwin-cache \
    splat --use-winsysroot-style --preserve-ms-arch-notation --include-debug-libs --output winsysroot
fi

toolchain=$(sed -n 's/^channel = "\(.*\)"/\1/p' src/rust-toolchain.toml)
rustup toolchain install "$toolchain" --profile minimal -c rust-src -t x86_64-pc-windows-msvc >&2

cd src
bun install >&2
PATH="$work/nasm/bin:$PATH" BUN_TOOLCHAIN_LLVM="$work/llvm" WINDOWS_SYSROOT="$work/winsysroot" \
  bun scripts/build.ts --profile=windows-x64-release --lto=off >&2
echo "$work/src/build/release-windows-x64/bun.exe"
