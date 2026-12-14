# T3 Code on Xbox Series X/S

This is [ThallesP/t3code-360](https://github.com/ThallesP/t3code-360/tree/30427063b9ba3a0222b451f2d164f659f5ea7202)
running on nixbox's [QuickJS and Direct3D 12 host](../../ports/react-native/README.md).
The console displays projects and threads. Your computer runs T3 Code and the
agents. Nix fetches the pinned app and icon at build time. No pairing details
belong in the build.

```sh
nix build .#t3code
UWP_DEVICE_URL=https://your-xbox.example nix run .#deploy-t3code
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

On December 14, 2026, the QuickJS client paired over a private LAN, switched
threads, sent `hi` from the Device Portal keyboard, displayed the streamed
reply and opened two panes. The server was a synthetic T3 protocol fixture
with three threads, not a live agent. The test package used a separate identity,
prefilled fixture fields, scripted controller input and the asynchronous audio
startup from `845df30`, before the switch to XAudio2.

Over 20 seconds the host recorded 1,194 loop iterations, averaging 59.7 Hz.
The median interval was 16.68 ms, p95 16.75 ms and worst 49.98 ms. Four gaps
exceeded 25 ms. These are loop intervals, not a count of displayed frames:
the host waits for vblank even when the UI does not need a redraw.

From applying UI commands through publishing the next batch, including
rendering, event dispatch, networking callbacks and JavaScript, p95 was
3.62 ms and p99 was 5.57 ms. Two iterations exceeded 16.67 ms: one spent
19.06 ms in dispatch and callbacks during pairing, the other spent 33.13 ms
in the native UI and rendering path. This excludes polling SDL and waiting
for vblank. The [engine workload](../../probes/t3-bench/workload/README.md)
tests a much larger inbox without rendering or network I/O.

## Choosing a runtime

QuickJS remains the app default. It runs the full UI and the native modules
today. For a larger inbox, embedded JavaScriptCore with JIT is the strongest
candidate to try next: it spent about a sixth as long on slow updates as
QuickJS, without needing a child process. The host would need new bindings
for UI, networking and Xpo before we could compare complete apps.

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
