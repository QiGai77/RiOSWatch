import tempfile
import unittest
import wave
from pathlib import Path
from .watch_services import WatchServices, ServiceError, PulseFFplay

NOW=1800000000

class Clock:
    def __init__(self):self.now=NOW
    def __call__(self):return self.now

class WeatherFixture:
    def __init__(self):self.calls=[];self.bad=False
    def __call__(self,url,params):
        self.calls.append((url,params))
        if self.bad: raise OSError('network blocked')
        if 'geocoding' in url:
            return {'results':[{'name':'Test City','country':'Test Country','admin1':'Test Region','latitude':12.34,'longitude':56.78},{'name':'Second','latitude':2,'longitude':3}]}
        return {'timezone':'Etc/UTC','current_units':{'temperature_2m':'°C','wind_speed_10m':'km/h','relative_humidity_2m':'%'},'current':{'time':NOW,'temperature_2m':23.1,'weather_code':2,'relative_humidity_2m':50,'wind_speed_10m':10},'hourly':{'time':[NOW,NOW+3600],'temperature_2m':[23.1,24],'weather_code':[2,1]}}

class NoAudio:
    """No real sink in test. Never claims sound."""
    def __init__(self):self.starts=0;self.stops=0
    def start(self,fd,volume):self.starts+=1;raise ServiceError(503,'audio_device_unavailable')
    def stop(self):self.stops+=1
    def state(self):return 'unavailable'
    def volume(self,value):pass

class VerifiedFixtureBackend:
    """Only test double, verifies commands; no actual playing claim in product."""
    def __init__(self):self.s='stopped';self.started=0;self.vol=None
    def start(self,fd,volume):
        assert fd.read(4)==b'RIFF';self.s='playing';self.started+=1;self.vol=volume
    def stop(self):self.s='stopped'
    def state(self):return self.s
    def pause(self):self.s='paused'
    def resume(self):self.s='playing'
    def volume(self,value):self.vol=value

def silence(path,seconds=1):
    with wave.open(str(path),'wb') as f:
        f.setnchannels(1);f.setsampwidth(2);f.setframerate(8000);f.writeframes(b'\0\0'*(8000*seconds))

class Tests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.root=Path(self.tmp.name);self.media=self.root/'media';self.media.mkdir();self.clock=Clock();self.fetch=WeatherFixture();self.backend=NoAudio();self.w=WatchServices(self.media,weather_fetch=self.fetch,music_backend=self.backend,clock=self.clock)
    def tearDown(self):self.w.close();self.tmp.cleanup()
    def call(self,m,p,b=None):return self.w.handle(m,'/v1/watch/'+p,b,authenticated=True)
    def error(self,status,code,fun,*args,**kw):
        with self.assertRaises(ServiceError) as ctx:fun(*args,**kw)
        self.assertEqual((ctx.exception.status,ctx.exception.code),(status,code))
    def test_default_no_location_no_scanning(self):
        s=self.call('GET','snapshot');self.assertEqual(s['weather']['status'],'unavailable');self.assertEqual(self.fetch.calls,[]);self.assertFalse(s['music']['playing']);self.assertEqual(s['music']['playlist'],[]);self.assertIsNone(s['device']['fields']['battery_pct']['value']);self.assertEqual(s['notifications']['items'],[])
        self.error(401,'unauthorized',self.w.handle,'GET','/v1/watch/snapshot')
        self.error(404,'watch_route_not_found',self.call,'GET','shell')
    def test_weather_explicit_two_steps_and_expiry(self):
        g=self.call('POST','weather/search',{'city':'Test City'});self.assertTrue(g['selection_required']);self.assertEqual(len(g['candidates']),2);self.assertEqual(len(self.fetch.calls),1);self.assertEqual(self.call('GET','weather')['status'],'unavailable')
        f=self.call('POST','weather/forecast',{'latitude':12.34,'longitude':56.78,'label':'Test City'});self.assertEqual(f['current']['description'],'Partly cloudy');self.assertEqual(f['current']['temperature_c'],23.1);self.assertEqual(f['location'],'Test City');self.assertEqual(self.fetch.calls[-1][0],'https://api.open-meteo.com/v1/forecast');self.assertEqual(self.fetch.calls[-1][1]['latitude'],12.34);self.assertNotIn('token',self.fetch.calls[-1][1]);self.assertEqual(self.call('GET','weather')['status'],'available')
        self.clock.now+=3601;self.assertEqual(self.call('GET','weather')['status'],'stale');self.assertNotIn('current',self.call('GET','weather'))
    def test_weather_refresh_and_calendar(self):
        self.error(409,'location_not_selected',self.call,'POST','weather/refresh',{})
        self.call('POST','weather/forecast',{'latitude':1,'longitude':2,'label':'Owner place'})
        self.clock.now+=3601
        self.assertEqual(self.call('GET','weather')['status'],'stale')
        f=self.call('POST','weather/refresh',{})
        self.assertEqual(f['location'],'Owner place');self.assertEqual(self.fetch.calls[-1][1]['latitude'],1)
        self.assertEqual(self.call('GET','calendar')['status'],'unavailable')
        now=self.clock.now
        events=[{'id':'later','title':'Later event','starts_at':now+360,'ends_at':now+720},{'id':'first','title':'First event','starts_at':now+60,'ends_at':now+240}]
        s=self.call('POST','calendar/replace',{'events':events})
        self.assertEqual([x['id'] for x in s['events']],['first','later'])
        self.error(400,'bad_calendar_event',self.call,'POST','calendar/replace',{'events':[events[0],events[0]]})
        self.assertEqual(self.call('GET','snapshot')['calendar']['events'],s['events'])
        self.clock.now+=721
        self.assertEqual(self.call('GET','calendar')['events'],[])
        self.assertEqual(self.call('POST','calendar/clear',{})['status'],'unavailable')
    def test_weather_reject_invalid_no_call(self):
        self.error(400,'bad_number',self.call,'POST','weather/forecast',{'latitude':91,'longitude':2});self.error(400,'bad_number',self.call,'POST','weather/forecast',{'latitude':float('nan'),'longitude':2});self.error(400,'bad_fields',self.call,'POST','weather/search',{'city':'Test City','url':'http://127.0.0.1'});self.assertEqual(self.fetch.calls,[])
    def test_weather_failure_no_old_location(self):
        self.call('POST','weather/forecast',{'latitude':1,'longitude':2});self.fetch.bad=True
        self.error(502,'weather_provider_unavailable',self.call,'POST','weather/forecast',{'latitude':3,'longitude':4});self.assertEqual(self.call('GET','weather')['status'],'unavailable')
    def test_weather_rate_limit(self):
        for _ in range(6):self.call('POST','weather/search',{'city':'Test City'})
        self.error(429,'weather_rate_limit',self.call,'POST','weather/search',{'city':'Test City'});self.assertEqual(len(self.fetch.calls),6)
    def test_notifications_idempotence_ack_bound(self):
        p={'id':'test','app':'fixture','title':'Example','body':'Synthetic local test'};a=self.call('POST','notifications/push',p);self.assertFalse(a['read']);self.assertEqual(self.call('POST','notifications/push',p),a)
        self.error(409,'notice_id_conflict',self.call,'POST','notifications/push',{**p,'body':'changed'});self.call('POST','notifications/read',{'id':'test'});self.assertEqual(self.call('GET','notifications')['unread'],0)
        for i in range(40):self.call('POST','notifications/push',{**p,'id':f'test-{i}'})
        n=self.call('GET','notifications');self.assertEqual(len(n['items']),32);self.assertEqual(n['items'][0]['id'],'test-39')
    def test_device_unknown_expiry_and_validation(self):
        body={'device_id':'lab-fixture','observed_at':NOW,'values':{'battery_pct':63,'charging':True,'accel_x_g':0.1,'accel_y_g':0.2,'accel_z_g':0.97,'noise_dbfs':-33}}
        d=self.call('POST','device/report',body);self.assertEqual(d['fields']['battery_pct']['value'],63);self.assertIsNone(d['fields']['temperature_c']['value']);self.assertEqual(d['fields']['noise_dbfs']['source'],'authenticated_device_report')
        self.error(400,'bad_number',self.call,'POST','device/report',{**body,'values':{'battery_pct':True}});self.error(400,'bad_device_fields',self.call,'POST','device/report',{**body,'values':{'heart_rate':80}});self.error(409,'different_device',self.call,'POST','device/report',{**body,'device_id':'different'})
        self.clock.now+=121;self.assertIsNone(self.call('GET','device')['fields']['battery_pct']['value']);self.assertEqual(self.call('GET','device')['status'],'unavailable')
    def test_music_requires_explicit_file_and_no_audio_state(self):
        silence(self.media/'silent.wav');self.assertEqual(self.call('GET','music')['playlist'],[])
        self.error(409,'media_not_selected',self.call,'POST','music/control',{'action':'play'})
        m=self.call('POST','music/add',{'id':'silence','name':'silent.wav','title':'Silence'});self.assertEqual(m['playlist'][0]['duration_ms'],1000);self.assertNotIn('name',m['playlist'][0]);self.call('POST','music/control',{'action':'select','id':'silence'})
        self.error(503,'audio_device_unavailable',self.call,'POST','music/control',{'action':'play'});self.assertEqual(self.backend.starts,1);self.assertFalse(self.call('GET','music')['playing']);self.assertEqual(self.call('GET','music')['state'],'unavailable');self.assertIsNone(self.call('GET','music')['position_ms'])
    def test_music_traversal_symlink_mutation(self):
        silence(self.root/'outside.wav');silence(self.media/'inside.wav');(self.media/'link.wav').symlink_to(self.root/'outside.wav')
        self.error(400,'bad_media_name',self.call,'POST','music/add',{'id':'bad','name':'../outside.wav'})
        self.error(400,'invalid_media',self.call,'POST','music/add',{'id':'link','name':'link.wav'})
        self.call('POST','music/add',{'id':'good','name':'inside.wav'});self.call('POST','music/control',{'action':'select','id':'good'});silence(self.media/'inside.wav',2)
        self.error(409,'media_changed',self.call,'POST','music/control',{'action':'play'});self.assertEqual(self.backend.starts,0)
    def test_fixture_audio_controls_only_not_real_sound(self):
        self.w.close();backend=VerifiedFixtureBackend();self.w=WatchServices(self.media,music_backend=backend,clock=self.clock)
        for id in ('a','b'):silence(self.media/(id+'.wav'));self.call('POST','music/add',{'id':id,'name':id+'.wav'})
        self.call('POST','music/control',{'action':'select','id':'a'});self.assertTrue(self.call('POST','music/control',{'action':'play'})['playing']);self.assertEqual(backend.started,1)
        self.assertEqual(self.call('POST','music/control',{'action':'pause'})['state'],'paused');self.assertTrue(self.call('POST','music/control',{'action':'resume'})['playing']);self.call('POST','music/control',{'action':'volume','volume':42});self.assertEqual(backend.vol,42)
        n=self.call('POST','music/control',{'action':'next'});self.assertEqual(n['selected']['id'],'b');self.assertFalse(n['playing']);self.assertEqual(backend.started,1)
    def test_real_backend_no_player_fails_without_playing(self):
        backend=PulseFFplay();backend.player=None
        with tempfile.TemporaryFile() as f:self.error(503,'audio_backend_unavailable',backend.start,f,60)
        self.assertEqual(backend.state(),'stopped')

if __name__=='__main__':unittest.main()
