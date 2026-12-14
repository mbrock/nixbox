# T3 Code engine benchmark on Xbox

These Xbox UWP packages time the [shared T3 Code workload](workload/README.md) on the engines a
React Native port of T3 Code could ship: QuickJS, Hermes and JavaScriptCore. Every package runs
the same bundled `workload.js` that the [Bun harness](../bun/README.md) runs, through the same
timing and checks. It reports startup, `benchInit`, 64 thread switches, and 2000 streamed
updates with p50, p95, max and the number over 16.67 ms. Every run's checksums must match the
workload's expected values.

| Attribute | Engine | Loads |
| --- | --- | --- |
| `quickjs` | QuickJS 2026-06-04 from react-native-xbox-360, with the React Native port's fixes | `workload.js`, compiled on the console |
| `quickjs-bytecode` | the same | `workload.qbc`, written on Linux by the same QuickJS (`qjs-compile.c`) |
| `hermes` | Hermes 260318099.0.9 (react-native 0.89's), the static VM from [probes/hermes](../hermes/README.md) | `workload.js`, compiled on the console |
| `hermes-bytecode` | the same | `workload.hbc` from Linux `hermesc -O -emit-binary`, as React Native ships |
| `jsc` | JavaScriptCore from Bun's prebuilt archive, with [probes/jsc](../jsc/README.md)'s shims; JIT on | `workload.js` |
| `jsc-nojit` | the same with `JSC_useJIT=false` | `workload.js` |

## Build and run

Use `t3-bench-<attribute>` for any row above. For example:

```sh
nix build .#t3-bench-hermes-bytecode
nix run .#deploy-t3-bench-hermes-bytecode -- --screenshot build-output/t3-hermes-bytecode.png --crash-dumps
nix run .#xbox-lease -- release
```

Each package writes `report.txt` and `samples.csv` (every timed call: `run,phase,index,ms`) to
`LocalState/nixbox/t3-bench-<attribute>/` and shows the report on screen. The report ends with
`COMPLETE: N failed checks`; a report without that line did not finish.

[run-xbox.sh](run-xbox.sh) builds, deploys and runs all six under one lease. It waits for
`COMPLETE`, fetches both files and a screenshot into `build-output/t3-bench/<attribute>/`,
and stops each app and waits for it to exit before the next one starts. Stopping takes one
CSRF token from the Device Portal's root, as openappx does. The first console run sent none,
so its stops were refused. Only one benchmark process was left at the end, so the console
seems to have closed each app when the next one launched:

```sh
export UWP_DEVICE_URL=https://xbox.whale-justice.ts.net
nix run .#xbox-lease -- run --ttl 2400 -- probes/t3-bench/run-xbox.sh
```

`nix build .#checks.x86_64-linux.t3-bench-linux` runs the same QuickJS configuration on Linux, on the source
and on the bytecode, and fails the build on any wrong checksum.

## What a run measures

On the console, the app starts a thread with a 16 MB stack to run the benchmark. The main thread
keeps drawing the report at vsync, as a UI thread would. A launch runs three times, each time
in a fresh engine within the same process. Each run:

| Line | Timed |
| --- | --- |
| `engine` | Creating the runtime and context |
| `read` | Reading the workload file from the package |
| `compile/load` | QuickJS: `JS_Eval` with `COMPILE_ONLY`, or `JS_ReadObject` for bytecode. Hermes: `prepareJavaScript`. JSC: nothing, since its C API cannot compile without running |
| `top level` | Running the script's top level. This is mostly the workload **generating its synthetic data** (the 750 KB shell and every frame), not app startup |
| `init` | `benchInit()`: parse the shell snapshot, reduce, build the sidebar |
| `switch` | `benchSwitch(0..63)`: one thread switch each |
| `update` | `benchUpdate(0..1999)`: one streamed frame each, into the last thread opened |

The engine holds the three functions, so a timed call is the call alone, from C++ through the
engine's embedding API (QuickJS C API, JSI, JSC C API), with `std::chrono::steady_clock`.
The statistics match the Bun harness exactly: samples are sorted, the median is `ms[n/2]`, p95 is
`ms[min(n*95/100, n-1)]`, max is `ms[n-1]`, and a miss is a call over 16.67 ms. There is no
warm-up, and no samples are discarded. The checks compare `benchInit`'s value and the FNV-1a
folds of the switch and update results with `benchInfo.expected`, and require runs 2 and 3 to
match run 1. Each report also gives heap statistics (QuickJS, Hermes) and teardown time.

## Not measured

- **Rendering, layout and React itself.** The workload is T3 Code's reducers and view model.
  React reconciliation, Yoga, text and drawing come on top of every update.
- **Transport.** Frames are JSON strings already in memory: `JSON.parse` is timed, but receiving
  them from a socket is not.
- **Real bundle startup.** The workload is 26 KB, and its top level builds the test data.
  `compile/load` scales with bundle size; `top level` measures the data generator and should not
  be read as startup. Process launch is not timed either.
- **JSI-heavy traffic.** Each step makes one native-to-JS call. Host objects, TurboModules and
  calls back into native code are not exercised.
- **Hermes options the probe build leaves out.** There is no Intl (Unicode-lite build) and no
  JIT (Hermes has one only for arm64). Static Hermes native compilation and the Hermes V1 VM
  are not tried.
- **Other QuickJS builds.** quickjs-ng is not tested, nor are 64-bit BigInt limbs, which need
  compiler-rt.
- **JSC as Bun ships it.** JSC's allocation goes to the CRT heap through the probe's shim, not
  Bun's mimalloc, so its memory behaviour is not representative, and the report has no heap
  statistics. The JIT needs the `codeGeneration` capability; it runs in Developer Mode, but
  whether a retail Store submission may use it has not been checked here.
- **Repeated sessions and memory pressure.** Three runs per launch say nothing about
  long-running behaviour, suspend and resume, or memory limits.

## Xbox Series X results (2026-12-14)

All six variants passed on the console. Every check passed in all 3 runs, each report ends with
`COMPLETE: 0 failed checks`, and no crash dumps were written. The packages were built from
`97ffa45` (which contains this harness) and run one after another under one lease with
`run-xbox.sh`. The reports, every sample and the screenshots are in [results/](results).
**No variant had an update or a switch over 16.67 ms.**

| Variant | compile/load | top level | init | ready, run 1 / run 3 | switch p50 / p95 / max (over) | update p50 / p95 / max (over) |
| --- | --- | --- | --- | --- | --- | --- |
| QuickJS source | 1.92 | 264 | 18.4 | 333 / 284 | 0.72 / 1.55 / 1.92 (0) | 0.58 / 11.26 / 12.70 (0) |
| QuickJS bytecode | 0.17 | 263 | 18.6 | 339 / 283 | 0.72 / 1.54 / 1.90 (0) | 0.59 / 11.54 / 13.45 (0) |
| Hermes source | 7.78 | 198 | 15.9 | 275 / 223 | 0.47 / 1.05 / 1.25 (0) | 0.53 / 11.70 / 13.15 (0) |
| Hermes bytecode | 0.00 | 154 | 13.4 | 220 / 169 | 0.42 / 0.91 / 2.59 (0) | 0.39 / 10.40 / 12.13 (0) |
| JSC with JIT | — | 49 | 10.7 | 183 / 62 | 0.24 / 0.55 / 3.10 (0) | 0.09 / 1.84 / 4.84 (0) |
| JSC without JIT | — | 155 | 12.1 | 240 / 169 | 0.37 / 1.50 / 3.43 (0) | 0.48 / 6.62 / 8.70 (0) |

All times are in ms. The startup columns are from run 3. "Ready" adds engine creation, the
file read, compile/load, the top level and init, and run 1 includes the process's first-use
costs. Switches and updates pool all 3 runs, 192 and 6000 samples, with the harness's
statistics.

**The sidebar frames set the budget.** 263 of the 2000 updates also rebuild the 1200-thread
sidebar. On the interpreters each of those takes 10 to 11.5 ms (mean 11.2 ms on QuickJS, 10.1
ms on Hermes bytecode), so those frames leave React, layout and drawing only about 5 ms. Every
other update stays under 1 ms on every engine.

**Hermes bytecode beats QuickJS on every measure.** Its update median is 33% lower, p95 is 8%
lower, init is 27% faster and the top level is 42% faster. Loading it costs nothing, where
QuickJS compiles source in 1.9 ms and loads bytecode in 0.17 ms. The cost is memory: Hermes
keeps a 20 MB heap where QuickJS has 9.6 MB allocated. QuickJS bytecode is no faster than
QuickJS source once loaded.

**JSC's JIT is far ahead** (0.09 ms median and 1.8 ms p95 for updates, 49 ms top level), but
it depends on the `codeGeneration` capability and a Bun build artifact; see the limits above.
Without the JIT, JSC's p95 is still lower than Hermes's.

### Under Wine

Before the console run, every Windows build also passed every check under Wine 11 on the orb's
shared x86 host. Its timings ranked the engines in the same order, so Wine is a fair
correctness check and a rough guide to speed.

## Files

`bench.cpp` is the engine-neutral runner, and `engine-*.cpp` holds one engine each. `app.cpp`
is the SDL host, and `cli.cpp` the console driver used on Linux and under Wine (installed in
the build's `libexec/`, not packaged). `qjs-compile.c` writes QuickJS bytecode on Linux.
`default.nix` patches QuickJS's source as [ports/react-native/app.nix](../../ports/react-native/app.nix)
does, except that it chooses 32-bit BigInt limbs on every platform so Linux and the console
agree. It fetches the same Bun WebKit archive as `probes/jsc/probe.nix` and compiles that probe's
shims from their directory.
