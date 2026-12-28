#!/usr/bin/env python3
"""Baut aus den Dateien in diesem Ordner die gepackten Webseiten und Bilder für den Sketch.

Aufruf nach jeder Änderung: python3 web/bauen.py, danach den Sketch neu hochladen.
Die Versionsnummer steht in teile.txt unter VERSION.
Texte stehen im Quelltext auf Deutsch, die Übersetzungen in sprachen.txt.
"""
import gzip, hashlib, json, os, re, sys

HIER = os.path.dirname(os.path.abspath(__file__))
ZIEL = os.path.dirname(HIER)
# Quelle, Datei im Sketch, Name, Abschnitte des Wörterbuchs, die immer dabei sind
SEITEN = [("start.html", "start.h", "START", ()), ("sender.html", "seite.h", "SEITE", ()),
          ("musik.html", "musik.h", "MUSIK", ()), ("geraet.html", "geraet.h", "GERAET", ()),
          ("quelle.html", "quelle.h", "QUELLENSEITE", ()), ("podcast.html", "podcast.h", "PODCAST", ()), ("info.html", "ueber.h", "UEBER", ("info",)), ("einrichten.html", "einrichten.h", "EINRICHTUNG", ("einrichten",))]
fehler = []


def lesen(name):
    with open(os.path.join(HIER, name), encoding="utf-8") as f:
        return f.read()


def schreiben(name, kopf, felder):
    with open(os.path.join(ZIEL, name), "w", encoding="utf-8") as f:
        f.write(f"// {kopf}. Erzeugt von web/bauen.py, nicht von Hand ändern\n#pragma once\n#include <stdint.h>\n")
        for feld, daten in felder:
            f.write(f"const uint8_t {feld}[] = {{{','.join(map(str, daten))}}};\n")


def packen(text):
    text = re.sub(r"(?m)^\s*// .*\n|  // .*$", "", text)  # Erklärungen im Skript braucht der Browser nicht
    return gzip.compress(text.encode(), 9, mtime=0)


worte, abschnitt = {}, ""
for nr, zeile in enumerate(lesen("sprachen.txt").splitlines(), 1):
    if m := re.fullmatch(r"\[(\w*)\]", zeile):
        abschnitt = m[1]
    elif zeile and not zeile.startswith("#"):
        teile = [t.strip() for t in zeile.split(" | ")]
        if len(teile) != 5 or not all(teile) or len({t.count("{}") for t in teile}) > 1 or teile[0] in worte:
            fehler.append(f"sprachen.txt Zeile {nr} stimmt nicht: {zeile}")
        else:
            worte[teile[0]] = (abschnitt, teile[1:])

teile = {t.split("\n", 1)[0]: t.split("\n", 1)[1].rstrip("\n") for t in lesen("teile.txt").split("\n=== ")[1:]}
benutzt = set()
def vorkommend(text, immer=()):  # Kurze Wörter wie „an“ kämen überall vor, daher müssen Anführungszeichen oder Klammern darum stehen
    return {t: w for t, (a, w) in worte.items() if a in immer or not a and re.search(r"[>'\"]\s*" + re.escape(t) + r"\s*[<'\"]", text)}


def alsJson(w):
    return json.dumps(w, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")


# Was alle Seiten brauchen, liegt nur einmal im ESP32. Der Browser merkt es sich, STAND in der Adresse holt nach einer Änderung das neue.
stil = teile["CSS"] + "\n" + teile["LAUT_CSS"] + "\n"
skript = "\n".join(teile[t] for t in ("JS", "LAUT_JS", "QUELLEN_JS", "BILD_JS")) + "\n"
ueberall = vorkommend(skript + teile["KOPF"] + teile["MARKE"] + teile["FUSS_HTML"], ("radio",))
benutzt |= set(ueberall)
for t in re.findall(r"\b_\('((?:[^'\\]|\\.)*)'", skript):
    if t not in worte:
        fehler.append(f"teile.txt: Übersetzung fehlt: {t}")
skript = skript.replace("@@WORTE@@", alsJson(ueberall))
teile["STAND"] = hashlib.sha256((stil + skript).encode()).hexdigest()[:8]
schreiben("gemeinsam.h", "Stil und Skript für alle Webseiten aus web/teile.txt, mit gzip gepackt", [("GEMEINSAM_CSS", packen(stil)), ("GEMEINSAM_JS", packen(skript))])
print(f"gemeinsam: gepackt {len(packen(stil)) + len(packen(skript))}, {len(ueberall)} Texte")
for quelle, datei, name, immer in SEITEN:
    text = lesen(quelle)
    for _ in range(2):
        text = re.sub(r"@@(\w+)@@", lambda m: m[0] if m[1] == "WORTE" else teile[m[1]], text)
    for t in re.findall(r"\b_\('((?:[^'\\]|\\.)*)'", text):
        if t not in worte:
            fehler.append(f"{quelle}: Übersetzung fehlt: {t}")
    for t in re.findall(r">([^<>{}]*[A-Za-zÄÖÜäöü]{3}[^<>{}]*)<", text.split("<script>")[0].split("</head>")[1]):
        if t.strip() not in worte and t.strip() not in ("Gondolink", "Your Music. Your Radio. Senza limiti.", "NAS", "Radio") and not re.fullmatch(r"[\w-]+(\.[\w-]+)+[\w/-]*", t.strip()):  # Netzadressen bleiben
            fehler.append(f"{quelle}: Übersetzung fehlt: {t.strip()}")
    dabei = {t: w for t, w in vorkommend(text, immer).items() if quelle == "einrichten.html" or t not in ueberall}
    benutzt |= set(dabei)
    text = text.replace("@@WORTE@@", alsJson(dabei))
    gepackt = packen(text)
    schreiben(datei, f"Webseite aus web/{quelle}, mit gzip gepackt", [(name, gepackt)])
    print(f"{quelle}: {len(text.encode())} Bytes, gepackt {len(gepackt)}, {len(dabei)} Texte")
for t in worte.keys() - benutzt:
    fehler.append(f"sprachen.txt: wird nirgends benutzt: {t}")


def png(name):  # nur das Bild selbst, Zusatzangaben kosten Platz im ESP32
    with open(os.path.join(HIER, name), "rb") as f:
        t = f.read()
    r, i = t[:8], 8
    while i < len(t):
        n = 12 + int.from_bytes(t[i:i + 4], "big")
        if t[i + 4:i + 8] in (b"IHDR", b"PLTE", b"IDAT", b"IEND"):
            r += t[i:i + n]
        i += n
    return r


schreiben("bild.h", "Bilder fürs Radio (PNG, 150 x 150, RGB), Symbol für Browser und Startbildschirm (PNG, 192 x 192) und für die Webseiten (SVG, gepackt)",
          [("BILD", png("symbol.png")), ("NAS_BILD", png("nas.png")), ("ICON", png("icon.png")), ("SYMBOL", packen(re.sub(r"<metadata>.*?</metadata>\s*|\s+xmlns:c2pa=\"[^\"]*\"", "", lesen("symbol.svg"), flags=re.S)))])
print("\n".join(fehler) or "Alles übersetzt.")
sys.exit(bool(fehler))
