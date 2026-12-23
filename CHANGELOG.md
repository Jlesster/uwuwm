# Changelog

All notable changes to uwuwm are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/) (pre-1.0: minor bumps may break things).

## [0.1.0] - 2026-12-23

The first release! 🎀 uwuwm is a small, suckless-in-spirit tiling Wayland
compositor written in C++23, built on wlroots and SceneFX, and configured in
Lua.

### Added

- **Tiling.** `dwindle` and `master-stack` layouts, switchable per workspace,
  with split toggling, ratio adjustment, inner and outer gaps, smart gaps and a
  connected mode.
- **Windows.** Floating, fullscreen, maximize, and mouse move and resize.
- **Workspaces.** 9 by default, configurable from 1 to 32.
- **Scratchpads.** Named scratchpads with optional size and spawn command.
- **Window rules** matched by `app_id` or title regex: float, sticky,
  focusable, size, position, aspect lock and scratchpad assignment.
- **Looks.** Coloured borders, per-corner rounding and animations with a
  choice of easing curves.
- **Lua configuration** with hot reload, custom keyboard and mouse binds,
  autostart, event hooks, window queries and LuaLS type stubs.
- **Input.** Keyboard layout and repeat settings, plus touchpad and pointer
  options.
- **Monitors.** Per-output mode, scale, transform, position and adaptive sync.
- **XWayland** support for X11 apps.
- **Desktop protocols**, including layer shell, session lock, ext-workspace,
  screencopy, data control, idle notify and inhibit, gamma control, output
  power management, fractional scale, pointer constraints and XDG activation.
- A `uwuwm.desktop` session entry for display managers.

### Known limitations

- The built-in binds have no quit key. Bind `uwu.quit()` in your config.
- The built-in defaults assume `wezterm`, a `gb` keyboard layout and a
  1920x1080@144 adaptive-sync output. Override them in your config.

[0.1.0]: https://github.com/Jlesster/uwuwm/releases/tag/v0.1.0
