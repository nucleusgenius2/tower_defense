"""Import full 2K CC0 biome and road scans from a verified download manifest."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
from PIL import Image

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("source", type=Path)
args = parser.parse_args()
source = args.source.resolve()
assert root.drive.upper() == source.drive.upper() == "F:"
records = json.loads((source / "Downloads.json").read_text(encoding="utf-8-sig"))
labels = {"leafy_grass": "Leafy", "withered_grass": "DryGrass", "dirt": "Dirt"}
out = root / "Content/Art/PBR"
for entry in records:
    path = source / f'{entry["Asset"]}-{entry["Channel"]}.jpg'
    assert hashlib.md5(path.read_bytes()).hexdigest() == entry["MD5"], path.name
    with Image.open(path) as image:
        assert image.size == (2048, 2048), (path.name, image.size)
        if entry["Channel"] == "Height":
            if entry["Asset"] == "dirt":
                (out / "DirtHeight.bin").write_bytes(
                    image.convert("L").resize((512, 512), Image.Resampling.LANCZOS).tobytes())
            continue
    name = f'{labels[entry["Asset"]]}{entry["Channel"]}.jpg'
    shutil.copyfile(path, out / name)
    entry["ProjectFile"] = name
(out / "SurfaceSources.json").write_text(json.dumps(records, indent=2) + "\n", encoding="utf-8")
print("Imported three full 2048x2048 PBR sets; source checksums verified.")
