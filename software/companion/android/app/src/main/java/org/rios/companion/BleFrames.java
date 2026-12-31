package org.rios.companion;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.*;
import java.util.ArrayList;
import java.util.List;

/** Bounded, one-message-at-a-time GATT framing. Pure Java so the exact codec is host-tested. */
final class BleFrames {
    static final int VERSION=1, START=1, END=2, MAX=2048, HEADER=4;
    static final long TIMEOUT_MS=5000;
    private BleFrames(){}
    static List<byte[]> encode(String json,int mtu){
        byte[] body=json.getBytes(StandardCharsets.UTF_8);
        if(body.length<1||body.length>MAX)throw new IllegalArgumentException("BLE message size");
        int chunk=Math.min(508,mtu-3-HEADER);
        if(chunk<16)chunk=16;
        List<byte[]> frames=new ArrayList<>();
        for(int pos=0,seq=0;pos<body.length;seq++){
            int n=Math.min(chunk,body.length-pos);
            byte[] f=new byte[HEADER+n];f[0]=VERSION;
            f[1]=(byte)((pos==0?START:0)|(pos+n==body.length?END:0));
            f[2]=(byte)(seq>>8);f[3]=(byte)seq;System.arraycopy(body,pos,f,HEADER,n);frames.add(f);pos+=n;
        }
        return frames;
    }
    static final class Receiver{
        private ByteArrayOutputStream buffer;
        private int next;
        private long began;
        void clear(){buffer=null;next=0;began=0;}
        String accept(byte[] frame,long now){
            if(buffer!=null&&now-began>TIMEOUT_MS)clear();
            if(frame==null||frame.length<=HEADER||frame.length>512||frame[0]!=VERSION){clear();return null;}
            int flags=frame[1]&255,idx=((frame[2]&255)<<8)|(frame[3]&255);
            if((flags&~(START|END))!=0){clear();return null;}
            if((flags&START)!=0){
                if(idx!=0){clear();return null;}
                buffer=new ByteArrayOutputStream();next=0;began=now;
            }
            if(buffer==null||idx!=next||buffer.size()+frame.length-HEADER>MAX){clear();return null;}
            buffer.write(frame,HEADER,frame.length-HEADER);next++;
            if((flags&END)==0)return null;
            byte[] complete=buffer.toByteArray();clear();
            try{return StandardCharsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT).decode(ByteBuffer.wrap(complete)).toString();}
            catch(CharacterCodingException e){return null;}
        }
    }
}
