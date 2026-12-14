# Direct3D 12 backend for the React Native port

`gpu-d3d12.cpp` implements upstream's `native/gpu/gpu.h` on Direct3D 12 for
Xbox Series consoles. It replaces upstream's Xbox 360 `gpu.c` and matches
the drawing of its software reference, `gpu-host.c`. Upstream
([ThallesP/react-native-xbox-360](https://github.com/ThallesP/react-native-xbox-360)
at `e8a81d1c`) has no clear overall license, so `default.nix` fetches it
at build time and none of its code is in this directory.

## What it draws

- A 1280x720 `R8G8B8A8_UNORM` target, scaled to the display by the swap chain.
- Triangle lists in pixel coordinates. Each vertex carries a premultiplied
  `0xRRGGBBAA` color, which is multiplied by a bilinear, edge-clamped texture
  sample. An `ALPHA8` texel scales all four channels.
- `ONE, INV_SRC_ALPHA` blending for color and alpha, with no culling.

`nix build` of `check` renders three UI-like frames with `gpu-host.c` and with
this backend (Wine's Direct3D 12 on Mesa's software Vulkan), then compares them.
The frames use alpha atlas glyphs at 1:1 and scaled, corner masks, translucent
fills, gradient triangles, RGBA images that are scaled, cropped, and faded, a
54,000-vertex batch, and an atlas change in the middle of a frame. The mean
difference is under 0.2 levels per pixel. About 0.1% of pixels differ by more
than 8 levels, all on triangle edges where the two rasterizers' fill rules
differ. Switching the blend to `SRC_ALPHA` makes all three frames fail.

## Integration contract

Compile `gpu-d3d12.cpp` (C++20) in place of upstream's `gpu.c`, `gpu-setup.c`,
`gpu-display.c`, and `xenos-shader.c`. Include `-I` this directory and
upstream's `native/gpu`, put the `shaders` derivation in `buildInputs`, and
link `-ld3d12 -ldxgi`. From Nix:

```nix
rnxD3d12 = import ./d3d12 { xbox = xboxLib; upstream = <the app's fetch>; };
# rnxD3d12.src: the backend sources; rnxD3d12.shaders: the DXIL headers
```

The shell owns the window and the loop:

1. Create the `CoreApplication` view. In `Run` (or `SetWindow`), call
   `gpu_d3d12_set_core_window(winrt::get_unknown(window))` **before**
   `gpu_init` / `gpu_init_with_microcode`. Without a window, the backend
   renders offscreen.
2. Call upstream's frame loop on that thread. `gpu_begin_frame` /
   `gpu_end_frame` record and present (vsync 1). `gpu_wait_vblank` waits on the
   output's vblank and falls back to a 60 Hz sleep.
3. Pump `CoreWindow::Dispatcher().ProcessEvents(ProcessAllIfPresent)` once per
   frame, next to `gpu_wait_vblank`.
4. Check `gpu_d3d12_error()` after init and after frames. When it is non-NULL,
   every `gpu_*` call is a no-op, `gpu_allocate_vertices` returns NULL, and
   textures keep their CPU pixels. `gpu-host.c` defines the same symbols, so
   the software renderer is a separate build, not an in-process fallback; log
   the error and exit.

An SDL3 shell works the same way: pass
`SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WINRT_WINDOW_POINTER)`,
create no SDL renderer, and let `SDL_PollEvent` pump the dispatcher.

The swap chain has a fixed 1280x720 size with `DXGI_SCALING_STRETCH`, so the
shell does not need to handle `SizeChanged`.

### Differences from upstream's `gpu.c`

| Call | Here |
| --- | --- |
| `gpu_create_texture` | CPU pixels (256-byte pitch, as upstream) plus a GPU texture. `physicalAddress` is a backend handle; keep passing the same `GpuTexture`. |
| `gpu_texture_changed` | Marks the whole texture dirty. The upload happens before its next draw, so draws in the same frame see the change in order. |
| `gpu_allocate_vertices` | Returns this frame's upload arena: 2M vertices per frame (`RNX_D3D12_ARENA_VERTICES`), two frames in flight. It returns NULL outside a frame. Vertices from elsewhere are copied in. |
| `gpu_back_buffer` / `gpu_present` | A CPU `0xRRGGBBAA` framebuffer that is copied to the screen unchanged. It is checked exactly in the test. |
| `gpu_is_system_ui_drawing` | Always false, because the console composites the guide itself. |
| `gpu_take_fence_wait_microseconds` | Real microseconds spent waiting for a frame slot. |
| microcode arguments | Ignored. |

Only one thread may call `gpu_*`, which is the UI thread upstream already uses.

## Builds

With `rnx = import ./ports/react-native/d3d12 { xbox = xboxLib; };` in
`flake.nix`:

- `rnx.check` is the reference comparison. Its output holds the frames and
  `comparison.txt`.
- `rnx.demo` is an MSIX that animates the same scenes in a CoreWindow. Deploy
  it with `app.mkDeploy rnx.demo`. A backend error lands in `LocalState/error.txt`.
