# Trying it in a car

Senscloud was tried in one car so far, not in depth: [what worked there](../README.md#tried-in-a-car). This list says what to try in a car, in which order, and what the log should say. Tell how it went in [an issue](https://github.com/aflorea4/senscloud/issues/new/choose).
Tick what works, and note the car, its year and its IHU (3.0, 3.1 or 3.2).

**Before you begin.** Stay parked with the engine on or a charger connected, so that the unit does not switch off in between. Whatever happens may need a
workshop to repair: do not begin if you cannot live with that. Do the two points on the road with a passenger who looks at the screen.

**The log.** Make a folder `Senscloud` on a USB stick and leave it in. Ten seconds after the last step the logs are in its folder `Logs`, one file for each run. `...` below
stands for what differs. A line with `ERROR` in it is always worth reporting. No names, addresses or passwords are in the logs.

## 1. It installs and opens

- [ ] Homebrew, Repositories, Install from USB: Senscloud is offered and installs.
- [ ] Its icon is in the list of apps, as large as those of the car's own.
- [ ] It opens, in the small place and in full screen, with letters and icons. `[view] first frame drawn`, `[view] the letters are there: 1`
- [ ] The log is on the stick. `[stick] the logs are on it`
- [ ] Note whether it has a decoder. `[view] a decoder for films: there` or `[view] a decoder for films: none on this unit`
- [ ] The memory, once a minute: note the free MB. `[health] memory ...% used`

## 2. Signing in

- [ ] Every key of the keyboard types once, also when you type fast.
- [ ] Connect to a server with https on port 443. `[net] the network is ready: 0`, `[net] leave for TCP to port 443: 0`, `[login] a Nextcloud, version ...`
- [ ] The QR code can be scanned from the seat, and the car goes on by itself after you allow it on the phone. `[login] done, and kept`
- [ ] If you have one: a server on another port, and one with plain http. `[net] connected, port ...`, or `[net] address ... of ...: error 10013`, which means that the car blocks it.
- [ ] Switch the car off for some minutes, and on: still signed in. `[settings] server: https, port 443, signed in 1`

## 3. Files and pictures

- [ ] Home, a folder, a photo, a text and the calendar open. `[cloud] page ...: filled after ...`; note the times.
- [ ] A large phone photo is sharp and upright.
- [ ] A PDF opens; swipe, pull the bar, zoom in and move: the letters get sharp again. `[pdf] opened: ... pages, ... kB`, `[pdf] a page: drawn, ... ms, ... kB in use`; note the times.
- [ ] A scanned PDF, and one of more than 20 MB. Note whether a page says that it cannot be shown. `not enough memory`
- [ ] Save a song to the stick, sign out or go where there is no internet, and play it from "On the USB stick". `[cloud] saved to the stick: yes`, `[player] play: a song from the stick`
- [ ] Save a folder with folders in it. Hide it, look at the number on the home page, stop it, begin again: it goes on. `[cloud] saved to the stick: yes, ... files, ... left out`; note the time.
- [ ] Photos: oldest first, and one month.
- [ ] Leave a PDF on page 3 and open it again. Pause a song, switch the car off and on: **Continue** is on the home page. `[places] ... kept, something played last: yes`

## 4. Music and sound

- [ ] An mp3, flac, wav and m4a each play without gaps. `[sound] asked the car for its sound: ..., it is ours`, then `[sound] waveOutOpen, device ...`
- [ ] It plays on when you leave the app. `[view] window hidden`, and no `[player] stopped`
- [ ] Start the radio or Spotify, then come back and press play: there is sound. `[sound] the car: its sound is another's`, `[player] paused by the car`, and at the end `[sound] the car: its sound is ours`
- [ ] A phone call during a song: it pauses, and goes on by itself afterwards. `[player] the car has given the sound back`, `[player] goes on`
- [ ] Pause by hand, then a call: it stays paused.
- [ ] The buttons beside the knob and on the steering wheel: play, pause, next, previous. Note the numbers: `[view] key ... down`
- [ ] The driver display shows title, artist and cover, and nothing after the end. `[dim] the driver display is opened`, `[dim] what plays, with its picture: taken`, `[dim] nothing plays: taken`

## 5. Videos (IHU 3.2)

Begin with a short, small one (1280x720, H.264). A unit has restarted before while an app used the decoder: leave a minute after each step.

- [ ] It shows a picture. `[video] the decoder runs`, `[video] the first picture has come out`
- [ ] It runs smoothly, in 1280x720 and in 1920x1080, with 30 and with 60 pictures a second. If it stutters, note the time and look in the log just there. Every ten seconds it says:
  - `[player] at ... ms: ... pictures decoded in time, ... left out as too late` goes up, or `the latest was shown ... ms late` is over 40: the pictures are not ready in time. `taking a picture over` is how long the copy out of the decoder takes
  - `the drawing stood still for ... ms` is over 60: the screen was held up
  - `[sound] the output ran dry` goes up: the sound did not get its turn
  - `[player] nothing left to play, waiting for more`: the internet was too slow. `kB/s came` is its speed
- [ ] Sound and picture fit. If not, note the sound delay at which they do.
- [ ] One of a phone held upright, and one of 1920x1080. `[player] at ... ms: ... pictures decoded in time, ... left out as too late`; note the numbers.
- [ ] Pause, -10 s, +30 s, leaving the app and coming back.
- [ ] With Memories and its transcoding on the server: an HEVC video. `[cloud] films through the server: yes`, `[player] through the server's transcoder, up to ... lines`
- [ ] If the unit restarts: after that, the app opens, and says so before it touches the decoder again. `[video] the last run ended while the decoder was starting`

## 6. Reversing and driving

- [ ] With a video on and the brake pressed, choose R: the camera comes at once, the video pauses, and goes on when the camera is gone, not before. `[camera] the car has something else on the screen`, `[player] paused by the camera`, `[camera] the screen is ours again`
- [ ] The parking sensors are heard.
- [ ] Drive off while a video plays (**passenger looks**): it stops and says why. `[car] speed level ..., the driver is restricted`, `[player] a film ends: the car moves`
- [ ] On the road, **the passenger**: `I am a passenger`, the video goes on. Close it, open it again: it asks anew. `[view] a passenger watches: for this film only`
- [ ] On the road: music goes on; keyboard, pictures, texts and the number pad are closed.

## 7. PIN lock

- [ ] Set a PIN. Note the rounds, and whether unlocking takes noticeably long. `[pin] a PIN is set, ... rounds`
- [ ] A wrong and the right one. `[pin] wrong`, `[pin] right`
- [ ] Switch the car off and on: it asks for the PIN.
- [ ] Locked with music on: the driver display shows no title.

## Afterwards

- [ ] The car's own radio, navigation, phone and camera work as before, also the next day.
- [ ] To take it off again: sign out in the app, then remove it in Homebrew.
