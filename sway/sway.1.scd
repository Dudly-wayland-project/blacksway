blacksway(1)

# NAME

blacksway - An i3-compatible Wayland compositor

# SYNOPSIS

*sway* [options...] [command]

# OPTIONS

*-h, --help*
	Show help message and quit.

*-c, --config* <config>
	Specifies a config file.

*-C, --validate*
	Check the validity of the config file, then exit.

*-d, --debug*
	Enables full logging, including debug information.

*-v, --version*
	Show the version number and quit.

*-V, --verbose*
	Enables more verbose logging.

*--get-socketpath*
	Gets the IPC socket path and prints it, then exits.

# DESCRIPTION

blacksway is an independent fork of sway and is not controlled by or affiliated
with the sway project.

sway was created to fill the need of an i3-like window manager for Wayland. The
upstream i3 developers have no intention of porting i3 to Wayland, and projects
proposed by others ended up as vaporware. Many thanks to the i3 folks for
providing such a great piece of software, so good that your users would rather
write an entirely new window manager from scratch that behaved _exactly_ like i3
rather than switch to something else.

You can run sway directly from a tty, or via a Wayland-compatible login manager.

# CONFIGURATION

sway searches for a config file in the following locations, in this order:

. ~/.sway/config
. $XDG_CONFIG_HOME/sway/config (suggested location)
. ~/.i3/config
. $XDG_CONFIG_HOME/i3/config
. /etc/sway/config
. /etc/i3/config

If unset, $XDG_CONFIG_HOME defaults to *~/.config*.

An error is raised when no config file is found. The recommended default
configuration is usually installed to */etc/sway/config*; you are encouraged to
copy this to *~/.config/sway/config* and edit it from there.

For information on the config file format, see *sway*(5).

While running, sway watches the active configuration file and its loaded
includes for changes and automatically reloads the configuration after edits
are saved. Atomic replacement of config files is supported. A changed config is
validated before it is applied; if validation fails, the error is logged and
the current configuration stays active.

# IPC COMMANDS

Though *swaymsg*(1) is generally preferred, you may run *sway* _command_ to
send _command_ to the running instance of sway. You can also issue commands
with *i3-msg*(1) or even with *i3*(1).

# ENVIRONMENT

The following environment variables have an effect on sway:

_SWAYSOCK_
	Specifies the path to the sway IPC socket.

_SWAY\_ANIMATION\_TRACE_
	If set to _1_, emit _ANIMTRACE_ informational log lines for animation
	vblank samples, output frame build/commit timing, presentation intervals
	(while animations are active), and effect capture dimensions. These lines
	are emitted at informational
	verbosity; run sway with *-V* or *-d* to see them.

_SWAY\_PERF\_STATS_
	If set to _1_, periodically emit _PERFSTATS_ informational log lines with
	average scene configure work, layer effect updates, render list sizes,
	render list build time, output build time, and retained effect buffer
	usage. These lines are emitted at informational verbosity; run sway with
	*-V* or *-d* to see them.

_XKB\_DEFAULT\_RULES_, _XKB\_DEFAULT\_MODEL_, _XKB\_DEFAULT\_LAYOUT_,
_XKB\_DEFAULT\_VARIANT_, _XKB\_DEFAULT\_OPTIONS_
	Configures the xkb keyboard settings. See *xkeyboard-config*(7). The
	preferred way to configure the keyboard is via the configuration file, see
	*sway-input*(5).

The following environment variables are set by sway:

_DISPLAY_
	If compiled with Xwayland support and Xwayland is not disabled by the
	config, this will be set to the name of the X display used for Xwayland.

_I3SOCK_
	For compatibility with i3, specifies the path to the sway IPC socket.

_SWAYSOCK_
	Specifies the path to the sway IPC socket.

_WAYLAND_DISPLAY_
	Specifies the name of the Wayland display that sway is running on.

_XCURSOR_SIZE_
	Specifies the configured cursor size.

_XCURSOR_THEME_
	Specifies the configured cursor theme.

# NVIDIA

blacksway supports the proprietary NVIDIA driver. Explicit synchronization
requires a recent driver (version 555 or newer is recommended) and kernel mode
setting enabled (nvidia_drm.modeset=1; nvidia_drm.fbdev=1 is recommended on
newer drivers). Run sway with *-V* to see the detected driver and explicit
synchronization diagnostics.

If rendering problems occur, the following wlroots environment variables can
be used as workarounds:

*WLR_RENDERER=gles2*
	Force the OpenGL ES 2 renderer.

*WLR_NO_HARDWARE_CURSORS=1*
	Use software cursors instead of hardware cursors.

*WLR_EGL_NO_MODIFIERS=1*
	Disable DMA-BUF format modifiers.

*WLR_SCENE_DISABLE_DIRECT_SCANOUT=1*
	Disable direct scan-out for all outputs.

The *--unsupported-gpu* flag is still accepted for compatibility, but is not
required for NVIDIA.

# DRM DEVICES

In a native DRM session, specific GPUs can be left unopened:

_SWAY_DRM_IGNORED_PCI_ADDRESSES_
	Comma-separated PCI addresses in domain:bus:slot.function form, for example
	_0000:01:00.0_.

_SWAY_DRM_IGNORED_DEVICES_
	Comma-separated absolute paths to DRM card or render nodes. Prefer stable
	paths under /dev/dri/by-path.

These variables are read at startup and changes require a restart. They only
apply when the session uses the native DRM backend: WLR_BACKENDS must be unset
or select drm, optionally together with libinput. Nested and headless sessions
ignore them. If all DRM devices are ignored, sway fails to start. blacksway
does not bind or unbind kernel drivers.

When either variable is set, WLR_DRM_DEVICES is ignored. Without this policy,
WLR_DRM_DEVICES and WLR_RENDER_DRM_DEVICE can still be used to select devices.
WLR_RENDER_DRM_DEVICE and the WLR_LIBINPUT_NO_DEVICES behavior are unchanged.
DRM device exclusion is best-effort: the wlroots renderer setup may still
enumerate or temporarily open GPU devices while initializing EGL.

# AUTHORS

blacksway is an independent fork of sway. Upstream sway is maintained by Simon
Ser <contact@emersion.fr>, who is assisted by other open source contributors.
For more information about upstream sway, see <https://github.com/swaywm/sway>.

# SEE ALSO

*sway*(5) *swaymsg*(1) *sway-input*(5) *sway-output*(5) *sway-bar*(5)
*sway-ipc*(7)
