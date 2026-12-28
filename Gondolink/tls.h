// HTTPS-Server mit möglichst wenig Rechenarbeit für ESP32 und Radio:
// reiner RSA-Schlüsseltausch mit kurzem Schlüssel. Nur fürs Heimnetz gedacht, geheim ist hier nichts.
// Lehnt eine Gegenstelle den kurzen Schlüssel zweimal hintereinander ab, gilt ab dann der lange.
#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <esp_http_server.h>
#include <esp_random.h>
#include <esp_heap_caps.h>
#include <lwip/sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/platform.h>
#include <mbedtls/ssl_cache.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>
#include "zertifikat.h"

void merken(const char* form, ...) __attribute__((format(printf, 1, 2)));  // eine Zeile ins Protokoll
void wachHalten();
uint32_t freierSpeicher();

struct TlsSatz {
  mbedtls_ssl_config konfig;
  mbedtls_x509_crt zertifikat;
  mbedtls_pk_context schluessel;
  mbedtls_ssl_cache_context sitzungen;
};
static TlsSatz tlsSatz[2];  // 0 = kurzer, 1 = langer Schlüssel
static int tlsWahl = 0, tlsAblehnungen = 0;

static int tlsZufall(void*, unsigned char* p, size_t n) { esp_fill_random(p, n); return 0; }

static int tlsVorbereiten(TlsSatz& s, const char* zert, size_t zertLen, const char* key, size_t keyLen) {
  // Der eigene Vorrang gilt, das Radio nimmt den ersten Eintrag, den es kennt
  static const int verfahren[] = {
    MBEDTLS_TLS_RSA_WITH_AES_128_GCM_SHA256, MBEDTLS_TLS_RSA_WITH_AES_128_CBC_SHA256, MBEDTLS_TLS_RSA_WITH_AES_128_CBC_SHA,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256, MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256, MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA, 0};
  mbedtls_ssl_config_init(&s.konfig); mbedtls_x509_crt_init(&s.zertifikat);
  mbedtls_pk_init(&s.schluessel); mbedtls_ssl_cache_init(&s.sitzungen);
  int e = mbedtls_x509_crt_parse(&s.zertifikat, (const uint8_t*)zert, zertLen);
  if (!e) e = mbedtls_pk_parse_key(&s.schluessel, (const uint8_t*)key, keyLen, nullptr, 0, tlsZufall, nullptr);
  if (!e) e = mbedtls_ssl_config_defaults(&s.konfig, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
  if (!e) e = mbedtls_ssl_conf_own_cert(&s.konfig, &s.zertifikat, &s.schluessel);
  if (e) return e;
  mbedtls_ssl_conf_rng(&s.konfig, tlsZufall, nullptr);
  mbedtls_ssl_conf_ciphersuites(&s.konfig, verfahren);
  mbedtls_ssl_conf_max_tls_version(&s.konfig, MBEDTLS_SSL_VERSION_TLS1_2);
  // Meldet sich dieselbe Gegenstelle bald wieder, entfällt die Schlüsselrechnung ganz
  mbedtls_ssl_cache_set_max_entries(&s.sitzungen, 4);
  mbedtls_ssl_conf_session_cache(&s.konfig, &s.sitzungen, mbedtls_ssl_cache_get, mbedtls_ssl_cache_set);
  return 0;
}

static bool tlsStockt = false;  // die Gegenstelle nimmt zu lange nichts an
static int tlsRoh(int r, int warten, int schluss) {
  if (r >= 0) return r;
  if (errno == EAGAIN || errno == EWOULDBLOCK) tlsStockt = true;
  return errno == EINTR ? warten : schluss;
}
static int tlsHinaus(void* c, const unsigned char* p, size_t n) {
  return tlsRoh(send((int)(intptr_t)c, p, n, 0), MBEDTLS_ERR_SSL_WANT_WRITE, MBEDTLS_ERR_SSL_CONN_EOF);
}
static int tlsHerein(void* c, unsigned char* p, size_t n) {
  return tlsRoh(recv((int)(intptr_t)c, p, n, 0), MBEDTLS_ERR_SSL_WANT_READ, MBEDTLS_ERR_SSL_CONN_EOF);
}

static mbedtls_ssl_context* tlsVon(httpd_handle_t h, int fd) { return (mbedtls_ssl_context*)httpd_sess_get_transport_ctx(h, fd); }
static int tlsSenden(httpd_handle_t h, int fd, const char* p, size_t n, int) {
  if (!tlsVon(h, fd)->MBEDTLS_PRIVATE(out_buf)) return HTTPD_SOCK_ERR_FAIL;  // TlsRuhe bekam den Puffer nicht zurück
  int r = mbedtls_ssl_write(tlsVon(h, fd), (const uint8_t*)p, n);
  return r > 0 ? r : HTTPD_SOCK_ERR_FAIL;
}
// Die laufende Anfrage im Wortlaut, zum Weiterreichen (weiter.h)
static std::string tlsAnfrage; static int tlsAnfrageVon = -1;
static int tlsEmpfangen(httpd_handle_t h, int fd, char* p, size_t n, int) {
  if (!tlsVon(h, fd)->MBEDTLS_PRIVATE(in_buf)) return HTTPD_SOCK_ERR_FAIL;  // ebenso
  int r = mbedtls_ssl_read(tlsVon(h, fd), (uint8_t*)p, n);
  if (r > 0) {
    if (fd != tlsAnfrageVon || tlsAnfrage.find("\r\n\r\n") != std::string::npos) { tlsAnfrage.clear(); tlsAnfrageVon = fd; }
    if (tlsAnfrage.size() < 4000) tlsAnfrage.append(p, r);
  }
  return r >= 0 ? r : r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : HTTPD_SOCK_ERR_FAIL;
}
static int tlsWartend(httpd_handle_t h, int fd) { return mbedtls_ssl_get_bytes_avail(tlsVon(h, fd)); }
static void tlsFrei(void* c) { mbedtls_ssl_free((mbedtls_ssl_context*)c); delete (mbedtls_ssl_context*)c; }

// Eine Verbindung belegt rund 40 KB. Stürzt das Radio ab, meldet es sich nicht ab, und nach zwei solchen Leichen reicht der
// Speicher nicht mehr. Wer nach dem Verschlüsseln keine Anfrage schickt, fliegt deshalb nach ein paar Sekunden hinaus.
static httpd_handle_t tlsServer = nullptr;
static std::mutex tlsStilleSperre;
static struct { int fd; uint32_t seit; } tlsStille[4] = {{-1, 0}, {-1, 0}, {-1, 0}, {-1, 0}};
static void tlsStill(int fd, bool still) {
  std::lock_guard<std::mutex> l(tlsStilleSperre);
  for (auto& s : tlsStille) if (s.fd == fd) s.fd = -1;
  if (still) for (auto& s : tlsStille) if (s.fd < 0) { s = {fd, millis()}; return; }
}
void tlsAufraeumen() {
  std::lock_guard<std::mutex> l(tlsStilleSperre);
  for (auto& s : tlsStille) if (s.fd >= 0 && millis() - s.seit > 5000) {
    merken("stumme Verbindung geschlossen, frei %u", (unsigned)freierSpeicher());
    httpd_sess_update_lru_counter(tlsServer, s.fd);  // ohne Anfrage steht der Zähler auf 0, dann überginge der Server das Schließen
    httpd_sess_trigger_close(tlsServer, s.fd); s.fd = -1;
  }
}

// Holt der ESP32 gerade selbst etwas verschlüsselt (webHolen), wartet das Radio so lange. Für zwei Verschlüsselungen zugleich
// reicht der Speicher nicht, am 27.12.2026 blieben dabei 740 Bytes übrig.
// Eine Podcast-Folge kann stundenlang verschlüsselt laufen. tlsWartet sagt ihr, dass sie kurz Platz machen soll.
std::timed_mutex tlsEigene;
std::atomic<int> tlsWartet{0};
typedef std::unique_lock<std::timed_mutex> TlsPlatz;
static bool tlsPlatz(TlsPlatz& l) {  // false = gerade kein Speicher für eine eigene Verschlüsselung
  tlsWartet++; bool da = l.try_lock_for(std::chrono::seconds(8)); tlsWartet--;
  for (int i = 0; da && i < 60 && freierSpeicher() < 65000; i++) delay(100);  // erst, wenn die Verbindung des Radios wieder zu ist
  if (da && freierSpeicher() >= 50000) return true;
  merken("nichts geholt, frei %u", (unsigned)freierSpeicher());
  return false;
}
// Jede Verschlüsselung hält zwei Puffer von je 17 KB, für jede Richtung einen. Wartet das Radio auf seine Antwort, sind beide leer.
// TlsRuhe gibt sie so lange her, dann reicht der Speicher für eine zweite Verschlüsselung zum echten Verzeichnis.
struct TlsRuhe {
  struct Puffer {
    uint8_t **puffer, **zeiger[5], *alt = nullptr, zaehler[8]; size_t gross = 0;  // Die Zeiger der Verbindung zeigen in den Puffer hinein, vorn steht ein Zähler
    void weg() { alt = *puffer; gross = heap_caps_get_allocated_size(alt); memcpy(zaehler, alt, 8); mbedtls_free(alt); *puffer = nullptr; }
    void legen(uint8_t* p) { memcpy(p, zaehler, 8); for (auto z : zeiger) *z = p + (*z - alt); alt = p; }
    bool da() {
      if (*puffer) return true;
      auto* p = (uint8_t*)mbedtls_calloc(1, gross);
      if (!p) return false;
      legen(p); *puffer = p; return true;
    }
  } herein, hinaus;
#define TLS_FELD(f) &s->MBEDTLS_PRIVATE(f)
  static Puffer hinausVon(mbedtls_ssl_context* s) {
    return {TLS_FELD(out_buf), {TLS_FELD(out_ctr), TLS_FELD(out_hdr), TLS_FELD(out_len), TLS_FELD(out_iv), TLS_FELD(out_msg)}};
  }
  explicit TlsRuhe(mbedtls_ssl_context* s)
    : herein{TLS_FELD(in_buf), {TLS_FELD(in_ctr), TLS_FELD(in_hdr), TLS_FELD(in_len), TLS_FELD(in_iv), TLS_FELD(in_msg)}},
      hinaus(hinausVon(s)) {
    if (!s->MBEDTLS_PRIVATE(in_offt) && !s->MBEDTLS_PRIVATE(in_left) && !s->MBEDTLS_PRIVATE(out_left)) { herein.weg(); hinaus.weg(); }
  }
  ~TlsRuhe() { hinaus.da(); herein.da(); }
#undef TLS_FELD
};
static esp_err_t tlsOeffnen(httpd_handle_t h, int fd) {
  int an = 1, wahl = tlsWahl;
  wachHalten();
  tlsWartet++; { TlsPlatz l(tlsEigene, std::chrono::seconds(4)); } tlsWartet--;
  uint32_t start = millis();
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &an, sizeof(an));
  auto* s = new mbedtls_ssl_context;
  mbedtls_ssl_init(s);
  int e = mbedtls_ssl_setup(s, &tlsSatz[wahl].konfig);
  if (!e) {
    mbedtls_ssl_set_bio(s, (void*)(intptr_t)fd, tlsHinaus, tlsHerein, nullptr);
    do e = mbedtls_ssl_handshake(s);
    while ((e == MBEDTLS_ERR_SSL_WANT_READ || e == MBEDTLS_ERR_SSL_WANT_WRITE) && millis() - start < 8000);
  }
  if (e) {
    merken("Verschlüsselung gescheitert: -0x%x, frei %u", -e, (unsigned)freierSpeicher());
    if (e == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE && ++tlsAblehnungen >= 2) tlsWahl = 1;
  } else {
    tlsAblehnungen = 0;
    merken("verschlüsselt in %lu ms, %s, frei %u", (unsigned long)(millis() - start), mbedtls_ssl_get_ciphersuite(s) + 4, (unsigned)freierSpeicher());
  }
  if (e) { tlsFrei(s); return ESP_FAIL; }
  tlsAnfrageVon = -1; tlsStill(fd, true);
  httpd_sess_set_transport_ctx(h, fd, s, tlsFrei);
  httpd_sess_set_send_override(h, fd, tlsSenden);
  httpd_sess_set_recv_override(h, fd, tlsEmpfangen);
  httpd_sess_set_pending_override(h, fd, tlsWartend);
  return ESP_OK;
}
static void tlsSchliessen(httpd_handle_t h, int fd) {
  tlsStill(fd, false);
  auto* s = tlsVon(h, fd);
  if (s && s->MBEDTLS_PRIVATE(out_buf)) mbedtls_ssl_close_notify(s);
  close(fd);
}

esp_err_t tlsServerStart(httpd_handle_t* h, httpd_config_t c) {
  if (tlsVorbereiten(tlsSatz[0], ZERTIFIKAT_KURZ, sizeof(ZERTIFIKAT_KURZ), SCHLUESSEL_KURZ, sizeof(SCHLUESSEL_KURZ)) ||
      tlsVorbereiten(tlsSatz[1], ZERTIFIKAT, sizeof(ZERTIFIKAT), SCHLUESSEL, sizeof(SCHLUESSEL))) return ESP_FAIL;
  c.open_fn = tlsOeffnen; c.close_fn = tlsSchliessen;
  esp_err_t e = httpd_start(h, &c);
  tlsServer = *h;
  return e;
}
