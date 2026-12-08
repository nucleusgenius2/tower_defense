"""Import the owner's TechFront combat art, without modifying the source game.

Run with TEMP/TMP and Python caches redirected to a task directory on F:.
S3O geometry, UVs and texture channel semantics are retained. Output <= 2048px.
"""
from pathlib import Path
import argparse
from collections import defaultdict
import hashlib
import io
import json
import math
import struct
import zipfile
import zlib
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'Content/Art/TechFront'

def import_muzzle_textures(source):
    archive = source.parents[1] / 'base/spring/bitmaps.sdz'
    entry = 'bitmaps/muzzleside.tga'
    smoke = source / 'Bitmaps/ng/techfront_muzzle_smoke_axial.png'
    with zipfile.ZipFile(archive) as bitmaps:
        muzzle_data = bitmaps.read(entry)

    records = []
    for path, data, name in ((archive, muzzle_data, 'MuzzleSide'),
                             (smoke, smoke.read_bytes(), 'MuzzleSmokeAxial')):
        target = OUT / (name + '.png')
        image = Image.open(io.BytesIO(data)).convert('RGBA')
        assert max(image.size) <= 2048
        image.save(target)
        record = dict(source=str(path), output=target.relative_to(ROOT).as_posix(),
                      sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                      original_size=image.size, size=image.size, data=False,
                      channel_extrema=image.getextrema())
        if path == archive:
            record.update(archive_entry=entry, entry_sha256=hashlib.sha256(data).hexdigest())
        records.append(record)
    return records

def connected_triangles(vertices, triangles):
    parents = list(range(len(vertices)))

    def find(index):
        while parents[index] != index:
            parents[index] = parents[parents[index]]
            index = parents[index]
        return index

    points = {}
    for i, vertex in enumerate(vertices):
        # The S3O splits vertices at normal and texture seams.
        point = tuple(round(value, 3) for value in vertex[:3])
        parents[i] = points.setdefault(point, i)
    for a, b, c in triangles:
        parents[find(b)] = find(a)
        parents[find(c)] = find(a)
    groups = defaultdict(list)
    for triangle in triangles:
        groups[find(triangle[0])].append(triangle)
    return list(groups.values())


def hunter_axles(vertices, triangles):
    wheels = [[], []]
    for group in connected_triangles(vertices, triangles):
        points = [vertices[i] for i in {i for triangle in group for i in triangle}]
        low = [min(v[i] for v in points) for i in range(3)]
        high = [max(v[i] for v in points) for i in range(3)]
        if len(group) == 128 and high[2] < 10 and (low[1] > 9 or high[1] < -9):
            wheels[low[1] > 0].append(((low[0] + high[0]) / 2, (low[2] + high[2]) / 2,
                                       (high[0] - low[0]) / 2, group))
    for side in wheels:
        side.sort(key=lambda wheel: wheel[0])
    assert len(wheels[0]) == len(wheels[1]) == 8
    axles = []
    for left, right in zip(*wheels):
        assert all(abs(a - b) < .001 for a, b in zip(left[:3], right[:3]))
        x, z, radius = [(a + b) / 2 for a, b in zip(left[:3], right[:3])]
        axles.append(((x, 0, z), radius, left[3] + right[3]))
    return axles


def distant_wheel_faces(vertices, pivot, radius, triangles):
    indices = sorted({i for face in triangles for i in face})
    faces = []
    for side in (-1, 1):
        disc = [i for i in indices if side * vertices[i][1] > 0 and side * vertices[i][4] > .95]
        def distance(i):
            return math.hypot(vertices[i][0] - pivot[0], vertices[i][2] - pivot[2])

        center = min(disc, key=distance)
        rim = {}
        for i in disc:
            x, _, z = vertices[i][:3]
            if abs(distance(i) - radius) < .001:
                rim.setdefault((round(x, 4), round(z, 4)), i)
        assert len(rim) == 16
        by_angle = sorted(rim, key=lambda p: math.atan2(p[1] - pivot[2], p[0] - pivot[0]))
        outline = [rim[p] for p in by_angle[::2]]
        if side < 0:
            outline.reverse()
        faces.extend((center, a, b) for a, b in zip(outline, outline[1:] + outline[:1]))
    return faces


def main(source, abilities_only=False):
    assert ROOT.drive.upper() == source.drive.upper() == 'F:'
    OUT.mkdir(parents=True, exist_ok=True)
    records = [] if abilities_only else import_muzzle_textures(source)

    def record(src, target, **extra):
        records.append(dict(source=str(src), output=str(target.relative_to(ROOT)).replace('\\', '/'),
                            sha256=hashlib.sha256(src.read_bytes()).hexdigest(), **extra))

    def texture(src, name, data=False, neutralize_yellow=False, grayscale=False):
        target = OUT / (name + '.png')
        im = Image.open(src).convert('RGBA')
        original_size = im.size
        if max(im.size) > 2048:
            size = tuple(max(1, round(v * 2048 / max(im.size))) for v in im.size)
            # S3O alpha is team/glow data, never premultiply RGB by it.
            rgb = im.convert('RGB').resize(size, Image.Resampling.LANCZOS)
            alpha = im.getchannel('A').resize(size, Image.Resampling.BOX)
            im = rgb.convert('RGBA'); im.putalpha(alpha)
        if grayscale:
            gray = ImageOps.grayscale(im)
            im = Image.merge('RGBA', (gray, gray, gray, im.getchannel('A')))
        elif neutralize_yellow:
            # Keep markings, wear and the team mask. Neutralize only the warm paint in RGB.
            def neutral(pixel):
                r,g,b,a = pixel
                if r > 30 and r > b * 1.2 and g > b * 1.16 and g >= r * .65:
                    gray = round(.2126*r + .7152*g + .0722*b)
                    return round(gray*.76), round(gray*.79), round(gray*.83), a
                return pixel
            im.putdata([neutral(pixel) for pixel in im.getdata()])
        im.save(target)
        record(src, target, original_size=original_size, size=im.size, data=data,
               channel_extrema=im.getextrema())

    def model(rel, name, normal=None, use_maps=None):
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
        verts = [(v[0]-cx, v[1]-cy, v[2]-minz, *v[3:]) for v in verts]
        triangles = list(zip(indices[::3], indices[1::3], indices[2::3]))

        def save_mesh(asset, faces, pivot=(0, 0, 0), **metadata):
            used = sorted({i for face in faces for i in face})
            remap = {i: new for new, i in enumerate(used)}
            target = OUT / (asset + '.mesh')
            with target.open('wb') as f:
                f.write(struct.pack('<III', len(used), len(faces) * 3, 1))
                for i in used:
                    v = verts[i]
                    f.write(struct.pack('<8f', v[0]-pivot[0], v[1]-pivot[1], v[2]-pivot[2], *v[3:]))
                for face in faces:
                    f.write(struct.pack('<III', *(remap[i] for i in face)))
            record(src, target, vertices=len(used), triangles=len(faces),
                   bounds=[max(verts[i][a] for i in used) - min(verts[i][a] for i in used)
                           for a in range(3)], **metadata)

        def save_pivots(asset, pivots, **metadata):
            target = OUT / (asset + '.bin')
            target.write_bytes(b''.join(struct.pack('<3f', *pivot) for pivot in pivots))
            record(src, target, offsets=pivots, **metadata)

        if name == 'VirexBomber':
            hardpoints = ('EngineL', 'EngineR', 'Flare1')
            origins = {piece['name']: piece['origin'] for piece in pieces}
            save_pivots('VirexBomberHardpoints', [(z-cx, x-cy, y-minz) for x,y,z in
                        (origins[point] for point in hardpoints)], pieces=hardpoints)

        moving_faces = set()
        if name == 'Hunter':
            axles = hunter_axles(verts, triangles)
            for _, _, faces in axles:
                moving_faces.update(faces)
            for asset, (pivot, radius, faces) in [('HunterRoadWheels', axles[1]),
                                                  ('HunterSprockets', axles[0])]:
                save_mesh(asset, faces, pivot, source_pivot=pivot, radius=radius)
                save_mesh(asset + '_LOD2', distant_wheel_faces(verts, pivot, radius, faces), pivot)
            save_pivots('HunterAxles', [pivot for pivot, _, _ in axles],
                        radii=[radius for _, radius, _ in axles])
        elif name == 'Copter':
            rotors = {}
            start = 0
            for piece in pieces:
                end = start + piece['vertices']
                if piece['name'].startswith('Rotort'):
                    origin = piece['origin']
                    pivot = (origin[2]-cx, origin[0]-cy, origin[1]-minz)
                    faces = [triangle for triangle in triangles if start <= triangle[0] < end]
                    moving_faces.update(faces)
                    rotors[piece['name']] = (pivot, faces)
                start = end
            for suffix, asset in [('1', 'CopterUpperRotor'), ('2', 'CopterLowerRotor')]:
                piece = 'RotortLeft' + suffix
                pivot, faces = rotors[piece]
                save_mesh(asset, faces, pivot, piece=piece)
                # The upper and lower surfaces retain the outline of every blade.
                blade_faces = [face for face in faces if all(abs(verts[i][5]) > .9 for i in face)]
                assert len(blade_faces) == 32
                save_mesh(asset + '_LOD2', blade_faces, pivot, piece=piece)
            save_pivots('CopterRotorHubs', [rotors[piece][0] for piece in ('RotortLeft1', 'RotortRight1')])
        if moving_faces:
            save_mesh(name, [face for face in triangles if face not in moving_faces], pieces=pieces)
        else:
            # Keep even the vertex-only attachment pieces in the static model format.
            target = OUT / (name + '.mesh')
            with target.open('wb') as f:
                f.write(struct.pack('<III', len(verts), len(indices), 1))
                for v in verts:
                    f.write(struct.pack('<8f', *v))
                f.write(struct.pack('<'+'I'*len(indices), *indices))
            record(src, target, pieces=pieces, vertices=len(verts), triangles=len(triangles),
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
        if use_maps: tex1, tex2 = use_maps
        if tex1:
            texture(source/'UnitTextures'/tex1, name+'Color',
                    neutralize_yellow=name=='VirexBomber', grayscale=name=='VirexBomb')
        if tex2: texture(source/'UnitTextures'/tex2,name+'Surface',True)
        if normal: texture(source/normal,name+'Normal',True)

    if abilities_only:
        model('Virex/air/Bomber.s3o', 'VirexBomber', 'UnitTextures/Virex/air/Bomber_Normal.dds',
              ('Virex/air/Bomber.dds', 'Virex/air/Bomber_2.dds'))
        model('dead/Virex/air/dead_Bomber.s3o', 'VirexBomberWreck')
        model('Virex/missile/Bomber_Projectile.s3o', 'VirexBomb')
        plasma_source = source / 'Bitmaps/ng/techfront_black_sun_orbital_beam.png'
        plasma_target = OUT / 'BlackSunOrbitalBeam.png'
        with Image.open(plasma_source) as plasma:
            size = plasma.size
        if max(size) > 2048:
            raise ValueError(f'Black Sun beam exceeds the texture limit: {size}')
        plasma_target.write_bytes(plasma_source.read_bytes())
        record(plasma_source, plasma_target, original_size=size, size=size, data=True)
        references = ['Weapons/Virex/BomberWeapon.lua', 'LuaRules/Configs/ng_black_sun_vfx.lua',
                      'Shaders/custom/unit_ng_black_sun_beams.lua', 'Shaders/new/ng_black_sun_flashes.frag.glsl',
                      'GameData/explosions/NG_EDF_black_sun_impact.lua', 'LuaUI/Shaders/ng_cursor_area_gl4.frag.glsl']
        (OUT/'AbilitySources.json').write_text(json.dumps(dict(source_game=str(source), files=records,
            references={ref: hashlib.sha256((source/ref).read_bytes()).hexdigest() for ref in references}),
            indent=2)+'\n', encoding='utf-8')
        return

    for src, name in [('ng/trail_guardian2.tga', 'GuardianTrail'), ('glow3.tga', 'Glow'),
                      ('ng/ng_beam_4.png', 'GiantBeam'), ('ng/edf_dreadnought.png', 'FortressBeam'),
                      ('ng/ng_beam_1.png', 'CommanderBeam'),
                      ('ng/techfront_halo_smoke_wisps.png', 'SmokeWisps'),
                      ('ng/ng_virex_artillery_shockwave.png', 'HellcoreShockwave')]:
        texture(source / 'Bitmaps' / src, name)
    texture(source / 'Bitmaps/ng/graysmoke.png', 'VehicleTrailSmoke', data=True)
    texture(source / 'Bitmaps/tracks/EdfTrack1.bmp', 'HunterGroundTrack', data=True)

    model('EDF/land/Hunter.s3o','Hunter','UnitTextures/EDF/land/Hunter_Normal.dds')
    model('dead/EDF/dead_Hunter.s3o','HunterWreck')
    model('EDF/air/GunshipTech1.s3o','Copter','UnitTextures/EDF/air/BIGS_Normal.dds')
    model('EDF/missile/Cruiser_Missile_small.s3o','AAMissile')
    definitions = {
        'Guardian2Weapon': 'Weapons/EDF/Guardian2Weapon.lua',
        'GuardianProjectile': 'GameData/explosions/NG_EDF_guardian2_projectile.lua',
        'GiantWeapon': 'Weapons/Mentaris/GiantWeapon.lua',
        'FortressPlasmaBeamWeapon': 'Weapons/EDF/FortressPlasmaBeamWeapon.lua',
        'FortressLaserEffects': 'GameData/explosions/NG_EDF_dreadnought_laser.lua',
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
    parser.add_argument('--abilities-only', action='store_true')
    args = parser.parse_args()
    main(args.source, args.abilities_only)
