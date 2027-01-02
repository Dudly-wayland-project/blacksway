# blacksway

> **Opmerking:** blacksway is een onafhankelijke fork van [sway] en wordt niet beheerd door of gelieerd aan het sway-project.

blacksway is een [i3](https://i3wm.org/)-compatibele [Wayland](http://wayland.freedesktop.org/) compositor.
Lees de [FAQ](https://github.com/swaywm/sway/wiki). Word lid van het [IRC
kanaal](https://web.libera.chat/gamja/?channels=#sway) (#sway op
irc.libera.chat).

## Installatie

### Compilatie vanuit broncode

Afhankelijkheden installeren:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (optioneel: systeemtray)
* [scdoc](https://git.sr.ht/~ircmpwn/scdoc) (optioneel: manpagina's) \*
* git \*
* [jemalloc](https://jemalloc.net/) (optioneel: minder heap-fragmentatie op glibc; -Djemalloc=auto|enabled|disabled)

_\* Compileerafhankelijkheden_

Voer deze opdrachten uit:

    meson setup build
    ninja -C build
    sudo ninja -C build install

## Configuratie

Als je al i3 gebruikt, kopieer dan je i3-configuratie naar `~/.config/sway/config` en
het zal zonder verdere configuratie werken. Kopieer anders het voorbeeldconfiguratiebestand naar
`~/.config/sway/config`. Dit is meestal het bestand: `/etc/sway/config`.
Voer `man 5 sway` uit voor informatie over het configureren van sway.

## Uitvoeren

Voer `sway` vanaf een TTY uit. Sommige display-managers kunnen werken, maar worden niet ondersteund door
sway (van gdm is bekend dat het redelijk goed werkt).

[sway]: https://github.com/swaywm/sway
