import json
import unittest
from waveshare_selftest import BOARD, BOOL_FIELDS, COUNTERS, PREFIX, parse_line

class ParseTest(unittest.TestCase):
    def setUp(self):
        self.base={"schema":1,"board":BOARD,"battery_mv":None}
        self.base.update({k:False for k in BOOL_FIELDS})
        self.base.update({k:0 for k in COUNTERS})
    def packet(self,**items):
        return PREFIX+json.dumps({**self.base,**items}).encode()+b"\n"
    def test_optional_performance_snapshot(self):
        from waveshare_selftest import PERF_FIELDS
        self.assertNotIn("perf", parse_line(self.packet()))
        perf = dict.fromkeys(PERF_FIELDS, 42)
        self.assertEqual(parse_line(self.packet(perf={**perf, "extra": 1}))["perf"], perf)
        for bad in (False, -1, 2**32, None, "0", 1.5):
            self.assertIsNone(parse_line(self.packet(perf={**perf, "ui_stack": bad})))
        self.assertIsNone(parse_line(self.packet(perf={})))

    def test_real_protocol(self):
        valid=parse_line(self.packet(runtime_ready=True,display_flushes=42,battery_mv=3800,sd_mounted_at_boot=True,sd_bytes_at_boot=16000000000,wav_tracks=2,imu_checked=True,imu_initialized=True,imu_valid=True))
        self.assertEqual(valid["display_flushes"],42)
        self.assertEqual(valid["battery_mv"],3800)
        self.assertEqual(parse_line(self.packet())["battery_mv"],None)
    def test_fail_closed(self):
        for items in [{"schema":True},{"board":"unknown"},{"battery_mv":0},{"battery_mv":4300.0},{"rtc_valid":True},{"imu_valid":True},{"wav_tracks":33},{"wav_tracks":1},{"display_flushes":-1},{"runtime_ready":1}]:
            self.assertIsNone(parse_line(self.packet(**items)))
        self.assertIsNone(parse_line(b"boot log"))
        self.assertIsNone(parse_line(PREFIX+b"{"))
    def test_fragmented_serial_frames(self):
        # Drive the real CLI collector with an injected serial transport: a
        # per-read timeout can split a single valid USB response into chunks.
        import contextlib, io, sys, types
        from unittest.mock import patch
        from waveshare_selftest import main
        reply=self.packet(runtime_ready=True,display_flushes=73)
        spoof=self.packet(runtime_ready=True,display_flushes=999)
        class Port:
            def __init__(self,parts): self.parts=iter(parts);self.writes=[];self.closed=False
            def read_until(self,*,size): return next(self.parts,b"")
            def open(self): pass
            def reset_input_buffer(self): pass
            def write(self,data): self.writes.append(data);return len(data)
            def close(self): self.closed=True
        # A partial line must be accumulated; a long boot log must be discarded
        # until its newline, without treating a suffix as a diagnostic.
        port=Port([b"boot ",b"ready\n",b"x"*1024,spoof,reply[:19],b"",reply[19:143],reply[143:]])
        output=io.StringIO()
        with patch.dict(sys.modules,{"serial":types.SimpleNamespace(Serial=lambda:port)}),patch.object(sys,"argv",["waveshare_selftest.py","--port","FIXTURE","--timeout","1"]),contextlib.redirect_stdout(output):
            main()
        self.assertEqual(json.loads(output.getvalue())["diagnostics"]["display_flushes"],73)
        self.assertEqual(port.writes,[b"rios-selftest\n"])
        self.assertTrue(port.closed)

    def test_incomplete_frame_rejected(self):
        self.assertIsNone(parse_line(self.packet(runtime_ready=True).rstrip(b"\n")))

    def test_duplicate_field_rejected(self):
        duplicate=self.packet(runtime_ready=True)[:-2]+b',"runtime_ready":false}\n'
        self.assertIsNone(parse_line(duplicate))

    def test_unknown_not_leaked(self):
        self.assertNotIn("token",parse_line(self.packet(token="unexpected")))
if __name__=="__main__":unittest.main()
