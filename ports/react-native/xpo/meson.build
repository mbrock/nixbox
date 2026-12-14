# Xpo modules. Add `subdir('nixbox/xpo')` before the executable, then
# xpo_sources to its sources, xpo_includes to include_directories (for
# xpo.h), and xpo_link_args to link_args. The sources expect the parent's
# QuickJS and native/js include directories, its force-included
# uwp-compat.h, and SDL3. DPAPI and XAudio2 come from WindowsApp.lib, which the app
# compiler already links, so nothing extra is needed there.
xpo_sources = files(
  'xpo.c',
  'storage.c',
  'files.c',
  'haptics.c',
  'audio.c',
  'device.c',
  'platform.cpp',
  'xaudio.cpp',
)
xpo_includes = include_directories('.')
xpo_link_args = []
