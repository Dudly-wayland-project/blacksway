# blacksway

> **Uwaga:** blacksway jest niezależnym forkiem [sway] i nie jest kontrolowany przez projekt sway ani z nim powiązany.

blacksway jest kompozytorem [Wayland](http://wayland.freedesktop.org/) kompatybilnym z [i3](https://i3wm.org/).
Przeczytaj [FAQ](https://github.com/swaywm/sway/wiki). Dołącz do [kanału IRC](https://web.libera.chat/gamja/?channels=#sway)
(#sway na irc.libera.chat).

## Instalacja

### Kompilacja ze Źródła

Zainstaluj zależności:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (opcjonalnie: system tray)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (opcjonalnie: strony pomocy man) \*
* git \*
* [jemalloc](https://jemalloc.net/) (opcjonalnie: mniejsza fragmentacja sterty na glibc; -Djemalloc=auto|enabled|disabled)

_\*zależności kompilacji_

Wykonaj następujące polecenia:

    meson setup build
    ninja -C build
    sudo ninja -C build install

## Konfiguracja

Jeśli już korzystasz z i3, skopiuj swoją konfigurację i3 do katalogu `~/.config/sway/config` i
zadziała od ręki. W przeciwnym razie skopiuj przykładowy plik konfiguracyjny do folderu
`~/.config/sway/config`; zazwyczaj znajduje się w `/etc/sway/config`.
Wykonaj polecenie `man 5 sway` aby uzyskać informacje dotyczące konfiguracji.

## Uruchamianie

Wykonaj polecenie `sway` z poziomu TTY lub menedżera wyświetlania.

[sway]: https://github.com/swaywm/sway
