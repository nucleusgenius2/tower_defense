"""Read-only import of Dual Gap fields and the unarmored reference orc."""
from pathlib import Path
import io,os,json,struct,subprocess,hashlib,shutil
import numpy as np
from PIL import Image

root=Path(__file__).resolve().parents[1]
task=root/'.task/terrain-rebuild'
temp=task/'Temp';temp.mkdir(parents=True,exist_ok=True)
assert root.drive.upper()=='F:'
os.environ['TEMP']=os.environ['TMP']=str(temp)
ref=task/'Reference/DualGap';src=ref/'Bitmaps/ng/dual_gap2'
if not src.exists():
 subprocess.run(['F:/game3/client/resources/app.asar.unpacked/node_modules/7zip-bin/win/x64/7za.exe','x','-y','-bso0','-bsp0','-o'+str(ref),'F:/game3/maps/dual_gap_v2.sd7','Bitmaps/*'],check=True)
out=root/'Content/Art/Terrain'
a=np.asarray(Image.open(src/'prepared_grass_far_packed.dds').convert('RGBA'),dtype=np.float32)/255
detail=a[:,:,2,None]*2+(a[:,:,3,None]*2-1)*np.array([.4398719668,-.07382209599,-.5546973348])
color=np.clip(detail*np.array([.41,.45,.285]),0,1)
Image.fromarray(np.uint8(color*255)).save(out/'TurfFar.png')
grad=(a[:,:,:2]-.5)*1.5
n=np.dstack([grad,np.ones(a.shape[:2])]);n/=np.linalg.norm(n,axis=2)[:,:,None]
Image.fromarray(np.uint8(np.clip(n*.5+.5,0,1)*255)).save(out/'TurfNormal.png')
photo=np.asarray(Image.open(out/'Meadow.png').convert('RGB'),dtype=np.float32).mean(2)/255
px=(np.roll(photo,1,1)-np.roll(photo,-1,1))*2
py=(np.roll(photo,1,0)-np.roll(photo,-1,0))*2
pn=np.dstack([px,py,np.ones_like(px)]);pn/=np.linalg.norm(pn,axis=2)[:,:,None]
Image.fromarray(np.uint8(np.clip(pn*.5+.5,0,1)*255)).save(out/'MeadowDetailNormal.png')
rock=Image.open(src/'rock_albedo.dds').convert('RGB');rock.save(out/'RockNatural.png')
height=np.asarray(rock,dtype=np.float32).mean(2)/255
dx=(np.roll(height,2,1)-np.roll(height,-2,1))*2.7
dy=(np.roll(height,2,0)-np.roll(height,-2,0))*2.7
n=np.dstack([dx,dy,np.ones_like(dx)]);n/=np.linalg.norm(n,axis=2)[:,:,None]
Image.fromarray(np.uint8(np.clip(n*.5+.5,0,1)*255)).save(out/'RockDetailNormal.png')
soil=np.asarray(Image.open(out/'Earth.png').convert('RGB'),dtype=np.float32)/255
gray=soil@np.array([.2126,.7152,.0722]);soil=gray[:,:,None]*np.array([.68,.60,.49])
Image.fromarray(np.uint8(np.clip(soil,0,1)*255)).save(out/'Soil.png')
shutil.copyfile('F:/game2d/Content/Art/Environment/MilitaryBase/Textures/BaseConcrete.png',out/'Concrete.png')
d=Path('F:/SteamLibrary/steamapps/common/Sir, We Have an Orc Problem/swhaop.exe').read_bytes()
base=len(d)-12-struct.unpack_from('<Q',d,len(d)-12)[0]
fb,di=struct.unpack_from('<QQ',d,base+24);at=base+di
count=struct.unpack_from('<I',d,at)[0];at+=4
for _ in range(count):
 n=struct.unpack_from('<I',d,at)[0];at+=4;name=d[at:at+n].rstrip(b'\0').decode();at+=n
 offset,size=struct.unpack_from('<QQ',d,at);at+=36
 if not name.startswith('.godot/imported/orc_anim_2.png-') or not name.endswith('.ctex'):continue
 raw=d[base+fb+offset:base+fb+offset+size];pos=raw.find(b'RIFF');assert pos>=0
 length=struct.unpack_from('<I',raw,pos+4)[0]+8
 im=Image.open(io.BytesIO(raw[pos:pos+length])).convert('RGBA');assert im.size==(192,32)
 target=root/'Content/Art/Units/Orcs.png';im.save(target)
 meta=root/'Content/Art/Sources.json';doc=json.loads(meta.read_text(encoding='utf-8'))
 doc['textures'][0].update(source=name,size=list(im.size),sha256=hashlib.sha256(target.read_bytes()).hexdigest())
 doc['terrain_revision']={'geometry':'continuous eroded cliff, embedded low bedrock, no boulder wall, no trees','grass_source':'prepared_grass_far_packed.dds; color BA and normal RG decoded at 2048','road':'desaturated brown soil, two worn tracks','platforms':'18 chamfered concrete slabs, seams and anchors','orc_animation':'unarmored orc_anim_2.png, six 32x32 frames, original pixels'}
 meta.write_text(json.dumps(doc,ensure_ascii=False,indent=2)+'\n',encoding='utf-8');break
else:raise RuntimeError('Reference orc atlas missing')
for p in (root/'Content/Art').rglob('*.png'):
 im=Image.open(p);assert max(im.size)<=2048,(p,im.size)
print('Imported original green orcs and 2048px terrain fields; all art within 2048px.')
