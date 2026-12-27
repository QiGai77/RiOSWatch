package org.rios.companion;
import android.content.ComponentName;
import android.content.Context;
import android.media.MediaMetadata;
import android.media.session.MediaController;
import android.media.session.MediaSession;
import android.media.session.MediaSessionManager;
import android.media.session.PlaybackState;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;

/** Only the user-selected exact active media application, never launching a player implicitly. */
final class MediaLink {
    private final Context context;private final String pkg;private final boolean details;
    private MediaSession.Token token;private String id;
    MediaLink(Context c,String p,boolean d){context=c;pkg=p;details=d;}
    private MediaController exact(){
        if(pkg==null)return null;
        try{
            MediaSessionManager m=context.getSystemService(MediaSessionManager.class);
            List<MediaController> matches=new ArrayList<>();
            for(MediaController c:m.getActiveSessions(new ComponentName(context,NoticeListener.class)))if(pkg.equals(c.getPackageName()))matches.add(c);
            return matches.size()==1?matches.get(0):null;
        }catch(RuntimeException e){return null;}
    }
    synchronized JSONObject snapshot() throws Exception {
        MediaController c=exact();PlaybackState ps=c==null?null:c.getPlaybackState();
        if(c==null||ps==null){token=null;id=null;return PhoneSession.json("kind","media","package",pkg,"id",JSONObject.NULL,"state","unavailable","title","","artist","","duration_ms",0,"position_ms",JSONObject.NULL,"volume",0,"actions",new JSONArray());}
        if(!c.getSessionToken().equals(token)){token=c.getSessionToken();id=PhoneSession.randomId();}
        MediaMetadata meta=c.getMetadata();
        long duration=meta==null?0:Math.max(0,Math.min(0xffffffffL,meta.getLong(MediaMetadata.METADATA_KEY_DURATION)));
        long pos=ps.getPosition();Object position=pos>=0&&pos<=duration?pos:JSONObject.NULL;
        String state=ps.getState()==PlaybackState.STATE_PLAYING?"playing":ps.getState()==PlaybackState.STATE_PAUSED?"paused":"stopped";
        long acts=ps.getActions();JSONArray allowed=new JSONArray();
        if((acts&PlaybackState.ACTION_PLAY)!=0)allowed.put("media.play");
        if((acts&PlaybackState.ACTION_PAUSE)!=0)allowed.put("media.pause");
        if((acts&PlaybackState.ACTION_SKIP_TO_NEXT)!=0)allowed.put("media.next");
        if((acts&PlaybackState.ACTION_SKIP_TO_PREVIOUS)!=0)allowed.put("media.previous");
        if((acts&PlaybackState.ACTION_STOP)!=0)allowed.put("media.stop");
        MediaController.PlaybackInfo info=c.getPlaybackInfo();int volume=0;
        if(info!=null&&info.getMaxVolume()>0){volume=Math.max(0,Math.min(100,Math.round(info.getCurrentVolume()*100f/info.getMaxVolume())));
            if(info.getVolumeControl()==2)allowed.put("media.volume");}
        String title=details&&meta!=null?PhoneSession.clean(meta.getText(MediaMetadata.METADATA_KEY_TITLE),96):"";
        String artist=details&&meta!=null?PhoneSession.clean(meta.getText(MediaMetadata.METADATA_KEY_ARTIST),64):"";
        return PhoneSession.json("kind","media","package",pkg,"id",id,"state",state,"title",title,"artist",artist,"duration_ms",duration,"position_ms",position,"volume",volume,"actions",allowed);
    }
    synchronized String execute(JSONObject command){
        try{
            MediaController c=exact();if(c==null||token==null||!token.equals(c.getSessionToken())||!id.equals(command.getString("target_id"))||!pkg.equals(command.getString("app")))return "stale";
            PlaybackState ps=c.getPlaybackState();if(ps==null)return "stale";
            String a=command.getString("action");long x=ps.getActions();MediaController.TransportControls controls=c.getTransportControls();
            switch(a){
                case "media.play":if((x&PlaybackState.ACTION_PLAY)==0)return "unsupported";controls.play();break;
                case "media.pause":if((x&PlaybackState.ACTION_PAUSE)==0)return "unsupported";controls.pause();break;
                case "media.next":if((x&PlaybackState.ACTION_SKIP_TO_NEXT)==0)return "unsupported";controls.skipToNext();break;
                case "media.previous":if((x&PlaybackState.ACTION_SKIP_TO_PREVIOUS)==0)return "unsupported";controls.skipToPrevious();break;
                case "media.stop":if((x&PlaybackState.ACTION_STOP)==0)return "unsupported";controls.stop();break;
                case "media.volume":MediaController.PlaybackInfo inf=c.getPlaybackInfo();int value=command.getInt("value");
                    if(inf==null||inf.getVolumeControl()!=2||value<0||value>100)return "unsupported";c.setVolumeTo(Math.round(inf.getMaxVolume()*value/100f),0);break;
                default:return "unsupported";
            }
            return "dispatched"; // observed playback state arrives separately
        }catch(Exception e){return "failed";}
    }
    synchronized void clear(){token=null;id=null;}
}
