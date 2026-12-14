# T3 Code engine workload

One fixed JavaScript workload for comparing engines on what the
[t3code-360](https://github.com/ThallesP/t3code-360) client does. It runs the client's own shell
and thread reducers and its view model (`src/t3/shell-state.ts`, `src/t3/thread-state.ts`,
`src/threads/view-model.ts`, pinned at `30427063`) on synthetic data. The data is deterministic,
uses no credentials, and makes no network calls. Upstream has no clear overall license, so it is
fetched at build time and bundled into the output, never committed.

```nix
import ./probes/t3-bench/workload pkgs   # the bundled workload .js file itself
```

## Contract

The output is a classic script: an ES2019 IIFE with no imports or exports. Hermes compiles it
with `-O -emit-binary`. It uses only plain ECMAScript: `JSON`, `Map`, `Set`, `Math`, string and
array methods, and `Date` on fixed timestamps. It never calls timers, `console`,
`performance`, `TextEncoder` or `Date.now`. Evaluating it generates all the data from a fixed
seed and sets these globals:

| Global | Does | Returns |
| --- | --- | --- |
| `benchInit()` | Parses the 750 KB shell snapshot frame, applies it, builds the project badges and the sidebar (filter, newest-first sort, `threadFromShell`) | uint32 |
| `benchSwitch(i)` | Parses thread `i`'s snapshot frame, applies it, computes `messagesFromDetail` and keeps the latest 30 messages, as the chat does | uint32 |
| `benchUpdate(i)` | Parses stream frame `i`, applies its events and shell updates, recomputes the open thread's chat, and the sidebar when the shell changed | uint32 |
| `benchInfo` | `{ threads, switches, updates, seed, shellBytes, expected }` | |

Call them in this order, once, in one fresh evaluation:

1. `benchInit()`
2. `benchSwitch(i)` for `i = 0 … switches − 1`
3. `benchUpdate(i)` for `i = 0 … updates − 1`. The updates stream into the thread opened by the
   last switch.

The checksums only hold for this order. A timed call is the call alone: parsing its frame,
reducing, and computing the view model, with no rendering.

## Counts

| | |
| --- | --- |
| Seed | `0x7E3C0DE` (132366558) |
| Shell | 24 projects and 1200 threads: 750,662 bytes of JSON. About 15% are subagent threads and 5% archived; settled-idle threads are filtered out as in the client. |
| Switches | 64 threads, from 2 to 24 runs each. A run is a user message, 0–12 work items (reasoning, commands, file edits, searches, subagents, tools), sometimes an approval, and a reply. |
| Updates | 2000 frames. Each run starts a run and moves the sidebar status to Working, streams 1–5 work items, then streams the reply 1–4 words per frame and completes. Every 10th frame also changes another thread's sidebar status. |

## Expected values

Fold each phase's results with `h = Math.imul(h ^ v, 16777619) >>> 0`, starting from
`2166136261`. `check.js` does this, and every build runs it on QuickJS.

| Phase | Value |
| --- | --- |
| `init` | 791456795 |
| `switches` (fold of 64) | 3467661775 |
| `updates` (fold of 2000) | 2863425792 |

These values are also in `benchInfo.expected` and `expected.json`. Six runtimes produce them:
QuickJS 2025 (nixpkgs), Hermes 0.13 from source and as `-O` bytecode, the JavaScriptCore shell
from WebKitGTK 2.54, Bun 1.4.4 and Node. Two broken reducers each change the `updates` value: a
shell reducer that drops `thread.updated`, and a thread reducer that appends instead of
replacing an item.

On the orb's x86 host, QuickJS takes 15 ms for init and 1 ms (p50) for a switch or an update.
Its slowest update is 17 ms, on frames that also rebuild the 1200-thread sidebar.

## Files

`workload.ts` is the source; its `UPSTREAM/` imports are rewritten to the fetched source.
`check.js` replays the order and compares with `expected.json`. Run it after the bundle on any
engine: `cat result check.js > replay.js; qjs --script replay.js`.
