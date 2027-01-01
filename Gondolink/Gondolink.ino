// Gondolink: eigene Senderliste und eigene Musik für Radios mit Frontier-Chip (Venice X)
// Your Music. Your Radio. Senza limiti.
#include <WiFi.h>
#include <esp_http_server.h>
#include <LittleFS.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <mutex>
#include <memory>
#include <algorithm>
#include "antworten.h"
#include "tls.h"
#include "bild.h"
#include "gemeinsam.h"
#include "seite.h"
#include "musik.h"
#include "start.h"
#include "geraet.h"
#include "quelle.h"
#include "podcast.h"
#include "ueber.h"
#include "einrichten.h"
#include "verlauf.h"
#include <Preferences.h>

// Spart rund 20 KB: Die Bibliotheken bringen eine Einrichtung über Bluetooth und lange Listen mit Fehlertexten mit, die hier niemand sieht.
// Diese leeren Fassungen gehen vor, dann bleiben die Pakete draußen. Fehler erscheinen als Zahl. Bei „multiple definition“ einfach löschen.
void network_prov_mgr_deinit() {}
ESP_EVENT_DEFINE_BASE(NETWORK_PROV_EVENT);
extern "C" void mbedtls_strerror(int fehler, char* text, size_t platz) { snprintf(text, platz, "%d", fehler); }

// Aufteilung: Kern 1 macht die beiden Webserver samt Verschlüsselung, das Radio hat Vorrang vor der Weboberfläche.
// Kern 0 macht WLAN, DNS und die Musik vom NAS (nas.h).
const int KERN_NETZ = 0, KERN_WEB = 1;
volatile uint32_t letztesLebenszeichen = 0;
volatile bool dnsAntwortet = false;  // der DNS-Server im Heimnetz hat schon einmal geantwortet
std::string zustand();
// ESP.getFreeHeap() zählt auch gut 40 KB Befehlsspeicher mit, die für Daten nicht taugen
uint32_t freierSpeicher() { return heap_caps_get_free_size(MALLOC_CAP_8BIT); }
void neustart(const char* anlass);
esp_err_t verlaufSenden(httpd_req_t* r);
// Die letzten Anfragen mit Zeitpunkt in Millisekunden, zu sehen unter /protokoll
std::mutex protokollSperre;
std::string anfragen[48]; unsigned anfragenZahl = 0;
void merken(const char* form, ...) {
  char t[142];
  int n = snprintf(t, sizeof(t), "%lu ", (unsigned long)millis());
  va_list w; va_start(w, form); vsnprintf(t + n, sizeof(t) - n, form, w); va_end(w);
  std::lock_guard<std::mutex> s(protokollSperre);
  anfragen[anfragenZahl++ % 48] = t;
}
std::string anfragenText() {
  std::lock_guard<std::mutex> s(protokollSperre);
  std::string r;
  for (unsigned i = anfragenZahl > 48 ? anfragenZahl - 48 : 0; i < anfragenZahl; i++) r += anfragen[i % 48] + "\n";
  return r;
}
// Stromsparen: Im Leerlauf schläft der Funk zwischen den Rufen des Routers, der Prozessor läuft mit 80 MHz.
// Jeder Zugriff weckt für 15 Sekunden ganz auf. 240 MHz geht nicht: Der Wechsel dahin stört das WLAN.
std::mutex stromSperre;
bool wach = false;
uint32_t letzterZugriff = 0, wachSeit = 0, wachSumme = 0;
void wachHalten() {
  std::lock_guard<std::mutex> s(stromSperre);
  letzterZugriff = millis();
  if (wach) return;
  setCpuFrequencyMhz(160); WiFi.setSleep(false);
  wach = true; wachSeit = letzterZugriff;
}
void schlafenlegen() {
  std::lock_guard<std::mutex> s(stromSperre);
  if (!wach || millis() - letzterZugriff < 15000) return;
  WiFi.setSleep(true); setCpuFrequencyMhz(80);
  wach = false; wachSumme += millis() - wachSeit;
}
uint32_t wachProzent() {
  std::lock_guard<std::mutex> s(stromSperre);
  return (uint64_t)(wachSumme + (wach ? millis() - wachSeit : 0)) * 100 / (millis() + 1);
}
std::mutex sperre;  // Senderliste wird von zwei Webservern benutzt
bool dateiSchreiben(const char* name, const std::string& t);
std::string dateiLesen(const char* name);
bool nasSenderAnlegen();
#include "nas.h"
#include "weiter.h"

esp_err_t anfrage(httpd_req_t* r) {
  tlsStill(httpd_req_to_sockfd(r), false);
  merken("https %s", r->uri);
  String pfad = r->uri;
  std::string a, ip = gegenstelle(httpd_req_to_sockfd(r));
  { std::lock_guard<std::mutex> s(nasSperre); meinRadio = radioMitIp(ip); if (!meinRadio) meinRadio = &unbekannt; }
  if (pfad.startsWith("/frontiersmart/radio/")) {
    int ende = pfad.indexOf('/', 21), id, ersatz; bool bekannt = false; std::string wo;
    if (ende < 0) ende = pfad.length();
    id = ende == 25 ? pfad.substring(21, 25).toInt() : 0;  // Sender aus dem echten Verzeichnis haben längere Nummern
    { std::lock_guard<std::mutex> s(nasSperre); ersatz = radio()->ersatzSender; }
    if (ersatz && ersatz != id) { merken("stattdessen Sender %d", ersatz); id = ersatz; pfad = pfad.substring(0, 21) + String(id) + pfad.substring(ende); }
    { std::lock_guard<std::mutex> s(sperre); for (auto& e : sender) if (e.id == id) { bekannt = true; wo = e.url; } }
    if (pfad.endsWith("/play")) {
      if (meinRadio == &unbekannt && (bekannt || !radiosZahl())) if (Radio* neu = radioAnlegen(ip)) meinRadio = neu;
      std::lock_guard<std::mutex> s(nasSperre); Radio& x = *radio();
      x.abrufe++; x.abrufId = id; x.fremderSender = !bekannt; if (bekannt && !istEigen(wo)) x.letzterSender = id;
      if (istEigen(wo) && x.nr && !(x.verloren && millis() - x.verloren < 10000)) {  // jemand hat die eigene Musik am Radio selbst gewählt
        (istNas(wo) ? nasRadio : folgeRadio) = &x;
        if (istNas(wo) || folgeHier) stromNehmen(&x);
      }
    }
  }
  { std::string b = nasBild(); std::lock_guard<std::mutex> s(sperre); nasBildPfad = b; a = antwort(pfad.c_str()); }
  httpd_resp_set_hdr(r, "Connection", "close");
  if (pfad == "/zustand") {
    a = zustand();
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, a.data(), a.size());
  } else if (a.empty()) {
    if (!weiterreichen(r)) {
      if (!pfad.startsWith(RADIOS) || pfad.startsWith(String(RADIOS) + "/")) httpd_resp_send_err(r, HTTPD_404_NOT_FOUND, "unbekannt");
      else {  // Der Hersteller antwortet nicht: Die eigenen Sender gehen trotzdem
        { std::lock_guard<std::mutex> s(sperre); a = liste(); }
        httpd_resp_set_type(r, "application/json");
        httpd_resp_send(r, a.data(), a.size());
      }
    }
  } else {
    httpd_resp_set_type(r, "application/json");
    httpd_resp_send(r, a.data(), a.size());
  }
  Serial.printf("Radio fragt: %s -> %s, frei %u\n", r->uri, a.empty() ? "weitergereicht" : "ok", (unsigned)freierSpeicher());
  httpd_sess_trigger_close(r->handle, httpd_req_to_sockfd(r));
  return ESP_OK;
}

String bildDatei(int id) { return "/b" + String(id) + ".png"; }

// Gespeichertes Bild eines Senders, 1001-5234.png
esp_err_t bildSenden(httpd_req_t* r, int id) {
  File f = LittleFS.open(bildDatei(id), "r");
  size_t n = f ? f.size() : 0;
  std::unique_ptr<char, decltype(&free)> p((char*)malloc(n + 1), free);
  if (!n || !p || f.read((uint8_t*)p.get(), n) != n) return httpd_resp_send_err(r, HTTPD_404_NOT_FOUND, "kein Bild");
  Serial.printf("Bild %d abgeholt\n", id);
  httpd_resp_set_type(r, "image/png");
  return httpd_resp_send(r, p.get(), n);
}

// Cover des Lieds vom NAS, /nas/<Prüfsumme>.png
esp_err_t nasBildSenden(httpd_req_t* r, uint32_t nummer) {
  Cover c;
  {
    std::lock_guard<std::mutex> s(nasSperre);
    if (nummer == nasJetzt.nummer) c = nasJetzt; else if (nummer == nasNaechstes.nummer) c = nasNaechstes;
  }
  auto raus = [r](const uint8_t* p, size_t n) {
    while (n) { int k = httpd_send(r, (const char*)p, n); if (k <= 0) return false; p += k; n -= k; }
    return true;
  };
  auto beginn = [&] {
    std::string k = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: " + std::to_string(PNG_GROESSE) + "\r\n\r\n";
    return raus((const uint8_t*)k.data(), k.size());
  };
  if (c.nummer && coverMalen(c, beginn, raus)) return ESP_OK;
  httpd_resp_set_type(r, "image/png");
  return httpd_resp_send(r, (const char*)NAS_BILD, sizeof(NAS_BILD));
}

// Weboberfläche auf Port 80
// Webseiten und Symbol liegen mit gzip gepackt im Programm (web/bauen.py)
template <size_t N> esp_err_t gepacktSenden(httpd_req_t* r, const uint8_t (&daten)[N], const char* art = "text/html; charset=utf-8") {
  httpd_resp_set_type(r, art);
  httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  return httpd_resp_send(r, (const char*)daten, N);
}

esp_err_t webAnfrage(httpd_req_t* r) {
  String pfad = r->uri;
  httpd_resp_set_hdr(r, "Connection", "close");
  httpd_resp_set_hdr(r, "Cache-Control", pfad == "/symbol.svg" || pfad == "/icon.png" || pfad.startsWith("/gemeinsam.") ? "max-age=86400" : "no-store");
  std::string a;
  if (pfad.startsWith("/frontiersmart/")) { std::string b = nasBild(); std::lock_guard<std::mutex> s(sperre); nasBildPfad = b; a = antwort(r->uri); }
  if (pfad.startsWith("/nas/") || pfad.endsWith(".png") || pfad.startsWith("/frontiersmart/")) merken("http %s", r->uri);
  if (!a.empty()) {
    httpd_resp_set_type(r, "application/json");
    httpd_resp_send(r, a.data(), a.size());
  } else if (pfad == "/gondolink.png" || pfad == "/nas.png") {
    bool nas = pfad == "/nas.png";
    httpd_resp_set_type(r, "image/png");
    httpd_resp_send(r, (const char*)(nas ? NAS_BILD : BILD), nas ? sizeof(NAS_BILD) : sizeof(BILD));
  } else if (pfad == "/icon.png" || pfad == "/favicon.ico") {
    httpd_resp_set_type(r, "image/png");
    httpd_resp_send(r, (const char*)ICON, sizeof(ICON));
  } else if (pfad.startsWith("/bild/")) {
    bildSenden(r, pfad.substring(6, 10).toInt());
  } else if (pfad.startsWith("/nas/")) {
    nasBildSenden(r, strtoul(r->uri + 5, nullptr, 16));
  } else if (pfad == "/sender" || pfad == "/zustand" || pfad == "/protokoll" || pfad == "/nas" || pfad == "/radio" || pfad == "/radio?mehr" || pfad == "/start" || pfad.startsWith("/zuspiel?") || pfad == "/mediaserver" || pfad == "/podcasts" || pfad == "/ukwnamen" || pfad == "/folge" || pfad == "/radios") {
    if (pfad == "/sender") { std::lock_guard<std::mutex> s(sperre); a = alsText(true); }
    else if (pfad == "/nas") a = nasZustand();
    else if (pfad == "/radios") a = radiosText();
    else if (pfad.startsWith("/radio")) a = radioZustand(pfad != "/radio");
    else if (pfad == "/start") a = startAngaben();
    else if (pfad == "/podcasts") a = dateiLesen("/podcasts.txt");
    else if (pfad == "/ukwnamen") a = dateiLesen(ukwNamen().c_str());
    else if (pfad == "/folge") { std::lock_guard<std::mutex> s(sperre); a = folge; }
    else if (pfad.startsWith("/zuspiel?")) a = stromZustand(r->uri + 9);
    else if (pfad == "/mediaserver") a = geraeteSuchen(MEDIASERVER);
    else a = pfad == "/zustand" ? zustand() : anfragenText();
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, a.data(), a.size());
  } else if (pfad == "/verlauf") {
    verlaufSenden(r);
  } else if (pfad.startsWith("/gemerkt?")) {  // wie /liste, aber so, wie das Radio sie zuletzt hergegeben hat.
    a = dateiLesen(listeDatei(pfad[9], std::to_string(pfad.substring(10).toInt())).c_str());
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, a.data(), a.size());
  } else if (pfad == "/klang" || pfad == "/ukw" || pfad == "/einstellen") {
    try { a = pfad == "/klang" ? klangStand() : pfad == "/einstellen" ? einstellungen() : fsLesen("play.frequency") + "\t" + ukwBereich(); }
    catch (FsFehler& f) { httpd_resp_set_status(r, "503 Service Unavailable"); a = f.text; }
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, a.data(), a.size());
  } else if (pfad.startsWith("/liste?")) {  // /liste?f3 = Favoriten der Quelle 3, /liste?s3 = ihre Sender
    try { a = quelleListe(pfad[7] == 'f', pfad.substring(8).c_str()); }
    catch (FsFehler& f) { httpd_resp_set_status(r, "503 Service Unavailable"); a = f.text; }
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, a.data(), a.size());
  } else if (pfad.startsWith("/menue?")) {  // /menue?<Quelle>&<Weg>&<ab> = Seite aus dem Menü des Radios
    int i = pfad.indexOf('&'), j = pfad.indexOf('&', i + 1);
    try { a = i < 0 || j < 0 ? "" : menueSeite(pfad.substring(7, i).c_str(), pfad.substring(i + 1, j).c_str(), pfad.substring(j + 1).c_str()); }
    catch (FsFehler& f) { httpd_resp_set_status(r, "503 Service Unavailable"); a = f.text; }
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_send(r, a.data(), a.size());
  } else if (pfad == "/meine") {  // „Meine Liste“, stückweise, sie kann größer sein als der freie Speicher
    char p[1024]; size_t n;
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    if (LittleFS.exists("/meine.txt")) {
      File f = LittleFS.open("/meine.txt", "r");
      while ((n = f.read((uint8_t*)p, sizeof(p))) > 0 && n <= sizeof(p)) if (httpd_resp_send_chunk(r, p, n) != ESP_OK) return ESP_FAIL;
    }
    httpd_resp_send_chunk(r, nullptr, 0);
  } else if (pfad.startsWith("/quelle?")) { gepacktSenden(r, QUELLENSEITE);
  } else if (pfad == "/") { gepacktSenden(r, START);
  } else if (pfad == "/senderliste") { gepacktSenden(r, SEITE);
  } else if (pfad == "/musik") { gepacktSenden(r, MUSIK);
  } else if (pfad == "/geraet") { gepacktSenden(r, GERAET);
  } else if (pfad == "/podcast") { gepacktSenden(r, PODCAST);
  } else if (pfad == "/info") { gepacktSenden(r, UEBER);
  } else if (pfad.startsWith("/gemeinsam.css")) { gepacktSenden(r, GEMEINSAM_CSS, "text/css; charset=utf-8");
  } else if (pfad.startsWith("/gemeinsam.js")) { gepacktSenden(r, GEMEINSAM_JS, "text/javascript; charset=utf-8");
  } else if (pfad == "/symbol.svg") { gepacktSenden(r, SYMBOL, "image/svg+xml");
  } else {
    merken("http unbekannt %s", r->uri);
    httpd_resp_send_err(r, HTTPD_404_NOT_FOUND, "unbekannt");
  }
  httpd_sess_trigger_close(r->handle, httpd_req_to_sockfd(r));
  return ESP_OK;
}

// Inhalt einer Anfrage lesen. Die eigene Kopfzeile hält fremde Webseiten fern.
bool inhaltLesen(httpd_req_t* r, std::string& t, size_t hoechstens) {
  char eigen[4];
  if (httpd_req_get_hdr_value_str(r, "X-Senderliste", eigen, sizeof(eigen)) != ESP_OK || r->content_len > hoechstens) return false;
  char teil[512];
  t.reserve(r->content_len);
  while (t.size() < r->content_len) {
    int n = httpd_req_recv(r, teil, std::min(sizeof(teil), r->content_len - t.size()));
    if (n <= 0) return false;
    t.append(teil, n);
  }
  return true;
}

// Erst daneben schreiben, dann umbenennen: ein Stromausfall lässt die alte Datei heil
std::mutex dateiSperre;
bool dateiSchreiben(const char* name, const std::string& t) {
  std::lock_guard<std::mutex> s(dateiSperre);
  uint32_t start = millis();
  File f = LittleFS.open("/neu.tmp", "w");
  bool ok = f && f.write((const uint8_t*)t.data(), t.size()) == t.size();
  if (f) f.close();
  if (ok) ok = LittleFS.rename("/neu.tmp", name);
  else LittleFS.remove("/neu.tmp");
  merken("%s%s%lu ms", name, ok ? " gespeichert in " : " nicht gespeichert, ", (unsigned long)(millis() - start));
  return ok;
}

esp_err_t webSpeichern(httpd_req_t* r) {
  std::string t;
  if (!inhaltLesen(r, t, 60000)) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  std::string antwortText; std::vector<int> weg;
  {
    std::lock_guard<std::mutex> s(sperre);
    for (auto& e : sender) weg.push_back(e.id);
    if (!ausText(t)) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Liste ungültig");
    for (auto& e : sender) weg.erase(std::remove(weg.begin(), weg.end(), e.id), weg.end());
    t = alsText(); antwortText = alsText(true);
  }
  bool ok = dateiSchreiben("/sender.txt", t);
  Serial.printf("Senderliste gespeichert: %s\n", ok ? "ja" : "nein");
  if (!ok) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "nicht gespeichert");
  for (int id : weg) if (LittleFS.exists(bildDatei(id))) LittleFS.remove(bildDatei(id));
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return httpd_resp_send(r, antwortText.data(), antwortText.size());
}

// Cover des laufenden Lieds aus Music Assistant: der Inhalt ist die Bildadresse, leer = keins
unsigned long coverZeit = 0;
esp_err_t webCover(httpd_req_t* r) {
  std::string t;
  if (!inhaltLesen(r, t, 200) || (!t.empty() && t.compare(0, 7, "http://"))) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  { std::lock_guard<std::mutex> s(sperre); coverUrl = t; coverZeit = millis(); }
  return httpd_resp_sendstr(r, "ok");
}
// Meldet sich der Rechner drei Minuten nicht, gilt wieder das feste Symbol
void coverPruefen() {
  std::lock_guard<std::mutex> s(sperre);
  if (!coverUrl.empty() && millis() - coverZeit > 180000) coverUrl.clear();
}

// Bild eines Senders ablegen: /bild/1001, 150 x 150 als PNG
esp_err_t webBild(httpd_req_t* r) {
  int id = atoi(r->uri + 6);
  std::string t;
  if (!inhaltLesen(r, t, 40000) || t.compare(0, 4, "\x89PNG")) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  {
    std::lock_guard<std::mutex> s(sperre);
    if (std::none_of(sender.begin(), sender.end(), [&](const Eintrag& e) { return e.id == id; }))
      return httpd_resp_send_err(r, HTTPD_404_NOT_FOUND, "Sender unbekannt");
  }
  if (!dateiSchreiben(bildDatei(id).c_str(), t)) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Speicher voll");
  std::lock_guard<std::mutex> s(sperre);
  for (auto& e : sender) if (e.id == id) e.bild = t.size();
  return httpd_resp_sendstr(r, std::to_string(t.size()).c_str());
}

esp_err_t webNas(httpd_req_t* r) {
  std::string t;
  if (!inhaltLesen(r, t, 400) || !nasBefehl(t)) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  return httpd_resp_sendstr(r, "ok");
}

// Der Sender für die Musik vom NAS kommt von selbst in die Liste, sobald er gebraucht wird.
// Gespeichert wird danach nebenbei in loop(), denn das Dateisystem braucht dafür manchmal lange.
volatile bool senderUngespeichert = false;

// Sprache des Geräts, sie bestimmt den Namen dieses Senders. Die Webseiten richten sich nach dem Browser.
const char* const SPRACHEN[] = {"de", "en", "es", "fr", "it"};
const char* const NAS_NAMEN[] = {"Musik vom NAS", "Music from NAS", "Música del NAS", "Musique du NAS", "Musica dal NAS"};
int spracheLaden() {
  Preferences p; int i = 0;
  if (p.begin("gondolink", true)) { i = p.getUChar("sprache", 0); p.end(); }
  return i < 5 ? i : 0;
}
void nasSenderBenennen() {
  int i = spracheLaden();
  std::lock_guard<std::mutex> t(sperre);
  for (auto& e : sender) if (istNas(e.url) && e.name != NAS_NAMEN[i])
    for (auto n : NAS_NAMEN) if (e.name == n) { e.name = NAS_NAMEN[i]; senderUngespeichert = true; break; }  // nur, wenn ihn niemand umbenannt hat
}
bool spracheSetzen(const std::string& s) {
  int i = 0;
  while (i < 5 && s != SPRACHEN[i]) i++;
  Preferences p;
  if (i == 5 || !p.begin("gondolink", false)) return false;
  p.putUChar("sprache", i); p.end();
  nasSenderBenennen();
  return true;
}
bool senderAnlegen(const std::string& url, const char* name) {
  std::lock_guard<std::mutex> s(sperre);
  for (auto& e : sender) if (e.url == url) return true;
  if (sender.size() >= HOECHSTENS || !ausText(alsText() + "0\t" + name + "\t" + url + "\n")) return false;
  senderUngespeichert = true;
  return true;
}
void senderNachspeichern() {
  if (!senderUngespeichert) return;
  senderUngespeichert = false;
  std::string t;
  { std::lock_guard<std::mutex> s(sperre); t = alsText(); }
  if (!dateiSchreiben("/sender.txt", t)) senderUngespeichert = true;
}

bool nasSenderAnlegen() { return senderAnlegen(NAS_SENDER, NAS_NAMEN[spracheLaden()]); }
// ---------- Podcasts: Suche und Folgen holt der Browser bei fyyd.de, hier liegen nur die eigene Liste und die gewählte Folge
std::string dateiLesen(const char* name) {
  std::lock_guard<std::mutex> s(dateiSperre);
  if (!LittleFS.exists(name)) return "";
  File f = LittleFS.open(name, "r");
  std::string t(f ? f.size() : 0, 0);
  if (f) f.read((uint8_t*)&t[0], t.size());
  return t;
}
// Prüft Zeilen mit so vielen Feldern, getrennt durch Tabulator
bool zeilenGut(const std::string& t, int felder) {
  int da = 1;
  for (char c : t) {
    if (c == '\t') da++;
    else if (c == '\n') { if (da != felder) return false; da = 1; }
    else if ((uint8_t)c < 32) return false;
  }
  return t.empty() || t.back() == '\n';
}
// Eigene Podcasts, je Zeile Kennung bei fyyd, Titel und Bildadresse
esp_err_t webPodcasts(httpd_req_t* r) {
  std::string t;
  if (!inhaltLesen(r, t, 24000) || !zeilenGut(t, 3)) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Liste ungültig");
  if (!dateiSchreiben("/podcasts.txt", t)) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Speicher voll");
  return httpd_resp_sendstr(r, "ok");
}
// Folge wählen, die Felder stehen bei FolgeFeld. Antwort: Kennung des Senders und 1, wenn er das Bild dieses Podcasts schon hat
esp_err_t webFolge(httpd_req_t* r) {
  std::string t;
  if (!inhaltLesen(r, t, 3000) || !zeilenGut(t, F_ZAHL) || t.compare(0, 4, "http") || std::count(t.begin(), t.end(), '\n') != 1)
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  if (!senderAnlegen(PODCAST_SENDER, "Podcast")) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Die Senderliste ist voll");
  t.pop_back();
  std::string a;
  {
    std::lock_guard<std::mutex> s(sperre);
    std::string vorher = folgeFeld(F_PODCAST_ID);
    folge = t;
    for (auto& e : sender) if (istPodcast(e.url)) a = std::to_string(e.id) + (e.bild && vorher == folgeFeld(F_PODCAST_ID) ? "\t1" : "\t0");
  }
  { std::lock_guard<std::mutex> s(nasSperre); folgeNeu = true; folgeVorn(); folgeRadio->lauf++; }
  dateiSchreiben("/folge.txt", t);
  return httpd_resp_sendstr(r, a.c_str());
}

// Lieder vom NAS, je Zeile Adresse, Titel und Coveradresse. Geht stückweise in den Flash, denn die Liste kann groß sein.
const size_t ANHANG = 8000;  // so viele Bytes lassen sich auf einmal anhängen
esp_err_t webNasListe(httpd_req_t* r) {
  char eigen[4], t[1024];
  ListenSpeicher p;
  if (httpd_req_get_hdr_value_str(r, "X-Senderliste", eigen, sizeof(eigen)) != ESP_OK || !r->content_len)
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  if (!p.p) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Die Datei partitions.csv fehlt im Sketch");
  if (const char* m = strstr(r->uri, "?mehr=")) {  // an die laufende Liste anhängen, dahinter steht ihre Länge
    std::string z;
    if (!inhaltLesen(r, z, ANHANG) || !zeilenGut(z, 3) || !nasAnhaengen(z, atoi(m + 6))) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Liste ungültig");
    return httpd_resp_sendstr(r, "ok");
  }
  if (r->content_len > p.platz()) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Liste zu lang");
  if (!nasSenderAnlegen()) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Die Senderliste ist voll");
  { std::lock_guard<std::mutex> s(nasSperre); stromWeg(); nasStellen.clear(); nasWaehlen(0); nasRadio->lauf++; nasJetzt = nasNaechstes = {}; nasVorbereiten = -1; }
  size_t da = 0, zeilen = 0; char letztes = 0;
  while (da < r->content_len) {
    int n = httpd_req_recv(r, t, std::min(sizeof(t), r->content_len - da));
    if (n <= 0 || !p.schreiben(t, n)) break;
    da += n; zeilen += std::count(t, t + n, '\n'); letztes = t[n - 1];
  }
  if (da != r->content_len || letztes != '\n' || zeilen > NAS_HOECHSTENS || !p.abschliessen())
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Liste ungültig");
  std::lock_guard<std::mutex> s(nasSperre);
  nasStellenLesen();
  return httpd_resp_sendstr(r, "ok");
}

// „Meine Liste“ auf der Seite /musik, Zeilen wie in der Liste, die gerade spielt
const char* const MEINE = "/meine.txt";
// Ist sie es, die am Radio liegt? Dann gelten Änderungen auch dort
bool meineSpielt() {
  File f = LittleFS.open(MEINE, "r");
  ListenSpeicher p; std::string a, b; int zahl = 0;
  for (int nr = 0; f; nr++) {
    uint32_t ab;
    {
      std::lock_guard<std::mutex> s(nasSperre);
      if (nr >= nasAnzahl()) return zahl && !f.available();
      if (nasFehlt(nr)) continue;
      ab = nasStellen[nr]; a.resize(nasStellen[nr + 1] - ab); b.resize(a.size());
    }
    if (!p.lesen(ab, &a[0], a.size()) || f.read((uint8_t*)&b[0], b.size()) != b.size() || a != b) return false;
    zahl++;
  }
  return false;
}
// ?mehr = diese Zeilen anhängen, ?ohne=<Nummer> = eine weniger, ?leer = alle weg. Antwort: 1, wenn die Liste am Radio liegt
esp_err_t webMeine(httpd_req_t* r) {
  std::string t, w = strchr(r->uri, '?') ? strchr(r->uri, '?') + 1 : "";
  if (!inhaltLesen(r, t, ANHANG) || !zeilenGut(t, 3) || (w == "mehr") == t.empty()) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  bool dran = meineSpielt(), gut = true;
  if (w == "leer") { if (LittleFS.exists(MEINE)) gut = LittleFS.remove(MEINE); }
  else if (w == "mehr") {
    size_t zeilen = std::count(t.begin(), t.end(), '\n'), n; char p[512];
    File f = LittleFS.open(MEINE, "a+");
    size_t da = f ? f.size() : 0;
    if (f) { f.seek(0); while ((n = f.read((uint8_t*)p, sizeof(p))) > 0 && n <= sizeof(p)) zeilen += std::count(p, p + n, '\n'); }
    if (zeilen > NAS_HOECHSTENS || da + t.size() > ListenSpeicher().platz()) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Die Liste ist voll.");
    gut = f && f.write((const uint8_t*)t.data(), t.size()) == t.size();
    f.close();
    int zahl; { std::lock_guard<std::mutex> s(nasSperre); zahl = nasAnzahl(); }
    if (gut && dran) nasAnhaengen(t, zahl);
  } else if (!w.compare(0, 5, "ohne=")) {  // erst daneben schreiben, dann umbenennen
    int weg = atoi(w.c_str() + 5), nr = 0; size_t n; char p[512];
    File f = LittleFS.open(MEINE, "r"), g = LittleFS.open("/meine.neu", "w");
    gut = f && g;
    while (gut && (n = f.read((uint8_t*)p, sizeof(p))) > 0 && n <= sizeof(p)) {
      size_t k = 0;
      for (size_t i = 0; i < n; i++) { if (nr != weg) p[k++] = p[i]; if (p[i] == '\n') nr++; }
      gut = g.write((const uint8_t*)p, k) == k;
    }
    f.close(); g.close();
    gut = gut && weg < nr && LittleFS.rename("/meine.neu", MEINE);
    if (gut && dran) nasBefehl("ohne " + std::to_string(weg));
  } else gut = false;
  return gut ? httpd_resp_sendstr(r, dran ? "1" : "0") : httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Speicher voll");
}

// Etwas aus dem Netz holen und an die Webseite durchreichen: Logos (sie rechnet sie klein) und Antworten des Mediaservers.
// Der Inhalt ist die Adresse, bei einer Frage an den Mediaserver folgen in eigenen Zeilen SOAPACTION und Text.
esp_err_t webHolen(httpd_req_t* r) {
  std::string adresse;
  if (!inhaltLesen(r, adresse, 4000)) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
  std::string aktion, frage;
  size_t z = adresse.find('\n');
  if (z != std::string::npos) {
    size_t z2 = adresse.find('\n', z + 1);
    if (z2 == std::string::npos) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
    aktion = adresse.substr(z + 1, z2 - z - 1); frage = adresse.substr(z2 + 1); adresse.resize(z);
  }
  String url = adresse.c_str();
  for (int sprung = 0; sprung < 5; sprung++) {
    bool https = url.startsWith("https://");
    if (!https && !url.startsWith("http://")) break;
    TlsPlatz allein(tlsEigene, std::defer_lock);
    if (https && !tlsPlatz(allein)) break;
    NetworkClientSecure sicher; NetworkClient offen; HTTPClient h;
    sicher.setInsecure(); sicher.setHandshakeTimeout(8);
    h.setConnectTimeout(5000); h.setTimeout(aktion.empty() ? 5000 : 15000); h.setUserAgent("Mozilla/5.0 (Gondolink)");
    const char* kopf[] = {"Content-Type"};
    h.collectHeaders(kopf, 1);
    if (!h.begin(https ? (NetworkClient&)sicher : offen, url)) break;
    if (!aktion.empty()) { h.addHeader("Content-Type", "text/xml; charset=\"utf-8\""); h.addHeader("SOAPACTION", aktion.c_str()); }
    int code = aktion.empty() ? h.GET() : h.POST((uint8_t*)frage.data(), frage.size());
    if (code >= 301 && code <= 308 && code != 304) {
      String ziel = h.getLocation();
      if (ziel.startsWith("//")) url = (https ? "https:" : "http:") + ziel;
      else if (ziel.startsWith("/")) url = url.substring(0, (url + "/").indexOf('/', 8)) + ziel;
      else url = ziel;
      continue;
    }
    if (code != 200 || h.getSize() > 1000000) break;
    String art = h.header("Content-Type");
    httpd_resp_set_type(r, art.c_str());
    struct Weiter : public Stream {  // reicht jedes Stück sofort weiter
      httpd_req_t* r; size_t summe = 0; uint32_t frei = freierSpeicher();
      size_t write(uint8_t c) override { return write(&c, 1); }
      size_t write(const uint8_t* p, size_t n) override {
        summe += n; frei = std::min(frei, freierSpeicher());
        return n && (summe > 1000000 || httpd_resp_send_chunk(r, (const char*)p, n) != ESP_OK) ? 0 : n;
      }
      int available() override { return 0; }
      int read() override { return -1; }
      int peek() override { return -1; }
    } weiter;
    weiter.r = r;
    int n = h.writeToStream(&weiter);
    merken("geholt: %d Bytes, wenigstens frei %u", (int)n, (unsigned)weiter.frei);
    if (n < 0 && !weiter.summe) break;
    if (n < 0) return ESP_FAIL;  // Verbindung schließen, damit der Browser den Abbruch merkt
    return httpd_resp_send_chunk(r, nullptr, 0);
  }
  return httpd_resp_send_err(r, HTTPD_404_NOT_FOUND, "nicht erreichbar");
}

void senderLaden() {
  vorgabe(spracheLaden());
  if (!LittleFS.begin(true)) { Serial.println("Speicher nicht bereit"); return; }
  File f = LittleFS.open("/sender.txt", "r");
  std::string t(f ? f.size() : 0, 0);
  if (f) { f.read((uint8_t*)&t[0], t.size()); f.close(); }
  bool ok = t.empty() || ausText(t);
  Serial.printf("Senderliste geladen: %s, %u Sender\n", ok ? "ja" : "nein", sender.size());
  for (auto& e : sender) if (LittleFS.exists(bildDatei(e.id))) { File b = LittleFS.open(bildDatei(e.id), "r"); e.bild = b.size(); }
  // Früher bekam der Sender für die eigene Musik ein Namensschild als Bild. Einmal wegräumen, seitdem gibt es NAS_BILD.
  Preferences p;
  if (p.begin("gondolink", false)) {
    if (!p.getBool("nasbild", false)) {
      for (auto& e : sender) if (istNas(e.url) && e.bild) { LittleFS.remove(bildDatei(e.id)); e.bild = 0; }
      p.putBool("nasbild", true);
    }
    p.end();
  }
  nasSenderBenennen();
  folge = dateiLesen("/folge.txt");
}

// Jede Anfrage gilt dem Radio, das in diesem Browser ausgewählt ist
template <esp_err_t (*Seite)(httpd_req_t*)> esp_err_t mitRadio(httpd_req_t* r) { meinRadio = radioDesBrowsers(r); return Seite(r); }

void weboberflaecheStart() {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.ctrl_port = 32770; c.stack_size = 12288; c.core_id = KERN_WEB; c.task_priority = 5;
  c.open_fn = [](httpd_handle_t, int) -> esp_err_t { wachHalten(); return ESP_OK; };
  c.max_open_sockets = 3; c.lru_purge_enable = true; c.max_uri_handlers = 12;
  c.uri_match_fn = httpd_uri_match_wildcard;
  httpd_handle_t h = nullptr;
  esp_err_t e = httpd_start(&h, &c);
  httpd_uri_t holen = {}, legen = {};
  holen.uri = "/*"; holen.method = HTTP_GET; holen.handler = mitRadio<webAnfrage>;
  if (e == ESP_OK) {
    httpd_register_uri_handler(h, &holen);
    legen.method = HTTP_POST;
    legen.uri = "/sender"; legen.handler = webSpeichern; httpd_register_uri_handler(h, &legen);
    legen.uri = "/bild/*"; legen.handler = webBild; httpd_register_uri_handler(h, &legen);
    legen.uri = "/cover"; legen.handler = webCover; httpd_register_uri_handler(h, &legen);
    legen.uri = "/nas"; legen.handler = mitRadio<webNas>; httpd_register_uri_handler(h, &legen);
    legen.uri = "/nasliste"; legen.handler = mitRadio<webNasListe>; httpd_register_uri_handler(h, &legen);
    legen.uri = "/meine"; legen.handler = mitRadio<webMeine>; httpd_register_uri_handler(h, &legen);
    legen.uri = "/podcasts"; legen.handler = webPodcasts; httpd_register_uri_handler(h, &legen);
    legen.uri = "/folge"; legen.handler = mitRadio<webFolge>; httpd_register_uri_handler(h, &legen);
    legen.uri = "/holen"; legen.handler = webHolen; httpd_register_uri_handler(h, &legen);
  }
  Serial.printf("Weboberfläche: http://%s/ (%s)\n", WiFi.localIP().toString().c_str(), esp_err_to_name(e));
}

void webserverStart() {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.server_port = 443; c.ctrl_port = 32769; c.stack_size = 12288;
  c.core_id = KERN_WEB; c.task_priority = 6;
  c.max_open_sockets = 3; c.lru_purge_enable = true;
  c.send_wait_timeout = 15;  // lange Listen nimmt das Radio stockend an
  c.uri_match_fn = httpd_uri_match_wildcard;
  httpd_handle_t h = nullptr;
  esp_err_t e = tlsServerStart(&h, c);
  httpd_uri_t alles = {};
  alles.uri = "/*"; alles.method = HTTP_GET; alles.handler = anfrage;
  if (e == ESP_OK) httpd_register_uri_handler(h, &alles);
  Serial.printf("HTTPS-Server: %s\n", esp_err_to_name(e));
}

int udpAnschluss(uint16_t port) {
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in a = {};
  a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = INADDR_ANY;
  if (s < 0 || bind(s, (sockaddr*)&a, sizeof(a))) neustart("DNS-Anschluss");
  return s;
}

// Fragen gehen an den DNS-Server, den der Router nennt. Ist das der ESP32 selbst, dann an den Router.
uint32_t dnsOben() {
  uint32_t d = (uint32_t)WiFi.dnsIP();
  return d && d != (uint32_t)WiFi.localIP() ? d : (uint32_t)WiFi.gatewayIP();
}
#include "wlan.h"

// Eigene Aufgabe, die schläft, bis ein Paket kommt
void dnsAufgabe(void*) {
  static struct { uint16_t id; sockaddr_in von; } fragen[32];
  static uint8_t puffer[600];
  uint8_t naechste = 0;
  uint32_t naechstePruefung = millis();
  int dns = udpAnschluss(53), oben = udpAnschluss(6353);
  sockaddr_in box = {}, von;
  box.sin_family = AF_INET; box.sin_port = htons(53);
  for (;;) {
    box.sin_addr.s_addr = dnsOben();
    int32_t rest = naechstePruefung - millis();
    if (rest <= 0) {  // Lebenszeichen anfordern: Wer ist für „.“ zuständig? Das kann jeder DNS-Server beantworten.
      const uint8_t frage[] = {0x5B, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1};
      sendto(oben, frage, sizeof(frage), 0, (sockaddr*)&box, sizeof(box));
      rest = 30000; naechstePruefung = millis() + rest;
    }
    fd_set bereit; FD_ZERO(&bereit); FD_SET(dns, &bereit); FD_SET(oben, &bereit);
    timeval zeit = {rest / 1000, (rest % 1000) * 1000};
    if (select(std::max(dns, oben) + 1, &bereit, nullptr, nullptr, &zeit) <= 0) continue;
    if (FD_ISSET(dns, &bereit)) {
      socklen_t l = sizeof(von);
      int n = recvfrom(dns, puffer, sizeof(puffer), 0, (sockaddr*)&von, &l);
      IPAddress ip = WiFi.localIP();
      uint8_t eigene[4] = {ip[0], ip[1], ip[2], ip[3]};
      int a = n > 0 ? dnsAntwort(puffer, n, sizeof(puffer), eigene) : -1;
      if (a > 0) {
        wachHalten();  // gleich kommt das Radio
        sendto(dns, puffer, a, 0, (sockaddr*)&von, sizeof(von));
      } else if (a == 0) {
        uint8_t k = naechste++ % 32;
        fragen[k] = {(uint16_t)(puffer[0] << 8 | puffer[1]), von};
        puffer[0] = 0x5A; puffer[1] = k;
        sendto(oben, puffer, n, 0, (sockaddr*)&box, sizeof(box));
      }
    }
    if (FD_ISSET(oben, &bereit)) {
      int n = recvfrom(oben, puffer, sizeof(puffer), 0, nullptr, nullptr);
      if (n > 0) { letztesLebenszeichen = millis(); dnsAntwortet = true; }
      if (n > 12 && puffer[0] == 0x5A && puffer[1] < 32 && fragen[puffer[1]].von.sin_port) {
        auto& f = fragen[puffer[1]];
        puffer[0] = f.id >> 8; puffer[1] = f.id & 255;
        sendto(dns, puffer, n, 0, (sockaddr*)&f.von, sizeof(f.von));
        f.von.sin_port = 0;
      }
    }
  }
}

// Zähler für /zustand, überstehen einen Neustart (nicht das Ausstecken, das übersteht nur der Verlauf)
RTC_NOINIT_ATTR struct { uint32_t marke, neustarts, abbrueche, grund; char anlass[40]; } protokoll;

std::string zustand() {
  char t[500];
  snprintf(t, sizeof(t), "Läuft seit %lu s\nLetzter Startgrund: %d\nSelbst neu gestartet: %lu, zuletzt wegen: %s\n"
    "WLAN-Abbrüche: %lu, letzter Grund: %lu\nEmpfang: %d dBm\nFreier Speicher: %lu, kleinster: %lu, größtes Stück: %lu\nStromsparen: %s, bisher %lu %% der Zeit wach\n",
    (unsigned long)(millis() / 1000), esp_reset_reason(), (unsigned long)protokoll.neustarts, protokoll.anlass,
    (unsigned long)protokoll.abbrueche, (unsigned long)protokoll.grund, WiFi.RSSI(),
    (unsigned long)freierSpeicher(), (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
    wach ? "gerade wach" : "an", (unsigned long)wachProzent());
  return t;
}

const char* startgrund() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "Strom eingesteckt oder Knopf EN";
    case ESP_RST_SW: return "von selbst";
    case ESP_RST_PANIC: return "Absturz";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "Programm hing";
    case ESP_RST_BROWNOUT: return "Spannung zu niedrig";
    default: return "unbekannt";
  }
}
esp_err_t verlaufSenden(httpd_req_t* r) {  // stückweise, er kann größer sein als der freie Speicher
  std::string t;
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  verlauf.ausgeben([&](const char* z) { t += z; if (t.size() > 1000) { httpd_resp_send_chunk(r, t.data(), t.size()); t.clear(); } });
  if (!t.empty()) httpd_resp_send_chunk(r, t.data(), t.size());
  return httpd_resp_send_chunk(r, nullptr, 0);
}

void neustart(const char* anlass) {
  verlauf.melden("Neustart: %s", anlass);
  protokoll.neustarts++;
  strlcpy(protokoll.anlass, anlass, sizeof(protokoll.anlass));
  Serial.printf("Neustart: %s\n", anlass); delay(100);
  ESP.restart();
}

// WLAN weg: neu verbinden, nach 30 Sekunden neu starten.
// Der DNS-Server antwortete bisher und dann 3 Minuten lang nicht mehr: ebenfalls neu starten.
void netzPruefen() {
  static uint32_t zuletztDa = 0, naechsterVersuch = 0, gemeldet = protokoll.abbrueche;
  static bool weg = false;
  uint32_t jetzt = millis(), abbrueche = protokoll.abbrueche;
  bool da = WiFi.status() == WL_CONNECTED;
  if (!weg && (!da || abbrueche != gemeldet)) {  // der Zähler verrät auch Abbrüche, die schon wieder vorbei sind
    weg = true;
    if (protokoll.grund == WIFI_REASON_BEACON_TIMEOUT) verlauf.melden("WLAN weg, Router nicht mehr zu hören");
    else if (protokoll.grund == WIFI_REASON_NO_AP_FOUND) verlauf.melden("WLAN weg, Heimnetz nicht gefunden");
    else verlauf.melden("WLAN weg, Grund %lu", (unsigned long)protokoll.grund);
  }
  if (da && weg) { weg = false; gemeldet = abbrueche; verlauf.melden("WLAN wieder da nach %lu s", (unsigned long)(jetzt - zuletztDa) / 1000); }
  if (!da) {
    if (jetzt - zuletztDa > 30000) neustart("kein WLAN");
    if ((int32_t)(jetzt - naechsterVersuch) >= 0) { WiFi.reconnect(); naechsterVersuch = jetzt + 10000; }
    return;
  }
  zuletztDa = jetzt;
  verlauf.lebenszeichen(std::min<int>(-1, WiFi.RSSI()));
  // mit Vorzeichen, denn die DNS-Aufgabe auf dem anderen Kern kann den Wert gerade erneuert haben
  if (dnsAntwortet && (int32_t)(jetzt - letztesLebenszeichen) > 180000) neustart("Router antwortet nicht");
}

void setup() {
  Serial.begin(115200);
  setCpuFrequencyMhz(160);  // vor dem WLAN, siehe wachHalten
  pinMode(KNOPF, INPUT_PULLUP);
  if (protokoll.marke != 0x56583031) { memset(&protokoll, 0, sizeof(protokoll)); protokoll.marke = 0x56583031; strcpy(protokoll.anlass, "-"); }
  verlauf.beginnen(startgrund());
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t i) {
    protokoll.abbrueche++; protokoll.grund = i.wifi_sta_disconnected.reason;
    Serial.printf("WLAN getrennt, Grund %d\n", i.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  senderLaden();
  WiFi.setHostname("Gondolink");  // Name im Router, vor WiFi.mode
  Wlan wlan = wlanLaden();
  if (wlan.name.empty()) wlanEinrichten(false);
  WiFi.mode(WIFI_STA); wachHalten();
  WiFi.begin(wlan.name.c_str(), wlan.schluessel.empty() ? nullptr : wlan.schluessel.c_str());
  Serial.print("\nVerbinde mit dem WLAN");
  for (int i = 1; WiFi.status() != WL_CONNECTED; i++) {
    delay(500); Serial.print("."); knopfPruefen();
    if (i % 30 == 0) WiFi.reconnect();  // alle 15 Sekunden von vorn, falls der erste Versuch hängt
    if (millis() > 60000) wlanEinrichten(true);
  }
  Serial.printf("\nAdresse für das Radio (DNS): %s\n", WiFi.localIP().toString().c_str());
  verlauf.melden("Verbunden nach %lu s als %s", (unsigned long)millis() / 1000, WiFi.localIP().toString().c_str());
  configTime(0, 0, "pool.ntp.org");  // Uhrzeit nur für den Verlauf, in UTC
  letztesLebenszeichen = millis();
  webserverStart();
  weboberflaecheStart();
  nasStart();
  xTaskCreatePinnedToCore(dnsAufgabe, "dns", 4096, nullptr, 7, nullptr, KERN_NETZ);
  Serial.println(zustand().c_str());
}

// Den letzten Sender jedes Radios über einen Neustart retten
void letztenSenderMerken() {
  for (auto& r : radios) {
    int id, nr, gemerkt; { std::lock_guard<std::mutex> s(nasSperre); id = r.letzterSender; nr = r.nr; gemerkt = r.gemerkterSender; }
    if (!nr || id == gemerkt) continue;
    Preferences p; const std::string wo = senderSchluessel(nr);
    if (!p.begin("gondolink", false)) return;
    if (gemerkt < 0 && !id) id = p.getInt(wo.c_str(), 0); else p.putInt(wo.c_str(), id);
    p.end();
    std::lock_guard<std::mutex> s(nasSperre);
    if (r.nr == nr) { if (!r.letzterSender) r.letzterSender = id; r.gemerkterSender = id; }
  }
}
void loop() { knopfPruefen(); letztenSenderMerken(); tlsAufraeumen(); netzPruefen(); coverPruefen(); senderNachspeichern(); radiosNachspeichern(); schlafenlegen(); delay(500); }
