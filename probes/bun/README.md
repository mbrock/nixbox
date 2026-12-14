# Bun on Xbox

**Bun 1.4.4, cross-built from source on Linux, runs JavaScript inside an Xbox
UWP package on a real Xbox Series X in Developer Mode.** An SDL host app starts
the unmodified Bun runtime as a child process; Bun's JSC JIT compiles on the
console, and its native crypto and `fs` work.

![The probe's report on the Xbox: every import resolves, both runs pass](../../docs/assets/bun-probe.png)

This is a Developer Mode experiment. The host deliberately imports desktop
`CreateProcessW` and `LoadLibraryExW`, which the app partition of the SDK hides.
It is not a Store-compliant design or a supported Bun platform.

## Build and run

Bun is built with Bun's own build system, outside Nix, then packaged by Nix:

```sh
bun_exe=$(probes/bun/build-bun.sh)     # about 6 minutes on 32 cores
nix build --impure -o build-output/bun-probe --expr "(import ./probes/bun/probe.nix {
  xbox = (builtins.getFlake \"git+file://$PWD\").lib.x86_64-linux;
  bun = $bun_exe; })"
export UWP_DEVICE_URL=https://xbox.whale-justice.ts.net
nix run .#deploy -- build-output/bun-probe --screenshot build-output/bun-probe.png --crash-dumps
nix run .#xbox-lease -- release
```

[build-bun.sh](build-bun.sh) clones `bun-v1.4.4` and runs Bun's
`windows-x64-release` cross profile, with LTO off for faster links. It needs
three adaptations, all outside Bun's source:

- LLVM 23 comes from this flake's Nixpkgs. Its unwrapped `clang` links Linux
  executables against `/lib/ld64.so.1`, so the script wraps `clang` and
  `clang++` to give host links (Rust build scripts) the system loader.
- The live Visual Studio manifest no longer lists the SDK 10.0.26100 headers
  that Bun pins, so the xwin splat uses nixbox's pinned
  [channel manifest](../../nix/xwin-channel.json).
- The Rust nightly comes from Bun's `rust-toolchain.toml`, and nasm from Nixpkgs.

[xboxify.py](xboxify.py) is the only change to Bun's output. It patches the
image to the GUI subsystem 6.2 and sets the AppContainer flag, and it lists the
exe's imports for the on-device check. The 108 MB exe ships as package data
beside the host.

## What the probe checks

The host writes `LocalState/nixbox/bun-probe/bun.txt`, flushing each line, and
shows it on screen. Only `COMPLETE: 0 failed checks` counts as success.

1. **Imports.** Every function `bun.exe` imports, eager and delay-loaded, is
   resolved by loading its DLL and looking up its name.
2. **Running Bun.** `bun.exe -e EXPR` runs with stdout and stderr redirected
   to a LocalState file, once as built and once with `BUN_JSC_useJIT=0`. The
   expression computes `fib(27)` and a SHA-256 with `Bun.CryptoHasher`, and
   writes its output with `fs.writeFileSync`. Both outputs must contain the
   values computed independently on Linux. `numberOfDFGCompiles(fib)` reports
   whether JSC's optimizing JIT ran.
3. **Loading.** `LoadLibraryExW(bun.exe)` has the loader resolve every eager
   import, exactly as process start does.

[wine-driver.c](wine-driver.c) runs the same checks as a desktop console
program under Wine, so a host-logic bug can be found without the console.

## Xbox result (2026-12-14)

The package with SHA256
`5fcfacab942ad26c67634dbdd1bfa93038587472ffbb7946193113324c66f481` was
deployed under the console lease, and its report from LocalState reads:

| Check | Result on the Xbox |
| --- | --- |
| Imports | 15 DLLs and 458 names, none missing, including the 322 eager KERNEL32 names |
| `bun -e` with the JIT on | Exit 0. Output correct on stdout and through `fs`; 1 DFG compile of `fib` |
| `bun -e` with `useJIT=0` | Exit 0. Output correct; DFG reports 1000000, its "cannot compile" sentinel |
| Mapping `bun.exe` | Loaded at `00007FF63D8C0000` |
| Final line | `COMPLETE: 0 failed checks`, about 5 seconds after launch |

Both runs printed:

```
bun 1.4.4 38afee6c
platform win32 x64
fib(27) 196418
sha256(nixbox) c1fe99c9e558a069
json {"xbox":[1,4,9]}
```

The host was still running after the checks, and the console kept no crash
dump for the package. The first deployment failed every check before reaching
Bun, because SDL's UCS-2 conversion gave the host empty paths. The host now uses
`MultiByteToWideChar`.

## Limits and next steps

These results establish a short `bun -e` run as a child process. They do not
cover:

- **Networking.** `fetch`, `Bun.serve` and DNS were not exercised, and the
  package declares no network capability.
- **Workers, subprocesses from JS, FFI and N-API addons.**
- **Long runs and suspend/resume.**
- **Launching Bun directly.** `bun.exe` was never the package's own entry
  point. A UWP activation of Bun without a CoreWindow is untested.

Running Bun in-process, so that JS can drive the app's UI, needs Bun linked as
a library with an embedding entry point. Bun's build does not produce that
today.
