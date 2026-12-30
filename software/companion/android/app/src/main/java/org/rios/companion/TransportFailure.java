package org.rios.companion;

import java.io.IOException;
import java.net.ProtocolException;
import javax.net.ssl.SSLException;

/** Deliberately excludes response bodies, credentials, addresses and raw exception text. */
final class TransportFailure extends IOException {
    enum Kind { NETWORK, TEMPORARY, RATE_LIMIT, UNAUTHORIZED, FORBIDDEN, TLS, REJECTED, PROTOCOL }
    final Kind kind;
    final int httpStatus;
    final long retryAfterMs;

    TransportFailure(Kind kind, int status, long retryAfterMs) {
        super(kind.name());
        this.kind=kind;this.httpStatus=status;this.retryAfterMs=retryAfterMs;
    }

    boolean retryable() {return kind==Kind.NETWORK||kind==Kind.TEMPORARY||kind==Kind.RATE_LIMIT;}

    static TransportFailure http(int code,String retryAfter) {
        Kind kind=code==401?Kind.UNAUTHORIZED:code==403?Kind.FORBIDDEN:code==429?Kind.RATE_LIMIT:
                code==502||code==503||code==504?Kind.TEMPORARY:Kind.REJECTED;
        long delay=0;
        if(code==429&&retryAfter!=null){
            try{
                // A very long valid delay must stop recovery, not be shortened.
                String value=retryAfter.trim();
                if(value.matches("[0-9]+")){
                    long seconds;try{seconds=Long.parseLong(value);}catch(NumberFormatException huge){seconds=Long.MAX_VALUE;}
                    delay=seconds>Long.MAX_VALUE/1000L?Long.MAX_VALUE:seconds*1000L;
                }else{
                    long remaining=java.time.ZonedDateTime.parse(value,java.time.format.DateTimeFormatter.RFC_1123_DATE_TIME)
                        .toInstant().toEpochMilli()-System.currentTimeMillis();
                    delay=Math.max(0,remaining);
                }
            }catch(RuntimeException ignored){/* Invalid header: use bounded local backoff. */}
        }
        return new TransportFailure(kind,code,delay);
    }

    static TransportFailure classify(Exception e){
        if(e instanceof TransportFailure)return (TransportFailure)e;
        if(e instanceof SSLException||e instanceof java.security.cert.CertificateException)return new TransportFailure(Kind.TLS,0,0);
        if(e instanceof ProtocolException||e instanceof SecurityException)return new TransportFailure(Kind.PROTOCOL,0,0);
        if(e instanceof IOException)return new TransportFailure(Kind.NETWORK,0,0);
        return new TransportFailure(Kind.PROTOCOL,0,0);
    }
}
