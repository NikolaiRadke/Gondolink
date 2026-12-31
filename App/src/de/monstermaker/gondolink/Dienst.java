package de.monstermaker.gondolink;

import android.app.*;
import android.content.*;
import android.content.pm.ServiceInfo;
import android.media.*;
import android.media.projection.*;
import android.net.wifi.WifiManager;
import android.os.*;
import java.io.IOException;

/** Schneidet den Ton anderer Apps mit und sendet ihn. Läuft weiter, wenn der Bildschirm aus ist. */
public final class Dienst extends Service {
  static final String STOPP = "stopp", ERLAUBNIS = "erlaubnis";
  static volatile boolean laeuft;
  static volatile String fehler = "";
  static volatile Strom strom;
  static volatile long letzterTon;  // wann zuletzt etwas zu hören war

  private volatile boolean weiter;
  private MediaProjection aufnahme;
  private PowerManager.WakeLock wach;
  private WifiManager.WifiLock funk;

  @Override public IBinder onBind(Intent i) { return null; }

  @Override public int onStartCommand(Intent i, int flags, int start) {
    if (i == null || STOPP.equals(i.getAction())) { stopSelf(); return START_NOT_STICKY; }
    if (weiter) return START_NOT_STICKY;
    // Reihenfolge ist seit Android 14 vorgeschrieben: erst Vordergrunddienst, dann die Aufnahme
    startForeground(1, meldung(), ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
    Intent erlaubnis = i.getParcelableExtra(ERLAUBNIS);
    aufnahme = erlaubnis == null ? null : getSystemService(MediaProjectionManager.class).getMediaProjection(Activity.RESULT_OK, erlaubnis);
    if (aufnahme == null) { fehler = getString(R.string.keine_erlaubnis); stopSelf(); return START_NOT_STICKY; }
    aufnahme.registerCallback(new MediaProjection.Callback() { @Override public void onStop() { stopSelf(); } }, new Handler(Looper.getMainLooper()));
    wach = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "gondolink:ton");
    wach.acquire();
    funk = getApplicationContext().getSystemService(WifiManager.class).createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "gondolink:ton");
    funk.acquire();
    fehler = ""; letzterTon = 0; weiter = laeuft = true;
    if (getSharedPreferences("app", 0).getBoolean("stumm", true)) stumm(this);
    new Thread("Ton") { @Override public void run() { senden(); } }.start();
    return START_NOT_STICKY;
  }

  private void senden() {
    android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_AUDIO);
    AudioRecord mikro = null; Strom s = null;
    try {
      s = new Strom(Strom.ANSCHLUSS);
      AudioPlaybackCaptureConfiguration was = new AudioPlaybackCaptureConfiguration.Builder(aufnahme)
          .addMatchingUsage(AudioAttributes.USAGE_MEDIA).addMatchingUsage(AudioAttributes.USAGE_UNKNOWN).build();
      AudioFormat art = new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(Mp3.RATE)
          .setChannelMask(AudioFormat.CHANNEL_IN_STEREO).build();
      mikro = new AudioRecord.Builder().setAudioFormat(art).setBufferSizeInBytes(Mp3.RATE * 4)
          .setAudioPlaybackCaptureConfig(was).build();
      mikro.startRecording();
      strom = s;
      Mp3 mp3 = new Mp3();
      final Strom meiner = s;
      new Thread("Anmelden") { @Override public void run() { anmelden(meiner); } }.start();
      short[] ton = new short[1152 * 2 * 2];
      long anfang = SystemClock.elapsedRealtime(), werte = 0;
      while (weiter) {
        if (radioWeg(s)) { fehler = getString(R.string.radio_weg); break; }
        int n = mikro.read(ton, 0, ton.length, AudioRecord.READ_NON_BLOCKING);
        if (n < 0) throw new IOException("Aufnahme abgebrochen (" + n + ")");
        if (n == 0) {
          // Manche Geräte liefern nichts, solange nichts spielt. Dann Stille senden, sonst legt das Radio auf.
          long soll = (SystemClock.elapsedRealtime() - anfang) * Mp3.RATE / 1000 * 2;
          if (soll - werte < Mp3.RATE) { SystemClock.sleep(10); continue; }
          n = ton.length; java.util.Arrays.fill(ton, (short) 0);
        } else for (int i = 0; i < n; i++) if (ton[i] > 30 || ton[i] < -30) { letzterTon = SystemClock.elapsedRealtime(); break; }
        werte += n;
        s.dazu(mp3.packen(ton, n));
      }
    } catch (Exception e) {
      if (weiter) fehler = getString(R.string.abgebrochen, e.getMessage());
    } finally {
      if (mikro != null) mikro.release();
      if (s != null) s.schliessen();
      strom = null;
      stopSelf();
    }
  }

  private void anmelden(Strom s) {
    try {
      Wlan wlan = new Wlan(this);
      Gondolink g = wlan.ip == null ? null : Gondolink.finden(wlan.netz, getSharedPreferences("app", 0).getString("adresse", ""), wlan.ip);
      if (g == null) { fehler = getString(wlan.ip == null ? R.string.kein_wlan : R.string.nicht_gefunden); weiter = false; return; }
      while (weiter && !s.bereit()) SystemClock.sleep(50);
      if (!weiter) return;
      if (g.anwaehlen("http://" + wlan.ip + ":" + Strom.ANSCHLUSS + Strom.PFAD, getString(R.string.sendername))) { zuletztGehoert = SystemClock.elapsedRealtime(); return; }
      fehler = getString(R.string.nicht_eingetragen);
    } catch (Exception e) { if (weiter) fehler = getString(R.string.antwortet_nicht); }
    weiter = false;
  }

  /** Spielt das Radio seit einer Minute etwas anderes, ist Schluss. Sonst bliebe das Handy stumm. */
  private volatile long zuletztGehoert;
  private boolean radioWeg(Strom s) {
    long jetzt = SystemClock.elapsedRealtime();
    if (s.hoerer() > 0) zuletztGehoert = jetzt;
    return zuletztGehoert > 0 && jetzt - zuletztGehoert > 60000;
  }

  @Override public void onDestroy() {
    weiter = laeuft = false;
    if (aufnahme != null) aufnahme.stop();
    if (wach != null) wach.release();
    if (funk != null) funk.release();
    laut(this);
  }

  // Mitgeschnitten wird vor der Lautstärke, das Handy darf also stumm sein. Der alte Wert übersteht auch einen Absturz.
  static void stumm(Context c) {
    AudioManager a = c.getSystemService(AudioManager.class); SharedPreferences p = c.getSharedPreferences("app", 0);
    if (!p.contains("laut")) p.edit().putInt("laut", a.getStreamVolume(AudioManager.STREAM_MUSIC)).commit();
    a.setStreamVolume(AudioManager.STREAM_MUSIC, 0, 0);
  }
  static void laut(Context c) {
    SharedPreferences p = c.getSharedPreferences("app", 0);
    if (!p.contains("laut")) return;
    c.getSystemService(AudioManager.class).setStreamVolume(AudioManager.STREAM_MUSIC, p.getInt("laut", 0), 0);
    p.edit().remove("laut").commit();
  }

  private Notification meldung() {
    getSystemService(NotificationManager.class).createNotificationChannel(new NotificationChannel("ton", getString(R.string.kanal), NotificationManager.IMPORTANCE_LOW));
    PendingIntent auf = PendingIntent.getActivity(this, 0, new Intent(this, Haupt.class), PendingIntent.FLAG_IMMUTABLE);
    PendingIntent halt = PendingIntent.getService(this, 1, new Intent(this, Dienst.class).setAction(STOPP), PendingIntent.FLAG_IMMUTABLE);
    return new Notification.Builder(this, "ton").setSmallIcon(R.drawable.melden).setContentTitle("Gondolink")
        .setContentText(getString(R.string.meldung)).setContentIntent(auf).setOngoing(true)
        .addAction(new Notification.Action.Builder(null, getString(R.string.beenden), halt).build()).build();
  }
}
