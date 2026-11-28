"""Prepare downloaded CC0 PBR sets and a true scanned cliff mesh for Unreal."""
from pathlib import Path
import json,struct,shutil
import numpy as np
from PIL import Image
r=Path(__file__).resolve().parents[1];source=r/'.task/terrain-rebuild/Downloads';out=r/'Content/Art/PBR'
out.mkdir(parents=True,exist_ok=True)
sets={'Grass':'grass_ground','GrassAlt':'leafy_grass','SoilAlt':'grass_path_3','Meadow':'aerial_grass_rock','Stone':'rock_face_03','StoneAlt':'rock_01','Road':'stony_dirt_path'}
for label,asset in sets.items():
 for channel,name in [('Diffuse','Color'),('nor_dx','Normal'),('arm','ARM')]:
  src=source/asset/(channel+'.jpg');im=Image.open(src);assert max(im.size)<=2048
  shutil.copyfile(src,out/(label+name+'.jpg'))
 im=Image.open(source/asset/'Displacement.jpg').convert('L').resize((512,512),Image.Resampling.LANCZOS)
 (out/(label+'Height.bin')).write_bytes(np.asarray(im,dtype=np.uint8).tobytes())
for channel in ['Color','Normal','ARM']:
 atlas=Image.new('RGB',(2048,2048))
 for i,label in enumerate(['GrassAlt','SoilAlt','StoneAlt','Grass']):
  image=Image.open(out/(label+channel+'.jpg')).convert('RGB').resize((1024,1024),Image.Resampling.LANCZOS)
  atlas.paste(image,((i%2)*1024,(i//2)*1024))
 atlas.save(out/('Layers'+channel+'.png'))
asset=source/'rock_face_01';g=json.loads((asset/'model.gltf').read_text());buffer=(asset/g['buffers'][0]['uri']).read_bytes()
def read(i):
 a=g['accessors'][i];v=g['bufferViews'][a['bufferView']];count={'SCALAR':1,'VEC2':2,'VEC3':3}[a['type']]
 dt={5126:'<f4',5123:'<u2',5125:'<u4'}[a['componentType']]
 return np.frombuffer(buffer,dtype=dt,offset=v.get('byteOffset',0)+a.get('byteOffset',0),count=a['count']*count).reshape(a['count'],count).copy()
p=g['meshes'][0]['primitives'][0];a=p['attributes'];pos=read(a['POSITION'])[:,[0,2,1]]*100;norm=read(a['NORMAL'])[:,[0,2,1]];uv=read(a['TEXCOORD_0']);tri=read(p['indices']).reshape(-1,3)
pos[:,0]-=(pos[:,0].min()+pos[:,0].max())*.5
# Unreal winding is clockwise; reflection from glTF Y-up to UE Z-up reverses it.
verts=np.concatenate([pos,norm,uv],axis=1).astype('<f4')
(out/'ScannedCliff.mesh').write_bytes(struct.pack('<II',len(verts),tri.size)+verts.tobytes()+tri.astype('<i4').tobytes())
# Bake the top surface for terrain excavation. This keeps the earth BELOW the
# actual scanned geometry instead of burying the cliff inside a smooth hill.
N=512;low=pos[:,:2].min(0);span=pos[:,:2].max(0)-low
height=np.full((N,N),-32768,dtype=np.float32)
screen=(pos[:,:2]-low)/span*(N-1)
for ids in tri:
 t=screen[ids];z=pos[ids,2]
 x0,y0=np.maximum(0,np.floor(t.min(0)).astype(int));x1,y1=np.minimum(N-1,np.ceil(t.max(0)).astype(int))
 if x1<x0 or y1<y0:continue
 den=(t[1,1]-t[2,1])*(t[0,0]-t[2,0])+(t[2,0]-t[1,0])*(t[0,1]-t[2,1])
 if abs(den)<1e-7:continue
 yy,xx=np.mgrid[y0:y1+1,x0:x1+1]
 a=((t[1,1]-t[2,1])*(xx-t[2,0])+(t[2,0]-t[1,0])*(yy-t[2,1]))/den
 b=((t[2,1]-t[0,1])*(xx-t[2,0])+(t[0,0]-t[2,0])*(yy-t[2,1]))/den;c=1-a-b
 inside=(a>=0)&(b>=0)&(c>=0);patch=height[y0:y1+1,x0:x1+1]
 patch[inside]=np.maximum(patch[inside],(a*z[0]+b*z[1]+c*z[2])[inside])
height=np.maximum(height,0)
for _ in range(4):height=(height*4+np.roll(height,1,0)+np.roll(height,-1,0)+np.roll(height,1,1)+np.roll(height,-1,1))/8
yy,xx=np.mgrid[:N,:N];feather=np.minimum(np.minimum(xx,N-1-xx),np.minimum(yy,N-1-yy))/22
height*=np.clip(feather,0,1)
(out/'ScannedCliff.height').write_bytes(struct.pack('<4f',*low,*span)+height.astype('<f4').tobytes())
for src,name in [('rock_face_01_diff_2k.jpg','CliffColor.jpg'),('rock_face_01_arm_2k.jpg','CliffARM.jpg')]:shutil.copyfile(asset/'textures'/src,out/name)
normal=np.asarray(Image.open(asset/'textures/rock_face_01_nor_gl_2k.jpg').convert('RGB')).copy();normal[:,:,1]=255-normal[:,:,1]
Image.fromarray(normal).save(out/'CliffNormal.png')
shutil.copyfile(source/'Manifest.json',out/'Sources.json')
(out/'LICENSE.txt').write_text('Poly Haven assets: CC0 1.0 Universal. https://polyhaven.com/license\nSources and original checksums: Sources.json\nAll shader textures are 2048 pixels or smaller.\nModel: rock_face_01, Dario Barresi, https://polyhaven.com/a/rock_face_01\n',encoding='utf-8')
print('Imported 4 complete 2K PBR materials and scanned cliff:',len(verts),'vertices,',tri.size//3,'triangles.')
print('Cliff bounds in cm:',pos.min(0),pos.max(0))
