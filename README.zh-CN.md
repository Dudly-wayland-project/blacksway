# blacksway

> **注意：** blacksway 是 [sway] 的独立 fork，不受 sway 项目控制，也与 sway 项目无关。

blacksway 是和 [i3](https://i3wm.org/) 兼容的 [Wayland](http://wayland.freedesktop.org/) compositor。
 [查看FAQ](https://github.com/swaywm/sway/wiki)/ [加入IRC频道](https://web.libera.chat/gamja/?channels=#sway) (#sway on irc.libera.chat)

## 安装

### 从源码编译

如果想要构建最新版sway和wlroots用以测试和开发，请查看 [此wiki页面](https://github.com/swaywm/sway/wiki/Development-Setup)

安装如下依赖:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (可选的: system tray)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (可选: man pages) \*
* git \*
* [jemalloc](https://jemalloc.net/) (可选: 减少 glibc 上的堆碎片；-Djemalloc=auto|enabled|disabled)

_\*编译时依赖_

运行如下命令:

    meson setup build/
    ninja -C build/
    sudo ninja -C build/ install

## 配置

如果你已经在使用i3，直接复制i3配置文件到 `~/.config/sway/config`，这是开箱即用的。或者，你可以复制配置样例到`~/.config/sway/config`。它通常位于 `/etc/sway/config`。
运行 `man 5 sway` 获取关于配置的更多信息。

## 运行

从 TTY 中运行 `sway`。 某些显示管理器（Display Manager）也许可以工作但不被 sway 支持。
(已知 gdm 工作得非常好)。

[sway]: https://github.com/swaywm/sway
