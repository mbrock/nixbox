# Hermes on Xbox

This probe runs Meta's Hermes JavaScript engine, the one React Native ships,
inside an Xbox UWP app. The JavaScript is compiled ahead of time on Linux by
`hermesc` into Hermes bytecode; the console only loads and runs it. JS calls
C++ and C++ calls JS through JSI, React Native's engine interface. It passed all 12
checks on a real Xbox Series X ([results](#xbox-results-2026-12-14-utc)).

```sh
nix build .#hermes-probe -L
export UWP_DEVICE_URL=https://xbox.whale-justice.ts.net
nix run .#deploy-hermes-probe -- --screenshot build-output/hermes.png --crash-dumps
nix run .#xbox-lease -- release
```

## Build

[hermes.nix](hermes.nix) builds one pinned Hermes commit (tag
`hermes-v260318099.0.9`, the `hermes-compiler` react-native 0.89 depends on)
twice:

- `hermes-compilers`: Linux `hermesc`, `shermes`, and `hermes`. `hermesc`
  writes the app's `probe.hbc`; `shermes` compiles the VM's internal JavaScript
  during the cross build (`IMPORT_HOST_COMPILERS`).
- `hermes-xbox`: static `hermesvm_a.lib` and `jsi.lib` for the console, on the
  static CRT, with the source compiler included so the console can also
  evaluate JavaScript text.

Both use `HERMES_UNICODE_LITE` (no ICU, so no `Intl` and ASCII-only case
mapping/collation), no Boost.Context fibers, no debugger, and no JIT (Hermes
only has one for arm64).

Four adaptations make the cross build work, all local to the VM recipe:

- Like Microsoft's own "UWP" `hermes.dll` from hermes-windows, the VM is
  compiled against the desktop API partition: LLVM's support library calls
  `VerifyVersionInfoW` and friends.
- `_WINDOWS`, which MSVC's CMake defaults supply, is defined explicitly; without
  it Hermes takes its POSIX paths.
- `-Werror=undef` is dropped: LLVM headers test `__GNUC__`.
- Clang's own intrinsic headers are put ahead of the SDK's. The Xbox compiler
  wrapper searches the SDK's `crt/include` before Clang's resource directory, so
  `<emmintrin.h>` is MSVC's, whose SSE2 intrinsics are extern functions that
  fail to link. This affects any `pkgsXbox` code using SSE intrinsics, not just
  Hermes.

## Checks

The app writes `LocalState/nixbox/hermes-probe/report.txt` and draws it.
`COMPLETE: N checks, 0 failed` is the success line; a running process alone is
not. The checks: the Linux bytecode's version matches the VM's and passes its
sanity check; JS calls a C++ host function; C++ calls a JS callback per array
element; classes, destructuring, `Map`, JSON, generators, BigInt, RegExp, typed
arrays; a `TypeError` caught in JS; `async`/`await` drained from the microtask
queue; source compiled on the console; a JS `throw` caught in C++ as
`jsi::JSError`. A full GC then reports heap size, and every frame the render
loop calls a JS function and draws its result.

## Xbox results (2026-12-14 UTC)

The MSIX built from commit `7f48ba0` (sha256 `c7c62e2e…99e8cb`) was deployed
under the console lease from the tailnet runner and ran on a real Xbox Series X
(pid 3328, no crash dump). Its LocalState report:

```text
VM bytecode version 99, probe.hbc version 99, 4988 bytes
PASS Linux hermesc output is valid bytecode for this VM
PASS JS calls a native function
PASS Native code calls a JS callback
PASS Classes and super calls
PASS Destructuring, Map, arrow functions
PASS JSON round-trip
PASS Generators
PASS BigInt, RegExp, typed arrays
PASS Exceptions unwind inside JS
PASS async/await through the microtask queue
PASS Source compiled and run on the console
PASS JS exception reaches C++ as jsi::JSError
Heap after full GC: 178 KB allocated, 8192 KB heap
COMPLETE: 12 checks, 0 failed
```

The per-frame JS callback was still drawing when the screenshot was taken, 198
frames in. One run is not evidence of suspend/resume or long-term reliability.

![Hermes's 12 passing checks and the per-frame JS callback on the Xbox](../../docs/assets/hermes-probe.png)
