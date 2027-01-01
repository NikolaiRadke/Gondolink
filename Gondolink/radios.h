// Die Radios, die Gondolink kennt. Ein neues kommt dazu, sobald es einen Sender aus dem Ordner „Gondolink“ spielt.
// Jede Aufgabe hat immer mit genau einem Radio zu tun: radio(). Bei der Webseite ist es das, was dort ausgewählt ist,
// sonst das Radio, das gerade fragt, Musik holt oder einen Auftrag ausführen soll.
#pragma once
#include <map>

// RADIOSENDER = einen Radiosender aus der Liste, QUELLE = DAB, CD ..., PLATZ = Favorit des Radios, EINTRAG = Sender aus dem Menü der Quelle
// FOLGE = die gewählte Podcast-Folge, MERKEN = den laufenden Sender speichern
enum NasArt : uint8_t { ANWAEHLEN, ANHALTEN, RADIOSENDER, QUELLE, AUS, AN, PLATZ, EINTRAG, FOLGE, MERKEN, MENUE, NOCHMAL };
struct NasAuftrag { NasArt art; uint32_t lauf; int id, quelle, platz; };  // platz = danach auf diesem Platz am Radio speichern, -1 = nein

struct RadioStand {                   // alles unter nasSperre
  int nr = 0;                         // 1, 2, 3 ..., 0 = dieser Platz ist frei
  std::string ip, pin = "1234", name;
  std::string kennung;                // die hat jedes Radio nur einmal, daran erkennt ihn Gondolink mit einer neuen Adresse. Leer = nennt es nicht
  bool pruefen = true; uint32_t pruefenAb = 0;  // Name und Kennung nachsehen
  NasAuftrag auftrag; uint32_t wartet = 0;      // der nächste Auftrag und wann er dran ist (der Reihe nach), 0 = keiner
  bool waehltMusik = false;           // nasSteuerung wählt gerade die eigene Musik an
  uint32_t verloren = 0;              // da hat ein anderes Radio die eigene Musik übernommen
  uint32_t verbindungen = 0;          // zählt, wie oft es die eigene Musik geholt hat
  uint32_t abrufe = 0; int abrufId = 0;  // Sender, die es zum Spielen abgerufen hat
  int letzterSender = 0, gemerkterSender = -1;  // davon der letzte, der nicht die eigene Musik war, und was davon im Flash steht
  bool fremderSender = false;         // zuletzt spielte ein Sender aus dem Menü des Herstellers
  std::string fremderName;
  std::string menueArten;             // je Eintrag der letzten Liste des Herstellers s = Sender oder Folge, o = Ordner, liest weiter.h beim Durchreichen mit
  size_t menueStueck = 0;             // so viele Einträge hatte ihr erstes Stück, falls es noch weitere gibt (?p=2 ...)
  std::string menueWahl, menueName;   // für MENUE: Nummern vom Hauptmenü bis zum Eintrag, mit Punkt getrennt, und wie er heißt
  std::string menueLief;              // Quelle, Weg und Name des Senders, der zuletzt aus dem Menü gestartet wurde
  std::string menueOrt = "-";         // Quelle und Weg des Ordners, der gerade offen ist, - = bei den eigenen Sendern, ? = unbekannt
  int ersatzSender = 0;               // den bekommt das Radio beim Umschalten statt seines letzten Senders, den es von selbst laden will
  uint32_t umgeschaltet = 0;          // wann zuletzt eine Quelle gewählt wurde
  std::string meldung;
  uint32_t stumm = 0;                 // seit wann es nicht antwortet, 0 = es antwortet
  bool tonAus = false;
  int irNummer = -1;                  // Nummer der Quelle Internetradio, -1 = noch nicht gefragt
  int ukwNummer = -1;                 // ebenso UKW, -2 = hat dieses Radio nicht
  std::string stufen, ukwBereich;     // Zahl der Lautstärken und Frequenzbereich, ändern sich nie
  std::string geraet = "\t", quellen, kann;  // für startAngaben
  bool neuLesen = false;              // Name oder Sprache geändert, dann heißen auch die Quellen anders
  uint32_t ukwJetzt = 0, ukwSeit = 0; bool ukwFertig = false;  // für ukwNameMerken
};
struct Radio : RadioStand {
  std::atomic<uint32_t> lauf{1};      // zählt die Aufträge für dieses Radio
  std::timed_mutex fragen;            // ihm immer nur eine Frage zur Zeit stellen
  std::timed_mutex menue;             // es hat nur ein Menü, deshalb darf darin immer nur einer blättern
  void leeren() { static_cast<RadioStand&>(*this) = {}; lauf++; }
};
Radio radios[8], unbekannt;           // unbekannt: etwas im Heimnetz fragt wie ein Radio, hat aber noch nichts gespielt
Radio* gewaehlt = radios;             // das Radio für alle, die auf der Webseite nichts ausgewählt haben
thread_local Radio* meinRadio = nullptr;
inline Radio* radio() { return meinRadio ? meinRadio : gewaehlt; }

// Die drei folgenden suchen ein Radio, Aufrufer hält nasSperre
Radio* radioNummer(int nr) { for (auto& r : radios) if (nr && r.nr == nr) return &r; return nullptr; }
Radio* radioMitIp(const std::string& ip) { for (auto& r : radios) if (r.nr && r.ip == ip && !ip.empty()) return &r; return nullptr; }
int radiosZahl() { return std::count_if(std::begin(radios), std::end(radios), [](const Radio& r) { return r.nr > 0; }); }

// Je Radio eigene Dateien. Die des ersten heißen wie früher, als es nur eines gab
std::string radioDatei(const std::string& name) { int nr = radio()->nr; return "/" + name + (nr > 1 ? "_" + std::to_string(nr) : "") + ".txt"; }
std::string senderSchluessel(int nr) { return nr > 1 ? "letzter" + std::to_string(nr) : "letzter"; }

// /radios.txt: Nummer des gewählten Radios, dann je Zeile Nummer, Adresse, PIN, Kennung und Name
const char* const RADIOS_DATEI = "/radios.txt";
// Geschrieben wird nebenbei in loop(), denn das Dateisystem braucht dafür manchmal lange, und das Radio wartet auf seine Antwort
volatile bool radiosUngespeichert = false;
std::vector<int> radiosWeg;  // entfernte Radios, deren Dateien noch da sind, unter nasSperre
void radiosSpeichern() { radiosUngespeichert = true; }
void radiosNachspeichern() {
  if (!radiosUngespeichert) return;
  radiosUngespeichert = false;
  std::string t; std::vector<int> entfernt;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    entfernt.swap(radiosWeg);
    t = std::to_string(gewaehlt->nr) + "\n";
    for (auto& r : radios) if (r.nr) t += std::to_string(r.nr) + "\t" + r.ip + "\t" + r.pin + "\t" + r.kennung + "\t" + r.name + "\n";
  }
  if (t != dateiLesen(RADIOS_DATEI) && !dateiSchreiben(RADIOS_DATEI, t)) radiosUngespeichert = true;
  for (int nr : entfernt) {
    std::vector<std::string> weg; std::string ende = nr > 1 ? "_" + std::to_string(nr) + ".txt" : ".txt";
    File ordner = LittleFS.open("/");
    while (File f = ordner.openNextFile()) {
      std::string n = f.name(); size_t k = n.size() - std::min(n.size(), ende.size());
      if ((!n.compare(0, 6, "liste_") || !n.compare(0, 8, "ukwnamen")) && n.substr(k) == ende && (nr > 1 || n.find('_', 6) == std::string::npos)) weg.push_back("/" + n);
    }
    ordner.close();
    for (auto& n : weg) LittleFS.remove(n.c_str());
    Preferences p; if (p.begin("gondolink", false)) { p.remove(senderSchluessel(nr).c_str()); p.end(); }
  }
}
void radiosLaden() {
  std::string t = dateiLesen(RADIOS_DATEI), alt = dateiLesen("/radio.txt");
  std::lock_guard<std::mutex> s(nasSperre);
  size_t i = t.find('\n');
  for (auto& r : radios) {
    if (i == std::string::npos || i + 1 >= t.size()) break;
    size_t e = std::min(t.find('\n', i + 1), t.size()); std::string f[5]; int k = 0;
    while (++i < e) if (t[i] == '\t' && k < 4) k++; else f[k] += t[i];
    r.nr = atoi(f[0].c_str()); r.ip = f[1]; r.pin = f[2]; r.kennung = f[3]; r.name = f[4];
  }
  if (t.empty() && (i = alt.find('\n')) != std::string::npos && i) {  // von einer früheren Fassung, die nur ein Radio kannte
    radios[0].nr = 1; radios[0].ip = alt.substr(0, i); radios[0].pin = alt.substr(i + 1, alt.find('\n', i + 1) - i - 1);
  }
  if (Radio* r = radioNummer(atoi(t.c_str()))) gewaehlt = r;
}
// Ein Radio mit dieser Adresse, notfalls neu. nullptr = alle Plätze sind belegt
Radio* radioAnlegen(const std::string& ip) {
  Radio* r = nullptr;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    if (Radio* da = radioMitIp(ip)) return da;
    int nr = 0;
    for (auto& x : radios) { nr = std::max(nr, x.nr); if (!x.nr && !r) r = &x; }
    if (!r) return nullptr;
    r->leeren(); r->nr = nr + 1; r->ip = ip; r->pruefenAb = millis() + 10000;  // erst soll es in Ruhe spielen
    if (!nr) gewaehlt = r;
  }
  merken("Neues Radio %d: %s", r->nr, ip.c_str());
  radiosSpeichern();
  return r;
}
// false = das Radio ist gerade beschäftigt
bool radioEntfernen(Radio& r) {
  r.lauf++;  // ein laufender Auftrag gibt auf
  std::unique_lock<std::timed_mutex> m(r.menue, std::defer_lock);
  if (!m.try_lock_for(std::chrono::seconds(5))) return false;
  int nr;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    nr = r.nr; r.leeren(); if (nr) radiosWeg.push_back(nr);
    if (gewaehlt == &r) { gewaehlt = radios; for (auto& x : radios) if (x.nr) { gewaehlt = &x; break; } }
  }
  if (!nr) return true;
  merken("Radio %d entfernt", nr);
  radiosSpeichern();
  return true;
}
// Die Adressen sind neu verteilt: Was Gondolink sich dauerhaft merkt, wandert zur anderen Adresse. Aufrufer hält nasSperre
void radioTauschen(Radio& a, Radio& b) {
  std::swap(a.nr, b.nr); std::swap(a.pin, b.pin); std::swap(a.kennung, b.kennung); std::swap(a.name, b.name); std::swap(a.letzterSender, b.letzterSender);
  a.gemerkterSender = b.gemerkterSender = -1; a.neuLesen = b.neuLesen = true;
  gewaehlt = gewaehlt == &a ? &b : gewaehlt == &b ? &a : gewaehlt;
}
std::string gegenstelle(int fd) {
  sockaddr_storage a; socklen_t l = sizeof(a);
  if (getpeername(fd, (sockaddr*)&a, &l)) return "";
  uint8_t* p = a.ss_family == AF_INET ? (uint8_t*)&((sockaddr_in*)&a)->sin_addr : (uint8_t*)&((sockaddr_in6*)&a)->sin6_addr + 12;
  return IPAddress(p[0], p[1], p[2], p[3]).toString().c_str();
}
// Für die Webseite: je Zeile Nummer, Name, Adresse und 1 = dieses steuert sie gerade
std::string radiosText() {
  std::lock_guard<std::mutex> s(nasSperre);
  std::map<int, std::string> zeilen; std::string t;
  for (auto& r : radios) if (r.nr) zeilen[r.nr] = std::to_string(r.nr) + "\t" + r.name + "\t" + r.ip + "\t" + (&r == radio() ? "1" : "0") + "\n";
  for (auto& z : zeilen) t += z.second;
  return t;
}
// Welches Radio steuert dieser Browser? Er schickt seine Auswahl als Cookie mit. Die Android-App schickt einen Teil ihrer Befehle ohne,
// dann zählt, was zuletzt von derselben Adresse kam, und sonst, was überhaupt zuletzt ausgewählt wurde.
Radio* radioDesBrowsers(httpd_req_t* r) {
  static struct { std::string ip; int nr; } zuletzt[8]; static unsigned naechster = 0;  // nur der Webserver ist hier
  char w[8]; size_t n = sizeof(w); int nr = httpd_req_get_cookie_val(r, "radio", w, &n) == ESP_OK ? atoi(w) : 0;
  if (radiosZahl() < 2) return gewaehlt;
  std::string ip = gegenstelle(httpd_req_to_sockfd(r));
  auto* z = std::find_if(std::begin(zuletzt), std::end(zuletzt), [&](auto& z) { return z.ip == ip; });
  if (!nr && z != std::end(zuletzt)) nr = z->nr;
  std::lock_guard<std::mutex> s(nasSperre);
  Radio* da = radioNummer(nr);
  if (!da) return gewaehlt;
  if (z == std::end(zuletzt)) { z = &zuletzt[naechster++ % 8]; z->ip = ip; }
  z->nr = nr;
  return da;
}
