<img src="docs/icon.png" width="96" alt="Senscloud's icon: a cloud with a road through it">

# Senscloud, a Nextcloud client

Files, photos, videos, music and calendar from your own Nextcloud, on the screen of Volvo Sensus head units.
Music plays on while you drive; pictures, texts, PDFs and videos are for when you are parked. It is an app of its own and changes nothing in the
car's system.

> [!CAUTION]
> **Installing unofficial software can permanently damage your car's head unit.** This software is provided as is, with no warranty. You use it entirely at your own risk, and the authors accept no responsibility for any damage.
>
> **Tried in one car so far, a Volvo XC40 with an IHU 3.2**, and not in depth: [what worked there](#tried-in-a-car). On an IHU 3.0 or 3.1 it has run in no car, for the 3.0 only in an emulator ([Test](#build-and-test)). **[Testers are wanted](#testers-wanted).**
>
> Apps have full access to the head unit. Only install apps from people you trust.

> [!IMPORTANT]
> **This is an unofficial Nextcloud client, not affiliated with Nextcloud or Volvo in any way.** Nextcloud GmbH has not made, supported or endorsed it: please do not ask Nextcloud for help with it. **No Volvo VBF files or firmware are included or will be provided.**

## Screenshots

From the preview on a Mac (`tools/preview.py`), which draws the same screens as the car. The photo, the film and all names in them are made up.

| Home | Files | What can be done with a file |
|---|---|---|
| <img src="docs/screenshots/home.png" width="240" alt="Home with recent files, favourites and coming events"> | <img src="docs/screenshots/files.png" width="240" alt="A folder with its files"> | <img src="docs/screenshots/details.png" width="240" alt="A file's details and its buttons"> |
| **A photo** | **A video, parked** | **Songs by folder** |
| <img src="docs/screenshots/photo.png" width="240" alt="A photo on the full screen"> | <img src="docs/screenshots/video.png" width="240" alt="A video with its controls over it"> | <img src="docs/screenshots/music.png" width="240" alt="The list of songs"> |
| **What plays** | **Calendar** | **On the USB stick** |
| <img src="docs/screenshots/player.png" width="240" alt="The music player with cover, bar and buttons"> | <img src="docs/screenshots/calendar.png" width="240" alt="The coming events"> | <img src="docs/screenshots/usb.png" width="240" alt="The files saved on the USB stick, which open without internet"> |
| **Connect to your server** | **Sign in with your phone** | **PIN lock** |
| <img src="docs/screenshots/login.png" width="240" alt="The server's address and the on-screen keyboard"> | <img src="docs/screenshots/qr.png" width="240" alt="A QR code to scan with a phone"> | <img src="docs/screenshots/lock.png" width="240" alt="The number pad that asks for the PIN"> |
| **Settings** | **The small place on the home screen** | **A PDF** |
| <img src="docs/screenshots/settings.png" width="240" alt="The settings"> | <img src="docs/screenshots/tile.png" width="240" alt="Senscloud in the small place, with the button for the full screen"> | <img src="docs/screenshots/pdf.png" width="240" alt="A page of a PDF, with the bar to leaf through it"> |
| **Photos** | **Only one month or year** | **Go on with what played last** |
| <img src="docs/screenshots/photos.png" width="240" alt="Photos month by month"> | <img src="docs/screenshots/dates.png" width="240" alt="A month or a year can be chosen"> | <img src="docs/screenshots/continue.png" width="240" alt="Home with the row Continue"> |
| **A folder to the USB stick** | **A passenger is asked** |  |
| <img src="docs/screenshots/saving.png" width="240" alt="A folder being saved, with how far it is"> | <img src="docs/screenshots/passenger.png" width="240" alt="The question before a video goes on while the car moves"> |  |

## How to install

You need a Sensus head unit (IHU) with [Homebrew](https://github.com/aaayd/SPAppstore) 0.1.16 or later, and a Nextcloud that the car can
reach over the internet. HTTPS on port 443 works best ([Internet and security](#internet-and-security)). Videos need an IHU 3.2; all the
rest does not ask for a certain version.

**Over the internet:**

1. In the car, open Homebrew, then **Repositories**, **Add repository**, and type `aflorea4/senscloud`.
2. On **Apps**, pick Senscloud and press **Install**.

**From a USB stick:**

1. Put [the `.vbf`](packages/) on the stick, or one that you built yourself ([Build and test](#build-and-test)).
2. In the car, open Homebrew, then **Repositories**, **Install from USB**, and pick Senscloud.

A newer version installs over the old one either way. Your login and settings stay.

**Then**, parked: open Senscloud, go to full screen, type your server's address and press **Connect**. Scan the QR code with your phone and
allow the access there. Or sign in with a name and a password.

**Two-factor sign-in (2FA)** works. With the QR code you type the second factor on your phone, as always. A password alone is refused by Nextcloud
then: in its place, type an app password, made in Nextcloud under **Settings, Security**.

To offer it through a Homebrew repository of your own, put the `.vbf` online and run `tools/make-store.py <vbf> <its https address>`. It
writes the list `spappstore.json` with the file's real size and checksum. For **Discover** in Homebrew to find it, the list has to be at the top of the
default branch of a public GitHub repository, made with `--discoverable`, and the word `spappstore` or `sensus ihu` in the repository's name, description, topics or README. It can take a
while to show up.

## What it does

- **Home** with recent files, favorites and the coming events of your calendar.
- **Files**: folders as a list or as tiles, sorted by name, date or size, and a search by name. For each file: add to favorites, rename, delete
  (it goes to the deleted files of your Nextcloud), and a public read-only link shown as a QR code, to open on a phone. New folders too. Anyone who has such a link can see
  the file, until you remove the link in Nextcloud.
- **Save to USB stick** puts a copy on the stick, in the folder `Senscloud`: of a file, or of a folder with all that is in it. A folder that was stopped on the
  way goes on from there, and what is on the stick already is not fetched again. The page **On the USB stick** shows what is there and plays
  or opens it without internet, also before you have signed in.
- **Photos** on the full screen, newest or oldest first, or only those of one month or year, with a slideshow. **Texts** can be read in the app.
- **PDFs** open in the app, from your Nextcloud or from the USB stick: swipe from page to page, pull the bar to go further, and zoom in up to five times. Only what a page
  needs is loaded, not the whole file.
- **Music**: mp3, flac, wav and m4a (AAC), with title, artist and cover, shuffle and repeat. It plays on when you leave the app or drive. The driver display
  shows what plays, and the car's own buttons for play, pause, next and previous are listened to.
- **Videos** while parked: see [Videos](#videos).
- **It goes on where you stopped**: in a video, a PDF, and a recording of ten minutes or more. After the car was off, **Continue** on the home page
  brings back what played last.
- **Calendar**: the events of the next 1 to 30 days. **Notifications** of your Nextcloud, and your **status** there: set by hand, or "Driving" by itself
  while the car moves (off at first).
- When another source takes the sound, it pauses, and goes on when the car gives the sound back, but not if you had paused it. While the reversing camera is up
  a video pauses; a setting does this for music too, or not at all.
- **Sign in** with your phone by a QR code, or with a name and a password. Up to four people can stay signed in.
- **PIN lock**, if you want one: see [PIN lock](#pin-lock).
- In English, Romanian, German, French, Spanish, Italian, Dutch and Swedish. Hold a letter on the keyboard for its accents.

While the car moves there is no keyboard, picture, video, text, PDF, slideshow or deleting. Music, lists and the calendar stay. For a video a passenger
can say so, for that one video: see [Videos](#videos).

## What it does not

- Play ogg, opus, wma or other music than the kinds above.
- Upload anything, or edit files, texts or events.
- Work offline, but for what you saved to a USB stick before.
- Show office files, beyond a picture of the first page if your server makes one. Share them with a phone, or save them to USB.
- Sort photos by when they were taken: it goes by the date of the file, which the Nextcloud apps keep when they upload.
- Open PDFs that ask for a password, follow links in them or fill in forms. Chinese, Japanese and Korean letters show only if the file brings its fonts along, and pictures in the
  JPEG 2000 format, which some scanners make, stay empty. A page that needs more memory than the car has is not shown, and the app says so: some scans in colour are like that.
- Read end-to-end encrypted folders.
- Choose sound tracks or subtitles in a video. The first sound track plays.
- Play or save files of 4 GB and more.

## Videos

Videos need the video decoder of the **IHU 3.2** (`libomxr_core.dll`). On a unit without it a note says so in place of the play button; all the rest of
the app works there. They play **while parked**: when the car starts to move the video stops, and the app says why.

**A passenger** can go on watching: press **I am a passenger**. That counts for this one video only. It is over when the video ends or is closed, when you
leave the app, and when the app locks. There is no setting that keeps it on. The driver must not watch, and in many countries a video in the driver's
view is against the law, whoever it is for. The app cannot tell who presses the button: that is on you.

| Video | How it plays |
|---|---|
| mp4, m4v and mov with H.264 (8 bit, up to 1920x1088, not interlaced) and AAC or MP3 sound, or none | as it is, from any Nextcloud. Phone videos are turned upright |
| the rest: HEVC (what iPhones record by default), mkv, 10 bit, 4K | only if your Nextcloud has the [Memories](https://apps.nextcloud.com/apps/memories) app with its transcoding turned on. The server then converts it while you watch |
| the rest, without that | not at all. The app gives the reason; Save to USB stick and the QR code still work |

Among the controls are -10 s, +30 s and a sound delay, for when sound and picture do not fit, and for converted videos the quality. Automatic
goes down when the connection cannot keep up. Up to 14 MB is fetched ahead, for tunnels.

> [!CAUTION]
> The unit's video decoder is shared with the car's own programs, and a unit has restarted before while an app used it (Android Auto+'s
> notes). So the app leaves a marker while it opens the decoder. If the unit restarts there, the app leaves the decoder alone until you
> press play again. **Videos have played in one car so far, an XC40 with an IHU 3.2, without long tests.**

## PIN lock

Under Settings, **PIN lock**, you can set a PIN of six digits. It is off until you do. The app is then locked at every start, and, as you choose, when you
leave it, after 1, 5 or 15 minutes out of sight, or only at the start. The padlock on the home page locks at once. While it is locked it shows no names, files, pictures or
accounts, and neither does the driver display. Music goes on.

- The number pad is closed while the car moves. The automatic lock waits until the car stands, so it does not lock you out on the road.
- From the fifth wrong try in a row on there is a wait, of 30 seconds at first and 15 minutes at most. Restarting does not shorten it.
- **Forgot the PIN?** "Forgot PIN" signs out all accounts and removes the PIN. You then sign in again. Nothing on your Nextcloud is lost, and there is no other way round it.

**What it does not protect against:** the PIN keeps passengers and people who borrow the car out of the app. It does not encrypt anything. Another app on
the unit, or someone who takes its storage apart, can still read the login in `settings.txt`. If the car is lost or sold, revoke
the login in Nextcloud ([below](#internet-and-security)).

## Settings

| | |
|---|---|
| General | language, validate certificate, check for updates (does nothing as long as `UpdateList` in `app.conf` is empty, as it is here) |
| PIN lock | set, change, turn off, lock automatically |
| Files | sort by, show as tiles, show hidden files, load previews (off saves mobile data) |
| Photos | photo folder, time for each picture of the slideshow |
| Music and video | music folder, shuffle, repeat, driver display, pause when reversing, video quality |
| Calendar | how many days ahead |
| Status | my status, "Driving" on the road |

## Internet and security

The car lets no app online by itself. When you press Connect, the app adds rules to the unit's firewall that allow looking up names and connections to
your server's port, and registers the server with the unit's network framework. The rules are gone when the app ends. HTTPS on port 443 is the way that is known
to work from apps in a car (Android Auto+, Homebrew). Other ports and plain HTTP go the same way, but whether the car lets them through is
not known. Plain HTTP also sends your login and files unencrypted.

With "Validate certificate" off, any certificate is taken, also that of someone who listens in: use that only for a server with a certificate of its own.

The app does not keep your password. Nextcloud gives it an **app password**, which is stored in `settings.txt` in the app's data folder, **readable to other apps on
the unit**. It gives access to your files until you revoke it. So:

- Log out before you give the car away. That gives the app password back to the server.
- If the car is gone: in Nextcloud on the web, open **Settings, Security, Devices & sessions** and revoke Senscloud there.
- Consider a Nextcloud account of its own for the car, with only the folders shared that you want there.

## Tried in a car

Version 0.1.2, in a Volvo XC40 with an IHU 3.2. These worked:

- Installing with Homebrew
- Opening and closing, the tile on the home screen, and the full screen
- Taking over the car's sound, and the volume
- Signing in with an account and password, over HTTPS on a domain
- Setting a PIN, entering it, and the lock that comes by itself after a time
- Opening different files: pictures, Markdown texts (`.md`), PDFs with zooming in, and a video with sound
- The reversing camera: it comes up while the app is in use, and afterwards the app is back and goes on working
- Finding one's way around the app in general

**Known bug in 0.1.2:** in the tile, the strip at the top stays empty and the app's name is missing at times. Both are changed since, and wait to be seen in a car.

Not reported from a car yet: signing in by QR code, the car's play, next and previous buttons, the driver display, phone calls, the calendar, saving to a USB stick, and long use.

## Testers wanted

One car is not enough. If you have a Sensus unit with Homebrew, please try the app and say how it went, also when all is well. An **IHU 3.0 or 3.1** would help most.
[Open an issue](https://github.com/aflorea4/senscloud/issues/new/choose) and pick a form:

- **Bug**: something does not work or looks wrong
- **Enhancement or nice to have**: an idea, large or small
- **Tried it in my car**: what worked in which car

Issues are public: leave out your server's address, names, passwords and QR codes, also in photos.

## Try it in the car

[docs/CAR-TEST.md](docs/CAR-TEST.md) is a list of what to try, in a sensible order, and what the log should say each time.

**For the logs**, make a folder `Senscloud` on a USB stick and leave the stick in for ten seconds after using the app. They are then in its folder `Logs`, one
file for each run. They tell what was pressed, each request with its answer and time, how playing goes, and memory and frames. No file name, folder, server, user, password, PIN
or token is in them. Which keys of the PIN pad were pressed is not in them either. Other apps on the unit can read the logs too.

## How it works

server or USB stick -> 14 MB ahead -> a song:  core/audio.c -> src/sound.c -> waveOut
      (core/fetch.c)                      a film:  core/mp4.c or core/ts.c -+-> core/aac.c -> src/sound.c, the clock
                                                                            '-> src/video.c -> the unit's decoder -> core/draw.c

`core/` is plain C and also runs on a Mac: `browse.c` (all screens and touches), `cloud.c` (login, files, calendar), `http.c` (with BearSSL),
`art.c` (pictures), `draw.c` (OpenGL). `src/` deals with the unit. `src/shell.cpp` and `qml/main.qml` are the thin Qt part that the unit needs. More in
[docs/HACKING.md](docs/HACKING.md).

## Build and test

python3 -m venv .venv && .venv/bin/pip install -r requirements.txt      once; the tests also need cc, ffmpeg and OpenSSL
    .venv/bin/python build.py car AA                                        build/car: the .vbf for the USB stick
    .venv/bin/python tests/run.py                                           the tests, against a made-up Nextcloud
    .venv/bin/python tests/server.py CMD ...                                runs CMD against a real Nextcloud on this computer; needs PHP
    .venv/bin/python tests/server.py --2fa .venv/bin/python tests/cloud_test.py    signs in to it with two-factor sign-in on
    .venv/bin/python tools/preview.py                                       the screens on a Mac; also needs PySide6-Essentials

A build for a car needs higher letters than the last one installed: AA, AB and so on for trying things out. Without letters it gets those of the
release, which begin at BB.

The emulator runs the real ARM program on the processors of an IHU 3.0 and a 3.2, but the unit around it is made up and work takes no time there. It cannot show whether the
unit is fast enough, whether its decoder takes these videos, or whether the car lets the app do all this.

## Credits

- [Senstream](https://github.com/mackattack3k/senstream) by mackattack3k, the Jellyfin client this is made from, and gltshhh, who found in a Volvo S90 how to get the sound back from other sources
- [Android Auto+](https://github.com/aaayd/SensusAndroidAutoPlus) by aaayd, where most of what deals with the unit comes from: the video, the sound, the logs, the firewall and the emulator, and its notes on what the unit does
- [Homebrew](https://github.com/aaayd/SPAppstore) by aaayd, which installs it
- [OpenIHU](https://github.com/x119/OpenIHU) by X119, [sensus-sdk](https://github.com/sls13n/sensus-sdk) by sls13n and the [IHU architecture notes](https://pengee.github.io/sensus-ihu-architecture/) by pengee
- [BearSSL](https://www.bearssl.org/) by Thomas Pornin, [minimp3](https://github.com/lieff/minimp3) by lieff, [dr_flac](https://github.com/mackron/dr_libs) by David Reid, [FAAD2](https://github.com/knik0/faad2) by M. Bakker and Nero AG, [stb_image](https://github.com/nothings/stb) by Sean Barrett, the [Inter](https://github.com/rsms/inter) font and the [Lucide](https://lucide.dev) icons
- [Nextcloud](https://nextcloud.com), the server it talks to

Everything in full, with licences: [THIRD-PARTY.md](THIRD-PARTY.md). Senscloud is under the [GPL 3.0](LICENSE).
