# Xpo modules on Xbox UWP

Native implementations of the `__xpo` functions that upstream's xpo-storage,
xpo-haptics, xpo-audio, and xpo-device packages call, so their unmodified
JavaScript runs on the Xbox UWP host. These are what
[t3code-360](https://github.com/ThallesP/t3code-360) (30427063) uses, along
with xpo-display, which stores its screen margins through xpo-storage.

## Wiring into a host

```c
#include "xpo.h"
rnx_xpo_install(context);   // after js_runtime_create, before evaluating the bundle
rnx_xpo_tick(gamepad);      // each frame, after SDL events, before js_runtime_tick
```

In Meson, `subdir('nixbox/xpo')`, then add `xpo_sources`, `xpo_includes`, and
`xpo_link_args` (empty: DPAPI is in WindowsApp.lib) to the executable. The
sources expect the QuickJS and `native/js` include directories, the
force-included `uwp-compat.h`, and SDL3, as the port's own build has.
`rnx_xpo_tick` only uses the gamepad it is given, so the host keeps owning it.

## What each module does here

- **Storage.** Files live in `LocalState/nixbox/react-native/storage/`, which
  only this package can open. Each file is also sealed with DPAPI
  (`CryptProtectData`, user scope, a fixed entropy string), so a copied file
  does not reveal a saved session. Writes go to a temporary file, are flushed,
  and are renamed over the old one. A write DPAPI cannot protect fails with
  `ERR_STORAGE_PROTECTION`; nothing falls back to plaintext. Paths outside the
  directory, with `..`, or naming an alternate stream are refused with
  `ERR_FILE_OUTSIDE_ROOT`. UWP has no directory shared between packages, so
  `sharedDirectory` is the same directory: screen margins are per app.
- **Haptics.** `vibrate` records the request; the tick applies it with
  `SDL_RumbleGamepad`. Only user 0, the host's gamepad, exists.
- **Audio.** Tones (sine, square, sawtooth, triangle, with short attack and
  release ramps) are mixed into one 48 kHz XAudio2 source voice.
  `playToneAsync` resolves once its tone has played. The output opens on a
  worker thread started by `rnx_xpo_install`, so JS never waits for it; until
  it is ready, `isAvailableAsync` answers false and tones resolve at once
  without sound. SDL's audio is not used: on Xbox Series X its UWP WASAPI
  backend hung the app's main thread, and even on a worker thread never
  opened a device within 10 s. Bundled `.wav` sounds
  are not supported: `Sound.createAsync` rejects as for a missing asset.
- **Device.** OS version as `kernelVersion`, device family as
  `dashboardVersion`, SDL's core count, RAM and display mode, the language
and home region from WinRT's GlobalizationPreferences, the
  app's remaining memory budget as free memory, and the wired link from
  WinRT. Users come from `Windows.System.User`, queried on a worker thread at
  install; the first `getUserAsync` waits up to 0.5 s for it. Gamertags need
  the `uap:userAccountInformation` capability, which mkXboxApp's manifest
  cannot declare yet, so `gamertag` is null for now.

## Checks

```sh
nix build --impure -o build-output/xpo-test --expr \
  'import ./ports/react-native/xpo/test { xbox = (builtins.getFlake (toString ./.)).lib.x86_64-linux; }'
nix run .#deploy -- build-output/xpo-test --screenshot build-output/xpo-test.png --crash-dumps
```

[test/](test) bundles upstream's own xpo packages with
[checks.ts](test/checks.ts) and runs them in upstream's QuickJS runtime
through the same two hooks. It writes `LocalState/nixbox/xpo-test/report.txt`,
ending in `COMPLETE: 19 checks, 0 failed`. Three checks guard the audio
startup: a tone requested before the output opens settles at once,
`audioStart` returns within 50 ms, and frames keep drawing while it opens. A second launch must report
`Launch 2 (previous runs stored 1)`, which shows the data persisted.

## Xbox results (2026-12-14 UTC)

The test package from `12b3ed8` (sha256 `89880109…273b63`) ran twice on a real
Xbox Series X under the console lease: deployed, then stopped and started
through Device Portal without uninstalling. No crash dumps. Launch 2's report:

```text
PASS A tone before audio is ready settles at once: 0 ms
Launch 2 (previous runs stored 1)
PASS AsyncStorage round-trip
PASS AsyncStorage removeItem
PASS Storage file holds the entries
PASS getInfoAsync reports the plaintext size: size 117
PASS File on disk is encrypted (DPAPI)
PASS Display margins persist (xpo-display's file)
PASS Missing file reports exists=false
PASS Reading a missing file rejects
PASS Paths outside storage are refused
PASS deleteAsync removes the file
Device: OS 10.0.26100.9662, Windows.Xbox, 8 cores, 5120 MB, en-US, 1920x1080 0 Hz
PASS Device constants
User 0: signedInToLive, gamertag (none)
PASS getUserAsync answers
App memory headroom 5090 MB; ethernet 100 Mb/s
PASS Free memory
PASS audioStart returns without waiting for the device: 0 ms
PASS Frames keep drawing while audio starts: 3 frames in 112 ms
PASS Audio device starts: 112 ms after asking
PASS Tones play to the end: 167 ms, peak 0.150, 16800 frames
PASS Gamepad rumble: applied
COMPLETE: 19 checks, 0 failed
```

Launch 1 matched it except for the frame check, which then required 3 frames
in whatever time audio took to open and saw 2 in 105 ms. That check now
watches at least 250 ms and asks for a quarter of 60 fps; this revision has
not been rerun on the console. The rumble was applied to a connected
controller, but nobody felt or heard it: the checks show the calls succeed
and samples are mixed, not what reaches the controller or the TV. SDL reports
no refresh rate on UWP, hence 0 Hz.

Earlier runs found the two audio problems fixed above: opening SDL's audio on
the main thread hung the app before its first frame, and on a worker thread
SDL never opened a device.

![The Xpo checks passing on the Xbox](../../../docs/assets/xpo-test.png)
