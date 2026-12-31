package org.rios.companion;

import android.content.Context;
import android.content.SharedPreferences;
import java.util.*;

/** Separate BLE-only notification route. Revocation never silently reroutes a notification to HTTPS. */
final class LocalWatchPolicy {
    private static SharedPreferences prefs(Context c){return c.getSharedPreferences("rios_local_watch_policy",Context.MODE_PRIVATE);}
    static Set<String> selected(Context c){return Set.copyOf(prefs(c).getStringSet("selected",Set.of()));}
    static boolean enabled(Context c){return prefs(c).getBoolean("enabled",false);}
    static boolean allowFindPhone(Context c){return prefs(c).getBoolean("allow_find",false);}
    static void setFindPhone(Context c,boolean value){prefs(c).edit().putBoolean("allow_find",value).apply();}
    static boolean ownsRoute(Context c,String pkg){return selected(c).contains(pkg)||prefs(c).getStringSet("blocked",Set.of()).contains(pkg);}
    static boolean maySend(Context c,String pkg){return enabled(c)&&selected(c).contains(pkg);}
    static synchronized void configure(Context c,boolean on,Set<String> packages){
        if(packages.size()>12)throw new IllegalArgumentException("notification allowlist");
        SharedPreferences p=prefs(c);Set<String> before=selected(c),blocked=new HashSet<>(p.getStringSet("blocked",Set.of()));
        blocked.addAll(before);blocked.removeAll(packages);
        p.edit().putStringSet("selected",new HashSet<>(packages)).putStringSet("blocked",blocked).putBoolean("enabled",on).apply();
    }
}
