"""Owner-local watch services. Routes must be called behind the gateway auth check."""
from __future__ import annotations
import copy
import hashlib
import json
import math
import os
import re
import shutil
import signal
import stat
import sqlite3
import subprocess
import tempfile
import threading
import time
import urllib.parse
import urllib.request
import wave
from pathlib import Path

MAX_REPLY = 128 * 1024
MAX_AUDIO = 64 * 1024 * 1024
MAX_TRACKS = 32
MAX_NOTICES = 32
ID = re.compile(r"[A-Za-z0-9_.-]{1,64}\Z")

class ServiceError(Exception):
    def __init__(self, status: int, code: str):
        super().__init__(code)
        self.status, self.code = status, code


def fail(code, status=400):
    raise ServiceError(status, code)


def exact(data, required=(), optional=()):
    if type(data) is not dict or not set(required) <= data.keys() or data.keys() - set(required) - set(optional):
        fail('bad_fields')


def string(value, limit, empty=False):
    if not isinstance(value, str) or len(value) > limit or (not empty and not value.strip()) or any(ord(c) < 32 and c not in '\n\t' for c in value):
        fail('bad_text')
    return value


def ident(value):
    if not isinstance(value, str) or not ID.fullmatch(value):
        fail('bad_id')
    return value


def number(value, lo, hi):
    if type(value) not in (int, float) or not lo <= value <= hi or not math.isfinite(value):
        fail('bad_number')
    return value


def integer(value, lo, hi):
    if type(value) is not int:
        fail('bad_number')
    return number(value, lo, hi)


def boolean(value):
    if type(value) is not bool:
        fail('bad_bool')
    return value


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


class OpenMeteo:
    """Only fixed official HTTPS hosts, never a user-supplied URL or GPS request."""
    GEO = 'https://geocoding-api.open-meteo.com/v1/search'
    FORECAST = 'https://api.open-meteo.com/v1/forecast'

    def __init__(self, fetch=None, clock=time.time):
        self.fetch = fetch or self._fetch
        self.clock = clock
        self.last = None
        self.selected = None
        self.request_serial = 0
        self.query_times = []
        self.lock = threading.RLock()

    @staticmethod
    def _fetch(url, params):
        req = urllib.request.Request(url+'?'+urllib.parse.urlencode(params), headers={'Accept':'application/json', 'User-Agent':'RiOS-Watch/1'})
        opener = urllib.request.build_opener(NoRedirect(), urllib.request.ProxyHandler({}))
        try:
            start = time.monotonic()
            with opener.open(req, timeout=6) as response:
                if response.status != 200 or response.headers.get('Content-Type', '').split(';')[0].strip() != 'application/json':
                    raise ValueError('bad response')
                chunks, count = [], 0
                while True:
                    if time.monotonic()-start > 12:
                        raise ValueError('deadline')
                    chunk = response.read(min(8192,MAX_REPLY+1-count))
                    if not chunk: break
                    chunks.append(chunk); count += len(chunk)
                    if count > MAX_REPLY: raise ValueError('too large')
            return json.loads(b''.join(chunks))
        except (OSError, ValueError, TypeError):
            raise ServiceError(502, 'weather_provider_unavailable') from None

    def _request(self, url, params):
        with self.lock:
            now = self.clock()
            self.query_times = [t for t in self.query_times if t > now-60]
            if len(self.query_times) >= 6: fail('weather_rate_limit', 429)
            self.query_times.append(now)
        try:
            value = self.fetch(url, params)
            if not isinstance(value, dict) or value.get('error'): raise ValueError('bad weather data')
            return value
        except ServiceError: raise
        except (OSError, ValueError, TypeError, KeyError):
            fail('weather_provider_unavailable', 502)

    def search(self, city):
        city = string(city, 80).strip()
        if len(city) < 2: fail('bad_city')
        raw = self._request(self.GEO, {'name':city,'count':5,'language':'zh','format':'json'})
        try:
            results=[]
            for r in raw.get('results',[])[:5]:
                results.append({'name':string(r['name'],80), 'country':string(r.get('country',''),80,True),
                                'region':string(r.get('admin1',''),80,True),
                                'latitude':number(r['latitude'],-90,90), 'longitude':number(r['longitude'],-180,180)})
            return {'source':'Open-Meteo / GeoNames','candidates':results, 'selection_required':True}
        except (TypeError,KeyError,ServiceError,AttributeError): fail('weather_provider_invalid',502)

    @staticmethod
    def describe(code):
        if code==0:return 'Clear sky'
        if code in (1,2,3):return {1:'Mainly clear',2:'Partly cloudy',3:'Overcast'}[code]
        if code in (45,48):return 'Fog'
        if code in (51,53,55):return 'Drizzle'
        if code in (56,57):return 'Freezing drizzle'
        if code in (61,63,65,80,81,82):return 'Rain'
        if code in (66,67):return 'Freezing rain'
        if code in (71,73,75,77,85,86):return 'Snow'
        if code in (95,96,99):return 'Thunderstorm'
        return 'Unknown condition'

    def forecast(self, latitude, longitude, label=''):
        latitude=number(latitude,-90,90);longitude=number(longitude,-180,180);label=string(label,100,True)
        # Location changed or refreshed: do not expose previous weather as new.
        with self.lock:
            self.request_serial += 1; serial=self.request_serial; self.last=None;self.selected=(latitude,longitude,label)
        return self._forecast_selected(latitude,longitude,label,serial)

    def _forecast_selected(self,latitude,longitude,label,serial):
        # Coordinates must be explicitly selected by the caller; no automatic city choice.
        raw=self._request(self.FORECAST, {'latitude':latitude,'longitude':longitude,'current':'temperature_2m,weather_code,relative_humidity_2m,wind_speed_10m','hourly':'temperature_2m,weather_code','forecast_hours':12,'daily':'sunrise,sunset','forecast_days':1,'temperature_unit':'celsius','wind_speed_unit':'kmh','timezone':'auto','timeformat':'unixtime'})
        try:
            c=raw['current']; h=raw['hourly']; units=raw['current_units']
            if units.get('temperature_2m')!='°C' or units.get('wind_speed_10m')!='km/h' or units.get('relative_humidity_2m')!='%': raise ValueError('units')
            current={'time':integer(c['time'],0,4102444800),'temperature_c':number(c['temperature_2m'],-100,100), 'weather_code':integer(c['weather_code'],0,99), 'humidity_pct':number(c['relative_humidity_2m'],0,100),'wind_kmh':number(c['wind_speed_10m'],0,500)}
            current['description']=self.describe(current['weather_code'])
            if (not isinstance(h['time'],list) or len(h['time'])!=len(h['temperature_2m']) or len(h['time'])!=len(h['weather_code']) or not 1<=len(h['time'])<=24): raise ValueError('hourly')
            hourly=[]
            for t,temp,code in zip(h['time'],h['temperature_2m'],h['weather_code']):
                if temp is None or code is None: continue
                hourly.append({'time':integer(t,0,4102444800),'temperature_c':number(temp,-100,100),'weather_code':integer(code,0,99)})
            if not hourly: raise ValueError('hourly')
            value={'status':'available','source':'Open-Meteo','attribution':'Open-Meteo weather model data (CC BY 4.0)','location':label or 'Selected coordinates','timezone':string(raw['timezone'],80),'fetched_at':int(self.clock()),'current':current,'hourly':hourly[:12]}
            # Optional daylight and local-time metadata: never invent times when omitted by the provider.
            offset=raw.get('utc_offset_seconds')
            if type(offset) is int and -50400<=offset<=50400 and offset%60==0:value['utc_offset_minutes']=offset//60
            daily=raw.get('daily')
            if isinstance(daily,dict):
                rise=daily.get('sunrise',[]); setting=daily.get('sunset',[])
                if isinstance(rise,list) and isinstance(setting,list) and rise and setting and type(rise[0]) is int and type(setting[0]) is int and 1577836800<=rise[0]<setting[0]<=4102444800:
                    value['sunrise_at']=rise[0];value['sunset_at']=setting[0]

        except (KeyError,ValueError,TypeError,ServiceError,AttributeError): fail('weather_provider_invalid',502)
        with self.lock:
            if serial==self.request_serial:self.last=value
        return copy.deepcopy(value)

    def refresh(self):
        # Selected location is only retained in this owner-local process.
        with self.lock:
            selected=self.selected
            if selected is None:fail('location_not_selected',409)
            self.request_serial+=1;serial=self.request_serial;self.last=None
        return self._forecast_selected(*selected,serial)

    def snapshot(self):
        with self.lock:
            if not self.last: return {'status':'unavailable','source':'Open-Meteo','reason':'weather_data_unavailable' if self.request_serial else 'location_not_selected'}
            if self.clock()-self.last['fetched_at']>3600: return {'status':'stale','source':'Open-Meteo','fetched_at':self.last['fetched_at'],'reason':'refresh_required'}
            return copy.deepcopy(self.last)


class NoticeStore:
    def __init__(self, clock=time.time):
        self.rows={}; self.clock=clock; self.lock=threading.RLock();self.personal=None

    def push(self, body):
        exact(body,('id','app','title','body'))
        row={'id':ident(body['id']),'app':string(body['app'],48),'title':string(body['title'],96),'body':string(body['body'],512,True)}
        if row["id"].startswith("rio.personal."):fail("reserved_notice_id",403)
        with self.lock:
            existing=self.rows.get(row['id'])
            if existing:
                if any(existing[k]!=v for k,v in row.items()): fail('notice_id_conflict',409)
                return copy.deepcopy(existing)
            row.update(received_at=int(self.clock()),read=False,source='authenticated_client')
            self.rows[row['id']]=row
            if len(self.rows)>MAX_NOTICES: self.rows.pop(next(iter(self.rows)))
            return copy.deepcopy(row)

    def acknowledge(self, id):
        if isinstance(id,str) and id.startswith("rio.personal.") and self.personal is not None:
            try:return self.personal.acknowledge(id)
            except (OSError,sqlite3.Error):fail("personal_storage_unavailable",503)
            except Exception as e:
                if hasattr(e,"status") and hasattr(e,"code"):fail(e.code,e.status)
                raise
        with self.lock:
            row=self.rows.get(ident(id))
            if not row: fail('notice_not_found',404)
            row['read']=True
            return copy.deepcopy(row)

    def snapshot(self):
        personal_status="available" if self.personal is not None else "disabled"
        try:personal=self.personal.notices() if self.personal is not None else []
        except (OSError,sqlite3.Error):
            personal=[];personal_status="unavailable"
        with self.lock:
            other=copy.deepcopy(list(reversed(list(self.rows.values()))))
        items=([r for r in personal if not r["read"]]+other+[r for r in personal if r["read"]])[:MAX_NOTICES]
        return {"status":"available","personal_status":personal_status,"source":"authenticated_client_push","unread":sum(not r["read"] for r in items),"items":items}


class CalendarStore:
    def __init__(self,clock=time.time):
        self.clock=clock;self.rows=[];self.lock=threading.RLock();self.configured=False

    def replace(self,body):
        exact(body,('events',))
        events=body['events']
        if type(events) is not list or len(events)>32:fail('bad_calendar_count')
        seen=set(); rows=[]
        for event in events:
            exact(event,('id','title','starts_at','ends_at'))
            key=ident(event['id']);title=string(event['title'],80)
            if any(ord(c)<32 for c in title) or key in seen:fail('bad_calendar_event')
            start=integer(event['starts_at'],1577836800,4102444799)
            end=integer(event['ends_at'],start+1,4102444799)
            seen.add(key); rows.append({'id':key,'title':title,'starts_at':start,'ends_at':end})
        rows.sort(key=lambda e:(e['starts_at'],e['id']))
        with self.lock:self.rows=rows;self.configured=True
        return self.snapshot()

    def clear(self,body):
        exact(body)
        with self.lock:self.rows=[];self.configured=False
        return self.snapshot()

    def snapshot(self):
        with self.lock:
            now=self.clock()
            return {'status':'available' if self.configured else 'unavailable',
                    'source':'owner_import','events':copy.deepcopy([x for x in self.rows if x['ends_at']>now][:4])}


class DeviceStore:
    FIELDS={'battery_pct':lambda v: integer(v,0,100),'charging':boolean,'battery_mv':lambda v:integer(v,0,20000),'wifi_rssi_dbm':lambda v:integer(v,-127,0),'temperature_c':lambda v:number(v,-100,150),'accel_x_g':lambda v:number(v,-32,32),'accel_y_g':lambda v:number(v,-32,32),'accel_z_g':lambda v:number(v,-32,32),'noise_dbfs':lambda v:number(v,-120,0)}
    def __init__(self, clock=time.time, ttl=120):
        self.clock=clock;self.ttl=ttl;self.fields={};self.lock=threading.RLock()

    def report(self, body):
        exact(body,('device_id','observed_at','values'))
        id=ident(body['device_id']); observed=integer(body['observed_at'],0,4102444800); received=int(self.clock())
        if not received-300 <= observed <= received+30: fail('device_clock_or_stale')
        vals=body['values']
        if type(vals) is not dict or not vals or vals.keys()-self.FIELDS.keys():fail('bad_device_fields')
        clean={k:self.FIELDS[k](v) for k,v in vals.items()}
        with self.lock:
            if self.fields and any(x['device_id']!=id for x in self.fields.values()): fail('different_device',409)
            for k in clean:
                if k in self.fields and observed<self.fields[k]['observed_at']:fail('stale_report',409)
            for k,v in clean.items():self.fields[k]={'status':'available','value':v,'observed_at':observed,'received_at':received,'device_id':id,'source':'authenticated_device_report'}
        return self.snapshot()

    def snapshot(self):
        with self.lock:
            now=self.clock(); out={}
            for k in self.FIELDS:
                row=self.fields.get(k)
                out[k]=copy.deepcopy(row) if row and now-row['received_at']<=self.ttl and now-row['observed_at']<=self.ttl else {'status':'unavailable','value':None,'reason':'no_fresh_report'}
            return {'status':'available' if any(x['status']=='available' for x in out.values()) else 'unavailable','fields':out}


class PulseFFplay:
    """POSIX local PulseAudio/PipeWire playback. No dummy sink, none without verification."""
    def __init__(self): self.proc=None;self.sink=None;self.paused=False;self.player=shutil.which('ffplay');self.pactl=shutil.which('pactl')

    def _pactl(self, *args):
        if not self.pactl or not self.player or os.name!='posix' or not hasattr(signal,'SIGSTOP'): fail('audio_backend_unavailable',503)
        server=os.environ.get('PULSE_SERVER','')
        if server and not server.startswith('unix:'):fail('audio_backend_unavailable',503)
        try:
            p=subprocess.run([self.pactl,*args],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,timeout=2,check=True)
            if len(p.stdout)>512*1024: raise ValueError('oversize')
            return p.stdout
        except (OSError,subprocess.SubprocessError,ValueError):fail('audio_backend_unavailable',503)

    def _json(self,*args):
        try:return json.loads(self._pactl('-f','json',*args))
        except (TypeError,ValueError):fail('audio_backend_unavailable',503)

    def _device(self):
        name=self._pactl('get-default-sink').decode('utf-8','replace').strip()
        for sink in self._json('list','sinks'):
            if sink.get('name')==name:
                p=sink.get('properties',{})
                if name=='auto_null' or p.get('device.class')=='abstract' or 'dummy output' in str(sink.get('description','')).lower():break
                return sink.get('index')
        fail('audio_device_unavailable',503)

    def _stream(self):
        if not self.proc or self.proc.poll() is not None:return None
        for row in self._json('list','sink-inputs'):
            if str(row.get('properties',{}).get('application.process.id'))==str(self.proc.pid):
                idx=row.get('index')
                if type(idx) is int and idx>=0:return row
        return None

    def start(self, fd, volume):
        if self.proc: self.stop()
        device=self._device()
        # Explicitly force WAV; stdin is an immutable verified owner-provided file copy.
        try:
            self.proc=subprocess.Popen([self.player,'-nodisp','-autoexit','-loglevel','error','-volume',str(volume),'-f','wav','-protocol_whitelist','pipe','-i','pipe:0'],stdin=fd,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            deadline=time.monotonic()+2.0
            while time.monotonic()<deadline and self.proc.poll() is None:
                row=self._stream()
                if row and row.get('sink')==device and not row.get('corked',False):
                    self.sink=row['index'];self.paused=False;return
                time.sleep(.05)
        except (OSError,ServiceError):
            self.stop();fail('audio_playback_unavailable',503)
        self.stop();fail('audio_playback_unverified',503)

    def pause(self):
        if self.state()!='playing':fail('not_playing',409)
        self.proc.send_signal(signal.SIGSTOP); self.paused=True

    def resume(self):
        if self.state()!='paused':fail('not_paused',409)
        self.proc.send_signal(signal.SIGCONT); self.paused=False

    def volume(self,value):
        if self.proc and self.proc.poll() is None:
            row=self._stream()
            if not row or row['index']!=self.sink:fail('audio_playback_unverified',503)
            self._pactl('set-sink-input-volume',str(self.sink),str(value)+'%')

    def stop(self):
        p=self.proc; self.proc=None;self.sink=None
        if p:
            try:
                if self.paused and p.poll() is None:p.send_signal(signal.SIGCONT)
                if p.poll() is None:p.terminate();p.wait(timeout=1)
            except (OSError,subprocess.SubprocessError):
                try:p.kill();p.wait(timeout=1)
                except (OSError,subprocess.SubprocessError):pass
        self.paused=False

    def state(self):
        if not self.proc:return 'stopped'
        if self.proc.poll() is not None:
            status='completed' if self.proc.returncode==0 else 'unavailable';self.stop();return status
        if self.paused:return 'paused'
        try:
            row=self._stream()
            if not row or row['index']!=self.sink or row.get('corked',False):raise ServiceError(503,'audio_playback_unverified')
            return 'playing'
        except ServiceError:
            self.stop();return 'unavailable'


class MusicStore:
    """Never enumerates media files; only an explicitly registered basename is accepted."""
    def __init__(self, media_directory, backend=None):
        self.media=Path(media_directory);self.backend=backend or PulseFFplay();self.lock=threading.RLock();self.rows={};self.selected=None;self.state='stopped';self.volume=60

    def _open_verified(self,name):
        if not isinstance(name,str) or len(name)>128 or name in ('.','..') or name!=Path(name).name or '/' in name or '\\' in name or not name.lower().endswith('.wav') or any(ord(c)<32 for c in name):fail('bad_media_name')
        try:
            # Private, dedicated directory only; final symlinks/FIFOs rejected.
            fd=os.open(self.media/name, os.O_RDONLY|getattr(os,'O_NOFOLLOW',0)|getattr(os,'O_NONBLOCK',0))
            with os.fdopen(fd,'rb') as src:
                st=os.fstat(src.fileno())
                if not stat.S_ISREG(st.st_mode) or not 44<=st.st_size<=MAX_AUDIO:fail('invalid_media')
                out=tempfile.TemporaryFile(mode='w+b'); digest=hashlib.sha256();size=0
                try:
                    while chunk:=src.read(65536):
                        size+=len(chunk)
                        if size>MAX_AUDIO:fail('invalid_media')
                        out.write(chunk);digest.update(chunk)
                    out.seek(0)
                    with wave.open(out,'rb') as f:
                        rate=f.getframerate();n=f.getnframes();channels=f.getnchannels();width=f.getsampwidth()
                        if f.getcomptype()!='NONE' or channels not in (1,2) or width not in (1,2,3,4) or not 8000<=rate<=96000 or not rate//2<=n<=rate*600 or n*channels*width>size:fail('invalid_wav')
                        # Validate complete PCM stream, not only its advertised frame count.
                        remaining=n;count=0
                        while remaining:
                            take=min(remaining,4096);data=f.readframes(take);count+=len(data);remaining-=take
                        if count!=n*channels*width: fail('invalid_wav')
                    out.seek(0);return out,digest.hexdigest(),round(n*1000/rate)
                except Exception:
                    out.close();raise
        except ServiceError:raise
        except (OSError,ValueError,wave.Error,EOFError):fail('invalid_media')

    def add(self,body):
        exact(body,('id','name'),('title','artist'))
        id=ident(body['id']);name=body['name'];title=string(body.get('title',name),96);artist=string(body.get('artist',''),64,True)
        with self.lock:
            if id in self.rows:fail('media_id_conflict',409)
            if len(self.rows)>=MAX_TRACKS:fail('playlist_full',409)
            f,sha,duration=self._open_verified(name);f.close()
            self.rows[id]={'id':id,'name':name,'title':title,'artist':artist,'duration_ms':duration,'sha256':sha}
            return self.snapshot()

    def control(self,body):
        exact(body,('action',),('id','volume'))
        a=body['action'];
        if a not in ('select','play','pause','resume','stop','next','previous','volume'):fail('bad_music_action')
        expected={'action','id'} if a=='select' else {'action','volume'} if a=='volume' else {'action'}
        if body.keys()!=expected:fail('bad_fields')
        with self.lock:
            self._refresh()
            if a=='select':
                id=ident(body['id'])
                if id not in self.rows:fail('media_not_found',404)
                self.backend.stop();self.selected=id;self.state='stopped'
            elif a in ('next','previous'):
                if not self.rows:fail('playlist_empty',409)
                ids=list(self.rows);i=ids.index(self.selected) if self.selected in ids else (-1 if a=='next' else 0)
                self.backend.stop();self.state='stopped';self.selected=ids[(i+(1 if a=='next' else -1))%len(ids)]
                # Navigation selects a track. Playback requires explicit play.
            elif a=='play':
                if self.selected not in self.rows:fail('media_not_selected',409)
                row=self.rows[self.selected];f,sha,_=self._open_verified(row['name'])
                with f:
                    if sha!=row['sha256']:fail('media_changed',409)
                    self.backend.stop()
                    try:self.backend.start(f,self.volume);self.state='playing'
                    except ServiceError:self.state='unavailable';raise
                self._refresh()
                if self.state!='playing':fail('audio_playback_unverified',503)
            elif a=='pause':
                if self.state!='playing':fail('not_playing',409)
                self.backend.pause();self.state='paused'
            elif a=='resume':
                if self.state!='paused':fail('not_paused',409)
                self.backend.resume();self.state='playing';self._refresh()
                if self.state!='playing':fail('audio_playback_unverified',503)
            elif a=='stop':self.backend.stop();self.state='stopped'
            else:
                volume=integer(body['volume'],0,100);self.backend.volume(volume);self.volume=volume
            return self.snapshot()

    def _refresh(self):
        if self.state in ('playing','paused'):self.state=self.backend.state()

    def snapshot(self):
        with self.lock:
            self._refresh()
            public=lambda r:{k:r[k] for k in ('id','title','artist','duration_ms')}
            return {'status':'unavailable' if self.state=='unavailable' else 'available','source':'authorized_local_wav','state':self.state,'playing':self.state=='playing','position_ms':None,'volume':self.volume,'selected':public(self.rows[self.selected]) if self.selected in self.rows else None,'playlist':[public(r) for r in self.rows.values()]}

    def close(self):
        with self.lock:self.backend.stop();self.state='stopped'


class WatchServices:
    """Gateway integration point: no HTTP listener, never accepts unauthenticated calls."""
    def __init__(self, media_directory, *, weather_fetch=None,music_backend=None,clock=time.time):
        self.weather=OpenMeteo(weather_fetch,clock);self.notifications=NoticeStore(clock);self.calendar=CalendarStore(clock);self.device=DeviceStore(clock);self.music=MusicStore(media_directory,music_backend)

    def snapshot(self):
        return {'weather':self.weather.snapshot(),'notifications':self.notifications.snapshot(),'device':self.device.snapshot(),'music':self.music.snapshot(),'calendar':self.calendar.snapshot()}

    def handle(self, method,path,body=None,*,authenticated=False):
        if not authenticated:fail('unauthorized',401)
        if method=='GET' and path=='/v1/watch/snapshot':return self.snapshot()
        if method=='GET' and path in ('/v1/watch/weather','/v1/watch/notifications','/v1/watch/device','/v1/watch/music','/v1/watch/calendar'):
            return getattr(self,path.rsplit('/',1)[1]).snapshot()
        if method!='POST':fail('watch_route_not_found',404)
        if path=='/v1/watch/weather/search':exact(body,('city',));return self.weather.search(body['city'])
        if path=='/v1/watch/weather/forecast':exact(body,('latitude','longitude'),('label',));return self.weather.forecast(body['latitude'],body['longitude'],body.get('label',''))
        if path=='/v1/watch/weather/refresh':exact(body);return self.weather.refresh()
        if path=='/v1/watch/calendar/replace':return self.calendar.replace(body)
        if path=='/v1/watch/calendar/clear':return self.calendar.clear(body)
        if path=='/v1/watch/notifications/push':return self.notifications.push(body)
        if path=='/v1/watch/notifications/read':exact(body,('id',));return self.notifications.acknowledge(body['id'])
        if path=='/v1/watch/device/report':return self.device.report(body)
        if path=='/v1/watch/music/add':return self.music.add(body)
        if path=='/v1/watch/music/control':return self.music.control(body)
        fail('watch_route_not_found',404)

    def close(self):self.music.close()
