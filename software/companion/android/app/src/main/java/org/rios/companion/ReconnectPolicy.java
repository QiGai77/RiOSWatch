package org.rios.companion;

/** One active, bounded recovery window. Time comes solely from the caller's monotonic clock. */
final class ReconnectPolicy {
    static final long WINDOW_MS=25_000L;
    static final long STOP=-1L;
    private long started=-1,notBefore;
    private int attempts;
    private boolean stopped;

    synchronized boolean recovering(){return started>=0&&!stopped;}
    synchronized boolean online(){return started<0&&!stopped;}
    synchronized void connected(){if(!stopped){started=-1;attempts=0;notBefore=0;}}
    synchronized void stop(){stopped=true;started=-1;notBefore=0;}

    synchronized long failed(long now,long leaseRemaining,TransportFailure failure,int jitterMs){
        if(stopped||!failure.retryable()||leaseRemaining<=0){stop();return STOP;}
        if(started<0)started=now;
        long remaining=Math.min(leaseRemaining,WINDOW_MS-(now-started));
        long backoff=(1L<<Math.min(attempts++,3))*1000L+Math.max(0,Math.min(250,jitterMs));
        long delay=Math.max(backoff,failure.retryAfterMs);
        if(delay>=remaining){stop();return STOP;}
        // Network availability may bypass normal backoff, but never Retry-After.
        notBefore=failure.kind==TransportFailure.Kind.RATE_LIMIT?now+delay:0;
        return delay;
    }

    synchronized boolean expired(long now,long leaseRemaining){
        return stopped||leaseRemaining<=0||(started>=0&&now-started>=WINDOW_MS);
    }
    synchronized boolean canProbe(long now,long leaseRemaining){
        return !stopped&&started>=0&&now-started<WINDOW_MS&&leaseRemaining>0&&now>=notBefore;
    }
}
