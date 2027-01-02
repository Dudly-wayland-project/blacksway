# blacksway

> **注意：** blacksway 是 [sway] 的獨立 fork，不受 sway 專案控制，也與 sway 專案無關。

blacksway 是一個與 [i3](https://i3wm.org/) 相容的 [Wayland](http://wayland.freedesktop.org/) compositor。
閱讀 [FAQ](https://github.com/swaywm/sway/wiki)。 加入 [IRC
頻道](https://web.libera.chat/gamja/?channels=#sway) (#sway on
irc.libera.chat)

## 安裝

### 從原始碼編譯

相依套件:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (選擇性: system tray)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (選擇性: man pages) \*
* git \*
* [jemalloc](https://jemalloc.net/) (選擇性: 減少 glibc 上的堆碎片；-Djemalloc=auto|enabled|disabled)

_\*編譯時相依_

執行這些指令:

    meson setup build
    ninja -C build
    sudo ninja -C build install

## 設定檔

如果你已經在使用 i3，你可以直接將你的 i3 設定檔複製到 `~/.config/sway/config` 然後就能直接使用。
或者你也可以把範例設定檔複製到 `~/.config/sway/config`。 它通常會在 `/etc/sway/config`。
執行 `man 5 sway` 來取得更多關於設定檔的資訊。

## 執行

在 TTY 執行 `sway`。有些 display manager 可能可以運作但 sway 不提供支援 (已知 gdm 運作的很好)

[sway]: https://github.com/swaywm/sway
