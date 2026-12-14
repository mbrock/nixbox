# Copied into the root of the upstream checkout by default.nix, like the
# port's own meson.build, with xpo under nixbox/xpo.
project('xpo-test', 'c', 'cpp',
  default_options: ['c_std=gnu11', 'cpp_std=c++20', 'warning_level=0'])

quickjs_version = run_command('cat', 'native/vendor/quickjs/VERSION', check: true).stdout().strip()
c_args = [
  '-w',
  '-DCONFIG_VERSION="' + quickjs_version + '"',
  '-include', meson.current_source_dir() / 'nixbox/compat/uwp-compat.h',
]

subdir('nixbox/xpo')

executable('xpo-test',
  files(
    'native/vendor/quickjs/quickjs.c',
    'native/vendor/quickjs/libregexp.c',
    'native/vendor/quickjs/libunicode.c',
    'native/vendor/quickjs/cutils.c',
    'native/vendor/quickjs/dtoa.c',
    'native/js/js-runtime.c',
    'nixbox/compat/uwp-compat.c',
    'nixbox/js-prelude.c',
    'nixbox/xpo-test/host.c',
    'nixbox/xpo-test/main.cpp',
  ) + xpo_sources,
  c_args: c_args,
  include_directories: [xpo_includes,
    include_directories('nixbox/compat', 'native/js', 'native/vendor/quickjs')],
  link_args: xpo_link_args,
  dependencies: dependency('sdl3'),
  win_subsystem: 'windows',
  install: true)
