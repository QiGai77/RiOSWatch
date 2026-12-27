package org.rios.companion;
import android.Manifest;
import android.companion.CompanionDeviceManager;
import android.companion.AssociationRequest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.telecom.Call;
import android.telecom.InCallService;
import android.telecom.VideoProfile;
import android.telephony.TelephonyManager;
import java.util.List;

/** Actual Android Telecom integration, only when OS grants wearable association permission.
 * No role replacement, no dialing, call log, contacts, auto-answer, recording or audio routing.
 */
public final class WearCallService extends InCallService {
    static volatile WearCallService current;
    @Override public void onCallAdded(Call c){super.onCallAdded(c);current=this;}
    @Override public void onCallRemoved(Call c){super.onCallRemoved(c);}
    @Override public void onDestroy(){if(current==this)current=null;super.onDestroy();}
    static boolean permitted(Context c){
        try{
            CompanionDeviceManager d=c.getSystemService(CompanionDeviceManager.class);
            return d!=null&&d.getMyAssociations().stream().anyMatch(a->AssociationRequest.DEVICE_PROFILE_WATCH.equals(a.getDeviceProfile()))&&c.checkSelfPermission("android.permission.MANAGE_ONGOING_CALLS")==PackageManager.PERMISSION_GRANTED;
        }catch(RuntimeException e){return false;}
    }
    static Call exact(Context ctx){
        WearCallService s=current;
        if(s==null||!permitted(ctx))return null;
        try{
            List<Call> calls=s.getCalls();if(calls.size()!=1)return null;
            Call c=calls.get(0);Call.Details d=c.getDetails();
            if(d==null||d.hasProperty(Call.Details.PROPERTY_NETWORK_IDENTIFIED_EMERGENCY_CALL)||
                d.hasProperty(Call.Details.PROPERTY_EMERGENCY_CALLBACK_MODE)||
                d.hasProperty(Call.Details.PROPERTY_CONFERENCE)||d.hasProperty(Call.Details.PROPERTY_ENTERPRISE_CALL)||
                d.hasProperty(Call.Details.PROPERTY_SELF_MANAGED)||d.hasProperty(Call.Details.PROPERTY_IS_EXTERNAL_CALL))return null;
            Uri uri=d.getHandle(); // local-only emergency check; never transmit or log it.
            if(uri==null||!"tel".equals(uri.getScheme()))return null;
            String number=uri.getSchemeSpecificPart();TelephonyManager t=ctx.getSystemService(TelephonyManager.class);
            if(t==null||number==null||!number.matches("[+0-9]+")||t.isEmergencyNumber(number))return null;
            return c;
        }catch(RuntimeException e){return null;}
    }
    static String state(Call c){
        if(c==null||c.getDetails()==null)return "unavailable";
        switch(c.getDetails().getState()){
            case Call.STATE_RINGING:return "ringing";
            case Call.STATE_ACTIVE:return "active";
            case Call.STATE_HOLDING:return "held";
            case Call.STATE_DIALING:return "dialing";
            default:return "unavailable";
        }
    }
    static String execute(Context ctx,Call expected,String action){
        Call c=exact(ctx);if(c==null||c!=expected)return "stale";
        String state=state(c);
        try{
            if("call.answer".equals(action)&&"ringing".equals(state))c.answer(VideoProfile.STATE_AUDIO_ONLY);
            else if("call.hangup".equals(action)&&("active".equals(state)||"held".equals(state)||"dialing".equals(state)))c.disconnect();
            else return "stale";
            return "dispatched"; // next Telecom state verifies actual result; not a success assertion.
        }catch(RuntimeException e){return "failed";}
    }
}
