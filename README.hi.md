# blacksway

> **नोट:** blacksway [sway] का एक स्वतंत्र fork है और यह sway प्रोजेक्ट द्वारा नियंत्रित नहीं है और न ही उससे संबद्ध है।

blacksway एक [i3](https://i3wm.org/)-अनुकूल
[Wayland](https://wayland.freedesktop.org/) Compositor है।
[FAQ](https://github.com/swaywm/sway/wiki) पढिये। [IRC
Channel](https://web.libera.chat/gamja/?channels=#sway)
(irc.libera.chat पर #sway) में भी जुडिये।

## इंस्टौलेशन

### Source से compile करके

यदि आप परीक्षण और विकास के लिए sway और wlroots के नवीनतम संस्करण बनाना
चाहते हैं, तो [यह विकी
पृष्ठ](https://github.com/swaywm/sway/wiki/Development-Setup) देखें।

निर्भरताएं:

* meson \*
* [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots)
* wayland
* wayland-protocols \*
* pcre2
* json-c
* pango
* cairo
* gdk-pixbuf (वैकल्पिक: system tray के लिये)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (वैकल्पिक: man पृष्ठों के लिये)
  \*
* git (वैकल्पिक: संस्करण जानने के लिये)
* [jemalloc](https://jemalloc.net/) (वैकल्पिक: glibc पर कम heap fragmentation; -Djemalloc=auto|enabled|disabled)

_\* Compilation के समय आवश्यक_

ये commands चलाएं:

	meson setup build/
	ninja -C build/
	sudo ninja -C build/ install

## Configuration

अगर आप पहले से ही i3 का उपयोग करते हैं तो अपने i3 config को
`~/.config/sway/config` में copy कर लीजिये और वह बिना किसी परिवर्तन के काम
करेगा। अन्यथा, नमूने configuration file को `~/.config/sway/config` में copy
कर लीजिये। यह सामान्यतः `/etc/sway/config` में पाया जाता है। `man 5
sway` से आप configuration के बारे में जानकारी प्राप्त कर सकते हैं।

## चलाना

आप एक tty से `sway` को चला सकते हैं। कुछ display managers काम करते हैं परन्तु ये
sway के द्वारा समर्थित नहीं है (gdm के बारे में जाना गया है कि वह सही काम करता
है)।

[sway]: https://github.com/swaywm/sway
