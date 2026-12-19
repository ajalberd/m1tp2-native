# M1TP2 weapon research

The [stock report](stock/report.html) and [stock intervals](stock/intervals.csv) preserve the v1.2 damage results used for comparison. All three studies use the enhanced Combat AI weapon tables, including the 125 mm ammunition adjustments. Keep this baseline unchanged. The original analysis counted 16,777,216 native RNG states, with [26 direct and splash hits](stock/live_checks.csv) and [46,560 native branch checks](stock/engine_checks.json).

The [original Enhanced Damage report](enhanced/report.html), [model](enhanced/model.json) and [25 live checks](enhanced/live_checks.csv) are the frozen v1 baseline. The local archive `build/weapon-enhanced-v1-frozen.zip` includes the original grid and inputs. Its SHA-256 is `d7e608a4728366897de3b1703c5a739ca726455bceaffa9fdcb2f5212394d042`. Keep the stock and v1 directories unchanged.

## Enhanced Damage v2

Open the [v2 report](balance-v2/report.html) or inspect the [run metadata](balance-v2/model.json). The interactive report compares v2 with stock. The local archive `build/weapon-balance-v2-research.zip` also includes `baseline_comparison.csv` with matched v1 and v2 results and changes in percentage points for each of the 365,040 grid rows.

Run `python tools/enhanced_effectiveness.py` from the repository root with Python 3.10+, NumPy, pefile and a matching 64-bit MinGW g++. This reads the installed game using the same path and tables as the stock tool. The script checks the game executable hash and Combat AI setting against the preserved model. It writes an interactive report, inclusive integer-metre intervals and a 100 m grid under `build/weapon-balance-v2`. Use `--reuse` when only refreshing the report or checking logs against the same model. Run `python tools/compare_balance.py` with the frozen v1 zip in `build` to regenerate the comparison.

The grid covers 45 opponents in both directions with every listed weapon, including secondary mounts. Each case starts with a direct hit on a fresh target. The enhanced calculation assumes four occupied crew slots, skill 1 on the game's 0–3 scale, and the standard loadout. Crew response includes the current hit's casualties and component mask. Light-vehicle through-shots require both frontal and struck kinetic armor ratings at or below 120. Under that condition, large sabot rounds use 68% of the usual lethal roll threshold and 60% of the usual crew risk. HEAT uses 95% of the lethal threshold. MPAT keeps the full threshold and increases crew risk by 15%, capped at 95%. These choices tune gameplay. Angle is relative to the face of the selected hull or turret zone, which stays fixed. Roof attacks are independent of angle. The primary impact offset is 2.5 m. Both CSVs also include loss probability for 1 m and 4 m offsets.

The counter compiles the game's damage_model.h. For each distinct case it runs the same 262,144 draws using MT19937 seed 20261218 to vary the initial game state and object IDs. Game rolls retain their order and the extra damage rolls use the game state's XOR with the target and mixed projectile IDs. The nominal worst-case sampling margin is about ±0.2 percentage points at 95% confidence per estimate. Estimates across ranges share draws. Fixed sites, the unarmed target, infantry, aircraft and pure blast use the original exact results.

**Vehicle loss** includes immediate destruction, burnout, ammunition cook-off or abandonment. Ignition overlaps these outcomes. A crewless burning vehicle burns out if it would otherwise extinguish the fire or evacuate. The calculation assumes the fire runs to completion, with no later hits, ammo changes or early mission end. A damaged survivor may have lost mobility or firepower. The figures exclude spotting, accuracy, probability of striking a given zone, prior ERA degradation and prior suppression damage.

### Live checks

Run these commands with the enhanced game DLL built. Each worker uses its own training copy.

```powershell
python tools/run_range.py --damage enhanced --live --seconds 57 --enemy t72 --seed 42 --distance 800 --bearing 90 --output build/balance-checks
python tools/run_range.py --damage enhanced --live --seconds 52 --enemy t90 --seed 179 --distance 800 --bearing 90 --output build/balance-checks
python tools/run_range.py --damage enhanced --live --seconds 51 --enemy shilka --seed 983 --count 2 --distance 600 --output build/balance-checks
python tools/run_range.py --damage enhanced --live --fire-test --seconds 12 --seed 120 --interior --snapshot --output build/balance-checks
python tools/enhanced_effectiveness.py --reuse --verify build/balance-checks
```

The v2 sweep matched [25 direct hits](balance-v2/live_checks.csv) across three live sessions. The verifier uses the actual resolved zone, travel, offset, prior wear, seed and logged aspect multiplier. It checks raw and resolved scores, immediate loss, fire type, newly lost crew slots and equipment bits. Aspect is logged to three decimals and can cause rounding discrepancies. These checks cover individual hits. A follow-up hit can change a pending fire outcome.

A live T-72B1 took two penetrations and threw its turret when the first fire reached its deadline. The T-90E trial ended with an Abrams burnout. The Abrams chose MPAT against both Shilkas. A separate scripted fire exercise produced two extinguished fires, a four-survivor evacuation, one burnout and one cook-off. With protection enabled the same exercise started no fires.

### Changes from Enhanced Damage v1

Estimated vehicle loss per direct hit on a square front hull at 1,500 m. Each row uses the same geometry in both runs.

| Abrams round | Target | v1 loss | v2 loss | v1 abandonment | v2 abandonment |
|---|---|---:|---:|---:|---:|
| APFSDS | T-90E | 38.7% | 37.1% | 15.4% | 6.2% |
| APFSDS | T-72B1 | 77.3% | 74.3% | 30.4% | 12.3% |
| APFSDS | BMP-2 | 81.2% | 51.9% | 33.2% | 7.7% |
| HEAT | BMP-2 | 81.2% | 73.8% | 33.2% | 12.2% |
| MPAT | BMP-2 | 81.2% | 78.1% | 33.2% | 13.1% |
| APFSDS | Shilka | 90.8% | 60.0% | 35.6% | 11.6% |

### Aircraft checks

Run `python tools/check_aircraft.py` with Unicorn installed. The check exercises the original x86 damage routine for 16 air units, seven armor zones, both coax rounds, two heavy machine gun rounds, seven travel distances and four RNG seeds. All [12,544 checks](balance-v2/aircraft/engine_checks.json) agreed with the scoring model. The [scores](balance-v2/aircraft/intervals.csv) assume a hit has already occurred. The test bypasses projectile flight and AI target selection.

In v1.2 the SU-25 has kinetic armor 51 in every zone. Even at zero travel both coax rounds peak at 28, below the first damage score of 81 and penetration score of 101. Their maximum blast score is 10. The .50-caliber APHE reaches 98 and can roll component damage. The Mi-8 has armor 10 and no rejection roll. A coax hit at less than 400 m can trigger its destruction roll. The Abrams AI's coax target mask excludes these aircraft. Enhanced Damage leaves aircraft on the stock path.

### Archived v1 results

The table gives loss percentages per square Abrams 120 mm APFSDS hit on the front turret. The two stock columns give original destruction probabilities.

| Target | Stock at 500 m | Enhanced at 500 m | Stock at 2,500 m | Enhanced at 2,500 m |
|---|---:|---:|---:|---:|
| T-90E | 40.0 | 40.6 | 40.0 | 25.6 |
| T-80U | 47.9 | 48.6 | 47.9 | 30.7 |
| T-72B1 | 76.5 | 77.4 | 76.5 | 62.3 |
| T-72M1 | 85.2 | 86.1 | 85.2 | 69.3 |

