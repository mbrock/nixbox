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

[webkit.nix](webkit.nix) fetches `bun-webkit-windows-amd64.tar.gz` from oven-sh/WebKit's
`autobuild-a0970ba02af34aa7d1e89ccc7ec1ffa95b700d79` release. That is the
commit Bun pins in `scripts/build/deps/webkit.ts`, and the sha256 comes from
Bun's `webkit.sha256`. Only the six static libraries and headers are kept. The
archive is 398 MB; the linked executable is 55 MB and the MSIX is 27 MB. The probe,
the [library](#embedding-the-library) and `probes/t3-bench` all link this one fetch.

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

- **Teardown**: releasing the context must destroy the VM cleanly and
  finalize the 20,000 objects still allocated plus the formerly protected one.
  `COMPLETE` is written only after this check, so a crash in teardown leaves
  no `COMPLETE` line.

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
| The API lock, held for the VM's whole life | A `JSLockHolder` around the final `JSGlobalContextRelease` | `probe.cpp` |

Bun's fork removes the `JSLockHolder` from `JSGlobalContextRelease` and
some other C API entry points, because Bun never releases the lock. Without
the lock the mutator has no heap access, and destroying the VM aborts on the
`hasAccessBit` release assertion in `Heap::setMutatorWaiting`, reached from
`Heap::shutDown`. `~JSLockHolder` drops its VM reference before unlocking, so
releasing the last context inside a holder destroys the VM under the lock, as
upstream JSC does. The probe calls the exported holder constructor and
destructor directly.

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

## Embedding the library

[library.nix](library.nix) packages the archive with everything this probe found an embedder
must supply, for apps that use JavaScriptCore's C API:

```nix
jsc = import ./probes/jsc/library.nix { xbox = xboxLib; };
# in the app: buildInputs = [ jsc ];  nativeBuildInputs = [ meson ninja xbox.pkgsXbox.buildPackages.pkg-config ];
```

```meson
executable('app', sources, dependencies: dependency('javascriptcore'))
```

`include/` holds the archive's `JavaScriptCore/`, `wtf/`, `bmalloc/` and `unicode/` headers,
and `nixbox-jsc.h`. `lib/` holds the six JSC and ICU libraries, linked from the fetch rather than
copied, and four built here:

| Library | Holds |
| --- | --- |
| `nixbox-jsc-shims.lib` | `shims.cpp`, `aot-tables.cpp`, `icu.cpp` and `hooks.cpp` |
| `nixbox-jsc-zstd.lib` | zstd's decoder, for the ICU hook |
| `nixbox-jsc-ntdll.lib`, `nixbox-jsc-kernelbase.lib` | import libraries from `probe.def` and `kernelbase.def` |

`lib/pkgconfig/javascriptcore.pc` adds `-DJS_NO_EXPORT=1`, which the static archive needs; without it
the headers declare the C API as DLL imports. It also gives the link order, so no other link
settings are needed:

- The shim library is linked with `/WHOLEARCHIVE`. The AOT tables are only `/alternatename`
  directives, and nothing refers to their object, so a normal archive search never loads them.
- The ntdll and KERNELBASE import libraries come before `WindowsApp.lib`, which the app compiler
  appends after everything else.
- zstd is an ordinary archive, so an app that links its own zstd keeps it.

The app must make two calls, declared in [nixbox-jsc.h](nixbox-jsc.h):

- **`nixbox_jsc_initialize(options)`, once, before any other JSC call.** It selects bmalloc's
  system-heap mode (`Malloc=1`) and sets JSC options, which JSC reads when it creates its first
  VM. `options` is NULL or space-separated options without the `JSC_` prefix, such as
  `"useJIT=false"`. Setting `JSC_*` environment variables later has no effect.
- **`nixbox_jsc_release_context(ctx)` instead of `JSGlobalContextRelease`.** It releases under
  a `JSLockHolder`, so destroying the VM does not abort (see the table above).

The package also needs the `codeGeneration` capability for the JIT. Every validated package has
declared it, including the no-JIT variants, so running without it is untested.

[library-check.nix](library-check.nix) is a Meson app that uses only `dependency('javascriptcore')`
and `nixbox-jsc.h`. Its `wine` attribute runs it under Wine 11, with the JIT and with
`useJIT=false`. Both pass every check:

- Intl through the ICU hook;
- a promise job;
- 2 million allocations;
- the T3 workload's checksums;
- teardown finalizing all 1000 objects under the lock.

JSC's compile reports show Baseline and DFG compiles with the JIT and none without it. Its MSIX
passes the import audit. **The library has not run on the Xbox yet.**

## Status

Under Wine 11.0 with a console host, every check passes in both variants,
including clean teardown. Wine accepts memory protections the console may
refuse, so it validates the link, the shims and the checks, not Xbox behavior.

On the Xbox Series X in Developer Mode (2026-12-14), the first run at commit
`0f0c357`, with both packages deployed under one lease from swa, **passed every
check before teardown in both variants**:

| | JIT | `JSC_useJIT=false` |
| --- | --- | --- |
| Evaluation, Intl, callbacks, GC | All passed; 20,000 of 20,000 finalized | All passed |
| Executable allocator | Valid; 57,440 → 61,952 bytes allocated | Invalid, 0 bytes |
| Compile reports | 8 Baseline, 10 DFG, 4 FTL (3 for OSR entry) | None |
| `hot(30000000)` | 120.5 ms | 381.0 ms |

So **all three JIT tiers run on the console**, through the desktop RWX
`VirtualAlloc` path with the `codeGeneration` capability, and run this loop
about three times as fast as the interpreter. That build then released its
context without the lock and aborted, as it did under Wine, and the process
exited within seconds.

The rerun at commit `32aed71` (both packages under one lease) **passed
everything, including teardown, with `COMPLETE: 0 failed checks` in both
variants**. VM destruction finalized all 20,000 remaining objects and the
formerly protected one. Both processes were still running 30 seconds after
launch, with the report on screen. The JIT variant took 120.8 ms with 8
Baseline, 9 DFG and 4 FTL compile reports; the no-JIT variant took 375.6 ms
with none. The SDL debug font draws the "ā" in "Vācija" as a box; `jsc.txt`
has the correct UTF-8.

## Limits

- Other C API entry points in Bun's fork may also skip the lock. The probe
  takes it only for teardown. JSC's debugging full collection
  (`JSSynchronousGarbageCollectForDebugging`) still aborts under Wine on an
  atom-table assertion in `Heap::collect`, even from inside a callback, so the
  probe relies on collections driven by allocation instead.
- The allocator shim neither returns memory to the system nor reports usage
  the way Bun's does. This is a functional probe, not a memory or performance
  measurement.
- Ahead-of-time compiled programs, Wasm streaming beyond its hash, the
  inspector and its sockets are not exercised.
- The archive is a Bun build artifact with no stable ABI. Moving to another
  WebKit commit may need different shims.
