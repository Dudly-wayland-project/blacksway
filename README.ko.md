# blacksway

> **참고:** blacksway는 [sway]의 독립적인 fork이며 sway 프로젝트의 통제를 받지 않으며 이와 제휴하지 않습니다.

blacksway는 [i3](https://i3wm.org/)-호환 [Wayland](http://wayland.freedesktop.org/) 컴포지터입니다.
[FAQ](https://github.com/swaywm/sway/wiki)를 읽어보세요. [IRC 채널](https://web.libera.chat/gamja/?channels=#sway) (#sway on irc.libera.chat)도 있습니다.

## 설치

### 소스를 통한 컴파일

다음 의존 패키지들을 설치해 주세요:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf2 (선택: system tray)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (선택: man pages) \*
* git \*
* [jemalloc](https://jemalloc.net/) (선택: glibc에서 힙 단편화 감소; -Djemalloc=auto|enabled|disabled)

_\*컴파일 떄 필요_

다음 명령을 실행하세요:

    meson setup build
    ninja -C build
    sudo ninja -C build install

## 설정

i3를 이미 사용 중이라면, i3 config을 `~/.config/sway/config`로 복사하세요.
아니면, 샘플 구성 파일을 '~/.config/sway/config'에 복사할 수도 있습니다.
일반적으로 "/etc/sway/config"에 위치해 있습니다.
설정에 대한 정보를 보려면 "man 5 sway"를 실행하세요.

## 실행

TTY나 display manager에서 `sway`를 실행하세요.

[sway]: https://github.com/swaywm/sway
