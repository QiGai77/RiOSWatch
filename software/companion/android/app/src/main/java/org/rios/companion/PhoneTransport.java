package org.rios.companion;

import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.Proxy;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.security.cert.CertificateException;
import java.security.cert.X509Certificate;
import java.util.Locale;
import javax.net.ssl.*;

/** Explicit trusted private IPv4 HTTPS, platform certificate verification AND owner supplied leaf pin. */
final class PhoneTransport {
    private final URI endpoint;
    private final SSLSocketFactory sockets;
    private String token,session;
    PhoneTransport(String address,String pin,String setupToken) throws Exception {
        endpoint=URI.create(address.trim());
        String host=endpoint.getHost();
        if(!"https".equals(endpoint.getScheme()) || host==null || endpoint.getPort()<1 ||
            endpoint.getUserInfo()!=null || endpoint.getRawQuery()!=null || endpoint.getRawFragment()!=null ||
            !(endpoint.getPath().isEmpty() || "/".equals(endpoint.getPath())) || !privateAddress(host))throw new IllegalArgumentException("Private IPv4 HTTPS only");
        if(!pin.matches("(?i)[0-9a-f]{64}") || !setupToken.matches("[A-Za-z0-9_-]{32,128}"))throw new IllegalArgumentException("Invalid setup token or certificate fingerprint");
        final String expected=pin.toLowerCase(Locale.ROOT);
        TrustManagerFactory factory=TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
        factory.init((KeyStore)null);X509TrustManager found=null;
        for(TrustManager m:factory.getTrustManagers())if(m instanceof X509TrustManager){found=(X509TrustManager)m;break;}
        if(found==null)throw new CertificateException("Platform trust unavailable");
        final X509TrustManager platform=found;
        X509TrustManager pinned=new X509TrustManager(){
            public X509Certificate[] getAcceptedIssuers(){return platform.getAcceptedIssuers();}
            public void checkClientTrusted(X509Certificate[] c,String t)throws CertificateException{platform.checkClientTrusted(c,t);}
            public void checkServerTrusted(X509Certificate[] c,String t)throws CertificateException{
                platform.checkServerTrusted(c,t);
                if(c==null||c.length==0)throw new CertificateException("No peer cert");
                try{
                    String actual=hex(MessageDigest.getInstance("SHA-256").digest(c[0].getEncoded()));
                    if(!MessageDigest.isEqual(actual.getBytes(StandardCharsets.US_ASCII),expected.getBytes(StandardCharsets.US_ASCII)))throw new CertificateException("Owner leaf fingerprint mismatch");
                }catch(CertificateException e){throw e;}catch(Exception e){throw new CertificateException("Pin unavailable");}
            }
        };
        SSLContext ctx=SSLContext.getInstance("TLS");ctx.init(null,new TrustManager[]{pinned},null);sockets=ctx.getSocketFactory();
        token=setupToken;
    }
    static boolean privateAddress(String h){
        return WatchRelayPolicy.isPrivateOrTailscaleAddress(h);
    }
    static String hex(byte[] b){StringBuilder s=new StringBuilder();for(byte v:b)s.append(String.format(Locale.ROOT,"%02x",v&255));return s.toString();}
    JSONObject pair(JSONObject config)throws Exception{
        return acceptSession(request("/v1/phone/pair",config));
    }
    JSONObject resume(JSONObject proof)throws Exception{return acceptSession(request("/v1/phone/devices/resume",proof));}
    private JSONObject acceptSession(JSONObject r)throws Exception{String t=r.getString("token"),s=r.getString("session");
        if(!t.matches("[A-Za-z0-9_-]{43}")||!s.matches("[a-f0-9]{32}"))throw new SecurityException("Invalid pairing response");
        token=t;session=s;return r;
    }
    JSONObject requestRelay(String path,JSONObject body,String watchToken)throws Exception{
        if(token==null||session==null||!WatchRelayPolicy.isAllowedRelayPath(path)||!WatchRelayPolicy.isValidWatchToken(watchToken))throw new SecurityException("Relay scope blocked");
        return send(path,body,watchToken,null);
    }
    JSONObject request(String path,JSONObject body)throws Exception{
        if(token==null||!path.matches("/v1/phone/(pair|event|commands|claim|result|renew|close|devices/(enroll|challenge|resume|remove))"))throw new SecurityException("Scope blocked");
        return send(path,body,null,null);
    }
    JSONObject commandStatus(String id,String digest)throws Exception{
        if(token==null||session==null||!id.matches("[0-9a-f]{24}")||!digest.matches("[0-9a-f]{64}"))throw new SecurityException("Command status scope");
        return send("/v1/phone/commands/"+id+"/status",null,null,digest);
    }
    private JSONObject send(String path,JSONObject body,String watchToken,String commandDigest)throws Exception{
        HttpsURLConnection c=(HttpsURLConnection)endpoint.resolve(path).toURL().openConnection(Proxy.NO_PROXY);
        c.setSSLSocketFactory(sockets); // retain platform default hostname verifier
        c.setInstanceFollowRedirects(false);c.setConnectTimeout(5000);c.setReadTimeout(5000);
        c.setUseCaches(false);c.setRequestProperty("Authorization","Bearer "+token);if(session!=null)c.setRequestProperty("X-RIO-Phone-Session",session);
        if(watchToken!=null)c.setRequestProperty("X-RIO-Watch-Auth","Bearer "+watchToken);
        if(commandDigest!=null)c.setRequestProperty("X-RIO-Command-Digest",commandDigest);
        try{
            if(body!=null){byte[] bytes=body.toString().getBytes(StandardCharsets.UTF_8);if(!WatchRelayPolicy.isValidPayloadSize(bytes.length))throw new IllegalArgumentException("Request size");
                c.setRequestMethod("POST");c.setDoOutput(true);c.setRequestProperty("Content-Type","application/json");c.setFixedLengthStreamingMode(bytes.length);
                try(java.io.OutputStream o=c.getOutputStream()){o.write(bytes);}}
            int code=c.getResponseCode();
            if(code!=200&&code!=202)throw TransportFailure.http(code,c.getHeaderField("Retry-After"));
            ByteArrayOutputStream out=new ByteArrayOutputStream();
            try(InputStream in=c.getInputStream()){byte[] b=new byte[4096];for(int n;(n=in.read(b))!=-1;){if(out.size()+n>32768)throw new TransportFailure(TransportFailure.Kind.PROTOCOL,0,0);out.write(b,0,n);}}
            JSONObject r=new JSONObject(out.toString("UTF-8"));if(!r.getBoolean("ok"))throw new TransportFailure(TransportFailure.Kind.PROTOCOL,0,0);return r;
        }catch(Exception e){throw TransportFailure.classify(e);}finally{c.disconnect();}
    }
    void close(){try{if(session!=null)request("/v1/phone/close",new JSONObject());}catch(Exception ignored){}finally{token=null;session=null;}}
}
