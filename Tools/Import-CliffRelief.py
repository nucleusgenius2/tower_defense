"""Bake a warped native Dual Gap cliff strip, preserving painted mineral detail.

The original archives are only read. Final shader texture: 2048x512.
"""
from pathlib import Path
import struct,io,os,subprocess
import numpy as np
from PIL import Image
r=Path(__file__).resolve().parents[1]
task=r/'.task/terrain-rebuild';maps=task/'Reference/DualGap/maps'
temp=task/'Temp';temp.mkdir(parents=True,exist_ok=True)
os.environ['TEMP']=os.environ['TMP']=str(temp)
assert r.drive.upper()=='F:'
if not (maps/'gap_32x.smt').exists():
 subprocess.run(['F:/game3/client/resources/app.asar.unpacked/node_modules/7zip-bin/win/x64/7za.exe','x','-y','-bso0','-bsp0','-o'+str(maps.parent),'F:/game3/maps/dual_gap_v2.sd7','maps/gap_32x.smf','maps/gap_32x.smt'],check=True)
smf=(maps/'gap_32x.smf').read_bytes();smt=(maps/'gap_32x.smt').read_bytes()
v,ident,nx,ny,sq,tex,ts,lo,hi,hp,tp,tilesp,mini,metal,feature,extra=struct.unpack_from('<7i2f7i',smf,16)
hf=np.frombuffer(smf,dtype='<u2',offset=hp,count=(nx+1)*(ny+1)).reshape(ny+1,nx+1).astype(np.float32)/65535*(hi-lo)+lo
at=tilesp;nf,nt=struct.unpack_from('<II',smf,at);at+=8
for _ in range(nf):
 ntiles=struct.unpack_from('<I',smf,at)[0];at+=4;end=smf.index(0,at);at=end+1
tiles=np.frombuffer(smf,dtype='<i4',offset=at,count=(nx//4)*(ny//4)).reshape(ny//4,nx//4)
assert smt[:15]==b'spring tilefile';assert struct.unpack_from('<4i',smt,16)==(1,nt,32,1)
def dds(w,h,b):
 return b'DDS '+struct.pack('<7I',124,0x81007,h,w,len(b),0,0)+bytes(44)+struct.pack('<8I',32,4,0x31545844,0,0,0,0,0)+struct.pack('<5I',0x1000,0,0,0,0)+b
# Source color is reconstructed only for the requested cliff region.
x0,x1=3456,12832;y0,y1=0,3072
native=Image.new('RGB',(x1-x0,y1-y0))
for ty in range(y0//32,y1//32):
 for tx in range(x0//32,x1//32):
  i=int(tiles[ty,tx]);off=32+i*680
  im=Image.open(io.BytesIO(dds(32,32,smt[off:off+512]))).convert('RGB')
  native.paste(im,(tx*32-x0,ty*32-y0))
native=np.asarray(native)
W,H=2048,512
sx=np.linspace(220,800,W)*2
ix=np.floor(sx).astype(int);fx=sx-ix
columns=hf[:,ix]*(1-fx)+hf[:,ix+1]*fx
bottom=np.zeros(W);peak=np.zeros(W)
for x in range(W):
 c=columns[:,x];bottom[x]=float(np.median(c[360:390]));peak[x]=float(c[:360].max())
t=np.linspace(0,1,H)[:,None]
sy=np.broadcast_to((190-123*t)*2,(H,W))
iy=np.floor(sy).astype(int);fy=sy-iy
rows=columns[iy,np.arange(W)[None,:]]*(1-fy)+columns[iy+1,np.arange(W)[None,:]]*fy
height=np.clip((rows-bottom)/(peak-bottom),0,1)
# Preserve the source contour and all relative x/y positions. Only the back shelf
# is blended to a level terrace; individual columns are never stretched.
cap=np.clip((t-.73)/.27,0,1);cap=cap*cap*(3-2*cap)
height=height+(1-height)*cap
height[:3]*=np.linspace(0,1,3)[:,None]
out=r/'Content/Art/Terrain'
header=struct.pack('<II',W,H)
(out/'CliffRelief.bin').write_bytes(header+np.uint16(height*65535).astype('<u2').tobytes())
px=np.broadcast_to(sx[None,:]*8-x0,(H,W));py=sy*8-y0
px=np.clip(px,0,native.shape[1]-1.01);py=np.clip(py,0,native.shape[0]-1.01)
xx=px.astype(int);yy=py.astype(int);dx=(px-xx)[:,:,None];dy=(py-yy)[:,:,None]
color=(native[yy,xx]*(1-dx)+native[yy,xx+1]*dx)*(1-dy)+(native[yy+1,xx]*(1-dx)+native[yy+1,xx+1]*dx)*dy
# The alpha is mineral coverage, keeping original grass flecks out of the new rock.
green=(color[:,:,1]-(color[:,:,0]+color[:,:,2])*.5)/255
mask=np.clip((.078-green)/.065,0,1)
color=np.clip(color*1.35,0,255)
Image.fromarray(np.uint8(np.dstack([color,mask*255]))).save(out/'CliffNative.png')
print('Native cliff imported: 2048x512 color/coverage and matching 16-bit relief.',flush=True)
