# T3 Code on Xbox Series X/S

This is [ThallesP/t3code-360](https://github.com/ThallesP/t3code-360/tree/30427063b9ba3a0222b451f2d164f659f5ea7202)
running on nixbox's [React Native and Direct3D 12 host](../../ports/react-native/README.md).
The console displays projects and threads. Your computer runs T3 Code and the
agents. Nix fetches the pinned app and icon at build time. No pairing details
belong in the build.

```sh
nix build .#t3code
UWP_DEVICE_URL=https://your-xbox.example nix run .#deploy-t3code
```

To try embedded JavaScriptCore alongside QuickJS, install **T3 Code (JSC)**.
It has a separate app identity and needs its own pairing code.

```sh
nix build .#t3code-jsc
UWP_DEVICE_URL=https://your-xbox.example nix run .#deploy-t3code-jsc
```

The session persists across app launches. **Redeploying uninstalls the old
package**, which clears its saved session and screen margins. Pair again
after deploying an update.

## Pair with your computer

Use a T3 server reachable from the console. Prefer HTTPS with a trusted
certificate. A bare address uses HTTP, which sends the code, session and
messages in clear text. Use it only on a trusted private LAN.

If you want to enable LAN access, run `t3 up --lan` on your computer. This
restarts the server and makes its port reachable by other devices on the LAN.
Then create a short-lived pairing code on that computer:

```sh
t3 pair --label "Xbox Series" --scope orchestration:read --scope orchestration:operate
```

Enter the server address and code on the Xbox and select **Connect**. Use the
computer's LAN address, not `localhost`. The app saves the session on the
console. Anyone using the paired app can operate threads, including responding
to approvals. Revoke the connection in T3 Code when you stop using it.

## Controls

Use the D-pad to move focus and A to select or edit. Menu focuses the composer.
LB/RB switch threads, LT/RT change the number of panes, and the right stick
scrolls. X starts a thread and Y toggles the Git panel. Screen size adjustments
apply only to this app.

## Series X measurements

On December 14, 2026, both engines paired over a private LAN, switched
threads, sent `hi` from the Device Portal keyboard, displayed the streamed
reply and opened two panes. The synthetic server had three threads and sent
updates every 70 ms. No live agent was involved. Both test packages used the
same bundle with prefilled pairing fields, scripted input, D3D12 and XAudio2.

| One 20 s run per engine | Bundle eval | Loop rate | Busy p95 | Busy p99 | Busy >16.67 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| QuickJS | 40.8 ms | 59.8 Hz | 3.75 ms | 6.21 ms | 2 of 1,197 |
| JavaScriptCore | 41.2 ms | 59.6 Hz | 1.50 ms | 4.82 ms | 3 of 1,193 |

The [samples](results) give elapsed milliseconds, native UI and rendering
time, then dispatch through command publication (including networking and
JavaScript). Busy time sums the last two columns, excluding SDL polling and
the vblank wait. The loop runs even without redraws, so its rate isn't FPS.
JSC reduced p95 busy time but did not eliminate stalls. Both spent about
50 ms in native rendering at 8.23 s, and JSC spent up to 26.48 ms in dispatch
around pairing. These short runs don't establish a frame-rate advantage.

## Choosing a runtime

QuickJS remains the default. The JSC package runs the same JavaScript bundle
and native modules in one process. Its MSIX is 27.7 MiB versus 3.1 MiB for
QuickJS. The benchmark below isolates the reducer from the rest of the app:
JSC's advantage on large updates does not predict whole-frame speedups.

These are milliseconds on Series X, pooling the [raw samples](../../probes/t3-bench/results)
from three fresh engines per variant: 192 switches and 6,000 updates against
1,200 synthetic threads. The 95th percentile uses the nearest rank. All
variants matched the expected checksums.

| Engine | Switch p95 | Update median | Update p95 | Worst update |
| --- | ---: | ---: | ---: | ---: |
| QuickJS | 1.55 | 0.58 | 11.26 | 12.70 |
| QuickJS bytecode | 1.54 | 0.59 | 11.54 | 13.45 |
| Hermes | 1.05 | 0.53 | 11.70 | 13.15 |
| Hermes optimized bytecode | 0.91 | 0.39 | 10.39 | 12.13 |
| JavaScriptCore JIT | 0.55 | 0.09 | 1.84 | 4.84 |
| JavaScriptCore without JIT | 1.50 | 0.48 | 6.62 | 8.70 |

[Bun](../../probes/bun/README.md#the-shared-t3-code-workload) ran separately.
Both 60 Hz trials returned all 2,064 results before their next deadlines.
One unpaced round trip took 70.2 ms, so a synchronous call to the Bun child
on the UI thread could still stall several frames.
