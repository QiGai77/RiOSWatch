package org.rios.companion;

/** Monotonic, explicitly opted-in, finite session lease. No persisted credentials. */
final class PhoneLease {
    static final long MAX_LEASE_MS=900_000L;
    static final long MAX_VISIBLE_MS=6*60*60*1000L;
    private final boolean renewable;
    private long absoluteDeadline;
    private long deadline;
    PhoneLease(long requestedAt,int expiresSeconds,boolean renewable,int absoluteSeconds){
        this.renewable=renewable;
        absoluteDeadline=requestedAt+bounded(absoluteSeconds,renewable?MAX_VISIBLE_MS:MAX_LEASE_MS);
        deadline=Math.min(absoluteDeadline,requestedAt+bounded(expiresSeconds,MAX_LEASE_MS));
    }
    private static long bounded(int seconds,long cap){
        if(seconds<=0)throw new SecurityException("Invalid session expiry");
        return Math.min(seconds*1000L,cap);
    }
    synchronized boolean active(long now){return now<deadline;}
    synchronized long remaining(long now){return Math.max(0,deadline-now);}
    synchronized boolean isRenewable(){return renewable;}
    synchronized boolean canRenew(long now){return renewable&&now<deadline&&deadline<absoluteDeadline;}
    synchronized boolean shouldRenew(long now){
        return canRenew(now)&&deadline-now<=120_000L;
    }
    synchronized void renew(long requestedAt,int expiresSeconds,int absoluteSeconds){
        if(!renewable||requestedAt>=deadline)throw new SecurityException("Session cannot renew");
        // Never let a server response move the original opt-in cap later.
        absoluteDeadline=Math.min(absoluteDeadline,requestedAt+bounded(absoluteSeconds,MAX_VISIBLE_MS));
        deadline=Math.min(absoluteDeadline,requestedAt+bounded(expiresSeconds,MAX_LEASE_MS));
    }
}
