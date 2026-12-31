#!/bin/bash
# Baut bau/Gondolink.apk ohne Android Studio, siehe README.md in diesem Ordner.
# dalvik-exchange kennt keine Lambdas, deshalb gibt es im Quelltext keine.
set -eo pipefail
cd "$(dirname "$0")"
b=$(mktemp -d); trap 'rm -rf "$b"' EXIT
mkdir -p bau "$b/k" "$b/g" "$b/mp3"

# Die Klassen und Ressourcen von Android 14, gegen die übersetzt wird. Neuere Ausgaben kann aapt nicht lesen
V=14-robolectric-10818077 SUMME=6be2218c6a53fe3c57bc22ebdc723edcb7270a8a6f187545708aa5c0ed813977
ANDROID_JAR=${ANDROID_JAR:-$PWD/bau/android-all-$V.jar}
if [ ! -f "$ANDROID_JAR" ]; then
  echo "Lade android-all (138 MB) ..."
  curl -fsSL -o "$b/android.jar" "${MAVEN:-https://repo1.maven.org/maven2}/org/robolectric/android-all/$V/android-all-$V.jar"
  echo "$SUMME  $b/android.jar" | sha256sum -c --quiet && mv "$b/android.jar" "$ANDROID_JAR"
fi
# Ohne eigenen Schlüssel entsteht einmal einer zum Ausprobieren. Aktualisieren lässt sich die App nur mit demselben Schlüssel
SCHLUESSEL=${SCHLUESSEL:-$PWD/bau/test.jks}
export KENNWORT=${KENNWORT:-gondolink}
[ -f "$SCHLUESSEL" ] || { keytool -genkeypair -keystore "$SCHLUESSEL" -storepass:env KENNWORT -alias gondolink -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Gondolink Test"; }

aapt package -f -m -A assets -J "$b/g" -M AndroidManifest.xml -S res -I "$ANDROID_JAR" -F "$b/roh.apk"
# Vom MP3-Encoder bleibt weg, was es unter Android nicht gibt (javax.sound) und niemand braucht
unzip -q lib/jump3r-1.0.5.jar -d "$b/mp3"
rm -rf "$b"/mp3/de/sciss/jump3r/Main*.class "$b/mp3/de/sciss/jump3r/lowlevel" "$b/mp3/META-INF"
find src "$b/g" -name '*.java' > "$b/quellen"
javac -nowarn -Xlint:none -encoding UTF-8 --release 8 -cp "$ANDROID_JAR:$b/mp3" -d "$b/k" @"$b/quellen"
dalvik-exchange --dex --min-sdk-version=29 --output="$b/classes.dex" "$b/k" "$b/mp3"
(cd "$b" && zip -q roh.apk classes.dex)
zipalign -f 4 "$b/roh.apk" "$b/fertig.apk"
apksigner sign --ks "$SCHLUESSEL" --ks-pass env:KENNWORT --out bau/Gondolink.apk "$b/fertig.apk"
apksigner verify --min-sdk-version 29 bau/Gondolink.apk
rm -f bau/Gondolink.apk.idsig
echo "bau/Gondolink.apk: $(stat -c %s bau/Gondolink.apk) Bytes"
