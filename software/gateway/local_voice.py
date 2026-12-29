"""Owner-selected local speech adapters; no inference service fallback or model downloads.

ASR/TTS transport is independent of the planner/model provider. Local subprocesses
receive bounded audio/text via temp files or stdin, never command fragments.
"""
from array import array
import io
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

MAX_ASR_BYTES = 15 * 24000 * 2 + 4096
MAX_TTS_PCM = 45 * 24000 * 2
MAX_OUTPUT_WAV = 45 * 48000 * 2 + 4096
MAX_TEXT_BYTES = 4 * 4096
LANGUAGE = re.compile(r"^(auto|[a-z]{2,3})$")
VOICE = re.compile(r"^[A-Za-z0-9_+-]{1,32}$")
WORKER = Path(__file__).with_name("local_voice_worker.py").absolute()
RESIDENT_WORKER = Path(__file__).with_name("local_voice_resident_worker.py").absolute()
if __package__:
    from .local_voice_resident import ResidentVoice
else:
    from local_voice_resident import ResidentVoice


def _local_file(path, label):
    if not path:
        raise ValueError(f"{label} is required for the selected local voice provider")
    p = Path(path).expanduser().absolute()
    if not p.is_file() or not p.stat().st_size:
        raise ValueError(f"{label} must be a nonempty existing local file")
    return p


def _exe(path, default, label):
    # Keep executable symlinks (especially Python venv launchers) rather than
    # resolving them to system Python and losing the isolated runtime packages.
    value = path or shutil.which(default)
    if not value:
        raise ValueError(f"{label} executable not found")
    if not os.path.isabs(value):
        value = shutil.which(value) or value
    p = _local_file(value, label)
    if os.name != "nt" and not os.access(p, os.X_OK):
        raise ValueError(f"{label} must be executable")
    return p


def child_environment(cwd):
    """Pass OS loader settings only, not gateway/LLM tokens or proxy settings."""
    keep = ("PATH", "SYSTEMROOT", "SystemRoot", "WINDIR", "COMSPEC",
            "PATHEXT", "LD_LIBRARY_PATH")
    env = {key: os.environ[key] for key in keep if key in os.environ}
    env.update({
        "HOME": str(cwd), "USERPROFILE": str(cwd), "TEMP": str(cwd),
        "TMP": str(cwd), "TMPDIR": str(cwd), "XDG_CACHE_HOME": str(cwd),
        "HF_HOME": str(cwd), "HUGGINGFACE_HUB_CACHE": str(cwd),
        "HF_HUB_OFFLINE": "1", "TRANSFORMERS_OFFLINE": "1",
        "HF_DATASETS_OFFLINE": "1", "HF_HUB_DISABLE_TELEMETRY": "1",
        "ORT_DISABLE_TELEMETRY": "1", "DO_NOT_TRACK": "1",
        "PYTHONUTF8": "1", "PYTHONNOUSERSITE": "1",
        "LC_ALL": "C.UTF-8", "OMP_NUM_THREADS": "2",
    })
    return env


def _run(argv, *, cwd, stdin=b"", timeout=25):
    try:
        subprocess.run([str(x) for x in argv], input=stdin, cwd=cwd,
                       env=child_environment(cwd), timeout=timeout, shell=False,
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except (subprocess.SubprocessError, OSError):
        # Don't include private input text, command line or engine logs in errors.
        raise ValueError("local_voice_failed") from None


def _bounded_file(path, maximum):
    # Newly generated private output, not a remotely supplied path.
    try:
        if not path.is_file() or path.is_symlink() or path.stat().st_size > maximum:
            raise ValueError("invalid local voice output")
        with path.open("rb") as file:
            value = file.read(maximum + 1)
        if len(value) > maximum:
            raise ValueError("oversized local voice output")
        return value
    except OSError:
        raise ValueError("missing local voice output") from None


def _decode_wav(raw, *, rates, max_seconds, max_bytes):
    if (not isinstance(raw, bytes) or not 44 <= len(raw) <= max_bytes
            or raw[:4] != b"RIFF" or raw[8:12] != b"WAVE"
            or struct.unpack_from("<I", raw, 4)[0] != len(raw) - 8):
        raise ValueError("invalid local WAV")
    try:
        with wave.open(io.BytesIO(raw), "rb") as source:
            rate, frames = source.getframerate(), source.getnframes()
            if (source.getnchannels() != 1 or source.getsampwidth() != 2
                    or source.getcomptype() != "NONE" or not rates(rate)
                    or not 1 <= frames <= rate * max_seconds):
                raise ValueError("unsupported local WAV")
            data = source.readframes(frames)
            if len(data) != frames * 2:
                raise ValueError("incomplete local WAV")
            return data, rate, frames
    except (wave.Error, EOFError, struct.error):
        raise ValueError("invalid local WAV") from None


def _wav(pcm, rate):
    with io.BytesIO() as result:
        with wave.open(result, "wb") as out:
            out.setnchannels(1)
            out.setsampwidth(2)
            out.setframerate(rate)
            out.writeframes(pcm)
        return result.getvalue()


def _samples(pcm):
    values = array("h")
    values.frombytes(pcm)
    if sys.byteorder != "little":
        values.byteswap()
    return values


def _resample(pcm, current_rate, new_rate):
    """Bounded dependency-free PCM16 resampling for short voice-band audio.

    The 24 kHz -> 16 kHz ASR path uses a simple three-point low-pass before
    interpolation. TTS accepts common 16-48 kHz native mono formats and always
    emits the firmware's canonical 24 kHz format.
    """
    if current_rate == new_rate:
        return pcm
    values = _samples(pcm)
    n = len(values)
    if current_rate > new_rate and n > 2:
        values = array("h", ((values[max(i-1, 0)] + values[i]*2 + values[min(i+1, n-1)])//4
                             for i in range(n)))
    output = array("h")
    total = max(1, round(n * new_rate / current_rate))
    for i in range(total):
        pos, remainder = divmod(i * current_rate, new_rate)
        pos = min(pos, n-1)
        other = min(pos+1, n-1)
        output.append(round((values[pos]*(new_rate-remainder) + values[other]*remainder)/new_rate))
    if sys.byteorder != "little":
        output.byteswap()
    return output.tobytes()


def _plain_transcript(raw):
    text = raw.decode("utf-8", errors="strict").strip()
    if len(text) > 4096 or any(ord(c) < 32 and c not in "\t\r\n" for c in text):
        raise ValueError("invalid transcript")
    return text


class LocalASR:
    def __init__(self, mode, executable, model, language="auto", device="cpu", runner=_run, *, resident=False):
        if mode not in ("whispercpp", "faster-whisper"):
            raise ValueError("invalid local ASR mode")
        if not isinstance(language, str) or not LANGUAGE.fullmatch(language):
            raise ValueError("invalid RIO_ASR_LANGUAGE")
        if device not in ("cpu", "cuda"):
            raise ValueError("RIO_ASR_DEVICE must be cpu or cuda")
        self.mode = mode
        self.executable = _exe(executable, "whisper-cli" if mode == "whispercpp" else sys.executable,
                               "RIO_ASR_BIN")
        self.language = language
        self.device = device
        self.runner = runner
        self.resident = None
        if resident and mode!="faster-whisper":raise ValueError("resident ASR requires faster-whisper")
        if mode == "whispercpp":
            self.model = _local_file(model, "RIO_ASR_MODEL")
        else:
            if not model:
                raise ValueError("RIO_ASR_MODEL is required")
            self.model = Path(model).expanduser().absolute()
            if not self.model.is_dir():
                raise ValueError("faster-whisper requires a local CTranslate2 model directory")
            # A missing tokenizer can make upstream fall back to Hub resolution.
            for name in ("model.bin", "config.json", "tokenizer.json"):
                _local_file(self.model / name, "faster-whisper model file")
        if resident:
            self.resident=ResidentVoice([self.executable,RESIDENT_WORKER,"asr",self.model,self.language,self.device],child_environment)

    def prewarm(self):
        if self.resident:self.resident.prewarm()

    def close(self):
        if self.resident:self.resident.close()


    def __call__(self, raw):
        pcm, rate, frames = _decode_wav(raw, rates=lambda n:n in (16000, 24000),
                                       max_seconds=15, max_bytes=MAX_ASR_BYTES)
        duration = round(frames*1000/rate)
        # Exact digital silence doesn't need a model (and can produce hallucinations).
        if not any(pcm):
            return {"ok": True, "text": "", "duration_ms": duration}
        if self.resident:
            text=_plain_transcript(self.resident(_resample(pcm,rate,16000)))
            return {"ok":True,"text":text,"duration_ms":duration}
        with tempfile.TemporaryDirectory(prefix="rios-asr-") as temp:
            folder = Path(temp)
            source = folder / "request.wav"
            prepared=_wav(_resample(pcm,rate,16000),16000)
            # The private file must actually contain the intended normalized
            # samples before the recognizer can be invoked.
            if source.write_bytes(prepared)!=len(prepared) or _bounded_file(source,MAX_ASR_BYTES)!=prepared:
                raise ValueError("local ASR input verification failed")
            output = folder / "transcript.txt"
            if self.mode == "whispercpp":
                argv = [self.executable, "-m", self.model, "-f", source,
                        "-l", self.language, "-t", "2", "-nt", "-otxt", "-of",
                        output.with_suffix("")]
            else:
                argv = [self.executable, WORKER, self.model, source, output, self.language, self.device]
            self.runner(argv, cwd=folder, timeout=25)
            text = _plain_transcript(_bounded_file(output, MAX_TEXT_BYTES))
        return {"ok": True, "text": text, "duration_ms": duration}


class LocalTTS:
    def __init__(self, mode, executable, model=None, tide_model=None, voice="cmn",
                 tide_voice=None, runner=_run, *, resident=False, python=None):
        if mode not in ("piper", "espeak"):
            raise ValueError("invalid local TTS mode")
        self.mode = mode
        self.runner = runner
        self.executable = _exe(executable, "piper" if mode == "piper" else "espeak-ng", "RIO_TTS_BIN")
        self.resident=None
        if resident and mode!="piper":raise ValueError("resident TTS requires Piper")
        if mode == "piper":
            main = self._piper_model(model)
            alt = self._piper_model(tide_model) if tide_model else main
            self.voices = {"stella": main, "tide": alt}
            if resident:
                py=_exe(python,sys.executable,"RIO_TTS_PYTHON")
                self.resident=ResidentVoice([py,RESIDENT_WORKER,"tts",main[0],alt[0],"unused"],child_environment)
        else:
            if not isinstance(voice, str) or not VOICE.fullmatch(voice):
                raise ValueError("invalid RIO_TTS_VOICE")
            tide_voice = tide_voice or voice
            if not isinstance(tide_voice, str) or not VOICE.fullmatch(tide_voice):
                raise ValueError("invalid RIO_TTS_TIDE_VOICE")
            self.voices = {"stella": voice, "tide": tide_voice}

    def prewarm(self):
        if self.resident:self.resident.prewarm()

    def close(self):
        if self.resident:self.resident.close()

    @staticmethod
    def _piper_model(model):
        model = _local_file(model, "RIO_TTS_MODEL")
        if model.suffix.lower() != ".onnx":
            raise ValueError("Piper model must be a local .onnx file")
        config = _local_file(Path(str(model) + ".json"), "Piper model config")
        try:
            metadata = json.loads(_bounded_file(config, 1024 * 1024))
        except (TypeError, ValueError):
            raise ValueError("invalid Piper model config") from None
        # New pinyin/G2P phonemizers can fetch extra assets. Until a pinned
        # offline asset manifest is supported, allow only self-contained models.
        if not isinstance(metadata, dict) or metadata.get("phoneme_type") not in ("espeak", "text"):
            raise ValueError("Piper local mode requires espeak/text phonemes; use espeak-ng for other voices")
        return model, config

    def __call__(self, text, voice, fmt):
        if (not isinstance(text, str) or not text.strip() or len(text) > 512
                or voice not in self.voices or fmt not in ("wav", "pcm")
                or any(ord(c) < 32 and c not in "\t\r\n" for c in text)):
            raise ValueError("invalid local speech request")
        # Text is data on stdin, never parsed as CLI flags; collapse line breaks
        # because Piper treats each line as an utterance in some releases.
        speech = " ".join(text.split()).encode("utf-8") + b"\n"
        if self.resident:
            data=self.resident(bytes([0 if voice=="stella" else 1])+speech.rstrip(b"\n"))
            pcm,rate,_=_decode_wav(data,rates=lambda n:16000<=n<=48000,max_seconds=45,max_bytes=MAX_OUTPUT_WAV)
            pcm=_resample(pcm,rate,24000)
            if not pcm or len(pcm)>MAX_TTS_PCM:raise ValueError("local speech exceeds firmware limit")
            return _wav(pcm,24000) if fmt=="wav" else pcm
        with tempfile.TemporaryDirectory(prefix="rios-tts-") as temp:
            folder = Path(temp)
            output = folder / "speech.wav"
            if self.mode == "piper":
                model, config = self.voices[voice]
                argv = [self.executable, "-m", model, "-c", config, "-f", output]
            else:
                argv = [self.executable, "-v", self.voices[voice], "-s", "170", "--stdin", "-w", output]
            self.runner(argv, cwd=folder, stdin=speech, timeout=25)
            pcm, rate, _ = _decode_wav(_bounded_file(output, MAX_OUTPUT_WAV),
                                       rates=lambda n:16000 <= n <= 48000,
                                       max_seconds=45, max_bytes=MAX_OUTPUT_WAV)
            pcm = _resample(pcm, rate, 24000)
        if not pcm or len(pcm) > MAX_TTS_PCM:
            raise ValueError("local speech exceeds firmware limit")
        return _wav(pcm, 24000) if fmt == "wav" else pcm


class VoiceRouter:
    """Local mode never falls through to a paid provider, even on error."""
    def __init__(self, asr_mode="disabled", tts_mode="disabled", asr=None, tts=None):
        self.modes = {"asr": asr_mode, "tts": tts_mode}
        self.locals = {"asr": asr, "tts": tts}

    def prewarm(self):
        for local in self.locals.values():
            if callable(getattr(local,"prewarm",None)):local.prewarm()

    def close(self):
        for local in self.locals.values():
            if callable(getattr(local,"close",None)):local.close()

    def callback(self, operation, cloud):
        mode = self.modes.get(operation, "disabled")
        if mode == "deepseek":
            callback = getattr(cloud, operation, None)
            return callback if getattr(cloud, "endpoint", "") and callable(callback) else None
        callback = self.locals.get(operation)
        return callback if mode != "disabled" and callable(callback) else None


def voice_from_environment(environ=None, runner=_run):
    env = os.environ if environ is None else environ
    asr_mode = env.get("RIO_ASR_PROVIDER", "disabled").lower()
    tts_mode = env.get("RIO_TTS_PROVIDER", "disabled").lower()
    if asr_mode not in ("disabled", "deepseek", "whispercpp", "faster-whisper"):
        raise ValueError("invalid RIO_ASR_PROVIDER")
    if tts_mode not in ("disabled", "deepseek", "piper", "espeak"):
        raise ValueError("invalid RIO_TTS_PROVIDER")
    def flag(name):
        value=env.get(name,"0")
        if value not in ("0","1"):raise ValueError("invalid "+name)
        return value=="1"
    asr_resident=flag("RIO_ASR_RESIDENT")
    tts_resident=flag("RIO_TTS_RESIDENT")
    prewarm=flag("RIO_VOICE_PREWARM")
    if asr_resident and asr_mode!="faster-whisper":raise ValueError("resident ASR requires faster-whisper")
    if tts_resident and tts_mode!="piper":raise ValueError("resident TTS requires Piper")
    asr = None
    tts = None
    if asr_mode in ("whispercpp", "faster-whisper"):
        asr = LocalASR(asr_mode, env.get("RIO_ASR_BIN"), env.get("RIO_ASR_MODEL"),
                       env.get("RIO_ASR_LANGUAGE", "auto"), env.get("RIO_ASR_DEVICE", "cpu"), runner, resident=asr_resident)
    if tts_mode in ("piper", "espeak"):
        tts = LocalTTS(tts_mode, env.get("RIO_TTS_BIN"), env.get("RIO_TTS_MODEL"),
                       env.get("RIO_TTS_TIDE_MODEL"), env.get("RIO_TTS_VOICE", "cmn"),
                       env.get("RIO_TTS_TIDE_VOICE"), runner, resident=tts_resident, python=env.get("RIO_TTS_PYTHON"))
    router=VoiceRouter(asr_mode,tts_mode,asr,tts)
    if prewarm:
        try:router.prewarm()
        except BaseException:
            router.close()
            raise
    return router
