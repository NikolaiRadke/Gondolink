// Musik von einem Mediaserver (UPnP/DLNA) im Heimnetz als eigener Sender am Radio.
// Die Webseite /musik blättert im Mediaserver und legt die Liste der Lieder im Flash ab. Zwei Aufgaben auf Kern 0:
// nasSender schickt die MP3-Daten in Echtzeit an das Radio, nasSteuerung wählt den Sender am Radio an.
// Lieder können auch von dem Gerät kommen, auf dem die Webseite /geraet offen ist (Abschnitt „Strom“).
// Das Radio holt ein neues Bild nur beim Anwählen. Deshalb wird neu angewählt, wenn das Cover wechselt.
#pragma once
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <esp_partition.h>
#include <esp_rom_crc.h>
#include <rom/tjpgd.h>

const uint16_t NAS_PORT = 8000;
const int NAS_VORLAUF = 3000;       // so viele Millisekunden Musik liegen beim Radio auf Vorrat
const int NAS_ANLAUF = 2200;        // so spät fängt das Radio an zu spielen, am M-7000S waren es nach Gehör 2 Sekunden. Lieber etwas doppelt als eine Lücke
const int NAS_METAABSTAND = 16000;
const size_t NAS_HOECHSTENS = 500;  // Lieder in der Liste

struct Lied { std::string url, titel, cover; };
struct Cover {
  int nr = -1; uint32_t nummer = 0; std::string url;  // nummer = Prüfsumme des Bildes, 0 = keins
  std::shared_ptr<std::string> daten;                 // das JPEG selbst, wenn es nicht im Netz liegt
};

std::mutex nasSperre;                 // schützt alles bis zur Leerzeile
std::vector<uint32_t> nasStellen;     // Anfang jedes Lieds in der Liste
int nasNr = 0;
struct Ort { uint32_t ab = 0, ton = 0, ganz = 0, dauer = 0; bool fest = false; } nasOrt;  // im Lied nasNr: gehört bis Byte ab, die Musik geht von ton bis ganz und dauert so viele ms
int nasWieder = 0;                    // Wiederholen: 1 = die ganze Liste, 2 = ein Lied
bool nasSprung = false;               // nasOrt.ab hat jemand auf der Webseite verstellt
bool nasLaeuft = false, nasStopp = false;
Cover nasJetzt, nasNaechstes;
#include "radios.h"
Radio* nasRadio = radios;             // dort spielt die Liste oder hat zuletzt gespielt
Radio* folgeRadio = radios;           // ebenso die Podcast-Folge
// Musik aus dem ESP32 bekommt immer nur ein Radio. Die Folge gehört dazu, sobald er sie nach einer Pause selbst schickt
Radio* stromRadio = nullptr;          // dieses, nullptr = seit dem Start noch keins
Radio* nasHoert = nullptr;            // und so lange es wirklich zuhört

TaskHandle_t nasSteuert = nullptr;     // die Aufgabe nasSteuerung
struct NasWechsel { Radio* radio; uint32_t lauf; int nr; uint32_t zeit; };  // Coverwechsel am Liedende, nr -1 = Ende der Liste
QueueHandle_t nasWechsel;
volatile int nasVorbereiten = -1;     // von diesem Lied schon das Cover prüfen
volatile bool nasWechselOffen = false;

bool folgeNeu = true;                 // die gewählte Folge hat das Radio noch nicht bekommen
// Das Radio holt eine Folge selbst beim Anbieter, kann sie aber nicht mittendrin beginnen. Nach einer Pause oder einem Sprung (folgeAb)
// schickt sie deshalb der ESP32 weiter. folgeHier ist gesetzt, sobald er weiß, bei welchem Byte es losgeht. Alles unter nasSperre.
Ort folgeOrt; uint32_t folgeMs = 0;   // folgeMs = zuletzt gehörte Stelle, solange das Radio selbst abspielt
bool folgeAb = false, folgeLaeuft = false;
void folgeVorn() { folgeOrt = {}; folgeMs = 0; folgeAb = folgeHier = false; }

void nasWaehlen(int nr) { nasNr = nr; nasOrt = {}; }  // Aufrufer hält nasSperre
void nasSagen(const std::string& t) { merken("NAS: %s", t.c_str()); std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = t; }

// Die Liste liegt in einem eigenen Flash-Bereich (partitions.csv). Als Datei neben den Logos dauerte das Ablegen
// von Mal zu Mal länger, weil das Dateisystem dabei aufräumt. Am Anfang stehen Marke und Länge, sie kommen zuletzt.
struct ListenSpeicher {
  static const uint32_t MARKE = 0x4E415331, KOPF = 16, SEKTOR = 4096;
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "lieder");
  uint32_t ort = KOPF, geloescht = 0;
  size_t platz() { return p ? p->size - KOPF : 0; }
  bool schreiben(const void* d, size_t n) {
    if (!p || ort + n > p->size) return false;
    for (; geloescht <= ort + n && geloescht < p->size; geloescht += SEKTOR) if (esp_partition_erase_range(p, geloescht, SEKTOR)) return false;
    if (esp_partition_write(p, ort, d, n)) return false;
    ort += n; return true;
  }
  bool abschliessen() { uint32_t k[2] = {MARKE, ort - KOPF}; return !esp_partition_write(p, 0, k, sizeof(k)); }
  // Hängt später noch etwas an. Dahinter ist der Flash gelöscht (0xFF, das kommt in Texten nicht vor), daran erkennt laenge() das Ende
  bool weiter(uint32_t ab) {
    uint8_t b; ort = KOPF + ab; geloescht = (ort / SEKTOR + 1) * SEKTOR;
    return p && ort < p->size && !esp_partition_read(p, ort, &b, 1) && b == 0xFF;
  }
  void loeschen() { if (p) esp_partition_erase_range(p, 0, SEKTOR); }
  uint32_t laenge() {
    uint32_t k[2]; uint8_t t[512];
    if (!p || esp_partition_read(p, 0, k, sizeof(k)) || k[0] != MARKE || k[1] > platz()) return 0;
    for (uint32_t n = k[1];;) {
      size_t m = std::min<size_t>(sizeof(t), platz() - n);
      if (!m || !lesen(n, t, m)) return n;
      if (void* e = memchr(t, 0xFF, m)) return n + ((uint8_t*)e - t);
      n += m;
    }
  }
  bool lesen(uint32_t ab, void* d, size_t n) { return p && !esp_partition_read(p, KOPF + ab, d, n); }
};

bool nasLied(int nr, Lied& l) {
  std::lock_guard<std::mutex> s(nasSperre);
  if (nr < 0 || nr + 1 >= (int)nasStellen.size()) return false;
  std::string z(nasStellen[nr + 1] - nasStellen[nr], 0);
  if (z.empty() || !ListenSpeicher().lesen(nasStellen[nr], &z[0], z.size())) return false;
  z.pop_back();  // Zeilenende
  size_t a = z.find('\t'), b = a == std::string::npos ? a : z.find('\t', a + 1);
  if (b == std::string::npos) return false;
  l = {z.substr(0, a), z.substr(a + 1, b - a - 1), z.substr(b + 1)};
  return true;
}
int nasAnzahl() { return nasStellen.empty() ? 0 : nasStellen.size() - 1; }  // Aufrufer hält nasSperre
// Auf „Dieses Gerät“ lassen sich Lieder aus der laufenden Liste nehmen. Der Browser schickt sie trotzdem in der alten Reihenfolge,
// deshalb bleiben sie hier stehen und werden übersprungen. Die Webseiten zählen nur die übrigen. Aufrufer hält nasSperre
std::vector<bool> nasOhne;
bool nasFehlt(int nr) { return nr < (int)nasOhne.size() && nasOhne[nr]; }
int nasDanach(int nr) { do nr++; while (nr < nasAnzahl() && nasFehlt(nr)); return nr; }
// Was nach dem Ende dieses Lieds kommt. gut = false: Es ließ sich nicht spielen, dann nicht noch einmal
int nasFolgt(int nr, bool gut = true) {
  int n = nasWieder == 2 && gut && !nasFehlt(nr) ? nr : nasDanach(nr);
  return nasWieder && n >= nasAnzahl() ? nasDanach(-1) : n;
}
int nasNummer(int nr) { int n = 0; for (int i = 0; i < nr; i++) n += !nasFehlt(i); return n; }  // Zählung der Webseite
int nasStelle(int n) { int nr = nasDanach(-1); while (n-- > 0) nr = nasDanach(nr); return nr; }  // und zurück
void nasStellenLesen() {  // Aufrufer hält nasSperre
  ListenSpeicher p; char t[512];
  uint32_t n = p.laenge();
  nasStellen.assign(1, 0); nasOhne.clear();
  for (uint32_t i = 0; i < n; i += sizeof(t)) {
    uint32_t k = std::min((uint32_t)sizeof(t), n - i);
    if (!p.lesen(i, t, k)) break;
    for (uint32_t j = 0; j < k; j++) if (t[j] == '\n') nasStellen.push_back(i + j + 1);
  }
}
// Neue Lieder ans Ende der Liste, die Musik läuft weiter. bisher = so viele kennt die Webseite, sonst ist es nicht mehr ihre Liste
bool nasAnhaengen(const std::string& t, int bisher) {
  std::lock_guard<std::mutex> s(nasSperre);
  int alt = nasAnzahl();
  if (!alt || alt != bisher || alt + std::count(t.begin(), t.end(), '\n') > (int)NAS_HOECHSTENS) return false;
  ListenSpeicher p; uint32_t ab = nasStellen.back();
  if (!p.weiter(ab) || !p.schreiben(t.data(), t.size())) return false;
  for (size_t i = 0; i < t.size(); i++) if (t[i] == '\n') nasStellen.push_back(ab + i + 1);
  if (nasLaeuft && nasNr + 1 == alt) nasVorbereiten = alt;  // das letzte Lied hat jetzt ein nächstes
  return true;
}
void nasLaden() {
  radiosLaden();
  std::lock_guard<std::mutex> s(nasSperre);
  nasStellenLesen();
  Preferences p; if (p.begin("gondolink", true)) { nasWieder = p.getInt("wieder", 0); p.end(); }
  if (LittleFS.exists("/nas.txt")) LittleFS.remove("/nas.txt");  // von einer früheren Fassung
  nasRadio = folgeRadio = gewaehlt;
}

// ---------- Geräte im Heimnetz suchen (SSDP): je Zeile die Adresse einer Beschreibung
const char* const MEDIASERVER = "urn:schemas-upnp-org:device:MediaServer:1";
// Je nach Baujahr meldet sich das Radio unter dem einen oder dem anderen Namen
const char* const FRONTIER_RADIO[] = {"urn:schemas-frontier-silicon-com:undok:fsapi:1", "urn:schemas-frontier-silicon-com:fs_reference:fsapi:1"};
std::string geraeteSuchen(const char* art) {
  std::string frage = std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: ") + art + "\r\n\r\n";
  std::string r;
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s < 0) return r;
  sockaddr_in ziel = {};
  ziel.sin_family = AF_INET; ziel.sin_port = htons(1900); ziel.sin_addr.s_addr = inet_addr("239.255.255.250");
  timeval zeit = {0, 200000}; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &zeit, sizeof(zeit));
  uint32_t start = millis(); int gefragt = 0;
  std::unique_ptr<char[]> t(new char[1500]);
  while (millis() - start < 3000) {
    if (gefragt < 2 && millis() - start >= gefragt * 500u) { sendto(s, frage.data(), frage.size(), 0, (sockaddr*)&ziel, sizeof(ziel)); gefragt++; }
    int n = recv(s, t.get(), 1499, 0);
    if (n <= 0) continue;
    t[n] = 0;
    char* p = strcasestr(t.get(), "\nlocation:");
    if (!p) continue;
    p += 10; while (*p == ' ') p++;
    std::string ort(p, strcspn(p, "\r\n"));
    if (("\n" + r).find("\n" + ort + "\n") == std::string::npos) r += ort + "\n";
  }
  close(s);
  return r;
}

// ---------- Cover: JPEG vom Mediaserver als PNG mit 150 x 150 Punkten ans Radio
// Alles läuft streifenweise durch, denn für das ganze Bild fehlt der Speicher.
struct Quelle {
  uint32_t ganz = 0;                         // Länge der ganzen Datei, 0 = unbekannt
  virtual int lesen(uint8_t* p, int n) = 0;  // 0 = Ende, -1 = abgerissen
  virtual ~Quelle() {}
};
struct Speicher : Quelle {
  std::shared_ptr<std::string> d; size_t ort = 0;
  Speicher(std::shared_ptr<std::string> daten) : d(daten) {}
  int lesen(uint8_t* p, int n) override {
    n = std::min((size_t)n, d->size() - ort);
    memcpy(p, d->data() + ort, n); ort += n; return n;
  }
};
struct Abruf : Quelle {  // eine Datei über http
  NetworkClient c; HTTPClient h; int rest = 0;
  bool oeffnen(const std::string& url, size_t ab = 0, int warten = 8000) {
    h.useHTTP10(true);  // sonst dürfte der Server die Daten in Stücke zerlegen
    h.setConnectTimeout(4000); h.setTimeout(warten); h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!h.begin(c, url.c_str())) return false;
    if (ab) h.addHeader("Range", ("bytes=" + std::to_string(ab) + "-").c_str());
    int code = h.GET();
    rest = h.getSize();  // -1 = unbekannt
    if (rest > 0) ganz = rest + (code == 206 ? ab : 0);
    if (code == 200 && ab) {  // Server kann nicht mittendrin anfangen
      uint8_t weg[256];
      while (ab) { int n = lesen(weg, std::min(ab, sizeof(weg))); if (n <= 0) return false; ab -= n; }
    }
    return code == 200 || code == 206;
  }
  int lesen(uint8_t* p, int n) override {
    if (rest >= 0 && n > rest) n = rest;
    if (!n) return 0;
    n = c.readBytes(p, n);
    if (rest > 0) rest -= n;
    return n ? n : rest < 0 ? 0 : -1;
  }
};

// Prüft beim Durchlaufen, ob der ESP32 dieses JPEG umrechnen kann. Fortlaufend (progressiv) gespeicherte
// und graue Bilder kann er nicht, dafür bräuchte er das ganze Bild im Speicher.
struct JpegPruefer {
  int ort = 0, art = 0; uint32_t weiter = 2, laenge = 0; bool gut = false, fertig = false;
  void byte(uint8_t z) {
    int i = ort++ - weiter;
    if (fertig || i < 0) return;
    if (i == 0) { if (z != 0xFF) fertig = true; }
    else if (i == 1) { art = z; if (z == 0xFF) weiter++; else if (z == 0xDA) fertig = true; }
    else if (i == 2) laenge = z << 8;
    else if (i == 3) { laenge |= z; if ((art & 0xF0) != 0xC0 || art == 0xC4 || art == 0xCC) weiter += 2 + laenge; }
    else if (i == 9) { gut = art <= 0xC1 && z == 3; fertig = true; }
  }
};
uint32_t coverNummer(Quelle& a) {
  JpegPruefer j; uint8_t t[512]; uint32_t summe = 0; int n;
  while ((n = a.lesen(t, sizeof(t))) > 0) {
    if (!j.ort && (t[0] != 0xFF || t[1] != 0xD8)) j.fertig = true;
    for (int i = 0; i < n && !j.fertig; i++) j.byte(t[i]);
    summe = esp_rom_crc32_le(summe, t, n);
    if (j.fertig && !j.gut) { merken("Cover nicht umrechenbar, Art %d", (int)j.art); return 0; }
  }
  return n < 0 ? 0 : summe;
}

const int SEITENLAENGE = 150, ZEILE = 1 + SEITENLAENGE * 3;
const size_t PNG_DATEN = 2 + SEITENLAENGE * (5 + ZEILE) + 4, PNG_GROESSE = 8 + 25 + 12 + PNG_DATEN + 12;

struct PngMaler {
  std::function<bool(const uint8_t*, size_t)> hinaus;
  Quelle* quelle; bool ok = true;
  int breite, hoehe, links, oben, qb, qh;     // Bild im Ziel und Größe der Quelle
  int fertig = 0;                             // nächste Zielzeile
  uint32_t crc = 0, a = 1, b = 0;
  static const int STREIFEN = 18;
  struct Punkt { uint16_t r, g, b, zahl; };
  std::unique_ptr<Punkt[]> summen{new Punkt[STREIFEN * SEITENLAENGE]()};

  void zahl(uint8_t* p, uint32_t z) { for (int i = 0; i < 4; i++) p[i] = z >> (24 - 8 * i); }
  void raus(const uint8_t* p, size_t n) { if (ok) ok = hinaus(p, n); }
  void daten(const uint8_t* p, size_t n) { crc = esp_rom_crc32_le(crc, p, n); raus(p, n); }
  void kopf() {
    uint8_t k[8 + 25 + 8 + 2] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    zahl(k + 16, SEITENLAENGE); zahl(k + 20, SEITENLAENGE); k[24] = 8; k[25] = 2;
    zahl(k + 29, esp_rom_crc32_le(0, k + 12, 17));
    zahl(k + 33, PNG_DATEN); memcpy(k + 37, "IDAT", 4); k[41] = 0x78; k[42] = 1;
    crc = esp_rom_crc32_le(0, k + 37, 6);
    raus(k, sizeof(k));
  }
  void zeile() {  // eine Zielzeile als unkomprimierter Block
    uint8_t z[5 + ZEILE];
    z[0] = fertig == SEITENLAENGE - 1; z[1] = ZEILE & 255; z[2] = ZEILE >> 8; z[3] = ~z[1]; z[4] = ~z[2]; z[5] = 0;
    Punkt* s = &summen[fertig % STREIFEN * SEITENLAENGE];
    for (int x = 0; x < SEITENLAENGE; x++) {
      uint16_t n = s[x].zahl; uint8_t* p = z + 6 + x * 3;
      p[0] = n ? s[x].r / n : 255; p[1] = n ? s[x].g / n : 255; p[2] = n ? s[x].b / n : 255;
      s[x] = {};
    }
    for (int i = 5; i < 5 + ZEILE; i++) { a = (a + z[i]) % 65521; b = (b + a) % 65521; }
    daten(z, sizeof(z)); fertig++;
  }
  void ende() {
    while (fertig < SEITENLAENGE) zeile();
    uint8_t e[4 + 4 + 12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
    zahl(e, b << 16 | a); crc = esp_rom_crc32_le(crc, e, 4); zahl(e + 4, crc);
    raus(e, sizeof(e));
  }
  static UINT lesen(JDEC* j, BYTE* p, UINT n) {
    auto* m = (PngMaler*)j->device; UINT da = 0; uint8_t weg[128];
    while (da < n) {
      int k = m->quelle->lesen(p ? p + da : weg, p ? n - da : std::min((size_t)(n - da), sizeof(weg)));
      if (k <= 0) break;
      da += k;
    }
    return da;
  }
  static UINT malen(JDEC* j, void* feld, JRECT* r) {
    auto* m = (PngMaler*)j->device; auto* p = (uint8_t*)feld;
    for (int y = r->top; y <= r->bottom; y++) {
      int zy = m->oben + y * m->hoehe / m->qh;
      while (m->fertig + STREIFEN <= zy) m->zeile();  // diese Zeilen sind vollständig
      for (int x = r->left; x <= r->right; x++, p += 3) {
        if (x >= m->qb || y >= m->qh || zy < m->fertig) continue;
        Punkt& s = m->summen[zy % STREIFEN * SEITENLAENGE + m->links + x * m->breite / m->qb];
        s.r += p[0]; s.g += p[1]; s.b += p[2]; s.zahl++;
      }
    }
    return m->ok;
  }
};

// false = Bild nicht lesbar, dann wurde noch nichts gesendet
bool coverMalen(const Cover& c, std::function<bool()> beginn, std::function<bool(const uint8_t*, size_t)> hinaus) {
  std::unique_ptr<Quelle> q; PngMaler m; JDEC j;
  std::unique_ptr<uint8_t[]> platz(new uint8_t[3800]);
  if (c.daten) q.reset(new Speicher(c.daten));
  else {
    Abruf* a = new Abruf; q.reset(a);
    if (!a->oeffnen(c.url)) return false;
  }
  m.quelle = q.get(); m.hinaus = hinaus;
  if (jd_prepare(&j, PngMaler::lesen, platz.get(), 3800, &m) != JDR_OK) return false;
  int teiler = 0;
  while (teiler < 3 && (int)std::max(j.width, j.height) >> (teiler + 1) >= SEITENLAENGE) teiler++;
  m.qb = std::max(1, (int)j.width >> teiler); m.qh = std::max(1, (int)j.height >> teiler);
  float f = std::min(1.0f, (float)SEITENLAENGE / std::max(m.qb, m.qh));  // kleine Bilder nicht vergrößern
  m.breite = std::max(1, (int)(m.qb * f + .5f)); m.hoehe = std::max(1, (int)(m.qh * f + .5f));
  m.links = (SEITENLAENGE - m.breite) / 2; m.oben = (SEITENLAENGE - m.hoehe) / 2;
  if (!beginn()) return true;
  m.kopf(); jd_decomp(&j, PngMaler::malen, teiler); m.ende();
  return true;
}

// Bildadresse fürs Radio, leer = festes Symbol
std::string nasBild() {
  std::lock_guard<std::mutex> s(nasSperre);
  char t[20]; snprintf(t, sizeof(t), "/nas/%08lx.png", (unsigned long)nasJetzt.nummer);
  return nasJetzt.nummer ? t : "";
}

// ---------- Strom: Lieder von dem Gerät, auf dem die Webseite /geraet offen ist
// Der Browser schickt alle Lieder ab dem gewünschten hintereinander in einer einzigen Anfrage (POST /geraet auf NAS_PORT).
// Gelesen wird so schnell, wie das Radio spielt, den Rest hält der Browser zurück. So läuft die Musik auch weiter,
// wenn das Telefon die Webseite im Hintergrund anhält. Vor jedem Lied kommt schon das Cover des nächsten:
// Cover n, Cover n+1, Lied n, Cover n+2, Lied n+1 ... Geht es mitten im Lied n weiter: Cover n+1, Rest von n, Cover n+2, Lied n+1 ...
// Kommen Lieder dazu, bricht der Browser die Anfrage ab und schickt sie mit der längeren Liste neu.
// Passt der Strom nicht zum gewünschten Lied, wird er beendet, und der Browser fängt nach GET /zuspiel neu an.
struct Stueck { std::string id; uint32_t bild, laenge; };  // steht als Adresse in der Liste: geraet:<Kennung>:<Bytes Cover>:<Bytes Lied>
bool vomGeraet(const Lied& l, Stueck& g) {
  if (l.url.size() < 19 || l.url.compare(0, 7, "geraet:")) return false;
  char* p;
  g.id = l.url.substr(7, 8); g.bild = strtoul(l.url.c_str() + 16, &p, 10); g.laenge = *p ? strtoul(p + 1, nullptr, 10) : 0;
  return g.laenge > 0;
}
const char* const GERAET_WEG = "Das Gerät mit der Musik meldet sich nicht. Öffne dort die Seite „Dieses Gerät“ und lass sie offen.";
const uint32_t COVER_HOECHSTENS = 30000;

struct Strom {
  int c; std::string anfang;             // anfang = schon mit dem Kopf der Anfrage gelesen
  int cover, lied; uint32_t byte;        // was als Nächstes kommt
  int ende;                              // so viele Lieder kannte der Browser, danach ist Schluss
  std::mutex sperre; bool ganz = false;  // ganz = alles gelesen
  ~Strom() {
    const char* gut = "HTTP/1.0 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    if (ganz) send(c, gut, strlen(gut), 0);
    close(c);
  }
  int lesen(uint8_t* p, int n) {
    if (anfang.empty()) { n = recv(c, p, n, 0); return n > 0 ? n : -1; }
    n = std::min((size_t)n, anfang.size());
    memcpy(p, anfang.data(), n); anfang.erase(0, n); return n;
  }
  // Holt die Cover bis zu dem von Lied nr
  bool coverHolen(int nr) {
    std::lock_guard<std::mutex> s(sperre);
    while (cover <= nr && cover < ende) {
      Lied l; Stueck g; Cover n; n.nr = cover;
      if (cover != lied) { std::lock_guard<std::mutex> t(nasSperre); nasNaechstes = {}; }  // macht Platz
      if (!nasLied(cover, l) || !vomGeraet(l, g) || g.bild > COVER_HOECHSTENS) return false;
      if (g.bild) {
        n.daten = std::make_shared<std::string>(g.bild, 0);
        for (size_t da = 0; da < g.bild;) { int k = lesen((uint8_t*)&(*n.daten)[da], g.bild - da); if (k <= 0) return false; da += k; }
        Speicher q(n.daten); n.nummer = coverNummer(q);
      }
      std::lock_guard<std::mutex> t(nasSperre);
      (cover == lied ? nasJetzt : nasNaechstes) = n;
      cover++;
    }
    return true;
  }
};
std::shared_ptr<Strom> strom; int stromWunsch = -1; uint32_t stromAb = 0;  // geschützt durch nasSperre; Wunsch = Lied, -1 = keins

void stromWeg() {  // Aufrufer hält nasSperre
  if (strom) shutdown(strom->c, SHUT_RDWR);  // geschlossen wird, wenn niemand mehr daraus liest
  strom.reset(); stromWunsch = -1;
}
// Wartet auf den Strom ab dieser Stelle. warten() macht eine kurze Pause, false = nicht länger
template <class F> std::shared_ptr<Strom> stromHolen(int nr, uint32_t ab, F warten) {
  for (uint32_t start = millis(); millis() - start < 15000 && warten();) {  // zuerst fragen: Ein überholter Auftrag darf den neuen Strom nicht beenden
    {
      std::lock_guard<std::mutex> s(nasSperre);
      if (strom && strom->lied == nr && strom->byte == ab) return strom;
      if (strom) stromWeg();
      stromWunsch = nr; stromAb = ab;
    }
  }
  std::lock_guard<std::mutex> s(nasSperre);
  if (!strom && stromWunsch == nr && stromAb == ab) stromWunsch = -1;
  return nullptr;
}
// Dazu noch die Cover bis zu dem von Lied bis. Hat der Browser den Strom inzwischen abgebrochen, kommt gleich ein neuer
template <class F> std::shared_ptr<Strom> stromMitCover(int nr, uint32_t ab, int bis, F warten) {
  for (int i = 0; i < 3; i++) {
    auto s = stromHolen(nr, ab, warten);
    if (!s || s->coverHolen(bis)) return s;
    std::lock_guard<std::mutex> t(nasSperre);
    if (strom == s) stromWeg();
  }
  return nullptr;
}
// Neue Anfrage eines Browsers, kopf = "POST /geraet?<Kennung>&<Lied>&<Byte>&<Lieder> HTTP/1.1 ..."
bool stromAnnehmen(int c, const std::string& kopf) {
  Lied l; Stueck g; char* p;
  size_t e = kopf.find("\r\n\r\n");
  if (e == std::string::npos || kopf.size() < 24 || kopf.compare(0, 13, "POST /geraet?")) return false;
  int nr = strtoul(kopf.c_str() + 22, &p, 10); uint32_t ab = *p == '&' ? strtoul(p + 1, &p, 10) : 0;
  int ende = *p == '&' ? strtoul(p + 1, nullptr, 10) : 0;
  if (!nasLied(nr, l) || !vomGeraet(l, g) || kopf.compare(13, 8, g.id)) return false;
  std::lock_guard<std::mutex> s(nasSperre);
  if (strom || stromWunsch != nr || stromAb != ab || ende <= nr || ende > nasAnzahl()) return false;
  strom = std::make_shared<Strom>();
  strom->c = c; strom->anfang = kopf.substr(e + 4); strom->lied = nr; strom->byte = ab; strom->cover = ab ? nr + 1 : nr; strom->ende = ende;
  stromWunsch = -1;
  return true;
}
// Antwort für die Webseite: gewünschtes Lied (-1 = keins) und Byte, "-" = die Liste ist nicht mehr von ihr
std::string stromZustand(const std::string& id) {
  Lied l; Stueck g;
  if (!nasLied(0, l) || !vomGeraet(l, g) || id != g.id) return "-";
  std::lock_guard<std::mutex> s(nasSperre);
  return std::to_string(stromWunsch) + "\t" + std::to_string(stromAb);
}
struct StromLeser : Quelle {  // ein Lied aus dem Strom
  std::shared_ptr<Strom> s; uint32_t laenge; bool ende = false;
  int lesen(uint8_t* p, int n) override {
    if (ende) return 0;
    int k = s->lesen(p, std::min((uint32_t)n, laenge - s->byte));
    std::lock_guard<std::mutex> t(nasSperre);
    if (k < 0) { if (strom == s) stromWeg(); return -1; }  // abgerissen, dann muss ein neuer her
    s->byte += k;
    if (s->byte < laenge) return k;
    ende = true; s->lied++; s->byte = 0;
    if (s->lied >= s->ende) { s->ganz = true; if (strom == s) strom.reset(); }
    return k;
  }
};

bool nasVeraltet(uint32_t lauf) { std::lock_guard<std::mutex> s(nasSperre); return lauf != radio()->lauf; }
// Bereitet das Cover eines Lieds vor. false = das Gerät mit der Musik fehlt
bool nasCoverPruefen(int nr, Cover& ziel, bool warten = false, uint32_t lauf = 0) {
  Lied l; Cover c; Stueck g; c.nr = nr;
  if (nasLied(nr, l)) {
    if (vomGeraet(l, g)) {
      if (&ziel != &nasJetzt) return true;  // das nächste kommt von selbst mit dem Strom
      if (warten) {
        uint32_t ab;  // mitten im Lied kommt kein Cover mehr, das ist dann schon da
        { std::lock_guard<std::mutex> t(nasSperre); if (nasJetzt.nr != nr) nasOrt = {}; ab = nasOrt.ab; }
        auto s = stromMitCover(nr, ab, ab ? -1 : nr, [&] { delay(50); return !nasVeraltet(lauf); });
        std::lock_guard<std::mutex> t(nasSperre);
        if (!s) return lauf != radio()->lauf;
        if (nasNaechstes.nr == nr) nasJetzt = nasNaechstes;
        return true;
      }
    } else if (!l.cover.compare(0, 7, "http://")) {
      Abruf a;
      if (a.oeffnen(l.cover)) c.nummer = coverNummer(a); else merken("Cover nicht erreichbar");
      c.url = l.cover;
    }
  }
  std::lock_guard<std::mutex> s(nasSperre);
  ziel = c;
  return true;
}

// ---------- Radio fernsteuern (FSAPI)
struct FsFehler { std::string text; };
// Lädt das Radio gerade selbst etwas, zum Beispiel Podcasts, antwortet es eine Weile nicht. Ein Auftrag (nasSteuerung) wartet das ab,
// solange kein neuerer da ist. Die Webseite bekommt gleich Bescheid, sonst stünden alle Seiten still.
TaskHandle_t nasGeduldig = nullptr; uint32_t nasGeduldBis = 0;
bool nasAuftragWartet() { return std::any_of(std::begin(radios), std::end(radios), [](const Radio& r) { return r.wartet; }); }
std::string fsapi(const std::string& was, const std::string& mehr = "") {
  std::string ip, pin; Radio& r = *radio();
  { std::lock_guard<std::mutex> s(nasSperre); ip = r.ip; pin = r.pin; }
  if (ip.empty()) throw FsFehler{"Kein Radio gefunden. Spiele am Radio einmal einen Sender aus der Liste."};
  const bool geduldig = xTaskGetCurrentTaskHandle() == nasGeduldig;
  for (;;) {
    std::unique_lock<std::timed_mutex> s(r.fragen, std::defer_lock);
    if (geduldig) s.lock();
    else if ((r.stumm && millis() - r.stumm < 4000) || !s.try_lock_for(std::chrono::seconds(4))) throw FsFehler{"Das Radio antwortet nicht."};
    {
      NetworkClient c; HTTPClient h;
      h.setConnectTimeout(3000); h.setTimeout(6000); h.setReuse(false);
      h.begin(c, ("http://" + ip + "/fsapi/" + was + "?pin=" + pin + mehr).c_str());
      int code = h.GET();
      if (code > 0 && r.stumm) { r.pruefen = true; r.pruefenAb = millis(); }  // wieder da, vielleicht ist es jetzt ein anderes
      r.stumm = code > 0 ? 0 : millis() | 1;
      if (code == 200) return h.getString().c_str();
      if (code == 403) throw FsFehler{"Das Radio lehnt die PIN ab."};
    }
    s.unlock();
    if (!geduldig || (int32_t)(nasGeduldBis - millis()) < 0 || nasAuftragWartet()) throw FsFehler{"Das Radio antwortet nicht."};
    delay(500);
  }
}
std::string zwischen(const std::string& t, const std::string& a, const std::string& b, size_t ab = 0) {
  size_t i = t.find(a, ab); if (i == std::string::npos) return "";
  i += a.size(); size_t e = t.find(b, i);
  return e == std::string::npos ? "" : t.substr(i, e - i);
}
std::string klartext(std::string t) {
  const char* paare[][2] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&amp;", "&"}};
  for (auto& p : paare) for (size_t i = 0; (i = t.find(p[0], i)) != std::string::npos; i++) t.replace(i, strlen(p[0]), p[1]);
  return t;
}
std::string fsLesen(const std::string& name) {  // <value><u8>1</u8></value>
  std::string w = zwischen(fsapi("GET/netRemote." + name), "<value>", "</value>");
  return zwischen(w, ">", "</");
}
std::string fuerAdresse(const std::string& t) {
  std::string r; char z[4];
  for (uint8_t c : t) if (isalnum(c) || strchr("-_.~", c)) r += c; else { snprintf(z, sizeof(z), "%%%02X", c); r += z; }
  return r;
}
bool fsSetzen(const std::string& name, const std::string& wert) {
  return fsapi("SET/netRemote." + name, "&value=" + fuerAdresse(wert)).find("FS_OK") != std::string::npos;
}
// Geht eine Liste durch. jeder(Nummer, Feld) bekommt eine Funktion, die ein Feld nach Namen liefert, und beendet mit true
// Ergebnis: Das Radio hat die Liste hergegeben, auch wenn sie leer ist
template <class F> bool fsListe(const std::string& liste, F jeder, int seiten = 12, std::string ab = "-1") {
  for (int seite = 0; seite < seiten; seite++) {
    std::string t;
    for (uint32_t start = millis();; delay(200)) {
      t = fsapi("LIST_GET_NEXT/netRemote." + liste + "/" + ab, "&maxItems=10");
      // Lange Listen des Herstellers lädt das Radio beim Lesen in Stücken nach, so lange sperrt es sie (27.12.2026 gemessen, 1 bis 2 s)
      if (ab == "-1" || t.find("FS_NODE_BLOCKED") == std::string::npos || millis() - start > 6000) break;
    }
    if (t.find("FS_OK") == std::string::npos && t.find("FS_LIST_END") == std::string::npos) return false;
    size_t i = 0; bool etwas = false;
    while ((i = t.find("<item key=\"", i)) != std::string::npos) {
      size_t e = t.find("</item>", i); if (e == std::string::npos) break;
      std::string z = t.substr(i, e - i); i = e;
      ab = zwischen(z, "key=\"", "\""); etwas = true;
      if (jeder(ab, [&](const std::string& n) { return klartext(zwischen(zwischen(z, "name=\"" + n + "\">", "</field>"), ">", "</")); })) return true;
    }
    if (!etwas || t.find("<listend") != std::string::npos) return true;
  }
  return true;
}
// Nummer eines Eintrags, art 0 = Ordner, 1 = Sender, leer = nicht da. vorher = so viele gleiche überspringen
std::string fsEintrag(const std::string& liste, const std::string& feld, const std::string& wert, const char* art, int vorher = 0) {
  std::string nr;
  fsListe(liste, [&](const std::string& k, auto f) {
    if (f(feld) != wert || (art && f("type") != art) || vorher--) return false;
    nr = k; return true;
  });
  return nr;
}
// Nummer der Quelle Internetradio. Sie heißt je nach Radio verschieden: IR, beim Kenwood AIRABLE_RADIO. Sonst zählt der angezeigte Name,
// „Internet“ steht darin in jeder Sprache.
std::string fsInternetradio() {
  std::string nr, name;
  fsListe("sys.caps.validModes", [&](const std::string& k, auto f) {
    std::string id = f("id"), l = f("label");
    if (id == "IR" || id == "AIRABLE_RADIO") { nr = k; return true; }
    for (char& c : l) c = tolower((unsigned char)c);
    if (name.empty() && l.find("internet") != std::string::npos) name = k;
    return false;
  });
  return nr.empty() ? name : nr;
}
bool istUkw(const std::string& quelle) {
  if (radio()->ukwNummer == -1) { int nr = -2; fsListe("sys.caps.validModes", [&](const std::string& k, auto f) { if (f("id").compare(0, 2, "FM")) return false; nr = atoi(k.c_str()); return true; }); radio()->ukwNummer = nr; }
  return quelle == std::to_string(radio()->ukwNummer);
}
// Seite, von der kommt, was das Radio gerade als Internetradio spielt, leer = ein Radiosender. Wirft, wenn das Radio schweigt
std::string eigeneSeite(const std::string& quelle) {
  if (radio()->irNummer < 0) { std::string nr = fsInternetradio(); if (!nr.empty()) radio()->irNummer = atoi(nr.c_str()); }
  if (quelle != std::to_string(radio()->irNummer)) return "";
  int nr, id; bool an; Lied l; Stueck g;
  bool musik, pod;
  { std::lock_guard<std::mutex> s(nasSperre); musik = radio() == nasRadio; pod = radio() == folgeRadio; nr = nasNr; an = nasLaeuft && musik; id = radio()->abrufId; }
  if (an && nasLied(nr, l)) return vomGeraet(l, g) ? "/geraet" : "/musik";
  bool nas = false;  // angehalten
  {
    std::lock_guard<std::mutex> s(sperre);
    for (auto& e : sender) if (e.id == id) { if (istPodcast(e.url)) return pod ? "/podcast" : ""; nas = musik && istNas(e.url); }
  }
  return nas && nasLied(nr, l) ? vomGeraet(l, g) ? "/geraet" : "/musik" : "";
}
// Eine Quelle zum kurzen Ausweichen, am liebsten Aux, denn da spielt nichts von selbst los
std::string fsAusweichquelle(const std::string& jetzt) {
  std::string nr; bool aux = false;
  fsListe("sys.caps.validModes", [&](const std::string& k, auto f) {
    if (k == jetzt || f("selectable") == "0") return false;
    std::string id = f("id");
    aux = !id.compare(0, 3, "AUX");
    if (aux || nr.empty() || !id.compare(0, 3, "DAB")) nr = k;
    return aux;
  });
  return nr;
}
std::string fsMenue(const std::string& name, const char* art, int vorher = 0) {
  for (int i = 0; i < 60 && fsLesen("nav.status") == "0"; i++) delay(100);
  return fsEintrag("nav.list", "name", name, art, vorher);
}

// Favoriten und Sender der Quelle, die gerade läuft
const char* const SCHALTET = "Das Radio schaltet gerade um.";
// Kurz nach dem Umschalten meldet das Radio FS_OK, öffnet das Menü aber noch nicht und nennt noch die Favoriten der alten Quelle
bool menueOffen() { return fsLesen("nav.state") == "1" || (fsSetzen("nav.state", "1") && fsLesen("nav.state") == "1"); }
// Je Zeile Nummer und Name, getrennt durch Tabulator. Das Menü muss offen sein. Was das Radio hergibt, merkt sich der ESP32,
// denn sagen kann es das nur, solange die Quelle läuft. So stehen die Listen auf den Webseiten immer sofort da.
std::string listeDatei(char art, const std::string& quelle) { return radioDatei(std::string("liste_") + art + quelle); }  // f = Favoriten, s = Sender
std::string listeHolen(bool favoriten, const std::string& quelle) {
  if (!favoriten && fsLesen("nav.status") == "0") throw FsFehler{SCHALTET};
  std::string r, datei = listeDatei(favoriten ? 'f' : 's', quelle);
  bool da = fsListe(favoriten ? "nav.presets" : "nav.list", [&](const std::string& k, auto f) {
    std::string n = klartext(f("name"));  // Titel mit Anführungszeichen sind doppelt verpackt
    for (char& c : n) if ((uint8_t)c < 32) c = ' ';
    n.erase(n.find_last_not_of(' ') + 1);
    if (!n.empty() && (favoriten || f("type") == "1")) r += k + "\t" + n + "\n";
    return r.size() > 30000;
  }, 60);
  if (!da) throw FsFehler{SCHALTET};
  if (r != dateiLesen(datei.c_str())) dateiSchreiben(datei.c_str(), r);
  return r;
}
// Das Radio lädt nach dem Umschalten von selbst seinen letzten Sender. Solange es das tut, lässt der ESP32 das Menü in Ruhe.
bool menueStoert() {
  uint32_t her = millis() - radio()->umgeschaltet;
  return radio()->umgeschaltet && her < 5000 && (her < 1500 || fsLesen("play.status") == "1");
}
// Wirft, solange das Radio die Liste noch nicht hergibt
std::string quelleListe(bool favoriten, const std::string& quelle) {
  std::unique_lock<std::timed_mutex> m(radio()->menue, std::defer_lock);
  if (!m.try_lock_for(std::chrono::milliseconds(300)) || fsLesen("sys.power") != "1" || fsLesen("sys.mode") != quelle || menueStoert() || !menueOffen()) throw FsFehler{SCHALTET};
  return listeHolen(favoriten, quelle);
}
// Im Menü des Radios blättern, so wie es der Hersteller liefert. Ein Weg besteht aus den Nummern der Ordner, mit Punkt getrennt.
bool menueBereit() {  // 0 = lädt, 1 und 4 = fertig, 2 = Fehler (27.12.2026 gemessen)
  for (int i = 0; i < 100; i++) { std::string s = fsLesen("nav.status"); if (s != "0") return s != "2"; delay(100); }
  return false;
}
void menueNeu() { std::lock_guard<std::mutex> s(nasSperre); radio()->menueArten.clear(); }
bool menueHinein(const std::string& nr) {
  if (nr.size() < 9 && atoi(nr.c_str()) > 30) fsListe("nav.list", [](const std::string&, auto) { return true; }, 1, std::to_string(atoi(nr.c_str()) - 1));  // weit unten: erst nachladen lassen
  menueNeu();
  std::string tief = fsLesen("nav.depth");
  // Lädt das Radio gerade das nächste Stück der Liste, lehnt es ab. Dann hier noch einmal, sonst beginnt der ganze Weg von vorn (27.12.2026 gemessen)
  for (uint32_t start = millis(); !fsSetzen("nav.action.navigate", nr); delay(300)) if (millis() - start > 5000) { merken("Menü: %s geht nicht auf", nr.c_str()); return false; }
  for (uint32_t start = millis(); millis() - start < 10000;) {  // gleich danach meldet es manchmal noch den alten Ordner als fertig
    delay(200);
    if (!menueBereit()) return false;
    if (tief.empty() || fsLesen("nav.depth") != tief) return true;
  }
  return false;
}
bool menueGehen(const std::string& quelle, const std::string& weg) {
  std::string ziel = quelle + (weg.empty() ? "" : "." + weg), hier = radio()->menueOrt; size_t i = hier.size();
  radio()->menueOrt = "?";
  std::string tief = fsLesen("nav.depth");  // passt sie nicht, hat inzwischen jemand am Radio geblättert
  if (hier.compare(0, hier.find('.'), quelle) || fsLesen("nav.state") != "1" || (!tief.empty() && atoi(tief.c_str()) != std::count(hier.begin(), hier.end(), '.'))) {  // von vorn
    menueNeu(); fsSetzen("nav.state", "0"); if (!fsSetzen("nav.state", "1") || !menueBereit()) return false;
    hier = quelle;
  }
  while ((ziel + ".").compare(0, hier.size() + 1, hier + ".")) { if (!menueHinein("4294967295")) return false; hier.resize(hier.rfind('.')); }  // eine Ebene zurück
  i = hier.size();
  while (i < ziel.size()) { size_t j = ziel.find('.', ++i); if (j == std::string::npos) j = ziel.size(); if (!menueHinein(ziel.substr(i, j - i))) return false; i = j; }
  radio()->menueOrt = ziel; return true;
}
// Ein Eintrag des Menüs als Sender (s), Ordner (o) oder etwas, das sich hier nicht öffnen lässt (leer), zum Beispiel die Suche.
// Auch einen Sender zeigt das Radio als Ordner, in dem nur er selbst liegt. Was es ist, steht in arten. Passt das nicht zur Liste, entscheidet
// im Internetradio das Bild, denn Länder und Musikrichtungen haben keins.
// Bei langen Listen ist die Art nur für die Stücke bekannt, die das Radio schon geladen hat (? = unbekannt).
template <class F> const char* menueArt(F f, int nr, int alle, bool ir) {
  std::string t = f("type");
  if (t != "0") return t == "1" ? "s" : "";
  char art = '?';
  {
    std::lock_guard<std::mutex> s(nasSperre);
    int da = radio()->menueArten.size();  // eins mehr als alle: Am Schluss steht noch, was die Liste selbst ist
    if (nr < da && (!alle || da == alle || da == alle + 1 || (radio()->menueStueck && alle > (int)radio()->menueStueck))) art = radio()->menueArten[nr];
  }
  return (art == '?' ? ir && !f("graphicuri").empty() : art == 's') ? "s" : "o";
}
std::string menueText(std::string n) {
  n = klartext(n);
  for (char& c : n) if ((uint8_t)c < 32) c = ' ';
  if (n.size() > 200) { size_t i = 200; while ((n[i] & 0xC0) == 0x80) i--; n.resize(i); }
  n.erase(n.find_last_not_of(' ') + 1); return n;
}
// Erste Zeile: Nummer, ab der es weitergeht, oder leer. Dann je Zeile Nummer, Art und Name
std::string menueSeite(const std::string& quelle, const std::string& weg, const std::string& ab) {
  std::unique_lock<std::timed_mutex> m(radio()->menue, std::defer_lock);
  if (!m.try_lock_for(std::chrono::milliseconds(300)) || fsLesen("sys.power") != "1" || fsLesen("sys.mode") != quelle || menueStoert() || !menueGehen(quelle, weg)) throw FsFehler{SCHALTET};
  std::string r, letzter; int n = 0, alle = atoi(fsLesen("nav.numItems").c_str());
  bool ir = fsInternetradio() == quelle;
  bool da = fsListe("nav.list", [&](const std::string& k, auto f) {
    std::string name = menueText(f("name")), art = menueArt(f, atoi(k.c_str()), alle, ir);
    letzter = k; n++;
    if (!name.empty() && !art.empty() && (!weg.empty() || name != "Gondolink")) r += k + "\t" + art + "\t" + name + "\n";  // was darin liegt, steht schon auf der Seite
    return false;
  }, 5, ab);
  if (!da && !n) { if (ab == "-1") radio()->menueOrt = "?"; throw FsFehler{SCHALTET}; }  // beim Weiterlesen bleibt der Ordner offen
  return (n && (alle ? atoi(letzter.c_str()) + 1 < alle : n == 50) ? letzter : "") + "\n" + r;
}
// Startet einen Favoriten oder Sender, vorher notfalls einschalten und umschalten
int echterSender();
void platzSpielen(const NasAuftrag& a) {
  std::lock_guard<std::timed_mutex> m(radio()->menue);
  std::string quelle = std::to_string(a.quelle), alt = a.art == MENUE ? "" : dateiLesen(listeDatei(a.art == PLATZ ? 'f' : 's', quelle).c_str()), name;
  int nr = a.id; bool neu = false, nochmal = false;
  radio()->menueLief = "";
  if (fsLesen("sys.power") != "1") { fsSetzen("sys.power", "1"); neu = true; delay(1500); }
  struct Ersatz {  // damit im Internetradio nicht erst die eigene Musik losgeht
    void setzen(int id) { std::lock_guard<std::mutex> s(nasSperre); radio()->ersatzSender = id; }
    ~Ersatz() { setzen(0); }
  } ersatz;
  if (fsLesen("sys.mode") != quelle) { ersatz.setzen(echterSender()); radio()->umgeschaltet = millis(); fsSetzen("sys.mode", quelle); neu = true; }
  if (neu) {  // die Nummer stammt aus der gemerkten Liste und kann überholt sein, dann zählt der Name
    size_t i = ("\n" + alt).find("\n" + std::to_string(nr) + "\t");
    if (i != std::string::npos) { i = alt.find('\t', i) + 1; name = alt.substr(i, alt.find('\n', i) - i); }
  }
  for (uint32_t start = millis(); millis() - start < 15000; delay(500)) {
    if (nasVeraltet(a.lauf)) return;
    if (menueStoert() || !menueOffen() || (a.art == EINTRAG && fsLesen("nav.status") == "0")) continue;
    if (!name.empty()) {
      std::string liste = "\n" + listeHolen(a.art == PLATZ, quelle);
      if (liste.find("\n" + std::to_string(nr) + "\t" + name + "\n") == std::string::npos) {
        size_t i = liste.find("\t" + name + "\n");
        if (i == std::string::npos) throw FsFehler{"Diesen Eintrag gibt es am Radio nicht mehr."};
        nr = atoi(liste.c_str() + liste.rfind('\n', i) + 1);
      }
      name.clear();
    }
    ersatz.setzen(0);
    if (a.art == MENUE) {
      std::string weg, k, art;
      { std::lock_guard<std::mutex> s(nasSperre); weg = radio()->menueWahl; name = radio()->menueName; }
      size_t i = weg.rfind('.');
      k = i == std::string::npos ? weg : weg.substr(i + 1);
      if (!menueGehen(quelle, i == std::string::npos ? "" : weg.substr(0, i))) { name.clear(); continue; }
      bool da = false;
      fsListe("nav.list", [&](const std::string& nr, auto f) { da = nr == k && menueText(f("name")) == name; art = f("type"); return true; }, 1, std::to_string(atoi(k.c_str()) - 1));
      if (!da) {  // vielleicht steht das Menü nur woanders als gedacht, deshalb einmal von vorn
        radio()->menueOrt = "?"; name.clear();
        if (nochmal) throw FsFehler{"Diesen Eintrag gibt es am Radio nicht mehr."};
        nochmal = true; continue;
      }
      bool drin = art == "0";
      if (drin) {
        radio()->menueOrt = "?";
        k = menueHinein(k) ? fsEintrag("nav.list", "type", "1", nullptr) : "";
      }
      if (!k.empty() && fsSetzen("nav.action.selectItem", k)) {
        if (drin) radio()->menueOrt = quelle + "." + weg;  // das Menü bleibt im Sender stehen
        radio()->menueLief = quelle + "." + weg + "\t" + name; merken("Aus dem Menü angewählt: %s", name.c_str()); return;
      }
      name.clear(); continue;
    }
    if (!fsSetzen(a.art == PLATZ ? "nav.action.selectPreset" : "nav.action.selectItem", std::to_string(nr))) continue;
    merken("%s %d in Quelle %s angewählt", a.art == PLATZ ? "Favorit" : "Eintrag", (int)nr, quelle.c_str());
    return;
  }
  throw FsFehler{"Das Radio nimmt diese Auswahl gerade nicht an."};
}

// Fragt das Radio, wo es in der Podcast-Folge gerade ist
void folgeLesen() {
  if (folgeHier || eigeneSeite(fsLesen("sys.mode")) != "/podcast") return;
  { std::lock_guard<std::mutex> s(sperre); if (folgeFeld(F_FORMAT) != "MP3") return; }
  bool an = fsLesen("play.status") == "2";
  uint32_t wo = an ? strtoul(fsLesen("play.position").c_str(), nullptr, 10) : 0, dauer = an ? strtoul(fsLesen("play.info.duration").c_str(), nullptr, 10) : 0;
  std::lock_guard<std::mutex> s(nasSperre);
  folgeLaeuft = an;
  if (an && !folgeNeu && !folgeAb && !folgeHier) { folgeMs = wo; folgeOrt.dauer = dauer; }
}

// Sender am Radio anwählen, vorher notfalls einschalten und auf Internetradio stellen
// id 0 = Sender für die Musik vom NAS
void anwaehlen(uint32_t lauf, int id) {
  std::lock_guard<std::timed_mutex> menue(radio()->menue);
  bool eigenes = radio()->menueOrt == "-";  // sonst steht das Menü irgendwo beim Hersteller, und dort kann ein anderer Sender genauso heißen
  radio()->menueOrt = "-"; radio()->menueLief = "";
  struct Ersatz {
    void setzen(int id) { std::lock_guard<std::mutex> s(nasSperre); radio()->ersatzSender = id; }
    ~Ersatz() { setzen(0); }
  } ersatz;
  std::string name, titel, k; int gleiche = 0, davor = 0, ziel = id;  // Sender dürfen gleich heißen, dann zählt die Reihenfolge
  {
    std::lock_guard<std::mutex> s(sperre);
    for (auto& e : sender) if (id ? e.id == id : istNas(e.url)) { name = titel = e.name; ziel = e.id; if (istPodcast(e.url)) titel = folgeFeld(F_TITEL); }  // im Untermenü heißt der Podcast wie die Folge
    bool da = false;
    for (auto& e : sender) {
      if (id ? e.id == id : istNas(e.url)) da = true;
      if (e.name == name) { gleiche++; if (!da) davor++; }
    }
  }
  if (name.empty()) throw FsFehler{"Dieser Sender steht nicht mehr in der Liste."};
  ersatz.setzen(ziel);  // sonst ist nach dem Umschalten erst kurz der letzte Sender zu hören
  uint32_t vorher;
  { std::lock_guard<std::mutex> s(nasSperre); vorher = id ? radio()->abrufe : radio()->verbindungen; }
  auto verbunden = [&] {
    std::lock_guard<std::mutex> s(nasSperre);
    return id ? radio()->abrufe != vorher && radio()->abrufId == id : radio()->verbindungen != vorher;
  };
  bool umgestellt = false, hoertZu;
  { std::lock_guard<std::mutex> s(nasSperre); hoertZu = nasLaeuft && nasHoert == radio(); }
  if (!hoertZu) {
    if (fsLesen("sys.power") != "1") { fsSetzen("sys.power", "1"); umgestellt = true; delay(1500); }
    std::string art = fsInternetradio(), alt = fsLesen("sys.mode");
    if (art.empty()) merken("Quelle Internetradio nicht gefunden");
    else if (alt != art) {
      bool ok = fsSetzen("sys.mode", art);
      merken("Quelle %s -> %s%s", alt.c_str(), art.c_str(), ok ? "" : " abgelehnt"); umgestellt = true;
    }
  }
  // Nach dem Umschalten wählt das Radio von selbst seinen letzten Sender. Erst wenn es damit fertig ist, nimmt es einen neuen zuverlässig an.
  auto beruhigen = [&] {
    std::string st = "?"; uint32_t anfang = millis(), seit = anfang;
    while (millis() - anfang < 12000 && !nasVeraltet(lauf) && !verbunden()) {
      std::string n = fsLesen("play.status");
      if (n != st) { merken("Radio-Zustand %s", n.c_str()); st = n; seit = millis(); }
      if (millis() - anfang > 3000 && millis() - seit > (st == "2" ? 500 : 3000)) break;  // 2 = spielt
      delay(250);
    }
  };
  if (umgestellt) beruhigen();
  // Bleibt das Radio nach dem Umschalten dabei, oder kommt sein letzter Sender dazwischen?
  auto geblieben = [&] {
    if (!umgestellt) return true;
    for (int i = 0; i < 40; i++) {
      if (nasVeraltet(lauf)) return true;
      delay(100);
      std::lock_guard<std::mutex> s(nasSperre);
      if (radio()->abrufId == ziel) continue;
      merken("Radio ist zu Sender %d gewechselt", (int)radio()->abrufId);
      vorher = id ? radio()->abrufe : radio()->verbindungen;
      return false;
    }
    return true;
  };
  // Bleibt das Radio beim Verbinden mit einem Sender hängen, sagt es zu allem FS_OK und tut nichts mehr (27.12.2026, danach stürzte es ab).
  // Dann erst anhalten, notfalls kurz die Quelle wechseln. Hilft beides nicht, aufhören, statt es weiter mit Befehlen zu füttern.
  int haenger = 0;
  auto befreien = [&] {
    merken("Radio hängt beim Verbinden, Versuch %d", (int)++haenger);
    nasGeduldBis = millis() + 30000;
    if (haenger == 1) {
      fsSetzen("play.control", "0");
      for (int i = 0; i < 12 && fsLesen("play.status") == "1"; i++) delay(250);
      return;
    }
    std::string jetzt = fsLesen("sys.mode"), andere = fsAusweichquelle(jetzt);
    if (haenger > 2 || andere.empty()) throw FsFehler{"Das Radio hängt fest. Zieh kurz seinen Netzstecker."};
    fsSetzen("sys.mode", andere); delay(2000);
    if (nasVeraltet(lauf)) return;
    fsSetzen("sys.mode", jetzt); umgestellt = true; beruhigen();
  };
  uint32_t start = millis();
  for (int versuch = 0; millis() - start < 25000; versuch++) {
    if (nasVeraltet(lauf)) return;
    if (umgestellt && verbunden() && geblieben()) return;  // das Radio hat den Sender von selbst wieder gewählt
    if (versuch) delay(1000);
    if (!versuch && eigenes && gleiche == 1 && titel == name && fsLesen("nav.state") == "1") k = fsMenue(name, "1");
    if (k.empty()) {
      fsSetzen("nav.state", "0");
      if (!fsSetzen("nav.state", "1")) { merken("Menü gesperrt"); continue; }
      std::string g = fsMenue("Gondolink", "0");  // die eigenen Sender liegen in diesem Ordner, ohne Internet stehen sie gleich oben
      if (!g.empty()) { if (!fsSetzen("nav.action.navigate", g)) { merken("Menü lässt sich nicht öffnen"); continue; } delay(300); }
      k = fsMenue(name, "0", davor);
      if (k.empty() || !fsSetzen("nav.action.navigate", k)) { merken(k.empty() ? "Sender fehlt im Menü" : "Menü lässt sich nicht öffnen"); k = ""; continue; }
      delay(300); k = fsMenue(titel, "1");
      if (k.empty()) k = fsEintrag("nav.list", "type", "1", nullptr);  // das Radio zeigt den Titel vielleicht anders, zu spielen gibt es hier nur diesen einen
      if (k.empty()) { merken("Sender fehlt im Untermenü"); continue; }
    }
    uint32_t geholt;
    { std::lock_guard<std::mutex> s(nasSperre); geholt = radio()->abrufe; }
    auto regtSich = [&] { std::lock_guard<std::mutex> s(nasSperre); return radio()->abrufe != geholt; };
    if (!fsSetzen("nav.action.selectItem", k)) { merken("Anwählen abgelehnt"); k = ""; continue; }
    merken("Angewählt: %s", name.c_str());
    for (int i = 0; i < 100; i++) { if (nasVeraltet(lauf)) return; if (verbunden()) { if (geblieben()) return; break; }
      if (i == 40 && !regtSich() && fsLesen("play.status") == "1") { befreien(); start = millis(); break; }  // sonst holt es den Sender sofort ab
      delay(100);
    }
    k = "";
  }
  throw FsFehler{"Der Sender „" + name + "“ lässt sich am Radio nicht anwählen."};
}

// Solange kein Radio bekannt ist, einmal in der Minute danach suchen
void radioSuchen() {
  static uint32_t zuletzt = 0;
  { std::lock_guard<std::mutex> s(nasSperre); if (radiosZahl()) return; }
  if (zuletzt && millis() - zuletzt < 60000) return;
  zuletzt = millis();
  std::string ort;
  for (auto art : FRONTIER_RADIO) if (ort.empty()) ort = geraeteSuchen(art);
  size_t a = ort.find("//"), b = a == std::string::npos ? a : ort.find_first_of(":/\n", a + 2);
  IPAddress ip;
  if (b == std::string::npos || !ip.fromString(ort.substr(a + 2, b - a - 2).c_str())) return;
  bool nochKeins;
  { std::lock_guard<std::mutex> s(nasSperre); nochKeins = !radiosZahl(); }
  if (nochKeins) radioAnlegen(ip.toString().c_str());
}

// Name und Kennung nachsehen, wenn sonst nichts zu tun ist. Hat der Router die Adressen neu verteilt, fällt es hier auf.
void radioPruefen() {
  Radio* r = nullptr;
  for (auto& x : radios) if (x.nr && x.pruefen && (int32_t)(millis() - x.pruefenAb) >= 0) r = &x;
  if (!r) return;
  r->pruefen = false; meinRadio = r;
  std::string name, kennung;
  try { name = menueText(fsLesen("sys.info.friendlyName")); kennung = menueText(fsLesen("sys.info.radioId")); } catch (FsFehler&) { return; }  // antwortet es wieder, kommt es noch einmal dran
  Radio *alt = nullptr, *frei = nullptr; bool doppelt;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    if (!r->nr) return;
    int nr = 0; bool anderes = !kennung.empty() && !r->kennung.empty() && r->kennung != kennung;
    for (auto& x : radios) { nr = std::max(nr, x.nr); if (!x.nr) frei = &x; else if (&x != r && !kennung.empty() && x.kennung == kennung) alt = &x; }
    doppelt = alt && !anderes;
    if (anderes && !alt && frei) { alt = frei; alt->leeren(); alt->nr = nr + 1; }  // das bisherige behält seine Nummer, nur seine Adresse ist gerade unbekannt
    if (alt) radioTauschen(*r, *alt);
    if (!kennung.empty()) r->kennung = kennung;
    if (!name.empty()) r->name = name;
  }
  if (alt) merken("Radio %d hat jetzt die Adresse %s", r->nr, r->ip.c_str());
  if (doppelt) radioEntfernen(*alt);
  radiosSpeichern();
}

// Das Radio speichert nur den Sender, der gerade spielt (play.addPreset, am 27.12.2026 bei DAB gemessen). Ein belegter Platz wird dabei
// überschrieben, leeren lässt er sich von außen nicht. Die Plätze zählen hier ab 0, an der Fernbedienung ab 1.
void platzMerken(const NasAuftrag& a) {
  std::string name, quelle, davor; bool laeuft = false;
  auto lies = [](const char* was) { std::string n = klartext(fsLesen(was)); n.erase(n.find_last_not_of(' ') + 1); return n; };
  if (a.art == RADIOSENDER) {
    quelle = fsInternetradio();
    std::lock_guard<std::mutex> s(sperre);
    for (auto& e : sender) if (e.id == a.id) name = e.name;
  } else if (a.art == EINTRAG) {
    quelle = std::to_string(a.quelle);
    std::string alt = "\n" + dateiLesen(listeDatei('s', quelle).c_str()), nr = "\n" + std::to_string(a.id) + "\t";
    size_t i = alt.find(nr);
    if (i != std::string::npos) { i += nr.size(); name = alt.substr(i, alt.find('\n', i) - i); }
  } else if (a.art == MENUE) {
    quelle = std::to_string(a.quelle);
    std::lock_guard<std::mutex> s(nasSperre); name = radio()->menueName;
    laeuft = radio()->menueLief == quelle + "." + radio()->menueWahl + "\t" + name;
  } else quelle = fsLesen("sys.mode");
  auto inhalt = [&](const std::string& liste) {
    std::string l = "\n" + liste, nr = "\n" + std::to_string(a.platz) + "\t"; size_t i = l.find(nr);
    return i == std::string::npos ? "" : l.substr(i + nr.size(), l.find('\n', i + 1) - i - nr.size());
  };
  std::string vorher = inhalt(dateiLesen(listeDatei('f', quelle).c_str()));  // das stand auf der Webseite
  if (a.art != MERKEN) {
    if (name.empty()) throw FsFehler{"Dieser Sender steht nicht mehr in der Liste."};
    if (a.art == MENUE) davor = lies("play.info.name");
    laeuft = laeuft && davor == name && fsLesen("play.status") == "2" && fsLesen("sys.mode") == quelle;
    if (a.art == RADIOSENDER) anwaehlen(a.lauf, a.id);
    else if (!laeuft) platzSpielen(a);  // läuft er schon, muss ihn niemand noch einmal im Menü suchen
  }
  int gut = 0;
  auto passt = [&](uint32_t start) {  // im Menü des Herstellers heißt ein Sender manchmal anders, als er sich beim Spielen nennt
    std::string n = lies("play.info.name");
    return n == name || (a.art == MENUE && !n.empty() && (n != davor || millis() - start > 8000));
  };
  for (uint32_t start = millis(); gut < 3; delay(400)) {
    if (nasVeraltet(a.lauf)) return;
    if (millis() - start > 15000) throw FsFehler{"Nicht gespeichert, der Sender spielt nicht."};
    gut = fsLesen("play.status") == "2" && fsLesen("sys.mode") == quelle && (name.empty() || passt(start)) ? gut + 1 : 0;
  }
  if (a.art == MENUE) name = lies("play.info.name");
  std::lock_guard<std::timed_mutex> m(radio()->menue);
  if (!menueOffen()) throw FsFehler{"Das Radio hat den Sender nicht gespeichert."};
  if (inhalt(listeHolen(true, quelle)) != vorher) throw FsFehler{"Auf diesem Platz liegt am Radio inzwischen etwas anderes. Wähl ihn bitte noch einmal."};
  bool ok = fsSetzen("play.addPreset", std::to_string(a.platz));
  merken("Platz %d%s%s", (int)a.platz + 1, ok ? ": " : " abgelehnt: ", name.c_str());
  for (int i = 0; ok && i < 5; i++) {  // das Radio sagt auch dann FS_OK, wenn es nichts tut, deshalb nachlesen
    delay(500);
    if (nasVeraltet(a.lauf)) return;
    if (!menueOffen()) continue;
    std::string da = inhalt(listeHolen(true, quelle));
    if (name.empty() ? !da.empty() : da == name) return;
  }
  throw FsFehler{"Das Radio hat den Sender nicht gespeichert."};
}
void nasStarten(NasArt art, int id = 0, int quelle = 0, int platz = -1, Radio* r = radio());
bool folgeVorbereiten();
void nasWeiter() {  // das laufende Lied ist aus der Liste genommen: das nächste spielen, nach dem letzten anhalten
  bool ende;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    nasWaehlen(nasFolgt(nasNr)); ende = nasNr >= nasAnzahl();
    if (ende) nasNr = nasStelle(0);
  }
  nasStarten(ende ? ANHALTEN : ANWAEHLEN, 0, 0, -1, nasRadio);
}
// Der älteste wartende Auftrag. Je Radio wartet nur der neueste
Radio* nasAuftragHolen(NasAuftrag& a) {
  Radio* r = nullptr;
  std::lock_guard<std::mutex> s(nasSperre);
  for (auto& x : radios) if (x.wartet && (!r || (int32_t)(x.wartet - r->wartet) < 0)) r = &x;
  if (r) { a = r->auftrag; r->wartet = 0; r->waehltMusik = a.art == ANWAEHLEN; }
  return r;
}
void nasSteuerung(void*) {
  nasGeduldig = xTaskGetCurrentTaskHandle();
  int geprueft = -1;
  for (;;) {
    NasAuftrag a; NasWechsel w;
    radioSuchen();
    Radio* r = nasAuftragHolen(a);
    if (!r && ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100))) r = nasAuftragHolen(a);
    if (r) {
      meinRadio = r;
      nasGeduldBis = millis() + 25000;
      try {
        if (a.art == ANHALTEN) { try { folgeLesen(); } catch (FsFehler&) {} fsSetzen("play.control", "0"); if (r == folgeRadio) folgeLaeuft = false; continue; }  // 1 schaltet um und würde ein angehaltenes Radio wieder starten
        if (a.art == FOLGE) {
          bool neu, ab; { std::lock_guard<std::mutex> s(nasSperre); neu = folgeNeu; folgeNeu = false; if (neu) folgeVorn(); ab = folgeAb = folgeAb || folgeMs; }
          // Pause und Springen kann das Radio hier nicht (27.12.2026 gemessen). Angehalten (6) startet es die Folge auf Zuruf neu, das geht schneller als über das Menü.
          bool da = !neu && eigeneSeite(fsLesen("sys.mode")) == "/podcast";
          if (da && ab) { fsSetzen("play.control", "0"); for (int i = 0; i < 12 && fsLesen("play.status") != "6"; i++) delay(250); }
          if (ab && !folgeHier && !folgeVorbereiten()) {
            { std::lock_guard<std::mutex> s(nasSperre); folgeVorn(); }
            nasSagen("Diese Folge lässt sich nicht mittendrin starten, sie beginnt von vorn.");
          }
          if (da && fsLesen("play.status") == "6") {
            uint32_t vorher; { std::lock_guard<std::mutex> s(nasSperre); vorher = radio()->abrufe; }
            fsSetzen("play.control", "1");
            da = false;
            for (int i = 0; i < 30 && !da; i++) { delay(100); std::lock_guard<std::mutex> s(nasSperre); da = radio()->abrufe != vorher; }
            if (da) continue;
          }
          anwaehlen(a.lauf, a.id); continue;
        }
        if (a.art == AUS || a.art == AN) { fsSetzen("sys.power", a.art == AN ? "1" : "0"); continue; }
        if (a.art == QUELLE) {
          if (fsLesen("sys.power") != "1") { fsSetzen("sys.power", "1"); delay(1500); }
          radio()->umgeschaltet = millis();
          if (!fsSetzen("sys.mode", std::to_string(a.id))) nasSagen("Das Radio nimmt diese Quelle gerade nicht an.");
          continue;
        }
        if (a.platz >= 0) { platzMerken(a); continue; }
        if (a.art == RADIOSENDER) { anwaehlen(a.lauf, a.id); continue; }
        if (a.art == NOCHMAL) { fsSetzen("play.control", "1"); continue; }
        if (a.art == PLATZ || a.art == EINTRAG || a.art == MENUE) { platzSpielen(a); continue; }
        int nr; { std::lock_guard<std::mutex> s(nasSperre); nr = nasNr; }
        if (!nasCoverPruefen(nr, nasJetzt, true, a.lauf)) throw FsFehler{GERAET_WEG};
        geprueft = -1;
        anwaehlen(a.lauf, 0);
      } catch (FsFehler& f) { if (!nasVeraltet(a.lauf)) nasSagen(f.text); }
      std::lock_guard<std::mutex> s(nasSperre); r->waehltMusik = false;
    } else if (xQueueReceive(nasWechsel, &w, 0)) {
      meinRadio = w.radio;
      while ((int32_t)(w.zeit - millis()) > 0 && !nasVeraltet(w.lauf)) delay(20);  // erst zu Ende hören
      nasGeduldBis = millis() + 10000;
      if (!nasVeraltet(w.lauf)) try {
        if (w.nr < 0) {
          bool mehr;  // eben noch etwas angehängt oder das Wiederholen eingeschaltet
          { std::lock_guard<std::mutex> s(nasSperre); int n = nasFolgt(nasNr); mehr = n < nasAnzahl(); nasWaehlen(mehr ? n : nasStelle(0)); }
          if (mehr) nasStarten(ANWAEHLEN); else fsSetzen("play.control", "0");
        }
        else {
          bool fehlt;
          { std::lock_guard<std::mutex> s(nasSperre); nasWaehlen(w.nr); fehlt = nasFehlt(w.nr); if (!fehlt) nasJetzt = nasNaechstes; }
          { std::lock_guard<std::mutex> s(nasSperre); w.radio->waehltMusik = !fehlt; }
          if (fehlt) nasWeiter(); else anwaehlen(w.lauf, 0);  // eben noch aus der Liste genommen
        }
      } catch (FsFehler& f) { nasSagen(f.text); }
      { std::lock_guard<std::mutex> s(nasSperre); w.radio->waehltMusik = false; }
      nasWechselOffen = false;
    } else if (nasVorbereiten >= 0 && nasVorbereiten != geprueft) {
      geprueft = nasVorbereiten; nasCoverPruefen(geprueft, nasNaechstes);
    } else {  // in Ruhe das Cover bereithalten, falls der Sender direkt am Radio gewählt wird
      int nr = -1;
      { std::lock_guard<std::mutex> s(nasSperre); if (!nasLaeuft && nasAnzahl() && nasJetzt.nr != nasNr) nr = nasNr; }
      if (nr >= 0) nasCoverPruefen(nr, nasJetzt); else if (!nasWechselOffen) radioPruefen();
    }
  }
}

// ---------- MP3 lesen: liefert ganze Rahmen, lässt Anhängsel wie eingebettete Bilder weg
struct Mp3 {
  std::unique_ptr<Quelle> a;
  std::function<Quelle*(size_t)> holen;  // öffnet das Lied ab einem Byte, nullptr = geht nicht
  bool aufgeben = false;                 // nicht noch einmal versuchen
  uint8_t t[4096]; int da = 0, ort = 0, abrisse = 0; size_t gelesen = 0;
  uint32_t muster = 0, rahmenZahl = 0; bool zuEnde = false;  // rahmenZahl steht bei manchen Liedern am Anfang

  bool oeffnen(size_t ab = 0) {
    a.reset(); gelesen = ab; da = ort = 0; muster = 0; zuEnde = false;
    a.reset(holen(ab)); return a && (ab ? nachladen(4) : anfang());
  }
  uint32_t stelle() { return gelesen - (da - ort); }
  bool nachladen(int n) {  // mindestens n Bytes ab ort bereitstellen
    if (da - ort >= n) return true;
    memmove(t, t + ort, da - ort); da -= ort; ort = 0;
    while (da < n && !zuEnde) {
      int k = a->lesen(t + da, std::min((int)sizeof(t) - da, std::max(n - da, 1024)));
      if (k > 0) { da += k; gelesen += k; abrisse = 0; continue; }
      if (!k) { zuEnde = true; break; }
      for (;;) {  // abgerissen: an derselben Stelle weiterlesen
        if (++abrisse > 4 || aufgeben) { zuEnde = true; break; }
        delay(300); a.reset();
        a.reset(holen(gelesen));
        if (a) break;
      }
    }
    return da >= n;
  }
  static int id3(const uint8_t* p) {  // Länge der Angaben vor der Musik, 0 = keine
    return memcmp(p, "ID3", 3) ? 0 : 10 + ((p[6] & 127) << 21 | (p[7] & 127) << 14 | (p[8] & 127) << 7 | (p[9] & 127)) + (p[5] & 16 ? 10 : 0);
  }
  bool anfang() {  // ID3 überspringen
    while (int n = nachladen(10) ? id3(t + ort) : 0) {
      while (n > 0) { if (!nachladen(1)) return false; int k = std::min(n, da - ort); ort += k; n -= k; }
    }
    return nachladen(4);
  }
  // Länge und Dauer eines Rahmens, 0 = keiner
  static int laenge(const uint8_t* p, uint32_t* us) {
    static const uint16_t kbit[2][16] = {{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
      {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}};
    static const uint32_t takt[4] = {44100, 48000, 32000, 0};
    int art = p[1] >> 3 & 3;  // 3 = MPEG 1, 2 = MPEG 2, 0 = MPEG 2.5
    if (p[0] != 0xFF || (p[1] & 0xE6) != 0xE2 || art == 1) return 0;
    uint32_t hz = takt[p[2] >> 2 & 3] >> (art == 3 ? 0 : art == 2 ? 1 : 2), k = kbit[art != 3][p[2] >> 4];
    if (!hz || !k) return 0;
    if (us) *us = (art == 3 ? 1152000000ull : 576000000ull) / hz;
    return (art == 3 ? 144000 : 72000) * k / hz + (p[2] >> 1 & 1);
  }
  static uint32_t kennzeichen(const uint8_t* p) { return p[1] << 8 | (p[2] & 0x0C); }
  int rahmen(const uint8_t*& p, uint32_t& us) {  // 0 = Lied zu Ende
    while (nachladen(4)) {
      p = t + ort;
      int n = laenge(p, &us);
      if (n && (!muster || muster == kennzeichen(p)) && nachladen(n)) {
        p = t + ort;
        bool gut = muster != 0;
        if (!gut) {  // am Anfang nur glauben, wenn gleich noch ein Rahmen folgt
          gut = nachladen(n + 4); p = t + ort;
          gut = gut && laenge(p + n, nullptr) && kennzeichen(p + n) == kennzeichen(p);
          if (gut) {
            muster = kennzeichen(p);
            int s = 4 + (p[1] & 8 ? (p[3] >> 6 == 3 ? 17 : 32) : (p[3] >> 6 == 3 ? 9 : 17));
            if (!memcmp(p + s, "Xing", 4) || !memcmp(p + s, "Info", 4) || !memcmp(p + 36, "VBRI", 4)) {  // nur Verzeichnis, kein Ton
              if (p[s] != 'V' && p[s + 7] & 1) rahmenZahl = p[s + 8] << 24 | p[s + 9] << 16 | p[s + 10] << 8 | p[s + 11];
              ort += n; continue;
            }
          }
        }
        if (gut) { ort += n; return n; }
      }
      ort++;
    }
    return 0;
  }
};

// ---------- Sender: eine Verbindung zur Zeit, die neueste gilt
struct Gast { int c; bool meta, folge; Radio* radio; };  // radio = nullptr: etwas anderes hört zu, etwa ein Musikprogramm
QueueHandle_t nasGaeste;  // Verbindungen, die auf nasSender warten
struct Hoerer {
  int c; bool meta = false; int bisMeta = NAS_METAABSTAND;
  std::string titel, gesendet = "\x01";
  uint32_t start = millis(); uint64_t us = 0;  // Dauer der bisher gesendeten Musik

  bool alles(const uint8_t* p, size_t n) {
    while (n) { int k = send(c, p, n, 0); if (k <= 0) return false; p += k; n -= k; }
    return true;
  }
  bool musik(const uint8_t* p, int n) {
    while (n) {
      int k = meta ? std::min(n, bisMeta) : n;
      if (!alles(p, k)) return false;
      p += k; n -= k; bisMeta -= k;
      if (meta && !bisMeta) {
        std::string t;
        if (titel != gesendet) t = "StreamTitle='" + latin1(titel).substr(0, 900) + "';";
        gesendet = titel; bisMeta = NAS_METAABSTAND;
        t.resize((t.size() + 15) / 16 * 16);
        t.insert(t.begin(), (char)(t.size() / 16));
        if (!alles((const uint8_t*)t.data(), t.size())) return false;
      }
    }
    return true;
  }
  static std::string latin1(const std::string& t) {
    std::string r;
    for (size_t i = 0; i < t.size(); i++) {
      uint8_t z = t[i];
      if (z < 128) r += (char)z;
      else if ((z == 0xC2 || z == 0xC3) && i + 1 < t.size()) r += (char)(z << 6 | (t[++i] & 63));
      else if (z == 0xE2 && i + 2 < t.size() && (uint8_t)t[i + 1] == 0x80) {  // typografische Zeichen
        uint8_t c = t[i += 2];
        r += c == 0x93 || c == 0x94 ? "-" : c >= 0x98 && c <= 0x9B ? "'" : c >= 0x9C && c <= 0x9F ? "\"" : c == 0xA6 ? "..." : " ";
      }
      else if (z >= 0xC0) r += '?';
    }
    return r;
  }
  bool warten(int ms) {  // false = Verbindung weg oder eine neue ist da
    fd_set f; FD_ZERO(&f); FD_SET(c, &f);
    timeval z = {0, ms * 1000};
    int n = select(c + 1, &f, nullptr, nullptr, &z);
    if (uxQueueMessagesWaiting(nasGaeste)) return false;
    char weg[64];
    return n <= 0 || recv(c, weg, sizeof(weg), 0) > 0;
  }
  bool kopf() {
    std::string k = "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nCache-Control: no-cache, no-store\r\nConnection: close\r\nicy-name: Gondolink\r\n";
    if (meta) k += "icy-metaint: " + std::to_string(NAS_METAABSTAND) + "\r\n";
    k += "\r\n"; start = millis();
    return alles((const uint8_t*)k.data(), k.size());
  }
  int vorrat() { return (int64_t)(us / 1000) - (int32_t)(millis() - start); }
};

// Schickt das geöffnete Lied und merkt sich in ziel, was schon zu hören war, damit es nach einer Pause dort weitergeht.
// nr = Lied der Liste, -1 = Podcast-Folge. false = das Radio ist weg
bool liedSenden(Hoerer& h, Mp3& m, Ort& ziel, Ort o, uint32_t& von, uint32_t lauf, int nr, uint32_t& rahmen) {
  const uint8_t* p; uint32_t us, wach = 0; int n; uint64_t bytes = 0, zeit = 0;
  while ((n = m.rahmen(p, us))) {
    if (h.vorrat() < 0) h.start = millis() - h.us / 1000;  // Vorrat war leer, das Radio hat gewartet
    while (h.vorrat() > NAS_VORLAUF) if (!h.warten(20)) return false;
    if (!h.musik(p, n)) return false;
    h.us += us; zeit += us; bytes += n;
    if (!(++rahmen % 32) && !h.warten(0)) return false;
    if ((rahmen % 32 == 1 || nasSprung) && o.ganz > o.ton) {
      if (m.rahmenZahl) { o.dauer = (uint64_t)m.rahmenZahl * us / 1000; o.fest = true; m.rahmenZahl = 0; }
      if (!o.fest) o.dauer = (o.ganz - o.ton) * zeit / bytes / 1000;
      uint32_t s = m.stelle(), v = (std::max(0, h.vorrat()) + NAS_ANLAUF) * 1000ull * bytes / zeit;
      o.ab = s > von + v ? s - v : von;
      bool sprung = false;
      {
        std::lock_guard<std::mutex> s(nasSperre);
        if (lauf == radio()->lauf && (nr < 0 || nasNr == nr)) { if (nasSprung) { von = ziel.ab; sprung = true; } else ziel = o; }
        nasSprung = false;
      }
      if (sprung && !m.oeffnen(von)) break;
    }
    if (millis() - wach > 5000) {
      wachHalten(); wach = millis();
      std::lock_guard<std::mutex> s(nasSperre); if (nasStopp && lauf == radio()->lauf) return false;
    }
  }
  return true;
}

// Eine Podcast-Folge beim Anbieter. Zuerst ohne Verschlüsselung, denn die belegt dauernd rund 45 KB
struct FolgenAbruf : Quelle {
  TlsPlatz allein{tlsEigene, std::defer_lock};
  std::unique_ptr<NetworkClient> c; std::unique_ptr<HTTPClient> h; int rest = 0; bool sicher = false;
  bool oeffnen(const std::string& adresse, size_t ab) {
    std::string wo = adresse.substr(adresse.find("//") + 2);
    for (int schritt = 0; schritt < 8; schritt++) {
      h.reset(); c.reset();
      if (sicher) {
        if (!allein.owns_lock() && !tlsPlatz(allein)) return false;
        auto* s = new NetworkClientSecure; s->setInsecure(); s->setHandshakeTimeout(8); c.reset(s);
      } else { if (allein.owns_lock()) allein.unlock(); c.reset(new NetworkClient); }
      h.reset(new HTTPClient);
      h->useHTTP10(true); h->setConnectTimeout(5000); h->setTimeout(8000); h->setUserAgent("Mozilla/5.0 (Gondolink)");
      if (!h->begin(*c, ((sicher ? "https://" : "http://") + wo).c_str())) return false;
      h->addHeader("Range", ("bytes=" + std::to_string(ab) + "-").c_str());
      int code = h->GET();
      if (code == 206) { rest = h->getSize(); if (rest > 0) ganz = rest + ab; return rest > 0; }
      std::string ziel = code >= 301 && code <= 308 ? h->getLocation().c_str() : "";
      if (!ziel.empty()) {
        size_t a = ziel.find("//");
        ziel = a == std::string::npos || a > 6 ? wo.substr(0, wo.find('/')) + ziel : ziel.substr(a + 2);
        if (ziel != wo) { wo = ziel; sicher = false; continue; }
      }
      if (sicher) { merken("Folge nicht erreichbar: %d", (int)code); return false; }
      sicher = true;  // den gibt es nur verschlüsselt
    }
    return false;
  }
  int lesen(uint8_t* p, int n) override {
    if (sicher && tlsWartet) return -1;  // kurz Platz machen, danach geht es hier weiter
    n = std::min(n, rest);
    if (n <= 0) return 0;
    for (uint32_t start = millis(); millis() - start < 8000 && (c->available() || c->connected()); delay(5)) {  // readBytes() liest hier nicht verschlüsselt
      int k = c->read(p, n);
      if (k > 0) { rest -= k; return k; }
      if (sicher && tlsWartet) break;
    }
    return -1;
  }
};
Quelle* folgeHolen(size_t ab) {
  std::string wo; { std::lock_guard<std::mutex> s(sperre); wo = folgeFeld(F_ADRESSE); }
  std::unique_ptr<FolgenAbruf> a(new FolgenAbruf);
  return a->oeffnen(wo, ab) ? a.release() : nullptr;
}
// Rechnet die Stelle, an der es weitergehen soll, in Bytes um. false = der Anbieter macht das nicht mit
bool folgeVorbereiten() {
  std::unique_ptr<Quelle> a(folgeHolen(0));
  uint8_t t[10]; Ort o;
  if (!a || a->lesen(t, 10) != 10) return false;
  o.ganz = a->ganz; o.ton = Mp3::id3(t);
  std::lock_guard<std::mutex> s(nasSperre);
  o.dauer = folgeOrt.dauer;
  if (!folgeAb || !o.dauer || o.ton >= o.ganz) return false;
  o.ab = o.ton + (uint64_t)(o.ganz - o.ton) * std::min(folgeMs, o.dauer / 1000 * 995) / o.dauer;
  folgeOrt = o; folgeHier = true;
  return true;
}
void folgeBedienen(Hoerer& h) {
  Ort o; uint32_t lauf, von, rahmen = 0; std::unique_ptr<Mp3> m(new Mp3);
  { std::lock_guard<std::mutex> s(nasSperre); o = folgeOrt; lauf = radio()->lauf; nasStopp = nasSprung = false; }
  { std::lock_guard<std::mutex> s(sperre); h.titel = folgeFeld(F_TITEL); }
  m->holen = folgeHolen; von = o.ab;
  if (!h.kopf() || !m->oeffnen(von)) return;
  merken("Folge ab Byte %u, frei %u", (unsigned)von, (unsigned)freierSpeicher());
  if (!liedSenden(h, *m, folgeOrt, o, von, lauf, -1, rahmen)) return;
  m.reset();
  while (h.vorrat() > 0) if (!h.warten(50)) return;
  { std::lock_guard<std::mutex> s(nasSperre); if (lauf != radio()->lauf) return; folgeVorn(); }
  nasStarten(ANHALTEN);  // zu Ende
}

bool nasBedienen(Hoerer& h) {  // false = nichts zu spielen
  static int fehler = 0;  // Lieder hintereinander, die nicht gingen
  int nr, anzahl; uint32_t lauf; const bool amRadio = nasHoert;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    nr = nasNr; anzahl = nasAnzahl(); lauf = radio()->lauf; nasStopp = false; nasLaeuft = true;
    if (amRadio) radio()->verbindungen++;
  }
  bool kopf = false;
  auto neuAnwaehlen = [&] {  // zu Ende hören, dann das nächste Lied mit seinem Cover anwählen
    while (h.vorrat() > 0) if (!h.warten(50)) return true;
    { std::lock_guard<std::mutex> s(nasSperre); if (lauf != radio()->lauf) return true; nasWaehlen(nr); }
    nasStarten(ANWAEHLEN);
    for (int i = 0; i < 400; i++) if (!h.warten(50)) return true;
    return true;
  };
  while (nr < anzahl) {
    Lied l; Stueck g; std::unique_ptr<Mp3> m(new Mp3);
    m->holen = [&](size_t ab) -> Quelle* {
      if (!vomGeraet(l, g)) { std::unique_ptr<Abruf> a(new Abruf); return a->oeffnen(l.url, ab, 15000) ? a.release() : nullptr; }
      std::unique_ptr<StromLeser> a(new StromLeser);
      a->s = stromMitCover(nr, ab, nr + 1, [&] {
        if (!h.warten(50)) return false;
        std::lock_guard<std::mutex> s(nasSperre); return lauf == radio()->lauf && !nasStopp;
      });
      a->laenge = a->ganz = g.laenge;
      if (a->s) return a.release();
      m->aufgeben = true; return nullptr;
    };
    Ort o; uint32_t von;  // von = ab hier wird gespielt
    { std::lock_guard<std::mutex> s(nasSperre); anzahl = nasAnzahl(); if (lauf == radio()->lauf && nasNr == nr) { o = nasOrt; nasSprung = false; } von = o.ab; }
    bool da = nasLied(nr, l), offen = da && m->oeffnen(von);
    if (offen) { o.ganz = m->a->ganz; if (!von) o.ton = m->stelle(); }
    if (m->aufgeben && !offen) { if (!nasVeraltet(lauf) && !uxQueueMessagesWaiting(nasGaeste)) nasSagen(GERAET_WEG); return kopf; }  // nicht, wenn das Radio nur neu verbunden hat
    if (!offen) {
      nasSagen("Nicht abspielbar: " + l.titel); { std::lock_guard<std::mutex> s(nasSperre); nr = nasFolgt(nr, false); anzahl = nasAnzahl(); }
      if (++fehler >= 5) { fehler = 0; break; }
      if (!amRadio || nr >= anzahl) continue;
      return neuAnwaehlen();
    }
    if (!kopf) {
      if (!h.kopf()) return true;
      kopf = true;
    }
    h.titel = l.titel; merken("NAS spielt %d: %s", (int)nr + 1, l.titel.c_str());
    nasVorbereiten = nr + 1 < anzahl ? nr + 1 : -1;
    uint32_t rahmen = 0;
    if (!liedSenden(h, *m, nasOrt, o, von, lauf, nr, rahmen)) return true;
    bool weg = m->aufgeben;
    m.reset();
    bool gut = rahmen || von, schluss = false;
    if (gut) fehler = 0; else { nasSagen("Kein MP3: " + l.titel); if (nasWieder) fehler++; }
    if (nasVeraltet(lauf)) { for (int i = 0; i < 300; i++) if (!h.warten(50)) return true; return true; }
    if (weg) { nasSagen(GERAET_WEG); return true; }
    bool wechsel, sprung;
    {
      std::lock_guard<std::mutex> s(nasSperre);
      int f = nasFolgt(nr, gut); bool wieder = f <= nr;
      if (wieder && fehler >= 5) { fehler = 0; schluss = true; }  // sonst liefe eine Liste ohne ein einziges MP3 ewig im Kreis
      else if (f == nr) { if (lauf == radio()->lauf) nasWaehlen(nr); continue; }  // dasselbe Lied geht ohne Pause weiter, von vorn muss das Radio neu anwählen
      int n = nasDanach(nr); anzahl = nasAnzahl();
      sprung = n > nr + 1 || (n < anzahl && nasNaechstes.nr != n); nr = n - 1;  // auch, wenn das nächste gerade erst dazukam
      if (wieder) { sprung = true; nr = f - 1; }
      wechsel = nr + 1 >= anzahl || (nasNaechstes.nr == nr + 1 && nasNaechstes.nummer != nasJetzt.nummer);
    }
    nr++;
    if (schluss) { nasStarten(ANHALTEN); return true; }
    if (sprung && nr < anzahl && amRadio) return neuAnwaehlen();
    if (wechsel && amRadio && rahmen) {
      NasWechsel w = {radio(), lauf, nr < anzahl ? nr : -1, millis() + std::max(0, h.vorrat()) + 500};
      nasWechselOffen = true; xQueueOverwrite(nasWechsel, &w);
      while (nasWechselOffen) if (!h.warten(50)) return true;
      if (nasVeraltet(lauf)) return true;
    }
    if (nr < anzahl) { std::lock_guard<std::mutex> s(nasSperre); if (lauf == radio()->lauf) nasWaehlen(nr); }
  }
  if (kopf && nr >= anzahl) { std::lock_guard<std::mutex> s(nasSperre); if (lauf == radio()->lauf) nasWaehlen(nasStelle(0)); }
  while (kopf && h.vorrat() > 0) if (!h.warten(50)) return true;
  return kopf;
}

void nasSender(void*) {
  for (;;) {
    Gast g; Hoerer h;
    xQueueReceive(nasGaeste, &g, portMAX_DELAY);
    h.c = g.c; h.meta = g.meta;
    meinRadio = g.radio ? g.radio : g.folge ? folgeRadio : nasRadio;
    { std::lock_guard<std::mutex> s(nasSperre); nasHoert = g.radio; }
    if (g.folge) folgeBedienen(h);
    else if (!nasBedienen(h)) {
      const char* nein = "HTTP/1.0 404 Not Found\r\nConnection: close\r\n\r\n";
      send(h.c, nein, strlen(nein), 0);
    }
    close(h.c);
    std::lock_guard<std::mutex> s(nasSperre); nasLaeuft = false; nasHoert = nullptr;
  }
}
// Ab jetzt bekommt dieses Radio die Musik aus dem ESP32, ein anderes wird angehalten. Aufrufer hält nasSperre
void auftragGeben(Radio* r, NasArt art, int id = 0, int quelle = 0, int platz = -1) {
  static uint32_t zahl = 0;
  r->auftrag = {art, ++r->lauf, id, quelle, platz}; if (!++zahl) zahl++; r->wartet = zahl;
  xTaskNotifyGive(nasSteuert);
}
void stromNehmen(Radio* r) {
  Radio* alt = stromRadio; stromRadio = r; r->verloren = 0;
  if (!alt || alt == r || !alt->nr) return;
  if (nasHoert == alt || alt->waehltMusik || (alt->wartet && alt->auftrag.art == ANWAEHLEN)) { alt->verloren = millis() | 1; auftragGeben(alt, ANHALTEN); }
}
// Darf diese Gegenstelle die Musik holen? Ein Radio, dem ein anderes sie eben abgenommen hat, versucht es manchmal von selbst noch einmal
bool stromErlaubt(Radio* r, bool folge) {  // Aufrufer hält nasSperre
  if (!r || r == stromRadio) return true;
  if (stromRadio && (nasHoert || (r->verloren && millis() - r->verloren < 10000))) return false;
  stromNehmen(r); (folge ? folgeRadio : nasRadio) = r;
  return true;
}
// Nimmt alle Verbindungen an: Das Radio geht weiter an nasSender, der Browser mit Musik wird zum Strom
void nasTuer(void*) {
  int l = socket(AF_INET, SOCK_STREAM, 0), an = 1;
  sockaddr_in a = {};
  a.sin_family = AF_INET; a.sin_port = htons(NAS_PORT); a.sin_addr.s_addr = INADDR_ANY;
  setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &an, sizeof(an));
  if (l < 0 || bind(l, (sockaddr*)&a, sizeof(a)) || listen(l, 2)) neustart("NAS-Anschluss");
  for (;;) {
    int c = accept(l, nullptr, nullptr);
    if (c < 0) { delay(100); continue; }
    wachHalten();
    timeval kurz = {5, 0}, lang = {10, 0};
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &lang, sizeof(lang)); setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &kurz, sizeof(kurz));
    std::string f; char t[256]; int n;
    while (f.size() < 2000 && f.find("\r\n\r\n") == std::string::npos && (n = recv(c, t, sizeof(t), 0)) > 0) f.append(t, n);
    bool pod = !f.compare(0, 17, "GET /podcast.mp3 ");
    Radio* wer; bool darf;
    { std::string ip = gegenstelle(c); std::lock_guard<std::mutex> s(nasSperre); wer = radioMitIp(ip); darf = (pod || !f.compare(0, 13, "GET /nas.mp3 ")) && stromErlaubt(wer, pod); }
    if (darf) {
      Gast g = {c, strcasestr(f.c_str(), "\r\nicy-metadata: 1") || strcasestr(f.c_str(), "\r\nicy-metadata:1"), pod, wer}, alt;
      if (xQueueReceive(nasGaeste, &alt, 0)) close(alt.c);  // die neueste gilt
      xQueueSend(nasGaeste, &g, 0);
    } else if (!stromAnnehmen(c, f)) {
      const char* nein = "HTTP/1.0 404 Not Found\r\nConnection: close\r\n\r\n";
      send(c, nein, strlen(nein), 0); close(c);
    }
  }
}

// ---------- Weboberfläche: GET /nas = Zustand, POST /nas = Befehl, POST /nasliste = neue Liste
// Stelle und Dauer in Sekunden
std::string sekunden(const Ort& o) { return std::to_string(o.ab > o.ton ? (uint32_t)((uint64_t)o.dauer * (o.ab - o.ton) / (o.ganz - o.ton) / 1000) : 0) + "\t" + std::to_string(o.dauer / 1000); }
std::string nasZustand() {
  int nr, anzahl; std::string r; Lied l; bool da;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    nr = nasNr; anzahl = nasNummer(nasAnzahl());
    char t[60]; snprintf(t, sizeof(t), "%d\t%d\t%d\t%08lx\t", nasLaeuft && radio() == nasRadio, nasNummer(nr), anzahl, (unsigned long)nasJetzt.nummer);
    r = t; da = !radio()->ip.empty();
    r += (da ? "1\t" : "0\t") + radio()->meldung + "\t";
  }
  Stueck g; da = nasLied(nr, l);
  Ort o; { std::lock_guard<std::mutex> s(nasSperre); o = nasOrt; }
  return r + (!da ? "" : vomGeraet(l, g) ? "/geraet" : "/musik") + "\t" + sekunden(o) + "\t" + l.titel;
}
// Bei UKW legt das Radio in den Favoriten nur die Frequenz ab, etwa „ 88.80MHz“. Den Namen dazu (RDS) merkt sich der ESP32: je Zeile
// Frequenz in kHz und Name. Anderswo sendet dort jemand anderes, deshalb zählt immer nur, was zuletzt zu hören war.
std::string ukwNamen() { return radioDatei("ukwnamen"); }
uint32_t khzAus(const std::string& t) {  // 0 = keine Frequenz
  char* rest; double mhz = strtod(t.c_str(), &rest);
  while (*rest == ' ') rest++;
  return mhz > 0 && mhz < 1000 && !strncasecmp(rest, "MHz", 3) ? lround(mhz * 1000) : 0;
}
// Mit jeder Abfrage der Webseiten, khz = 0: Gerade läuft kein UKW
void ukwNameMerken(const std::string& quelle, uint32_t khz, std::string name) {
  auto& jetzt = radio()->ukwJetzt; auto& seit = radio()->ukwSeit; auto& fertig = radio()->ukwFertig;
  if (khz != jetzt) { jetzt = khz; seit = millis(); fertig = false; return; }
  if (!khz || fertig) return;
  for (char& c : name) if ((uint8_t)c < 32) c = ' ';
  name.erase(0, name.find_first_not_of(' ')); name.erase(name.find_last_not_of(' ') + 1);
  if (khzAus(name)) name = "";
  // Der Name kommt rund 2 s nach dem Umstellen, vorher könnte es noch der alte sein. Kommt 20 s lang keiner, sendet hier niemand einen.
  if (millis() - seit < (name.empty() ? 20000 : 3000)) return;
  std::string favoriten = dateiLesen(listeDatei('f', quelle).c_str()), alt = dateiLesen(ukwNamen().c_str()), neu; bool dabei = false;
  for (size_t i = 0, e; i < favoriten.size(); i = e + 1) {
    e = std::min(favoriten.find('\n', i), favoriten.size());
    size_t t = favoriten.find('\t', i); if (t >= e) continue;
    uint32_t k = khzAus(favoriten.substr(t + 1, e - t - 1)); std::string z = std::to_string(k) + "\t";
    if (!k || ("\n" + neu).find("\n" + z) != std::string::npos) continue;
    if (k == khz) { dabei = true; if (!name.empty()) neu += z + name + "\n"; continue; }
    size_t a = ("\n" + alt).find("\n" + z);
    if (a != std::string::npos) neu += alt.substr(a, alt.find('\n', a) - a) + "\n";
  }
  if (!dabei) return;  // kein Favorit, das kann er aber noch werden
  fertig = true;
  if (neu != alt) dateiSchreiben(ukwNamen().c_str(), neu);
}
// Was läuft am Radio? an, Sender, Titel, die letzte Meldung, Lautstärke und Zahl der Stufen, getrennt durch Tabulator.
// mehr: dazu Nummer der Quelle, Adresse des Bilds, Seite der eigenen Musik, letzter echter Sender, Zustand (1 = verbindet, 2 = spielt),
// Stelle und Dauer in Sekunden, bei eigener Musik noch die Nummer des Lieds ab 0 und die Zahl der Lieder, dann 1 = stumm, 0 = nicht, leer = geht hier nicht,
// bei UKW die Frequenz in kHz, Wiederholen: 0 = aus, 1 = die ganze Liste, 2 = ein Lied, zuletzt die Nummer des Radios
std::string radioZustand(bool mehr) {  // manche Titel sind doppelt verpackt, daher zweimal klartext
  std::string& stufen = radio()->stufen;  // so viele Lautstärken kennt das Radio, 0 bis stufen - 1
  std::string an = "0", name, titel, meldung, laut, quelle, bild, stand, woher, wo = "0\t0", lied = "\t", stumm, khz;
  try {
    an = fsLesen("sys.power");
    if (an == "1") { name = klartext(klartext(fsLesen("play.info.name"))); titel = klartext(klartext(fsLesen("play.info.text"))); laut = fsLesen("sys.audio.volume"); }
    if (an == "1" && mehr) { quelle = fsLesen("sys.mode"); bild = klartext(fsLesen("play.info.graphicUri")); stand = fsLesen("play.status"); stumm = fsLesen("sys.audio.mute"); radio()->tonAus = stumm == "1"; woher = eigeneSeite(quelle); if (woher == "/podcast") folgeLesen(); if (istUkw(quelle)) khz = fsLesen("play.frequency"); }
    if (mehr) ukwNameMerken(quelle, strtoul(khz.c_str(), nullptr, 10), name);
    if (an == "1" && stufen.empty()) stufen = fsLesen("sys.caps.volumeSteps");
  } catch (FsFehler& f) { an = "-"; meldung = f.text; }
  if (woher == "/podcast") { std::lock_guard<std::mutex> s(sperre); name = folgeFeld(F_TITEL); titel = folgeFeld(F_PODCAST); }
  else if (!woher.empty()) {
    int nr; Lied l; char t[24];
    { std::lock_guard<std::mutex> s(nasSperre); nr = nasNr; }
    nasLied(nr, l); name = l.titel; titel = "";
    std::lock_guard<std::mutex> s(nasSperre);
    snprintf(t, sizeof(t), "/nas/%08lx.png", (unsigned long)nasJetzt.nummer); bild = nasJetzt.nummer ? t : "/nas.png";
    if (nasLaeuft) stand = "2"; else if (stand == "2") stand = "6";
    wo = sekunden(nasOrt); lied = std::to_string(nasNummer(nr)) + "\t" + std::to_string(nasNummer(nasAnzahl()));
  }
  else if (name.empty() && !quelle.empty() && quelle == std::to_string(radio()->irNummer)) {  // angehalten
    int id = echterSender(); bool fremd;
    { std::lock_guard<std::mutex> s(nasSperre); fremd = radio()->fremderSender; if (fremd) name = radio()->fremderName; }
    std::lock_guard<std::mutex> s(sperre);
    for (auto& e : sender) if (!fremd && e.id == id) name = e.name;
  }
  std::lock_guard<std::mutex> s(nasSperre);
  if (radio()->fremderSender && !name.empty() && quelle == std::to_string(radio()->irNummer)) radio()->fremderName = name;
  if (woher == "/podcast") wo = folgeHier ? sekunden(folgeOrt) : std::to_string(folgeMs / 1000) + "\t" + std::to_string(folgeOrt.dauer / 1000);
  if (!radio()->meldung.empty()) meldung = radio()->meldung;
  for (auto* t : {&name, &titel, &bild}) for (char& c : *t) if ((uint8_t)c < 32) c = ' ';
  return an + "\t" + name + "\t" + titel + "\t" + meldung + "\t" + laut + "\t" + stufen +
    (mehr ? "\t" + quelle + "\t" + bild + "\t" + woher + "\t" + std::to_string(radio()->fremderSender ? -1 : radio()->letzterSender) + "\t" + stand + "\t" + wo + "\t" + lied + "\t" + stumm + "\t" + khz + "\t" + std::to_string(nasWieder) + "\t" + std::to_string(radio()->nr) : "");
}
// Für die Startseite: eine Zeile zu Radio und ESP32 (am Ende 1 = Klang oder Schlummertimer lässt sich einstellen), dann je Quelle eine mit Nummer, Kennung, Name und wählbar 0 oder 1
std::string startAngaben() {
  Radio& r = *radio(); std::string &geraet = r.geraet, &quellen = r.quellen, &kann = r.kann;
  std::string ip, empfang, name;
  { std::lock_guard<std::mutex> s(nasSperre); ip = r.ip; }
  auto sauber = [](std::string t) { for (char& c : t) if ((uint8_t)c < 32) c = ' '; return t; };
  try {
    if (r.neuLesen || quellen.empty()) {
      r.neuLesen = false; quellen = kann = ""; geraet = "\t";
      name = sauber(klartext(fsLesen("sys.info.friendlyName"))); geraet = name + "\t" + sauber(klartext(fsLesen("sys.info.version")));
      std::string q;
      fsListe("sys.caps.validModes", [&](const std::string& k, auto f) { q += k + "\t" + sauber(f("id")) + "\t" + sauber(f("label")) + "\t" + f("selectable") + "\n"; return false; });
      kann = fsLesen("sys.sleep").empty() ? "0" : "1";
      fsListe("sys.caps.eqPresets", [&](const std::string&, auto) { kann = "1"; return true; });
      quellen = q;
      bool neu; { std::lock_guard<std::mutex> s(nasSperre); neu = r.nr && !name.empty() && r.name != name; if (neu) r.name = name; }
      if (neu) radiosSpeichern();
    }
    empfang = fsLesen("sys.net.wlan.rssi");
  } catch (FsFehler& f) {}  // die Meldung dazu zeigt radioZustand
  size_t zahl; { std::lock_guard<std::mutex> s(sperre); zahl = sender.size(); }
  return geraet + "\t" + ip + "\t" + empfang + "\t" + WiFi.localIP().toString().c_str() + "\t" + std::to_string(WiFi.RSSI()) + "\t" +
    std::to_string(millis() / 1000) + "\t" + std::to_string(zahl) + "\t" + kann + "\n" + quellen;
}
// UKW: tiefste und höchste Frequenz und Schrittweite in kHz, leer = das nennt dieses Radio nicht
std::string ukwBereich() {
  std::string& b = radio()->ukwBereich;
  if (b.size() < 5) b = fsLesen("sys.caps.fmFreqRange.lower") + "\t" + fsLesen("sys.caps.fmFreqRange.upper") + "\t" + fsLesen("sys.caps.fmFreqRange.stepSize");
  return b;
}
// Klang und Schlummertimer: eine Zeile mit der Nummer des Profils und den restlichen Sekunden, dann je Profil Nummer und Name.
// Jede Marke hat ihre eigenen Profile, deshalb kommt alles vom Radio. Leer = das kann dieses Radio nicht
std::string klangStand() {
  std::string r = fsLesen("sys.audio.eqPreset") + "\t" + fsLesen("sys.sleep") + "\n";
  fsListe("sys.caps.eqPresets", [&](const std::string& k, auto f) { r += k + "\t" + menueText(f("label")) + "\n"; return false; });
  return r;
}
// Radio einstellen: eine Zeile mit Name, Sprache, Abstand zu UTC in Sekunden, Sommerzeit, Quelle der Uhr, 0 = 12 oder 1 = 24 Stunden und Uhrzeit.
// Dann die Auswahl: s = Sprache, z = Zeitzone, q = Quelle der Uhr. Was dieses Radio nicht kennt, bleibt leer
std::string einstellungen() {
  std::string r = menueText(fsLesen("sys.info.friendlyName"));
  for (auto* n : {"sys.lang", "sys.clock.utcOffset", "sys.clock.dst", "sys.clock.source", "sys.clock.mode", "sys.clock.localTime"}) r += "\t" + fsLesen(n);
  r += "\n";
  fsListe("sys.caps.validLang", [&](const std::string& k, auto f) { r += "s\t" + k + "\t" + menueText(f("langlabel")) + "\n"; return false; });
  fsListe("sys.caps.utcSettingsList", [&](const std::string&, auto f) { r += "z\t" + f("time") + "\t" + menueText(f("region")) + "\n"; return false; });
  fsListe("sys.caps.clockSourceList", [&](const std::string& k, auto f) { r += "q\t" + k + "\t" + menueText(f("source")) + "\n"; return false; });
  return r;
}
void nasStarten(NasArt art, int id, int quelle, int platz, Radio* r) {
  std::lock_guard<std::mutex> s(nasSperre);
  if (!r->nr) { r->meldung = "Kein Radio gefunden. Spiele am Radio einmal einen Sender aus der Liste."; return; }
  if (art == ANWAEHLEN) { stromNehmen(r); nasRadio = r; } else if (r == nasRadio) stromWeg();
  if (art == FOLGE) folgeRadio = r;
  if (r == stromRadio) nasStopp = art == ANHALTEN || art == QUELLE || art == AUS;
  auftragGeben(r, art, id, quelle, platz);
}
// Der zuletzt gespielte Sender, sonst der erste der Liste, der nicht die eigene Musik ist
int echterSender() {
  int id; { std::lock_guard<std::mutex> s(nasSperre); id = radio()->letzterSender; }
  std::lock_guard<std::mutex> s(sperre);
  int erster = 0;
  for (auto& e : sender) if (!istEigen(e.url)) { if (e.id == id) return id; if (!erster) erster = e.id; }
  return erster;
}
bool spracheSetzen(const std::string& s);
bool nasBefehl(const std::string& t, int platz = -1) {
  // merke <Platz 0 bis 9> und dann eintrag ..., sender ... oder jetzt = auf diesem Platz am Radio speichern
  if (t.size() > 8 && !t.compare(0, 6, "merke ") && isdigit((uint8_t)t[6]) && t[7] == ' ') {
    std::string was = t.substr(8);
    if (was == "jetzt") { { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; } nasStarten(MERKEN, 0, 0, t[6] - '0'); return true; }
    return (!was.compare(0, 8, "eintrag ") || !was.compare(0, 6, "menue ") || !was.compare(0, 7, "sender ")) && nasBefehl(was, t[6] - '0');
  }
  if (!t.compare(0, 8, "sprache ")) return spracheSetzen(t.substr(8));
  if (!t.compare(0, 4, "pin ") && t.size() >= 8 && t.size() <= 12 && t.find_first_not_of("0123456789", 4) == std::string::npos) {
    { std::lock_guard<std::mutex> s(nasSperre); radio()->pin = t.substr(4); radio()->pruefen = true; }
    radiosSpeichern(); return true;
  }
  // radio <Nummer> = dieses steuert die Webseite ab jetzt, radio weg <Nummer> = vergessen
  if (!t.compare(0, 6, "radio ")) {
    bool weg = !t.compare(6, 4, "weg "); Radio* r;
    { std::lock_guard<std::mutex> s(nasSperre); r = radioNummer(atoi(t.c_str() + (weg ? 10 : 6))); if (r && !weg) gewaehlt = r; }
    if (r && weg) return radioEntfernen(*r);
    if (r) radiosSpeichern();
    return r;
  }
  if (t == "stopp" || t == "aus" || t == "an") { nasStarten(t == "stopp" ? ANHALTEN : t == "an" ? AN : AUS); return true; }
  if (t.size() == 7 && !t.compare(0, 6, "taste ") && t[6] >= '1' && t[6] <= '4') {  // CD und USB liest das Radio selbst: 1 = weiter, 2 = Pause, 3 = vor, 4 = zurück
    try { return fsSetzen("play.control", t.substr(6)); } catch (FsFehler& f) { return false; }
  }
  if (t == "leeren") {  // die Seite „Dieses Gerät“ hat ihre Auswahl verworfen
    std::lock_guard<std::mutex> s(nasSperre);
    stromWeg(); nasStellen.clear(); nasWaehlen(0); nasRadio->lauf++; nasJetzt = nasNaechstes = {}; nasVorbereiten = -1; radio()->meldung = "";
    return true;
  }
  if (!t.compare(0, 5, "ohne ")) {  // ein Lied weniger
    bool dran;
    {
      std::lock_guard<std::mutex> s(nasSperre);
      int nr = nasStelle(std::max(0, atoi(t.c_str() + 5)));
      if (nr >= nasAnzahl()) return false;
      nasOhne.resize(nasAnzahl()); nasOhne[nr] = true;
      dran = nr == nasNr;
      if (dran && !nasLaeuft) { nasWaehlen(nasDanach(nr)); if (nasNr >= nasAnzahl()) nasNr = nasStelle(0); }
      dran = dran && nasLaeuft;
    }
    if (dran) nasWeiter();
    return true;
  }
  if (t.size() == 8 && !t.compare(0, 7, "wieder ") && t[7] >= '0' && t[7] <= '2') {
    { std::lock_guard<std::mutex> s(nasSperre); nasWieder = t[7] - '0'; }
    Preferences p; if (p.begin("gondolink", false)) { p.putInt("wieder", t[7] - '0'); p.end(); }
    return true;
  }
  if (t == "stumm 0" || t == "stumm 1") {
    try { if (!fsSetzen("sys.audio.mute", t.substr(6))) return false; } catch (FsFehler& f) { return false; }
    radio()->tonAus = t[6] == '1'; return true;
  }
  if (!t.compare(0, 5, "laut ")) {  // wer die Lautstärke ändert, will auch etwas hören
    int n = atoi(t.c_str() + 5);
    try { return n >= 0 && n < 256 && fsSetzen("sys.audio.volume", std::to_string(n)) && (!radio()->tonAus || nasBefehl("stumm 0")); } catch (FsFehler& f) { return false; }
  }
  if (!t.compare(0, 4, "ukw ")) {  // Frequenz in kHz. Den Suchlauf startet „taste 3“ (aufwärts) oder „taste 4“
    try {
      std::string b = ukwBereich(); uint32_t n = strtoul(t.c_str() + 4, nullptr, 10), von = strtoul(b.c_str(), nullptr, 10), bis = strtoul(b.c_str() + b.find('\t') + 1, nullptr, 10);
      return von && n >= von && n <= bis && fsSetzen("play.frequency", std::to_string(n));
    } catch (FsFehler& f) { return false; }
  }
  if (!t.compare(0, 6, "stell ")) {  // stell <was> <Wert>, siehe einstellungen()
    const char* knoten[][2] = {{"name", "sys.info.friendlyName"}, {"sprache", "sys.lang"}, {"zone", "sys.clock.utcOffset"},
                               {"sommer", "sys.clock.dst"}, {"uhr", "sys.clock.source"}, {"stunden", "sys.clock.mode"}};
    size_t i = t.find(' ', 6); if (i == std::string::npos) return false;
    std::string was = t.substr(6, i - 6), wert = t.substr(i + 1);
    for (auto& k : knoten) if (was == k[0]) {
      if (was == "name" ? wert.size() > 128 || wert.find_first_not_of(' ') == std::string::npos || std::any_of(wert.begin(), wert.end(), [](char c) { return (uint8_t)c < 32; })
                        : wert.empty() || wert.size() > 6 || wert.find_first_not_of("0123456789", wert[0] == '-') != std::string::npos || wert == "-") return false;
      try { if (!fsSetzen(k[1], wert)) return false; } catch (FsFehler& f) { return false; }
      radio()->neuLesen = true; return true;
    }
    return false;
  }
  // klang <Nummer des Profils>, schlummer <Minuten>, 0 = aus. Das Radio zählt in Sekunden
  bool schlummer = !t.compare(0, 10, "schlummer ");
  if (schlummer || !t.compare(0, 6, "klang ")) {
    int n = atoi(t.c_str() + (schlummer ? 10 : 6));
    try { return n >= 0 && n < 256 && fsSetzen(schlummer ? "sys.sleep" : "sys.audio.eqPreset", std::to_string(schlummer ? n * 60 : n)); } catch (FsFehler& f) { return false; }
  }
  if (!t.compare(0, 7, "quelle ") && t.size() > 7 && t.find_first_not_of("0123456789", 7) == std::string::npos) {
    // Das Radio startet als Internetradio von selbst seinen letzten Sender, und das kann die eigene Musik sein. Gemeint ist aber ein Sender.
    int id = 0;
    try {
      if (fsLesen("sys.power") == "1" && fsLesen("sys.mode") == t.substr(7) && eigeneSeite(t.substr(7)).empty()) return true;  // läuft schon
      if (fsInternetradio() == t.substr(7)) id = echterSender();
    } catch (FsFehler& f) { return false; }
    { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; }
    if (id) { nasStarten(RADIOSENDER, id); return true; }
    nasStarten(QUELLE, atoi(t.c_str() + 7)); return true;
  }
  // platz <Quelle> <Nummer> = Favorit, eintrag <Quelle> <Nummer> = Sender dieser Quelle
  size_t z1 = t.find(' '), z2 = z1 == std::string::npos ? z1 : t.find(' ', z1 + 1);
  if ((!t.compare(0, 6, "platz ") || !t.compare(0, 8, "eintrag ")) && z2 != std::string::npos && z2 > z1 + 1 && z2 + 1 < t.size() &&
      t.find_first_not_of("0123456789 ", z1) == std::string::npos && t.find(' ', z2 + 1) == std::string::npos) {
    int q = atoi(t.c_str() + z1), n = atoi(t.c_str() + z2);
    { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; }
    nasStarten(t[0] == 'p' ? PLATZ : EINTRAG, n, q, platz); return true;
  }
  // menue <Quelle> <Weg> <Name> = Sender oder Folge aus dem Menü des Radios
  if (!t.compare(0, 6, "menue ") && z2 != std::string::npos) {
    size_t z3 = t.find(' ', z2 + 1);
    if (z3 == std::string::npos || z3 == z2 + 1 || z3 + 1 >= t.size() || t.find_first_not_of("0123456789.", z2 + 1) != z3) return false;
    { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; radio()->menueWahl = t.substr(z2 + 1, z3 - z2 - 1); radio()->menueName = t.substr(z3 + 1); }
    nasStarten(MENUE, 0, atoi(t.c_str() + 6), platz); return true;
  }
  if (t == "nochmal") { { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; } nasStarten(NOCHMAL); return true; }  // angehaltenen Sender aus dem Menü
  if (t == "folge") {
    int id = 0;
    { std::lock_guard<std::mutex> s(sperre); if (!folge.empty()) for (auto& e : sender) if (istPodcast(e.url)) id = e.id; }
    if (!id) return false;
    { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; }
    nasStarten(FOLGE, id); return true;
  }
  if (!t.compare(0, 7, "sender ")) {
    { std::lock_guard<std::mutex> s(nasSperre); radio()->meldung = ""; }
    nasStarten(RADIOSENDER, atoi(t.c_str() + 7), 0, platz); return true;
  }
  if (!t.compare(0, 4, "vor ")) {  // dasselbe in der Podcast-Folge
    uint32_t n = std::min(995ul, strtoul(t.c_str() + 4, nullptr, 10));
    {
      std::lock_guard<std::mutex> s(nasSperre);
      if (!folgeOrt.dauer) return false;
      radio()->meldung = "";
      if (folgeHier) { folgeOrt.ab = folgeOrt.ton + (uint64_t)(folgeOrt.ganz - folgeOrt.ton) * n / 1000; nasSprung = true; return true; }
      folgeMs = (uint64_t)folgeOrt.dauer * n / 1000; folgeAb = true;
      if (!folgeLaeuft) return true;
    }
    return nasBefehl("folge");
  }
  if (!t.compare(0, 6, "spule ")) {  // an diese Stelle im Lied springen, in Tausendsteln. Nach einer Pause geht es erst mit „fort“ weiter
    std::lock_guard<std::mutex> s(nasSperre);
    if (nasOrt.ganz <= nasOrt.ton) return false;
    nasOrt.ab = nasOrt.ton + (uint64_t)(nasOrt.ganz - nasOrt.ton) * std::min(995ul, strtoul(t.c_str() + 6, nullptr, 10)) / 1000;
    nasSprung = true; return true;
  }
  {
    std::lock_guard<std::mutex> s(nasSperre);
    int n = nasNummer(nasAnzahl()), jetzt = nasNummer(nasNr), nr = t == "fort" ? jetzt : t == "weiter" ? (nasWieder == 1 && jetzt + 1 >= n ? 0 : jetzt + 1) : t == "zurueck" ? std::max(0, jetzt - 1) : !t.compare(0, 7, "spiele ") ? atoi(t.c_str() + 7) : -1;
    if (nr < 0 || nr >= n) return false;
    if (t != "fort") nasWaehlen(nasStelle(nr));
    nasRadio->lauf++; radio()->meldung = "";  // was noch läuft, darf die Stelle nicht mehr verändern
  }
  nasSenderAnlegen();  // falls ihn jemand aus der Senderliste gelöscht hat
  nasStarten(ANWAEHLEN);
  return true;
}
void nasStart() {
  nasWechsel = xQueueCreate(1, sizeof(NasWechsel));
  nasGaeste = xQueueCreate(1, sizeof(Gast));
  nasLaden();
  xTaskCreatePinnedToCore(nasSteuerung, "steuerung", 8192, nullptr, 3, &nasSteuert, KERN_NETZ);
  xTaskCreatePinnedToCore(nasTuer, "tuer", 4096, nullptr, 6, nullptr, KERN_NETZ);
  xTaskCreatePinnedToCore(nasSender, "nas", 10240, nullptr, 5, nullptr, KERN_NETZ);
}
