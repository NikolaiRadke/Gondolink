# How Gondolink works

Radios with the Frontier chip Venice X fetch their station list from the manufacturer's directory,
`airable.wifiradiofrontier.com`. Gondolink steps in between.

## The way of a station

1. **DNS:** the radio uses Gondolink as its DNS server. Gondolink answers with its own address when asked for
   `airable.wifiradiofrontier.com` and forwards every other question to the DNS server your router announces.
   The radio's second DNS server is the router itself, so the radio keeps working when Gondolink is offline.
2. **HTTPS (port 443):** the radio asks for its directory. Gondolink builds the start page and the folder
   "Gondolink" itself.
3. **Passing on:** whatever Gondolink does not know, it requests from the real directory with the radio's own,
   unchanged login and returns the answer. That is why the built-in stations and podcasts still work. An answer
   with status 403 has to get through as well: it asks the radio to log in again.
4. **HTTP (port 80):** station logos and covers, as PNG with 150 × 150 pixels, and the web interface.
5. The radio then fetches the station directly from the broadcaster. Gondolink is not involved in that.

## Why the certificate is public

The radio insists on HTTPS but accepts a self-signed certificate, so `Gondolink/zertifikat.h` contains a self-made one
including its private key. It protects nothing and is not meant to. If you prefer your own, run
`python3 tools/zertifikat.py` and upload the sketch again.

The radio makes three HTTPS requests in a row before it plays a station. With the usual encryption this takes
about 4.5 seconds on an ESP32. `tls.h` therefore uses a plain RSA key exchange with a short key (1024 bits) and
resumes earlier sessions. If a client rejects the short key twice, the long one (2048 bits) takes over. This is
fine for a home network and nothing else.

## Your own music

To the radio, music from the NAS or from your phone is just another station, an MP3 stream from port 8000.

- **NAS:** the browser talks to the media server through Gondolink (UPnP `Browse` and `Search`) and sends a list
  of songs to the ESP32. The ESP32 fetches the files and passes on the MP3 frames in real time, with about
  3 seconds in advance. It converts JPEG covers to PNG on the way. Progressive and grey JPEGs do not work, the
  fixed picture appears instead.
- **This device:** the browser sends the files to the ESP32, which reads them at the speed of the music. On phones
  the page also plays an inaudible hum. Without it, the browser would stop the page when the screen goes dark.
- **Podcasts:** the radio fetches an episode itself. After a pause or a jump, the ESP32 passes it on from the right
  position, because the radio cannot do that with internet streams.

## The Android app

The app (`App/`) turns the phone into another small radio station. Gondolink itself needs no change for it.

1. **Capture:** Android lets an app record what other apps play (`AudioPlaybackCapture`), once you allow it. Every app
   can forbid this for itself. The recording happens before the volume control, so the phone can be muted.
2. **Station:** the app converts the audio to MP3 (256 kbit/s) and offers it at `http://<phone>:8020/handy.mp3`, only
   while it is sending. Like everything here, this address has no password and is meant for the home network.
3. **Selecting:** the app adds the phone to Gondolink's station list and tells Gondolink to select it, in the same way
   as the web page does. The radio then fetches the stream directly from the phone. It gets 3 seconds in advance,
   which is why the sound is late.

There is one entry for all phones, and it always leads to the phone that started last.

**The interface** is the web page of the ESP32. The app fetches the start page and "This device" itself and appends its
own scripts from `App/assets/`. The page "Phone audio" exists only in the app, which builds it from the header and
player of another page. New functions of the web page therefore appear in the app without an update.

## Remote control

Gondolink controls the radio through FSAPI, the interface on port 80 that the manufacturer's app uses too. The
default PIN is 1234. If your radio has a different one, the web page asks for it.

Measured on a Kenwood M-7000S:

- The radio loads a new station picture only when the station is selected again.
- `play.addPreset` stores the station that is playing. Presets cannot be deleted or moved from outside.
- The radio reveals presets, station lists and menus only while that source is playing. Gondolink keeps the last
  state in flash.
- For FM, a preset holds only the frequency. Gondolink remembers the RDS name it heard there last and shows it below
  the frequency. It is replaced or removed when the preset is played somewhere else.
- While the radio loads more of a long list, it answers `FS_NODE_BLOCKED` for 1 to 2 seconds.
- After switching to internet radio, it starts its last station by itself.
- Name, language and clock settings are the nodes `sys.info.friendlyName`, `sys.lang` and `sys.clock.*`. The choices come
  from the radio's own lists. The info page shows only what the radio knows and reads every change back.

## Inside the ESP32

- **Two cores:** core 1 runs both web servers including encryption, core 0 runs Wi-Fi, DNS and the music.
- **Power saving:** 15 seconds after the last request the radio part of the ESP32 sleeps between the router's
  beacons and the processor runs at 80 instead of 160 MHz.
- **Memory:** one encrypted connection needs about 40 KB, so two at a time are avoided wherever possible.
- **Flash:** `partitions.csv` gives the program 2.25 MB, 64 KB hold the history, 192 KB the current song list, the rest stations and
  pictures. Wi-Fi credentials stay in the ESP32's own memory and never leave it.
- **History:** `verlauf.h` records starts with their reason, Wi-Fi drops and a sign of life every 5 minutes. It survives
  unplugging and covers about three days. The info page shows it, `/verlauf` is the plain text. Gondolink asks
  `pool.ntp.org` for the time.
- **Troubleshooting:** `/zustand` shows restarts, Wi-Fi drops and memory, `/protokoll` the last 48 events (both in
  German). Look through them before you post them in an issue, they contain addresses from your network.
