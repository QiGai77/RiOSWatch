package org.rios.companion;

public final class PhoneLeaseTest {
    private static void check(boolean value){if(!value)throw new AssertionError();}
    public static void main(String[] args){
        PhoneLease shortLease=new PhoneLease(0,900,false,900);
        check(shortLease.active(899999));check(!shortLease.shouldRenew(880000));check(!shortLease.active(900000));
        try{shortLease.renew(850000,900,21600);throw new AssertionError();}catch(SecurityException expected){}
        PhoneLease extended=new PhoneLease(0,900,true,28800);
        check(!extended.shouldRenew(779999));check(extended.shouldRenew(780000));
        extended.renew(780000,900,28020);
        check(extended.active(1679999));check(!extended.active(1680000));
        PhoneLease finite=new PhoneLease(0,900,true,28800);
        long tick=780000;
        while(finite.shouldRenew(tick)){finite.renew(tick,900,28800);tick+=780000;}
        check(!finite.active(PhoneLease.MAX_VISIBLE_MS));check(!finite.shouldRenew(PhoneLease.MAX_VISIBLE_MS));
        PhoneLease revoked=new PhoneLease(0,1,true,100);
        try{revoked.renew(1000,900,100);throw new AssertionError();}catch(SecurityException expected){}
        System.out.println("PASS opt-in, expiry, renewal, immutable absolute cap");
    }
}
