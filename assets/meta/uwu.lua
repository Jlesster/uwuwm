---@meta

---@class uwu
uwu = {}

---"#rrggbb" or "#rrggbbaa"
---@alias uwu.Color string

---@alias uwu.LayoutName "dwindle"|"master-stack"

---@class (exact) uwu.Corners
---@field top_left? integer 0-100
---@field top_right? integer
---@field bottom_right? integer
---@field bottom_left? integer

---@class (exact) uwu.Window
---@overload fun(opts: table)
---@field border_width integer 0-100
---@field border_focused uwu.Color
---@field border_unfocused uwu.Color
---@field rounding integer|uwu.Corners
---@field client_decorations boolean let apps draw their own titlebars
uwu.window = {}

---@class (exact) uwu.Layout
---@overload fun(opts: table)
---@field default uwu.LayoutName
---@field gap integer gap between windows, 0-500
---@field outer_gap integer gap at screen edges, 0-500
---@field smart_gaps boolean
---@field connected boolean
uwu.layout = {}

--Swap the current workspace between dwindle and master-stack
---@return uwu.Callback
function uwu.layout.toggle() end

---@param id? integer
---@return uwu.Callback
function uwu.layout.toggle_split(id) end

---@param percent integer positive grows the window, negative shrinks
---@param id? integer
---@return uwu.Callback
function uwu.layout.ratio(percent, id) end

---@class (exact) uwu.Workspace
---@overload fun(opts: table)
---@field count integer 1-32
uwu.workspace = {}

---@param n integer 1-based
---@return uwu.Callback
function uwu.workspace.focus(n) end

---Move a window to a workspace or a scratchpad.
---@param target integer|string 1-based workspace number, or a scratchpad name
---@param id? integer leave out for the bind's window
---@return uwu.Callback
function uwu.workspace.move(target, id) end

---@return integer # 1-based
function uwu.workspace.current() end

---@alias uwu.Curve
---| "linear"
---| "in_quad"
---| "out_quad"
---| "in_out_quad"
---| "in_expo"
---| "out_expo"
---| "in_out_expo"

---Window animations. Call with a table, or set fields one at a time.
---@class (exact) uwu.Anim
---@overload fun(opts: table)
---@field enabled boolean default true
---@field duration integer milliseconds, 0-2000, default 250
---@field curve uwu.Curve default "out_expo"
uwu.anim = {}

---@class (exact) uwu.Input
---@overload fun(opts: table)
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
---@field allow_tearing? boolean for fullscreen apps that ask for it
--- @field max_render_time? integer milliseconds, 0-100; 0 renders immediately

---@type table<string, uwu.MonitorRule?>
uwu.monitors = {}

---Run once at compositor startup. A list runs each command separately.
---@param cmd string|string[]
function uwu.autostart(cmd) end

---Set an environment variable for programs started by the compositor.
---@param name string
---@param value string
function uwu.env(name, value) end

---Set the cursor theme and size. Size is 1 to 512, default 24
---@param theme string
---@param size? integer
function uwu.cursor(theme, size) end

---@alias uwu.WindowEvent "window_open"|"window_close"|"window_focus"

---@class (exact) uwu.WorkspaceEvent
---@field workspace integer 1-based
---@field previous integer
---@field monitor string

---@overload fun(event: uwu.WindowEvent, fn: fun(w?: uwu.ClientInfo))
---@overload fun(event: "workspace", fn: fun(e: uwu.WorkspaceEvent))
---@param event "startup"|"reload"
---@param fn fun()
function uwu.on(event, fn) end

---Run a command now. Not allowed at the top level.
---@param cmd string
---@return uwu.Callback
function uwu.spawn(cmd) end

---Returned at the top level, for passing to uwu.bind
---@alias uwu.Callback fun()

---@class uwu.BindOpts
---@field locked? boolean also works on the lock screen
---@field repeating? boolean repeats while held
---@field follow? boolean follow a window move to another workspace

---@class uwu.Command : uwu.BindOpts
---@field [integer] string several strings are piped together

---Bind a key or mouse combo. The first call removes all built-in binds.
---@param combo string e.g. "alt+;", "super+mouse:left"
---@param action fun()|uwu.Command
---@param opts? uwu.BindOpts only with a function
function uwu.bind(combo, action, opts) end

---@class uwu.GestureSpec
---@field fingers integer 2-5; swipes normally need 3 or more
---@field mods? string e.g. "super+shift"
---@field locked? boolean also works on the lock screen
---@field left? fun()|uwu.Command
---@field right? fun()|uwu.Command
---@field up? fun()|uwu.Command
---@field down? fun()|uwu.Command
---@field pinch_in? fun()|uwu.Command
---@field pinch_out? fun()|uwu.Command
---@field horizontal? "workspace" scroll workspaces with your fingers

---Bind touchpad gestures. A bound direction hides that gesture from apps.
---@param spec uwu.GestureSpec
function uwu.gesture(spec) end

---Quit the compositor.
---@return uwu.Callback
function uwu.quit() end

---A snapshot of a window, it doesn't update after you get it.
---@class (exact) uwu.ClientInfo
---@field id integer
---@field app_id string
---@field title string
---@field initial_app_id string app_id when the window is first mapped
---@field initial_title string title when the window is first mapped
---@field workspace integer 1-based
---@field floating boolean
---@field fullscreen boolean
---@field maximized boolean
---@field focused boolean
---@field scratchpad? string

---Window actions. Leave out `id` to act on the bind's window.
---None of these work at the top level.
---@class uwu.Client
uwu.client = {}

---@param id? integer
---@return uwu.Callback
function uwu.client.close(id) end

---Focus a window, switching workspace if needed.
---@param id? integer
---@return uwu.Callback
function uwu.client.focus(id) end

---Start a mouse move. Use from a mouse bind.
---@param id? integer
---@return uwu.Callback
function uwu.client.drag(id) end

---Start a mouse resize. Use from a mouse bind.
---@param id? integer
---@return uwu.Callback
function uwu.client.resize(id) end

---@param id? integer
---@param on? boolean leave out to toggle
---@return uwu.Callback
function uwu.client.float(id, on) end

---@param id? integer
---@param on? boolean leave out to toggle
---@return uwu.Callback
function uwu.client.fullscreen(id, on) end

---Fill the tiled area, keeping gaps, borders and bars.
---@param id? integer
---@param on? boolean leave out to toggle
---@return uwu.Callback
function uwu.client.maximize(id, on) end

---@return uwu.Callback
function uwu.client.next() end

---@return uwu.Callback
function uwu.client.prev() end

---@return uwu.ClientInfo? # nil if nothing is focused
function uwu.client.focused() end

---@return uwu.ClientInfo[]
function uwu.client.list() end

---Swap a tiled window with its neighbour
---@param dir "left"|"right"|"up"|"down"
---@param id? integer
---@return uwu.Callback
function uwu.client.move(dir, id) end

---@class (exact) uwu.Rule
---@field app_id? string regex
---@field title? string regex
---@field initial_app_id? string regex, app_id at first map
---@field initial_title? string regex, title at first map
---@field float? boolean
---@field sticky? boolean follows you across workspaces
---@field focusable? boolean
---@field size? { w: integer, h: integer }
---@field position? uwu.Position negative counts from the right/bottom
---@field keep_aspect? boolean lock aspect ratio for resize
---@field scratchpad? string scratchpad to keep client stored in
---@field lock? boolean lock client to the declared scratchpad

---Apply settings to windows as they open. Only while the config loads.
---@param rule uwu.Rule
function uwu.rule(rule) end

---@class uwu.ScratchpadOpts
---@field padding? integer px between the pad and the screen edges (default 48)
---@field spawn? string run when toggled while empty
---@field locked? boolean lock the scratchpad to the declared clients

uwu.scratchpad = {}

---@param name string
---@param opts? uwu.ScratchpadOpts
function uwu.scratchpad.define(name, opts) end

---@param name string
---@return uwu.Callback
function uwu.scratchpad.toggle(name) end

---@param id? integer
---@return uwu.Callback
function uwu.scratchpad.release(id) end
