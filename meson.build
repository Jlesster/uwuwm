project(
  'uwuwm',
  ['cpp', 'c'],
  version: '0.1.0',
  default_options: ['cpp_std=c++23', 'warning_level=2'],
)

sources = [
  'src/main.cpp',
  'src/input/input.cpp',
  'src/input/cursor.cpp',
  'src/input/seat.cpp',
  'src/shell/client.cpp',
  'src/shell/x_client.cpp',
  'src/shell/layer_surface.cpp',
  'src/shell/popup.cpp',
  'src/shell/layout.cpp',
  'src/config/config.cpp',
  'src/config/watcher.cpp',
  'src/shell/shell.cpp',
  'src/lua/runtime.cpp',
  'src/backend/server.cpp',
  'src/backend/capture.cpp',
  'src/backend/session_lock.cpp',
]
includes = [include_directories('include/')]

# Meson tries each name in order until one resolves — covers the
# CachyOS/AUR-style wlroots0.N packages as well as Arch official's bare
# `wlroots`. Add/reorder entries to match what `pkg-config --list-all |
# grep wlroots` actually shows on your system.
wlroots = dependency(
  ['wlroots-0.21', 'wlroots-0.20', 'wlroots0.21', 'wlroots0.20', 'wlroots'],
)
wayland_server = dependency('wayland-server')
xkbcommon = dependency('xkbcommon')

# --- C++ compatibility shim for two wlroots headers ----------------------
# wlr/render/color.h and wlr/types/wlr_scene.h declare a few functions
# using C99's "static array size" parameter syntax, e.g.:
#   struct wlr_color_transform *wlr_color_transform_init_matrix(
#       const float matrix[static 9]);
# That syntax never parses in C++, any standard — it's not an extern "C"
# or compiler-flag issue. `static` there is purely an optional hint with
# no effect on the resulting pointer type or ABI, so we generate
# byte-identical copies with `static ` stripped from the array brackets
# and put that directory ahead of the real wlroots include path.

# CONFIRM this is still needed against your installed wlroots version
# before trusting it — this was true for one specific checkout, not a
# permanent wlroots property. If wlroots has since fixed this upstream,
# delete this whole section and just use `wlroots` directly below.
# `dep.get_variable(pkgconfig: 'includedir')` is a trap here: it returns
# the package's generic autoconf-style `includedir` variable (usually
# just /usr/include), which is NOT the same as the versioned path
# (/usr/include/wlroots-0.20/...) that only shows up inside the
# package's `Cflags:` line. Query the real `-I` flags directly instead.
wlroots_pcnames = [
  'wlroots-0.21',
  'wlroots-0.20',
  'wlroots0.21',
  'wlroots0.20',
  'wlroots',
]
wlroots_pcname = ''
foreach name : wlroots_pcnames
  if wlroots_pcname == '' and run_command(
    'pkg-config',
    '--exists', name,
    check: false,
  ).returncode() == 0
    wlroots_pcname = name
  endif
endforeach
if wlroots_pcname == ''
  error(
    'could not determine the wlroots pkg-config name for the header-compat shim',
  )
endif

incflags = run_command(
  'pkg-config',
  '--cflags-only-I', wlroots_pcname,
  check: true,
).stdout().strip().split(
  ' ',
)
wlroots_incdirs = []
foreach flag : incflags
  if flag != '' and flag.startswith('-I')
    wlroots_incdirs += flag.substring(2)
  endif
endforeach

compat_dir = meson.current_build_dir() / 'wlroots-cxx-compat'
compat_relpaths = ['wlr/render/color.h', 'scenefx/types/wlr_scene.h']

run_command('mkdir', '-p', compat_dir / 'wlr/render', check: true)
run_command('mkdir', '-p', compat_dir / 'scenefx/types', check: true)

foreach flag : run_command('pkg-config', '--cflags-only-I', 'scenefx-0.5', check: true).stdout().strip().split(' ')
  if flag.startswith('-I')
    wlroots_incdirs += flag.substring(2)
  endif
endforeach

foreach relpath : compat_relpaths
  src = ''
  foreach incdir : wlroots_incdirs
    candidate = incdir / relpath
    if src == '' and run_command('test', '-f', candidate, check: false).returncode() == 0
      src = candidate
    endif
  endforeach
  if src == ''
    error(
      'could not locate @0@ under any of @1@ — check pkg-config --cflags @2@'.format(
        relpath,
        wlroots_incdirs,
        wlroots_pcname,
      ),
    )
  endif
  dst = compat_dir / relpath
  run_command(
    'sh',
    '-c', 'sed -E \'s/\[static ([0-9]+)\]/[\\1]/g\' "$1" > "$2"',
    'sed-compat',
    src,
    dst,
    check: true,
  )
endforeach

wayland_scanner = find_program('wayland-scanner')
wl_protocols = dependency('wayland-protocols')
lua = dependency(['lua5.4', 'lua-5.4', 'lua54', 'lua'], version: '>=5.4')
scenefx = dependency('scenefx-0.5')

foreach flag : run_command('pkg-config', '--cflags-only-I', 'scenefx-0.5', check: true).stdout().strip().split(' ')
  if flag.startswith('-I')
    wlroots_incdirs += flag.substring(2)
  endif
endforeach

layer_shell_h = custom_target(
  'wlr-layer-shell-header',
  input: 'protocols/wlr-layer-shell-unstable-v1.xml',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  output: 'wlr-layer-shell-unstable-v1-protocol.h',
)

output_power_h = custom_target(
  'wlr-output-power-header',
  input: 'protocols/wlr-output-power-management-unstable-v1.xml',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  output: 'wlr-output-power-management-unstable-v1-protocol.h',
)

pointer_constraints_h = custom_target(
  'pointer-constraints-header',
  input: wl_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/pointer-constraints/pointer-constraints-unstable-v1.xml',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  output: 'pointer-constraints-unstable-v1-protocol.h',
)

ext_workspace_h = custom_target(
  'ext-workspace-header',
  input: wl_protocols.get_variable(pkgconfig: 'pkgdatadir') / 'staging/ext-workspace/ext-workspace-v1.xml',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
  output: 'ext-workspace-v1-protocol.h',
)

libinput = dependency('libinput')
xcb = dependency('xcb')
xcb_icccm = dependency('xcb-icccm')

executable(
  'uwuwm',
  sources: [
    sources,
    layer_shell_h,
    output_power_h,
    pointer_constraints_h,
    ext_workspace_h,
  ],
  dependencies: [
    scenefx,
    wlroots,
    lua,
    wayland_server,
    xkbcommon,
    libinput,
    xcb,
    xcb_icccm,
  ],
  include_directories: includes,
  cpp_args: ['-I' + compat_dir, '-DWLR_USE_UNSTABLE'],
  install: true,
)

install_data(
  'assets/data/uwuwm.desktop',
  install_dir: get_option('datadir') / 'wayland-sessions',
)

install_data(
  'assets/data/uwuwm-portals.conf',
  install_dir: get_option('datadir') / 'xdg-desktop-portal',
)

install_data(
  'assets/uwuwm.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps',
  rename: 'uwuwm.svg',
)

install_data('assets/config.lua', install_dir: '/etc/xdg/uwuwm')
install_subdir('assets/meta', install_dir: '/etc/xdg/uwuwm/')
