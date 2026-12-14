// Runs the shared T3 Code workload (probes/t3-bench/workload) inside a
// persistent bun.exe, driven line by line by t3.c over stdin and stdout.
//
// stdin:  "load PATH"          evaluate the workload as a classic script
//         "i" | "s N" | "u N"  benchInit() | benchSwitch(N) | benchUpdate(N)
//         "q"                  quit
// stdout: "ready VERSION" at start, before the workload is loaded
//         "loaded MS SWITCHES UPDATES EXPECTED_INIT EXPECTED_SWITCHES EXPECTED_UPDATES SEED"
//         "r VALUE MS" per call, MS timed inside Bun around the call alone
//         "err MESSAGE" on an exception, "bye" on q
const { readFileSync } = require("fs");
const out = s => process.stdout.write(s);
out(`ready ${Bun.version}\n`);
for await (const line of console) {
  if (line === "q") {
    out("bye\n");
    break;
  }
  try {
    if (line.startsWith("load ")) {
      const text = readFileSync(line.slice(5), "utf8");
      const t0 = performance.now();
      (0, eval)(text); // global scope, as a classic script
      const ms = performance.now() - t0;
      const info = globalThis.benchInfo;
      const e = info.expected || {};
      const n = v => (v === undefined || v === null ? -1 : v);
      out(`loaded ${ms.toFixed(4)} ${info.switches} ${info.updates} ${n(e.init)} ${n(e.switches)} ${n(e.updates)} ${info.seed}\n`);
      continue;
    }
    const [cmd, arg] = line.split(" ");
    const i = +arg;
    const t0 = performance.now();
    const v = cmd === "i" ? benchInit() : cmd === "s" ? benchSwitch(i) : benchUpdate(i);
    const ms = performance.now() - t0;
    out(`r ${v >>> 0} ${ms.toFixed(4)}\n`);
  } catch (error) {
    out(`err ${String((error && error.stack) || error).replace(/\s*\n\s*/g, " | ")}\n`);
  }
}
process.exit(0);
