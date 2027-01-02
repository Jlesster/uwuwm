# Changelog

All notable changes to uwuwm are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/) (pre-1.0: minor bumps may break things).

## [0.1.3] - 2027-01-02

Windows now fade when they close or get covered, resizes no longer stretch
stale contents, and the cursor theme is configurable from Lua.

### Added

- `uwu.cursor(theme, size)` to set the cursor theme, including for XWayland
  and user services.
- Close and cover animations for windows.
- Logging to `~/.local/state/uwuwm/uwuwm.log` (or under `$XDG_STATE_HOME`),
  keeping the previous run as `uwuwm.log.old`.
- A startup banner with the version, PID and log path.
- Config hot reload now watches subfolders and symlinked Lua files.
- A `uwuwm-session` script, installed alongside the compositor.

### Changed

- **Breaking:** `uwu.scratchpad.send(name)` is removed. Use
  `uwu.workspace.move(name)`.
- A new window from the same app as the focused scratchpad window opens
  floating in that scratchpad.
- Resizing shows a snapshot of the old contents until the app catches up.
- A lone tiled window can no longer be maximised.
- Session startup and shutdown go through `uwuwm-session`.
- XWayland dialogs, splash screens, utility windows, toolbars and fixed-size
  windows now open floating.

### Fixed

- Scratchpad rules now apply to apps that set their title or app ID within 5s
  of opening.
- Toggling a visible, empty scratchpad runs its `spawn` command instead of
  hiding it.
- `DBUS_SESSION_BUS_ADDRESS` is filled in from `XDG_RUNTIME_DIR` when unset.

## [0.1.2] - 2026-12-27

### Added

- **`uwuctl clients`** lists every window as a tree by monitor and workspace or
  scratchpad, with titles, app IDs, geometry and flags.
- A `clients` request on the IPC socket.
- `uwu.client.move(dir)` to swap a tiled window with its neighbour.
- `initial_app_id` and `initial_title` in window rules and client info.
- A `locked` scratchpad option, which only admits windows whose rule targets it.

### Changed

- **Breaking:** the scratchpad `width` and `height` options are replaced by
  `padding` (pixels from the screen edges, default 48).
- Scratchpads now have their own tiling layout. Windows in them tile unless they
  float by rule or preference.
- Each monitor shows one scratchpad at a time.
- New windows can open into a visible, unlocked scratchpad when it is empty or
  focused.
- Child windows of a scratchpad window open floating in the same scratchpad.
- Windows locked to a scratchpad by a rule can now be tiled.
- The example config is much fuller.

### Fixed

- Child windows are raised along with their parent on focus.

## [0.1.1] - 2026-12-26

### Added

- **Touchpad gestures** with `uwu.gesture`: swipes and pinches, modifiers,
  lock-screen binds, and finger-following workspace swipes. Unbound gestures
  are passed to apps.
- **Screen sharing** of whole outputs or single windows, with a themed `fuzzel`
  chooser.
- **Foreign toplevel management**, so taskbars and tools such as `wlrctl` can
  list, focus and close windows.
- **IPC socket** (`$UWUWM_SOCK`) that streams monitor and workspace state as
  JSON lines.
- `uwu.env(name, value)` to set variables for launched programs.
- `uwu.window.client_decorations` to let apps draw their own titlebars.
- Monitor rules `allow_tearing` and `max_render_time`.
- A `follow` bind option for moving a window between workspaces.
- Dialog hints (`xdg-dialog`), so hinted dialogs float, and `xdg-foreign`.
- A systemd user target (`uwuwm-session.target`) and a portal preference file.

### Changed

- Binds now repeat while held by default. Set `repeating = false` to opt out.
- Moving a window to another workspace now follows it by default. Set
  `follow = false` for the old behaviour.
- Monitor rules now apply on config reload.
- Tiled windows are resized together once clients are ready (150 ms limit).
- The `reload` event now fires only after a successful reload.
- Connected mode overlaps neighbouring borders.
- Windows covered by a fullscreen or maximized window are hidden.
- `XDG_CURRENT_DESKTOP` is now `UwUwm`.
- SceneFX is vendored and built as a subproject.

### Fixed

- Opening a scratchpad no longer drops another window out of fullscreen.
- Keys consumed by a bind are no longer reported as held to the newly focused
  window.
- Mouse binds respect the lock screen unless marked `locked`.
- Layer surfaces with no requested output skip disabled monitors.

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

[0.1.3]: https://github.com/Jlesster/uwuwm/releases/tag/v0.1.3
[0.1.2]: https://github.com/Jlesster/uwuwm/releases/tag/v0.1.2
[0.1.1]: https://github.com/Jlesster/uwuwm/releases/tag/v0.1.1
[0.1.0]: https://github.com/Jlesster/uwuwm/releases/tag/v0.1.0
