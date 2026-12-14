// Compiled to Hermes bytecode on Linux by hermesc; the console only loads it.
// `xbox` is installed by main.cpp through JSI host functions.
"use strict";

function check(name, ok) {
  xbox.report(name, !!ok);
}

check("JS calls a native function", xbox.add(40, 2) === 42);

var indices = [];
var total = xbox.each([3, 5, 7], function (value, index) {
  indices.push(index);
  return value * 2;
});
check("Native code calls a JS callback", total === 30 && indices.join() === "0,1,2");

class Counter {
  constructor(start) { this.count = start; }
  increment() { return ++this.count; }
}
class Doubler extends Counter {
  increment() { return super.increment() * 2; }
}
check("Classes and super calls", new Doubler(4).increment() === 10);

var { a, ...rest } = { a: 1, b: 2, c: 3 };
var map = new Map([["k", [1, 2, 3].map((x) => x * x)]]);
check("Destructuring, Map, arrow functions",
  a === 1 && Object.keys(rest).join() === "b,c" && map.get("k").join() === "1,4,9");

check("JSON round-trip",
  JSON.stringify(JSON.parse('{"x":[1,{"y":"z"}]}')) === '{"x":[1,{"y":"z"}]}');

function* fib() { var p = 0, q = 1; for (;;) { yield p; [p, q] = [q, p + q]; } }
var first = [];
for (var n of fib()) { if (first.length === 10) break; first.push(n); }
check("Generators", first.join() === "0,1,1,2,3,5,8,13,21,34");

check("BigInt, RegExp, typed arrays",
  (2n ** 64n).toString() === "18446744073709551616" &&
  /(\d+)-(\d+)/.exec("x 12-34").slice(1).join() === "12,34" &&
  new Float64Array([1.5, 2.5]).reduce((s, v) => s + v) === 4);

try {
  null.property;
  check("Exceptions unwind inside JS", false);
} catch (error) {
  check("Exceptions unwind inside JS", error instanceof TypeError);
}

// Resolved by the microtask queue, which main.cpp drains after this script.
(async function () {
  var value = await new Promise((resolve) => resolve(21));
  check("async/await through the microtask queue", value * 2 === 42);
})();

// main.cpp calls this every frame and draws the result.
globalThis.frameText = function (frame) {
  return "JS frame callback: " + frame + " frames, " + xbox.add(frame, 0) % 60 + " mod 60";
};
