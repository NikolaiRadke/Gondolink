package de.monstermaker.gondolink;

import android.Manifest;
import android.app.Activity;
import android.content.*;
import android.content.pm.PackageManager;
import android.media.projection.*;
import android.net.Uri;
import android.os.*;
import android.text.InputType;
import android.view.*;
import android.webkit.*;
import android.widget.*;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.util.Collections;
import org.json.JSONException;
import org.json.JSONObject;

/** Zeigt die Weboberfläche von Gondolink und ergänzt, was ein Browser nicht kann: den Ton des Handys, die Suche und die Lautstärketasten. */
public final class Haupt extends Activity {
  private static Haupt offen;
  private Seite web; private LinearLayout suche; private TextView stand; private EditText adresse; private Button knopf;
  private volatile Gondolink gondolink;
  private SharedPreferences merk;
  private ValueCallback<Uri[]> dateien;
  private boolean wach, geladen;

  /** Android hält Webseiten im Hintergrund an. Solange „Dieses Gerät“ Musik schickt, erfährt die Seite deshalb nichts davon. */
  private final class Seite extends WebView {
    private int sicht = VISIBLE;
    Seite() { super(Haupt.this); }
    @Override protected void onWindowVisibilityChanged(int s) { sicht = s; super.onWindowVisibilityChanged(wach ? VISIBLE : s); }
    void melden() { super.onWindowVisibilityChanged(wach ? VISIBLE : sicht); }
  }

  @Override protected void onCreate(Bundle b) {
    super.onCreate(b);
    offen = this;
    merk = getSharedPreferences("app", 0);
    if (!Dienst.laeuft) Dienst.laut(this);  // falls die App beim letzten Mal abgewürgt wurde
    FrameLayout alles = new FrameLayout(this);
    web = new Seite(); web.setBackgroundColor(getColor(R.color.grund));
    WebSettings w = web.getSettings();
    w.setJavaScriptEnabled(true); w.setDomStorageEnabled(true); w.setMediaPlaybackRequiresUserGesture(false); w.setAllowFileAccess(false); w.setAllowContentAccess(true);
    web.addJavascriptInterface(new Bruecke(), "Handy");
    web.setWebViewClient(new Netz());
    web.setWebChromeClient(new WebChromeClient() {
      @Override public boolean onShowFileChooser(WebView v, ValueCallback<Uri[]> antwort, FileChooserParams was) { return waehlen(antwort, was); }
    });
    alles.addView(web); alles.addView(sucheBauen()); setContentView(alles);
    suchen();
  }
  @Override protected void onDestroy() {
    if (offen == this) offen = null;
    stopService(new Intent(this, Wach.class));
    web.destroy();
    super.onDestroy();
  }

  // ---------- Gondolink suchen

  private View sucheBauen() {
    float d = getResources().getDisplayMetrics().density; int rand = (int) (24 * d);
    suche = new LinearLayout(this); suche.setOrientation(LinearLayout.VERTICAL); suche.setGravity(Gravity.CENTER_HORIZONTAL);
    suche.setPadding(rand, 2 * rand, rand, rand); suche.setBackgroundColor(getColor(R.color.grund));
    ImageView bild = new ImageView(this); bild.setImageResource(R.drawable.symbol); suche.addView(bild, new LinearLayout.LayoutParams(-1, (int) (120 * d)));
    stand = new TextView(this); stand.setTextSize(17); stand.setGravity(Gravity.CENTER); suche.addView(stand, abstand(d));
    adresse = new EditText(this); adresse.setHint(R.string.adresse); adresse.setSingleLine(true);
    adresse.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI); suche.addView(adresse, abstand(d));
    knopf = new Button(this); knopf.setText(R.string.nochmal); suche.addView(knopf, abstand(d));
    knopf.setOnClickListener(new View.OnClickListener() { @Override public void onClick(View v) {
      merk.edit().putString("adresse", adresse.getText().toString().trim()).apply(); suchen();
    } });
    return suche;
  }
  private LinearLayout.LayoutParams abstand(float d) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.topMargin = (int) (20 * d); return p; }
  private void sucheZeigen(int text, boolean fertig) {
    stand.setText(text); adresse.setText(merk.getString("adresse", ""));
    adresse.setVisibility(fertig ? View.VISIBLE : View.GONE); knopf.setVisibility(fertig ? View.VISIBLE : View.GONE);
    suche.setVisibility(View.VISIBLE); web.setVisibility(View.INVISIBLE); geladen = false;
  }
  private void suchen() {
    sucheZeigen(R.string.sucht, false);
    new Thread("Suche") { @Override public void run() {
      Wlan wlan = new Wlan(Haupt.this);
      final Gondolink g = wlan.ip == null ? null : Gondolink.finden(wlan.netz, merk.getString("adresse", ""), wlan.ip);
      final int fehler = wlan.ip == null ? R.string.kein_wlan : R.string.nicht_gefunden;
      runOnUiThread(new Runnable() { @Override public void run() {
        if (isDestroyed()) return;
        if (g == null) { sucheZeigen(fehler, true); return; }
        merk.edit().putString("adresse", g.adresse).apply();
        gondolink = g; geladen = true;
        web.loadUrl("http://" + g.adresse + "/");
      } });
    } }.start();
  }

  // ---------- Weboberfläche

  private final class Netz extends WebViewClient {
    /** Diese Seiten holt die App selbst und setzt ihre Zusätze ein. Das gilt auch für Seiten in einem Rahmen. */
    @Override public WebResourceResponse shouldInterceptRequest(WebView v, WebResourceRequest r) {
      Gondolink g = gondolink; String pfad = r.getUrl().getPath();
      if (g == null || pfad == null || !r.getMethod().equals("GET") || !g.adresse.equals(r.getUrl().getAuthority())) return null;
      boolean ton = pfad.equals(Gondolink.HANDYTON);
      String zusatz = ton ? "handyton.js" : pfad.equals("/") ? "kachel.js" : pfad.equals("/geraet") ? "geraet.js" : null;
      if (zusatz == null) return null;
      try {
        String html = g.seite(pfad, beilage(zusatz), ton ? beilage("handyton.html") : null);
        return new WebResourceResponse("text/html", "utf-8", 200, "OK", Collections.singletonMap("Cache-Control", "no-store"), new ByteArrayInputStream(html.getBytes("UTF-8")));
      } catch (IOException e) { return null; }  // dann fragt die WebView selbst und meldet den Fehler
    }
    @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
      Gondolink g = gondolink; Uri u = r.getUrl();
      if (g != null && g.adresse.equals(u.getAuthority())) return false;
      if ("http".equals(u.getScheme()) || "https".equals(u.getScheme()))
        try { startActivity(new Intent(Intent.ACTION_VIEW, u)); } catch (ActivityNotFoundException e) { /* kein Browser da */ }
      return true;
    }
    @Override public void onPageFinished(WebView v, String url) {
      if (geladen) { suche.setVisibility(View.GONE); web.setVisibility(View.VISIBLE); }
    }
    @Override public void onReceivedError(WebView v, WebResourceRequest r, WebResourceError e) {
      if (r.isForMainFrame()) sucheZeigen(R.string.antwortet_nicht, true);
    }
  }
  private String beilage(String name) throws IOException { return new String(Gondolink.lesen(getAssets().open(name)), "UTF-8"); }

  @Override public void onBackPressed() { if (geladen && web.canGoBack()) web.goBack(); else moveTaskToBack(true); }

  @Override public boolean onKeyDown(int taste, KeyEvent e) {
    boolean lauter = taste == KeyEvent.KEYCODE_VOLUME_UP;
    if (!geladen || !lauter && taste != KeyEvent.KEYCODE_VOLUME_DOWN) return super.onKeyDown(taste, e);
    if (e.getRepeatCount() % 3 == 0) web.evaluateJavascript("typeof laut==='function'&&lage.an1&&laut(lautWert" + (lauter ? "+1" : "-1") + ")", null);
    return true;
  }
  @Override public boolean onKeyUp(int taste, KeyEvent e) {
    return geladen && (taste == KeyEvent.KEYCODE_VOLUME_UP || taste == KeyEvent.KEYCODE_VOLUME_DOWN) || super.onKeyUp(taste, e);
  }

  /** Knopf auf dem Sperrbildschirm, die Seite „Dieses Gerät“ führt ihn aus */
  static void taste(String name) {
    if (offen != null) offen.web.evaluateJavascript("window.gondolinkTaste&&gondolinkTaste('" + name + "')", null);
  }

  /** Was die Webseite von der App braucht. Android ruft das nicht im Hauptfaden auf. */
  private final class Bruecke {
    @JavascriptInterface public String stand() throws JSONException {
      Strom s = Dienst.strom;
      return new JSONObject().put("an", Dienst.laeuft).put("hoert", s != null && s.hoerer() > 0)
          .put("ton", Dienst.laeuft && Dienst.letzterTon > 0 && SystemClock.elapsedRealtime() - Dienst.letzterTon < 2000)
          .put("stumm", merk.getBoolean("stumm", true)).put("fehler", Dienst.fehler).toString();
    }
    @JavascriptInterface public void starten() { runOnUiThread(new Runnable() { @Override public void run() { erlaubnis(); } }); }
    @JavascriptInterface public void beenden() { stopService(new Intent(Haupt.this, Dienst.class)); }
    @JavascriptInterface public void stumm(boolean an) {
      merk.edit().putBoolean("stumm", an).commit();
      if (Dienst.laeuft) { if (an) Dienst.stumm(Haupt.this); else Dienst.laut(Haupt.this); }
    }
    @JavascriptInterface public void wach(final boolean an, final boolean pause, final String titel) {
      runOnUiThread(new Runnable() { @Override public void run() {
        Intent i = new Intent(Haupt.this, Wach.class).putExtra("titel", titel).putExtra("pause", pause);
        if (an) try { if (wach) startService(i); else startForegroundService(i); } catch (IllegalStateException e) { return; }  // im Hintergrund nicht erlaubt
        else if (wach) stopService(i);
        if (wach != an) { wach = an; web.melden(); }
      } });
    }
  }

  // ---------- Dateien für „Dieses Gerät“ und Senderbilder

  private boolean waehlen(ValueCallback<Uri[]> antwort, WebChromeClient.FileChooserParams was) {
    if (dateien != null) dateien.onReceiveValue(null);
    dateien = antwort;
    String arten = String.join(",", was.getAcceptTypes());
    Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
        .setType(arten.contains("image") ? "image/*" : arten.contains("audio") || arten.contains(".mp3") ? "audio/mpeg" : "*/*")
        .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, was.getMode() == WebChromeClient.FileChooserParams.MODE_OPEN_MULTIPLE);
    try { startActivityForResult(i, 3); return true; } catch (ActivityNotFoundException e) { dateien = null; return false; }
  }
  private static Uri[] auswahl(Intent i) {
    if (i == null) return null;
    ClipData c = i.getClipData();
    if (c == null) return i.getData() == null ? null : new Uri[] {i.getData()};
    Uri[] r = new Uri[c.getItemCount()];
    for (int k = 0; k < r.length; k++) r[k] = c.getItemAt(k).getUri();
    return r;
  }

  // ---------- Ton des Handys

  private void erlaubnis() {
    if (Dienst.laeuft) return;
    Dienst.fehler = "";
    if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) { freigabe(); return; }
    requestPermissions(Build.VERSION.SDK_INT >= 33 ? new String[] {Manifest.permission.RECORD_AUDIO, Manifest.permission.POST_NOTIFICATIONS}
        : new String[] {Manifest.permission.RECORD_AUDIO}, 1);
  }
  @Override public void onRequestPermissionsResult(int nr, String[] was, int[] ok) {
    if (ok.length > 0 && ok[0] == PackageManager.PERMISSION_GRANTED) freigabe(); else Dienst.fehler = getString(R.string.keine_erlaubnis);
  }
  private void freigabe() {
    MediaProjectionManager m = getSystemService(MediaProjectionManager.class);
    // Ab Android 14 gleich den ganzen Bildschirm vorschlagen: Bei „eine App“ gäbe es nur deren Ton
    startActivityForResult(Build.VERSION.SDK_INT >= 34 ? m.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay())
        : m.createScreenCaptureIntent(), 2);
  }
  @Override protected void onActivityResult(int nr, int ergebnis, Intent i) {
    if (nr == 3 && dateien != null) { dateien.onReceiveValue(ergebnis == RESULT_OK ? auswahl(i) : null); dateien = null; }
    if (nr != 2) return;
    if (ergebnis == RESULT_OK && i != null) startForegroundService(new Intent(this, Dienst.class).putExtra(Dienst.ERLAUBNIS, i));
    else Dienst.fehler = getString(R.string.keine_erlaubnis);
  }
}
