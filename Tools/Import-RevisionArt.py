"""Read-only import of the exact local source materials and weapon sprites."""
from pathlib import Path
import numpy as np
from PIL import Image
import json,shutil,subprocess,os,struct,io
R=Path(__file__).resolve().parents[1];src=R/'.task/revision2/Reference/DualGap/Bitmaps/ng/dual_gap2';out=R/'Content/Art/Terrain'
assert R.drive.upper()=='F:'
temp=R/'.task/revision2/Temp';temp.mkdir(parents=True,exist_ok=True)
os.environ['TEMP']=os.environ['TMP']=str(temp)
if not src.exists():
 subprocess.run(['F:/game3/client/resources/app.asar.unpacked/node_modules/7zip-bin/win/x64/7za.exe','x','-y','-bso0','-bsp0','-o'+str(R/'.task/revision2/Reference/DualGap'),'F:/game3/maps/dual_gap_v2.sd7','Bitmaps/ng/dual_gap2/*','maps/Ground_GrassThickGreen_1k_dnts.dds','maps/Ground_GuiJaggedRockWall_2k_dnts.dds'],check=True)
pack=R/'.task/revision2/Pack';pack.mkdir(parents=True,exist_ok=True)
if not (pack/'gunner_muzzle_flash.png').exists():
 d=Path('F:/SteamLibrary/steamapps/common/Sir, We Have an Orc Problem/swhaop.exe').read_bytes();base=len(d)-12-struct.unpack_from('<Q',d,len(d)-12)[0]
 fb,di=struct.unpack_from('<QQ',d,base+24);at=base+di;count=struct.unpack_from('<I',d,at)[0];at+=4
 wanted={'gunner_muzzle_flash','mortar_shell_frames','cannon_icon','mortar_icon','tesla_coil_icon'}
 for _ in range(count):
  n=struct.unpack_from('<I',d,at)[0];at+=4;name=d[at:at+n].rstrip(b'\0').decode();at+=n;offset,size=struct.unpack_from('<QQ',d,at);at+=36
  stem=name.split('/')[-1].split('.png-')[0]
  if stem not in wanted or not name.endswith('.ctex'):continue
  raw=d[base+fb+offset:base+fb+offset+size];pos=raw.find(b'RIFF');assert pos>=0
  length=struct.unpack_from('<I',raw,pos+4)[0]+8;Image.open(io.BytesIO(raw[pos:pos+length])).convert('RGBA').save(pack/(stem+'.png'))
for name,scale in [('prepared_grass_near_packed',512),('prepared_grass_far_packed',512)]:
 a=np.asarray(Image.open(src/(name+'.dds')).convert('RGBA').resize((scale,scale)),dtype=np.float32)/255
 # The original Dual Gap shader's packed luma/chroma decode, with meadow tint.
 coeff=np.array([.4005052,-.05911364,-.59767967])
 c=(a[:,:,2,None]*2+(a[:,:,3,None]*2-1)*coeff)*np.array([.32,.385,.225])
 c=np.clip(c,0,1)
 Image.fromarray((c*255).astype('uint8')).save(out/('MeadowNatural.png' if 'near' in name else 'MeadowVariation.png'))
Image.open(src/'rock_albedo.dds').convert('RGB').resize((1024,1024),Image.Resampling.LANCZOS).save(out/'RockNatural.png')
maps=R/'.task/revision2/Reference/DualGap/maps'
Image.open(maps/'Ground_GrassThickGreen_1k_dnts.dds').convert('RGB').resize((512,512),Image.Resampling.LANCZOS).save(out/'GrassNormal.png')
Image.open(maps/'Ground_GuiJaggedRockWall_2k_dnts.dds').convert('RGB').resize((1024,1024),Image.Resampling.LANCZOS).save(out/'RockNormal.png')
fx=R/'Content/Art/Effects';fx.mkdir(parents=True,exist_ok=True)
for name,target in [('gunner_muzzle_flash','MuzzleFlash'),('mortar_shell_frames','MortarShell')]:
 shutil.copyfile(R/'.task/revision2/Pack'/(name+'.png'),fx/(target+'.png'))
ui=R/'Content/Art/UI';ui.mkdir(exist_ok=True)
for name,target in [('cannon_icon','GunIcon'),('mortar_icon','MortarIcon'),('tesla_coil_icon','TeslaIcon')]:
 shutil.copyfile(R/'.task/revision2/Pack'/(name+'.png'),ui/(target+'.png'))
(fx/'Source.txt').write_text('Exact source: F:/SteamLibrary/steamapps/common/Sir, We Have an Orc Problem/swhaop.exe\nMuzzleFlash: gunner_muzzle_flash.png, unchanged 4-frame atlas.\nMortarShell: mortar_shell_frames.png, unchanged 5-frame atlas.\nExplosion shader: RGB (8,4,0), alpha 1-smoothstep(.48,.5,length(UV-.5)); life .2s.\nLightning shader: RGBA (1.6,2.4,8,1), width 1 original pixel, life .5s.\nConfirmed from the source SPIR-V shader resources and bindings.gdshaderinc.\n',encoding='utf-8')
env=R/'Content/Art/Environment';env.mkdir(exist_ok=True)
shutil.copyfile('F:/game2d/Content/Art/Environment/Nature/NatureVegetation.png',env/'Vegetation.png')
for p in [*out.glob('*Natural.png'),out/'MeadowVariation.png',*fx.glob('*.png')]:
 im=Image.open(p);assert max(im.size)<=2048;print(p.name,im.size)
