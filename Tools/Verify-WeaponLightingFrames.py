"""Verify actual rendered terrain lighting, smoke and tank running-gear motion.

Run after Launch-Game.ps1 -LightReview at 1600x1000. All writes stay in the
given F: verification folder; no external dependencies beyond NumPy/Pillow.
"""
import argparse
import json
from pathlib import Path
import numpy as np
from PIL import Image

parser=argparse.ArgumentParser()
parser.add_argument('folder',type=Path)
args=parser.parse_args()
folder=args.folder.resolve()
assert folder.drive.upper()=='F:'
checks=[]
def pair(on,off,box):
    images=[Image.open(folder/(name+'.png')).convert('RGB') for name in (on,off)]
    assert all(im.size==(1600,1000) for im in images)
    return np.asarray(images[0].crop(box),dtype=float)-np.asarray(images[1].crop(box),dtype=float)
def check(name,passed,**measurements):
    checks.append(dict(name=name,passed=bool(passed),**measurements))
    print(('PASS ' if passed else 'FAIL ')+name)
for name,box,color in [('Giant',(250,625,1200,850),'violet'),
                      ('Fortress',(250,625,1200,850),'blue')]:
    # These rectangles exclude the beam/projectile itself: they contain terrain.
    d=pair(name+'LightOn',name+'LightOff',box)
    gain=d.mean(axis=(0,1));changed=float(np.mean(np.max(d,axis=2)>5))
    tint=gain[0]>gain[2] if color=='warm' else gain[2]>gain[1] if color=='violet' else gain[2]>gain[0]
    check(name+' physically illuminates terrain with its own colour',gain.mean()>5 and changed>.1 and tint,
          mean_rgb_increase=gain.tolist(),lit_pixel_fraction=changed)
# Check the displayed projectile itself, after HDR bloom and the tone mapper.
# Merely checking the input light/material RGB missed the previous white core.
side=np.asarray(Image.open(folder/'ArtillerySide.png').convert('RGB').crop((710,280,930,370)),dtype=float)
core=side[(side[:,:,0]>220)&(side[:,:,1]>170)]
assert len(core)>150,'Projectile core is missing from the side-view crop'
yellow=(core[:,2]/core[:,0]<.78)&(core[:,1]/core[:,0]>.70)
white=(core.min(axis=1)>235)
mean_core=core.mean(axis=0)
check('projectile core stays yellow rather than white after tone mapping',mean_core[2]/mean_core[0]<.75 and mean_core[1]/mean_core[0]>.75 and white.mean()<.05,
      mean_core_rgb=core.mean(axis=0).tolist(),yellow_core_fraction=float(yellow.mean()),white_core_fraction=float(white.mean()))
d=pair('ArtilleryLightOn','ArtilleryLightOff',(400,470,1100,850))
check('one flying shell no longer lights the distant terrain',abs(d.mean())<2 and np.mean(d.max(axis=2)>5)<.02,
      mean_distant_rgb_increase=d.mean(axis=(0,1)).tolist(),lit_pixel_fraction=float(np.mean(d.max(axis=2)>5)))
d=pair('ElectricTower','ElectricBefore',(500,440,1070,610))
visible=int(np.sum((d[:,:,2]>30)&(d[:,:,1]>15)))
check('native electric beam is visibly rendered between tower and target',visible>1500,
      beam_pixels_above_user_missing_beam_reference=visible)
tracer=np.asarray(Image.open(folder/'NewTracerTower.png').convert('RGB').crop((675,520,755,565)),dtype=float)
visible=int(np.sum(tracer.min(axis=2)>215))
check('new tracer renders as an emissive projectile',visible>30,bright_projectile_pixels=visible)
d=pair('SmokeOnly','SmokeDisabled',(300,260,1150,600))
dark=int(np.sum(d.mean(axis=2)<-3))
check('unlit artillery smoke darkens the scene without any smoke billboard',dark>2000 and d.mean()<-.3,
      darkened_pixels=dark,mean_rgb_change=d.mean(axis=(0,1)).tolist())
tread=np.abs(pair('TracksPhase0','TracksPhase1',(612,574,790,608)))
hull=np.abs(pair('TracksPhase0','TracksPhase1',(640,495,745,540)))
moving=int(np.sum(tread.max(axis=2)>5));hull_change=float(np.mean(hull.max(axis=2)>5))
check('plain tank atlas remains fixed without running gear deformation',moving<100 and tread.mean()<1 and hull_change<.01,
      changed_tread_pixels=moving,hull_changed_fraction=hull_change,
      tread_mean_change=float(tread.mean()),hull_mean_change=float(hull.mean()))
flight=json.loads((folder/'NativeFlightChecks.json').read_text(encoding='utf-8-sig'))
for frame in flight['checks']:
    name=frame['name']
    if name.startswith('Electric'):
        d=pair(name,'ElectricBefore',(500,440,1070,610))
        visible=int(np.sum((d[:,:,2]>30)&(d[:,:,1]>15)))
        check(name+' renders the native beam during an ordinary game tick',frame['passed'] and visible>150,
              beam_pixels=visible,active_particles=frame['particles'])
    else:
        x,y=frame['screen_x'],frame['screen_y']
        pixels=np.asarray(Image.open(folder/(name+'.png')).convert('RGB').crop((int(x)-75,int(y)-75,int(x)+75,int(y)+75)))
        mask=(pixels[:,:,0]>225)&(pixels[:,:,1]>175)&(pixels[:,:,2]<215) if name.startswith('Artillery') else pixels.min(axis=2)>220
        visible=int(np.sum(mask))
        check(name+' shows a flying projectile in the rendered frame',frame['passed'] and visible>15,
              bright_projectile_pixels=visible,screen_position=[x,y])
for prefix in ('Artillery','Tracer'):
    positions=np.array([[f['world_x'],f['world_y'],f['world_z']] for f in flight['checks'] if f['name'].startswith(prefix)])
    distance=float(np.linalg.norm(positions[-1]-positions[0]))
    check(prefix+' projectile moves between captured game frames',distance>100,travel_cm=distance)
# The user approved this luminous width. Count the bright beam in a narrow
# strip along its path, excluding the broad ground illumination below it.
reference=Path(__file__).resolve().parents[1]/'Design/LightningReference.png'
xs=np.arange(500,1070);ys=403+(1140-xs)*257/770;offset=np.arange(-35,36)
def beam_width(path):
    im=np.asarray(Image.open(path).convert('RGB'),dtype=float)
    band=im[(ys[None,:]+offset[:,None]).round().astype(int),xs[None,:]]
    bright=(band[:,:,0]>220)&(band[:,:,1]>230)&(band[:,:,2]>235)
    return float(np.median(bright.sum(axis=0)))
approved=beam_width(reference)
widths=[beam_width(folder/('ElectricFlight'+str(i)+'.png')) for i in (1,2,3)]
# The original preset has authored opacity/width curves. Record its phases
# against the reference instead of overriding those curves to force equality.
(folder/'NativeBeamWidthMeasurements.json').write_text(json.dumps(dict(approved_width_pixels=approved,phase_width_pixels=widths,mode='original Beam_00 authored curves'),indent=2)+'\n')
# Ribbon emitters maintain internal source-history time; their visible output
# and travel are checked above. This elapsed clock check applies to the beam.
ages=[f for f in flight['checks'] if f['name'].startswith('Electric')]
check('native particles follow gameplay time without ageing early on slow frames',
      all(f['particle_sim_age']<=f['time']+.06 for f in ages),
      maximum_particle_time_lead=max(f['particle_sim_age']-f['time'] for f in ages))
passed=all(c['passed'] for c in checks)
(folder/'RenderedFrameChecks.json').write_text(json.dumps(dict(passed=passed,checks=checks),indent=2)+'\n',encoding='utf-8')
raise SystemExit(0 if passed else 1)
