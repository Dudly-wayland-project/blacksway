sway(5)

# NAME

sway - configuration file and commands

# DESCRIPTION

A sway configuration file is a list of sway commands that are executed by sway
on startup.  These commands usually consist of setting your preferences and
setting key bindings. An example config is likely present in /etc/sway/config
for you to check out.

Lines in the configuration file might be extended through multiple lines by
adding a '\\' character at the end of line. e.g.:

```
bindsym Shift+XF86AudioRaiseVolume exec \\
	pactl set-sink-volume @DEFAULT_SINK@ -1%
```

Commands can also be given as a block in the form *command { <subcommands...>
}*. Anything before the opening *{* will be prepended to the lines inside the
block. For example:

```
output eDP-1 {
	background ~/wallpaper.png fill
	resolution 1920x1080
}
```

is identical to

```
output eDP-1 background ~/wallpaper.png fill
output eDP-1 resolution 1920x1080
```

These commands can be executed in your config file, via *swaymsg*(1), or via
the bindsym command.

# COMMAND CONVENTIONS

Commands are split into several arguments using spaces. You can enclose
arguments with quotation marks (*"..."* or *'...'*) to add spaces to a single
argument. You may also run several commands in order by separating each with
*,* or *;*. Criteria is retained across commands separated by *,*, but will be
reset (and allow for new criteria, if desired) for commands separated by a *;*.

Throughout the documentation, *|* is used to distinguish between arguments for
which you may only select one. *[...]* is used for optional arguments, and
*<...>* for arguments where you are expected to supply some value.

# COMMANDS

This section only lists general commands. For input and output commands, refer
to *sway-input*(5) and *sway-output*(5).

## Config only commands
The following commands may only be used in the configuration file.

*bar* [<bar-id>] <bar-subcommands...>
	For details on bar subcommands, see *sway-bar*(5).

*default_orientation* horizontal|vertical|auto
	Sets the default container layout for tiled containers.

*include* <paths...>
	Include files from _paths_. _paths_ can include either a full path or a
	path relative to the parent config, and expands shell syntax (see
	*wordexp*(3) for details). The same include file can only be included once;
	subsequent attempts will be ignored.

*swaybg_command* <command>
	Executes custom background _command_. Default is _swaybg_. Refer to
	*sway-output*(5) for more information.

	It can be disabled by setting the command to a single dash:
	_swaybg\_command -_

*swaynag_command* <command>
	Executes custom command for _swaynag_. Default is _swaynag_. Additional
	arguments may be appended to the end. This should only be used to either
	direct sway to call swaynag from a custom path or to provide additional
	arguments. This should be placed at the top of the config for the best
	results.

	It can be disabled by setting the command to a single dash:
	_swaynag\_command -_

*workspace_layout* default|stacking|tabbed|master|dwindle|scrolling
	Specifies the initial layout mode for new workspaces. _default_, _stacking_
	and _tabbed_ use the classic container layouts. _master_, _dwindle_ and
	_scrolling_ select the corresponding workspace layout mode.

*xwayland* enable|disable|force
	Enables or disables Xwayland support, which allows X11 applications to be
	used. _enable_ will lazily load Xwayland so Xwayland will not be launched
	until the first client attempts to connect. In some cases, such as slower
	machines, it may be desirable to have Xwayland started immediately by
	using _force_ instead of _enable_.

## Runtime only commands
The following commands cannot be used directly in the configuration file.
They are expected to be used with *bindsym* or at runtime through *swaymsg*(1).

*border* none|normal|csd|pixel [<n>]
	Set border style for focused window. _normal_ includes a border of
	thickness _n_ and a title bar. _pixel_ is a border without title bar _n_
	pixels thick. The title bar always shows in stacking or tabbed layouts.
	_csd_ is short for client-side-decorations, which allows the client to draw
	its own decorations. Default is _normal_ with border thickness 2.

*border* toggle
	Cycles through the available border styles.

*exit*
	Exit sway and end your Wayland session.

*floating* enable|disable|toggle
	Make focused window floating, non-floating, or the opposite of what it is
	now. When returning a floating window to tiled mode in master, dwindle, or
	scrolling workspaces, its previous tiling slot and scrolling column extent
	are restored.

<criteria> *focus*
	Moves focus to the container that matches the specified criteria.

*focus* up|right|down|left
	Moves focus to the next container in the specified direction.

*focus* prev|next [sibling]
	Moves focus to the previous or next container in the current layout. By default,
	the last active child of the newly focused container will be focused. The _sibling_
	option indicates not to immediately focus a child of the container.

*focus* child
	Moves focus to the last-focused child of the focused container.

*focus* parent
	Moves focus to the parent of the focused container.

*focus* output up|right|down|left
	Moves focus to the next output in the specified direction.

*focus* output <name>
	Moves focus to the named output.

*focus* tiling
	Sets focus to the last focused tiling container.

*focus* floating
	Sets focus to the last focused floating container.

*focus* mode_toggle
	Moves focus between the floating and tiled layers.

*fullscreen* [enable|disable|toggle] [global]
	Makes focused window fullscreen, non-fullscreen, or the opposite of what it
	is now. If no argument is given, it does the same as _toggle_. If _global_
	is specified, the window will be fullscreen across all outputs.

*fx_shader* window|animation <name> <path>
	Registers a custom GLSL ES fragment shader for later use. _<name>_ must be a
	valid identifier (letters, digits and underscores, starting with a letter or
	underscore). _<path>_ supports _~/_ expansion; relative paths are resolved
	against the current config file when read from a config. Files are limited
	to 256 KiB. Missing files or compilation errors are logged and leave the
	shader in a failed state that falls back to normal rendering without
	preventing compositor startup. Shader source is read only during config
	loading or runtime commands; rendering never reads files.

	Custom shaders must not include _#version_, _precision_ or _main_. Window
	shaders use the entry point _vec4 window(vec2 uv)_; animation shaders use
	_vec4 animation(vec2 uv)_.

	The following helpers and built-in uniforms are provided for both kinds:

	- _vec4 blacksway_sample(vec2 uv)_ samples the captured window texture.
	- _vec2 blacksway_size_ is the logical window size in pixels.
	- _float blacksway_scale_ is the output scale factor.
	- _float blacksway_time_ is the compositor monotonic time in seconds.

	Animation shaders additionally receive:

	- _float blacksway_progress_: eased progress, which may overshoot.
	- _float blacksway_clamped_progress_: eased progress clamped to 0 through 1.
	- _float blacksway_linear_progress_: raw timeline progress before easing.
	- _float blacksway_direction_: _1_ for opening, _-1_ for closing.
	- _vec4 blacksway_random_seed_: four stable random values per transition.

	The shader output is pre-multiplied RGBA and is blended over the background.
	Select an animation shader with *window_animation open|close shader <name>*.
	Example shaders are provided in _assets/shaders/animation_reveal.frag_ and
	_assets/shaders/animation_squash.frag_.

*fx_uniform* <shader> <name> float|vec2|vec3|vec4|int|bool <values...>
	Sets a custom uniform for the named shader. Float types take 1, 2, 3 or 4
	numeric values; _int_ takes one signed integer; _bool_ takes
	_true|false|yes|no|on|off|1|0_. Uniform names use the same identifier rules
	as shader names and may not start with _blacksway__. At most 32 uniforms are
	stored per shader. Uniforms that are not active in the compiled shader or
	whose declared GLSL type does not match are logged once and ignored. Updating
	a uniform re-damages windows using that shader.

*gaps* inner|outer|horizontal|vertical|top|right|bottom|left all|current
set|plus|minus|toggle <amount>
	Changes the _inner_ or _outer_ gaps for either _all_ workspaces or the
	_current_ workspace. _outer_ gaps can be altered per side with _top_,
	_right_, _bottom_, and _left_ or per direction with _horizontal_ and
	_vertical_.

*inhibit_idle* focus|fullscreen|open|none|visible
	Set/unset an idle inhibitor for the window. _focus_ will inhibit idle when
	the window is focused by any seat. _fullscreen_ will inhibit idle when the
	view is fullscreen (or a descendant of a fullscreen container) and is
	visible. _open_ will inhibit idle until the window is closed (or the
	inhibitor is unset/changed). _visible_ will inhibit idle when the window is
	visible on any output. _none_ will remove any existing idle inhibitor for
	the window.

	This can also be used with criteria to set an idle inhibitor for any
	existing window or with _for_window_ to set idle inhibitors for future windows.

*layout* default|splith|splitv|stacking|tabbed
	Sets the layout mode of the focused container.

	When using the _stacking_ layout, only the focused window in the container is
	displayed, with the opened windows' list on the top of the container.

	The _tabbed_ layout is similar to _stacking_, but the windows’ list is vertically
	split.

*layout* classic|master|dwindle|scrolling
	Sets the layout mode of the current workspace. _classic_ restores the saved
	classic workspace layout. _dwindle_ splits new windows along the focused
	tile's longer edge. _master_ keeps master tiles in the first area and the
	remaining tiles in the stack. _scrolling_ arranges top-level columns in a
	horizontal strip (or lanes in a vertical strip with *scrolling_axis
	vertical*); each column has an extent and may contain stacked windows or a
	tab group. Classic split, tabbed and stacked containers remain available
	inside the workspace.

*layout* toggle [split|all]
	Cycles the layout mode of the focused container though a preset list of
	layouts. If no argument is given, then it cycles through stacking, tabbed
	and the last split layout. If _split_ is given, then it cycles through
	splith and splitv. If _all_ is given, then it cycles through every layout.

*layout* toggle [split|tabbed|stacking|splitv|splith] [split|tabbed|stacking|splitv|splith]...
	Cycles the layout mode of the focused container through a list of layouts.

*layout* toggle classic|master|dwindle|scrolling [classic|master|dwindle|scrolling]...
	Cycles the current workspace layout mode through the listed modes. If the
	current mode is not in the list, the first listed mode is selected.

*master_count* <n>|increase|decrease
	Sets the number of master tiles in the current master workspace, or moves
	the master/stack boundary one tile with _increase_ or _decrease_. The first
	tiles in workspace order form the master area. Values are clamped to the
	number of tiles in the layout; the configured maximum is 1024.

*master_fraction* <0.1..0.9>
	Sets the fraction of the workspace width used by the master area.

*master_new_becomes_master* yes|no
	When enabled, a new window becomes the first master tile instead of joining
	the stack.

*master_new_on_top* yes|no
	When enabled, a new stack window is inserted at the top of the stack;
	otherwise it is appended at the bottom. Default is _yes_.

*master_position* left|right|center
	Places the master area on the left, right, or between two balanced stack
	columns. Default is _left_.

*layout_scroll* left|right|up|down [<px>]
	Scrolls the current scrolling workspace strip toward the start or end by
	_<px>_ logical pixels, or by *scrolling_scroll_step* when omitted.

*layout_scroll* column_center
	Centers the focused scrolling column or lane in the workspace viewport.

*scrolling_axis* horizontal|vertical
	Selects the scrolling strip orientation. _horizontal_ (default) arranges
	columns left to right with vertical stacking inside each column. _vertical_
	arranges lanes top to bottom with horizontal stacking inside each lane.

*scrolling_column_layout* stacked|tabbed|toggle
	Changes a multi-window scrolling column or lane between stacked rows and a
	tab group. The focused window must belong to a column with at least two
	windows.

*scrolling_tab* next|prev
	Focuses the next or previous tab in the focused tabbed scrolling column.

*scrolling_scroll_step* <1..1000>
	Sets the default number of logical pixels moved by *layout_scroll*. Default
	is _60_.

*scrolling_title_bar_pan* yes|no
	When enabled, dragging a tiled window title bar mostly along the scrolling
	axis pans the scrolling strip instead of moving the window. The direction is
	decided once when the pointer passes *tiling_drag_threshold*. Default is _no_.

*maximize* [enable|disable|toggle]
	Maximizes, unmaximizes, or toggles maximize on the focused window. If no
	argument is given, it does the same as _toggle_. Fullscreen takes priority:
	the command does nothing while the window is fullscreen, and maximize state
	is preserved across entering and leaving fullscreen.

	Floating windows fill the workspace tiling area, respecting gaps, borders and
	client size constraints, and restore their previous geometry when
	unmaximized. In the _classic_, _dwindle_ and _master_ layouts, the focused
	tile covers the workspace tiling area while the other tiles are hidden but
	kept intact; focusing another tiled window restores them. In the _scrolling_
	layout, the focused window's column becomes full-width and its previous
	extent is restored when unmaximized.

*max_render_time* off|<msec>
	Controls when the relevant application is told to render this window, as a
	positive number of milliseconds before the next time sway composites the
	output. A smaller number leads to fresher rendered frames being composited
	by sway and lower perceived input latency, but if set too low, the
	application may not finish rendering before sway composites the output,
	leading to delayed frames.

	When set to off, the relevant application is told to render this window
	immediately after display refresh. How much time is left for rendering
	before sway composites the output at that point depends on the output
	*max_render_time* setting.

	To set this up for optimal latency:
	. Set up *output max_render_time* (see *sway-output*(5)).
	. Put the target application in _full-screen_ and have it continuously
	  render something.
	. Start by setting *max_render_time 1*. If the application drops
	  frames, increment by *1*.

	This setting only has an effect if a per-output *max_render_time* is in
	effect on the output the window is currently on. See *sway-output*(5) for
	further details.

*allow_tearing* yes|no
	Allows or disallows screen tearing as a result of immediate page flips
	for a fullscreen application.

	When this option is not set, the tearing hints provided by the application
	determine whether tearing is allowed. When _yes_ is specified,
	the application allows tearing regardless of the tearing hints.
	When _no_ is specified, tearing will never be allowed on the application,
	regardless of the tearing hints.

	This setting only has an effect if tearing is allowed on the output through
	the per-output *allow_tearing* setting. See *sway-output*(5) for further
	details.

*move* left|right|up|down [<px> px]
	Moves the focused container in the direction specified. The optional _px_
	argument specifies how many pixels to move the container. If unspecified,
	the default is 10 pixels. Pixels are ignored when moving tiled containers.

*move* [absolute] position <pos_x> [px|ppt] <pos_y> [px|ppt]
	Moves the focused container to the specified position in the workspace.
	The position can be specified in pixels or percentage points, omitting
	the unit defaults to pixels. If _absolute_ is used, the position is
	relative to all outputs. _absolute_ can not be used with percentage points.

*move* [absolute] position center
	Moves the focused container to be centered on the workspace. If _absolute_
	is used, it is moved to the center of all outputs.

*move* position cursor|mouse|pointer
	Moves the focused container to be centered on the cursor.

*move* [container|window] [to] mark <mark>
	Moves the focused container to the specified mark.

*move* [--no-auto-back-and-forth] [container|window] [to] workspace [number] <name>
	Moves the focused container to the specified workspace. The string _number_
	is optional and is used to match a workspace with the same number, even if
	it has a different name.

*move* [container|window] [to] workspace prev|next|current
	Moves the focused container to the previous, next or current workspace on
	this output, or if no workspaces remain, the previous or next output.

*move* [container|window] [to] workspace prev_on_output|next_on_output
	Moves the focused container to the previous or next workspace on this
	output, wrapping around if already at the first or last workspace.

*move* [container|window] [to] workspace back_and_forth
	Moves the focused container to previously focused workspace.

*move* [container|window] [to] output <name-or-id>|current
	Moves the focused container to the specified output.

*move* [container|window] [to] output up|right|down|left
	Moves the focused container to next output in the specified
	direction.

*move* [container|window] [to] scratchpad
	Moves the focused container to the scratchpad.

*move* workspace [to] output <name-or-id>|current
	Moves the focused workspace to the specified output.

*move* workspace to [output] <name-or-id>|current
	Moves the focused workspace to the specified output.

*move* workspace [to] output up|right|down|left
	Moves the focused workspace to next output in the specified direction.

*move* workspace to [output] up|right|down|left
	Moves the focused workspace to next output in the specified direction.

*nop* <comment>
	A no operation command that can be used to override default behaviour. The
	optional comment argument is ignored, but logged for debugging purposes.

*reload*
	Reloads the sway config file and applies any changes. The config file is
	located at path specified by the command line arguments when started,
	otherwise according to the priority stated in *sway*(1). The active config
	file and its loaded includes are also watched and reloaded automatically
	when they change.

*rename* workspace [<old_name>] to <new_name>
	Rename either <old_name> or the focused workspace to the <new_name>

*resize* shrink|grow up|right|down|left|width|height [<amount> [px|ppt]]
	Resizes the currently focused container by _amount_, specified in pixels or
	percentage points. If the units are omitted, floating containers are resized
	in px and tiled containers by ppt. _amount_ will default to 10 if omitted.
	For tiling containers, space is taken/given from the container in the
	specified direction. If _width_ or _height_ is specified, space will be
	taken/given from all other containers.

*resize* set height <height> [px|ppt]
	Sets the height of the container to _height_, specified in pixels or
	percentage points. If the units are omitted, floating containers are
	resized in px and tiled containers by ppt. If _height_ is 0, the container
	will not be resized. For tiling containers, space is taken/given from all
	other containers.

*resize* set [width] <width> [px|ppt]
	Sets the width of the container to _width_, specified in pixels or
	percentage points. If the units are omitted, floating containers are
	resized in px and tiled containers by ppt. If _width_ is 0, the container
	will not be resized. For tiling containers, space is taken/given from all
	other containers.

*resize* set [width] <width> [px|ppt] [height] <height> [px|ppt]
	Sets the width and height of the container to _width_ and _height_,
	specified in pixels or percentage points. If the units are omitted,
	floating containers are resized in px and tiled containers by ppt. If
	_width_ or _height_ is 0, the container will not be resized on that axis.
	For tiling containers, space is taken/given from all other containers.

*scratchpad* show
	Shows a window from the scratchpad. Repeatedly using this command will
	cycle through the windows in the scratchpad.

*shortcuts_inhibitor* enable|disable
	Enables or disables the ability of clients to inhibit keyboard
	shortcuts for a window. This is primarily useful for virtualization and
	remote desktop software. It affects either the currently focused window
	or a set of windows selected by criteria. Subcommand _disable_
	additionally deactivates any active inhibitors for the given window(s).
	Criteria are particularly useful with the *for_window* command to
	configure a class of windows differently from the per-seat defaults
	established by the *seat* subcommand of the same name. See
	*sway-input*(5) for more ways to affect inhibitors.

*split* vertical|v|horizontal|h|none|n|toggle|t
	Splits the current container, vertically or horizontally. When _none_ is
	specified, the effect of a previous split is undone if the current
	container is the only child of a split parent. When _toggle_ is
	specified, the current container is split opposite to the parent
	container's layout.

*splith*
	Equivalent to *split horizontal*

*splitv*
	Equivalent to *split vertical*

*splitt*
	Equivalent to *split toggle*

*sticky* enable|disable|toggle
	"Sticks" a floating window to the current output so that it shows up on all
	workspaces.

*swap* container with id|con_id|mark <arg>
	Swaps the position, geometry, and fullscreen status of two containers. The
	first container can be selected either by criteria or focus. The second
	container can be selected by _id_, _con_id_, or _mark_. _id_ can only be
	used with xwayland windows. If the first container has focus, it will retain
	focus unless it is moved to a different workspace or the second container
	becomes fullscreen on the same workspace as the first container. In either
	of those cases, the second container will gain focus.

*title_format* <format>
	Sets the format of window titles. The following placeholders may be used:

	*%title*
		The title supplied by the window

	*%app_id*
		The wayland app ID (applicable to wayland windows only)

	*%class*
		The X11 classname (applicable to xwayland windows only)

	*%instance*
		The X11 instance (applicable to xwayland windows only)

	*%shell*
		The protocol the window is using (typically xwayland or xdg_shell)

	*%sandbox_engine*
		The associated sandbox engine

	*%sandbox_app_id*
		The app ID provided by the associated sandbox engine

	*%sandbox_instance_id*
		The instance ID provided by the associated sandbox engine

	This command is typically used with *for_window* criteria. For example:

		for_window [title="."] title_format "<b>%title</b> (%app_id)"

	Note that markup requires pango to be enabled via the *font* command.

	The default format is "%title".

## Config or runtime commands
The following commands may be used either in the configuration file or at
runtime.

*animations* enable|disable|toggle
	Master switch for window animations. Default is _enable_. Existing running
	animations finish, but new openings and closings are immediate when disabled.

*assign* <criteria> [→] [workspace] [number] <workspace>
	Assigns windows matching _criteria_ (see *CRITERIA* for details) to
	_workspace_. The → (U+2192) is optional and cosmetic. This command is
	equivalent to:

		for_window <criteria> move container to workspace <workspace>

*assign* <criteria> [→] output left|right|up|down|<name>
	Assigns windows matching _criteria_ (see *CRITERIA* for details) to the
	specified output. The → (U+2192) is optional and cosmetic. This command is
	equivalent to:

		for_window <criteria> move container to output <output>

*bindsym* [--whole-window] [--border] [--exclude-titlebar] [--release] [--locked] \
[--to-code] [--input-device=<device>] [--no-warn] [--no-repeat] [--inhibited] \
[Group<1-4>+]<key combo> <command>
	Binds _key combo_ to execute the sway command _command_ when pressed. You
	may use XKB key names here (*wev*(1) is a good tool for discovering these).
	With the flag _--release_, the command is executed when the key combo is
	released. If _input-device_ is given, the binding will only be executed for
	that input device and will be executed instead of any binding that is
	generic to all devices. If a group number is given, then the binding will
	only be available for that group. By default, if you overwrite a binding,
	swaynag will give you a warning. To silence this, use the _--no-warn_ flag.

	For specifying modifier keys, you can use the XKB modifier names _Shift_,
	_Lock_ (for Caps Lock), _Control_, _Mod1_ (for Alt), _Mod2_ (for Num Lock),
	_Mod3_ (for XKB modifier Mod3), _Mod4_ (for the Logo key), and _Mod5_ (for
	AltGr). In addition, you can use the aliases  _Ctrl_ (for Control), _Alt_
	(for Alt), and _Super_ (for the Logo key).

	Unless the flag _--locked_ is set, the command will not be run when a
	screen locking program is active. If there is a matching binding with
	and without _--locked_, the one with will be preferred when locked and the
	one without will be preferred when unlocked. If there are matching bindings
	and one has both _--input-device_ and _--locked_ and the other has neither,
	the former will be preferred even when unlocked.

	Unless the flag _--inhibited_ is set, the command will not be run when
	a keyboard shortcuts inhibitor is active for the currently focused
	window. Such inhibitors are usually requested by remote desktop and
	virtualization software to enable the user to send keyboard shortcuts
	to the remote or virtual session. The _--inhibited_ flag allows one to
	define bindings which will be exempt from pass-through to such
	software. The same preference logic as for _--locked_ applies.

	Unless the flag _--no-repeat_ is set, the command will be run
	repeatedly when the key is held, according to the repeat
	settings specified in the input configuration.

	Bindings to keysyms are layout-dependent. This can be changed with the
	_--to-code_ flag. In this case, the keysyms will be translated into the
	corresponding keycodes in the first configured layout.

	Mouse bindings operate on the container under the cursor instead of the
	container that has focus. Mouse buttons can either be specified in the form
	_button[1-9]_ or by using the name of the event code (ex _BTN\_LEFT_ or
	_BTN\_RIGHT_). For the former option, the buttons will be mapped to their
	values in X11 (1=left, 2=middle, 3=right, 4=scroll up, 5=scroll down,
	6=scroll left, 7=scroll right, 8=back, 9=forward). For the latter option,
	you can find the event names using _libinput debug-events_.

	The priority for matching bindings is as follows: input device, group,
	and locked state.

	_--whole-window_, _--border_, and _--exclude-titlebar_ are mouse-only options
	which affect the region in which the mouse bindings can be triggered.  By
	default, mouse bindings are only triggered when over the title bar. With the
	_--border_ option, the border of the window will be included in this region.
	With the _--whole-window_ option, the cursor can be anywhere over a window
	including the title, border, and content. _--exclude-titlebar_ can be used in
	conjunction with any other option to specify that the titlebar should be
	excluded from the region of consideration.

	If _--whole-window_ is given, the command can be triggered when the cursor
	is over an empty workspace. Using a mouse binding over a layer surface's
	exclusive region is not currently possible.

	Example:
```
		# Execute firefox when alt, shift, and f are pressed together
		bindsym Mod1+Shift+f exec firefox
```

	*bindcode* [--whole-window] [--border] [--exclude-titlebar] [--release] \
[--locked] [--input-device=<device>] [--no-warn] [--no-repeat] [--inhibited] \
[Group<1-4>+]<code> <command>
	is also available for binding with key/button codes instead of key/button names.

*bindswitch* [--locked] [--no-warn] [--reload] <switch>:<state> <command>
	Binds <switch> to execute the sway command _command_ on state changes.
	Supported switches are _lid_ (laptop lid), _tablet_ (tablet mode) and
	_keypad_slide_ (whether the device keypad is exposed or not) switches. Valid
	values for _state_ are _on_, _off_ and _toggle_. These switches are on when
	the device lid is shut, when tablet mode is active and when the keypad is
	exposed respectively. _toggle_ is also supported to run a command both when
	the switch is toggled on or off.

	Unless the flag _--locked_ is set, the command will not be run when a
	screen locking program is active. If there is a matching binding with
	and without _--locked_, the one with will be preferred when locked and the
	one without will be preferred when unlocked.

	If the _--reload_ flag is given, the binding will also be executed when
	the config is reloaded. _toggle_ bindings will not be executed on reload.
	The _--locked_ flag will operate as normal so if the config is reloaded
	while locked and _--locked_ is not given, the binding will not be executed.

	By default, if you overwrite a binding, swaynag will give you a warning. To
	silence this, use the _--no-warn_ flag.

	Example:
```
		# Show the virtual keyboard when tablet mode is entered.
		bindswitch tablet:on busctl call --user sm.puri.OSK0 /sm/puri/OSK0 sm.puri.OSK0 SetVisible b true

		# Log a message when the laptop lid is opened or closed.
		bindswitch lid:toggle exec echo "Lid moved"
```

*bindgesture* [--exact] [--input-device=<device>] [--no-warn] \
<gesture>[:<fingers>][:directions] <command>
	Binds _gesture_ to execute the sway command _command_ when detected.
	Currently supports the _hold_, _pinch_ or _swipe_ gesture. Optionally
	can be limited to bind to a certain number of _fingers_ or, for a
	_pinch_ or _swipe_ gesture, to certain _directions_.

[[ *type*
:[ *fingers*
:< *direction*
|  hold
:- 1 - 5
:  none
|  swipe
:  3 - 5
:  up, down, left, right
|  pinch
:  2 - 5
:  all above + inward, outward, clockwise, counterclockwise

	The _fingers_ can be limited to any sensible number or left empty to accept
	any finger counts.
	Valid directions are _up_, _down_, _left_ and _right_, as well as _inward_,
	_outward_, _clockwise_, _counterclockwise_ for the _pinch_ gesture.
	Multiple directions can be combined by a plus.

	If a _input-device_ is given, the binding will only be executed for
	that input device and will be executed instead of any binding that is
	generic to all devices. By default, if you overwrite a binding,
	swaynag will give you a warning. To silence this, use the _--no-warn_ flag.

	The _--exact_ flag can be used to ensure a binding only matches when exactly
	all specified directions are matched and nothing more. If there is matching
	binding with _--exact_, it will be preferred.

	The priority for matching bindings is as follows: input device, then
	exact matches followed by matches with the highest number of matching
	directions.

	Gestures executed while the pointer is above a bar are not handled by sway.
	See the respective documentation, e.g. *bindgesture* in *sway-bar*(5).

	Example:
```
		# Allow switching between workspaces with left and right swipes
		bindgesture swipe:right workspace prev
		bindgesture swipe:left workspace next

		# Allow container movements by pinching them
		bindgesture pinch:inward+up move up
		bindgesture pinch:inward+down move down
		bindgesture pinch:inward+left move left
		bindgesture pinch:inward+right move right

```

*client.background* <color>
	This command is ignored and is only present for i3 compatibility.

*client.<class>* <border> <background> <text> [<indicator> [<child_border>]]
	Configures the color of window borders and title bars. The first three
	colors are required. When omitted _indicator_ will use a sane default and
	_child_border_ will use the color set for _background_. Colors may be
	specified in hex, either as _#RRGGBB_ or _#RRGGBBAA_.

	The available classes are:

	*client.focused*
		The window that has focus.

	*client.focused_inactive*
		The most recently focused window within a container which is not focused.

	*client.focused_tab_title*
		A window that has focused descendant container.
		Tab or stack container title that is the parent of the focused container
		but is not directly focused. Defaults to focused_inactive if not
		specified and does not use the indicator and child_border colors.

	*client.placeholder*
		Ignored (present for i3 compatibility).

	*client.unfocused*
		A window that does not have focus.

	*client.urgent*
		A window with an urgency hint. *Note*: Native Wayland windows do not
		support urgency. Urgency only works for Xwayland windows.

	The meaning of each color is:

	_border_
		The border around the title bar.

	_background_
		The background of the title bar.

	_text_
		The text color of the title bar.

	_indicator_
		The color used to indicate where a new window will open. In a tiled
		container, this would paint the right border of the current window if a
		new window would be opened to the right.

	_child_border_
		The border around the window itself.

The default colors are:

[- *class*
:[ _border_
:[ _background_
:[ _text_
:[ _indicator_
:[ _child_border_
|[ *background*
:  n/a
:  #ffffff
:  n/a
:  n/a
:  n/a
|  *focused*
:  #4c7899
:  #285577
:  #ffffff
:  #2e9ef4
:  #285577
|  *focused_inactive*
:  #333333
:  #5f676a
:  #ffffff
:  #484e50
:  #5f676a
|  *focused_tab_title*
:  #333333
:  #5f676a
:  #ffffff
:  n/a
:  n/a
|  *unfocused*
:  #333333
:  #222222
:  #888888
:  #292d2e
:  #222222
|  *urgent*
:  #2f343a
:  #900000
:  #ffffff
:  #900000
:  #900000
|  *placeholder*
:  #000000
:  #0c0c0c
:  #ffffff
:  #000000
:  #0c0c0c


*blur* enable|disable|toggle
	Enables or disables background blur behind a window's content. Default is
	_enable_. When used globally it updates all containers; with *for_window*
	criteria it overrides individual windows. This requires the compositor's
	FX renderer.

*blur_brightness* <value>
	Adjusts the brightness of the blur between _0_ and _2_. Default is _0.9_.

*blur_contrast* <value>
	Adjusts the contrast of the blur between _0_ and _2_. Default is _0.9_.

*blur_noise* <value>
	Adjusts the amount of noise applied to the blur between _0_ and _1_.
	Default is _0.02_.

*blur_passes* <value>
	Adjusts the number of blur passes between _0_ (disabled) and _10_.
	Default is _2_.

*blur_radius* <value>
	Adjusts the blur radius between _0_ (disabled) and _10_. Default is _4_.
	Lower values use less GPU time; reduce blur_passes or blur_radius to tune
	performance.

*blur_saturation* <value>
	Adjusts the saturation of the blur between _0_ and _2_. Default is _1.1_.

*blur_xray* enable|disable|toggle
	When enabled, blur only samples the layers below the window (the wallpaper
	and background layers) instead of everything behind the window. Default is
	_disable_. Enabling this can improve performance at the cost of not blurring
	windows behind floating windows.

*corner_radius* <px>
	Sets the corner radius for window borders and content. Default is _10_.
	Can also be used with *for_window* criteria to override individual windows.
	The value is clamped when rendered so it never exceeds the window size.

*default_border* normal|none|pixel [<n>]
	Set default border style for new tiled windows. Config reload won't affect
	existing windows, only newly created ones after the reload.

*default_floating_border* normal|none|pixel [<n>]
	Set default border style for new floating windows. This only applies to
	windows that are spawned in floating mode, not windows that become floating
	afterwards.

*dwindle_new_toward_cursor* yes|no
	When enabled, a new window in the dwindle layout takes the half of the
	focused tile nearest the cursor. Default is _no_, which places the new
	window in the right or bottom half.

*dwindle_preserve_split* yes|no
	When enabled, dwindle split directions stay fixed. When disabled, split
	directions may adapt to the tile's aspect ratio as geometry changes. Split
	directions chosen manually with *layout* or *split* are always preserved.
	Default is _no_.

*exec* <shell command>
	Executes _shell command_ with sh.

*exec_always* <shell command>
	Like *exec*, but the shell command will be executed _again_ after *reload*.

*floating_maximum_size* <width> x <height>
	Specifies the maximum size of floating windows. -1 x -1 removes the upper
	limit. The default is 0 x 0, which will use the width and height of the
	entire output layout as the maximums

*floating_minimum_size* <width> x <height>
	Specifies the minimum size of floating windows. The default is 75 x 50.

*floating_modifier* <modifier> [normal|inverse]
	When the _modifier_ key is held down, you may hold left click to move
	windows, and right click to resize them. Setting _modifier_ to _none_
	disables this feature. If _inverse_ is specified, left click is used for
	resizing and right click for moving.

*focus_follows_mouse* yes|no|always
	If set to _yes_, moving your mouse over a window will focus that window. If
	set to _always_, the window under the cursor will always be focused, even
	after switching between workspaces.

*focus_on_window_activation* smart|urgent|focus|none
	This option determines what to do when a client requests window activation.
	If set to _urgent_, the urgent state will be set for that window. If set to
	_focus_, the window will become focused. If set to _smart_, the window will
	become focused only if it is already visible, otherwise the urgent state
	will be set. Default is _urgent_.

*focus_wrapping* yes|no|force|workspace
	This option determines what to do when attempting to focus over the edge
	of a container. If set to _no_, the focused container will retain focus,
	if there are no other containers in the direction. If set to _yes_, focus
	will be wrapped to the opposite edge of the container, if there are no
	other containers in the direction. If set to _force_, focus will be wrapped
	to the opposite edge of the container, even if there are other containers
	in the direction. If set to _workspace_, focus will wrap like in the _yes_
	case and additionally wrap when moving outside of workspaces boundaries.
	Default is _yes_. In scrolling workspaces, directional focus moving along the
	strip stops at the ends instead of wrapping, unless this is set to _force_.

*font* [pango:]<font>
	Sets font to use for the title bars. To enable support for pango markup,
	preface the font name with _pango:_. For example, _monospace 10_ is the
	default font. To enable support for pango markup, _pango:monospace 10_
	should be used instead. Regardless of whether pango markup is enabled,
	_font_ should be specified as a pango font description. For more
	information on pango font descriptions, see
	https://docs.gtk.org/Pango/type_func.FontDescription.from_string.html#description

*force_display_urgency_hint* <timeout> [ms]
	If an application on another workspace sets an urgency hint, switching to this
	workspace may lead to immediate focus of the application, which also means the
	window decoration color would be immediately reset to *client.focused*. This
	may make it unnecessarily hard to tell which window originally raised the
	event. This option allows one to set a _timeout_ in ms to delay the urgency hint reset.

*titlebar_border_thickness* <thickness>
	Thickness of the titlebar border in pixels

*titlebar_padding* <horizontal> [<vertical>]
	Padding of the text in the titlebar. _horizontal_ value affects horizontal
	padding of the text while _vertical_ value affects vertical padding (space
	above and below text). Padding includes titlebar borders so their value
	should be greater than titlebar_border_thickness. If _vertical_ value is
	not specified it is set to the _horizontal_ value.

*for_window* <criteria> <command>
	Whenever a window that matches _criteria_ appears, run list of commands.
	See *CRITERIA* for more details.

*gaps* inner|outer|horizontal|vertical|top|right|bottom|left <amount>
	Sets default _amount_ pixels of _inner_ or _outer_ gap, where the inner
	affects spacing around each window and outer affects the spacing around each
	workspace. Outer gaps are in addition to inner gaps. To reduce or remove
	outer gaps, outer gaps can be set to a negative value. _outer_ gaps can
	also be specified per side with _top_, _right_, _bottom_, and _left_ or
	per direction with _horizontal_ and _vertical_.

	This affects new workspaces only, and is used when the workspace doesn't
	have its own gaps settings (see: workspace <ws> gaps ...).

*hide_edge_borders* [--i3] none|vertical|horizontal|both|smart|smart_no_gaps
	Hides window borders adjacent to the screen edges. Default is _none_. The
	_--i3_ option enables i3-compatible behavior to hide the title bar on
	tabbed and stacked containers with one child. The _smart_|_smart_no_gaps_
	options are equivalent to setting _smart_borders_ smart|no_gaps and
	_hide_edge_borders_ none.

*input* <input_device> <input-subcommands...>
	For details on input subcommands, see *sway-input*(5).

	\* may be used in lieu of a specific device name to configure all input
	devices. A list of input device names may be obtained via *swaymsg -t
	get_inputs*.

*layer_effects* <layer-namespace> <effects>
	Applies visual effects to layer-shell surfaces matching _layer-namespace_.
	At least one effect must be provided. The namespace can be obtained from
	*swaymsg -t get_outputs*. _layer-namespace_ accepts shell-style wildcards
	such as * and ?. Multiple matching rules are applied in configuration
	order; a later rule only overrides the effects it specifies. When a client
	provides a blur region through the background-effect protocol, the blur is
	clipped to that region. Surfaces in the _background_ layer cannot use these
	effects.

	Effects:
	- *blur* <enable|disable>
	- *blur_xray* <enable|disable>
	- *blur_ignore_transparent* <enable|disable>
	- *shadows* <enable|disable>
	- *corner_radius* <integer>
	- *reset* Resets all previously applied effects.

	Example:

		layer_effects "waybar" {
			blur enable;
			shadows enable;
			corner_radius 6;
		}

	A single effect can also be applied at runtime:

		swaymsg layer_effects "waybar" "blur enable"

*seat* <seat> <seat-subcommands...>
	For details on seat subcommands, see *sway-input*(5).

*kill*
	Kills (closes) the currently focused container and all of its children.

*shadow_blur_radius* <px>
	Sets the blur radius of window shadows. Default is _20_.

*shadow_color* <#RRGGBBAA>
	Sets the shadow color for focused and urgent windows. Default is
	_#00000080_. If the inactive color was still equal to the previous active
	color, it is updated too.

*shadow_inactive_color* <#RRGGBBAA>
	Sets the shadow color for unfocused windows. Default is _#00000040_.

*shadow_offset* <x> <y>
	Sets the shadow offset in pixels. Default is _0 4_.

*shadows* enable|disable|toggle
	Enables or disables window shadows. Default is _enable_. Shadows are drawn
	for floating windows and for tiled windows when workspace gaps are present.
	Can also be used with *for_window* criteria to override individual windows.

*shadows_on_csd* enable|disable|toggle
	Enables or disables shadows on client-side decorated windows. Default is
	_enable_.

*smart_borders* on|no_gaps|off
	If smart_borders are _on_, borders will only be enabled if the workspace
	has more than one visible child. If smart_borders is set to _no_gaps_,
	borders will only be enabled if the workspace has more than one visible
	child and gaps equal to zero.

*smart_corner_radius* enable|disable|toggle
	When enabled (default), tiled windows without outer gaps only receive outer
	corner rounding when they are the only window in the workspace. Floating
	windows always receive their configured corner radius.

*smart_gaps* on|off|toggle|inverse_outer
	If smart_gaps are _on_ gaps will only be enabled if a workspace has more
	than one child. If smart_gaps are _inverse_outer_ outer gaps will only
	be enabled if a workspace has exactly one child.

*mark* --add|--replace [--toggle] <identifier>
	Marks are arbitrary labels that can be used to identify certain windows and
	then jump to them at a later time. Each _identifier_ can only be set on a
	single window at a time since they act as a unique identifier. By default,
	*mark* sets _identifier_ as the only mark on a window. _--add_ will instead
	add _identifier_ to the list of current marks for that window. If _--toggle_
	is specified mark will remove _identifier_ if it is already marked.

*mode* <mode>
	Switches to the specified mode. The default mode is _default_.

*mode* [--pango_markup] <mode> <mode-subcommands...>
	The only valid _mode-subcommands..._ are *bindsym*, *bindcode*,
	*bindswitch*, and *set*. If _--pango_markup_ is given, then _mode_ will be
	interpreted as pango markup.

*mouse_warping* output|container|none
	If _output_ is specified, the mouse will be moved to new outputs as you
	move focus between them. If _container_ is specified, the mouse will be
	moved to the middle of the container on switch. Default is _output_.

*no_focus* <criteria>
	Prevents windows matching <criteria> from being focused automatically when
	they're created. This has no effect on the first window in a workspace.

*nvidia_sync_workaround* yes|no
	When enabled (default) sway waits for GPU rendering to finish before
presenting frames on NVIDIA outputs that do not use explicit synchronization,
and waits for implicit DMA-BUF writes from clients before applying their
commits. This can reduce flicker caused by unreliable implicit synchronization.
Waiting can cause stuttering or frame drops when rendering takes longer than a
refresh interval; set to _no_ if those symptoms occur. Applies on reload.

*output* <output_name> <output-subcommands...>
	For details on output subcommands, see *sway-output*(5).

	\* may be used in lieu of a specific output name to configure all outputs.
	A list of output names may be obtained via *swaymsg -t get_outputs*.

*popup_during_fullscreen* smart|ignore|leave_fullscreen
	Determines what to do when a fullscreen window opens a dialog.
	If _smart_ (the default), the dialog will be displayed. If _ignore_, the
	dialog will not be rendered. If _leave_fullscreen_, the window will exit
	fullscreen mode and the dialog will be rendered.

*primary_selection* enabled|disabled
	Enable or disable the primary selection clipboard. May only be configured
	at launch. Default is _enabled_.

*set* $<name> <value>
	Sets variable $_name_ to _value_. You can use the new variable in the
	arguments of future commands. When the variable is used, it can be escaped
	with an additional $ (ie $$_name_) to have the replacement happen at run
	time instead of when reading the config. However, it does not always make
	sense for the variable to be replaced at run time since some arguments do
	need to be known at config time.

*show_marks* yes|no
	If *show_marks* is yes, marks will be displayed in the window borders.
	Any mark that starts with an underscore will not be drawn even if
	*show_marks* is yes. The default is _yes_.

*opacity* [set|plus|minus] <value>
	Adjusts the opacity of the window between 0 (completely transparent) and
	1 (completely opaque). If the operation is omitted, _set_ will be used.

*tiling_drag*  enable|disable|toggle
	Sets whether or not tiling containers can be dragged with the mouse. If
	_enabled_ (default), the _floating_mod_ can be used to drag tiling, as well
	as floating, containers. Using the left mouse button on title bars without
	the _floating_mod_ will also allow the container to be dragged. _toggle_
	should not be used in the config file.

	A tiled window is lifted on the first movement past the threshold and
	follows the pointer until release; releasing without a drop target restores
	its original slot. Dragging inserts before or after the hovered tile in
	classic, dwindle, and master layouts; in master it can move tiles between
	master and stack. In scrolling layouts, dropping near the edge of a column
	reorders columns, while dropping above, below, or beside a column stacks the
	window in that column; the strip auto-scrolls after a short delay while the
	pointer is held near the viewport edge. The floating modifier and right
	button resizes tiled and floating windows: tiled windows use layout-aware
	edges/corners, while floating windows resize from the outer thirds or resize
	around their center when pressed in the middle. Tiling window edges and the
	gaps between tiles can also be dragged with the left button without a
	visible border; a plain click without movement leaves the layout unchanged.
	The floating modifier and middle button pans a scrolling strip, and the
	floating modifier with the wheel scrolls it.

*tiling_drag_threshold* <threshold>
	Sets the threshold that must be exceeded for a container to be dragged by
	its titlebar. This has no effect if _floating_mod_ is used or if
	_tiling_drag_ is set to _disable_. Once the threshold has been exceeded
	once, the drag starts and the cursor can come back inside the threshold
	without stopping the drag. Before the threshold is crossed, a press on a
	title bar of a scrolling workspace with *scrolling_title_bar_pan* enabled
	decides once whether the gesture pans the strip (motion mainly along the
	scrolling axis) or moves the window. _threshold_ is multiplied by the scale
	of the output that the cursor on. The default is 9.

*title_align* left|center|right
	Sets the title alignment. If _right_ is selected and _show_marks_ is set
	to _yes_, the marks will be shown on the _left_ side instead of the
	_right_ side.

*unbindswitch* <switch>:<state>
	Removes a binding for when <switch> changes to <state>.

*unbindgesture* [--exact] [--input-device=<device>] \
<gesture>[:<fingers>][:directions]
	Removes a binding for the specified _gesture_, _fingers_
	and _directions_ combination.

*unbindsym* [--whole-window] [--border] [--exclude-titlebar] [--release] [--locked] \
[--to-code] [--input-device=<device>] <key combo>
	Removes the binding for _key combo_ that was previously bound with the
	given flags.  If _input-device_ is given, only the binding for that
	input device will be unbound.

	*unbindcode* [--whole-window] [--border] [--exclude-titlebar] [--release] \
[--locked] [--input-device=<device>] <code>
	is also available for unbinding with key/button codes instead of key/button names.

*unmark* [<identifier>]
	*unmark* will remove _identifier_ from the list of current marks on a
	window. If _identifier_ is omitted, all marks are removed.

*urgent* enable|disable|allow|deny
	Using _enable_ or _disable_ manually sets or unsets the window's urgent
	state. Using _allow_ or _deny_ controls the window's ability to set itself
	as urgent. By default, windows are allowed to set their own urgency.

*window_animation* open|close|move|resize|scratchpad|workspace|layer <property> <value>
	Configures window and compositor animations. _open_, _close_, _move_,
	_resize_, and _scratchpad_ affect the focused window at runtime and can be
	used with *for_window* criteria; without a selected container they set the
	default for all windows. _workspace_ and _layer_ are global settings.

	Default values follow Umbriel's animation defaults:

	- _open_: enabled, style _popin_, scale _0.5_, curve _spring:1,900_
	- _close_: enabled, style _popin_, scale _0.8_, curve _spring:1,1400_
	- _move_: enabled, curve _spring:1,800_ (window translation)
	- _resize_: enabled, curve _spring:1,900_ (window size interpolation)
	- _scratchpad_: enabled, style _fade_, curve _spring:1,800_
	- _workspace_: enabled, style _slide_, curve _spring:1,800_
	- _layer_: disabled, style _fade_, curve _ease_out_cubic_

	Properties:

	- *enabled* yes|no: enable or disable the event's animation.
	- *style* popin|zoom|slide|fade|none: built-in motion style. Defaults are
	  listed above. For _open_/_scratchpad_ show, _slide_ moves 60 pixels while
	  fading; for close-like events it moves 80 pixels. _zoom_ uses scale 0.5.
	  _none_ disables the built-in motion. _move_ and _resize_ use their
	  geometry interpolation unless a custom shader is selected.
	- *scale* <0..1>: start/end scale for _popin_.
	- *duration_ms* <ms>: fallback timeline length between 1 and 10000 ms.
	  Default is _250_; spring curves derive their own duration.
	- *curve* <name>: easing curve. Built-in names include _linear_,
	  _easeinsine_, _easeoutsine_, _easeinoutsine_, _easeinquad_,
	  _easeoutquad_, _easeinoutquad_, _easeincubic_, _easeoutcubic_,
	  _easeinoutcubic_, _ease_/_easeout_, _easein_, _easeinout_,
	  quart/quint/expo/circ/back/elastic/bounce variants, _snappy_, _default_,
	  _defaultspring_, _bouncy_, _smooth_, and _stiff_. Underscore and hyphen
	  spellings such as _ease_out_cubic_ and _ease_in_cubic_ are accepted.
	  Spring syntax is _spring:<damping>,<stiffness>_
	  (_spring:<damping>:<stiffness>_ can be used when a comma would be parsed as
	  a command separator).
	- *shader* <name>|off: select a registered _animation_ shader for the event,
	  or disable it with _off_. The event's curve and timeline control progress;
	  custom shaders replace the built-in style/geometry. Compilation failures
	  fall back to the built-in animation.

	Opening and closing windows capture the full live visual tree; closing uses
	a persistent snapshot so the client buffer may be destroyed. Window moves
	and resizes interpolate from the previous layout box to the new one, and
	include visible popups according to *window_effect_include_popups*.
	Workspace switching slides outgoing snapshots and incoming windows
	horizontally. Layer-shell map/unmap fades are controlled by the global
	_layer_ target. Move, resize, workspace, and layer events retain the same
	shader uniform interface as open/close.

*window_effect* <name>|off
	Applies the registered window effect shader _<name>_ to the focused window,
	or clears it with _off_. In the config file it sets the default for new
	windows when no container is selected. Can be used with *for_window*
	criteria to override individual windows. When no shader is active, windows
	render through the normal path without an extra offscreen pass. Compilation
	failures fall back to normal rendering automatically.

*window_effect_scope* all|content
	Sets which parts of the window visual tree are captured for the window
	effect. _all_ includes client content, subsurfaces, titlebar, border and
	shadow; _content_ includes only client content and subsurfaces. Default is
	_all_. The individual *window_effect_include_* commands can override parts
	after setting the scope. Can also be used with *for_window* criteria.

*window_effect_include_titlebar* yes|no
	Includes or excludes the titlebar from the window effect capture. Default
	is _yes_. Can also be used with *for_window* criteria.

*window_effect_include_border* yes|no
	Includes or excludes the window border from the window effect capture.
	Default is _yes_. Can also be used with *for_window* criteria.

*window_effect_include_shadow* yes|no
	Includes or excludes the window shadow from the window effect capture.
	Default is _yes_. Can also be used with *for_window* criteria.

*window_effect_include_popups* yes|no
	Includes XDG-shell popups in the window shader and animation capture.
	Default is _yes_. Popups remain in the compositor popup layer for input and
	stacking, while their rendering follows the owning window capture when
	enabled. Can also be used with *for_window* criteria.

*window_rule* <criteria> <property> <value...>
	Applies an initial window property before the window is first placed. Rules
	are evaluated in configuration order; later matching rules override earlier
	ones for the same property. Supported properties:

	- *default_floating* yes|no: force the window to open floating or tiled,
	  overriding client floating requests.
	- *default_floating_size* <width> <height>: initial floating size in logical
	  pixels.
	- *default_floating_size_relative* <width> <height>: initial floating size as
	  fractions (0..1] of the workspace area.
	- *default_position* center|cursor: initial floating placement.
	- *default_fullscreen* yes|no: open fullscreen or suppress a client map-time
	  fullscreen request.
	- *default_maximize* yes|no: maximize the window on open or suppress a client
	  map-time maximize request.
	- *default_sticky* yes|no: mark an initially floating window sticky.
	- *default_focused* yes|no: override whether the mapped window takes focus.
	- *default_scratchpad* yes|no: open the window hidden in the scratchpad.
	- *default_workspace* <name>: send the window to this workspace.
	- *default_output* <name>: send the window to this output.
	- *default_scrolling_extent* <0.1..4.0>: initial column extent for a window
	  opened in a scrolling workspace.

	Example:

		window_rule [app_id="^foo$"] default_floating yes
		window_rule [app_id="^foo$"] default_floating_size 800 600
		window_rule [title="^Picture-in-Picture$"] default_position cursor

*workspace* [--no-auto-back-and-forth] [number] <[num:]name>
	Switches to the specified workspace. The _num:_ portion of the name is
	optional and will be used for ordering. If _num:_ is not given and
	_name_ is a number, then it will be also be used for ordering.

	If the _no-auto-back-and-forth_ option is given, then this command will
	not perform a back-and-forth operation when the workspace is already
	focused and _workspace_auto_back_and_forth_ is enabled.

	If the _number_ keyword is specified and a workspace with the number
	already exists, then the workspace with the number will be used. If a
	workspace with the number does not exist, a new workspace will be created
	with the name _name_.

*workspace* prev|next
	Switches to the next workspace on the current output or on the next output
	if currently on the last workspace.

*workspace* prev_on_output|next_on_output
	Switches to the next workspace on the current output.

*workspace* back_and_forth
	Switches to the previously focused workspace.

*workspace* <name> gaps inner|outer|horizontal|vertical|top|right|bottom|left
<amount>
	Specifies that workspace _name_ should have the given gaps settings when it
	is created.

	This command does not affect existing workspaces. To alter the gaps of an
	existing workspace, use the _gaps_ command.

*workspace* <name> output <outputs...>
	Specifies that workspace _name_ should be shown on the specified _outputs_.
	Multiple outputs can be listed and the first available will be used. If the
	workspace gets placed on an output further down the list and an output that
	is higher on the list becomes available, the workspace will be moved to the
	higher priority output.

	This command does not affect existing workspaces. To move an existing
	workspace, use the _move_ command in combination with the _workspace_
	criteria (non-empty workspaces only) or _workspace_ command (to switch
	to the workspace before moving).

*workspace_auto_back_and_forth* yes|no
	When _yes_, repeating a workspace switch command will switch back to the
	prior workspace. For example, if you are currently on workspace 1,
	switch to workspace 2, then invoke the *workspace 2* command again, you
	will be returned to workspace 1. Default is _no_.

# CRITERIA

A criteria is a string in the form of, for example:

```
[app_id="some-application" title="[Rr]egex.*"]
```

The string contains one or more (space separated) attribute/value pairs. They
are used by some commands to choose which windows to execute actions on. All
attributes must match for the criteria to match. Criteria is retained across
commands separated by a *,*, but will be reset (and allow for new criteria, if
desired) for commands separated by a *;*.

Criteria may be used with either the *for_window* or *assign* commands to
specify operations to perform on new windows. A criteria may also be used to
perform specific commands (ones that normally act upon one window) on all windows
that match that criteria. For example:

Focus on a window with the mark "IRC":

```
[con_mark="IRC"] focus
```

Kill all windows where the title contains "Emacs":

```
[title="Emacs"] kill
```

Several attributes allow regular expressions. These use Perl-compatible regular
expressions (PCRE2), which are documented in *pcre2pattern*(3) and summarized in
*pcre2syntax*(3). For example, this moves all windows with titles ending in
"sway" or "Sway" to workspace 1:

```
[title="[Ss]way$"] move workspace 1
```

You may like to use swaymsg -t get_tree for finding the values of these
properties in practice for your applications.

The following attributes may be matched with:

*all*
	Matches all windows.

*app_id*
	Compare value against the app id. Can be a regular expression. If value is
	\_\_focused\_\_, then the app id must be the same as that of the currently
	focused window. _app_id_ are specific to Wayland applications.

*class*
	Compare value against the window class. Can be a regular expression. If
	value is \_\_focused\_\_, then the window class must be the same as that of
	the currently focused window. _class_ are specific to X11 applications and
	require XWayland.

*con_id*
	Compare against the internal container ID, which you can find via IPC. If
	value is \_\_focused\_\_, then the id must be the same as that of the
	currently focused window.

*con_mark*
	Compare against the window marks. Can be a regular expression.

*floating*
	Matches floating windows.

*id*
	Compare value against the X11 window ID. Must be numeric. id is specific to
	X11 applications and requires XWayland.

*instance*
	Compare value against the window instance. Can be a regular expression. If
	value is \_\_focused\_\_, then the window instance must be the same as that
	of the currently focused window. instance is specific to X11 applications and
	requires XWayland.

*pid*
	Compare value against the window's process ID. Must be numeric.

*shell*
	Compare value against the window shell, such as "xdg_shell" or "xwayland".
	Can be a regular expression. If value is \_\_focused\_\_, then the shell
	must be the same as that of the currently focused window.

*tag*
	Compare value against the tag. _tag_ is specific to Wayland applications.

*tiling*
	Matches tiling windows.

*title*
	Compare against the window title. Can be a regular expression. If value is
	\_\_focused\_\_, then the window title must be the same as that of the
	currently focused window.

*urgent*
	Compares the urgent state of the window. Can be _first_, _last_, _latest_,
	_newest_, _oldest_ or _recent_.

*window_role*
	Compare against the window role (WM_WINDOW_ROLE). Can be a regular
	expression. If value is \_\_focused\_\_, then the window role must be the
	same as that of the currently focused window. window_role is specific to X11
	applications and requires XWayland.

*window_type*
	Compare against the window type (\_NET_WM_WINDOW_TYPE). Possible values
	are normal, dialog, utility, toolbar, splash, menu, dropdown_menu,
	popup_menu, tooltip and notification. window_type is specific to X11
	applications and requires XWayland.

*workspace*
	Compare against the workspace name for this window. Can be a regular
	expression. If the value is \_\_focused\_\_, then all the windows on the
	currently focused workspace matches.

*sandbox_engine*
	Compare against the associated sandbox engine. Can be a regular expression.
	If the value is \_\_focused\_\_, then the sandbox engine must be the same as
	that of the currently focused window.

*sandbox_app_id*
	Compare against the app ID provided by the associated sandbox engine. Can be
	a regular expression. If the value is \_\_focused\_\_, then the sandbox app
	ID must be the same as that of the currently focused window.

*sandbox_instance_id*
	Compare against the instance ID provided by the associated sandbox engine.
	Can be a regular expression. If the value is \_\_focused\_\_, then the
	sandbox instance ID must be the same as that of the currently focused
	window.

# SEE ALSO

*sway*(1) *sway-input*(5) *sway-output*(5) *sway-bar*(5) *sway-ipc*(7)
*pcre2pattern*(3) *pcre2syntax*(3)
