// Verlauf für die Fehlersuche: wann Gondolink lief, warum er neu startete und wann das WLAN weg war. Übersteht auch das Ausstecken.
// Liegt in der Partition „verlauf“ als Ring: Ist sie voll, verschwinden die ältesten Einträge. Bei einem Lebenszeichen
// alle 5 Minuten reicht das für gut drei Tage. Zu sehen unter /verlauf und auf der Infoseite.
#pragma once
#include <esp_partition.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

class Verlauf {
  enum Art : uint8_t { START = 1, LEBEN, MELDUNG };
  struct Eintrag {
    uint32_t wiederholt = 0xFFFFFFFF;  // je gleichem Start hintereinander wird ein Bit gelöscht, das geht im Flash ohne neu zu schreiben
    uint32_t nummer = 0, sekunden = 0, uhr = 0;  // Sekunden seit dem Start, Uhrzeit (UTC) oder 0
    uint16_t pruef = 0;
    uint8_t art = 0, frei = 0, kleinster = 0;  // Speicher in KB
    int8_t empfang = 0;  // dBm, 0 = im eigenen WLAN
    char text[42] = {};
    uint16_t summe() const { Eintrag e = *this; e.pruef = 0; return esp_rom_crc32_le(0, (const uint8_t*)&e + 4, sizeof(e) - 4); }
  };
  static_assert(sizeof(Eintrag) == 64, "Die Einträge müssen glatt in einen Sektor passen");
  static const uint32_t SEKTOR = 4096, JE_SEKTOR = SEKTOR / sizeof(Eintrag);
  const esp_partition_t* p = nullptr;
  std::mutex sperre;
  uint32_t zahl = 0, naechster = 0, nummer = 1;  // Plätze insgesamt, nächster Platz, nächste Nummer
  Eintrag letzter;

  struct Block { uint32_t nr = 0xFFFFFFFF; Eintrag e[16]; };  // jedes Lesen hält kurz beide Kerne an, daher 16 Einträge auf einmal
  bool lesen(uint32_t i, Block& b, Eintrag& e) {
    if (i / 16 != b.nr) { b.nr = i / 16; if (esp_partition_read(p, b.nr * sizeof(b.e), b.e, sizeof(b.e))) { b.nr = 0xFFFFFFFF; return false; } }
    e = b.e[i % 16]; return e.art && e.pruef == e.summe();
  }
  bool leer(uint32_t i) {
    uint8_t t[sizeof(Eintrag)];
    return !esp_partition_read(p, i * sizeof(t), t, sizeof(t)) && std::all_of(t, t + sizeof(t), [](uint8_t b) { return b == 0xFF; });
  }
  void schreiben(Eintrag& e) {
    if (!p) return;
    e.nummer = nummer++; e.sekunden = esp_timer_get_time() / 1000000;
    time_t t = time(nullptr); e.uhr = t > 1700000000 ? t : 0;
    e.frei = std::min<size_t>(255, heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024);
    e.kleinster = std::min<size_t>(255, heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT) / 1024);
    e.pruef = e.summe();
    // Ging beim Schreiben der Strom aus, ist der Platz angefangen: dann im nächsten Sektor weiter
    if (naechster % JE_SEKTOR && !leer(naechster)) naechster = (naechster / JE_SEKTOR + 1) * JE_SEKTOR % zahl;
    if (naechster % JE_SEKTOR == 0 && esp_partition_erase_range(p, naechster * sizeof(e), SEKTOR)) return;
    esp_partition_write(p, naechster * sizeof(e), &e, sizeof(e));
    naechster = (naechster + 1) % zahl; letzter = e;
  }

 public:
  // Gleich am Anfang von setup(): sucht das Ende des Verlaufs und trägt den Start ein
  void beginnen(const char* grund) {
    std::lock_guard<std::mutex> s(sperre);
    p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x41, "verlauf");
    if (!p) return;
    zahl = p->size / SEKTOR * JE_SEKTOR;
    Eintrag e; Block b;
    for (uint32_t i = 0; i < zahl; i++) if (lesen(i, b, e) && e.nummer >= nummer) { nummer = e.nummer + 1; naechster = (i + 1) % zahl; letzter = e; }
    if (letzter.art == START && letzter.wiederholt && !strcmp(letzter.text, grund)) {  // startet immer wieder, etwa bei schwachem Netzteil
      letzter.wiederholt &= letzter.wiederholt - 1;
      esp_partition_write(p, (naechster + zahl - 1) % zahl * sizeof(e), &letzter.wiederholt, sizeof(letzter.wiederholt));
      return;
    }
    Eintrag neu; neu.art = START; strlcpy(neu.text, grund, sizeof(neu.text));
    schreiben(neu);
  }
  void melden(const char* form, ...) {
    Eintrag e; e.art = MELDUNG;
    va_list w; va_start(w, form); vsnprintf(e.text, sizeof(e.text), form, w); va_end(w);
    std::lock_guard<std::mutex> s(sperre);
    schreiben(e);
  }
  // Immer wieder aufrufen, schreibt nach einer Minute und dann alle 5. Empfang 0 = im eigenen WLAN
  void lebenszeichen(int empfang) {
    static uint32_t faellig = 60;
    uint32_t jetzt = esp_timer_get_time() / 1000000;
    if (jetzt < faellig) return;
    faellig = jetzt + 300;
    Eintrag e; e.art = LEBEN; e.empfang = empfang;
    std::lock_guard<std::mutex> s(sperre);
    schreiben(e);
  }
  void loeschen() {
    std::lock_guard<std::mutex> s(sperre);
    if (p) esp_partition_erase_range(p, 0, p->size);
    naechster = 0;
  }

  // Neuestes zuerst, je Zeile Uhrzeit (oder -), Sekunden seit dem Start und Text. Lebenszeichen hintereinander werden eine Zeile.
  template <class F> void ausgeben(F raus) {
    Block b; Eintrag e, l; l.art = 0;  // l = jüngstes Lebenszeichen der laufenden Reihe
    uint32_t vorher = 0xFFFFFFFF, juenger = 0xFFFFFFFF, start = 0, ab = 0, platz;
    int von = 0, bis = 0, frei = 0;
    { std::lock_guard<std::mutex> s(sperre); platz = naechster; }
    auto zeile = [&](const Eintrag& z, const char* text) {
      char t[160], uhr[24] = "-"; time_t u = z.uhr ? z.uhr : start ? start + z.sekunden : 0; tm d;
      if (u) strftime(uhr, sizeof(uhr), "%Y-%m-%dT%H:%M:%SZ", gmtime_r(&u, &d));
      snprintf(t, sizeof(t), "%s\t%lu\t%s\n", uhr, (unsigned long)z.sekunden, text);
      raus(t);
    };
    auto reihe = [&] {
      if (!l.art) return;
      char t[120]; unsigned long min = (l.sekunden - ab) / 60;
      if (von) snprintf(t, sizeof(t), "Lief %lu min ohne Auffälligkeit, Empfang %d bis %d dBm, freier Speicher mindestens %d KB", min, von, bis, frei);
      else snprintf(t, sizeof(t), "Lief %lu min im eigenen WLAN, Heimnetz nicht erreichbar", min);
      zeile(l, t); l.art = 0;
    };
    for (uint32_t i = 0; i < zahl; i++) {
      {
        std::lock_guard<std::mutex> s(sperre);
        if (!lesen((platz + zahl - 1 - i) % zahl, b, e) || e.nummer >= vorher) continue;  // leer, angefangen oder gerade überschrieben
      }
      vorher = e.nummer;
      if (e.sekunden > juenger) { reihe(); start = 0; }  // gehört zu einem früheren Start, dessen Nachfolger hier fehlt
      juenger = e.sekunden;
      if (e.uhr && !start) start = e.uhr - e.sekunden;  // die Uhr geht erst etwas nach dem Start, frühere Einträge werden zurückgerechnet
      if (e.art == LEBEN) {
        if (!l.art) { l = e; von = bis = e.empfang; frei = e.kleinster; }
        ab = e.sekunden; von = std::min<int>(von, e.empfang); bis = std::max<int>(bis, e.empfang); frei = std::min<int>(frei, e.kleinster);
        continue;
      }
      if (l.art) { ab = e.sekunden; reihe(); }
      if (e.art == START) {
        char t[90]; int oft = 33 - __builtin_popcount(e.wiederholt);
        if (oft > 1) snprintf(t, sizeof(t), "Start: %s, %d mal hintereinander", e.text, oft); else snprintf(t, sizeof(t), "Start: %s", e.text);
        zeile(e, t); start = 0; juenger = 0xFFFFFFFF;
      } else zeile(e, e.text);
    }
    reihe();
  }
};
Verlauf verlauf;
