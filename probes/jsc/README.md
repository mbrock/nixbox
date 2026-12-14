# JavaScriptCore on Xbox (Bun's prebuilt)

This probe embeds JavaScriptCore through its public C API, linked from the
**prebuilt Windows x64 archive Bun publishes**, without building WebKit. It is
a feasibility check, not a JavaScript runtime package.

```sh
./build jsc-probe
nix run .#deploy-jsc-probe -- --screenshot build-output/jsc.png

# Same code with JSC_useJIT=false, for the interpreter baseline.
./build jsc-probe-nojit
nix run .#deploy-jsc-probe-nojit -- --screenshot build-output/jsc-nojit.png
```

`probe.nix` fetches `bun-webkit-windows-amd64.tar.gz` from oven-sh/WebKit's
`autobuild-a0970ba02af34aa7d1e89ccc7ec1ffa95b700d79` release. That is the
commit Bun pins in `scripts/build/deps/webkit.ts`, and the sha256 comes from
Bun's `webkit.sha256`. Only the six static libraries and headers are kept. The
archive is 398 MB; the linked executable is 55 MB and the MSIX is 27 MB.

The app writes `jsc.txt` and `compile.txt` below
`SDL_GetPrefPath("nixbox", "jsc-probe")` in the package's LocalState, and shows
`jsc.txt` on screen. A missing `COMPLETE` line means the run did not finish.

## What it checks

- **Evaluation**: arithmetic, JSON, sorting, Unicode string length, `Date`,
  RegExp with a callback, a thrown `TypeError`, a `SyntaxError`, and a promise
  job that runs after evaluation returns.
- **Intl**, through Bun's compressed ICU data: en-US and de-DE number
  formatting, a long en-US date and a Latvian region display name.
- **Native callbacks**: 100,000 calls from a JS loop into a C function with an
  independently computed sum, and a native exception caught in JS.
- **Garbage collection**: 20,000 dropped objects of a class with a finalizer,
  50,000 reachable objects, and 3 million short-lived allocations. The probe
  checks that every dropped object was finalized, that a protected object was
  not, and that the reachable objects are intact.
- **JIT evidence**: JSC's executable allocator state and bytes before and after
  a hot loop, the loop's time, and per-tier compile reports (JSC's
  `reportBaseline/DFG/FTLCompileTimes`) written to `compile.txt`. The screen
  shows how many Baseline, DFG and FTL lines that log has.

After `COMPLETE`, the app destroys the context and prints `teardown: OK`.
That step is an observation, not a check: see the limits below.

## What the embedder supplies

Bun's archive is built for Bun, which links JSC against its own allocator and
code. This probe replaces those parts:

| Bun supplies | This probe | File |
| --- | --- | --- |
| Its allocator's `mi_*` C interface | The CRT heap, with a size header per block | `shims.cpp` |
| An arena for JSC's Structure heap | `Malloc=1`, bmalloc's system-heap mode, so JSC carves that range itself | `probe.cpp` |
| `Bun__` hooks: removed features, SHA-1 for Wasm streaming | No trimmed features; a small SHA-1 | `shims.cpp` |
| Ahead-of-time builtin tables from its code generator | Zero-filled tables, since nothing compiled ahead of time runs | `aot-tables.cpp` |
| `bun_icu_maybe_decompress`, for zstd-compressed ICU items | zstd's decoder with the archive's own dictionary | `icu.cpp` |

Without the ICU hook, number and date formatting throw and display names fall
back to codes. Imports also need care. `RtlAddGrowableFunctionTable`, which
registers unwind data for JIT code, is resolved from ntdll. Functions whose API
sets no validated nixbox app had loaded are resolved from KERNELBASE, as the
[SBCL platform probe](../sbcl-platform/README.md) did. Registry and
`SHGetFolderPathW` calls become local stubs that report "not found", because
the PE import audit bans registry imports. The archive's static `/MT` CRT
matches nixbox's, and its other CRT, STL and Win32 references resolve without
changes to the shared toolchain. **No source rebuild of WebKit or Bun was
needed.**

## Status

Under Wine 11.0 with a console host, every check passes in both variants. The
JIT variant compiled 7 functions with Baseline, 8 with DFG and 2 with FTL;
`hot(30000000)` took 149 ms with the JIT and 445 ms without it. Wine accepts
memory protections the console may refuse, so this validates the link, the
shims and the checks, not Xbox behavior.

Xbox results: not yet run.

## Limits

- JSC's debugging full collection (`JSSynchronousGarbageCollectForDebugging`)
  and context teardown (`JSGlobalContextRelease`) abort under Wine on release
  assertions in `Heap::collect` and `Heap::shutDown`. Collections driven by
  allocation work. Which embedder assumption these assertions check is not yet
  established.
- The allocator shim neither returns memory to the system nor reports usage
  the way Bun's does. This is a functional probe, not a memory or performance
  measurement.
- Ahead-of-time compiled programs, Wasm streaming beyond its hash, the
  inspector and its sockets are not exercised.
- The archive is a Bun build artifact with no stable ABI. Moving to another
  WebKit commit may need different shims.
