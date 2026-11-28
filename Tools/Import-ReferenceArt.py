"""Import the requested local references without modifying their originals.

Python: Pillow, py7zr. Raw extracted files are confined to .task/import.
Only compact runtime images are kept in Content/Art. No decompilation.
"""
from pathlib import Path
import argparse, struct, io, json, hashlib
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT/'Content/Art'

def import_orcs(exe):
    data = exe.read_bytes()
    assert data[-4:] == b'GDPC'
    size = struct.unpack_from('<Q',data,len(data)-12)[0]
    base = len(data)-12-size
    assert data[base:base+4] == b'GDPC'
    version,major,minor,patch,flags = struct.unpack_from('<5I',data,base+4)
    assert version == 3 and not flags & 1
    file_base,directory = struct.unpack_from('<QQ',data,base+24)
    at=base+directory
    count=struct.unpack_from('<I',data,at)[0]; at+=4
    entries={}
    for _ in range(count):
        n=struct.unpack_from('<I',data,at)[0]; at+=4
        name=data[at:at+n].rstrip(b'\0').decode(); at+=n
        offset,length=struct.unpack_from('<QQ',data,at); at+=16
        digest=data[at:at+16].hex(); at+=16
        entry_flags=struct.unpack_from('<I',data,at)[0]; at+=4
        entries[name]=(base+file_base+offset,length,digest)
    wanted={'orc_anim_space_combo':'Orcs','orc_corpse':'OrcCorpse'}
    manifest=[]
    for stem,target in wanted.items():
        key=next(k for k in entries if k.startswith('.godot/imported/'+stem+'.png-'))
        pos,n,digest=entries[key]; raw=data[pos:pos+n]
        assert hashlib.md5(raw).hexdigest()==digest
        webp=raw.find(b'RIFF')
        if webp<0: raise RuntimeError('Expected embedded WebP: '+key)
        size=struct.unpack_from('<I',raw,webp+4)[0]+8
        im=Image.open(io.BytesIO(raw[webp:webp+size])).convert('RGBA')
        assert max(im.size)<=2048
        path=ART/'Units'/f'{target}.png';path.parent.mkdir(parents=True,exist_ok=True)
        im.save(path)
        manifest.append(dict(file=path.relative_to(ROOT).as_posix(),source=key,size=list(im.size),sha256=hashlib.sha256(path.read_bytes()).hexdigest()))
        print(target,im.size)
    # The readable bindings confirm buffers, batched bodies, collision grid and
    # shared navigation. The Unreal implementation is independently written.
    return manifest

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
    parser.add_argument('--orcs',type=Path,default=Path('F:/SteamLibrary/steamapps/common/Sir, We Have an Orc Problem/swhaop.exe'))
    parser.add_argument('--skip-map',action='store_true')
    args=parser.parse_args()
    assert ROOT.drive.upper()=='F:'
    ART.mkdir(parents=True,exist_ok=True)
    result=import_orcs(args.orcs)
    (ART/'Sources.json').write_text(json.dumps(dict(orcs_source=str(args.orcs),map_reference=str(args.map),textures=result),indent=2))
    if not args.skip_map:import_map(args.map)
