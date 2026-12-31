package de.monstermaker.gondolink;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

/** Kleiner Internetradio-Sender: liefert den laufenden Ton unter http://Handy:8020/handy.mp3 */
final class Strom {
  static final int ANSCHLUSS = 8020;
  static final String PFAD = "/handy.mp3";
  static final int VORLAUF = 3 * Mp3.BYTES_JE_SEKUNDE;  // bekommt das Radio sofort, sonst fängt es nicht an oder stottert
  private final byte[] ring = new byte[16 * Mp3.BYTES_JE_SEKUNDE];
  private long ende;  // so viele Bytes kamen insgesamt
  private boolean zu;
  private int hoerer;
  private final ServerSocket tuer = new ServerSocket();

  Strom(int anschluss) throws IOException {
    tuer.setReuseAddress(true);
    tuer.bind(new InetSocketAddress(anschluss));
    new Thread("Tür") { @Override public void run() { annehmen(); } }.start();
  }

  synchronized void dazu(byte[] mp3) {
    for (int da = 0; da < mp3.length; ) {
      int ort = (int) (ende % ring.length), n = Math.min(mp3.length - da, ring.length - ort);
      System.arraycopy(mp3, da, ring, ort, n);
      da += n; ende += n;
    }
    notifyAll();
  }
  synchronized boolean bereit() { return ende >= VORLAUF; }
  synchronized int hoerer() { return hoerer; }
  synchronized void schliessen() {
    zu = true; notifyAll();
    try { tuer.close(); } catch (IOException e) { /* schon zu */ }
  }

  private void annehmen() {
    while (true) {
      final Socket s;
      try { s = tuer.accept(); } catch (IOException e) { return; }
      new Thread("Hörer") { @Override public void run() {
        try { bedienen(s); } catch (IOException e) { /* Radio hat aufgelegt */ }
        finally { try { s.close(); } catch (IOException e) { /* schon zu */ } }
      } }.start();
    }
  }

  private void bedienen(Socket s) throws IOException {
    s.setSoTimeout(5000);
    s.setTcpNoDelay(true);
    InputStream ein = s.getInputStream();
    StringBuilder kopf = new StringBuilder();
    while (kopf.indexOf("\r\n\r\n") < 0) {
      int c = ein.read();
      if (c < 0 || kopf.length() > 4000) return;
      kopf.append((char) c);
    }
    String[] zeile = kopf.substring(0, kopf.indexOf("\r\n")).split(" ");
    OutputStream aus = s.getOutputStream();
    boolean nurKopf = zeile[0].equals("HEAD");
    if (zeile.length < 2 || !zeile[1].equals(PFAD) || !nurKopf && !zeile[0].equals("GET")) {
      aus.write("HTTP/1.0 404 Not Found\r\nConnection: close\r\n\r\n".getBytes(StandardCharsets.US_ASCII));
      return;
    }
    aus.write(("HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nCache-Control: no-cache, no-store\r\nConnection: close\r\n"
        + "icy-name: Gondolink\r\nicy-br: " + Mp3.KBIT + "\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
    if (nurKopf) return;
    long stelle;
    synchronized (this) { stelle = Math.max(0, ende - VORLAUF); hoerer++; }
    try {
      byte[] teil = new byte[8192];
      while (true) {
        int n;
        synchronized (this) {
          while (ende == stelle && !zu) try { wait(); } catch (InterruptedException e) { return; }
          if (zu) return;
          if (ende - stelle > ring.length) stelle = ende - VORLAUF;  // WLAN hing zu lange, neu ansetzen
          int ort = (int) (stelle % ring.length);
          n = (int) Math.min(Math.min(ende - stelle, teil.length), ring.length - ort);
          System.arraycopy(ring, ort, teil, 0, n);
        }
        aus.write(teil, 0, n);
        stelle += n;
      }
    } finally { synchronized (this) { hoerer--; } }
  }
}
