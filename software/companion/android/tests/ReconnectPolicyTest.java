package org.rios.companion;

import javax.net.ssl.SSLHandshakeException;
import java.net.SocketTimeoutException;
public final class ReconnectPolicyTest {
    private static void check(boolean value){if(!value)throw new AssertionError();}
    public static void main(String[] args){
        TransportFailure network=TransportFailure.classify(new SocketTimeoutException());
        check(network.retryable());
        for(int code:new int[]{401,403,400,409,500})check(!TransportFailure.http(code,null).retryable());
        for(int code:new int[]{502,503,504,429})check(TransportFailure.http(code,null).retryable());
        check(!TransportFailure.classify(new SSLHandshakeException("fixture")).retryable());
        for(int cycle=0;cycle<1000;cycle++){
            ReconnectPolicy p=new ReconnectPolicy();long now=10_000;
            // Model 3/10/20-second outages. All probes are read-only and stay
            // inside the original lease; no new pairing or command dispatch.
            int outage=new int[]{3000,10000,20000}[cycle%3];
            long delay=p.failed(now,900_000,network,0);
            check(delay==1000&&p.recovering());
            for(long attempted=now+delay;attempted<now+outage;){
                check(p.canProbe(attempted,900_000));
                delay=p.failed(attempted,900_000,network,0);
                if(delay==ReconnectPolicy.STOP)break;
                attempted+=delay;
            }
            // A network-available callback can wake a normal backoff early.
            check(p.canProbe(now+outage,900_000));p.connected();check(p.online()&&!p.recovering());
            p.stop();check(!p.online()&&!p.canProbe(now+outage,900_000));
            check(p.failed(now+outage,900_000,network,0)==ReconnectPolicy.STOP);
        }
        ReconnectPolicy rate=new ReconnectPolicy();
        check(rate.failed(0,30_000,TransportFailure.http(429,"8"),0)==8000);
        check(!rate.canProbe(7999,30000)&&rate.canProbe(8000,30000));
        check(new ReconnectPolicy().failed(0,5000,TransportFailure.http(429,"30"),0)==ReconnectPolicy.STOP);
        check(new ReconnectPolicy().failed(0,999,network,0)==ReconnectPolicy.STOP);
        check(new ReconnectPolicy().failed(0,900000,TransportFailure.http(401,null),0)==ReconnectPolicy.STOP);
        System.out.println("PASS 1000 simulated short reconnect windows, monotonic lease, Retry-After, final errors and stop fence");
    }
}
