"""Restore the four original CC0 scans as small sand props; no texture exceeds 2K."""
from pathlib import Path
from array import array
import argparse, hashlib, json, shutil, struct

parser = argparse.ArgumentParser()
parser.add_argument('--source', type=Path, required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
source = args.source.resolve()
assert root.drive.upper() == source.drive.upper() == 'F:'
out = root / 'Content/Art/SandPebbles'
out.mkdir(parents=True, exist_ok=True)

def jpeg_size(path):
    data = path.read_bytes(); assert data[:2] == b'\xff\xd8'
    i = 2
    while i < len(data):
        while data[i] == 255: i += 1
        marker = data[i]; i += 1
        length = int.from_bytes(data[i:i+2], 'big')
        if marker in (192,193,194,195,197,198,199,201,202,203,205,206,207):
            return int.from_bytes(data[i+5:i+7], 'big'), int.from_bytes(data[i+3:i+5], 'big')
        i += length
    raise ValueError(path)

records = []
for variant, asset in enumerate(('namaqualand_boulder_02','namaqualand_boulder_03','namaqualand_boulder_04','namaqualand_boulder_06')):
    folder = source / asset
    entry = json.loads((source/(asset+'.json')).read_text(encoding='utf-8-sig'))['gltf']['2k']['gltf']
    for name, item in entry['include'].items():
        assert hashlib.md5((folder/name).read_bytes()).hexdigest() == item['md5']
    assert hashlib.md5((folder/'model.gltf').read_bytes()).hexdigest() == entry['md5']
    gltf = json.loads((folder/'model.gltf').read_text())
    assert all(not any(k in n for k in ('matrix','rotation','scale','translation')) for n in gltf['nodes'])
    blob = (folder/gltf['buffers'][0]['uri']).read_bytes()
    def read(index):
        a=gltf['accessors'][index]; view=gltf['bufferViews'][a['bufferView']]
        count={'SCALAR':1,'VEC2':2,'VEC3':3}[a['type']]
        values=array({5126:'f',5123:'H',5125:'I'}[a['componentType']])
        offset=view.get('byteOffset',0)+a.get('byteOffset',0)
        values.frombytes(blob[offset:offset+a['count']*count*values.itemsize])
        return list(zip(*(iter(values),)*count))
    primitive=gltf['meshes'][0]['primitives'][0]; attrs=primitive['attributes']
    positions,normals,uv=read(attrs['POSITION']),read(attrs['NORMAL']),read(attrs['TEXCOORD_0'])
    indices=[v[0] for v in read(primitive['indices'])]
    low=[min(v[i] for v in positions) for i in range(3)]
    high=[max(v[i] for v in positions) for i in range(3)]
    positions=[((v[0]-(low[0]+high[0])/2)*100,(v[2]-(low[2]+high[2])/2)*100,(v[1]-low[1])*100) for v in positions]
    normals=[(v[0],v[2],v[1]) for v in normals]
    vertices=array('f')
    for p,n,t in zip(positions,normals,uv): vertices.extend((*p,*n,*t))
    label=f'Rock{variant}'
    (out/(label+'.mesh')).write_bytes(struct.pack('<II4x',len(positions),len(indices))+vertices.tobytes()+array('I',indices).tobytes())
    for channel,suffix in (('diff','Color'),('nor_gl','Normal'),('arm','ARM')):
        image=folder/'textures'/f'{asset}_{channel}_2k.jpg'
        assert max(jpeg_size(image))<=2048
        shutil.copyfile(image,out/(label+suffix+'.jpg'))
    records.append({'asset':asset,'model':label,'source':'https://polyhaven.com/a/'+asset,'license':'CC0-1.0','sourceFiles':entry,'use':'Small half-buried sand stones only, 18–78 cm wide; no large boulders'})
(out/'Sources.json').write_text(json.dumps(records,indent=2),encoding='utf-8')
(out/'LICENSE.txt').write_text('Poly Haven photogrammetry, CC0 1.0. https://polyhaven.com/license\nAll textures <= 2048 pixels. Original geometry preserved.\n',encoding='utf-8')
forest=json.loads((source/'mossy_rock.json').read_text())
for channel,suffix in (('Diffuse','Color'),('nor_dx','Normal'),('arm','ARM')):
    image=source/f'mossy_rock_{channel}.jpg'
    assert max(jpeg_size(image))<=2048
    assert hashlib.md5(image.read_bytes()).hexdigest()==forest[channel]['2k']['jpg']['md5']
    shutil.copyfile(image,root/f'Content/Art/PBR/ForestRock{suffix}.jpg')
(root/'Content/Art/PBR/ForestRockSources.json').write_text(json.dumps({'asset':'mossy_rock','source':'https://polyhaven.com/a/mossy_rock','license':'CC0-1.0','maps':{c:forest[c]['2k']['jpg'] for c in ('Diffuse','nor_dx','arm')}},indent=2),encoding='utf-8')
print('Restored four original scan meshes and 12 original 2K maps; imported separate forest rock PBR maps.')
