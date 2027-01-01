<img src="docs/gondolink/banner.svg" alt="Gondolink. Your Music. Your Radio. Senza limiti." width="788">

# Gondolink

**Your Music. Your Radio. Senza limiti.**

Gondolink brings your own internet stations, the music on your NAS and the MP3s on your phone or computer to
radios with the Frontier chip **Venice X**, with title and picture on the radio's display. All it takes is an
ESP32 in your home network. The radio itself stays unchanged and works as before, Gondolink only adds to it.

🆕 What's new?  
* **01.01.2027** **V0.9.1** is the first [release](../../releases/latest), with a ready-made image for the ESP32. New: several
  radios, radio settings, repeat and a history.
* **31.12.2026** An Android app that sends the audio of your phone to the radio.
* **28.12.2026** Gondolink moves to GitHub with **V0.9.0**.
      -- More news? Check the [newsblog](https://github.com/NikolaiRadke/Gondolink/blob/main/NEWS.md).  

## What it does

| | |
|---|---|
| **Internet radio** | Your own station list with logos, on the radio's display and in the browser. The manufacturer's directory stays available |
| **Music from NAS** | Browse and search any media server (UPnP/DLNA) in your network and play the MP3s on the radio, with cover and repeat |
| **This device** | Play MP3 files straight from your phone or computer |
| **Phone audio** | With the [Android app](#android-app), the radio plays what you hear on your phone |
| **Podcasts** | Search, subscribe, pause and skip |
| **DAB and FM** | Station list, frequency, scan and the radio's presets |
| **Other sources** | Start and control CD, USB, Bluetooth, AUX and whatever else your radio offers |
| **Remote control** | Volume, mute, sound profiles, sleep timer, on and off |
| **Radio settings** | Name, language and clock of the radio, as far as your radio offers them |
| **Several radios** | Gondolink gets to know every radio that plays one of its stations, up to eight. Choose on the home page which one you control, each keeps its own presets, lists and PIN |

The interface runs in any browser and is available in English, German, French, Italian and Spanish.

## Hardware

- An **ESP32 DevKit** (the classic ESP32 with two cores and 4 MB flash) and a USB power supply. Nothing to
  solder, no add-ons. Use a good cable: with a loose contact the ESP32 keeps restarting.
- A radio with the Frontier chip Venice X.

| Radio | Status |
|---|---|
| Kenwood M-7000S | tested, everything here was developed with it |
| Pure Elan Connect+ | tested: stations, music from NAS with title and cover, DAB, FM, sound, presets, and side by side with the Kenwood |
| Others | should work, not tested yet. Please [tell me](../../issues) how it went |

Gondolink asks the radio for its sources, sound profiles and frequency range, so nothing is tied to one model.

## Flashing

### With the ready-made image

All you need is Chrome or Edge on a computer.

1. Download the image from the [latest release](../../releases/latest):
   - `Gondolink-V…-new.bin` for a new ESP32. It erases everything on it.
   - `Gondolink-V…-update.bin` if this image or the Arduino IDE already put Gondolink on it. Wi-Fi, stations and
     lists stay. Coming from V0.9.0, upload once with the Arduino IDE instead, otherwise the history stays empty.
2. Connect the ESP32 by USB and open [Espressif's web flasher](https://espressif.github.io/esptool-js/).
3. Under *Program*, click *Connect* and choose the port. If it does not connect, hold *BOOT*,
   press *EN* briefly right away, keep holding *BOOT* and click *Connect* again. Do not skip *EN*: while Gondolink
   is running, holding *BOOT* for 5 seconds makes it forget the Wi-Fi.
4. Enter the flash address that belongs to your file and choose the file. A wrong address erases your settings.
   - `…-new.bin`: **0x0**
   - `…-update.bin`: **0x10000**
5. Click *Program* and wait until it is done. Then unplug the ESP32 and plug it in again.

**On the command line** with [esptool](https://github.com/espressif/esptool):

    esptool --chip esp32 write-flash 0x0 Gondolink-V0.9.1-new.bin
    esptool --chip esp32 write-flash 0x10000 Gondolink-V0.9.1-update.bin

### With the Arduino IDE

You need the [Arduino IDE](https://www.arduino.cc/en/software) with the
[ESP32 boards by Espressif](https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html),
version 3.x (built with 3.3.13). No other libraries are required.

1. Download this repository (*Code → Download ZIP*) and open `Gondolink/Gondolink.ino`.
2. *Tools → Board*: **ESP32 Dev Module**.
3. *Tools → Partition Scheme*: **No OTA (2MB APP/2MB SPIFFS)**. With "Default" the IDE says the sketch is
   too big.
4. Choose the port and upload.

**On the command line:**

    arduino-cli compile --upload -p /dev/ttyUSB0 -b esp32:esp32:esp32:PartitionScheme=no_ota Gondolink

## Setup

<img src="docs/gondolink/10_wifi_setup.png" alt="Wi-Fi setup" width="300">

1. Connect your phone to the Wi-Fi **Gondolink** (password `gondolink`). The setup page opens by itself,
   otherwise go to `http://192.168.4.1`.
2. Choose your home network and enter its password. The page then shows Gondolink's new address. Write it down.
3. Set your router to always give the ESP32 ("Gondolink") this address.
4. On the radio, open the network settings, switch DHCP off and enter Gondolink's address as the **first DNS
   server**. The second one is your router's address, the same as the gateway. Leave the other values as they are.
5. Open the address in your browser. If Gondolink does not find the radio, play a station from the
   **Gondolink** folder on the radio once.

The DNS entry is the whole trick: Gondolink answers when the radio asks for its station directory and passes
everything else on to your router. If Gondolink is offline, the radio asks your router instead and shows its normal
menu. To go back for good, switch DHCP on again.

**Reset:** hold the *BOOT* button of the running ESP32. After 5 seconds (slow blinking) it forgets the Wi-Fi,
after 15 seconds (fast blinking) everything. Releasing the button counts.

## Operation

A tile only opens its page, the radio keeps playing. Music starts when you tap something to play. The player at
the bottom is the same on every page. The pictures show made-up stations and songs.

### Start and sound

| | |
|---|---|
| <img src="docs/gondolink/01_start.png" alt="Start" width="320"> | <img src="docs/gondolink/09_sound.png" alt="Sound and sleep timer" width="320"> |
| All sources of the radio, plus NAS and this device. | Sound profiles and sleep timer, next to the volume. |

### Internet radio

| | |
|---|---|
| <img src="docs/gondolink/02_internet_radio.png" alt="Internet radio" width="320"> | <img src="docs/gondolink/03_preset.png" alt="Save to a preset" width="320"> |
| The radio's presets, your own stations and the manufacturer's directory. | ☆ saves a station to a preset of the radio. |

The search finds MP3 stations at [Radio Browser](https://www.radio-browser.info) and fetches their logos. On the
radio, your stations are in the folder **Gondolink** at the top of the internet radio menu.

### DAB and FM

| | |
|---|---|
| <img src="docs/gondolink/04_dab.png" alt="DAB" width="320"> | <img src="docs/gondolink/05_fm.png" alt="FM" width="320"> |
| Presets and all stations. They have to be read from the radio once. | Tune in steps or scan. |

### Your own music

| | |
|---|---|
| <img src="docs/gondolink/06_nas.png" alt="Music from NAS" width="320"> | <img src="docs/gondolink/07_this_device.png" alt="Music from this device" width="320"> |
| Turn on the media server in your NAS or router. ＋ collects songs in your own list. | Choose files and keep the page open while the music is playing. |

### Podcasts

<img src="docs/gondolink/08_podcasts.png" alt="Podcasts" width="320">

The search uses [fyyd.de](https://fyyd.de). The podcasts built into the radio keep working too.

## Android app

<img src="docs/gondolink/11_phone_audio.png" alt="Phone audio" width="320">

The app shows the same web interface and adds what a browser cannot do. It is optional, everything else works in the
browser as before.

- **Phone audio:** the radio plays what you hear on your phone, for example from a music app. Tap *Send to radio*,
  allow the capture and start your music. The phone itself can stay silent.
- **Finds Gondolink** in your Wi-Fi by itself.
- **Volume keys** control the radio while the app is open.
- **This device** has its buttons on the lock screen.

**Installing**

1. Download [Gondolink.apk](https://github.com/NikolaiRadke/Gondolink/raw/main/App/Gondolink.apk) on your phone and
   open it.
2. Android asks once whether your browser may install apps. Allow it, then tap *Install*.

It needs Android 10 or later and is tested on a Pixel 8a with a Kenwood M-7000S. You can also
[build it yourself](App/README.md#building).

**Good to know**

- The sound arrives about 3 seconds late, also after *pause* or *next song*. So it is not suited for videos.
- The radio shows the station name "Phone", but no titles and covers yet.
- Some apps do not allow their audio to be captured. The radio then stays silent.
- If the radio plays something else for a minute, the app stops sending. If a second phone starts sending, it takes
  over.
- Android asks for the permission to record audio, because capturing the sound of other apps falls under it. The app
  does not use the microphone.
- Nothing is recorded or stored. The app is meant for listening privately at home. Please check whether the terms of
  your music service allow this kind of playback.

## Limits

- **MP3 only** for your own music and stations. The ESP32 passes the music on, it cannot convert it.
- **Gondolink has to be running** for its folder, your stations and your own music. Without it, the radio falls back
  to the second DNS server and shows the manufacturer's directory as usual. The folder returns once Gondolink is
  running again and the menu is reloaded, for example by switching to DAB and back. Tested on a Kenwood M-7000S.
- **Own music on one radio at a time:** internet stations can run on all radios at once. Music from NAS and from this
  device moves to the radio where you start it last, the other one stops.
- Up to 100 stations, 100 podcasts and 500 songs per list.
- Internet radio and podcasts share the same presets on the radio, so podcasts have no ☆.
- Podcasts in M4A or AAC format can be played but not paused.
- The radio does not reveal titles or playing time for CD and USB.
- **For your home network only.** The web interface has no password, and the certificate for the radio is public
  (see [how it works](docs/how-it-works.md)). Never make Gondolink reachable from the internet.

## Changing Gondolink

| Path | Content |
|---|---|
| `Gondolink/Gondolink.ino` | Start, web servers, DNS, power saving |
| `Gondolink/radios.h` | The radios Gondolink knows |
| `Gondolink/nas.h` | Radio control, music from NAS and device, podcasts |
| `Gondolink/antworten.h` | Station directory for the radio, DNS answers |
| `Gondolink/weiter.h` | Passes requests on to the manufacturer's directory |
| `Gondolink/tls.h` | Fast HTTPS server for the radio |
| `Gondolink/wlan.h` | Wi-Fi setup and reset button |
| `Gondolink/web/` | Source of the web pages, texts and pictures |
| `App/` | The Android app, see its [README](App/README.md) |
| `tools/zertifikat.py` | Creates your own certificate |

After changing anything in `Gondolink/web/`, run `python3 Gondolink/web/bauen.py` and upload the sketch again. It
packs the pages into the `.h` files, so never edit those by hand. Comments in the code are in German.

### Adding a language

1. Add a column to every line in `Gondolink/web/sprachen.txt` and raise the number of columns `bauen.py` expects.
2. Add the language to `SPRACHEN` and to `LAND` in `Gondolink/web/teile.txt`.
3. Add it to `SPRACHEN` and `NAS_NAMEN` in `Gondolink/Gondolink.ino` and give it a first station in `STARTSENDER`
   in `Gondolink/antworten.h`. The order must be the same everywhere, and the checks for `5` need the new number.

`bauen.py` reports missing translations.

## 💙 Support Gondolink

Gondolink is free and open source. If you like it, a coffee keeps it going:

[![Ko-fi](https://img.shields.io/badge/Ko--fi-Buy%20me%20a%20coffee-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/nikolairadke)
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsor-DB61A2?logo=github&logoColor=white)](https://github.com/sponsors/NikolaiRadke)

## Credits and license

- **Gondolink:** Nikolai Radke, [monstermaker.de](https://www.monstermaker.de)
- **MP3 encoder of the Android app:** [jump3r](https://repo1.maven.org/maven2/de/sciss/jump3r/1.0.5/), LAME in
  Java (LGPL-2.1-or-later, see [App/lib](App/lib/README.md))
- **Banner lettering:** outlines from [Inter](https://rsms.me/inter/) (SIL Open Font License)
- **Station search and logos:** [Radio Browser](https://www.radio-browser.info)
- **Podcast search:** [fyyd.de](https://fyyd.de)
- **Station directory:** its format was worked out with the help of the notes in
  [fairable](https://github.com/Half-Shot/fairable) (Apache-2.0). No code was used.
- **Radio control:** the names of the radio's settings come from the documentation of
  [fsapi-tools](https://matrixeditor.github.io/fsapi-tools/api/net/nodes.html). No code was used.

Gondolink is licensed under the **GNU General Public License, version 3 or later** (`GPL-3.0-or-later`), see
[LICENSE](LICENSE).

Gondolink is a hobby project and not affiliated with Frontier Smart Technologies, airable, Kenwood or any other
manufacturer. All names belong to their owners.
