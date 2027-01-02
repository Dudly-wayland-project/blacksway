# blacksway

> **Nota:** blacksway es un fork independiente de [sway] y no está controlado por el proyecto sway ni afiliado a él.

blacksway es un compositor de [Wayland](http://wayland.freedesktop.org/) compatible con [i3](https://i3wm.org/).
Lea el [FAQ](https://github.com/swaywm/sway/wiki). Únase al [canal de IRC](https://web.libera.chat/gamja/?channels=#sway) (#sway on
irc.libera.chat).

## Instalación

### Compilando el código fuente

Instale las dependencias:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (optional: system tray)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (optional: man pages) \*
* git \*
* [jemalloc](https://jemalloc.net/) (opcional: menor fragmentación del heap en glibc; -Djemalloc=auto|enabled|disabled)

_\*Compile-time dep_

Desde su consola, ejecute las órdenes:

    meson setup build
    ninja -C build
    sudo ninja -C build install

## Configuración

Si ya utiliza i3, copie su archivo de configuración de i3 a `~/.config/sway/config` y
sway funcionará sin tener que configurar nada más. En otro caso, copie el archivo de
configuración básico a `~/.config/sway/config`, normalmente se encuentra en `/etc/sway/config`.
Ejecute `man 5 sway` para obtener información sobre la configuración.

## Ejecución

Ejecute `sway` desde su consola. Algunos gestores de pantalla pueden funcionar sin estar 
soportados por `sway` (sabemos que gdm funciona bastante bien).

[sway]: https://github.com/swaywm/sway
