"""Import terrain texture fields from local references."""
from pathlib import Path
import os,subprocess,shutil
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
for p in (root/'Content/Art').rglob('*.png'):
 im=Image.open(p);assert max(im.size)<=2048,(p,im.size)
print('Imported terrain fields; all art within 2048px.')
