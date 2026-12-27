"""Isolated faster-whisper worker. Only explicit existing model dirs are allowed."""
import os
from pathlib import Path
import sys
import wave

# Also enforced when invoked directly, before importing the ML backend.
os.environ.update(HF_HUB_OFFLINE="1", TRANSFORMERS_OFFLINE="1",
                  HF_HUB_DISABLE_TELEMETRY="1", ORT_DISABLE_TELEMETRY="1",
                  DO_NOT_TRACK="1")


def load_engine(model,device):
    if (not model.is_dir() or device not in ("cpu","cuda")
            or any(not (model/name).is_file() for name in ("model.bin","config.json","tokenizer.json"))):
        raise ValueError("missing local model")
    from faster_whisper import WhisperModel
    return WhisperModel(str(model),device=device,
                          compute_type="int8" if device=="cpu" else "float16",
                          cpu_threads=2,num_workers=1,local_files_only=True)


def recognize(engine,raw,language):
    import numpy as np
    samples=np.frombuffer(raw,dtype="<i2").astype(np.float32)/32768.0
    segments,_=engine.transcribe(samples,language=None if language=="auto" else language,
        beam_size=1,condition_on_previous_text=False,vad_filter=True)
    parts=[]
    total=0
    for segment in segments:
        text=segment.text
        total+=len(text)
        if total>4096:raise ValueError("transcript too long")
        parts.append(text)
    return "".join(parts).strip()


def main():
    if len(sys.argv)!=6:return 2
    model,source,output=map(Path,sys.argv[1:4])
    language,device=sys.argv[4:]
    with wave.open(str(source),"rb") as audio:
        frames=audio.getnframes()
        if (audio.getframerate()!=16000 or audio.getnchannels()!=1
                or audio.getsampwidth()!=2 or audio.getcomptype()!="NONE"
                or not 1<=frames<=240000):return 2
        raw=audio.readframes(frames)
        if len(raw)!=frames*2:return 2
    engine=load_engine(model,device)
    output.write_text(recognize(engine,raw,language),encoding="utf-8")
    return 0


if __name__=="__main__":
    try:sys.exit(main())
    except Exception:sys.exit(2)
