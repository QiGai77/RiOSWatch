package org.rios.companion;

/** Pure policy checks for Android companion outdoor watch relay forwarding. */
final class WatchRelayPolicy {
    static final int MAX_BODY_BYTES = 4096;

    private WatchRelayPolicy() {}

    static boolean isAllowedRelayPath(String path) {
        return path != null && path.matches("/v1/phone/relay/(snapshot|plan|plan/async|plan/async/[A-Za-z0-9_.-]{1,80})");
    }

    static boolean isValidWatchToken(String token) {
        return token != null && token.matches("[A-Za-z0-9_-]{32,128}");
    }

    static boolean isValidPayloadSize(int length) {
        return length >= 0 && length <= MAX_BODY_BYTES;
    }

    /** Allow RFC1918, loopback, and Tailscale/WireGuard CGNAT (100.64.0.0/10). */
    static boolean isPrivateOrTailscaleAddress(String host) {
        if (host == null || !host.matches("[0-9]{1,3}(\\.[0-9]{1,3}){3}")) return false;
        String[] parts = host.split("\\.");
        int[] a = new int[4];
        for (int i = 0; i < 4; i++) {
            a[i] = Integer.parseInt(parts[i]);
            if (a[i] > 255 || !parts[i].equals(String.valueOf(a[i]))) return false;
        }
        return a[0] == 10
            || (a[0] == 172 && a[1] >= 16 && a[1] <= 31)
            || (a[0] == 192 && a[1] == 168)
            || a[0] == 127
            || (a[0] == 100 && a[1] >= 64 && a[1] <= 127);
    }
}
