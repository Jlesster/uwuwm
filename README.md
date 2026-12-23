<p align="center">
  <img src="assets/icon/uwuwm.svg" alt="uwuwm logo" width="200">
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
-   **Soft looks:** rounded corners, pastel borders and smooth animations.
-   **Scratchpads and window rules** to tuck things exactly where they belong.
-   **Lua config** with hot reload, event hooks and LuaLS completion.
-   **Up to 32 workspaces** (9 by default).
-   **XWayland**, layer shell, session lock, screencopy and more.

##   Requirements

- Linux, a C++23 compiler, `meson`, `ninja` and `pkg-config`
- wlroots 0.20 and SceneFX 0.5
- wayland-server, `wayland-protocols`, `wayland-scanner`
- Lua 5.4+, xkbcommon, libinput, xcb, xcb-icccm
- XWayland for X11 apps

##   Install

```bash
git clone https://github.com/Jlesster/uwuwm.git
cd uwuwm
meson setup builddir --prefix=/usr
ninja -C builddir
sudo meson install -C builddir
```

Then pick **UwUwm** in your display manager, or run `uwuwm` from a TTY.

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
`$XDG_CONFIG_HOME`).

> **Heads up!** Your first `uwu.bind` call removes **all** built-in binds, so
> bring along every key you want to keep.

```lua
uwu.window.border_width = 2
uwu.window.border_focused = "#cba6f7"
uwu.window.rounding = 10

uwu.layout.default = "dwindle"
uwu.layout.gap = 8

uwu.input.kb_layout = "gb"

uwu.bind("super+return", uwu.spawn("wezterm"))
uwu.bind("super+q", uwu.client.close())
uwu.bind("super+shift+e", uwu.quit())

for i = 1, 9 do
  uwu.bind("super+" .. i, uwu.workspace.focus(i))
  uwu.bind("super+shift+" .. i, uwu.workspace.move(i))
end

uwu.scratchpad.define("term", { width = 0.6, height = 0.6, spawn = "wezterm" })
uwu.bind("super+s", uwu.scratchpad.toggle("term"))

uwu.rule({ app_id = "pavucontrol", float = true })
```

The full API is documented in [`assets/meta/uwu.lua`](assets/meta/uwu.lua).

---

<p align="center">
  Made with 💜 and a little <code>uwu</code>.
</p>
