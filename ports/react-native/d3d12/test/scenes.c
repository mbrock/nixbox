// Frames that exercise gpu.h the way upstream's UI renderer does. Built
// twice: with gpu-host.c, the software reference, and with the Direct3D 12
// backend. Each frame is written as frame-<n>.ppm; compare.py diffs them.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gpu.h"

#ifdef RNX_TEST_CONSOLE
#define RNX_TEST_D3D12
#endif
#ifdef RNX_TEST_D3D12
#include "gpu-d3d12.h"
#endif

#define ATLAS_SIZE 2048

static GpuTexture atlas, photo, checker;

// Writes the frame just ended as frame-<number>.ppm.
static void end_and_capture(int number) {
  char path[64];
  snprintf(path, sizeof path, "frame-%d.ppm", number);
#ifdef RNX_TEST_D3D12
  gpu_end_frame();
  static uint8_t rgba[GPU_WIDTH * GPU_HEIGHT * 4];
  if (!gpu_d3d12_read_frame(rgba)) {
    printf("read_frame failed: %s\n", gpu_d3d12_error() ? gpu_d3d12_error() : "no error");
    exit(1);
  }
  FILE* file = fopen(path, "wb");
  fprintf(file, "P6\n%d %d\n255\n", GPU_WIDTH, GPU_HEIGHT);
  for (int index = 0; index < GPU_WIDTH * GPU_HEIGHT; index++) fwrite(rgba + index * 4, 1, 3, file);
  fclose(file);
#else
  setenv("RNX_HOST_FRAME", path, 1);
  gpu_end_frame();
  unsetenv("RNX_HOST_FRAME");
#endif
}

static void put_quad(GpuVertex* v, float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t rgba) {
  GpuVertex a = {x, y, u0, v0, rgba}, b = {x + w, y, u1, v0, rgba}, c = {x + w, y + h, u1, v1, rgba}, d = {x, y + h, u0, v1, rgba};
  v[0] = a; v[1] = b; v[2] = c; v[3] = a; v[4] = c; v[5] = d;
}

static float atlas_u(float x) { return x / ATLAS_SIZE; }

// Antialiased coverage, like glyphs and rounded-corner masks in the atlas.
static void paint_atlas(uint32_t seed) {
  uint8_t* p = atlas.pixels;
  for (int y = 0; y < 4; y++) memset(p + y * atlas.pitchInBytes, 255, 4);  // the white texel block
  for (int glyph = 0; glyph < 64; glyph++) {
    int ox = 8 + (glyph % 16) * 24, oy = 8 + (glyph / 16) * 24;
    float radius = 3 + (glyph * 7 + seed) % 9;
    for (int y = 0; y < 22; y++)
      for (int x = 0; x < 22; x++) {
        float dx = x + 0.5f - 11, dy = y + 0.5f - 11;
        float ring = fabsf(sqrtf(dx * dx + dy * dy) - radius);
        float stem = fabsf(dx + (glyph % 5) - 2) < 1.2f + (seed & 1) ? 1 : 0;
        float coverage = fmaxf(fminf(1, fmaxf(0, 1.6f - ring)), stem);
        p[(oy + y) * atlas.pitchInBytes + ox + x] = (uint8_t)(coverage * 255 + 0.5f);
      }
  }
  // A quarter-circle corner mask, 32 px, at (512, 0).
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 32; x++) {
      float d = sqrtf((x + 0.5f) * (x + 0.5f) + (y + 0.5f) * (y + 0.5f));
      p[y * atlas.pitchInBytes + 512 + x] = (uint8_t)(fminf(1, fmaxf(0, 32 - d)) * 255 + 0.5f);
    }
  gpu_texture_changed(&atlas);
}

static void create_textures(void) {
  atlas = gpu_create_texture(ATLAS_SIZE, ATLAS_SIZE, GPU_TEXTURE_ALPHA8);
  paint_atlas(0);

  // Premultiplied RGBA: a color ramp with a transparent hole and a soft edge.
  photo = gpu_create_texture(64, 48, GPU_TEXTURE_RGBA8);
  for (uint32_t y = 0; y < photo.height; y++)
    for (uint32_t x = 0; x < photo.width; x++) {
      float dx = x - 32.0f, dy = y - 24.0f;
      float alpha = fminf(1, fmaxf(0, (sqrtf(dx * dx + dy * dy) - 6) / 6));
      uint8_t* t = photo.pixels + y * photo.pitchInBytes + x * 4;
      t[0] = (uint8_t)(x * 4 * alpha); t[1] = (uint8_t)(y * 5 * alpha); t[2] = (uint8_t)(200 * alpha); t[3] = (uint8_t)(255 * alpha);
    }
  gpu_texture_changed(&photo);

  // An odd-sized opaque checker, magnified, to expose filtering differences.
  checker = gpu_create_texture(37, 19, GPU_TEXTURE_RGBA8);
  for (uint32_t y = 0; y < checker.height; y++)
    for (uint32_t x = 0; x < checker.width; x++) {
      uint8_t* t = checker.pixels + y * checker.pitchInBytes + x * 4;
      int on = (x + y) & 1;
      t[0] = on ? 250 : 20; t[1] = on ? 220 : 40; t[2] = on ? 60 : 160; t[3] = 255;
    }
  gpu_texture_changed(&checker);
}

static void draw_ui(uint32_t clear, float shift) {
  gpu_begin_frame(clear);
  const float white = atlas_u(2);

  // Solid fills through the white texel, opaque and translucent (premultiplied).
  GpuVertex* v = gpu_allocate_vertices(6 * 4);
  put_quad(v + 0, 40, 40, 400, 200, white, white, white, white, 0x3A4A6BFF);
  put_quad(v + 6, 200.25f + shift, 120.5f, 300.5f, 160.25f, white, white, white, white, 0x66200080);
  put_quad(v + 12, 0, 0, GPU_WIDTH, 24, white, white, white, white, 0x00000099);
  put_quad(v + 18, 600, 40, 1, 300, white, white, white, white, 0xFFFFFFFF);
  gpu_draw_triangles(&atlas, v, 24);

  // A gradient triangle with sub-pixel corners, and a sliver.
  GpuVertex* t = gpu_allocate_vertices(6);
  GpuVertex tri[6] = {
    {620.3f + shift, 60.7f, white, white, 0xFF0000FF}, {900.6f, 90.2f, white, white, 0x00FF00C0}, {700.1f, 330.9f, white, white, 0x00004080},
    {620, 400, white, white, 0xFFFFFFFF}, {1200, 401.5f, white, white, 0xFFFFFFFF}, {620, 402, white, white, 0xFFFFFFFF},
  };
  memcpy(t, tri, sizeof tri);
  gpu_draw_triangles(&atlas, t, 6);

  // Glyph runs at 1:1 and scaled 2.5x, tinted with premultiplied colors.
  GpuVertex* g = gpu_allocate_vertices(64 * 6 * 2);
  for (int glyph = 0; glyph < 64; glyph++) {
    float ax = 8 + (glyph % 16) * 24, ay = 8 + (glyph / 16) * 24;
    put_quad(g + glyph * 6, 50 + (glyph % 32) * 22, 260 + (glyph / 32) * 24, 22, 22,
             atlas_u(ax), atlas_u(ay), atlas_u(ax + 22), atlas_u(ay + 22), 0xF0E8D0FF);
    put_quad(g + 384 + glyph * 6, 40 + (glyph % 16) * 55.5f + shift, 330 + (glyph / 16) * 55.5f, 55, 55,
             atlas_u(ax), atlas_u(ay), atlas_u(ax + 22), atlas_u(ay + 22), 0x60B0E0E0);
  }
  gpu_draw_triangles(&atlas, g, 64 * 12);

  // Rounded corners from the mask, as shapes.c draws them.
  GpuVertex* c = gpu_allocate_vertices(6 * 2);
  put_quad(c, 1000, 450, 32, 32, atlas_u(512), 0, atlas_u(544), atlas_u(32), 0xE0A030FF);
  put_quad(c + 6, 1100, 450, 96, 96, atlas_u(512), 0, atlas_u(544), atlas_u(32), 0x40804080);
  gpu_draw_triangles(&atlas, c, 12);

  // Images: scaled, cropped to a sub-rect, and faded to half opacity.
  GpuVertex* i = gpu_allocate_vertices(6 * 4);
  put_quad(i, 960, 40, 256, 192, 0, 0, 1, 1, 0xFFFFFFFF);
  put_quad(i + 6, 960, 250, 128, 96, 0.25f, 0.25f, 0.75f, 0.75f, 0xFFFFFFFF);
  put_quad(i + 12, 1100.5f, 250.5f, 128, 96, 0, 0, 1, 1, 0x80808080);
  gpu_draw_triangles(&photo, i, 18);
  GpuVertex* k = gpu_allocate_vertices(6);
  put_quad(k, 760, 470, 222, 114, 0, 0, 1, 1, 0xFFFFFFFF);
  gpu_draw_triangles(&checker, k, 6);

  // Back to the atlas after an image, and from vertices the caller owns.
  static GpuVertex own[6];
  put_quad(own, 50, 600, 300, 80, white, white, white, white, 0x10406080);
  gpu_draw_triangles(&atlas, own, 6);

  // A batch past upstream's 24000-vertex UI batches: a field of small quads.
  const uint32_t quads = 9000;
  GpuVertex* field = gpu_allocate_vertices(quads * 6);
  for (uint32_t q = 0; q < quads; q++) {
    float x = 400 + (q % 150) * 4.0f + shift, y = 600 + (q / 150) * 1.75f;
    uint32_t rgba = ((q * 37) & 0xFF) << 24 | ((q * 11) & 0xFF) << 16 | 0x8000 | 0xFF;
    put_quad(field + q * 6, x, y, 3.5f, 1.5f, white, white, white, white, rgba);
  }
  gpu_draw_triangles(&atlas, field, quads * 6);
}

#ifdef RNX_TEST_CONSOLE
// The console demo: the same scenes, animated, presented to the CoreWindow
// until pump() reports the window closed. Returns nonzero on a backend error.
int rnx_scenes_console(int (*pump)(void)) {
  gpu_init();
  if (gpu_d3d12_error()) return 1;
  create_textures();
  for (uint32_t frame = 0; pump(); frame++) {
    if (frame % 120 == 0) paint_atlas(frame / 120);
    draw_ui(0x202833FF, (float)(frame % 240) * 0.5f);
    gpu_end_frame();
    if (gpu_d3d12_error()) return 1;
    gpu_wait_vblank();
  }
  gpu_shutdown();
  return 0;
}
#else
int main(void) {
  gpu_init();
#ifdef RNX_TEST_D3D12
  if (gpu_d3d12_error()) {
    printf("init failed: %s\n", gpu_d3d12_error());
    return 1;
  }
#endif
  create_textures();

  draw_ui(0x202833FF, 0);
  end_and_capture(1);

  // The atlas changes between frames, and again in the middle of a frame:
  // draws before the change see the old glyphs, draws after see the new.
  paint_atlas(3);
  draw_ui(0xF4F4F5FF, 0.5f);
  GpuVertex* before = gpu_allocate_vertices(6);
  put_quad(before, 1000, 600, 66, 66, atlas_u(8), atlas_u(8), atlas_u(30), atlas_u(30), 0x000000FF);
  gpu_draw_triangles(&atlas, before, 6);
  for (int y = 8; y < 30; y++) memset(atlas.pixels + y * atlas.pitchInBytes + 8, 128, 22);
  gpu_texture_changed(&atlas);
  GpuVertex* after = gpu_allocate_vertices(6);
  put_quad(after, 1100, 600, 66, 66, atlas_u(8), atlas_u(8), atlas_u(30), atlas_u(30), 0x000000FF);
  gpu_draw_triangles(&atlas, after, 6);
  end_and_capture(2);

  // A third frame reuses the first frame's slot of vertex and upload memory.
  draw_ui(0x101010FF, 0.25f);
  end_and_capture(3);

#ifdef RNX_TEST_D3D12
  // The CPU framebuffer path: 0xRRGGBBAA pixels copied to the screen as is.
  GpuFrontBuffer* front = gpu_back_buffer();
  for (int y = 0; y < GPU_HEIGHT; y++)
    for (int x = 0; x < GPU_WIDTH; x++) front->pixels[y * GPU_WIDTH + x] = (uint32_t)(x & 0xFF) << 24 | (uint32_t)(y & 0xFF) << 16 | 0x5AFF;
  gpu_present();
  static uint8_t rgba[GPU_WIDTH * GPU_HEIGHT * 4];
  int bad = !gpu_d3d12_read_frame(rgba);
  for (int y = 0; y < GPU_HEIGHT && !bad; y++)
    for (int x = 0; x < GPU_WIDTH; x++) {
      const uint8_t* p = rgba + (y * GPU_WIDTH + x) * 4;
      if (p[0] != (x & 0xFF) || p[1] != (y & 0xFF) || p[2] != 0x5A || p[3] != 0xFF) { bad = 1; break; }
    }
  printf("cpu framebuffer present: %s\n", bad ? "MISMATCH" : "exact");
  printf("frames in flight after finish: %u\n", (gpu_finish(1000), gpu_frames_in_flight()));
  if (bad) return 1;
#endif
  gpu_shutdown();
  printf("scenes rendered\n");
  return 0;
}
#endif
