# The Android app

Shows the web interface of Gondolink and adds what a browser cannot do. What it offers is described in the
[main README](../README.md#android-app), how it works in [how it works](../docs/how-it-works.md#the-android-app).

## Installing

[`Gondolink.apk`](Gondolink.apk) is the ready-made app, version 0.2. How to install it is described in the
[main README](../README.md#android-app).

- SHA-256 of the file: `3a90ee7ec70e939a6697bcc47669ee8ce4b25cb8362759de29bd170e5a573787`
- SHA-256 of the signing certificate: `8017a9b1201189df021830e8699a6728f6838f0e3eb12a1315e232c28c46886a`

## Building

Android Studio is not needed. On Debian and Ubuntu:

    sudo apt install default-jdk-headless aapt apksigner zipalign dalvik-exchange curl unzip zip
    App/bauen.sh

The first run downloads the Android 14 classes (138 MB, `org.robolectric:android-all` from Maven Central) and
creates a test key, both in `App/bau/`. The result is `App/bau/Gondolink.apk`. To install it over
the ready-made app, uninstall that one first, because the keys differ.

| Variable | Meaning |
|---|---|
| `SCHLUESSEL`, `KENNWORT` | Your own keystore and its password. Android only updates an app that was signed with the same key |
| `ANDROID_JAR` | The Android classes, if you already have them |
| `MAVEN` | Another Maven mirror |

## Files

| Path | Content |
|---|---|
| `src/.../Haupt.java` | The window: web interface, search for Gondolink, volume keys, file selection, permissions |
| `src/.../Dienst.java` | Captures the audio of other apps and sends it |
| `src/.../Strom.java`, `Mp3.java` | The phone as a small internet radio station |
| `src/.../Gondolink.java` | Talks to Gondolink and adds to its pages |
| `src/.../Wach.java` | Keeps "This device" playing when the screen is dark |
| `assets/` | The tile and page "Phone audio" with its texts |
| `res/values*/texte.xml` | Texts of the app itself, one file per language |
| `Gondolink.apk` | The ready-made app |
| `lib/` | The MP3 encoder and its license |

Comments in the code are in German.
