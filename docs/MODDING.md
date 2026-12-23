# Modding and Map Studio

[Back to the README](../README.md)

Drop modified files into `mods\<your_mod>\` inside your M1TP2 folder:
- Archive overrides (`m1.cat` / `3dz.cat`): `mods\my_mod\3dz\...`, `mods\my_mod\pics\...`, `mods\my_mod\vpics\...`, `mods\my_mod\cockpits\...`
- Disk overrides: `mods\my_mod\BATTLES\...`, `mods\my_mod\World\...`, `mods\my_mod\Cockpits\cockpit.dat`, `mods\my_mod\Game\battle.txt`
- Unit & Ballistics JSON overrides: `mods\my_mod\units.json`
- Optional `mods\loadorder.txt` controls load priority (one folder name per line; later overrides earlier).

Use `tools/m1tp2_modtool.py` (Python 3, stdlib only) to inspect/unpack/export game assets:
```powershell
python tools\m1tp2_modtool.py cat-list m1.cat --filter m1a2
python tools\m1tp2_modtool.py cat-unpack m1.cat .\unpacked --filter m1a2
python tools\m1tp2_modtool.py 3dz-to-obj bmp2_h.3dz .\bmp2_h.obj
python tools\m1tp2_modtool.py dump-units M1TP2.exe .\units_stock.json
python tools\m1tp2_modtool.py new-mod my_first_mod
```

## Trenches, revetments and camouflage nets

Run `python tools/map_studio.py`, choose **Iraq**, then use **Tools → Find next fieldwork** to inspect the Mutla Ridge example near grid `0735 1322`. The example is in the populated worlds mod. Enable that mod for in-game rendering.

- **Trench** takes two clicks, 4–500 m apart. Join sections by clicking near an existing endpoint. The pale marks show the higher bank. Choose **Flip banks** to reverse it.
- **Camo net** places a 12 × 8 m canopy. Use **Rotate 45°** or enter a clockwise angle from map east.
- **Revetment** places a three-sided earth berm for one vehicle, open at the rear. Its angle is the direction the vehicle faces.
- Press **Esc** to return to selection. Drag a placement or edit its coordinates, then **Save to Game**. Reload the battle to see changes. Restart the game if the mod gained a new file after startup.

Map Studio backs up `fieldworks.txt` alongside towns and landmarks. Each row uses metres in the form `TRENCH x z x2 z2`, `NET x z angle` or `REVET x z angle`.

Trench and revetment banks stop everything except 120 mm APFSDS, which goes through sand. Units manning a position fire over their own bank. Infantry on a trench floor survive bursts more than 3 m away. A net hides units under it from AI spotting beyond 800 m, until 15 seconds after they last fired. Your own sight can always see through the gaps. Fieldworks do not deform terrain or block vehicles.
