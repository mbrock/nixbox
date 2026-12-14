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

## Driving a UI over pipes

`ipc = true` builds a separate package, `Nixbox.bun-ipc`. It tests whether a
persistent Bun child process can run an interactive app's logic without
rebuilding Bun as a library. [ipc.js](ipc.js) owns a 16×9 grid with a cursor.
The host [ipc.c](ipc.c) sends simulated controller frames on Bun's stdin, one
line each, with zero to three d-pad, A or B events from a fixed seed. Bun
answers each frame with one line that batches the cursor position and every
tile the frame changed. The host applies only those updates to the grid it
draws. It also runs an independent C model of the same rules and compares the
cursor, every tile and Bun's FNV hash on every frame.

```sh
nix build --impure -o build-output/bun-ipc --expr "(import ./probes/bun/probe.nix {
  xbox = (builtins.getFlake \"git+file://$PWD\").lib.x86_64-linux;
  bun = $bun_exe; ipc = true; })"
nix run .#deploy -- build-output/bun-ipc --screenshot build-output/bun-ipc.png
```

One session runs these phases in order:

- **Lockstep:** 1000 frames, each sent after the previous update arrives.
- **Paced:** 600 frames at 60 Hz.
- **Pipelined:** 2000 frames written by a second thread without waiting.

Three shutdowns follow: `q` (Bun reports its frame count and hash, then exits),
closing Bun's stdin, and closing a kill-on-close job object holding the child,
as happens when the host dies. Under Wine, the check failed 3435 of 3600 frames
when `ipc.js` was deliberately given a wrong B rule.

![The IPC report and the grid Bun's updates drew, on the Xbox](../../docs/assets/bun-ipc.png)

Two Series X runs (2026-12-14) of the package with SHA256
`98a99d9e402504719fd3b94410ed53afb3f22f01274958e747594718c606b3d7`, each after
a fresh install:

| Measure | Run 1 | Run 2 |
| --- | --- | --- |
| Frames checked against the model | 3600, 0 mismatches | 3600, 0 mismatches |
| Lockstep round trip, ms (p50 / p95 / p99 / max) | 0.086 / 0.388 / 0.940 / 21.6 | 0.096 / 0.446 / 1.45 / 29.5 |
| Paced at 60 Hz, ms (p50 / p95 / p99 / max) | 0.210 / 0.419 / 1.58 / 39.8 | 0.208 / 0.438 / 20.4 / 55.5 |
| Paced updates after the next frame was due | 2 of 600 | 10 of 600 (over the probe's 1% budget) |
| Pipelined throughput; backlog delay p50 / max | 105,000 frames/s; 5.1 / 8.9 ms | 72,000 frames/s; 7.5 / 11.4 ms |
| Startup to `ready`, first launch / later | 599 / 47–48 ms | 511 / 42 ms |
| `q`: `bye`, then exit code 0 | 0.8 ms, then 16.9 ms | 1.2 ms, then 22.1 ms |
| Closing stdin: exit code 0 | 12.6 ms | 12.0 ms |
| Closing the job: child gone | 6.0 ms | 7.1 ms |
| Final line | `COMPLETE: 0 failed checks` | `COMPLETE: 1 failed checks` (the late frames) |

Both runs ended with `bye 3600 3163259341`, the model's own hash. Afterwards
only the host process was running, with no `bun.exe` and no crash dump for the
package.

The medians are far below a frame, but stalls of 20–55 ms occur and vary from
run to run. They could come from garbage collection or OS scheduling on either
side; these runs do not tell them apart. A UI built this way should render from
the last update it has and never block a frame on Bun.

## The shared T3 Code workload

`t3Workload = <bundle>` builds `Nixbox.bun-t3`, which runs the T3 Code
benchmark shared with the QuickJS, Hermes and JSC probes
(`probes/t3-bench/workload`). The host [t3.c](t3.c) starts three fresh
`bun.exe` children in turn. Each runs [t3-driver.js](t3-driver.js), which
prints `ready` before loading anything. The host then has it evaluate the
bundle as a classic script with indirect `eval`, and makes the contract's
calls in order, one stdin line each: `benchInit()`, every `benchSwitch(i)`,
then every `benchUpdate(i)`.

Each run reports:

- time to ready: from `CreateProcessW` to the `ready` line;
- evaluation: in Bun around `eval`, and from the host around the command;
- init, and each switch and update: timed in Bun around the call alone, and
  by the host from writing the command to reading the result, which adds the
  pipe. For each it gives the median, p95, max, and how many took over 16.67 ms.

The host folds the returned values the same way as the contract,
`h = (h ^ v) * 16777619` from 2166136261, separately for switches and updates.
It compares them, and init's value, with `benchInfo.expected`, and requires all
three runs to agree. Under Wine a stand-in workload with the same API passed,
and the checks failed as they should with a wrong expected value and with a
call that throws.

```sh
nix build --impure -o build-output/bun-t3 --expr "import ./probes/t3-bench/bun {
  xbox = (builtins.getFlake \"git+file://$PWD\").lib.x86_64-linux; bun = $bun_exe; }"
nix run .#deploy -- build-output/bun-t3 --screenshot build-output/bun-t3.png
```

![The T3 report on the Xbox: four runs, every checksum matching](../../docs/assets/bun-t3.png)

### Series X results (2026-12-14)

The package with SHA256
`39879cfd26a5c8bcb5f9643812e2cf098acdf2cee15f6387950a988e05e3d9ea` ran the
workload from commit `5ce4d10`: 64 switches, 2000 updates, seed 132366558. It
ended with `COMPLETE: 0 failed checks`. All three runs matched init
791456795, switches 3467661775 and updates 2863425792. In this table, "Bun" is
time inside Bun and "+pipe" includes the host's pipe round trip. Times are in
ms; the last number in each cell is how many calls took over 16.67 ms.

| Phase | Run 1 (first launch after install) | Run 2 | Run 3 |
| --- | --- | --- | --- |
| Time to ready | 84.6 | 39.9 | 39.7 |
| Evaluation, Bun / +pipe | 91.3 / 95.4 | 63.8 / 66.6 | 62.8 / 66.2 |
| Init, Bun / +pipe | 16.5 / 17.0 | 13.1 / 13.5 | 12.7 / 13.0 |
| Switch, Bun: median / p95 / max; over | 0.269 / 1.01 / 2.79; 0 | 0.290 / 1.54 / 2.27; 0 | 0.301 / 0.787 / 2.93; 0 |
| Switch, +pipe | 0.367 / 1.11 / 4.09; 0 | 0.413 / 1.77 / 2.64; 0 | 0.415 / 1.85 / 3.11; 0 |
| Update, Bun: median / p95 / max; over | 0.116 / 2.00 / 5.54; 0 | 0.117 / 1.95 / 15.8; 0 | 0.120 / 2.41 / 8.59; 0 |
| Update, +pipe | 0.172 / 2.14 / 5.69; 0 | 0.172 / 2.06 / 15.9; 0 | 0.182 / 2.53 / 8.85; 0 |
| Exit after `q` | code 0, 14.7 | code 0, 15.2 | code 0, 17.6 |

Each of the 6195 calls was made in lockstep: the next command was sent only
after the previous result arrived, and nothing else was rendering. The pipe
adds about 0.06 ms to the median call and 0.1–0.4 ms at the tail. Evaluation
and init happen once per run, so each has only three samples, and run 1
includes the first JIT and file-cache warm-up after installation. Bun
evaluates the bundle with indirect `eval` rather than as a top-level program,
and its JIT is on.

### Paced at 60 Hz (2026-12-14)

The host now makes a fourth run in a fresh child after the three lockstep
runs. It sends each switch and update at the start of its own 16.67 ms frame,
like a game loop, and counts results that arrive after the next frame has
started. One session of the package with SHA256
`17204233a8477ddaa09e8ae4765018585a69b1ea8e64a55bcf7db03987fd2fb8` passed
every checksum in all four runs: `COMPLETE: 0 failed checks`.

| ms: median / p95 / max; over 16.67 ms | Paced run, in Bun | Paced run, with pipe | Lockstep runs 1–3 of the same session, with pipe |
| --- | --- | --- | --- |
| Switch | 0.466 / 0.815 / 2.72; 0 | 0.771 / 1.10 / 3.05; 0 | 0.41–0.49 / 1.0–1.8 / 3.0–5.0; 0 |
| Update | 0.300 / 2.02 / 5.07; 0 | 0.517 / 2.28 / 5.34; 0 | 0.17–0.19 / 2.1–2.7 / 10.8–**70.2**; 0, 0, **3** |
| Results after the next frame started | | 0 of 2064 | |
| Init, in Bun / with pipe | 21.1 / 24.9 | | 13.8–24.3 / 14.2–25.2 |
| Evaluation, in Bun / with pipe | 106 / 109 | | 63–122 / 65–130 |

In the paced run no switch or update missed its frame, and the worst update
took 5.3 ms with the pipe. Medians were about twice the lockstep ones, 0.30 ms
against 0.12 ms in Bun. A likely cause is that caches and clocks cool down
while the process waits between frames, but this run doesn't prove that.

The stalls did recur, in lockstep run 3 of the same session. One update took
28.2 ms inside Bun, and three updates missed the budget with the pipe, the
worst at 70.2 ms. So the stalls happen inside Bun's call as well as in the
pipe and scheduling, and one clean paced run doesn't rule them out under
pacing.

A second session, of the package with SHA256
`b8e76d357ccf2113557d98b2c131f9060eb438c5c49e909a6980b52c411a082e`, showed the
same pattern and again passed every checksum. Its paced run had 0 of 2064
results late, and its worst update was 6.7 ms with the pipe. Its lockstep run 3
had one update of 26.0 ms inside Bun, with two over budget with the pipe.

The host wraps report lines longer than 91 characters onto indented rows, so
the screen shows the whole report in two columns without overlap. The
LocalState `bun.txt` keeps every line whole.

## Limits and next steps

These results establish a short `bun -e` run and a 3600-frame stdin/stdout
session with a Bun child process. The IPC frames are simulated, not read from
a real controller, and the session lasts seconds. The results do not cover:

- **Networking.** `fetch`, `Bun.serve` and DNS were not exercised, and the
  package declares no network capability.
- **Workers, subprocesses from JS, FFI and N-API addons.**
- **Long runs and suspend/resume.**
- **Launching Bun directly.** `bun.exe` was never the package's own entry
  point. A UWP activation of Bun without a CoreWindow is untested.

Running Bun in-process, so that JS can drive the app's UI, needs Bun linked as
a library with an embedding entry point. Bun's build does not produce that
today.
