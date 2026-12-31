package de.monstermaker.gondolink;

import android.app.*;
import android.content.*;
import android.content.pm.ServiceInfo;
import android.media.MediaMetadata;
import android.media.session.*;
import android.net.wifi.WifiManager;
import android.os.*;

/** Hält die App wach, solange die Seite „Dieses Gerät“ Musik schickt, und zeigt deren Knöpfe auf dem Sperrbildschirm. */
public final class Wach extends Service {
  private MediaSession sitzung; private PowerManager.WakeLock wach; private WifiManager.WifiLock funk;

  @Override public IBinder onBind(Intent i) { return null; }

  @Override public int onStartCommand(Intent i, int flags, int start) {
    if (sitzung == null) {
      sitzung = new MediaSession(this, "Gondolink");
      sitzung.setCallback(new MediaSession.Callback() {
        @Override public void onPlay() { Haupt.taste("play"); }
        @Override public void onPause() { Haupt.taste("pause"); }
        @Override public void onStop() { Haupt.taste("stop"); }
        @Override public void onSkipToNext() { Haupt.taste("nexttrack"); }
        @Override public void onSkipToPrevious() { Haupt.taste("previoustrack"); }
      });
      sitzung.setActive(true);
      wach = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "gondolink:geraet"); wach.acquire();
      funk = getApplicationContext().getSystemService(WifiManager.class).createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "gondolink:geraet"); funk.acquire();
    }
    if (i != null && i.getAction() != null) Haupt.taste(i.getAction());
    else if (i != null) { titel = i.getStringExtra("titel"); pause = i.getBooleanExtra("pause", false); }
    long kann = PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_STOP
        | PlaybackState.ACTION_SKIP_TO_NEXT | PlaybackState.ACTION_SKIP_TO_PREVIOUS;
    sitzung.setPlaybackState(new PlaybackState.Builder().setActions(kann)
        .setState(pause ? PlaybackState.STATE_PAUSED : PlaybackState.STATE_PLAYING, PlaybackState.PLAYBACK_POSITION_UNKNOWN, 1).build());
    sitzung.setMetadata(new MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, titel).putString(MediaMetadata.METADATA_KEY_ARTIST, "Gondolink").build());
    getSystemService(NotificationManager.class).createNotificationChannel(new NotificationChannel("ton", getString(R.string.kanal), NotificationManager.IMPORTANCE_LOW));
    startForeground(2, new Notification.Builder(this, "ton").setSmallIcon(R.drawable.melden).setContentTitle(titel).setContentText("Gondolink").setOngoing(true)
        .setContentIntent(PendingIntent.getActivity(this, 0, new Intent(this, Haupt.class), PendingIntent.FLAG_IMMUTABLE))
        .addAction(knopf(android.R.drawable.ic_media_previous, R.string.zurueck, "previoustrack"))
        .addAction(pause ? knopf(android.R.drawable.ic_media_play, R.string.weiter, "play") : knopf(android.R.drawable.ic_media_pause, R.string.pause, "pause"))
        .addAction(knopf(android.R.drawable.ic_media_next, R.string.naechstes, "nexttrack"))
        .setStyle(new Notification.MediaStyle().setMediaSession(sitzung.getSessionToken()).setShowActionsInCompactView(0, 1, 2)).build(),
        ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
    return START_NOT_STICKY;
  }
  private String titel = "Gondolink"; private boolean pause;

  private Notification.Action knopf(int bild, int name, String taste) {
    PendingIntent p = PendingIntent.getService(this, 0, new Intent(this, Wach.class).setAction(taste), PendingIntent.FLAG_IMMUTABLE);
    return new Notification.Action.Builder(android.graphics.drawable.Icon.createWithResource(this, bild), getString(name), p).build();
  }

  @Override public void onDestroy() {
    if (sitzung != null) { sitzung.release(); wach.release(); funk.release(); }
  }
}
