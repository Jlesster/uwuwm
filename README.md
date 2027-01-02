<p align="center">
  <img src="assets/uwuwm.svg" alt="uwuwm logo" width="200">
</p>
<h1 align="center">uwuwm</h1>

<p align="center">
  <img src="https://img.shields.io/badge/language-C++23-cba6f7?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++23" />
  <img src="https://img.shields.io/badge/config-Lua-b4befe?style=for-the-badge&logo=lua&logoColor=white" alt="Lua" />
  <img src="https://img.shields.io/badge/build-meson-f5c2e7?style=for-the-badge&logo=meson&logoColor=white" alt="Meson" />
  <img src="https://img.shields.io/badge/wayland-wlroots-94e2d5?style=for-the-badge&logo=wayland&logoColor=white" alt="wlroots" />
  <img src="https://img.shields.io/badge/platform-linux-fab387?style=for-the-badge&logo=linux&logoColor=white" alt="Linux" />
</p>

<p align="center">
  <strong>A cosy little tiling compositor with big cat energy.</strong> ฅ^•ﻌ•^ฅ<br/>
  <em>Suckless in spirit, soft around the corners,<br/>
  and configured in Lua.</em>
</p>

---

##   What is uwuwm?

`uwuwm` is a tiling Wayland compositor written in C++23 on top of wlroots and
SceneFX. It stays small and direct, but keeps the comforts you actually want.
It learned a lot from [dwl](https://codeberg.org/dwl/dwl), while going its own
way.

##   Features

-   **Two layouts:** `dwindle` and `master-stack`, with gaps and smart gaps.
-   **Soft looks:** rounded corners, pastel borders, and animations for
    opening, closing and moving windows.
-   **Cursor theming** straight from your config.
-   **Tiling scratchpads and window rules** to tuck things exactly where they
    belong.
-   **Lua config** with hot reload, event hooks and LuaLS completion.
-   **Touchpad gestures**, including workspace swipes that follow your fingers.
-   **Screen sharing** of a whole output or a single window.
-   **Taskbar friendly:** foreign toplevel management, ext-workspace and a small JSON IPC socket.
-   **Up to 32 workspaces** (9 by default).
-   **XWayland**, layer shell, session lock, screencopy and more.
-   **`uwuctl clients`** to see every window and what your rules can match.

##   Requirements

- Linux, a C++23 compiler, `meson`, `ninja` and `pkg-config`
- wlroots 0.20 (SceneFX 0.5 is vendored, so you don't install it)
- wayland-server, `wayland-protocols`, `wayland-scanner`
- Lua 5.4+, xkbcommon, libinput, xcb, xcb-icccm
- XWayland for X11 apps

Optional, at runtime:

- `xdg-desktop-portal`, `-gtk` and `-wlr` for file dialogs, screenshots and
  screen sharing
- `fuzzel` to choose what to share
- `gnome-keyring` for the Secret portal
- `notify-send` for config error notices

##   Install

```bash
git clone https://github.com/Jlesster/uwuwm.git
cd uwuwm
meson setup builddir --prefix=/usr
ninja -C builddir
sudo meson install -C builddir
```

Then pick **UwUwm** in your display manager, or run `uwuwm` from a TTY.

The session starts `uwuwm-session.target`, which binds to
`graphical-session.target` for your user services.

##   Default keys

| Key | Does |
| --- | --- |
| `Super` + `Return` | Open wezterm |
| `Super` + `Q` | Close window |
| `Super` + `J` / `K` | Focus next / previous |
| `Super` + `F` | Fullscreen |
| `Super` + `Shift` + `F` | Maximize |
| `Super` + `Shift` + `Space` | Toggle floating |
| `Super` + `Shift` + `PageUp` | Toggle layout |
| `Super` + `1`–`9` | Go to workspace |
| `Super` + `Shift` + `1`–`9` | Send window to workspace |
| `Super` + left / right drag | Move / resize window |

##   Configure

Your config lives at `~/.config/uwuwm/config.lua` (or under
`$XDG_CONFIG_HOME`). An example is installed at `/etc/xdg/uwuwm/config.lua`.

> **Heads up!** Your first `uwu.bind` call removes **all** built-in binds, so
> bring along every key you want to keep.

```lua
uwu.window({
  border_width = 2,
  border_focused = "#cba6f7",
  rounding = 10,
})

uwu.cursor("Adwaita", 24)

uwu.layout.default = "dwindle"
uwu.layout.gap = 8

uwu.input.kb_layout = "gb"

uwu.anim.duration = 250       -- milliseconds, 0-2000
uwu.anim.curve = "out_expo"

uwu.env("MOZ_ENABLE_WAYLAND", "1")

uwu.gesture({ fingers = 3, horizontal = "workspace", up = uwu.client.fullscreen() })

uwu.bind("super+return", uwu.spawn("wezterm"))
uwu.bind("super+q", uwu.client.close())
uwu.bind("super+shift+e", uwu.quit())

for i = 1, 9 do
  uwu.bind("super+" .. i, uwu.workspace.focus(i))
  uwu.bind("super+shift+" .. i, uwu.workspace.move(i))
end

uwu.scratchpad.define("term", { padding = 64, spawn = "wezterm" })
uwu.bind("super+s", uwu.scratchpad.toggle("term"))
uwu.bind("super+shift+s", uwu.workspace.move("term")) -- send to scratchpad

uwu.bind("super+shift+h", uwu.client.move("left"))
uwu.bind("super+shift+l", uwu.client.move("right"))

uwu.rule({ app_id = "pavucontrol", float = true })
```

Binds repeat while held unless you pass `{ repeating = false }`.

The full API is documented in [`assets/meta/uwu.lua`](assets/meta/uwu.lua).

##   Logs

Output goes to `~/.local/state/uwuwm/uwuwm.log` (or under `$XDG_STATE_HOME`).
The previous run is kept as `uwuwm.log.old`.

##   IPC

Connect to `$UWUWM_SOCK` to get one JSON line straight away, then another on
each change:

```json
{"monitors":[{"name":"eDP-1","active":0,"workspaces":[2,0,1]}]}
```

`active` counts from 0, and each entry in `workspaces` is a window count.

Send `clients` to get one tab-separated line per window, after which the
connection closes. `uwuctl` formats this for you:

```bash
uwuctl clients
```

---

<p align="center">
  Made with 💜 and a little <code>uwu</code>.
</p>
