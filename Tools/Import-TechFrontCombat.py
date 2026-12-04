"""Import the owner's TechFront combat art, without modifying the source game.

Run with TEMP/TMP and Python caches redirected to a task directory on F:.
S3O geometry, UVs and texture channel semantics are retained. Output <= 2048px.
"""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import zlib
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'Content/Art/TechFront'


def main(source):
    assert ROOT.drive.upper() == source.drive.upper() == 'F:'
    OUT.mkdir(parents=True, exist_ok=True)
    records = []

    def record(src, target, **extra):
        records.append(dict(source=str(src), output=str(target.relative_to(ROOT)).replace('\\', '/'),
                            sha256=hashlib.sha256(src.read_bytes()).hexdigest(), **extra))

    def texture(src, name, data=False):
        target = OUT / (name + '.png')
        im = Image.open(src).convert('RGBA')
        original_size = im.size
        if max(im.size) > 2048:
            size = tuple(max(1, round(v * 2048 / max(im.size))) for v in im.size)
            # S3O alpha is team/glow data, never premultiply RGB by it.
            rgb = im.convert('RGB').resize(size, Image.Resampling.LANCZOS)
            alpha = im.getchannel('A').resize(size, Image.Resampling.BOX)
            im = rgb.convert('RGBA'); im.putalpha(alpha)
        im.save(target)
        record(src, target, original_size=original_size, size=im.size, data=data,
               channel_extrema=im.getextrema())

    for src, name in [('ng/trail_guardian2.tga', 'GuardianTrail'), ('glow3.tga', 'Glow'),
                      ('ng/ng_beam_4.png', 'GiantBeam'), ('ng/edf_dreadnought.png', 'FortressBeam'),
                      ('ng/ng_beam_1.png', 'CommanderBeam'),
                      ('ng/techfront_halo_smoke_wisps.png', 'SmokeWisps')]:
        texture(source / 'Bitmaps' / src, name)
    texture(source / 'Bitmaps/GPL/Lups/perlin_noise.jpg', 'RocketExhaustNoise', data=True)
    texture(source / 'Bitmaps/ng/graysmoke.png', 'VehicleTrailSmoke', data=True)
    texture(source / 'Bitmaps/tracks/EdfTrack1.bmp', 'HunterGroundTrack', data=True)

    def model(rel, name, normal=None):
        src = source / 'Objects3d' / rel
        blob = src.read_bytes()
        def u(at): return struct.unpack_from('<I', blob, at)[0]
        def string(at): return blob[at:blob.index(b'\0', at)].decode('utf-8')
        assert blob[:11] == b'Spring unit'
        tex1, tex2 = string(u(44)), string(u(48))
        verts, indices, pieces = [], [], []
        def visit(at, parent=(0., 0., 0.)):
            pname = string(u(at)); nchild, children, nv, vo, _, prim, ni, io = struct.unpack_from('<8I', blob, at+4)
            offset = struct.unpack_from('<3f', blob, at+40)
            origin = tuple(a+b for a,b in zip(parent, offset))
            base = len(verts)
            for i in range(nv):
                x,y,z,nx,ny,nz,uvx,uvy = struct.unpack_from('<8f', blob, vo+i*32)
                verts.append((z+origin[2], x+origin[0], y+origin[1], nz,nx,ny,uvx,1-uvy))
            table = struct.unpack_from('<'+'I'*ni, blob, io) if ni else []
            triangles = []
            if prim == 0:
                triangles = [table[i:i+3] for i in range(0,ni,3)]
            elif prim == 1:
                strip=[]
                for v in table:
                    if v == 0xffffffff: strip=[]; continue
                    strip.append(v)
                    if len(strip)>=3:
                        tri=strip[-3:]
                        if len(strip)%2==0: tri=[tri[1],tri[0],tri[2]]
                        if len(set(tri))==3: triangles.append(tri)
            elif prim == 2:
                for i in range(0,ni,4):
                    a,b,c,d=table[i:i+4]; triangles.extend([(a,b,c),(a,c,d)])
            else: raise ValueError(f'Unsupported S3O primitive {prim}')
            for tri in triangles:
                assert len(tri)==3 and max(tri)<nv
                indices.extend(base+v for v in reversed(tri))
            pieces.append(dict(name=pname, vertices=nv, origin=origin))
            for i in range(nchild): visit(u(children+i*4), origin)
        visit(u(36))
        # Ground the model; retain proportions and the original relative pieces.
        minz=min(v[2] for v in verts); cx=(min(v[0] for v in verts)+max(v[0] for v in verts))*.5
        cy=(min(v[1] for v in verts)+max(v[1] for v in verts))*.5
        target = OUT / (name+'.mesh')
        with target.open('wb') as f:
            f.write(struct.pack('<III',len(verts),len(indices),1))
            for v in verts: f.write(struct.pack('<8f',v[0]-cx,v[1]-cy,v[2]-minz,*v[3:]))
            f.write(struct.pack('<'+'I'*len(indices),*indices))
        record(src,target,pieces=pieces,vertices=len(verts),triangles=len(indices)//3,
               bounds=[max(v[i] for v in verts)-min(v[i] for v in verts) for i in range(3)])
        if name == 'Hunter':
            manifest=json.loads((source/'tools/model_lights_manifest.json').read_text(encoding='utf-8'))
            lamps=manifest['records']['EDF/land/Hunter.s3o']
            lamp_source=source/'ModelMaterials/Generated/shader_material_lights.bin'
            raw=zlib.decompress(lamp_source.read_bytes()[8:]); offsets=[]
            for i in range(lamps['first'],lamps['first']+lamps['count']):
                row=struct.unpack_from('<20f',raw,i*80)
                if row[6]>.8 and row[2]>20 and row[8]>.8:
                    origin=pieces[int(row[3])]['origin']
                    offsets.append((row[2]+origin[2]-cx,row[0]+origin[0]-cy,row[1]+origin[1]-minz))
            assert len(offsets)==2
            lamp_target=OUT/'HunterHeadlights.lamps'
            lamp_target.write_bytes(struct.pack('<I',2)+b''.join(struct.pack('<3f',*p) for p in offsets))
            record(lamp_source,lamp_target,offsets=offsets,description='Two original forward-facing Hunter headlamp centres')
            burn_points = ['Smoke1', 'Smoke3', 'Smoke2']
            anchors = {p['name']: p['origin'] for p in pieces}
            offsets = [(anchors[p][2]-cx, anchors[p][0]-cy, anchors[p][1]-minz) for p in burn_points]
            burn_target = OUT/'HunterBurnPoints.bin'
            burn_target.write_bytes(b''.join(struct.pack('<3f', *p) for p in offsets))
            record(src, burn_target, pieces=burn_points, offsets=offsets)
        texture(source/'UnitTextures'/tex1,name+'Color')
        if tex2: texture(source/'UnitTextures'/tex2,name+'Surface',True)
        if normal: texture(source/normal,name+'Normal',True)

    model('EDF/land/Hunter.s3o','Hunter','UnitTextures/EDF/land/Hunter_Normal.dds')
    model('dead/EDF/dead_Hunter.s3o','HunterWreck')
    model('EDF/air/GunshipTech1.s3o','Copter','UnitTextures/EDF/air/BIGS_Normal.dds')
    model('EDF/missile/Cruiser_Missile_small.s3o','AAMissile')
    definitions = {
        'Guardian2Weapon': 'Weapons/EDF/Guardian2Weapon.lua',
        'GuardianProjectile': 'GameData/explosions/NG_EDF_guardian2_projectile.lua',
        'GiantWeapon': 'Weapons/Mentaris/GiantWeapon.lua',
        'FortressPlasmaBeamWeapon': 'Weapons/EDF/FortressPlasmaBeamWeapon.lua',
        'EDF_CommanderWeapon': 'Weapons/EDF/EDF_CommanderWeapon.lua',
        'EDF_Battleship_Weapon': 'Weapons/EDF/EDF_Battleship_Weapon.lua',
        'BattleshipProjectileCEG': 'GameData/explosions/NG_effects_projectile.lua',
        'EDF_Cruiser_PvoWeapon': 'Weapons/EDF/EDF_Cruiser_PvoWeapon.lua'}
    def definition(path):
        text=(source/path).read_text(encoding='utf-8')
        if path=='GameData/explosions/NG_effects_projectile.lua':
            start=text.index('    ["edf_stationary_t1_projectile_trail_smoke_wisps"]')
            text=text[start:text.index('    -- Bastion and Fortress:',start)]
        return dict(path=path,definition=text)
    (OUT/'Sources.json').write_text(json.dumps(dict(source_game=str(source), files=records,
        weapon_definitions={k: definition(v) for k,v in definitions.items()},
        material_channels=dict(color_alpha='team colour mask',surface_red='emission',
                               surface_green='reflectivity',surface_alpha='opacity'),
        reference_weapons=['Guardian2Weapon','GiantWeapon','FortressPlasmaBeamWeapon',
                           'EDF_CommanderWeapon','EDF_Battleship_Weapon','EDF_Cruiser_PvoWeapon']),
        indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    for r in records: print(Path(r['output']).name, r.get('size',r.get('bounds')), r.get('triangles',''))


if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--source',type=Path,default=Path('F:/game3/games/techfront.sdd'))
    main(parser.parse_args().source)
