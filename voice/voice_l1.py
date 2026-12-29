"""Speech -> Whisper (fine-tuned) -> existing Layer 1. Only whole, recognised sentences reach Layer 1; nothing is executed."""
import argparse, json, os, subprocess, sys
import numpy as np, torch
from transformers import WhisperForConditionalGeneration, WhisperProcessor
from translate import translate

def load(model_dir, repo):
    sys.path.insert(0, os.path.join(repo, "CNL-Normalizer-main"))
    from cfr_builder.pipeline import build_cfr_from_command
    return WhisperProcessor.from_pretrained(model_dir), WhisperForConditionalGeneration.from_pretrained(model_dir).eval(), build_cfr_from_command

def audio(src):   # any format ffmpeg reads -> 16 kHz mono
    data = src if isinstance(src, bytes) else open(src, "rb").read()
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", "pipe:0", "-f", "f32le", "-ac", "1", "-ar", "16000", "pipe:1"],
                         input=data, capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.float32).copy()

def transcribe(proc, model, clips):
    x = proc(clips, sampling_rate=16000, return_tensors="pt").input_features
    with torch.no_grad():
        ids = model.generate(x, language="en", task="transcribe")
    return [t.strip() for t in proc.batch_decode(ids, skip_special_tokens=True)]

def layer1(build, text):
    command = translate(text)
    if command is None:
        return {"status": "REJECTED", "reason": "Not a supported voice command"}
    try:
        return {"status": "ACCEPTED", "command": command, "cfr": build(command)}
    except Exception as e:
        return {"status": "REJECTED", "command": command, "reason": f"{type(e).__name__}: {e}"}

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("audio", nargs="+"); ap.add_argument("--model", required=True); ap.add_argument("--repo", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    a = ap.parse_args()
    proc, model, build = load(a.model, a.repo)
    for f in a.audio:
        heard = transcribe(proc, model, [audio(f)])[0]
        r = layer1(build, heard)
        print(json.dumps({"file": f, "heard": heard, **r, "needs_confirmation": r["status"] == "ACCEPTED"}, indent=2))
