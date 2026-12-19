"""Compare matching grid rows with the frozen Enhanced Damage v1 archive."""
import csv
import hashlib
import io
import zipfile
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1] / "build"
V1 = BUILD / "weapon-enhanced-v1-frozen.zip"
V2 = BUILD / "weapon-balance-v2"
SHA = "d7e608a4728366897de3b1703c5a739ca726455bceaffa9fdcb2f5212394d042"


def compare(before, after, output):
    old, new = csv.DictReader(before), csv.DictReader(after)
    keys = old.fieldnames[:old.fieldnames.index("loss_pct")]
    measures = old.fieldnames[len(keys):old.fieldnames.index("damaged_alive_pct")]
    if new.fieldnames != old.fieldnames:
        raise ValueError("Incompatible grid headers")
    writer = csv.writer(output)
    writer.writerow(keys + [label for key in measures for label in
                            ("v1_"+key, "v2_"+key, "delta_pp_"+key.removesuffix("_pct"))])
    count = 0
    for x, y in zip(old, new, strict=True):
        if any(x[k] != y[k] for k in keys):
            raise ValueError(f"Grid order or shot configuration changed at row {count+1}")
        if x["resolution"] == "stock" and x != y:
            raise ValueError(f"Stock results changed at row {count+1}")
        row = [x[k] for k in keys]
        for k in measures:
            row.extend((x[k], y[k], round(float(y[k])-float(x[k]), 5)))
        writer.writerow(row)
        count += 1
    return count


if __name__ == "__main__":
    if hashlib.sha256(V1.read_bytes()).hexdigest() != SHA:
        raise ValueError("Unexpected v1 baseline")
    dest = V2 / "baseline_comparison.csv"
    tmp = dest.with_suffix(".tmp")
    with (zipfile.ZipFile(V1) as archive,
          io.TextIOWrapper(archive.open("weapon-enhanced/range_grid.csv"), encoding="utf8", newline="") as before,
          (V2 / "range_grid.csv").open(encoding="utf8", newline="") as after,
          tmp.open("w", encoding="utf8", newline="") as output):
        matched = compare(before, after, output)
    tmp.replace(dest)
    print(f"{matched:,} matched shots in {dest}")
