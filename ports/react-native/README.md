# React Native on Xbox

[react-native-xbox-360](https://github.com/ThallesP/react-native-xbox-360)
apps run here as Xbox UWP packages: React 19 in QuickJS or JavaScriptCore,
Yoga layout, stb_truetype text, and focus navigation driven by the
controller. The [Direct3D 12 backend](d3d12/README.md) draws it on SDL3's
window; upstream's software rasterizer is the alternative renderer.

Start with the [Signal template](../../docs/apps.md#react-native), try the
[T3 Code client](../../apps/t3code/README.md), or run upstream's Kitchen Sink:

```sh
./build react-native-kitchen-sink
nix run .#deploy-react-native-kitchen-sink
```

Verified on Xbox Series X in Developer Mode, with both renderers and the
autoplay script below. The bundle is evaluated in 24 ms with D3D12 (36 ms
with the software renderer). On schedule, A presses count to 3, the modal
opens with Close focused, closes, and focus moves into the list. The app is
still running after 20 s. A controller in hand has not been tried yet.

Upstream has no overall license, so this directory holds no upstream code or
generated assets. [upstream.nix](upstream.nix) fetches the pinned commit
(e8a81d1c) and the three npm packages its bundle imports (react,
react-reconciler, scheduler), at upstream's `bun.lock` hashes. `bun install`
is skipped because that lockfile lacks the `xpo-display` workspace package.

## How it is put together

- [bundle.nix](bundle.nix) runs upstream's own `bundleApp` on an example
  (`examples/kitchen-sink` by default) and decodes its PNGs to raw RGBA. The
  result is the package's data: `index.bundle.js`, `images.txt` with the
  decoded images, and upstream's fonts with their licenses.
- [app.nix](app.nix) builds the native side with Meson from the upstream
  checkout: the same sources as upstream's `tests/host/build-app-host.sh`,
  plus this port's [host](host/host.c), which replaces the Xbox 360
  `runtime/app.c`. Its few source changes are in `postPatch`:
  - QuickJS's 3-bit `closure_type` bitfield becomes `uint8_t`: the MSVC ABI
    makes enum bitfields signed, so values 4 to 7 read back negative and the
    first global eval (the JS prelude) hit `abort()`;
  - QuickJS uses 32-bit BigInt limbs, since 64-bit limbs need compiler-rt's
    `__udivti3`, which the MSVC target does not link;
  - the JS prelude is embedded with C23 `#embed` instead of `.incbin`;
  - `gpu_end_frame` hands each finished frame to the host instead of writing
    `$RNX_HOST_FRAME`, which also drops upstream's one `getenv`.
- [compat/](compat) supplies what QuickJS expects from POSIX: `clock_gettime`,
  `gettimeofday`, `sys/time.h`, and pthread mutexes and condition variables
  over SRW locks.
- The host runs upstream's `app-host` loop each frame: SDL gamepad to
  upstream's XInput button bits (A presses, B is back, D-pad and left stick
  move focus, right stick scrolls), apply UI commands, run the UI frame,
  render if needed, dispatch events to JavaScript, tick its timers. The
  1280x720 frame is converted to RGBA8 and stretched to the screen.
  The host's stdout (uncaught exceptions, `console.log`) goes, unbuffered, to
  `LocalState/nixbox/react-native/rnx.log`. Builds keep release code with a
  PDB in `result/symbols/` for reading console crash dumps.

## JavaScript engines

`mkReactNativeApp` links one engine. `runtime = "quickjs"` (the default)
uses upstream's engine. `runtime = "jsc"` links [Bun's build of JavaScriptCore](../../probes/jsc/README.md)
into the app and adds the `codeGeneration` capability. Both run the same
source bundle. Neither starts a Bun process or provides Bun APIs.

The [adapter](jsc/adapter.cpp) implements the subset of QuickJS's C API used
by the UI, Xpo and networking. It keeps JS values alive across callbacks with
`JSValueProtect`. [prepare-runtime.sh](jsc/prepare-runtime.sh) keeps upstream's
timer and animation scheduler but lets JSC run promise jobs as calls return.
JSC manages its own heap and stack instead of using the QuickJS limits.

On Linux, `nix build .#checks.x86_64-linux.react-native-jsc-linux` exercises
the bindings against WebKitGTK, renders Signal with scripted input, and checks
focus on both T3 pairing fields with a stub device. The Xbox build uses the
Windows static libraries and the real device modules.

## Renderers

Both backends implement all of upstream's `gpu.h`, so a package has one of
them: `app.nix` takes `renderer`, and Meson the matching `-Drenderer`. A
Direct3D 12 failure is written to `rnx.log`, and the app exits.

The software rasterizer shades every pixel of a redraw in floats. Kitchen Sink redraws
every frame because of its spinning ActivityIndicator; a redraw took 74 ms on
a 2.6 GHz Xeon at `-O3`, and 43 ms with `-ffast-math -march=znver2`, which
Meson applies to that one file.

## Unattended input

`app.nix` takes `autoplay`, a script in upstream's `app-host` format
(`frame:button,...`, frames of 1/60 s since start, buttons `up down left
right start back ls rs lb rb a b x y lt rt`). The package then presses those
buttons on its own, for checks without a controller in hand.

```sh
nix build --impure --expr 'import ./ports/react-native/app.nix {
  xbox = (builtins.getFlake (toString ./.)).lib.x86_64-linux;
  autoplay = "60:a,100:a,140:a,200:down,260:down,320:a,600:a,660:right,720:down";
}'
```

## Native modules

- [TextInput](keyboard/) edits live. A opens the on-screen keyboard. Closing
  it leaves a multiline draft unsent. Enter submits and Shift+Enter adds a line.
- [Networking](network/) uses WinHTTP for fetch and WebSocket. Apps that
  contact a LAN server should request `privateNetworkClientServer` alongside
  `internetClient`.
- [Xpo](xpo/) provides app-private storage, device and display information,
  rumble and synthesized tones. Bundled sound files are unsupported.

Bun runs the upstream bundler on the build machine. The template uses the
pinned React and upstream workspace packages. It does not install arbitrary
npm dependencies from the app.
