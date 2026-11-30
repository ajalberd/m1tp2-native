"""Stitch M1TP2 speech clips into a preview WAV of a whole PHRASE.txt phrase.

PHRASE.txt format:
  PHRASE: <id> <tok> <tok> ... EOF   tok = file number, or "VAR <base>" = file (base + arg)
  FILE: <num> <wavname> <duration cs> <label...>

Args are consumed left to right, one per VAR token, 0-based (VAR 148 + 0 = "red").

Usage:
  python phrase_preview.py --game "D:/GOG Games/M1 Tank Platoon II" --out previews        (V5 presets)
  python phrase_preview.py --game ... --out previews --phrase 39 --args 0,0,1,0,1          (custom)
"""
import argparse
import os
import re
import sys
import wave

OUT_RATE = 11025

# Unused platoon-net (V5) phrases. Args: addressee callsign, sender callsign, sender vehicle #, ...
V5_PRESETS = [
    (37, [0, 0, 1, 0],             "spotrep_enemy_armor"),
    (38, [0, 0, 1, 0],             "shellrep_he"),
    (39, [0, 0, 1, 0, 1],          "contact_armor_right_front"),
    (40, [0, 0],                   "frago_received_wilco"),
    (41, [0, 0, 1, 0, 0, 2],       "heavy_fire_two_vehicles"),
    (42, [0, 0, 1, 0, 0, 2, 3],    "heavy_fire_three_vehicles"),
    (43, [0, 0, 1, 0, 0, 2, 1],    "casrep_two_destroyed"),
    (44, [0, 0, 1, 0, 0, 2, 3, 0], "casrep_three_damaged"),
    (45, [0, 0, 1],                "cease_fire_friendly"),
]


def parse_phrase_file(path):
    phrases, files = {}, {}
    with open(path, encoding="latin-1") as f:
        for line in f:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "PHRASE:":
                toks = parts[2:parts.index("EOF")] if "EOF" in parts else parts[2:]
                phrases[int(parts[1])] = toks
            elif parts[0] == "FILE:" and len(parts) >= 3:
                # Label is free text followed by enum markup like "[AMMO 1", "5 2", "2] 2", "] 4".
                toks = parts[4:]
                for k, t in enumerate(toks):
                    if t.startswith("["):
                        toks = toks[:k]
                        break
                while toks and re.fullmatch(r"\d*\]?", toks[-1]):
                    toks.pop()
                label = " ".join(toks)
                files[int(parts[1])] = (parts[2], label)
    return phrases, files


def resolve(tokens, args):
    """Turn phrase tokens + args into a list of file numbers."""
    out, it = [], iter(args)
    i = 0
    while i < len(tokens):
        if tokens[i] == "VAR":
            base = int(tokens[i + 1])
            try:
                arg = next(it)
            except StopIteration:
                sys.exit(f"not enough args (VAR {base} has none)")
            out.append(base + arg)
            i += 2
        else:
            out.append(int(tokens[i]))
            i += 1
    return out


def read_clip(speech_dir, name):
    # Case-insensitive lookup (PHRASE.txt mixes V5043 / v5043, .Wav / .WAV).
    want = name.lower() + ".wav"
    for f in os.listdir(speech_dir):
        if f.lower() == want:
            break
    else:
        raise FileNotFoundError(name)
    with wave.open(os.path.join(speech_dir, f)) as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 1:
            raise ValueError(f"{f}: expected 8-bit mono")
        data = w.readframes(w.getnframes())
        rate = w.getframerate()
    if rate != OUT_RATE:
        if rate % OUT_RATE:
            raise ValueError(f"{f}: unsupported rate {rate}")
        data = data[:: rate // OUT_RATE]
    return data


def build(speech_dir, phrases, files, phrase_id, args, out_path):
    nums = resolve(phrases[phrase_id], args)
    pcm = b"".join(read_clip(speech_dir, files[n][0]) for n in nums)
    with wave.open(out_path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(1)
        w.setframerate(OUT_RATE)
        w.writeframes(pcm)
    words = [files[n][1] or files[n][0] for n in nums]
    return nums, words, len(pcm) / OUT_RATE


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True, help="M1TP2 install folder")
    ap.add_argument("--out", required=True)
    ap.add_argument("--phrase", type=int)
    ap.add_argument("--args", default="")
    a = ap.parse_args()

    speech = os.path.join(a.game, "Game", "speech")
    phrases, files = parse_phrase_file(os.path.join(speech, "PHRASE.txt"))
    os.makedirs(a.out, exist_ok=True)

    if a.phrase is not None:
        args = [int(x) for x in a.args.split(",") if x.strip()]
        jobs = [(a.phrase, args, "custom")]
    else:
        jobs = V5_PRESETS

    index = []
    for pid, args, tag in jobs:
        name = f"phrase{pid:02d}_{tag}.wav"
        nums, words, secs = build(speech, phrases, files, pid, args, os.path.join(a.out, name))
        clips = " ".join(files[n][0] for n in nums)
        line = f"{name}  ({secs:.1f}s)\n  {' | '.join(words)}\n  clips: {clips}\n"
        print(line)
        index.append(line)
    with open(os.path.join(a.out, "index.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(index))


if __name__ == "__main__":
    main()
