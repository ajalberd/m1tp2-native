# Crew voice lines

How to add a line for the gunner, the commander or the driver. The spotter calls ("Gunner, sabot, tank", "Identified",
"Steady", "Target, cease fire") use two sources:

| Source | Where | Named in the code as |
|---|---|---|
| The game's own recordings, joined together | `Game\speech\V*.wav` | `"V4017+V4019"` |
| New lines in a cloned voice | `assets/voice/*.wav`, installed to `Sound\tc_spotter\` | `"burning.wav"` |

## 1. Look for a real recording first

`Game\speech\PHRASE.txt` lists every clip and its words, one `FILE:` row each. The first digit is the speaker:
`V1` driver, `V2` loader, `V3` gunner, `V4` commander, `V5` and up radio voices. If the words are there, join the
clips with `+` and skip to step 4. Join clips of one speaker only: with no gap between them, two voices sound like a mistake. The player trims the silence between them and sets the level.

## 2. Generate takes

`tools/make_voice.py` does the whole job:

1. It joins about 15 short stock clips of the speaker into one reference recording (22 kHz, quarter-second gaps).
   The exact words of that recording go to the model with it.
2. The [dots.tts](https://github.com/studio-dots-ai/dots.tts) model (`dots.tts-soar` weights) says the new line in that
   voice, once per seed.
3. Each take gets the intercom sound: 300 Hz to 3.4 kHz, soft clipping, peak at 0.85.
4. Whisper (`openai/whisper-small.en`) writes down what it hears. The model's own speaker encoder scores how close the
   voice is to the reference.
5. Takes with the right words come first, then the closest voice. Whisper writes numbers as digits, so a line with
   "fifty" is marked WRONG even when it is right: read what it heard.

It needs an NVIDIA card with about 8 GB free, a dots.tts checkout with its Python environment (plus `librosa`,
`soundfile`, `scipy` and `transformers`), the model weights and an installed game.

```bash
export DOTS_TTS=/path/to/dots.tts DOTS_TTS_MODEL=/path/to/dots.tts-soar
"$DOTS_TTS/.venv/Scripts/python.exe" tools/make_voice.py --speaker gunner \
    burning="He's burning!" --takes 6
```

Loading takes about 30 s and each take about 9 s. `--game` or `M1TP2_GAME` points to the game if it is elsewhere.
Set `HF_HUB_OFFLINE=1` once Whisper has been downloaded.

## 3. Listen and choose

Takes are in `build/voice/<name>/`. The scores only rank them. Listen for the tone, a clean start and a clean end.
One or two words with an exclamation mark work best. A voice score of 0.3 to 0.5 is normal for so short a clip. Use
`--seed 2000` for a new set. Copy the chosen take to `assets/voice/<name>.wav` (48 kHz, 16 bit, mono).

## 4. Put it in the game

1. `src/tc_spotter.h`: add a `Cue`, its text in `cueLabel()` and its clip in `cueClip()`.
2. `src/realistic_sight.cpp`: decide when it is said. Wait for `Voice::Idle` so that it does not talk over the crew,
   and call `noteSpoken()` afterwards.
3. `package_release.ps1`: add the name to `$voices`. That puts it in the installer and the portable ZIP. Add it to
   `removeFiles` in `src/installer_gui.c` too, so that it is uninstalled.
4. To try it at once, copy the file to `<game>\Sound\tc_spotter\`. The log shows
   `[SPOTTER] Voice line <name>: loaded`. A missing file is silent.

## Lines made so far

| File | Speaker | Words |
|---|---|---|
| `steady.wav`, `on.wav`, `over.wav`, `short.wav` | commander | Steady! On! Over! Short! |
| `burning.wav` | gunner | He's burning! |
| `my_call.wav` | commander | My call on the fifty! (`J`, automatic) |
| `tc_hit.wav` | gunner | Commander's hit! |
| `incoming.wav` | commander | Incoming! (shells close by, he lowers the lid) |
| `target_cease.wav` | commander | Target! Cease fire! |
| `gunner_down.wav`, `i_have_gun.wav` | commander | Gunner's down! I've got the gun! |
| `driver_down.wav`, `cant_move.wav`, `loader_down.wav` | commander | Driver's down! We can't move! Loader's down! |
| `driver_down_g.wav`, `loader_down_g.wav` | gunner | Driver's down! Loader's down! (when the commander is dead) |
| `turret_dead.wav` | driver | Gunner and commander down! Turret's dead! |

`src/crew_loss.h` decides who reports a dead crewman, for both sides.
