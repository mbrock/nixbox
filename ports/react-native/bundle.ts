// bun bundle.ts UPSTREAM APP OUT
// Bundles an upstream React Native app with upstream's own bundler and writes
// OUT/index.bundle.js and OUT/images.tsv (asset id, then source PNG path).
import { mkdirSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";

const [upstream, app, out] = process.argv.slice(2).map((path) => resolve(path));
const { bundleApp } = await import(join(upstream, "packages/cli/src/bundle.ts"));
const config = JSON.parse(await Bun.file(join(app, "app.json")).text());
const { code, images, sounds } = await bundleApp(join(app, config.entry));
if (sounds.length) throw new Error("bundled sounds are not supported yet");
mkdirSync(out, { recursive: true });
writeFileSync(join(out, "index.bundle.js"), code);
writeFileSync(join(out, "images.tsv"), images.map(({ id, path }: { id: number; path: string }) => `${id}\t${path}\n`).join(""));
