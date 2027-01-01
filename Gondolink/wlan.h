// WLAN im Browser einrichten: Kennt der ESP32 kein WLAN oder erreicht er es nicht, spannt er ein eigenes auf.
// Darin öffnet sich eine Seite, auf der man das Heimnetz auswählt. Die Zugangsdaten bleiben im ESP32.
#pragma once
#include <Preferences.h>
#include "einrichten.h"

const char* const EINRICHTUNG_NAME = "Gondolink";
const char* const EINRICHTUNG_SCHLUESSEL = "gondolink";  // damit das Kennwort des Heimnetzes nicht offen durch die Luft geht

struct Wlan { std::string name, schluessel; };
Wlan wlanLaden() {  // im Browser eingerichtet, sonst leer
  Preferences p; Wlan w;
  if (p.begin("wlan", true)) { w = {p.getString("name", "").c_str(), p.getString("schluessel", "").c_str()}; p.end(); }
  return w;
}
bool wlanMerken(const Wlan& w) {
  Preferences p;
  if (!p.begin("wlan", false)) return false;
  bool ok = p.putString("name", w.name.c_str()) && (w.schluessel.empty() ? (p.remove("schluessel"), true) : p.putString("schluessel", w.schluessel.c_str()) > 0);
  p.end(); return ok;
}

// Knopf „BOOT“ am ESP32: 5 Sekunden halten = WLAN neu einrichten, 15 Sekunden = alles löschen, auch Sender und Bilder.
// Die blaue Lampe (falls vorhanden) blinkt ab 5 Sekunden langsam, ab 15 schnell. Es zählt der Moment des Loslassens.
const int KNOPF = 0, LAMPE = 2;
void knopfPruefen() {
  if (digitalRead(KNOPF)) return;
  pinMode(LAMPE, OUTPUT);
  uint32_t start = millis(), dauer = 0;
  while (!digitalRead(KNOPF)) {
    dauer = millis() - start;
    digitalWrite(LAMPE, dauer < 5000 ? LOW : dauer < 15000 ? dauer / 400 % 2 : dauer / 80 % 2);
    delay(20);
  }
  digitalWrite(LAMPE, LOW);
  if (dauer < 5000) return;
  if (dauer >= 15000) {
    ListenSpeicher().loeschen();
    Preferences g; if (g.begin("gondolink", false)) { g.clear(); g.end(); }
    LittleFS.format();
    verlauf.loeschen();
  }
  Preferences p;
  if (p.begin("wlan", false)) { p.clear(); p.end(); }
  neustart(dauer >= 15000 ? "alles zurückgesetzt" : "WLAN zurückgesetzt");
}

std::mutex wlanSperre;
std::string wlanNetze, wlanStand = "wartet\t";
Wlan wlanNeu; bool wlanAuftrag = false, wlanGelesen = false;  // gelesen = die Seite hat die neue Adresse gezeigt

esp_err_t einrichtungAnfrage(httpd_req_t* r) {
  std::string p = r->uri, a;
  httpd_resp_set_hdr(r, "Cache-Control", "no-store"); httpd_resp_set_hdr(r, "Connection", "close");
  if (r->method == HTTP_POST) {
    std::string t; size_t z, y;  // Name, Kennwort und Sprache, je eine Zeile
    if (!inhaltLesen(r, t, 120) || (z = t.find('\n')) == std::string::npos || !z || z > 32 || (y = t.find('\n', z + 1)) == std::string::npos || y - z - 1 > 63)
      return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "abgelehnt");
    spracheSetzen(t.substr(y + 1));
    std::lock_guard<std::mutex> s(wlanSperre);
    wlanNeu = {t.substr(0, z), t.substr(z + 1, y - z - 1)}; wlanAuftrag = true; wlanStand = "verbindet\t";
    a = "ok";
  } else if (p == "/wlans" || p == "/stand") {
    std::lock_guard<std::mutex> s(wlanSperre); a = p == "/wlans" ? wlanNetze : wlanStand;
    if (!a.compare(0, 3, "da\t") && p == "/stand") wlanGelesen = true;
  } else if (p == "/") {
    return gepacktSenden(r, EINRICHTUNG);
  } else if (p == "/verlauf") {
    return verlaufSenden(r);
  } else if (p == "/symbol.svg") {
    return gepacktSenden(r, SYMBOL, "image/svg+xml");
  } else {  // jede andere Adresse führt zur Seite, so öffnen Telefone sie von selbst
    std::string ziel = std::string("http://") + WiFi.softAPIP().toString().c_str() + "/";
    httpd_resp_set_status(r, "302 Found"); httpd_resp_set_hdr(r, "Location", ziel.c_str());
    return httpd_resp_send(r, "", 0);
  }
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return httpd_resp_send(r, a.data(), a.size());
}

// Läuft, bis das WLAN eingerichtet ist, und startet dann neu. Ist eigentlich ein WLAN bekannt (Router gerade aus), versucht er
// es nebenbei jede Minute wieder. Ein verbundenes Telefon hält ihn davon nicht ab, denn es verbindet sich auch von selbst.
void wlanEinrichten(bool bekannt) {
  Serial.printf("\nEinrichtung: WLAN „%s“, Kennwort „%s“\n", EINRICHTUNG_NAME, EINRICHTUNG_SCHLUESSEL);
  WiFi.disconnect(); WiFi.mode(WIFI_AP_STA); WiFi.setSleep(false);
  int n = WiFi.scanNetworks(), heim = 0;
  std::string daheim = wlanLaden().name;
  for (int i = 0; i < n; i++) {  // stärkstes zuerst, jedes nur einmal
    std::string name = WiFi.SSID(i).c_str();
    if (bekannt && !heim && name == daheim) heim = WiFi.RSSI(i);
    if (!name.empty() && name.find('\n') == std::string::npos && ("\n" + wlanNetze).find("\n" + name + "\n") == std::string::npos) wlanNetze += name + "\n";
  }
  WiFi.scanDelete();
  if (!bekannt) verlauf.melden("Eigenes WLAN offen, kein Heimnetz bekannt");
  else if (heim) verlauf.melden("Eigenes WLAN offen, Heimnetz mit %d dBm", heim);
  else verlauf.melden("Eigenes WLAN offen, Heimnetz fehlt");
  WiFi.softAP(EINRICHTUNG_NAME, EINRICHTUNG_SCHLUESSEL);
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 8192; c.lru_purge_enable = true; c.uri_match_fn = httpd_uri_match_wildcard;
  httpd_handle_t h = nullptr;
  if (httpd_start(&h, &c) != ESP_OK) neustart("Einrichtung");
  httpd_uri_t u = {}; u.uri = "/*"; u.handler = einrichtungAnfrage;
  u.method = HTTP_GET; httpd_register_uri_handler(h, &u);
  u.method = HTTP_POST; httpd_register_uri_handler(h, &u);
  int dns = udpAnschluss(53);
  timeval zeit = {0, 200000}; setsockopt(dns, SOL_SOCKET, SO_RCVTIMEO, &zeit, sizeof(zeit));
  uint8_t p[600]; uint32_t versuch = millis(), beginn = 0, fertig = 0, gelesen = 0;
  Wlan w; bool nebenbei = false;  // Versuch mit dem bekannten WLAN, davon erfährt die Seite nichts
  for (;;) {
    knopfPruefen(); verlauf.lebenszeichen(0);
    sockaddr_in von; socklen_t l = sizeof(von);
    int k = recvfrom(dns, p, sizeof(p), 0, (sockaddr*)&von, &l);
    IPAddress ip = WiFi.softAPIP(); uint8_t eigene[4] = {ip[0], ip[1], ip[2], ip[3]};
    if (k > 0 && (k = dnsAntwort(p, k, sizeof(p), eigene, true)) > 0) sendto(dns, p, k, 0, (sockaddr*)&von, l);
    if (fertig) {  // zwei Minuten, falls das Telefon erst wieder ins eigene WLAN finden muss, sonst gleich
      if (!gelesen) { std::lock_guard<std::mutex> s(wlanSperre); if (wlanGelesen) gelesen = millis(); }
      if (millis() - fertig > 120000 || (gelesen && millis() - gelesen > 5000)) neustart("WLAN eingerichtet");
      continue;
    }
    bool los;
    { std::lock_guard<std::mutex> s(wlanSperre); los = wlanAuftrag; wlanAuftrag = false; if (los) w = wlanNeu; }
    if (los) nebenbei = false;
    else if (bekannt && !beginn && millis() - versuch > 60000) { w = wlanLaden(); los = nebenbei = true; }
    if (los) { WiFi.disconnect(); delay(100); WiFi.begin(w.name.c_str(), w.schluessel.empty() ? nullptr : w.schluessel.c_str()); beginn = millis(); }
    if (!beginn) continue;
    if (WiFi.status() == WL_CONNECTED && (uint32_t)WiFi.localIP()) {
      if (nebenbei) neustart("WLAN wieder da");
      bool ok = wlanMerken(w);
      std::lock_guard<std::mutex> s(wlanSperre);
      wlanStand = ok ? std::string("da\t") + WiFi.localIP().toString().c_str() : "fehler\tDie Zugangsdaten ließen sich nicht speichern.";
      if (ok) fertig = millis();
      beginn = 0;
    } else if (millis() - beginn > 25000) {
      WiFi.disconnect(); beginn = 0; versuch = millis();  // sonst stört das Suchen das eigene WLAN
      if (nebenbei) continue;
      std::lock_guard<std::mutex> s(wlanSperre);
      wlanStand = "fehler\tKeine Verbindung. Stimmt das Kennwort?";
    }
  }
}
