project(
  'uwuwm',
  ['cpp', 'c'],
  version: '0.1.3',
  default_options: ['cpp_std=c++23', 'warning_level=2'],
)

sources = [
  'src/main.cpp',
  'src/input/input.cpp',
  'src/input/cursor.cpp',
  'src/input/seat.cpp',
  'src/shell/client.cpp',
  'src/shell/ghost.cpp',
  'src/shell/x_client.cpp',
  'src/shell/layer_surface.cpp',
  'src/shell/popup.cpp',
  'src/shell/layout.cpp',
  'src/config/config.cpp',
  'src/config/watcher.cpp',
  'src/shell/shell.cpp',
  'src/shell/ipc.cpp',
  'src/lua/runtime.cpp',
  'src/backend/server.cpp',
  'src/backend/capture.cpp',
  'src/backend/session_lock.cpp',
]
includes = [include_directories('include/')]

scenefx_proj = subproject(
  'scenefx',
  default_options: [
    'default_library=static',
    'examples=false',
    'werror=false',
  ],
)
scenefx = scenefx_proj.get_variable('scenefx')

wlroots = dependency(['wlroots-0.20', 'wlroots0.20'])
wayland_server = dependency('wayland-server')
xkbcommon = dependency('xkbcommon')
wayland_scanner = find_program('wayland-scanner')
wl_protocols = dependency('wayland-protocols')
lua = dependency(['lua5.4', 'lua-5.4', 'lua54', 'lua'], version: '>=5.4')

# C++ can't parse C99 `[static N]`, so shadow these headers with stripped copies
compat_dir = meson.current_build_dir() / 'wlroots-cxx-compat'
cflags = run_command('pkg-config', '--cflags-only-I', wlroots.name(), check: true).stdout().strip()
shim = 'for f in $2; do s=${f#-I}/$1; [ -f "$s" ] || continue; mkdir -p "$(dirname "$3")"; sed "s/\\[static /[/g" "$s" > "$3"; exit; done; exit 1'
foreach h : ['wlr/render/color.h']
  run_command('sh', '-c', shim, 'shim', h, cflags, compat_dir / h, check: true)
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
  cpp_args: [
    '-I' + compat_dir,
    '-DWLR_USE_UNSTABLE',
    '-DUWUWM_VERSION="' + meson.project_version() + '"',
  ],
  install: true,
)

executable('uwuctl', 'src/uwuctl.cpp', install: true)

install_data(
  'assets/data/uwuwm.desktop',
  install_dir: get_option('datadir') / 'wayland-sessions',
)

install_data(
  'assets/data/uwuwm-session',
  install_dir: get_option('bindir'),
  install_mode: 'rwxr-xr-x',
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

install_data(
  'assets/data/uwuwm-session.target',
  install_dir: get_option('prefix') / 'lib/systemd/user',
)

install_data(
  'assets/data/xdg-desktop-portal.conf',
  install_dir: '/etc/xdg/xdg-desktop-portal-wlr',
  rename: 'UwUwm',
)
install_data('assets/config.lua', install_dir: '/etc/xdg/uwuwm')
install_subdir('assets/meta', install_dir: '/etc/xdg/uwuwm')
