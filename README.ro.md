# blacksway

> **Notă:** blacksway este un fork independent al [sway] și nu este controlat de proiectul sway și nici afiliat cu acesta.

blacksway este un compositor pentru [Wayland](http://wayland.freedesktop.org/) compatibil cu [i3](https://i3wm.org/).
Citiți [FAQ](https://github.com/swaywm/sway/wiki)-ul. Connectați-vă la canalul nostru [IRC](https://web.libera.chat/gamja/?channels=#sway) (#sway pe irc.libera.chat).

## Instalare

### Compilare din sursă

Dependențe pentru instalare:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (opțional, dacă doriți să aveți system tray)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (opțional, pentru paginile man) \*
* git (opțional, pentru informații de versiune) \*
* [jemalloc](https://jemalloc.net/) (opțional: mai puțină fragmentare a heap-ului pe glibc; -Djemalloc=auto|enabled|disabled)

*Dependențe doar pentru compilare*

Rulați aceste comenzi:

```
    meson setup build
    ninja -C build
    sudo ninja -C build install
```

## Configurare

Dacă folosiți deja i3, copiați fișierul de configurare din i3 în `~/.config/sway/config`, și va funcționa fără a necesita nici o modificare. In caz contrar, copiați exemplul de configurare (disponibil de obicei în `/etc/sway/config`) în `~/.config/sway/config`.
Folosiți comanda `man 5 sway` pentru informații despre configurare.

## Lansare

Folosiți comanda `sway` într-un TTY. Managerii de display nu sunt suportați de către Sway, dar unii pot functiona (se știe că gdm functioneazâ destul de bine).

[sway]: https://github.com/swaywm/sway
