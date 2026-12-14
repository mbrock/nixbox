# Copied into the root of the upstream checkout by app.nix, next to native/;
# this port's own files sit under nixbox/.
project('react-native-xbox', 'c', 'cpp',
  default_options: ['c_std=gnu11', 'cpp_std=c++20', 'warning_level=0'])

c_args = [
  '-w',
  '-include', meson.current_source_dir() / 'nixbox/compat/uwp-compat.h',
]
deps = [dependency('sdl3')]
if get_option('js_engine') == 'jsc'
  deps += dependency('javascriptcore')
  engine_dir = 'nixbox/jsc'
  engine = files('nixbox/jsc/adapter.cpp')
else
  engine_dir = 'native/vendor/quickjs'
  quickjs_version = run_command('cat', engine_dir / 'VERSION', check: true).stdout().strip()
  c_args += '-DCONFIG_VERSION="' + quickjs_version + '"'
  engine = files(
    'native/vendor/quickjs/quickjs.c',
    'native/vendor/quickjs/libregexp.c',
    'native/vendor/quickjs/libunicode.c',
    'native/vendor/quickjs/cutils.c',
    'native/vendor/quickjs/dtoa.c',
  )
endif

sources = files(
  'native/js/js-runtime.c',
  'native/vendor/yoga/Yoga.c',
  'native/vendor/yoga/YGEnums.c',
  'native/vendor/yoga/YGNodeList.c',
  'native/text/text.c',
  'native/text/text-atlas.c',
  'native/text/text-font.c',
  'native/text/stb-truetype.c',
  'native/ui/view.c',
  'native/ui/layout.c',
  'native/ui/render.c',
  'native/ui/shapes.c',
  'native/ui/events.c',
  'native/ui/images.c',
  'native/ui/focus.c',
  'native/ui/ui.c',
  'nixbox/keyboard/keyboard.c',
  'nixbox/keyboard/keyboard-uwp.cpp',
  'native/ui/ui-binding.c',
  'native/ui/ui-commands.c',
  'native/ui/ui-lock-host.c',
  'nixbox/compat/uwp-compat.c',
  'nixbox/js-prelude.c',
  'nixbox/host/host.c',
  'nixbox/host/main.cpp',
)

includes = include_directories(
  'nixbox', 'nixbox/compat', 'nixbox/d3d12', 'native/gpu', 'native/ui', 'native/text',
  'native/vendor/yoga', 'native/vendor/stb', 'native/js', engine_dir)

if get_option('renderer') == 'd3d12'
  # gpu-d3d12.cpp implements all of gpu.h; its shader headers come from
  # buildInputs. See ports/react-native/d3d12/README.md.
  gpu = static_library('gpu', 'nixbox/d3d12/gpu-d3d12.cpp',
    include_directories: includes)
  c_args += '-DRNX_D3D12'
  link_args = ['-ld3d12', '-ldxgi']
else
  # The software rasterizer shades every pixel of each redraw in floats. Fast
  # math and the console's Zen 2 vector units halve its time (74 to 43 ms per
  # Kitchen Sink frame on a 2.6 GHz Xeon); the rest keeps IEEE math.
  gpu = static_library('gpu', 'native/gpu/gpu-host.c',
    c_args: c_args + ['-ffast-math', '-march=znver2'],
    include_directories: includes)
  link_args = []
endif

subdir('nixbox/network')
subdir('nixbox/xpo')

executable(meson.project_name(), sources, engine, network_sources, xpo_sources,
  c_args: c_args,
  include_directories: includes,
  link_with: gpu,
  # A PDB (app.nix builds with -Ddebug=true) turns off identical code
  # folding unless asked for, which would move code relative to plain builds.
  link_args: link_args + network_link_args + xpo_link_args + ['-Wl,/OPT:ICF'],
  dependencies: deps,
  win_subsystem: 'windows',
  install: true)
