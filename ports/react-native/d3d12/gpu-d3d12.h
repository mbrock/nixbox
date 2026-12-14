#pragma once
// Direct3D 12 implementation of upstream native/gpu/gpu.h for Xbox Series
// consoles. These calls are what the app shell adds to the gpu.h contract;
// see README.md for the whole integration contract.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The window to present to: the IUnknown of a Windows.UI.Core.CoreWindow,
// such as winrt::get_unknown(window). Call before gpu_init. Without a window
// the backend renders offscreen, which tests read with gpu_d3d12_read_frame.
void gpu_d3d12_set_core_window(void* coreWindow);

// NULL while the backend works; otherwise why it stopped (device creation,
// swap chain, or a removed device). After a failure every gpu_* call is a
// harmless no-op, gpu_allocate_vertices returns NULL, and textures keep their
// CPU pixels, so the shell can switch to the software path.
const char* gpu_d3d12_error(void);

// Copies the most recently ended frame into rgba, GPU_WIDTH * GPU_HEIGHT * 4
// bytes in R, G, B, A byte order. Waits for the GPU. Offscreen mode only:
// a flip-model swap chain discards a buffer once it is presented.
bool gpu_d3d12_read_frame(uint8_t* rgba);

#ifdef __cplusplus
}
#endif
