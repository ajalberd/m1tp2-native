"""New crew voice lines in the voices of the game's own gunner and commander. See docs/VOICE_LINES.md.

  python tools/make_voice.py --speaker gunner burning="He's burning!"

Run it with the Python of a dots.tts checkout. Every take goes to build/voice/<name>/, best one first in the
list. Nothing is copied into assets or the game.
"""
import argparse
import os
import re
import shutil
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
# Stock clips (Game\speech) that sample each voice, with the exact words spoken. Words of one tone, no long reports.
VOICES = {
    "gunner": [("V3013", "Right front!"), ("V3014", "Right flank!"), ("V3015", "Right rear!"), ("V3016", "Direct rear!"),
               ("V3017", "Left rear!"), ("V3017B", "Left flank!"), ("V3017C", "Left front!"), ("V3018", "Load"),
               ("V3019", "Staff!"), ("V3019B", "MPAT!"), ("V3019C", "HEAT!"), ("V3019D", "Sabot!"),
               ("V3020", "GPS out! Switching to auxiliary sight!"), ("V3021", "Thermal out!"),
               ("V3022", "Computer out! Switching to manual mode!"), ("V3023", "Laser damaged! Estimating range!")],
    "commander": [("V4001", "Gunner!"), ("V4013", "Sabot!"), ("V4014", "Heat!"), ("V4007", "Tank!"), ("V4017", "Traverse"),
                  ("V4018", "right!"), ("V4019", "Left!"), ("V4012", "Fire!"), ("V4011C", "Designate!"),
                  ("V4016C", "Cease fire!"), ("V4016D", "Take over!"), ("V4020", "Viewer hit!"),
                  ("V4021", "I'm buttoning up!"), ("V4022", "I'm popping the hatch!"), ("V4023", "Bail out!")],
    "driver": [("V1001", "Moving out."), ("V1002", "Approaching checkpoint."), ("V1003", "Track hit!"),
               ("V1004", "They hit the engine!"), ("V1005", "We're not going anywhere."), ("V1006", "Going hull down.")],
}
REF_RATE = 22050


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("lines", nargs="+", metavar='name="Words!"', help="file name without .wav, and what to say")
    p.add_argument("--speaker", choices=VOICES, required=True)
    p.add_argument("--takes", type=int, default=6, help="takes for each line, about 9 s each (default 6)")
    p.add_argument("--seed", type=int, default=1000, help="first seed; change it for a new set of takes")
    p.add_argument("--game", default=os.environ.get("M1TP2_GAME", r"D:\GOG Games\M1 Tank Platoon II"))
    p.add_argument("--tts", default=os.environ.get("DOTS_TTS"), help="dots.tts checkout (or DOTS_TTS)")
    p.add_argument("--model", default=os.environ.get("DOTS_TTS_MODEL"), help="dots.tts-soar model folder (or DOTS_TTS_MODEL)")
    p.add_argument("--out", type=Path, default=REPO / "build" / "voice")
    args = p.parse_args()
    if not args.tts or not args.model:
        p.error("set --tts and --model, or DOTS_TTS and DOTS_TTS_MODEL")
    lines = []
    for item in args.lines:
        name, _, text = item.partition("=")
        if not re.fullmatch(r"[a-z0-9_]+", name) or not text:
            p.error(f'expected name="Words!", got {item!r}')
        lines.append((name, text))

    sys.path.insert(0, str(Path(args.tts) / "src"))
    import librosa
    import numpy as np
    import soundfile as sf
    import torch
    from loguru import logger
    from scipy.signal import butter, resample_poly, sosfiltfilt
    from transformers import pipeline
    logger.remove()
    from dots_tts.runtime import DotsTtsRuntime

    def ends(a, rate):
        n = min(int(rate * .005), len(a) // 4)
        a[:n] *= np.linspace(0, 1, n)
        a[-n:] *= np.linspace(1, 0, n)
        return a

    def clip(name):
        a, rate = sf.read(Path(args.game) / "Game" / "speech" / f"{name}.wav", dtype="float32")
        a = resample_poly(a - a.mean(), REF_RATE, rate).astype(np.float32)
        return ends(librosa.effects.trim(a, top_db=30)[0].copy(), REF_RATE)

    def intercom(a, rate):  # 300 Hz to 3.4 kHz, soft clipping, peak at 0.85
        y = sosfiltfilt(butter(4, [300, 3400], btype="bandpass", fs=rate, output="sos"), a.astype(np.float64))
        loud = np.where(np.abs(y) > np.abs(y).max() * .025)[0]
        y = y[max(0, loud[0] - int(rate * .03)):loud[-1] + int(rate * .08)]
        y = np.tanh(y / np.sqrt(np.mean(y * y)) * .45)
        return ends(y * (.85 / np.abs(y).max()), rate).astype(np.float32)

    args.out.mkdir(parents=True, exist_ok=True)
    sample = args.out / f"{args.speaker}_reference.wav"
    ref = np.concatenate([x for name, _ in VOICES[args.speaker] for x in (clip(name), np.zeros(REF_RATE // 4, np.float32))])
    ref *= .9 / np.abs(ref).max()
    sf.write(sample, ref, REF_RATE, subtype="PCM_16")
    said = " ".join(text for _, text in VOICES[args.speaker])

    tts = DotsTtsRuntime.from_pretrained(args.model, precision="bfloat16")
    asr = pipeline("automatic-speech-recognition", model="openai/whisper-small.en", device=0, torch_dtype=torch.float16)
    speaker = next(m for n, m in tts.model.named_modules() if n.endswith("xvector_extractor"))

    def voice(a, rate):
        a = librosa.resample(a, orig_sr=rate, target_sr=speaker.sample_rate)
        a = np.tile(a, int(np.ceil(speaker.sample_rate * 2 / len(a))))
        with torch.no_grad():
            return torch.nn.functional.normalize(speaker(torch.tensor(a)[None].to("cuda")).float().flatten(), dim=0)

    target = voice(ref, REF_RATE)
    plain = lambda s: re.sub("[^a-z]", "", s.lower())
    for name, text in lines:
        folder = args.out / name
        folder.mkdir(exist_ok=True)
        takes = []
        for seed in range(args.seed, args.seed + args.takes):
            torch.manual_seed(seed)
            torch.cuda.manual_seed_all(seed)
            got = tts.generate(text=text, prompt_audio_path=str(sample), prompt_text=said, num_steps=32, guidance_scale=1.2)
            rate = int(got["sample_rate"])
            a = librosa.effects.trim(got["audio"].float().cpu().squeeze().numpy(), top_db=35)[0]
            if len(a) < rate * .12:
                continue
            a = intercom(a, rate)
            path = folder / f"{name}_{seed}.wav"
            sf.write(path, a, rate, subtype="PCM_16")
            heard = asr({"raw": librosa.resample(a, orig_sr=rate, target_sr=16000), "sampling_rate": 16000})["text"].strip()
            takes.append((plain(heard) == plain(text), float(voice(a, rate) @ target), len(a) / rate, heard, path))
        takes.sort(key=lambda t: t[:2], reverse=True)
        print(f"\n{name}: {text}")
        for ok, alike, length, heard, path in takes:
            print(f"  {'words ok ' if ok else 'WRONG    '} voice {alike:.2f}  {length:.2f} s  heard {heard!r}  {path}")
        if takes and takes[0][0]:
            shutil.copy(takes[0][4], args.out / f"{name}.wav")
            print(f"  best take: {args.out / f'{name}.wav'}")


if __name__ == "__main__":
    main()
