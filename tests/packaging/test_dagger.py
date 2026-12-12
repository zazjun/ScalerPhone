"""Exercise the 1.0.0 Dagger contract on a local, owner-supplied pair."""
from pathlib import Path
import argparse, hashlib, io, sys, zipfile
sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tools/packaging'))
import dagger_candidate as c
def modified(path,key,value):
    z=c.contents(path)
    z[key]=value
    out=io.BytesIO()
    with zipfile.ZipFile(out,'w') as q:
        for k,d in z.items():
            q.writestr(k,d)
    out.seek(0)
    return out
def run(f,z):
    print(c.verify(f,z))
    def reject(full,overlay):
        try:
            c.verify(full,overlay)
        except (ValueError, zipfile.BadZipFile) as exc:
            print('REJECT',exc)
            return
        raise RuntimeError('bad pair accepted')
    reject(f,f);reject(z,f);reject(f,modified(z,c.SCREEN,b'corrupt'))
    reject(f,modified(z,'ScalerPhone.esp',c.contents(f)['ScalerPhone.esp']))
    reject(f,modified(z,c.PAIR,c.overlay('0'*64)[c.PAIR]))
    reject(modified(f,'ScalerPhone.esp',c.contents(z)['ScalerPhone.esp']),z)
    reject(modified(f,'SKSE/Plugins/ScalerPhone.ini',b''),z)
    reject(modified(f,'SKSE/Plugins/ScalerPhone.dll',b''),z)
    reject(modified(f,next(iter(c.CONFIG)),b'{}'),z)
    reject(modified(f,next(k for k in c.signatures() if k.endswith('.hkx')),b'fake'),z)
    print('PASS 10 rejection controls')
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('full',type=Path);ap.add_argument('chinese',type=Path)
    args=ap.parse_args()
    run(args.full,args.chinese)