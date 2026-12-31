package de.monstermaker.gondolink;

import android.content.Context;
import android.net.*;
import java.net.Inet4Address;

/** Das WLAN und die eigene Adresse darin. ip = null: nicht im WLAN */
final class Wlan {
  Network netz; String ip;
  Wlan(Context c) {
    ConnectivityManager cm = c.getSystemService(ConnectivityManager.class);
    for (Network n : cm.getAllNetworks()) {
      NetworkCapabilities k = cm.getNetworkCapabilities(n); LinkProperties l = cm.getLinkProperties(n);
      if (k == null || l == null || k.hasTransport(NetworkCapabilities.TRANSPORT_VPN) || !k.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) continue;
      for (LinkAddress a : l.getLinkAddresses()) if (a.getAddress() instanceof Inet4Address) { netz = n; ip = a.getAddress().getHostAddress(); }
    }
  }
}
