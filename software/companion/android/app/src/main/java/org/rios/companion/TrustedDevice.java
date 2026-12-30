package org.rios.companion;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.spec.ECGenParameterSpec;
import java.util.TreeSet;

/** Explicitly remembered public binding metadata; the P-256 private key never leaves Android Keystore. */
final class TrustedDevice {
    private static final String PREF="rios_trusted_phone", ALIAS="rios_phone_binding_v1";
    final String endpoint,pin,gatewayId,id;
    final JSONObject scope;
    private TrustedDevice(String ep,String pin,String gw,String id,JSONObject scope) {
        if(!gw.matches("[a-f0-9]{32}")||!id.matches("[a-f0-9]{64}"))throw new SecurityException("Binding identity");
        endpoint=ep;this.pin=pin;gatewayId=gw;this.id=id;this.scope=scope;
    }
    private static SharedPreferences prefs(Context c){return c.getSharedPreferences(PREF,Context.MODE_PRIVATE);}
    private static KeyStore keys()throws Exception{KeyStore k=KeyStore.getInstance("AndroidKeyStore");k.load(null);return k;}
    private static String hash(byte[] b)throws Exception{return PhoneTransport.hex(MessageDigest.getInstance("SHA-256").digest(b));}
    static String rememberedId(Context c){String id=prefs(c).getString("id","");return id.matches("[a-f0-9]{64}")?id:"";}
    static TrustedDevice load(Context c){
        try{
            SharedPreferences p=prefs(c);
            if(!p.contains("id"))return null;
            TrustedDevice d=new TrustedDevice(p.getString("endpoint",""),p.getString("pin",""),p.getString("gateway",""),p.getString("id",""),new JSONObject(p.getString("scope","")));
            if(!keys().containsAlias(ALIAS)||!d.id.equals(hash(keys().getCertificate(ALIAS).getPublicKey().getEncoded())))return null;
            return d;
        }catch(Exception e){return null;}
    }
    static String canonical(JSONObject s)throws Exception{
        TreeSet<String> pkgs=new TreeSet<>();JSONArray a=s.getJSONArray("packages");
        for(int i=0;i<a.length();i++){String p=a.getString(i);if(!p.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+"))throw new SecurityException("Scope");pkgs.add(p);}
        String media=s.isNull("media_package")?null:s.getString("media_package");
        if(media!=null&&!media.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+"))throw new SecurityException("Scope");
        // Keys ordered identically to Python's canonical ASCII JSON.
        return PhoneSession.json("call_control",s.getBoolean("call_control"),"call_state",s.getBoolean("call_state"),
            "media_details",s.getBoolean("media_details"),"media_package",media,"packages",new JSONArray(pkgs),
            "renewable",s.optBoolean("renewable",false),"watch_relay",s.optBoolean("watch_relay",false)).toString();
    }
    static synchronized TrustedDevice enroll(Context c,PhoneTransport t,String endpoint,String pin,String gatewayId,JSONObject requested)throws Exception{
        if(load(c)!=null)throw new SecurityException("Existing binding must be removed");
        KeyStore store=keys();if(store.containsAlias(ALIAS))store.deleteEntry(ALIAS);
        KeyPairGenerator gen=KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC,"AndroidKeyStore");
        gen.initialize(new KeyGenParameterSpec.Builder(ALIAS,KeyProperties.PURPOSE_SIGN)
            .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1")).setDigests(KeyProperties.DIGEST_SHA256).build());
        KeyPair kp=gen.generateKeyPair();byte[] raw=kp.getPublic().getEncoded();String id=hash(raw);
        try{
            JSONObject reply=t.request("/v1/phone/devices/enroll",PhoneSession.json("name","RiOS Android","public_key",Base64.encodeToString(raw,Base64.NO_WRAP)));
            if(!id.equals(reply.getString("device_id"))||!gatewayId.equals(reply.getString("gateway_id"))||
                !"pending".equals(reply.getString("state"))||!canonical(requested).equals(canonical(reply.getJSONObject("scope"))))throw new SecurityException("Binding response mismatch");
            TrustedDevice d=new TrustedDevice(endpoint,pin,gatewayId,id,reply.getJSONObject("scope"));
            if(!prefs(c).edit().putString("endpoint",endpoint).putString("pin",pin).putString("gateway",gatewayId)
                .putString("id",id).putString("scope",canonical(d.scope)).commit())throw new SecurityException("Binding storage unavailable");
            return d;
        }catch(Exception e){clear(c);throw e;}
    }
    JSONObject prove(PhoneTransport t,JSONObject requested,String purpose)throws Exception{
        JSONObject r=t.request("/v1/phone/devices/challenge",PhoneSession.json("purpose",purpose,"scope",requested));
        String cid=r.getString("challenge_id"),nonce=r.getString("nonce");
        if(!gatewayId.equals(r.getString("gateway_id"))||!id.equals(r.getString("device_id"))||!purpose.equals(r.getString("purpose"))||
            !cid.matches("[a-f0-9]{32}")||!nonce.matches("[a-f0-9]{64}")||r.getInt("expires_in")<1||r.getInt("expires_in")>60||
            !canonical(requested).equals(canonical(r.getJSONObject("scope"))))throw new SecurityException("Challenge mismatch");
        String msg=String.join("\n","RIO-PHONE-DEVICE-1",gatewayId,id,purpose,cid,nonce,hash(canonical(requested).getBytes(StandardCharsets.UTF_8)),hash(canonical(r.getJSONObject("scope")).getBytes(StandardCharsets.UTF_8)));
        PrivateKey key=(PrivateKey)keys().getKey(ALIAS,null);
        if(key==null)throw new SecurityException("Binding key missing");
        Signature signer=Signature.getInstance("SHA256withECDSA");signer.initSign(key);signer.update(msg.getBytes(StandardCharsets.UTF_8));
        JSONObject proof=PhoneSession.json("challenge_id",cid,"signature",Base64.encodeToString(signer.sign(),Base64.NO_WRAP));
        JSONObject result=purpose.equals("resume")?t.resume(proof):t.request("/v1/phone/devices/remove",proof);
        if(purpose.equals("resume")&&(!gatewayId.equals(result.getString("gateway_id"))||!canonical(requested).equals(canonical(result.getJSONObject("scope"))))){
            t.close();throw new SecurityException("Resumed scope mismatch");
        }
        return result;
    }
    boolean remove(Context c){
        synchronized(TrustedDevice.class){
        if(!id.equals(rememberedId(c)))return false;
        boolean confirmed=false;
        try{
            PhoneTransport t=new PhoneTransport(endpoint,pin,id);
            prove(t,scope,"remove");confirmed=true;
        }catch(Exception ignored){}
        return clear(c)&&confirmed;
        }
    }
    static synchronized boolean clear(Context c){
        boolean ok=true;
        try{KeyStore k=keys();if(k.containsAlias(ALIAS))k.deleteEntry(ALIAS);}catch(Exception e){ok=false;}
        return prefs(c).edit().clear().commit()&&ok;
    }
}
