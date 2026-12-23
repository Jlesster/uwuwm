---@meta

---@class uwu
uwu = {}

---"#rrggbb" or "#rrggbbaa"
---@alias uwu.Color string

---@alias uwu.LayoutName "dwindle"|"master-stack"

---@class (exact) uwu.Window
---@field border_width integer 0-100
---@field border_focused uwu.Color
---@field border_unfocused uwu.Color
uwu.window = {}

---@class (exact) uwu.Layout
---@field default uwu.LayoutName
---@field gap integer gap between windows, 0-500
---@field outer_gap integer gap at screen edges, 0-500
uwu.layout = {}

--Swap the current workspace between dwindle and master-stack
function uwu.layout.toggle() end

---@class (exact) uwu.Workspace
---@field count integer 1-32
uwu.workspace = {}

---@param n integer 1-based
function uwu.workspace.focus(n) end

---@param n integer 1-based
---@param id? integer leave out for the bind's window
function uwu.workspace.move(n, id) end

---@return integer # 1-based
function uwu.workspace.current() end

---@class (exact) uwu.Input
---@field kb_layout string
---@field kb_variant string
---@field kb_options string
---@field repeat_rate integer
---@field repeat_delay integer milliseconds
---@field soft_cursor_focus boolean
---@field tap_to_click boolean
---@field natural_scroll boolean
---@field disable_while_typing boolean
---@field accel_speed number -1 to 1
---@field flat_accel boolean
uwu.input = {}

---@class (exact) uwu.Position
---@field x integer
---@field y integer

---@class (exact) uwu.MonitorRule
---@field enabled? boolean
---@field adaptive_sync? boolean
---@field mode? string e.g. "1920x1080@144"
---@field scale? number 0.5-4
---@field transform? 0|90|180|270
---@field position? uwu.Position

---@type table<string, uwu.MonitorRule?>
uwu.monitors = {}

---Run a command once, at compositor startup.
---@param cmd string
function uwu.autostart(cmd) end

---Run a command now. Not allowed at the top level.
---@param cmd string
function uwu.spawn(cmd) end

---Bind a key or mouse combo. Only allowed while the config loads.
---The first call removes all built-in binds.
---@param combo string e.g. "alt+shift+1", "super+mouse:left"
---@param fn fun()
function uwu.bind(combo, fn) end

---Quit the compositor.
function uwu.quit() end

---A snapshot of a window, it doesn't update after you get it.
---@class (exact) uwu.ClientInfo
---@field id integer
---@field app_id string
---@field title string
---@field workspace integer 1-based
---@field floating boolean
---@field fullscreen boolean
---@field focused boolean

---Window actions. Leave out `id` to act on the bind's window.
---None of these work at the top level.
---@class uwu.Client
uwu.client = {}

---@param id? integer
function uwu.client.close(id) end

---Focus a window, switching workspace if needed.
---@param id? integer
function uwu.client.focus(id) end

---Start a mouse move. Use from a mouse bind.
---@param id? integer
function uwu.client.drag(id) end

---Start a mouse resize. Use from a mouse bind.
---@param id? integer
function uwu.client.resize(id) end

---@param id? integer
---@param on? boolean leave out to toggle
function uwu.client.float(id, on) end

---@param id? integer
---@param on? boolean leave out to toggle
function uwu.client.fullscreen(id, on) end

function uwu.client.next() end

function uwu.client.prev() end

---@return uwu.ClientInfo? # nil if nothing is focused
function uwu.client.focused() end

---@return uwu.ClientInfo[]
function uwu.client.list() end
