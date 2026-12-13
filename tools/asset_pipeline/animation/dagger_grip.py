"""ScalerPhone first-person build. Run with Blender 4.5.17 / PyNifly 30.4.0.
Input: licensed SSE BSA and owner-held, approved grip masters. No unpacked vanilla assets.
Only the 21 phone-side indices are sampled. Keep destination animation timing and all other tracks.
"""
import sys, argparse, struct, hashlib, zlib, json, math, copy
from pathlib import Path
from mathutils import Quaternion,Matrix,Vector
from io_scene_nifly.hkx import anim_skyrim as hk
from io_scene_nifly import bl_info
import numpy as np

def lz4_block(data, expected_size):
    """Decode the raw LZ4 block stored by SSE BSA v105."""
    out = bytearray()
    pos = 0

    def length(n):
        nonlocal pos
        if n == 15:
            while True:
                extra = data[pos]
                pos += 1
                n += extra
                if extra != 255:
                    break
        return n

    while pos < len(data):
        token = data[pos]
        pos += 1
        count = length(token >> 4)
        out.extend(data[pos:pos + count])
        pos += count
        if pos == len(data):
            break
        offset, = struct.unpack_from("<H", data, pos)
        pos += 2
        count = length(token & 15) + 4
        if not 0 < offset <= len(out):
            raise ValueError(f"Invalid LZ4 offset {offset}")
        pattern = out[-offset:]
        out.extend((pattern * ((count + offset - 1) // offset))[:count])
    if expected_size is not None and len(out) != expected_size:
        raise ValueError(f"LZ4 size {len(out)} != {expected_size}")
    return bytes(out)


def lz4_frame(data, expected_size):
    if data[:4] != bytes.fromhex("04224d18"):
        return lz4_block(data, expected_size)
    flags = data[4]
    if not flags & 0x20:
        raise ValueError("BSA LZ4 blocks must be independent")
    pos = 7 + (8 if flags & 8 else 0) + (4 if flags & 1 else 0)
    out = bytearray()
    while size := struct.unpack_from("<I", data, pos)[0]:
        pos += 4
        end = pos + (size & 0x7fffffff)
        block = data[pos:end]
        out.extend(block if size & 0x80000000 else lz4_block(block, None))
        pos = end + (4 if flags & 0x10 else 0)
    if len(out) != expected_size:
        raise ValueError(f"LZ4 frame size {len(out)} != {expected_size}")
    return bytes(out)


class Bsa:
    def __init__(self, path):
        self.path = path
        self.entries = {}
        with path.open("rb") as f:
            magic, self.version, offset, self.flags, folders, files, _, size, _ = (
                struct.unpack("<4s8I", f.read(36)))
            if magic != b"BSA\0" or self.version not in (104, 105):
                raise ValueError(f"Unsupported Skyrim BSA: {path}")
            f.seek(offset)
            record = struct.Struct("<QIIQ" if self.version == 105 else "<QII")
            counts = [record.unpack(f.read(record.size))[1] for _ in range(folders)]
            records = []
            for count in counts:
                folder = f.read(f.read(1)[0]).rstrip(b"\0").decode("utf-8", "replace")
                for _ in range(count):
                    _, packed_size, file_offset = struct.unpack("<QII", f.read(16))
                    records.append((folder, packed_size, file_offset))
            names = f.read(size).split(b"\0")[:files]
            for name, (folder, packed_size, offset) in zip(names, records, strict=True):
                key = (folder + "\\" + name.decode("utf-8", "replace")).replace("\\", "/")
                self.entries[key.lower()] = packed_size, offset

    def read(self, key):
        size, offset = self.entries[key]
        compressed = bool(self.flags & 4) ^ bool(size & 0x40000000)
        with self.path.open("rb") as f:
            f.seek(offset)
            data = f.read(size & 0x3fffffff)
        if self.flags & 0x100:
            data = data[1 + data[0]:]
        if compressed:
            expected, = struct.unpack_from("<I", data)
            return (lz4_frame(data[4:], expected) if self.version == 105
                    else zlib.decompress(data[4:]))
        return data


def release_metadata_unchanged(base, readback):
    values = {key: getattr(base, key) == getattr(readback, key) for key in (
        "duration", "num_frames", "num_tracks", "annotations", "float_tracks",
        "float_slot_indices", "root_motion", "blend_hint", "original_skeleton_name")}
    values["frame_duration_within_legacy_1e_8"] = abs(base.frame_duration - readback.frame_duration) < 1e-8
    values["track_binding_order_exact"] = (
        (base.track_to_bone_indices or list(range(base.num_tracks)))
        == (readback.track_to_bone_indices or list(range(readback.num_tracks))))
    return values


GRIPS={
  "staffmagicright_1stp_run.hkx": "2a4fe4f370568027ca3fdd4c381ffe6d3a5280211c5390e9e7b0dbc901d548c3",
  "staffmagicright_1stp_walk.hkx": "8bd945dfd89587908553d3dda5419973be35ed5809278cac25822bd1acfb891d",
  "staffmagic_1stp_run.hkx": "d8fc046917f4e01387892a66870fff2156d43f371bfd3474021339cf3b299683",
  "staffmagic_1stp_walk.hkx": "b9c2724fec095e11c425030bd7e525193b0bbee72ae28378a9f8b3c0b47defeb",
  "staffright_idle.hkx": "d2d6f4b7d18a32799a592b02c45715e9d2f2655e12a070616cea3f8f7a6ef3a6",
  "staff_idle.hkx": "98a781be19d5e54cc51202ccff59945f0e009060cc2e0d60514b456c3267acc0"
}
ORDER={'L':['staff_idle','staffmagic_1stp_walk','staffmagic_1stp_run'],
       'R':['staffright_idle','staffmagicright_1stp_walk','staffmagicright_1stp_run']}
INDICES={'L':[28,29,38,42,52,53,*range(67,82)],'R':[31,32,39,43,56,57,*range(82,97)]}
COMMON=['1hm_idle','dw1hm1hmidle','1hm_1stp_walk','1hm_1stp_run','1hm_1stp_turnleft','1hm_1stp_turnright',
        'dw_1stp_turnleft','dw_1stp_turnright','mt_sprintforwardsword','dw_sprintforwardsword','dag_equip','dag_unequip']
LEFT=['1hmlefthand_1stp_walk','1hmlefthand_1stp_run','dw_shieldadjustment',
      '1hm_equip','1hm_unequip','h2h_equip','h2h_unequip','mrh_equip','mrh_unequip',
      'axe_equip','axe_unequip','mac_equip','mac_unequip']
PREFIX='meshes/actors/character/_1stperson/animations/'
OAR=PREFIX+'OpenAnimationReplacer/ScalerPhone/'
def digest(b):return hashlib.sha256(b).hexdigest()
def mapped(c):
    indices=c.track_to_bone_indices or list(range(c.num_tracks))
    if len(set(indices))!=len(indices):raise ValueError('Duplicate binding')
    return dict(zip(indices,c.tracks,strict=True))
def qs(a,b,t):
    if t<=0:return list(a)
    if t>=1:return list(b)
    q=Quaternion((a[3],*a[:3])).normalized().slerp(Quaternion((b[3],*b[:3])).normalized(),t)
    return [*q[1:],q.w]
def cliprole(k):
    return 1 if k.endswith('walk') else 2 if k.endswith('run') or 'sprint' in k else 0
def point_frame(tracks,parents,index,j):
    track=tracks[index]
    rot=track.rotations[j]
    local=Matrix.LocRotScale(Vector(track.translations[j]),Quaternion((rot[3],*rot[:3])).normalized(),Vector(track.scales[j]))
    parent=parents[index]
    return point_frame(tracks,parents,parent,j)@local if parent>=0 else local
def xyzw(q):
    q=q.normalized()
    return [*q[1:],q.w]
def fit(side,target,source,indices,t,a,b,alpha,raise_fraction,rig):
    # Offline retarget in the original skeleton. Keep each shoulder, parent,
    # both segment lengths and all shared/controller tracks in the destination.
    i,j,k=indices[:3]
    p=rig.parents
    def pt(h):
        u=point_frame(source,p,h,a)
        return u.lerp(point_frame(source,p,h,b),alpha) if alpha>0 else u
    master_upper,master_elbow,master_hand=map(pt,(i,j,k))
    base=point_frame(target,p,p[i],t)
    shoulder=point_frame(target,p,i,t).translation
    length1=Vector(target[j].translations[t]).length
    length2=Vector(target[k].translations[t]).length
    # Both endpoints come from the accepted hand. Lower below the view on
    # the out-of-view part only, rather than adopting a blade's wrist roll.
    goal=master_hand.translation+Vector((2 if side=='R' else -2,-5,-21))*(1-raise_fraction)
    aim=goal-shoulder
    n=aim.length
    # Never stretch a segment or move an ancestor to force a contact.
    # Hidden early poses can fold the clavicle out of reach. Project only
    # the travel sample, and require exact agreement at the ready endpoint.
    if n>length1+length2-.5:
        assert raise_fraction < 1.,(side,t,n,raise_fraction)
        print('TRAVEL_CLAMP',side,t,round(n,3),round(base.to_scale()[0],4))
        n=length1+length2-.5
        goal=shoulder+aim.normalized()*n
    assert abs(length1-length2)<n<length1+length2,(side,t,n)
    aim.normalize()
    pole=master_elbow.translation-master_upper.translation
    pole=pole-aim*pole.dot(aim)
    assert pole.length>1e-3
    forward=(length1**2-length2**2+n**2)/(2*n)
    elbow=shoulder+aim*forward+pole.normalized()*math.sqrt(max(0,length1**2-forward**2))
    def turn(raw,axis,goal):
        q=raw.to_quaternion()
        return (q@Vector(axis)).rotation_difference(goal)@q
    upper=turn(master_upper,target[j].translations[t],elbow-shoulder)
    lower=turn(master_elbow,target[k].translations[t],goal-elbow)
    return {i:xyzw(base.to_quaternion().inverted()@upper),
            j:xyzw(upper.inverted()@lower),k:xyzw(lower.inverted()@master_hand.to_quaternion())}
def right_dagger_draw_rotations(native, ready, blend):
    """Keep frame-by-frame vanilla draw, progressively aligning only the right-arm endpoint.
    Slerp the local endpoint correction, not the animation frames, and never re-time the clip.
    """
    q_native = Quaternion((native[3], *native[:3])).normalized()
    q_ready = Quaternion((ready[3], *ready[:3])).normalized()
    return lambda sample: xyzw(
        Quaternion((sample[3], *sample[:3])).normalized()
        @ Quaternion().slerp(q_native.inverted() @ q_ready, blend))


def build(side,stem,bank,inputs,path,rig):
    tgt=stem+'.hkx'
    raw=bank.read(PREFIX+tgt)
    ref=hk._parse_animation_hkx(raw)
    assert ref.blend_hint==0,(stem,ref.blend_hint)
    clip=copy.deepcopy(ref)
    idx=INDICES[side]; anchor=idx[3]
    ids=[anchor] if stem=='dw_shieldadjustment' else idx
    incoming=inputs[ORDER[side][cliprole(stem)]+'.hkx']
    source=mapped(incoming);out=mapped(clip)
    assert set(out)==({42} if len(ids)==1 else set(range(99))),(stem,list(out))
    transition=stem.endswith('equip')
    native_draw = side == 'R' and stem == 'dag_equip'
    native_sheath = side == 'R' and stem == 'dag_unequip'
    if native_draw or native_sheath:
        # No fabricated world-space translate. Keep the native reach and pull;
        # derive the finishing rotations from the previously accepted ready pose.
        endpoint = 0 if native_sheath else clip.num_frames - 1
        ready = fit(side, out, source, idx, endpoint, 0, 0, 0., 1., rig)
        native_endpoint = {i: tuple(out[i].rotations[endpoint]) for i in idx[:3]}
    print('ADAPT',side,stem,len(out),clip.num_frames,flush=True)
    for t in range(clip.num_frames):
        f=t/(clip.num_frames-1)
        x=(0 if transition else f)*(incoming.num_frames-1)
        a=int(x);b=min(a+1,incoming.num_frames-1)
        ease=1
        if transition:
            r=1-f if stem.endswith('unequip') else f
            p=max(0,min(1,(r-.14)/.72));ease=p*p*(3-2*p)
        if native_draw or native_sheath:
            # Draw follows the original RC7 trajectory. For sheath, start at
            # the fitted ready pose, fade only the local grip correction, and
            # take the last six frame intervals directly from native sheath.
            # Timing, annotations, translations and unrelated tracks stay.
            phase = 1. - f if native_sheath else f
            p = max(0., min(1., (phase - .15) / .85))
            blend = p*p*(3. - 2.*p)
            solution = {i: right_dagger_draw_rotations(
                native_endpoint[i], ready[i], blend)(out[i].rotations[t])
                for i in idx[:3]}
        else:
            solution=fit(side,out,source,idx,t,a,b,x-a,ease,rig) if len(ids)>1 else {}
        for i in ids:
            tr=out[i];src=source[i]
            q=qs(src.rotations[a],src.rotations[b],x-a)
            q=solution.get(i,q)
            if t and np.dot(tr.rotations[t-1],q)<0:q=[-j for j in q]
            tr.rotations[t]=q
            if i==anchor:
                tr.translations[t]=list(src.translations[0])
    clip.compression='INTERLEAVED'
    dest=path/tgt
    assert not dest.exists()
    hk.write_skyrim_animation(str(dest),clip,ptr_size=8)
    data=dest.read_bytes()
    assert data!=raw
    final=hk._parse_animation_hkx(data)
    meta=release_metadata_unchanged(ref,final)
    assert all(meta.values()),(stem,meta)
    got=mapped(final);changed=[]
    peak=0.
    for i,track in mapped(ref).items():
        chk=got[i]
        for key in ['translations','rotations','scales']:
            r=np.asarray(getattr(track,key),dtype=np.float32)
            a=np.asarray(getattr(chk,key),dtype=np.float32)
            assert np.isfinite(a).all() and r.shape==a.shape
            diff=np.max(np.abs(r-a))
            if (i not in ids or key=='scales' or (key=='translations' and i!=anchor)):
                peak=max(peak,float(diff));assert diff<1e-5,(stem,i,key,diff)
            elif diff>1e-5:changed.append(i)
    assert set(changed)==set(ids),(stem,set(ids)-set(changed))
    return dict(stock=digest(raw),result=digest(data),n=final.num_frames,seconds=final.duration,
                annotations=len(final.annotations),floats=len(final.float_tracks or []),indices=sorted(set(changed)),max_other=peak)
def emit(f,data):
    with f.open('x',encoding='utf8')as stream:json.dump(data,stream,indent=2);stream.write('\n')
def build_all(bsa,masters,output,skeleton):
    assert __debug__ and bl_info['version']==(30,4,0)
    assert digest(bsa.read_bytes()) in {
        'd91c3e6c2adf8ec96886bc9b2ba1a1a5044465735b8d7401b22c4e10542ceddd',  # SE 1.5.97
        'f2e1bf18f6498d637998808a06ecf17220d17d123eceddbb796eced8b68dc68a',  # AE 1.6.1170
    }
    bank=Bsa(bsa);inputs={}
    assert digest(skeleton.read_bytes())=='c4e728057b9dfd83232c8d04b3fe0b021afeb013e169985b28f094f627de0770'
    rig=hk.load_skyrim_skeleton(str(skeleton))
    for name,pin in GRIPS.items():
        raw=(masters/name).read_bytes()
        assert digest(raw)==pin
        inputs[name]=hk._parse_animation_hkx(raw)
    output.mkdir()
    results={}
    top=output/OAR;top.mkdir(parents=True)
    emit(top/'config.json',dict(name='ScalerPhone',author='ScalerPhone project',description='Handset-specific first-person grips.'))
    for side,cfg in zip('LR',[{"name":"1P_Left_Staff","priority":101,"replaceOnLoop":True,"interruptible":True,"conditions":[{"condition":"IsForm","requiredVersion":"1.0.0.0","Form":{"pluginName":"Skyrim.esm","formID":"14"}},{"condition":"IsEquipped","requiredVersion":"1.0.0.0","Form":{"pluginName":"ScalerPhone.esp","formID":"800"},"Left hand":True}]},{"name":"1P_Right_Staff","priority":240000006,"replaceOnLoop":True,"interruptible":True,"conditions":[{"condition":"IsForm","requiredVersion":"1.0.0.0","Form":{"pluginName":"Skyrim.esm","formID":"14"}},{"condition":"IsEquipped","requiredVersion":"1.0.0.0","Form":{"pluginName":"ScalerPhone.esp","formID":"800"},"Left hand":False}]}]):
        cfg['name']=cfg['name'].replace('Staff','Dagger')
        cfg['conditions'].append({**cfg['conditions'][-1],'Left hand':side!='L','negated':True})
        dst=top/cfg['name'];dst.mkdir()
        emit(dst/'config.json',cfg)
        for stem in COMMON+(LEFT if side=='L' else []):
            results[side+'/'+stem]=build(side,stem,bank,inputs,dst,rig)
    emit(output/'derived.json',results)
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    for key in ('bsa','masters','out','skeleton'):ap.add_argument('--'+key,required=True,type=Path)
    args=ap.parse_args(sys.argv[sys.argv.index('--')+1:])
    build_all(args.bsa,args.masters,args.out,args.skeleton)