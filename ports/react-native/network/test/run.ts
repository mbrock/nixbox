// Runs upstream's network checks against this port's WinHTTP module under
// Wine, with upstream's local fixture servers and test certificate authority.
// Needs the Xbox clang, Bun, OpenSSL and Wine 11 on the path. From the
// repository root:
//   nix develop .#sbcl-platform-probe -c bun ports/react-native/network/test/run.ts \
//     <react-native-xbox-360 checkout at upstream.nix's rev>
import { cpSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { $ } from "bun";

const upstream = resolve(process.argv[2] ?? "");
const { createTestCertificates } = await import(join(upstream, "tests/net/net-test-certificates.ts"));
const { startNetTestServers } = await import(join(upstream, "tests/net/net-test-server.ts"));

const PORT = resolve(import.meta.dir, "../..");
const OUT = resolve(process.env.OUT ?? "/tmp/rnx-network-test");
const SRC = join(OUT, "src");
rmSync(OUT, { recursive: true, force: true });
mkdirSync(OUT, { recursive: true });

// Upstream patched the way app.nix patches it.
cpSync(join(upstream, "native"), join(SRC, "native"), { recursive: true });
cpSync(join(upstream, "packages"), join(SRC, "packages"), { recursive: true });
cpSync(join(upstream, "tests"), join(SRC, "tests"), { recursive: true });
cpSync(join(PORT, "compat"), join(SRC, "nixbox/compat"), { recursive: true });
cpSync(join(PORT, "js-prelude.c"), join(SRC, "nixbox/js-prelude.c"));
function patch(file: string, from: string, to: string) {
  const text = readFileSync(join(SRC, file), "utf8");
  if (!text.includes(from)) throw new Error(`${file} lacks ${from}`);
  writeFileSync(join(SRC, file), text.replace(from, to));
}
patch("native/js/js-runtime.c", "extern const char js_prelude_source_end[];", "extern const size_t js_prelude_source_length;");
patch("native/js/js-runtime.c", "js_prelude_source_end - js_prelude_source", "js_prelude_source_length");
patch("native/vendor/quickjs/quickjs.h", "#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX)", "#if defined(__SIZEOF_INT128__) && (INTPTR_MAX >= INT64_MAX) && !defined(_WIN32)");
patch("native/vendor/quickjs/quickjs.c", "JSClosureTypeEnum closure_type : 3;", "uint8_t closure_type : 3;");

// Windows checks certificate dates against a working clock, unlike upstream's
// Xbox 360 TLS, which has to accept certificates that are not valid yet.
patch("tests/net/net-checks.ts", `check("https accepts a certificate that is not valid yet", notYetValid.query === "early", notYetValid);`, "");
patch(
  "tests/net/net-checks.ts",
  `const notYetValid = await fetch(\`https://\${namedHost}:\${notYetValidPort}/json?q=early\`).then((response) => response.json());`,
  `const notYetValid = await rejection(\`https://\${namedHost}:\${notYetValidPort}/json\`);\n  check("https rejects a certificate that is not valid yet", notYetValid.includes("not valid yet"), notYetValid);`,
);

// Wine's certificate policy matches DNS names only, so it rejects a server by
// IP address (WinHTTP 12038, wrong host) that Windows accepts.
patch(
  "tests/net/net-checks.ts",
  `const byAddress = await fetch(\`https://\${host}:\${securePort}/json?q=address\`);\n  check("https by address", (await byAddress.json()).query === "address");`,
  "",
);

// Wine's WinHTTP sends no SECURE_FAILURE callback and fails every rejected
// certificate with a generic channel error, so under Wine these checks can
// only see that the request was refused, not the reason Windows gives.
for (const reason of ["different host name", "expired", "trusted authority", "not valid yet"])
  patch("tests/net/net-checks.ts", `.includes("${reason}")`, `.startsWith("Network request failed")`);

const QUICKJS = join(SRC, "native/vendor/quickjs");
const version = readFileSync(join(QUICKJS, "VERSION"), "utf8").trim();
const cFlags = ["-O1", "-w", `-DCONFIG_VERSION="${version}"`, "-include", join(SRC, "nixbox/compat/uwp-compat.h"), `-I${join(SRC, "nixbox/compat")}`, `-I${join(SRC, "native/js")}`, `-I${QUICKJS}`, `-I${join(PORT, "network")}`];
const cSources = [
  ...["quickjs.c", "libregexp.c", "libunicode.c", "cutils.c", "dtoa.c"].map((file) => join(QUICKJS, file)),
  join(SRC, "native/js/js-runtime.c"),
  join(SRC, "nixbox/compat/uwp-compat.c"),
  join(SRC, "nixbox/js-prelude.c"),
  join(import.meta.dir, "harness.c"),
];
const objects: string[] = [];
for (const source of cSources) {
  const object = join(OUT, source.split("/").pop() + ".obj");
  await $`x86_64-pc-windows-msvc-clang -std=gnu23 ${cFlags} -c ${source} -o ${object}`;
  objects.push(object);
}
const networkObject = join(OUT, "network.obj");
await $`x86_64-pc-windows-msvc-clang++ -std=c++20 -O2 -Wall -Wno-unused-parameter -I${join(SRC, "native/js")} -I${QUICKJS} -c ${join(PORT, "network/network.cpp")} -o ${networkObject}`;
const harness = join(OUT, "harness.exe");
await $`x86_64-pc-windows-msvc-clang++ ${objects} ${networkObject} -o ${harness}`;
const trustRoot = join(OUT, "trust-root.exe");
await $`x86_64-pc-windows-msvc-clang -w ${join(import.meta.dir, "trust-root.c")} -lcrypt32 -o ${trustRoot}`;

const certificates = await createTestCertificates(join(OUT, "certificates"), ["localhost", "127.0.0.1"]);
const rootDer = join(OUT, "root.der");
await $`openssl x509 -in ${certificates.rootPath} -outform der -out ${rootDer}`.quiet();
const servers = startNetTestServers(certificates);
const target = { host: "127.0.0.1", ...servers.ports, publicUrls: process.argv.slice(3) };
const bundle = await Bun.build({ entrypoints: [join(SRC, "tests/host/net-test.ts")], target: "browser", format: "iife" });
if (!bundle.success) throw new AggregateError(bundle.logs, "bundle failed");
const bundlePath = join(OUT, "net-test.js");
await Bun.write(bundlePath, `globalThis.__netTestTarget = ${JSON.stringify(target)};\n${await bundle.outputs[0].text()}`);

const wine = { ...process.env, WINEPREFIX: join(OUT, "wineprefix"), WINEDEBUG: "-all" };
await $`wineboot -i < /dev/null`.env(wine).quiet().nothrow();
const trusted = await $`wine ${trustRoot} ${rootDer} < /dev/null`.env(wine).nothrow();
if (trusted.exitCode) throw new Error("could not trust the test root");
const result = await $`wine ${harness} ${bundlePath} < /dev/null`.env(wine).nothrow();
servers.stop();
await $`wineserver -k`.env(wine).quiet().nothrow();
process.exit(result.exitCode);
