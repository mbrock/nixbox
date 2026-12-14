// Appended to the workload: replays the fixed call order and compares the
// folded checksums with benchInfo.expected. Runs on any engine that has
// print() or console.log(); `node`, `bun`, `qjs`, `hermes` and `jsc` all do.
(function () {
  var say = typeof print === "function" ? print : console.log;
  var info = globalThis.benchInfo;
  var fold = function (hash, value) { return Math.imul(hash ^ value, 16777619) >>> 0; };
  var got = { init: globalThis.benchInit() >>> 0, switches: 2166136261, updates: 2166136261 };
  for (var i = 0; i < info.switches; i++) got.switches = fold(got.switches, globalThis.benchSwitch(i));
  for (var j = 0; j < info.updates; j++) got.updates = fold(got.updates, globalThis.benchUpdate(j));
  var ok = got.init === info.expected.init && got.switches === info.expected.switches && got.updates === info.expected.updates;
  say("t3-bench workload: " + JSON.stringify(got) + (ok ? " ok" : " MISMATCH, expected " + JSON.stringify(info.expected)));
  if (!ok) throw new Error("t3-bench workload checksum mismatch");
})();
