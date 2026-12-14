// The UI logic of the IPC probe, run by bun.exe as a persistent child process.
//
// stdin, one line per frame:  "f N EVENTS"  (EVENTS from UDLRAB, or "-")
//                              "q"           quit after reporting
// stdout, one line per frame: "u N CX CY HASH OPS"  (OPS "x,y,v;..." or "-")
//                              "ready VERSION" at start, "bye FRAMES HASH" on q
//
// A 16x9 grid with a cursor: the d-pad moves the cursor (clamped), A toggles
// the tile under it, B clears the cursor's row. Each update batches every
// tile the frame changed. probe.c holds an independent C model of the same
// rules and checks every frame.
const W = 16, H = 9;
const grid = new Uint8Array(W * H);
let cx = 0, cy = 0, frames = 0;

function hash() {
  let h = 0x811c9dc5;
  for (const b of grid) h = Math.imul(h ^ b, 0x01000193);
  h = Math.imul(h ^ cx, 0x01000193);
  h = Math.imul(h ^ cy, 0x01000193);
  return h >>> 0;
}

const out = s => process.stdout.write(s);
out(`ready ${Bun.version}\n`);
for await (const line of console) {
  if (line === "q") {
    out(`bye ${frames} ${hash()}\n`);
    break;
  }
  const [tag, n, events] = line.split(" ");
  if (tag !== "f") continue;
  const changed = new Map();
  for (const e of events === "-" ? "" : events) {
    if (e === "U") cy = Math.max(0, cy - 1);
    else if (e === "D") cy = Math.min(H - 1, cy + 1);
    else if (e === "L") cx = Math.max(0, cx - 1);
    else if (e === "R") cx = Math.min(W - 1, cx + 1);
    else if (e === "A") {
      const i = cy * W + cx;
      grid[i] ^= 1;
      changed.set(i, grid[i]);
    } else if (e === "B") {
      for (let x = 0; x < W; x++) {
        const i = cy * W + x;
        if (grid[i]) changed.set(i, (grid[i] = 0));
      }
    }
  }
  frames++;
  const ops = [...changed].map(([i, v]) => `${i % W},${(i / W) | 0},${v}`).join(";") || "-";
  out(`u ${n} ${cx} ${cy} ${hash()} ${ops}\n`);
}
process.exit(0);
