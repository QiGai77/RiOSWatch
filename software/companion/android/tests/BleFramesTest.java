package org.rios.companion;
import java.util.*;
public final class BleFramesTest{
    static void check(boolean b){if(!b)throw new AssertionError();}
    public static void main(String[] args){
        for(int mtu:new int[]{23,185,247,515}){
            String data="{\"text\":\""+ "电力电子🚀".repeat(75)+"\"}";
            List<byte[]> frames=BleFrames.encode(data,mtu);
            BleFrames.Receiver r=new BleFrames.Receiver();String result=null;
            long time=1;for(byte[] f:frames){check(f.length<=Math.max(20,mtu-3));result=r.accept(f,time++);}
            check(data.equals(result));
            check(r.accept(new byte[]{1,2,0,9,65},500)==null);
        }
        BleFrames.Receiver r=new BleFrames.Receiver();
        List<byte[]> f=BleFrames.encode("a".repeat(30),23);
        check(r.accept(f.get(0),0)==null);check(r.accept(f.get(1),5001)==null);
        check(r.accept(new byte[]{1,3,0,0,(byte)0xff},5010)==null);
        check("yes".equals(r.accept(new byte[]{1,3,0,0,121,101,115},5020)));
        try{BleFrames.encode("x".repeat(2049),23);throw new AssertionError();}catch(IllegalArgumentException expected){}
        System.out.println("PASS BLE framing, fragmentation, malformed UTF-8, timeout and size cap");
    }
}
