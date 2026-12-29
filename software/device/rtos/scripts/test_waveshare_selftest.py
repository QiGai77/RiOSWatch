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
    def test_unknown_not_leaked(self):
        self.assertNotIn("token",parse_line(self.packet(token="unexpected")))
if __name__=="__main__":unittest.main()
