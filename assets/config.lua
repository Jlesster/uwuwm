local meta = 'super'
local term = 'kitty'

uwu.window({
  border_width = 2,
  border_focused = '#cba6f7',
  border_unfocused = '#38384d',
  rounding = 8,
  client_decorations = false,
})

uwu.layout({
  connected = true,
  smart_gaps = false,
  default = 'dwindle',
  outer_gap = 8,
  gap = 8,
})

uwu.input({
  kb_layout = 'gb',
  repeat_rate = 25,
  repeat_delay = 250,
  tap_to_click = true,
  natural_scroll = true,
  disable_while_typing = false,
})

uwu.monitors['eDP-1'] = { mode = '1920x1080@144', adaptive_sync = true }

for i = 1, 9 do
  uwu.bind(meta .. '+' .. i, function()
    uwu.workspace.focus(i)
  end)
  uwu.bind(meta .. ' + shift + ' .. i, function()
    uwu.workspace.move(i)
  end)
end

uwu.bind(meta .. '+shift + delete', uwu.quit)

for key, dir in pairs({ h = 'left', j = 'down', k = 'up', l = 'right' }) do
  uwu.bind('Super + Shift + ' .. key, uwu.client.move(dir))
end

uwu.autostart({
  'quickshell',
  'wl-paste --watch cliphist store &',
})

uwu.bind(meta .. ' + ;', uwu.layout.ratio(1))
uwu.bind(meta .. " + '", uwu.layout.ratio(-1))
uwu.bind(meta .. ' + shift + ;', uwu.layout.ratio(2))
uwu.bind(meta .. " + shift + '", uwu.layout.ratio(-2))

uwu.bind(meta .. ' + delete', uwu.layout.toggle)
uwu.bind(meta .. ' + mouse:left', uwu.client.drag)
uwu.bind(meta .. ' + mouse:right', uwu.client.resize)
uwu.bind(meta .. ' + shift+space', uwu.client.float)
uwu.bind(meta .. ' + f', uwu.client.fullscreen)
uwu.bind(meta .. ' + d', uwu.client.maximize)
uwu.bind(meta .. ' + j', uwu.client.next)
uwu.bind(meta .. ' + k', uwu.client.prev)
uwu.bind(meta .. ' + q', uwu.client.close)
uwu.bind(meta .. ' + e', { term .. ' yazi' })
uwu.bind(meta .. ' + t', { term })
uwu.bind(meta .. ' + shift + s', { 'grim $(slurp) | wl-copy' })
uwu.bind('XF86AudioMute', { 'wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle' })
uwu.bind('XF86AudioRaiseVolume', { 'wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+' })
uwu.bind('XF86AudioLowerVolume', { 'wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%-' })

uwu.bind(meta .. ' + w', { 'zen-browser' })

uwu.rule({
  title = 'Picture-in-Picture',
  sticky = true,
  float = true,
  focusable = false,
  keep_aspect = true,
  position = { x = 1500, y = 60 },
  size = { w = 400, h = 223 },
})

uwu.rule({
  title = 'Discord',
  scratchpad = 'discord',
  lock = true,
})
uwu.scratchpad.define('discord', {
  padding = 22,
  spawn = 'discord',
})
uwu.bind(meta .. '+F2', uwu.scratchpad.toggle('discord'))

uwu.env('QT_QPA_PLATFORMTHEME', 'qt6ct')

uwu.gesture({
  fingers = 3,
  horizontal = 'workspace',
  down = uwu.scratchpad.toggle('vesktop'),
})
