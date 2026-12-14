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
  release ramps) are mixed into one 48 kHz SDL audio stream.
  `playToneAsync` resolves once its tone has played. The device opens on a
  worker thread started by `rnx_xpo_install`: SDL's UWP WASAPI backend blocks
  until `ActivateAudioInterfaceAsync` completes, and on the Xbox that never
  happened while it blocked the host's main thread, which hung the app before
  its first frame. Until the device is ready, `isAvailableAsync` answers false
  and tones resolve at once without sound. Bundled `.wav` sounds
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
startup: a tone requested before the device opens settles, `audioStart`
returns within 50 ms, and frames keep drawing while the device opens. A second launch must report
`Launch 2 (previous runs stored 1)`, which shows the data persisted.
