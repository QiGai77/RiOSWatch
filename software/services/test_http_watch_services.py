"""Real localhost HTTP integration; weather and audio intentionally fixture/unavailable."""
import json
import tempfile
import threading
import time
import unittest
import urllib.request
import urllib.error
from pathlib import Path
from gateway.rio_gateway import serve
from .test_watch_services import WeatherFixture, NoAudio, silence

TOKEN='test-only-local-watch-credential'

class HTTPWatchTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.s=serve(self.tmp.name,TOKEN,port=0)
        self.s.gateway.watch.weather.fetch=WeatherFixture();self.s.gateway.watch.music.backend=NoAudio()
        self.thread=threading.Thread(target=self.s.serve_forever,daemon=True);self.thread.start()
        self.base='http://127.0.0.1:'+str(self.s.server_address[1]);self.epoch=self.s.gateway.epoch
    def tearDown(self):
        self.s.gateway.watch.close();self.s.shutdown();self.s.server_close();self.thread.join();self.tmp.cleanup()
    def request(self,path,data=None,token=TOKEN,epoch=None):
        headers={'Authorization':'Bearer '+token,'X-RIO-Session':str(self.epoch if epoch is None else epoch)}
        if data is not None:headers['Content-Type']='application/json'
        req=urllib.request.Request(self.base+path,headers=headers,data=None if data is None else json.dumps(data).encode())
        try:
            with urllib.request.urlopen(req,timeout=5) as r:return r.status,json.loads(r.read())
        except urllib.error.HTTPError as e:return e.code,json.loads(e.read())
    def test_session_and_owner_boundary(self):
        p='/v1/watch/snapshot'; self.assertEqual(self.request(p,token='wrong')[0],401);self.assertEqual(self.request(p,epoch=0)[0],409)
        c,v=self.request(p);self.assertEqual(c,200);self.assertEqual(v['weather']['status'],'unavailable');self.assertFalse(v['music']['playing']);self.assertIsNone(v['device']['fields']['battery_pct']['value'])
    def test_live_http_agenda_and_explicit_refresh(self):
        p='/v1/watch/'
        self.assertEqual(self.request(p+'weather/refresh',{})[0],409)
        now=int(time.time())
        ev={'id':'class','title':'Fixture class','starts_at':now+10,'ends_at':now+600}
        body={'events':[ev]}
        self.assertEqual(self.request(p+'calendar/replace',body,token='wrong')[0],401)
        self.assertEqual(self.request(p+'calendar/replace',body,epoch=0)[0],409)
        self.assertEqual(self.request(p+'calendar/replace',body)[0],200)
        self.assertEqual(self.request(p+'snapshot')[1]['calendar']['events'],[ev])
        self.assertEqual(self.request(p+'weather/forecast',{'latitude':12.34,'longitude':56.78,'label':'Fixture city'})[0],200)
        c,v=self.request(p+'weather/refresh',{});self.assertEqual(c,200);self.assertEqual(v['location'],'Fixture city')
        self.assertEqual(self.request(p+'calendar/clear',{})[0],200)
        self.assertEqual(self.request(p+'calendar')[1]['events'],[])
    def test_authenticated_push_measurement_and_selection(self):
        p='/v1/watch/'
        self.assertEqual(self.request(p+'notifications/push',{'id':'sample','app':'fixture','title':'Example','body':'Local sample'})[0],200)
        self.assertEqual(self.request(p+'notifications/read',{'id':'sample'})[0],200)
        self.assertEqual(self.request(p+'device/report',{'device_id':'sensor-fixture','observed_at':int(time.time()),'values':{'battery_pct':41,'charging':False}})[0],200)
        self.assertEqual(self.request(p+'weather/search',{'city':'Fixture city'})[0],200)
        self.assertEqual(self.request(p+'weather/forecast',{'latitude':12.34,'longitude':56.78,'label':'Fixture city'})[0],200)
        silence(Path(self.tmp.name)/'media'/'silent.wav'); self.assertEqual(self.request(p+'music/add',{'id':'silence','name':'silent.wav'})[0],200)
        self.assertEqual(self.request(p+'music/control',{'action':'select','id':'silence'})[0],200)
        c,v=self.request(p+'music/control',{'action':'play'});self.assertEqual(c,503);self.assertEqual(v['error'],'audio_device_unavailable')
        c,v=self.request(p+'snapshot');self.assertEqual(c,200);self.assertEqual(v['device']['fields']['battery_pct']['value'],41);self.assertEqual(v['notifications']['unread'],0);self.assertEqual(v['weather']['current']['temperature_c'],23.1);self.assertEqual(v['music']['state'],'unavailable');self.assertFalse(v['music']['playing']);self.assertIsNone(v['music']['position_ms'])

if __name__=='__main__':unittest.main()
