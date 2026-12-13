"""Final left-hand authoring step; run in Blender with PyNifly, never in packaging."""
import argparse
from pathlib import Path
import json
import sys
import numpy as np
import dagger_grip as dg
from dagger_grip import Quaternion, Vector

def q(x):return Quaternion((x[3],*x[:3])).normalized()

plans={'1hm_equip':(28,43),'dag_equip':(21,35),'axe_equip':(19,35),'mac_equip':(19,35),'staffright_equip':(9,21),'mrh_equip':(0,10)}
def ease(x):
 t=min(1,max(0,x));return t*t*(3-2*t)
def xy(u):return dg.xyzw(u)
def stage(nm,bank,donor_bytes):
 c=dg.hk._parse_animation_hkx(donor_bytes);native=dg.mapped(dg.hk._parse_animation_hkx(bank.read(dg.PREFIX+nm+'.hkx')))
 dst=dg.mapped(c);start,end=plans[nm];N=c.num_frames
 for k in (28,29,38):
  b=native[k].rotations;r=dst[k].rotations
  def put(t,val):
   val=xy(val)
   if np.dot(val,r[t-1])<0:val=[-j for j in val]
   r[t]=val
  b0=q(b[0]).inverted()@q(r[0])
  # Keep the native miniature reach and recoil of this hand; post-contact articulations use
  # Joint-specific lead, follow and settle. Upper, forearm and wrist move around their actual pivots.
  def source(f):

   if nm=='1hm_equip':
    # blend second loaded reach, not the first sword-hand grip pose
    if 10<=f<26:return q(b[10]).slerp(q(b[8]),ease((f-10)/4)).slerp(q(b[26]),ease((f-16)/10))
   if nm=='staffright_equip'and f>4:return q(b[4]).slerp(q(b[0]),ease((f-4)/5))
   return q(b[f])@Quaternion().slerp(b0,1-ease(f/max(1,min(10,start))))
  for t in range(1,start+1):put(t,source(t))
  # retain dynamic non-collinear joint orientation relative to native staging; no positional curve.
  for t in range(start+1,N-1):
   u= (t-start)/(end-start)
   if k==28:w0=ease(u/.97)
   if k==29:w0=ease((u-.09)/.85)
   if k==38:w0=ease((u-.17)/.83)
   if nm=='staffright_equip':
    # rotate wrist underarm early while the right staff rises, then follow through
    w0=ease((u+{28:.023,29:-.035,38:-.10}[k])/{28:.92,29:.93,38:.90}[k])
   if nm=='mrh_equip':
    w0=({28:[0,.074,.20,.33,.469,.55,.65,.73,.82,.93,1],29:[0,.040,.16,.29,.43,.492,.56,.66,.76,.87,1],38:[0,.005,.062,.19,.383,.457,.54,.64,.75,.91,1]})[k][t]
   put(t,source(t).slerp(q(r[-1]),w0))
 return c
donors={'1hm_equip': 'f760772ad1e6524640a45dccfd606ac29e5188ec5d1b04089b15666020362fee', 'dag_equip': '18dc86194fdacd4c0a9c1e0fdf7371ff5031b64111eb33275d871e7c712d65c3', 'axe_equip': '7c9eae46d2ac6eab5243b989faaf37e4bd761201f9238c358e8f654ef965c59e', 'mac_equip': '99ccf5d7c40717974be3e0f4e9862df6a563adbe1457de87ce567f3b9a0e7bcb', 'staffright_equip': 'dd9e822999fdd0e52076d16556c8ee033b2bad1e00970d6e1a8673a45b863278', 'mrh_equip': '06bf668ec32f868509a4af024a4f9e2126c619b8db1d6264183d2722f4d35ae0'}

def main():
 args=argparse.ArgumentParser(description=__doc__)
 args.add_argument("clip",choices=sorted(plans))
 args.add_argument("--bsa",type=Path,required=True)
 args.add_argument("--donor",type=Path,required=True)
 args.add_argument("--out",type=Path,required=True)
 a=args.parse_args(sys.argv[sys.argv.index("--")+1:])
 if a.out.exists():raise ValueError("output already exists")
 done=Path(__file__).resolve().parents[3]/"assets/animations/1p_dagger/provenance-v1.0.0.json"
 p=json.loads(done.read_bytes())
 raw=a.donor.read_bytes()
 if dg.digest(raw)!=donors[a.clip]:raise ValueError("unreviewed donor")
 if dg.digest(a.bsa.read_bytes()) not in (
    p["se_1.5.97_bsa_sha256"],p["ae_1.6.1170_bsa_sha256"]):raise ValueError("wrong native archive")
 bank=dg.Bsa(a.bsa)
 row=p["clips"]["1P_Left_Dagger/"+a.clip+".hkx"]
 if dg.digest(bank.read(dg.PREFIX+a.clip+".hkx"))!=row["native_sha256"]:raise ValueError("wrong native clip")
 c=stage(a.clip,bank,raw)
 dg.hk.write_skyrim_animation(str(a.out),c,ptr_size=8)
 if dg.digest(a.out.read_bytes())!=row["modified_sha256"]:
    raise ValueError("output differs from frozen bytes; not eligible for packaging")
if __name__=="__main__":main()
