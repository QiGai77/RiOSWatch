package org.rios.companion;

public final class WatchRelayPolicyTest {
    private static void check(boolean cond, String msg) {
        if (!cond) throw new AssertionError(msg);
    }

    public static void main(String[] args) {
        check(WatchRelayPolicy.isAllowedRelayPath("/v1/phone/relay/snapshot"), "snapshot allowed");
        check(WatchRelayPolicy.isAllowedRelayPath("/v1/phone/relay/plan"), "plan allowed");
        check(WatchRelayPolicy.isAllowedRelayPath("/v1/phone/relay/plan/async"), "async allowed");
        check(WatchRelayPolicy.isAllowedRelayPath("/v1/phone/relay/plan/async/req-1"), "async status allowed");
        check(!WatchRelayPolicy.isAllowedRelayPath("/v1/phone/relay/../tasks"), "traversal blocked");
        check(!WatchRelayPolicy.isAllowedRelayPath("/v1/tasks"), "non-relay blocked");

        check(WatchRelayPolicy.isValidWatchToken("0123456789abcdef0123456789abcdef"), "valid token");
        check(!WatchRelayPolicy.isValidWatchToken("short"), "short token rejected");
        check(!WatchRelayPolicy.isValidWatchToken("bad token with spaces 0123456789abcdef"), "space token rejected");

        check(WatchRelayPolicy.isPrivateOrTailscaleAddress("127.0.0.1"), "loopback");
        check(WatchRelayPolicy.isPrivateOrTailscaleAddress("192.168.1.10"), "rfc1918 192");
        check(WatchRelayPolicy.isPrivateOrTailscaleAddress("10.0.0.5"), "rfc1918 10");
        check(WatchRelayPolicy.isPrivateOrTailscaleAddress("100.64.0.1"), "tailscale cgnat");
        check(WatchRelayPolicy.isPrivateOrTailscaleAddress("100.127.255.254"), "tailscale upper");
        check(!WatchRelayPolicy.isPrivateOrTailscaleAddress("8.8.8.8"), "public ipv4 rejected");
        check(!WatchRelayPolicy.isPrivateOrTailscaleAddress("100.128.0.1"), "non-cgnat rejected");

        check(WatchRelayPolicy.isValidPayloadSize(4096), "4096 ok");
        check(!WatchRelayPolicy.isValidPayloadSize(4097), "4097 rejected");
        System.out.println("PASS WatchRelayPolicyTest");
    }
}
