# Whose work this is

Senscloud is under the GPL 3.0 (`LICENSE`). It is made from Senstream, which is under it too, as both contain parts of Android Auto+.

| Part | By | Licence |
|---|---|---|
| The whole frame of it: `core/`, `src/`, `qml/`, `ihu/`, `tools/`, `tests/` and `build.py`, where nothing else is said below | [Senstream](https://github.com/mackattack3k/senstream), a Jellyfin client (mackattack3k), changed for Nextcloud. `src/sound.c` and `app.conf` have gltshhh's fixes for getting the sound back (its pull requests 61 and 62), `src/camera.c` is from its pull request 59 | GPL 3.0 |
| `src/video.c`, `src/sound.c`, `src/camera.c`, `src/log.c`, `src/car.c`, `src/args.h`, `src/firewall.c`, `src/permit*`, `src/qt_min.h`, `src/qt.imports`, `core/util.*`, parts of `core/draw.c`, `ihu/` but `ihu/openihu/`, `tests/emulate.py`, `tools/deploy-vbf.py`, `tools/lzss.c` | [Android Auto+](https://github.com/aaayd/SensusAndroidAutoPlus) and [Homebrew](https://github.com/aaayd/SPAppstore) (aaayd), by way of Senstream, changed and trimmed | GPL 3.0 |
| `src/shell.cpp`, `src/main.cpp` | after the same parts of Android Auto+ and aaayd's other apps, by way of Senstream; the HMI sequence follows sls13n's [sensus-sdk](https://github.com/sls13n/sensus-sdk) | here GPL 3.0 |
| `src/dim.c` | after `view/dim.c` of aaayd's [Plex app](https://github.com/aaayd/SPAppstore-Repo/blob/main/sources/Plex-1.0.0.zip), which has it from Android Auto+, by way of Senstream | GPL 3.0 |
| `ihu/openihu/` | [OpenIHU](https://github.com/x119/OpenIHU) (X119) | MIT, see `ihu/openihu/LICENSE` |
| `third_party/minimp3/` | [minimp3](https://github.com/lieff/minimp3) (lieff), unmodified | CC0 1.0, see `third_party/minimp3/LICENSE` |
| `third_party/dr_libs/` | [dr_flac](https://github.com/mackron/dr_libs) (David Reid) | public domain or MIT-0, see `third_party/dr_libs/LICENSE` |
| `third_party/faad2/` | [FAAD2](https://github.com/knik0/faad2) 2.11.4 (M. Bakker and others, see `AUTHORS` there). Its decoder without the parts for DRM and SSR, otherwise unmodified. Code from FAAD2 is copyright (c) Nero AG, www.nero.com | GPL 2.0 or later, used here under the GPL 3.0; see `third_party/faad2/COPYING` |
| `third_party/bearssl/` | [BearSSL](https://www.bearssl.org/) (Thomas Pornin), as Android Auto+ has it | MIT, see `third_party/bearssl/LICENSE.txt` |
| `third_party/mupdf/` | [MuPDF](https://mupdf.com) 1.28.7 (Artifex Software): only the files that the reader of PDFs needs, those unmodified. With it come, in `thirdparty/`, [FreeType](https://freetype.org) (FreeType License), [libjpeg](https://ijg.org) (this software is based in part on the work of the Independent JPEG Group), [zlib](https://zlib.net) (zlib License) and [jbig2dec](https://jbig2dec.com) (as MuPDF), and in `resources/` the URW fonts (SIL Open Font License 1.1) | [GNU AGPL 3.0](https://www.gnu.org/licenses/agpl-3.0.html) or later, see `third_party/mupdf/COPYING`. Section 13 of the GPL 3.0 allows the two together: MuPDF stays under the AGPL, the rest under the GPL |
| `third_party/stb/` | [stb_image](https://github.com/nothings/stb) (Sean Barrett), unmodified | public domain or MIT |
| the letters in `content/font.bin` | drawn from [Inter](https://github.com/rsms/inter) (The Inter Project Authors) | SIL Open Font License 1.1, see `content/font-license.txt` |
| the icons in `content/font.bin` | drawn from [Lucide](https://lucide.dev) (Lucide Contributors), partly derived from Feather (Cole Bemis) | ISC and MIT, see `content/font-license.txt` |
| `content/cacert.pem` | Mozilla's list of certificate authorities, as [certifi](https://github.com/certifi/python-certifi) has it, unmodified | [MPL 2.0](https://www.mozilla.org/MPL/2.0/); its source is that very file |

The icon is Senscloud's own, drawn by `tools/make-icons.py`. No Volvo file or key is in it.

The way to ask the Memories app for a converted film was read out of the source of [Memories](https://github.com/pulsejet/memories) and go-vod (Varun Patil); none of their code is in here.

Nextcloud is a trademark of Nextcloud GmbH, and Volvo and Sensus are names of Volvo Car Corporation. They are only used to say what this
app works with. It is unofficial: neither company has made, supported or endorsed it.
