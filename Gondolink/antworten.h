// Antworten fürs Radio und DNS, ohne ESP32 prüfbar
#pragma once
#include <string>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <vector>
#include <atomic>

const std::string BASIS = "https://airable.wifiradiofrontier.com";
const char* const RADIO_NAME = "airable.wifiradiofrontier.com";

// Die Kennung bleibt je Sender gleich, denn das Radio merkt sie sich für die Speicherplätze
// bild: Größe der Bilddatei in Bytes, 0 = noch keins
struct Eintrag { int id; std::string name, url; int bild = 0; };
std::vector<Eintrag> sender;
// Cover des laufenden Lieds, liefert der Rechner mit Music Assistant. Gilt für Sender, deren Adresse auf /ma.mp3 endet.
std::string coverUrl;
inline bool istMusicAssistant(const std::string& url) { return url.size() >= 7 && !url.compare(url.size() - 7, 7, "/ma.mp3"); }
// Sender für die Musik vom NAS. Der eigene Name führt das Radio immer zum ESP32, egal welche Adresse der gerade hat.
const std::string NAS_SENDER = std::string("http://") + RADIO_NAME + ":8000/nas.mp3";
inline bool istNas(const std::string& url) { return url == NAS_SENDER; }
// Sender für Podcast-Folgen. Das Radio holt die Folge selbst beim Anbieter, der ESP32 nennt ihm nur die Adresse.
const std::string PODCAST_SENDER = std::string("http://") + RADIO_NAME + ":8000/podcast.mp3";
inline bool istPodcast(const std::string& url) { return url == PODCAST_SENDER; }
inline bool istEigen(const std::string& url) { return istNas(url) || istPodcast(url); }  // kein Radiosender
// Die gewählte Folge in einer Zeile, getrennt durch Tabulator: Adresse, Format (MP3 oder AAC), Titel, Podcast, dessen Kennung bei fyyd, Kennung der Folge
std::string folge;
std::atomic<bool> folgeHier{false};  // nach einer Pause schickt der ESP32 die Folge ab der richtigen Stelle selbst
enum FolgeFeld { F_ADRESSE, F_FORMAT, F_TITEL, F_PODCAST, F_PODCAST_ID, F_ID, F_ZAHL };
inline std::string folgeFeld(int n) {
  size_t a = 0;
  while (n-- && a != std::string::npos) { a = folge.find('\t', a); if (a != std::string::npos) a++; }
  return a == std::string::npos ? "" : folge.substr(a, folge.find('\t', a) - a);
}
std::string nasBildPfad;  // Cover des Lieds vom NAS, leer = Bild des Senders
const size_t HOECHSTENS = 100;

// Der Sender beim ersten Start, passend zur Sprache (Reihenfolge wie SPRACHEN). Danach gilt die Liste von der Webseite
const char* const STARTSENDER[][2] = {
  {"Deutschlandfunk", "http://st01.sslstream.dlf.de/dlf/01/128/mp3/stream.mp3"},
  {"BBC World Service", "http://stream.live.vc.bbcmedia.co.uk/bbc_world_service"},
  {"RNE Radio Nacional", "http://dispatcher.rndfnk.com/crtve/rne1/main/mp3/high"},
  {"France Inter", "http://icecast.radiofrance.fr/franceinter-midfi.mp3"},
  {"Rai Radio 1", "http://icestreaming.rai.it/1.mp3"},
};
inline void vorgabe(int sprache) {
  sender = {{1001 + sprache, STARTSENDER[sprache][0], STARTSENDER[sprache][1]}};
}
// Eine Zeile je Sender: Kennung, Name und Adresse, getrennt durch Tabulator
inline std::string alsText(bool mitBild = false) {
  std::string r;
  for (auto& s : sender) r += std::to_string(s.id) + "\t" + s.name + "\t" + s.url + (mitBild ? "\t" + std::to_string(s.bild) : "") + "\n";
  return r;
}
// Liste übernehmen, Kennung 0 = neu. Bei einem Fehler bleibt die alte Liste.
inline bool ausText(const std::string& t) {
  std::vector<Eintrag> neu;
  int hoechste = 1005;  // darunter liegen die Sender aus vorgabe()
  for (auto& s : sender) if (s.id > hoechste) hoechste = s.id;
  for (size_t a = 0; a < t.size();) {
    size_t e = t.find('\n', a); if (e == std::string::npos) e = t.size();
    std::string z = t.substr(a, e - a); a = e + 1;
    if (z.empty()) continue;
    size_t t1 = z.find('\t'), t2 = t1 == std::string::npos ? t1 : z.find('\t', t1 + 1);
    if (t2 == std::string::npos) return false;
    Eintrag s{atoi(z.substr(0, t1).c_str()), z.substr(t1 + 1, t2 - t1 - 1), z.substr(t2 + 1)};
    if (s.id) for (auto& x : sender) if (x.id == s.id) s.bild = x.bild;
    if (s.name.empty() || s.name.size() > 200 || s.url.size() > 400) return false;
    for (char c : s.name + s.url) if ((uint8_t)c < 32) return false;
    if (s.url.compare(0, 7, "http://") && s.url.compare(0, 8, "https://")) return false;
    if (s.id != 0 && (s.id < 1000 || s.id > 9999)) return false;
    if (s.id) for (auto& x : neu) if (x.id == s.id) return false;
    if (s.id > hoechste) hoechste = s.id;
    neu.push_back(s);
    if (neu.size() > HOECHSTENS) return false;
  }
  for (auto& s : neu) if (!s.id) { if (hoechste >= 9999) return false; s.id = ++hoechste; }
  sender.swap(neu);
  return true;
}

inline std::string txt(const std::string& s) {
  std::string r = "\"";
  for (char c : s) { if (c == '"' || c == '\\') r += '\\'; if ((uint8_t)c >= 32) r += c; }
  return r + "\"";
}
inline std::string kennung(const char* art, const std::string& id) {
  return "\"id\":[\"frontiersmart\"," + txt(art) + "," + txt(id) + "]";
}
inline std::string senderUrl(int id) { return BASIS + "/frontiersmart/radio/" + std::to_string(id); }
// Das Radio holt Bilder nur über http. Die Größe im Namen sorgt dafür, dass es ein neues Bild auch neu lädt.
inline std::string bild(const Eintrag& s) {
  std::string datei = s.bild ? "/bild/" + std::to_string(s.id) + "-" + std::to_string(s.bild) + ".png" : istNas(s.url) ? "/nas.png" : "/gondolink.png";
  if (istNas(s.url) && !nasBildPfad.empty()) datei = nasBildPfad;
  std::string url = !coverUrl.empty() && istMusicAssistant(s.url) ? coverUrl : std::string("http://") + RADIO_NAME + datei;
  return "\"images\":[{\"width\":150,\"height\":150,\"url\":" + txt(url) + "}]";
}
// Die Startseite des Verzeichnisses mit den beiden Einträgen wie beim Hersteller. Was darunter liegt, kommt von dort (weiter.h)
const char* const RADIOS = "/frontiersmart/radios";
inline std::string startseite() {
  return "{\"id\":[\"airable\",\"listing\",\"index\"],\"title\":\"Index\",\"url\":" + txt(BASIS + "/") +
    ",\"content\":{\"entries\":[{" + kennung("directory", "radio") + ",\"title\":\"Internetradio\",\"url\":" + txt(BASIS + RADIOS) + "},{" +
    kennung("directory", "feed") + ",\"title\":\"Podcasts\",\"url\":" + txt(BASIS + "/frontiersmart/feeds") + "}]}}";
}
// Im Menü des Herstellers steht ganz oben der Ordner mit den eigenen Sendern
inline std::string mitOrdner(std::string t) {
  size_t i = t.find("\"entries\"");
  if (i == std::string::npos || (i = t.find('[', i)) == std::string::npos) return t;
  size_t k = t.find_first_not_of(" \r\n\t", ++i);
  t.insert(i, "{" + kennung("directory", "liste") + ",\"title\":\"Gondolink\",\"url\":" + txt(BASIS + "/index") + "}" + (k != std::string::npos && t[k] == ']' ? "" : ","));
  return t;
}
inline std::string liste() {
  std::string r = "{" + kennung("directory", "liste") + ",\"title\":\"Gondolink\",\"url\":" + txt(BASIS + "/index") + ",\"content\":{\"entries\":[";
  bool erster = true;
  r.reserve(300 + sender.size() * 280);
  for (auto& s : sender) {
    r += std::string(erster ? "" : ",") + "{" + kennung("radio", std::to_string(s.id)) + ",\"title\":" + txt(s.name) +
      ",\"url\":" + txt(senderUrl(s.id)) + "," + bild(s) + "}";
    erster = false;
  }
  return r + "]}}";
}
inline std::string format(const Eintrag& s) { return istPodcast(s.url) && !folge.empty() ? folgeFeld(F_FORMAT) : "MP3"; }
inline std::string senderFelder(const Eintrag& s) {
  std::string id = std::to_string(s.id);
  bool pod = istPodcast(s.url) && !folge.empty();
  return "\"title\":" + txt(pod ? folgeFeld(F_TITEL) : s.name) + ",\"url\":" + txt(senderUrl(s.id)) + ",\"description\":" + txt(pod ? folgeFeld(F_PODCAST) : "") + "," + bild(s) +
    ",\"language\":{" + kennung("language", "1") + ",\"iso\":\"deu\",\"title\":\"Deutsch\"}" +
    ",\"place\":{" + kennung("place", "1") + ",\"title\":\"Berlin\",\"type\":\"city\"}" +
    ",\"streams\":[{" + kennung("stream", id) + ",\"title\":" + txt(format(s)) + ",\"codec\":{\"name\":" + txt(format(s)) + ",\"bitrate\":128},\"reliability\":1,\"url\":" +
    txt(senderUrl(s.id) + "/play") + "}]";
}
// Antwort auf einen Pfad, leer = unbekannt (404)
inline std::string antwort(std::string pfad) {
  size_t f = pfad.find('?'); if (f != std::string::npos) pfad.resize(f);
  if (pfad == "/") return startseite();
  if (pfad == "/index") return liste();
  const std::string v = "/frontiersmart/radio/";
  if (pfad.compare(0, v.size(), v)) return "";
  std::string rest = pfad.substr(v.size());
  bool spielen = rest.size() == 9 && rest.substr(4) == "/play";
  if (rest.size() != 4 && !spielen) return "";
  int id = atoi(rest.substr(0, 4).c_str());
  for (auto& s : sender) if (s.id == id) {
    std::string k = std::to_string(id);
    if (!spielen) return "{" + kennung("radio", k) + "," + senderFelder(s) + "}";
    return "{" + kennung("redirect", k) + ",\"url\":" + txt(istPodcast(s.url) && !folge.empty() && !folgeHier ? folgeFeld(F_ADRESSE) : s.url) +
      ",\"codec\":{\"name\":" + txt(format(s)) + ",\"bitrate\":128},\"content\":{" + kennung("radio", k) + "," + senderFelder(s) + "}}";
  }
  return "";
}

// DNS: Länge der eigenen Antwort in p (alle = für jeden Namen, beim Einrichten), 0 = an den Router weiterreichen, -1 = ungültig
inline int dnsAntwort(uint8_t* p, int len, int platz, const uint8_t ip[4], bool alle = false) {
  if (len < 17 || (p[2] & 0x80) || p[4] || p[5] != 1) return -1;
  std::string name; int i = 12;
  while (i < len && p[i]) {
    int l = p[i++];
    if (l > 63 || i + l >= len) return -1;
    if (!name.empty()) name += '.';
    for (int k = 0; k < l; k++) name += (char)tolower(p[i + k]);
    i += l;
  }
  if (i + 5 > len) return -1;
  int typ = p[i + 1] << 8 | p[i + 2], ende = i + 5;
  if (!alle && name != RADIO_NAME) return 0;
  if (ende + 16 > platz) return -1;
  p[2] = 0x84 | (p[2] & 1); p[3] = 0x80;
  p[6] = 0; p[7] = typ == 1; memset(p + 8, 0, 4);
  if (typ != 1) return ende;
  const uint8_t a[12] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};
  memcpy(p + ende, a, 12); memcpy(p + ende + 12, ip, 4);
  return ende + 16;
}
