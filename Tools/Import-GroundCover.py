"""Compact CC0 foliage meshes. Geometry is instanced; there are no plant Actors."""
from pathlib import Path
import json,struct,shutil
import numpy as np
from PIL import Image
r=Path(__file__).resolve().parents[1];src=r/'.task/terrain-rebuild/Downloads';out=r/'Content/Art/Foliage';out.mkdir(exist_ok=True)
for label,asset,indices,height in [('Grass','grass_medium_01',[0,6,12],32),('Shrub','shrub_sorrel_01',[0,2,6],39)]:
 d=src/asset;g=json.loads((d/'model.gltf').read_text());buf=(d/g['buffers'][0]['uri']).read_bytes()
 def read(i):
  a=g['accessors'][i];v=g['bufferViews'][a['bufferView']];n={'SCALAR':1,'VEC2':2,'VEC3':3}[a['type']];dt={5126:'<f4',5123:'<u2',5125:'<u4'}[a['componentType']]
  return np.frombuffer(buf,dtype=dt,offset=v.get('byteOffset',0)+a.get('byteOffset',0),count=a['count']*n).reshape(a['count'],n).copy()
 for i,mi in enumerate(indices):
  p=g['meshes'][mi]['primitives'][0];a=p['attributes'];v=read(a['POSITION'])[:,[0,2,1]];n=read(a['NORMAL'])[:,[0,2,1]];uv=read(a['TEXCOORD_0']);tri=read(p['indices']).reshape(-1,3)
  v[:,:2]-=(v[:,:2].min(0)+v[:,:2].max(0))*.5;v[:,2]-=v[:,2].min();v*=height/max(.00001,v[:,2].max())
  data=np.concatenate([v,n,uv],1).astype('<f4');(out/(label+str(i)+'.mesh')).write_bytes(struct.pack('<II',len(data),tri.size)+data.tobytes()+tri.astype('<i4').tobytes())
  print(label,i,'triangles',tri.size//3)
 shutil.copyfile(d/'textures'/(asset+'_diff_1k.jpg'),out/(label+'Color.jpg'))
 # A tiny preview for art inspection; the final material keeps its native 1K map.
 preview=Image.open(out/(label+'Color.jpg')).convert('RGB');preview.thumbnail((400,400));preview.save(r/'.task/terrain-rebuild/Reference'/(label+'Leaves.jpg'))
(out/'Sources.txt').write_text('CC0, Poly Haven\nhttps://polyhaven.com/a/grass_medium_01\nhttps://polyhaven.com/a/shrub_sorrel_01\nNative meshes normalized for low ground cover; 1K albedo.\n',encoding='utf-8')
