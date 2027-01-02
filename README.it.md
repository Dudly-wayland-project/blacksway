# blacksway

> **Nota:** blacksway è un fork indipendente di [sway] e non è controllato dal progetto sway né affiliato ad esso.

blacksway è un compositore di [Wayland] compatibile con [i3]. Leggi le [FAQ].
Unisciti al [canale IRC] \(#sway su irc.libera.chat).

## Installazione

### Compilazione dei sorgenti

Consulta [questa pagina del wiki][Development setup] se vuoi compilare l'HEAD
di sway e wlroots per testarli o contribuire allo sviluppo.

Installa le dipendenze:

* meson \*
* [wlroots]
* wayland
* wayland-protocols \*
* pcre
* json-c
* pango
* cairo
* gdk-pixbuf2 (opzionale: area di notifica)
* [scdoc] (opzionale: pagine del manuale) \*
* git (opzionale: informazioni sulla versione) \*
* [jemalloc](https://jemalloc.net/) (opzionale: minore frammentazione dell'heap su glibc; -Djemalloc=auto|enabled|disabled)

_\* Dipendenza necessaria per la compilazione_

Esegui questi comandi:

    meson setup build/
    ninja -C build/
    sudo ninja -C build/ install

## Configurazione

Se hai già usato i3, copia il tuo file di configurazione in
`~/.config/sway/config` e sway funzionerà immediatamente. Altrimenti, copia il
file d'esempio in `~/.config/sway/config`, generalmente è situato in
`/etc/sway/config`. Consulta `man 5 sway` per ulteriori informazioni sulla
configurazione.

## Esecuzione

Lancia `sway` da un TTY o da un display manager.

[i3]: https://i3wm.org/
[Wayland]: http://wayland.freedesktop.org/
[FAQ]: https://github.com/swaywm/sway/wiki
[canale IRC]: https://web.libera.chat/gamja/?channels=#sway
[Development setup]: https://github.com/swaywm/sway/wiki/Development-Setup
[wlroots]: https://gitlab.freedesktop.org/wlroots/wlroots
[scdoc]: https://git.sr.ht/~sircmpwn/scdoc

[sway]: https://github.com/swaywm/sway
