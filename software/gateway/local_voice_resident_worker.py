"""Fixed-mode binary IPC speech engine. Uses only explicit local assets."""
import io
import json
import os
from pathlib import Path
import sys
import wave

from local_voice_resident import MAX_REQUEST, MAX_RESPONSE, read_frame, write_frame
from local_voice_worker import load_engine, recognize

os.environ.update(HF_HUB_OFFLINE="1", TRANSFORMERS_OFFLINE="1",
                  HF_HUB_DISABLE_TELEMETRY="1", ORT_DISABLE_TELEMETRY="1",
                  DO_NOT_TRACK="1")


class BoundedWav(io.BytesIO):
    def write(self,data):
        if self.tell()+len(data)>MAX_RESPONSE-1:raise ValueError("speech too long")
        return super().write(data)


def local_piper(model):
    config=Path(str(model)+".json")
    if not model.is_file() or not config.is_file() or config.stat().st_size>1024*1024:
        raise ValueError("missing Piper assets")
    metadata=json.loads(config.read_text(encoding="utf-8"))
    if metadata.get("phoneme_type") not in ("espeak","text"):raise ValueError("unsupported phonemes")
    try:from piper_tts import PiperVoice
    except ImportError:from piper import PiperVoice
    return PiperVoice.load(model,config_path=config)


def main():
    # Library debug / warnings cannot become a protocol frame.
    out=os.fdopen(os.dup(sys.stdout.fileno()),"wb",buffering=0)
    os.dup2(sys.stderr.fileno(),sys.stdout.fileno())
    sys.stdout=sys.stderr
    inp=sys.stdin.buffer
    if len(sys.argv)!=5:return 2
    mode=sys.argv[1];first=sys.argv[2];second=sys.argv[3];third=sys.argv[4]
    if mode=="asr":
        engine=load_engine(Path(first),third)
        lang=second
        def run(data):
            if not 2<=len(data)<=480000 or len(data)%2:raise ValueError("invalid PCM")
            return recognize(engine,data,lang).encode("utf-8")
    elif mode=="tts":
        first=Path(first);second=Path(second)
        voices=[local_piper(first)]
        voices.append(voices[0] if first==second else local_piper(second))
        def run(data):
            if len(data)<2 or len(data)>2049 or data[0]>1:raise ValueError("invalid TTS input")
            text=data[1:].decode("utf-8",errors="strict")
            if not text.strip() or len(text)>512:raise ValueError("invalid TTS text")
            buf=BoundedWav()
            with wave.open(buf,"wb") as wav:voices[data[0]].synthesize_wav(text,wav)
            return buf.getvalue()
    else:return 2
    write_frame(out,b"ready",16)
    while True:
        try:data=read_frame(inp,MAX_REQUEST)
        except EOFError:return 0
        try:
            response=run(data)
            write_frame(out,b"\x00"+response,MAX_RESPONSE)
        except Exception:
            # Never emit user audio, transcripts or backend error details in logs.
            write_frame(out,b"\x01",MAX_RESPONSE)
            return 2


if __name__=="__main__":
    try:sys.exit(main())
    except Exception:sys.exit(2)
