package org.rios.companion;

import android.Manifest;
import android.annotation.SuppressLint;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.os.*;
import org.json.*;
import java.security.SecureRandom;
import java.util.*;

/** One bonded local GATT link; independent of Gateway HTTPS. All link operations on a serial HandlerThread. */
@SuppressLint("MissingPermission")
final class BleCompanionClient implements AutoCloseable {
    static final UUID SERVICE=UUID.fromString("8db4d001-5868-4a56-a6f6-4f4452494f53");
    static final UUID RX=UUID.fromString("8db4d002-5868-4a56-a6f6-4f4452494f53");
    static final UUID TX=UUID.fromString("8db4d003-5868-4a56-a6f6-4f4452494f53");
    static final UUID CCCD=UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    static final Set<String> KNOWN=Set.of("status","clock","find","notice","reminder","experiment","card");
    private static final String PREF="rios_local_ble_binding";
    static final class Binding{
        final String address,id,name;
        Binding(String a,String i,String n){address=a;id=i;name=n;}
    }
    static final class State{
        final String phase,deviceId,name,detail;final Set<String> capabilities;final Integer battery;final long lastSyncUtc;
        State(String phase,String id,String name,String detail,Set<String> caps,Integer battery,long last){
            this.phase=phase;deviceId=id;this.name=name;this.detail=detail;capabilities=Set.copyOf(caps);this.battery=battery;lastSyncUtc=last;
        }
        boolean ready(){return "ready".equals(phase);}
        boolean supports(String cap){return ready()&&capabilities.contains(cap);}
    }
    interface Listener{void onState(State state);}
    interface Incoming{JSONObject onWatchEvent(String op,JSONObject data);}
    interface Reply{void onReply(boolean ok,JSONObject data,String error);}
    private static final class Pending{
        final String id,expected;final Reply reply;
        Pending(String id,String expected,Reply reply){this.id=id;this.expected=expected;this.reply=reply;}
    }
    private final Context app;private final HandlerThread thread=new HandlerThread("rios-ble-link");private final Handler worker,main;
    private final Listener listener;private final Incoming incoming;private final BluetoothAdapter adapter;
    private final ArrayDeque<byte[]> writes=new ArrayDeque<>();private final BleFrames.Receiver receiver=new BleFrames.Receiver();
    private BluetoothGatt gatt;private BluetoothGattCharacteristic rx,tx;
    private BluetoothDevice candidate;private boolean writeBusy,closed,explicitlyStopped=true,newBinding,connecting;
    private int mtu=23,retries=0;private long generation=0,seq=0,writeSerial=0,lastInboundSeq=-1;
    private Pending pending;private String deviceId="",deviceName="RiOS Watch";private Set<String> caps=Set.of();private Integer battery=null;private long lastSync=0;
    private volatile State state=new State("idle","","RiOS Watch","Not connected",Set.of(),null,0);
    private final BroadcastReceiver broadcasts=new BroadcastReceiver(){
        @Override public void onReceive(Context c,Intent i){
            String action=i.getAction();
            if(BluetoothAdapter.ACTION_STATE_CHANGED.equals(action)){worker.post(()->{if(!enabled())disconnectInternal("Bluetooth is off",false);});return;}
            if(BluetoothDevice.ACTION_BOND_STATE_CHANGED.equals(action)){
                BluetoothDevice d=i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE,BluetoothDevice.class);
                if(d!=null)worker.post(()->{
                    if(closed||candidate==null||!candidate.equals(d)||!connecting||gatt!=null)return;
                    if(!permitted()){disconnectInternal("Bluetooth permission revoked",false);return;}
                    if(d.getBondState()==BluetoothDevice.BOND_BONDED)openGatt(d);
                    else if(d.getBondState()==BluetoothDevice.BOND_NONE&&i.getIntExtra(BluetoothDevice.EXTRA_PREVIOUS_BOND_STATE,0)==BluetoothDevice.BOND_BONDING)disconnectInternal("Android pairing cancelled or rejected",false);
                });
            }
        }
    };
    BleCompanionClient(Context context,Listener listener,Incoming incoming){
        app=context.getApplicationContext();this.listener=listener;this.incoming=incoming;
        thread.start();worker=new Handler(thread.getLooper());main=new Handler(Looper.getMainLooper());
        BluetoothManager manager=app.getSystemService(BluetoothManager.class);adapter=manager==null?null:manager.getAdapter();
        IntentFilter filter=new IntentFilter();filter.addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED);filter.addAction(BluetoothAdapter.ACTION_STATE_CHANGED);
        app.registerReceiver(broadcasts,filter,Context.RECEIVER_EXPORTED);
    }
    static Binding binding(Context c){
        SharedPreferences p=c.getSharedPreferences(PREF,Context.MODE_PRIVATE);String a=p.getString("address",""),id=p.getString("id",""),name=p.getString("name","RiOS Watch");
        return BluetoothAdapter.checkBluetoothAddress(a)&&id.matches("[A-Za-z0-9._:-]{1,64}")?new Binding(a,id,name):null;
    }
    static long lastConfirmedSync(Context c){return c.getSharedPreferences(PREF,Context.MODE_PRIVATE).getLong("last_sync",0);}
    static boolean clearLocalBinding(Context c){return c.getSharedPreferences(PREF,Context.MODE_PRIVATE).edit().clear().commit();}
    State state(){return state;}
    private boolean permitted(){return app.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)==PackageManager.PERMISSION_GRANTED;}
    private boolean enabled(){try{return adapter!=null&&permitted()&&adapter.isEnabled();}catch(SecurityException e){return false;}}
    private void publish(String phase,String detail){
        if("ready".equals(phase)&&lastSync>0)app.getSharedPreferences(PREF,Context.MODE_PRIVATE).edit().putLong("last_sync",lastSync).apply();
        State next=new State(phase,deviceId,deviceName,detail,caps,battery,lastSync);state=next;
        main.post(()->{if(!closed)listener.onState(next);});
    }
    void connect(String address,boolean allowNew){worker.post(()->begin(address,allowNew));}
    private void begin(String address,boolean allowNew){
        if(closed||connecting||gatt!=null)return;
        if(!enabled()){publish("offline","Bluetooth disabled or permission missing");return;}
        if(!BluetoothAdapter.checkBluetoothAddress(address)){publish("offline","Invalid device address");return;}
        Binding previous=binding(app);
        if(previous!=null&&!previous.address.equals(address)){publish("offline","Unpair the current device first");return;}
        if(previous==null&&!allowNew){publish("offline","Use the Android device selector to pair");return;}
        explicitlyStopped=false;newBinding=previous==null;retries=0;
        openCandidate(address);
    }
    private void openCandidate(String address){
        if(closed||!enabled()||explicitlyStopped)return;
        generation++;long gen=generation;connecting=true;deviceId="";caps=Set.of();battery=null;lastSync=lastConfirmedSync(app);receiver.clear();mtu=23;seq=0;lastInboundSeq=-1;
        try{
            candidate=adapter.getRemoteDevice(address);
            String n=candidate.getName();deviceName=n!=null&&!n.isEmpty()?n:"RiOS Watch";
            if(candidate.getBondState()==BluetoothDevice.BOND_BONDED){openGatt(candidate);return;}
            // Only a new user-selected device can trigger the system authentication prompt.
            if(!newBinding){disconnectInternal("Android bond missing. Pair again explicitly.",false);return;}
            publish("bonding","Confirm the passkey displayed on your own watch in Android");
            if(candidate.getBondState()!=BluetoothDevice.BOND_BONDING&&!candidate.createBond()){disconnectInternal("Android could not start pairing",false);return;}
            worker.postDelayed(()->{if(generation==gen&&connecting&&gatt==null)disconnectInternal("Pairing timed out",false);},60000);
        }catch(SecurityException|IllegalArgumentException ex){disconnectInternal("Device unavailable or permission revoked",false);}
    }
    private void openGatt(BluetoothDevice d){
        if(closed||gatt!=null||explicitlyStopped||!enabled())return;
        try{if(d.getBondState()!=BluetoothDevice.BOND_BONDED){disconnectInternal("Bond required",false);return;}}catch(SecurityException e){disconnectInternal("Bluetooth permission revoked",false);return;}
        publish("connecting","Opening authenticated local GATT");
        long gen=generation;
        try{gatt=d.connectGatt(app,false,callbacks,BluetoothDevice.TRANSPORT_LE);}
        catch(SecurityException e){disconnectInternal("Bluetooth permission revoked",false);return;}
        if(gatt==null){disconnectInternal("GATT connection unavailable",true);return;}
        worker.postDelayed(()->{if(generation==gen&&gatt!=null&&!state.ready())disconnectInternal("Handshake timeout",true);},20000);
    }
    private final BluetoothGattCallback callbacks=new BluetoothGattCallback(){
        @Override public void onConnectionStateChange(BluetoothGatt source,int status,int newState){
            worker.post(()->{
                if(source!=gatt||closed)return;
                if(status!=BluetoothGatt.GATT_SUCCESS||newState==BluetoothProfile.STATE_DISCONNECTED){disconnectInternal("Device disconnected",true);return;}
                if(newState==BluetoothProfile.STATE_CONNECTED){
                    try{if(!permitted()||!enabled()||source.getDevice().getBondState()!=BluetoothDevice.BOND_BONDED){disconnectInternal("Authenticated bond required",false);return;}}catch(SecurityException e){disconnectInternal("Bluetooth permission revoked",false);return;}
                    publish("discovering","Discovering companion service");
                    try{if(!source.requestMtu(247))discover(source);}catch(SecurityException e){disconnectInternal("Bluetooth permission revoked",false);}
                }
            });
        }
        @Override public void onMtuChanged(BluetoothGatt source,int newMtu,int status){worker.post(()->{if(source!=gatt||closed)return;if(status==BluetoothGatt.GATT_SUCCESS)mtu=Math.max(23,Math.min(515,newMtu));discover(source);});}
        @Override public void onServicesDiscovered(BluetoothGatt source,int status){worker.post(()->{
            if(source!=gatt||closed)return;
            BluetoothGattService svc=status==BluetoothGatt.GATT_SUCCESS?source.getService(SERVICE):null;
            rx=svc==null?null:svc.getCharacteristic(RX);tx=svc==null?null:svc.getCharacteristic(TX);
            if(rx==null||tx==null||(rx.getProperties()&BluetoothGattCharacteristic.PROPERTY_WRITE)==0||(tx.getProperties()&BluetoothGattCharacteristic.PROPERTY_NOTIFY)==0){disconnectInternal("RiOS companion service unavailable",false);return;}
            BluetoothGattDescriptor desc=tx.getDescriptor(CCCD);
            try{
                if(desc==null||!source.setCharacteristicNotification(tx,true)||
                    source.writeDescriptor(desc,BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)!=BluetoothStatusCodes.SUCCESS){disconnectInternal("Could not subscribe to companion events",false);return;}
                publish("subscribing","Waiting for encrypted notification subscription");
            }catch(SecurityException e){disconnectInternal("Bluetooth permission revoked",false);}
        });}
        @Override public void onDescriptorWrite(BluetoothGatt source,BluetoothGattDescriptor desc,int status){worker.post(()->{
            if(source!=gatt||closed||!CCCD.equals(desc.getUuid()))return;
            if(status!=BluetoothGatt.GATT_SUCCESS){disconnectInternal("Notification subscription rejected",false);return;}
            publish("handshake","Checking actual companion capabilities");
            issue("hello",new JSONObject(),"hello_ack",(ok,data,error)->{
                if(!ok||!acceptHello(data)){disconnectInternal("Device handshake or identity verification failed",false);return;}
                issue("status.get",new JSONObject(),"status",(valid,statusData,why)->{
                    if(!valid||!acceptStatus(statusData)){disconnectInternal("Device state was not confirmed",false);return;}
                    if(newBinding){
                        if(!app.getSharedPreferences(PREF,Context.MODE_PRIVATE).edit().putString("address",candidate.getAddress()).putString("id",deviceId).putString("name",deviceName).commit()){
                            disconnectInternal("Could not save trusted device",false);return;
                        }
                        newBinding=false;
                    }
                    connecting=false;retries=0;lastSync=System.currentTimeMillis()/1000;publish("ready","Authenticated device and state verified");
                });
            });
        });}
        @Override public void onCharacteristicWrite(BluetoothGatt source,BluetoothGattCharacteristic characteristic,int status){worker.post(()->{
            if(source!=gatt||closed||!RX.equals(characteristic.getUuid())||!writeBusy)return;
            writeBusy=false;
            if(status!=BluetoothGatt.GATT_SUCCESS){disconnectInternal("GATT write not confirmed",true);return;}writeNext();
        });}
        @Override public void onCharacteristicChanged(BluetoothGatt source,BluetoothGattCharacteristic characteristic,byte[] value){
            byte[] copy=value.clone();worker.post(()->{if(source==gatt&&!closed&&TX.equals(characteristic.getUuid()))receive(copy);});
        }
    };
    private void discover(BluetoothGatt source){
        if(source!=gatt||closed)return;
        try{if(!source.discoverServices())disconnectInternal("Service discovery failed",true);}
        catch(SecurityException e){disconnectInternal("Bluetooth permission revoked",false);}
    }
    private boolean acceptHello(JSONObject data){
        try{
            String id=data.getString("device_id"),name=data.getString("name");
            if(!id.matches("[A-Za-z0-9._:-]{1,64}")||name.isEmpty()||name.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>64)return false;
            Binding prior=binding(app);if(prior!=null&&!prior.id.equals(id))return false;
            JSONArray a=data.getJSONArray("caps");if(a.length()>16)return false;
            Set<String> accepted=new HashSet<>();for(int i=0;i<a.length();i++){String cap=a.getString(i);if(KNOWN.contains(cap))accepted.add(cap);}
            if(!accepted.contains("status"))return false;
            deviceId=id;deviceName=name;caps=Set.copyOf(accepted);return acceptStatus(data);
        }catch(JSONException|RuntimeException e){return false;}
    }
    private boolean acceptStatus(JSONObject data){
        try{
            if(!data.has("device_id")||!deviceId.equals(data.getString("device_id")))return false;
            if(data.has("caps")){JSONArray all=data.getJSONArray("caps");if(all.length()>16)return false;Set<String> live=new HashSet<>();for(int i=0;i<all.length();i++){String cap=all.getString(i);if(KNOWN.contains(cap))live.add(cap);}if(!live.contains("status"))return false;caps=Set.copyOf(live);}
            if(data.has("battery")){Object value=data.get("battery");if(!(value instanceof Integer||value instanceof Long))return false;int n=data.getInt("battery");if(n<0||n>100)return false;battery=n;}
            else battery=null;
            return true;
        }catch(JSONException e){return false;}
    }
    private static String randomId(){byte[] b=new byte[16];new SecureRandom().nextBytes(b);return PhoneTransport.hex(b);}
    void request(String op,JSONObject data,Reply reply){worker.post(()->{
        String cap=op.startsWith("clock.")?"clock":op.startsWith("find.")?"find":op.startsWith("notice.")?"notice":op.startsWith("experiment.")?"experiment":op.startsWith("card.")?"card":op.startsWith("reminder.")?"reminder":op.equals("status.get")?"status":"";
        if(!state.ready()||!caps.contains(cap)){main.post(()->reply.onReply(false,new JSONObject(),"not_ready"));return;}
        if(!permitted()||!enabled()){disconnectInternal("Bluetooth permission revoked",false);main.post(()->reply.onReply(false,new JSONObject(),"not_ready"));return;}
        if(pending!=null){main.post(()->reply.onReply(false,new JSONObject(),"busy"));return;}
        issue(op,data,op.equals("status.get")?"status":"ack",(ok,result,error)->{
            if(ok&&op.equals("status.get")&&!acceptStatus(result)){disconnectInternal("Invalid device status",false);main.post(()->reply.onReply(false,new JSONObject(),"bad_status"));return;}
            if(ok){lastSync=System.currentTimeMillis()/1000;publish("ready","Local link active");}
            main.post(()->reply.onReply(ok,result,error));
        });
    });}
    private void issue(String op,JSONObject data,String expected,Reply reply){
        if(pending!=null||gatt==null||!enabled()){reply.onReply(false,new JSONObject(),"busy");return;}
        String id=randomId();Pending now=new Pending(id,expected,reply);pending=now;
        if(!enqueue(PhoneSession.json("v",1,"id",id,"op",op,"seq",seq++,"data",data))){pending=null;reply.onReply(false,new JSONObject(),"send_failed");return;}
        worker.postDelayed(()->{if(pending==now){pending=null;now.reply.onReply(false,new JSONObject(),"unconfirmed");if(gatt!=null)disconnectInternal("Receipt not confirmed; query before retry",true);}},10000);
    }
    private boolean enqueue(JSONObject message){
        try{
            List<byte[]> frames=BleFrames.encode(message.toString(),mtu);
            if(writes.size()+frames.size()>256)return false;
            writes.addAll(frames);writeNext();return true;
        }catch(RuntimeException e){return false;}
    }
    private void writeNext(){
        if(writeBusy||gatt==null||rx==null||writes.isEmpty()||closed)return;
        if(!enabled()){disconnectInternal("Bluetooth permission revoked",false);return;}
        byte[] f=writes.remove();writeBusy=true;long gen=generation,serial=++writeSerial;
        try{
            if(gatt.writeCharacteristic(rx,f,BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)!=BluetoothStatusCodes.SUCCESS){
                writeBusy=false;disconnectInternal("GATT write rejected",true);return;
            }
        }catch(SecurityException e){writeBusy=false;disconnectInternal("Bluetooth permission revoked",false);return;}
        // Callback may be delayed; the request deadline handles a lost acknowledgement.
        worker.postDelayed(()->{if(generation==gen&&writeBusy&&writeSerial==serial)disconnectInternal("Unconfirmed GATT write",true);},6000);
    }
    private void receive(byte[] frame){
        try{if(!enabled()||gatt==null||gatt.getDevice().getBondState()!=BluetoothDevice.BOND_BONDED){disconnectInternal("Authenticated link lost",false);return;}}catch(SecurityException e){disconnectInternal("Permission revoked",false);return;}
        String text=receiver.accept(frame,SystemClock.elapsedRealtime());if(text==null)return;
        try{
            JSONObject msg=new JSONObject(text);
            long incomingSeq=msg.getLong("seq");if(msg.getInt("v")!=1||incomingSeq<0||incomingSeq<=lastInboundSeq)return;
            String id=msg.getString("id"),op=msg.getString("op");if(!id.matches("[0-9a-f]{32}"))return;
            JSONObject data=msg.getJSONObject("data");lastInboundSeq=incomingSeq;Pending p=pending;
            if(p!=null&&p.id.equals(id)&&p.expected.equals(op)){
                pending=null;
                boolean ok=!op.equals("ack")||data.opt("ok")==Boolean.TRUE;
                p.reply.onReply(ok,data,ok?"":data.optString("error","rejected"));return;
            }
            if(!state.ready())return;
            JSONObject reply=PhoneSession.json("ok",false,"error","unsupported");
            if((op.equals("experiment.create")&&caps.contains("experiment"))||(op.equals("phone.find")&&caps.contains("find")))reply=incoming.onWatchEvent(op,data);
            if(reply==null)reply=PhoneSession.json("ok",false,"error","unavailable");
            enqueue(PhoneSession.json("v",1,"id",id,"op","ack","seq",seq++,"data",reply));
        }catch(JSONException|RuntimeException e){/* Fail closed on malformed data. */}
    }
    void disconnect(){worker.post(()->disconnectInternal("Disconnected by user",false));}
    private void disconnectInternal(String reason,boolean mayRetry){
        String address=null;try{if(candidate!=null&&permitted())address=candidate.getAddress();}catch(SecurityException ignored){}
        BluetoothGatt old=gatt;gatt=null;rx=null;tx=null;connecting=false;generation++;receiver.clear();writes.clear();writeBusy=false;
        Pending request=pending;pending=null;if(old!=null){try{old.disconnect();old.close();}catch(RuntimeException ignored){}}
        caps=Set.of();battery=null;publish("offline",reason);
        long disconnectedGeneration=generation;
        if(request!=null)request.reply.onReply(false,new JSONObject(),"unconfirmed");
        if(generation!=disconnectedGeneration)return;
        Binding prior=binding(app);
        if(mayRetry&&!explicitlyStopped&&!newBinding&&prior!=null&&prior.address.equals(address)&&enabled()&&retries<3){
            int wait=1000<<retries++;long gen=generation;
            worker.postDelayed(()->{if(!closed&&!explicitlyStopped&&gen==generation)openCandidate(prior.address);},wait);
        }else explicitlyStopped=true;
    }
    @Override public void close(){
        worker.post(()->{
            if(closed)return;closed=true;explicitlyStopped=true;disconnectInternal("Closed",false);
            try{app.unregisterReceiver(broadcasts);}catch(RuntimeException ignored){}
            thread.quitSafely();
        });
    }
}
