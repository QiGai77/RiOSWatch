#!/usr/bin/env python3
"""Collect a real board's read-only diagnostic response. Never flash or guess a port."""
import argparse
import json
from pathlib import Path
import time

PREFIX = b"RIO_SELFTEST "
MAX_LINE = 1024
BOARD = "waveshare-esp32-s3-touch-lcd-1.46"
BOOL_FIELDS = ("runtime_ready","display_fault","boot_down","pwr_down","imu_initialized","imu_checked","imu_valid","rtc_checked","rtc_valid","sd_mounted_at_boot","audio_configured","alert_configured","gateway_worker_started","voice_configured")
COUNTERS = ("uptime_ms","display_flushes","display_errors","touch_reports","sensor_samples","sd_bytes_at_boot","wav_tracks")

PERF_FIELDS = ("ui_overruns", "dropped_inputs", "ui_stack", "voice_stack", "sensor_stack",
               "internal_free", "internal_min", "internal_largest", "psram_free")

def unique_fields(pairs):
    fields={}
    for key,value in pairs:
        if key in fields: raise ValueError("duplicate diagnostic field")
        fields[key]=value
    return fields

def parse_line(line):
    if not line.startswith(PREFIX) or not line.endswith(b"\n") or len(line)>MAX_LINE:
        return None
    try:
        value=json.loads(line[len(PREFIX):],object_pairs_hook=unique_fields)
    except (ValueError,UnicodeDecodeError):
        return None
    if not isinstance(value,dict) or type(value.get("schema")) is not int or value.get("schema")!=1 or value.get("board")!=BOARD:
        return None
    if any(type(value.get(k)) is not bool for k in BOOL_FIELDS):
        return None
    if any(type(value.get(k)) is not int or value[k]<0 for k in COUNTERS):
        return None
    if value["wav_tracks"]>32 or (not value["sd_mounted_at_boot"] and (value["wav_tracks"] or value["sd_bytes_at_boot"])):
        return None
    if value["imu_valid"] and not (value["imu_checked"] and value["imu_initialized"]):
        return None
    if value["rtc_valid"] and not value["rtc_checked"]:
        return None
    b=value.get("battery_mv")
    if "battery_mv" not in value or (b is not None and (type(b) is not int or not 2500<=b<=4400)):
        return None
    # Whitelist only expected board diagnostics; never retain unknown fields.
    result = {k:value[k] for k in ("schema","board",*BOOL_FIELDS,*COUNTERS,"battery_mv")}
    if "perf" in value:
        perf = value["perf"]
        if not isinstance(perf, dict) or any(
            type(perf.get(k)) is not int or not 0 <= perf[k] <= 0xffffffff
            for k in PERF_FIELDS
        ):
            return None
        result["perf"] = {k: perf[k] for k in PERF_FIELDS}
    return result

def read_response(port,timeout):
    # read_until can return a fragment on its own shorter timeout. Keep a
    # bounded line across reads, discard overlong lines until the next LF,
    # and do not interpret a valid-looking suffix as a new board response.
    deadline=time.monotonic()+timeout
    line=bytearray()
    dropping=False
    while time.monotonic()<deadline:
        for byte in port.read_until(size=MAX_LINE):
            if dropping:
                if byte==10: dropping=False
                continue
            if len(line)>=MAX_LINE:
                line.clear()
                dropping=byte!=10
                continue
            line.append(byte)
            if byte==10:
                result=parse_line(bytes(line))
                line.clear()
                if result is not None:return result
    return None

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port",required=True,help="Explicit USB CDC port (e.g. COM7 or /dev/ttyACM0)")
    parser.add_argument("--timeout",type=float,default=6)
    parser.add_argument("--output",type=Path,help="Optional new JSON report (won't overwrite)")
    args=parser.parse_args()
    if not 1<=args.timeout<=30:parser.error("timeout must be 1..30 s")
    try:
        import serial
    except ImportError:
        parser.error("install pyserial in a local virtual environment")
    port=serial.Serial()
    port.port=args.port;port.baudrate=115200;port.timeout=.25;port.write_timeout=1
    # Do not deliberately assert reset/programming lines on opening.
    port.dtr=False;port.rts=False
    port.open()
    try:
        port.reset_input_buffer()
        port.write(b"rios-selftest\n")
        result=read_response(port,args.timeout)
        if result is None:raise SystemExit("No valid board diagnostic response; no hardware result was recorded.")
    finally:
        port.close()
    payload={"source":"USB CDC response from running firmware","qualification":"Board-reported status only; physical observation/calibration still required","diagnostics":result}
    text=json.dumps(payload,ensure_ascii=False,indent=2)
    print(text)
    if args.output:
        with args.output.open("x",encoding="utf-8") as handle:handle.write(text+"\n")
if __name__=="__main__":main()
