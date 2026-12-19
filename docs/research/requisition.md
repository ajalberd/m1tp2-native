# Campaign requisition trials

The [90 individual trials](requisition-90.csv) preserve current prices. Twelve platoons faced three T-72B1s and then three BMP-2s at 1,200 m. Six platoons also faced T-72B1s at 2,400 m. Each matchup used seeds 42, 43 and 44, a 50-second limit, open Iraq terrain at midday, finite ammo and live enhanced damage. Both sides used stock halt and fire orders. The campaign contact maneuver option was off to isolate the matchup. Native formation adjustments and infantry behavior still run.

The player's observer was 3.2 km behind the attached platoon. The audit rejected any exercise with observer fire or targeting, an incomplete roster, an unexpected seed, or an incomplete shutdown. Each final vehicle marked dead counts once. Fire and evacuation can turn a damaged vehicle into a loss before the cutoff. Infantry participate but only vehicles count toward losses. The shot count covers the attached vehicles only. Seeds initialize the native RNG at planner start. Frame timing can change the outcome.

## What the points bought

- At 1,200 m the six-point tank platoons each eliminated seven of nine T-72s. The four-point Challenger and Leopard pairs each eliminated six and lost one of six vehicles deployed. A three-target ceiling limits how much a larger platoon can demonstrate.
- At four points each, the Bradley and Warrior platoons each eliminated five T-72s at 1,200 m. The M3A3 platoon eliminated three and lost eight of nine vehicles. Against BMP-2s it lost three and eliminated none. At 2,400 m it matched the Bradley's four T-72 losses.
- The Marder II platoon eliminated four BMP-2s but no T-72s across either distance. Its vehicle weapon table has a 20 mm gun and machine gun without a mounted antitank missile. At 2,400 m the vehicles took no shots.
- Among the three-point antitank platoons the three HMMWVs eliminated four T-72s at each distance. They also lost eight of nine vehicles against BMP-2s. The two-vehicle M901 and LAV-AT units each lost three of six against BMP-2s.

I would test the Marder II and M3A3 at three points in a full mission before changing the price list. Both would become available on easy missions. These trials leave scouting, dismount survival, air defense, artillery, concealment, objective capture and prolonged attrition unpriced. Three seeds per matchup can reveal large differences but cannot establish campaign-wide balance.

## Reproduction

Run `python tools/requisition_trials.py build/new-trials --run --csv build/new-trials.csv` from the repository root with the compiled game and installed assets available. Omit `--run` to audit an existing trial directory. Use a new CSV path for every export. The script keeps the prices used in this baseline even if future campaign prices change.
