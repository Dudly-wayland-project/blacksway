# blacksway

> **Merk:** blacksway er en uavhengig fork av [sway] og kontrolleres ikke av sway-prosjektet eller er tilknyttet det.

blacksway er en [i3]-kompatibel [Wayland]-compositor. Les [Ofte stilte spørsmål].
Delta på [IRC-kanalen][IRC-kanal] \(#sway på irc.libera.chat).

## Installasjon

### Kompilering fra kildekode

Se [denne wiki-siden][Oppsetting for utvikling] hvis du vil bygge fra HEAD-grenen av
sway og wlroots for testing eller utvikling.

Installer avhengigheter:

* meson \*
* [wlroots]
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (valgfritt: støtte for ekstra bildeformater i system tray)
* [swaybg] (valgfritt: bakgrunnsbilde)
* [scdoc] (valgfritt: man pages) \*
* git (valgfritt: versjonsinformasjon) \*
* [jemalloc](https://jemalloc.net/) (valgfritt: mindre heap-fragmentering på glibc; -Djemalloc=auto|enabled|disabled)

_\* Kompileringsavhengigheter_

Kjør følgende kommandoer:

    meson setup build/
    ninja -C build/
    sudo ninja -C build/ install

## Konfigurasjon

Hvis du allerede bruker i3 kan du bare kopiere din i3-konfigurasjon til
`~/.config/sway/config`. Ellers skal du kopiere eksempelkonfigurasjonsfilen til
`~/.config/sway/config`. Eksempelfilen er normalt plasert i `/etc/sway/config`.
Kjør `man 5 sway` for å få opplysninger om konfigurasjonen.

## Kjøring

Kjør `sway` fra en TTY eller fra en display manager.

[i3]: https://i3wm.org/
[Wayland]: http://wayland.freedesktop.org/
[Ofte stilte spørsmål]: https://github.com/swaywm/sway/wiki
[IRC-kanal]: https://web.libera.chat/gamja/?channels=#sway
[Oppsetting for utvikling]: https://github.com/swaywm/sway/wiki/Development-Setup
[wlroots]: https://gitlab.freedesktop.org/wlroots/wlroots
[swaybg]: https://github.com/swaywm/swaybg/
[scdoc]: https://git.sr.ht/~sircmpwn/scdoc

[sway]: https://github.com/swaywm/sway
