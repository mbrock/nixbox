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

`default.nix` takes `{ xbox, hermes ? <probes/hermes/hermes.nix> }` and returns these packages,
plus `linux-check`, `workload`, `workloadQbc`, `workloadHbc` and `qjsCompile`. Without a flake
attribute:

```sh
nix build --impure --expr '(import ./probes/t3-bench {
  xbox = (builtins.getFlake "git+file://'$PWD'").lib.x86_64-linux; }).hermes-bytecode'
nix run .#deploy -- result --screenshot build-output/t3-hermes-bytecode.png --crash-dumps
```

Each package writes `report.txt` and `samples.csv` (every timed call: `run,phase,index,ms`) to
`LocalState/nixbox/t3-bench-<attribute>/` and shows the report on screen. The report ends with
`COMPLETE: N failed checks`; a report without that line did not finish.

[run-xbox.sh](run-xbox.sh) builds, deploys and runs all six under one lease. It waits for
`COMPLETE`, fetches both files and a screenshot into `build-output/t3-bench/<attribute>/`,
and stops each app before the next one starts:

```sh
export UWP_DEVICE_URL=https://xbox.whale-justice.ts.net
nix run .#xbox-lease -- run --ttl 2400 -- probes/t3-bench/run-xbox.sh
```

`linux-check` runs the same runner and QuickJS configuration natively on Linux, on the source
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

## Off-console results (not Xbox numbers)

Run 2 of each Windows build under Wine 11 on the orb's shared 4-vCPU x86 host. This checks that
every build is correct (all checks pass in every variant). Its timings only roughly suggest the
console's:

| | compile/load | top level | init | switch p50 / p95 / max | update p50 / p95 / max | updates over 16.67 ms |
| --- | --- | --- | --- | --- | --- | --- |
| QuickJS source | 1.33 | 185.5 | 13.3 | 0.54 / 1.16 / 1.41 | 0.44 / 8.10 / 9.21 | 0 |
| QuickJS bytecode | 0.07 | 189.8 | 13.9 | 0.53 / 1.12 / 1.45 | 0.47 / 8.21 / 16.68 | 1 |
| Hermes source | 5.29 | 127.7 | 9.9 | 0.31 / 0.72 / 1.03 | 0.33 / 6.94 / 14.67 | 0 |
| Hermes bytecode | 0.00 | 108.0 | 8.1 | 0.27 / 0.56 / 2.27 | 0.24 / 6.01 / 7.41 | 0 |
| JSC JIT | — | 32.7 | 7.8 | 0.18 / 0.44 / 1.51 | 0.05 / 1.02 / 2.87 | 0 |
| JSC no JIT | — | 103.9 | 7.1 | 0.20 / 0.84 / 1.92 | 0.27 / 4.13 / 15.00 | 0 |

All times are in ms. The slow updates, around p95, are the frames that also rebuild the
1200-thread sidebar.

## Xbox results

Pending: the packages are waiting for a leased run on the Series X.

## Files

`bench.cpp` is the engine-neutral runner, and `engine-*.cpp` holds one engine each. `app.cpp`
is the SDL host, and `cli.cpp` the console driver used on Linux and under Wine (installed in
the build's `libexec/`, not packaged). `qjs-compile.c` writes QuickJS bytecode on Linux.
`default.nix` patches QuickJS's source as [ports/react-native/app.nix](../../ports/react-native/app.nix)
does, except that it chooses 32-bit BigInt limbs on every platform so Linux and the console
agree. It fetches the same Bun WebKit archive as `probes/jsc/probe.nix` and compiles that probe's
shims from their directory.
