"""Extract local map references into .task/import without changing the archive."""
from pathlib import Path
import argparse
import json

ROOT = Path(__file__).resolve().parents[1]

def import_map(archive):
    import py7zr
    scratch=ROOT/'.task/import'; scratch.mkdir(parents=True,exist_ok=True)
    with py7zr.SevenZipFile(archive) as z:
        names=z.getnames()
        (scratch/'map-files.json').write_text(json.dumps(names,indent=2))
        chosen=[n for n in names if n.lower().endswith(('.lua','.glsl','.png','.jpg','.dds','.tga')) and ('texture' in n.lower() or n.lower().endswith('.lua'))]
        z.extract(scratch,targets=chosen)
    print('Map reference extracted',len(chosen),'files')

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--map',type=Path,default=Path('F:/game3/maps/dual_gap_v2.sd7'))
    args=parser.parse_args()
    assert ROOT.drive.upper()=='F:'
    import_map(args.map)
