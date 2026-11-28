"""Give the open photogrammetry surface a back and closed boundary walls."""
from pathlib import Path
import struct,json
import numpy as np
r=Path(__file__).resolve().parents[1];p=r/'Content/Art/PBR';raw=(p/'ScannedCliff.mesh').read_bytes();nv,ni=struct.unpack_from('<II',raw)
v=np.frombuffer(raw,dtype='<f4',offset=8,count=nv*8).reshape(nv,8).copy();t=np.frombuffer(raw,dtype='<i4',offset=8+nv*32,count=ni).reshape(-1,3).copy()
_,canon=np.unique(np.round(v[:,:3],3),axis=0,return_inverse=True)
edges={}
for a,b,c in t:
 for x,y in ((a,b),(b,c),(c,a)):
  key=tuple(sorted((int(canon[x]),int(canon[y]))));edges.setdefault(key,[]).append((int(x),int(y)))
bound=[e[0] for e in edges.values() if len(e)==1]
back=v.copy();back[:,1]-=80;back[:,3:6]*=-1
vertices=np.vstack([v,back]);triangles=[t,t[:,[0,2,1]]+nv]
walls=[]
for a,b in bound:walls.extend([[b,a,a+nv],[b,a+nv,b+nv]])
triangles.append(np.asarray(walls,dtype=np.int32));triangles=np.vstack(triangles).astype('<i4')
mask=np.r_[np.zeros(nv),np.ones(nv)].astype('<f4')
(p/'ScannedCliffSealed.mesh').write_bytes(struct.pack('<II',len(vertices),triangles.size)+vertices.astype('<f4').tobytes()+triangles.tobytes()+mask.tobytes())
(p/'CliffGeometry.json').write_text(json.dumps({'source':'rock_face_01','original_open_boundary_edges':len(bound),'closed_boundary_walls':len(bound),'back_shell_depth_cm':80,'source_front_preserved':True},indent=2))
print('Cliff boundary walls and back surface created.')
