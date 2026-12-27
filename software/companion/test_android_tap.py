"""All Android tests use an injected runner. No ADB/device calls."""
import subprocess,sys,threading,unittest
from pathlib import Path
from adapters import AdbAppTap,AdbStatus,Adapters,ActionError,Cancelled
from service import Companion,ApiError,token

PACKAGE="com.example.fixture"
SERIAL="USB_TEST_001"
class FakeRunner:
    def __init__(self):
        self.calls=[];self.round=0;self.change_at=0;self.change_token_at=0;self.bad={};self.cancel_at_tap=False
    def __call__(self,argv,event):
        assert argv[1:3]==["-s",SERIAL]
        args=tuple(argv[3:]);self.calls.append(args)
        if args==("get-state",):self.round+=1
        component=("com.other.app/.Other" if self.change_at and self.round>=self.change_at else PACKAGE+"/.Main")
        tok=("bcdef" if self.change_token_at and self.round>=self.change_token_at else "abcde")
        outputs={
          ("get-state",):b"device\n",
          ("get-serialno",):SERIAL.encode()+b"\n",
          ("get-devpath",):b"usb:1-1\n",
          ("shell","cmd","package","list","packages","-U",PACKAGE):b"package:com.example.fixture uid:10123\n",
          ("shell","dumpsys","power"):b"  mWakefulness=Awake\n",
          ("shell","dumpsys","window","policy"):b"    mKeyguardShowing=false\n",
          ("shell","wm","size"):b"Physical size: 1080x2400\n",
          ("shell","dumpsys","input"):b"    SurfaceOrientation: 0\n",
          ("shell","dumpsys","activity","activities"):f"  mResumedActivity: ActivityRecord{{{tok} u0 {component} t42}}\n".encode(),
          ("shell","dumpsys","window","windows"):f"  mCurrentFocus=Window{{abc123 u0 {component}}}\n".encode(),
          ("shell","input","-d","0","tap","20","100"):b"",
        }
        if args not in outputs:raise AssertionError(f"unexpected ADB argv {args}")
        if args[:5]==("shell","input","-d","0","tap") and self.cancel_at_tap:event.set()
        return subprocess.CompletedProcess(argv,0,stdout=self.bad.get(args,outputs[args]))
    @property
    def taps(self):return sum(a[:5]==("shell","input","-d","0","tap") for a in self.calls)

class AndroidTest(unittest.TestCase):
    def setUp(self):
        self.fake=FakeRunner();self.adb=AdbAppTap(Path(sys.executable).resolve(),SERIAL,PACKAGE,1080,2400,runner=self.fake)
        self.adapters=Adapters(adb=self.adb)
    def test_capability_and_coords(self):
        self.assertNotIn("android.app_tap",Adapters(adb=AdbStatus(Path(sys.executable).resolve(),SERIAL)).capabilities())
        self.assertEqual(self.adapters.validate("android.app_tap",{"x":20,"y":100}),{"x":20,"y":100})
        for p in ({"x":True,"y":10},{"x":20.0,"y":10},{"x":1080,"y":0},{"x":0,"y":2400},{"x":-1,"y":0},{"x":1,"y":1,"package":"other"}):
            with self.assertRaises(ActionError):self.adapters.validate("android.app_tap",p)
        with self.assertRaises(ActionError):AdbAppTap(Path(sys.executable).resolve(),SERIAL,"a;bad",1080,2400)
        with self.assertRaises(ActionError):AdbAppTap(Path(sys.executable).resolve(),"127.0.0.1:5555",PACKAGE,1080,2400)
        self.assertEqual(self.fake.calls,[])
    def test_exact_gate_replay_owner(self):
        comp=Companion(self.adapters,token());code=comp.code();s=comp.session(comp.pair(code["pairing_code"],"fixture")["token"])
        p=comp.propose(s,"android.app_tap",{"x":20,"y":100})
        self.assertIn(PACKAGE,p["target"]);self.assertIn(SERIAL,p["target"]);self.assertIn("1080x2400",p["target"])
        with self.assertRaises(ApiError):comp.execute(s,p["id"],p["digest"])
        with self.assertRaises(ApiError):comp.approve(p["id"],"0"*64,True)
        self.assertEqual(self.fake.calls,[])
        comp.approve(p["id"],p["digest"],True)
        result=comp.execute(s,p["id"],p["digest"])
        self.assertEqual(result["status"],"succeeded",result);self.assertEqual(self.fake.taps,1)
        self.assertEqual(comp.execute(s,p["id"],p["digest"])["result"],result["result"]);self.assertEqual(self.fake.taps,1)
        other=comp.session(comp.pair(comp.code()["pairing_code"],"other")["token"])
        with self.assertRaises(ApiError):comp.execute(other,p["id"],p["digest"])
        p=comp.propose(s,"android.app_tap",{"x":20,"y":100});comp.approve(p["id"],p["digest"],False)
        self.assertEqual(comp.execute(s,p["id"],p["digest"])["status"],"rejected");self.assertEqual(self.fake.taps,1)
    def test_precheck_rejects(self):
        for key,bad in [
            (("get-state",),b"unauthorized"),
            (("get-serialno",),b"WRONG_SERIAL"),
            (("get-devpath",),b"unknown"),
            (("shell","cmd","package","list","packages","-U",PACKAGE),b"package:com.example.fixturEX uid:10123"),
            (("shell","dumpsys","power"),b"mWakefulness=Asleep"),
            (("shell","dumpsys","window","policy"),b"mKeyguardShowing=true"),
            (("shell","wm","size"),b"Physical size: 1080x2400\nOverride size: 720x1600"),
            (("shell","dumpsys","input"),b"SurfaceOrientation: 1"),
            (("shell","dumpsys","activity","activities"),b"mResumedActivity: ActivityRecord{abcde u10 com.example.fixture/.Main t42}"),
            (("shell","dumpsys","window","windows"),b"mCurrentFocus=Window{abc u0 com.other.app/.Other}"),
            (("shell","dumpsys","activity","activities"),b"mResumedActivity: ActivityRecord{abcde u0 com.example.fixture/.Main t42}\ntopResumedActivity=ActivityRecord{bcde u0 com.other.app/.Other t43}"),
            (("shell","dumpsys","input"),b"x"*(AdbAppTap.MAX_ADB_OUTPUT+1))]:
            with self.subTest(key=key):
                self.fake.bad={key:bad}
                with self.assertRaises(ActionError):self.adb.tap(20,100,threading.Event())
                self.assertEqual(self.fake.taps,0)
    def test_identity_race_and_cancel(self):
        self.fake.change_at=2
        with self.assertRaises(ActionError):self.adb.tap(20,100,threading.Event())
        self.assertEqual(self.fake.taps,0)
        self.fake.round=0;self.fake.change_at=0;self.fake.change_token_at=2
        with self.assertRaises(ActionError):self.adb.tap(20,100,threading.Event())
        self.assertEqual(self.fake.taps,0)
        self.fake.round=0;self.fake.change_token_at=0;self.fake.change_at=3
        with self.assertRaisesRegex(ActionError,"uncertain"):self.adb.tap(20,100,threading.Event())
        self.assertEqual(self.fake.taps,1)
        self.fake.round=0;self.fake.change_at=0;self.fake.cancel_at_tap=True
        with self.assertRaisesRegex(ActionError,"uncertain"):self.adb.tap(20,100,threading.Event())
        self.assertEqual(self.fake.taps,2)
        evt=threading.Event();evt.set()
        with self.assertRaises(Cancelled):self.adb.tap(20,100,evt)
        self.assertEqual(self.fake.taps,2)

if __name__=="__main__":unittest.main(verbosity=2)
