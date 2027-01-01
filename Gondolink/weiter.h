// Was der ESP32 nicht selbst beantwortet, zum Beispiel die Podcasts des Radios, holt er beim echten Verzeichnis.
// Die Anfrage des Radios geht samt Anmeldung unverändert hinaus, in der Antwort ändern sich nur die Adressen (http zu https).
#pragma once
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <esp_http_server.h>
#include "antworten.h"
#include "tls.h"

const int URSPRUNG_PORT = 443, URSPRUNG_OFFEN = 80;
IPAddress ursprungAdresse() {
  IPAddress a;
  // Zeigt der Name im Heimnetz auf den ESP32, würde er sich selbst fragen
  return WiFi.hostByName(RADIO_NAME, a) == 1 && a != WiFi.localIP() ? a : IPAddress();
}

// Nur „Connection“ ändert sich, damit das Ende der Antwort zu erkennen ist. einfach: HTTP/1.0 und ungepackt, zum Auswerten
std::string anfrageUmbauen(const std::string& roh, bool einfach) {
  std::string r;
  for (size_t a = 0, e; (e = roh.find("\r\n", a)) != std::string::npos && e > a; a = e + 2) {
    std::string z = roh.substr(a, e - a);
    if (!strncasecmp(z.c_str(), "Connection:", 11) || (einfach && !strncasecmp(z.c_str(), "Accept-Encoding:", 16))) continue;
    if (einfach && !a && z.size() > 8 && !z.compare(z.size() - 8, 8, "HTTP/1.1")) z.back() = '0';
    r += z + "\r\n";
  }
  return r + "Connection: close\r\n\r\n";
}

// Reicht jedes Stück der Antwort an ab() weiter. Ergebnis: Zahl der Bytes, 0 = keine brauchbare Antwort. status: 200, 404 ..., 0 = keine
// nurGut: Bei einer Umleitung oder Fehlermeldung kommt nichts bei ab() an, dann lässt sich noch ein anderer Weg versuchen.
// Eine 403 geht immer durch: Damit fordert der Hersteller das Radio auf, sich neu anzumelden, und es fragt dann von selbst noch einmal.
template <class C, class F, class W> size_t antwortHolen(C& c, bool nurGut, int& status, F ab, W weiter) {
  uint8_t p[1024]; size_t summe = 0;
  for (uint32_t zuletzt = millis(); millis() - zuletzt < (summe ? 8000 : 20000) && weiter();) {  // manche Listen brauchen lange bis zum ersten Byte
    int n = c.available();
    if (n > 0) n = c.read(p, std::min((size_t)n, sizeof(p)));
    if (n > 0) {
      if (!summe && n > 12) status = atoi(std::string((char*)p + 9, 3).c_str());
      if (!summe && status / 100 == 3) {  // wohin, ohne die Angaben hinter dem Fragezeichen
        std::string k((char*)p, n); const char* o = strcasestr(k.c_str(), "\nLocation:");
        if (o) merken("Verzeichnis: Umleitung%.*s", (int)strcspn(o + 10, "?\r\n"), o + 10);
      }
      if (!summe && nurGut && status / 100 != 2 && status != 403) return 0;
      summe += n; zuletzt = millis();
      if (!ab((const char*)p, (size_t)n)) break;
    }
    else if (n < 0 || !c.connected()) break;
    else delay(5);
  }
  return summe;
}

// Die verschlüsselte Verbindung zum Verzeichnis. Nach der Frage gibt sie ihren Puffer zum Senden ab, den braucht dann wieder das Radio.
// Ein kleiner Rest bleibt, falls sie noch eine Fehlermeldung verschicken will.
struct SichereFrage : NetworkClientSecure {
  uint8_t rest[256] = {};
  bool fragen(const std::string& f) {
    if (write((const uint8_t*)f.data(), f.size()) != f.size()) return false;
    TlsRuhe::Puffer h = TlsRuhe::hinausVon(&sslclient->ssl_ctx);
    h.weg(); h.legen(rest);
    return true;
  }
};

// Das Verzeichnis antwortet auch unverschlüsselt, das geht schneller und spart Speicher. Was es offen nicht hergibt, wird verschlüsselt
// gefragt und beim nächsten Mal gleich so. Getrennt gemerkt für Radio (0) und Podcasts (1).
template <class F, class W> size_t ursprungFragen(mbedtls_ssl_context* radio, const std::string& frage, F ab, W weiter) {
  static enum : uint8_t { UNBEKANNT, OFFEN, SICHER } wege[2];
  auto& weg = wege[frage.find("/frontiersmart/radio") > frage.find('\n')];
  IPAddress ip = ursprungAdresse();
  if (!ip) { merken("Verzeichnis: Name nicht auflösbar"); return 0; }
  int status = 0; size_t n = 0;
  if (weg != SICHER) {
    NetworkClient c;
    bool da = c.connect(ip, URSPRUNG_OFFEN, 3000);
    if (da && c.write((const uint8_t*)frage.data(), frage.size()) == frage.size()) n = antwortHolen(c, true, status, ab, weiter);
    if (status / 100 == 2) weg = OFFEN;
    if (n || (weg == OFFEN && !status) || !weiter()) return n;
    merken("Verzeichnis: offen %s, Antwort %d", da ? "verbunden" : "nicht erreichbar", status);
  }
  tlsWartet++; TlsPlatz allein(tlsEigene, std::chrono::seconds(4)); tlsWartet--;
  TlsRuhe ruhe(radio);
  uint32_t start = millis(), frei = freierSpeicher(); status = 0;
  {
    SichereFrage c; char t[60] = "";  // t = Fehler, falls es keine Verbindung gab
    c.setInsecure(); c.setHandshakeTimeout(8);  // Das Radio prüft das Zertifikat auch nicht
    bool da = c.connect(ip, URSPRUNG_PORT, RADIO_NAME, nullptr, nullptr, nullptr);
    if (!da) c.lastError(t, sizeof(t));
    uint32_t dauer = millis() - start;
    if (da && c.fragen(frage) && ruhe.hinaus.da()) n = antwortHolen(c, false, status, ab, weiter);
    merken("Verzeichnis: verschlüsselt in %lu ms%s, Antwort %d, frei %u, dann %u", (unsigned long)dauer, t, status, (unsigned)frei, (unsigned)freierSpeicher());
  }
  if (status / 100 == 2) weg = SICHER;
  return n;
}

// Unverschlüsselt gefragt nennt das Verzeichnis seine Adressen mit http, das Radio kann dort aber nur https.
// ende = false: Ein angefangener Name am Schluss bleibt in t stehen, bis das nächste Stück da ist. Ergebnis: der fertige Teil
std::string adressenUmschreiben(std::string& t, bool ende) {
  static const std::string alt[] = {std::string("http://") + RADIO_NAME, std::string("http:\\/\\/") + RADIO_NAME};  // JSON darf / als \/ schreiben
  std::string r; r.reserve(t.size() + 64);
  size_t i = 0;
  while (i < t.size()) {
    size_t k = t.find("http:", i);
    if (k == std::string::npos) {  // auch „http“ selbst kann abgeschnitten sein
      k = t.size();
      if (!ende) for (size_t n = std::min((size_t)4, k - i); n; n--) if (!t.compare(k - n, n, "http:", n)) { k -= n; break; }
      r.append(t, i, k - i); i = k; break;
    }
    r.append(t, i, k - i); i = k;
    bool offen = false;
    for (auto& a : alt) {
      size_t n = std::min(a.size(), t.size() - i);
      if (t.compare(i, n, a, 0, n)) continue;
      if (n == a.size()) { r += "https"; i += 4; } else offen = !ende;
      break;
    }
    if (offen) break;
    r += t[i++];
  }
  t.erase(0, i);
  return r;
}

// Trennt eine Antwort in Kopf und Inhalt und setzt gestückelt gesendeten Inhalt (chunked) wieder zusammen
struct Antwort {
  std::string kopf, inhalt;  // kopf ohne Angaben zu Länge, Stückelung und Verbindung, ohne Leerzeile am Ende
  bool gestueckelt = false, ganz = false; size_t offen = 0; std::string zeile;
  bool lesen(const char* p, size_t n) {  // false = fertig oder unbrauchbar
    if (kopf.empty()) {
      zeile.append(p, n);
      size_t e = zeile.find("\r\n\r\n");
      if (e == std::string::npos) return zeile.size() < 4000;
      for (size_t a = 0, z; a < e; a = z + 2) {
        z = zeile.find("\r\n", a);
        const char* f = zeile.c_str() + a;
        if (!strncasecmp(f, "Transfer-Encoding:", 18)) { gestueckelt = true; continue; }
        if (strncasecmp(f, "Content-Length:", 15) && strncasecmp(f, "Connection:", 11) && strncasecmp(f, "Keep-Alive:", 11)) kopf.append(zeile, a, z + 2 - a);
      }
      std::string t = zeile.substr(e + 4); zeile = std::string();
      return lesen(t.data(), t.size());
    }
    if (!gestueckelt) { inhalt.append(p, n); return true; }
    while (n && !ganz) {
      if (offen) { size_t k = std::min(n, offen); inhalt.append(p, k); p += k; n -= k; offen -= k; continue; }
      char c = *p++; n--;
      if (c != '\n') { if (c != '\r' && zeile.size() < 20) zeile += c; continue; }
      if (zeile.empty()) continue;  // Zeilenende nach einem Stück
      offen = strtoul(zeile.c_str(), nullptr, 16); zeile.clear(); ganz = !offen;
    }
    return !ganz;
  }
};

// Liest mit, was für Einträge eine Liste hat: "id":["frontiersmart","radio","123"]. Die Stücke können mitten darin enden.
struct Mitleser {
  std::string rest, arten; bool drin = false;
  void lesen(const std::string& t) {
    rest += t; size_t i = 0;
    for (;;) {
      size_t k = rest.find(drin ? "\"id\"" : "\"entries\"", i);
      if (k == std::string::npos) { i = std::max(i, rest.size() - std::min(rest.size(), (size_t)9)); break; }
      if (!drin) { drin = true; i = k + 9; continue; }
      size_t a = k + 4, e = 0; for (int n = 0; n < 4 && a != std::string::npos; n++) { e = a; a = rest.find('"', a + 1); }  // a = Ende des zweiten Worts
      if (a == std::string::npos) { i = rest.size() - k > 300 ? k + 4 : k; if (i == k) break; continue; }
      std::string w = rest.substr(e + 1, a - e - 1);
      if (arten.size() < 6000) arten += w == "radio" || w == "episode" ? 's' : 'o';
      i = a;
    }
    rest.erase(0, i);
  }
};
// true = die Antwort ist beim Radio. Kurze Antworten gehen mit ihrer Länge hinaus, lange werden Stück für Stück durchgereicht,
// dann zeigt das Verbindungsende den Schluss. Mehr zu sammeln nähme dem WLAN den Speicher, und das Senden bliebe stecken.
bool weiterreichenVersuch(httpd_req_t* r) {
  const bool oben = !strcmp(r->uri, RADIOS) || !strncmp(r->uri, "/frontiersmart/radios?", 22);  // hier kommt der eigene Ordner dazu
  const size_t KURZ = 5000;
  const char* ENDE = "Connection: close\r\n\r\n";
  size_t hinaus = 0; bool gestoert = false; uint32_t wenigstens = freierSpeicher(), wachSeit = millis();
  auto senden = [&](const std::string& t) {
    for (size_t i = 0; i < t.size() && !gestoert;) { int k = httpd_send(r, t.data() + i, t.size() - i); if (k <= 0) gestoert = true; else { i += k; hinaus += k; } }
    wenigstens = std::min(wenigstens, freierSpeicher());
    if (millis() - wachSeit > 5000) { wachHalten(); wachSeit = millis(); }
    return !gestoert;
  };
  uint32_t erstes = 0, start = millis(), lauf; { std::lock_guard<std::mutex> s(nasSperre); lauf = radio()->lauf; }
  Antwort w; std::vector<std::string> da; size_t summe = 0; bool laufend = false;
  Mitleser m; bool dazu = oben;
  auto ordnen = [&] {
    if (!dazu) return;
    std::string t; for (auto& s : da) t += s;
    da.assign(1, mitOrdner(t)); dazu = false;
  };
  tlsStockt = false;
  auto weiter = [&] { return !nasVeraltet(lauf); };  // Ein neuer Auftrag geht vor, solange das Radio wartet, nimmt es keinen an
  ursprungFragen(tlsVon(r->handle, httpd_req_to_sockfd(r)), anfrageUmbauen(tlsAnfrage, true), [&](const char* p, size_t n) {
    if (!erstes) erstes = millis();
    bool mehr = w.lesen(p, n);
    da.push_back(adressenUmschreiben(w.inhalt, false)); summe += da.back().size();
    if (!laufend && summe > KURZ) { laufend = true; senden(w.kopf + ENDE); }
    if (laufend) { ordnen(); for (auto& t : da) { m.lesen(t); senden(t); } da.clear(); }
    return !gestoert && mehr;
  }, weiter);
  bool gut = !w.kopf.empty() && !gestoert && (laufend || weiter());
  // Ohne das Menü des Herstellers gibt es wenigstens die eigenen Sender. Seine Aufforderung zur Anmeldung (403) muss aber zum Radio,
  // erst wenn es kurz danach wieder abgewiesen wird, hilft das nichts
  const std::string status = w.kopf.size() > 12 ? w.kopf.substr(9, 3) : "";
  if (oben && gut && !laufend && status[0] != '2') {
    static uint32_t abgewiesen = 0;
    gut = status == "403" && (!abgewiesen || millis() - abgewiesen > 10000);
    abgewiesen = gut ? millis() : 0;
  }
  if (gut) {
    da.push_back(adressenUmschreiben(w.inhalt, true)); summe += da.back().size();
    if (!laufend) { ordnen(); summe = 0; for (auto& t : da) summe += t.size(); }
    if (!laufend) senden(w.kopf + "Content-Length: " + std::to_string(summe) + "\r\n" + ENDE);
    for (auto& t : da) m.lesen(t);
    {  // das Radio meldet erst nach dem letzten Stück, dass die Liste da ist
      std::lock_guard<std::mutex> s(nasSperre);
      const char* p = strstr(r->uri, "?p="); size_t n = m.arten.size(), ab = (p ? std::max(atoi(p + 3), 1) - 1 : 0) * radio()->menueStueck;
      if (!p) { radio()->menueArten = m.arten; radio()->menueStueck = n > 20 ? n - (n % 10 == 1) : 0; }  // ohne den letzten Eintrag, das ist die Liste selbst
      else if (radio()->menueStueck && !radio()->menueArten.empty() && ab < 8000) {
        n = std::min(n, radio()->menueStueck); if (radio()->menueArten.size() < ab + n) radio()->menueArten.resize(ab + n, '?');
        radio()->menueArten.replace(ab, n, m.arten, 0, n);
      }
    }
    for (auto& t : da) senden(t);
  }
  merken("weitergereicht: %.12s, %u Bytes, %lu ms, erstes nach %lu%s%s, wenigstens frei %u", w.kopf.empty() ? "keine Antwort" : w.kopf.c_str(), (unsigned)hinaus,
         (unsigned long)(millis() - start), (unsigned long)(erstes ? erstes - start : 0), laufend ? ", fortlaufend" : "",
         gestoert ? tlsStockt ? ", Radio nimmt nichts an" : ", Radio weg" : weiter() ? "" : ", abgebrochen", (unsigned)wenigstens);
  return gut || laufend;
}
bool weiterreichen(httpd_req_t* r) {
  try { return weiterreichenVersuch(r); }
  catch (std::bad_alloc&) { merken("weitergereicht: Speicher reicht nicht, frei %u", (unsigned)freierSpeicher()); return false; }
}
