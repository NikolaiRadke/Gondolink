#!/usr/bin/env python3
"""Erzeugt Gondolink/zertifikat.h mit neuen, selbst unterschriebenen Zertifikaten.

Aufruf: python3 tools/zertifikat.py, danach den Sketch neu hochladen. Braucht openssl.
Nötig ist das nicht, das Radio nimmt auch das öffentliche Zertifikat aus dem Repository an. Wer einen eigenen Schlüssel will, bekommt ihn so.
"""
import os, subprocess, tempfile

NAME = "airable.wifiradiofrontier.com"  # danach fragt das Radio
ZIEL = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "Gondolink", "zertifikat.h")


def paar(bits):
    with tempfile.TemporaryDirectory() as o:
        k, z = os.path.join(o, "k"), os.path.join(o, "z")
        subprocess.run(["openssl", "req", "-x509", "-newkey", f"rsa:{bits}", "-sha256", "-days", "7300", "-nodes",
                        "-subj", f"/CN={NAME}", "-keyout", k, "-out", z], check=True, stderr=subprocess.DEVNULL)
        return open(z).read(), open(k).read()


text = """// Selbst erstellte Zertifikate, nur fürs Heimnetz. Diese Schlüssel sind öffentlich und schützen nichts,
// das Radio nimmt ein selbst erstelltes Zertifikat an. Eigene erzeugt tools/zertifikat.py
#pragma once
"""
for bits, ende, hinweis in ((2048, "", ""), (1024, "_KURZ", "// Dasselbe mit kurzem Schlüssel, damit das Radio schneller seine Antwort hat\n")):
    zert, schluessel = paar(bits)
    text += f'{hinweis}const char ZERTIFIKAT{ende}[] = R"({zert})";\nconst char SCHLUESSEL{ende}[] = R"({schluessel})";\n'
with open(ZIEL, "w", encoding="utf-8") as f:
    f.write(text)
print("Neu:", ZIEL)
