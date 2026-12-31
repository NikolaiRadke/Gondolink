package de.monstermaker.gondolink;

import android.net.Network;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.URL;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import java.util.zip.GZIPInputStream;

/** Findet Gondolink im Heimnetz, trägt das Handy dort als Sender ein und wählt ihn am Radio an, über dieselben Wege wie die Webseite. */
final class Gondolink {
  static final String[] NAMEN = {"gondolink", "gondolink.fritz.box", "gondolink.local"};
  private final Network netz;  // WLAN, auch wenn nebenbei ein VPN läuft; null = egal
  final String adresse;

  Gondolink(Network netz, String adresse) { this.netz = netz; this.adresse = adresse; }

  /** Erst die bekannte Adresse, dann die üblichen Namen, zuletzt alle Adressen im selben Netz wie eigene. null = nicht da */
  static Gondolink finden(final Network netz, String bekannt, String eigene) {
    String b = bekannt.trim().replaceFirst("^https?://", "").replaceFirst("/.*$", "");
    if (!b.isEmpty() && new Gondolink(netz, b).istDa(4000)) return new Gondolink(netz, b);
    for (String name : NAMEN) try {
      String ip = (netz == null ? InetAddress.getByName(name) : netz.getByName(name)).getHostAddress();
      if (ip.indexOf(':') < 0 && new Gondolink(netz, ip).istDa(4000)) return new Gondolink(netz, ip);
    } catch (IOException e) { /* nächster Name */ }
    final String vorn = eigene.substring(0, eigene.lastIndexOf('.') + 1);
    final AtomicReference<Gondolink> da = new AtomicReference<>(); final CountDownLatch fertig = new CountDownLatch(254);
    ExecutorService viele = Executors.newFixedThreadPool(64);
    for (int i = 1; i < 255; i++) {
      final Gondolink g = new Gondolink(netz, vorn + i);
      viele.execute(new Runnable() { @Override public void run() {
        if (da.get() == null && g.istDa(1500) && da.compareAndSet(null, g)) while (fertig.getCount() > 0) fertig.countDown();
        else fertig.countDown();
      } });
    }
    try { fertig.await(20, TimeUnit.SECONDS); } catch (InterruptedException e) { /* dann eben nicht */ }
    viele.shutdownNow();
    return da.get();
  }

  private boolean istDa(int ms) {
    try { return new String(fragen("/sender", null, ms), "UTF-8").matches("(?s)\\d{4}\t.*"); } catch (IOException e) { return false; }
  }
  private String liste() throws IOException { return new String(fragen("/sender", null, 4000), "UTF-8"); }

  /** false = Gondolink hat den Sender nicht übernommen */
  boolean anwaehlen(String url, String name) throws IOException {
    String liste = liste(), id = nummer(liste, url);
    if (id == null) id = nummer(new String(fragen("/sender", neueListe(liste, url, name), 4000), "UTF-8"), url);
    if (id != null) fragen("/nas", "sender " + id, 4000);
    return id != null;
  }

  static String nummer(String liste, String url) {
    for (String z : liste.split("\n")) { String[] f = z.split("\t"); if (f.length > 2 && f[2].equals(url)) return f[0]; }
    return null;
  }
  /** Alle anderen Sender bleiben, wie sie sind. Ein Eintrag mit alter Adresse des Handys bekommt die neue. */
  static String neueListe(String liste, String url, String name) {
    StringBuilder r = new StringBuilder(); boolean da = false;
    for (String z : liste.split("\n")) {
      String[] f = z.split("\t");
      if (f.length < 3) continue;
      boolean handy = f[2].endsWith(":" + Strom.ANSCHLUSS + Strom.PFAD);
      if (handy && da) continue;
      da |= handy;
      r.append(f[0]).append('\t').append(f[1]).append('\t').append(handy ? url : f[2]).append('\n');
    }
    return da ? r.toString() : r + "0\t" + name + "\t" + url + "\n";
  }

  /** Eine Webseite von Gondolink samt der Zusätze der App. HANDYTON gibt es dort nicht, sie entsteht aus Kopf und Fußzeile einer anderen. */
  static final String HANDYTON = "/handy-ton";
  String seite(String pfad, String skript, String inhalt) throws IOException {
    return einbauen(new String(fragen(inhalt == null ? pfad : "/quelle?0", null, 8000), "UTF-8"), skript, inhalt);
  }
  static String einbauen(String html, String skript, String inhalt) throws IOException {
    if (inhalt != null) {
      int a = html.indexOf("<h1", html.indexOf("<main>")), e = html.indexOf("</main>"), s = html.lastIndexOf("<script>"), t = html.lastIndexOf("</script>");
      if (a < 0 || e < a || s < e || t < s) throw new IOException("Seite unbekannt");
      html = html.substring(0, a) + inhalt + html.substring(e, s) + "<script>uebersetzen({});" + html.substring(t);
    }
    int ende = html.lastIndexOf("</body>");
    if (ende < 0) throw new IOException("Seite unvollständig");
    return html.substring(0, ende) + "<script>" + skript + "</script>" + html.substring(ende);
  }

  private byte[] fragen(String pfad, String inhalt, int ms) throws IOException {
    URL u = new URL("http://" + adresse + pfad);
    HttpURLConnection h = (HttpURLConnection) (netz == null ? u.openConnection() : netz.openConnection(u));
    try {
      h.setConnectTimeout(ms); h.setReadTimeout(Math.max(ms, inhalt == null ? 0 : 15000));
      h.setInstanceFollowRedirects(false);
      if (inhalt != null) {
        byte[] b = inhalt.getBytes("UTF-8");
        h.setDoOutput(true);
        h.setRequestProperty("X-Senderliste", "1");
        h.setRequestProperty("Content-Type", "text/plain; charset=utf-8");
        h.setFixedLengthStreamingMode(b.length);
        h.getOutputStream().write(b);
      }
      if (h.getResponseCode() != 200) throw new IOException(pfad + ": " + h.getResponseCode());
      byte[] r = lesen(h.getInputStream());
      return r.length > 2 && r[0] == 31 && r[1] == (byte) 139 ? lesen(new GZIPInputStream(new ByteArrayInputStream(r))) : r;
    } finally { h.disconnect(); }
  }
  static byte[] lesen(InputStream ein) throws IOException {
    ByteArrayOutputStream r = new ByteArrayOutputStream(); byte[] t = new byte[4096];
    for (int n; (n = ein.read(t)) > 0; ) {
      r.write(t, 0, n);
      if (r.size() > 2000000) throw new IOException("zu groß");  // fremdes Gerät bei der Suche
    }
    return r.toByteArray();
  }
}
