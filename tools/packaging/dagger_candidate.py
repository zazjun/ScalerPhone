"""Pinned local assembly of v1.0.0-RC6 for SE 1.5.97 and AE 1.6.1170, never a public-release action."""
import argparse, hashlib, json, posixpath, re, zipfile
from pathlib import Path
REPO = Path(__file__).resolve().parents[2]
BASE = {
    "Notices/GTS-Apache-2.0.txt": "b851b2fa8976ee62d10f72e91fd1a15a648c839460568efa11f7d8ae97487c68",
    "Notices/commonlibsse-ng-gts.txt": "253d41f9a66509071e71deeafaad01d9cd5e1d0e235f38d988f33d4f54cb0fe2",
    "Notices/fmt.txt": "25b5db04aa6070c12ac518b91cbd0a59725c050ecb091456e6ebc3d3eeb369cf",
    "Notices/rapidcsv.txt": "2a07f96569e2cb61824a7cfad718c931ebb43e74338f492d720caff920309a6c",
    "Notices/spdlog.txt": "d8cfaae20761042ac00dff862a1a9f31a437cbe337ea9aa8c13285222b7086c5",
    "Notices/xbyak.txt": "7e411d5c5d38501a504843f58afb6824439c828872b35d2ff1e892e73fd1a30d",
    "Notices/zlib.txt": "439c75ab12b340c5362b9d4b08ff05ec3a4d0eb7667a6fff49a9b16d8795c78e",
    "PrismaUI/views/ScalerPhone/PhonePresentation.js": "c6f3a20e936a38a49276c9ebc1e20982b9534638ceedc374734f9ce582ca5853",
    "PrismaUI/views/ScalerPhone/PhoneView.js": "03ae410eae696a4f4c94631145487059527faa43dd3d610f931eddd0ee36c929",
    "PrismaUI/views/ScalerPhone/SizeScaler.html": "e9dea398126681afaa3879dc0591b6eca226651579ab0c8322c7281a0354755a",
    "SKSE/Plugins/ScalerPhone.dll": "45214dfcfd4752181df32dd602809c7c9ee9f12ab606146c3c742638366161a4",
    "ScalerPhone.defaults.ini": "192d7c67ebaa706000b54d01b01ae0c6cba668818320c3c56f69f24c1f285e44",
    "ScalerPhone/Languages/en.ini": "8cb9a44ef5ee7d99c93ac18533fbef64b698b61b77a5e5bf56c3bae65061ec70",
    "ScalerPhone/Languages/zh-CN.ini": "e63cd70ac840c4c111c6bef2bc4ef425e8b9d886239a3e1c5cbb30ffcd86dc4f",
    "Scripts/ScalerPhoneNative.pex": "8f7ad8d8dcc79d7ac06a3ef3ba2ad7db56902a49e09933eeb005808c3664f309",
    "Scripts/ScalerPhonePowerEffect.pex": "4d67a89c7d424c98e136c945b2827dd556998bfd5cee55b44661bf2ca397f07e",
    "meshes/ScalerPhone/Handset.nif": "1bcfaa8d8d4e393ce561c35425f59806bf6b349ecff73af951c81c54ce6c8dec",
    "meshes/ScalerPhone/Handset1stPerson.nif": "61dd6665513a6404d79810b6a1b4d6bec73ec26513fc8e8bb361e694aa85189d",
    "textures/ScalerPhone/Case.dds": "9f5330d69806271206f7dbe23492833364eb2657eeda4efd5a37b28e67bb97f8",
    "textures/ScalerPhone/Case_n.dds": "5152edc2279fe20386d87c91b676471dc61dd10fc8983b5988185a6be2d0a35a",
    "textures/ScalerPhone/Flat_n.dds": "951ddf817c2f9ba11bd4f3af3f4e217e8646b0ba7eb13ca21d9a659872c11a60",
    "textures/ScalerPhone/Screen.dds": "812b04a42d47c98fd47da0e6185ff11a9200a897bfd2d67635891230fa4f4f98",
    "textures/ScalerPhone/ScreenPreview.png": "db31e739d93b2a3a2db8c84119d87f90ff14056827559efffb9e4b1996bf67b2"
}
CONFIG = {
    "meshes/actors/character/_1stperson/animations/OpenAnimationReplacer/ScalerPhone/config.json": "cf6779272f78d38420e3555538186db4b40e8d28e20d47b6fdd43870775a6a24",
    "meshes/actors/character/_1stperson/animations/OpenAnimationReplacer/ScalerPhone/1P_Left_Dagger/config.json": "e944b721284b47d76493e581cecea118e228dac75e37303b3cf81700ab97c25a",
    "meshes/actors/character/_1stperson/animations/OpenAnimationReplacer/ScalerPhone/1P_Right_Dagger/config.json": "f81df59e59f2b588fc84a30696b3160cb97e01368a1702711504429341d53ee2"
}
EN = 'a27498fcf75fe6053a7691a8740160f9b259aa99babd2aa1eb04acd996e6abaf'
ZH = 'e20c152c96cabe39ad1e29ddb3086da32ea42d4ac15d5ed506a87de590130c7b'
ZSCREEN = 'a56bee88489ea496d81c7d9bfdbfbe71daefebfe58791396266cc7dcfb2a24bf'
FULL = 'ScalerPhone-v1.0.0-RC6.zip'
CHINESE = 'ScalerPhone-v1.0.0-RC6-Chinese.zip'
ROOT = 'assets/animations/1p_dagger'
ID = 'ScalerPhone_Package.json'
PAIR = 'ScalerPhone_Chinese_Pair.json'
LICENSE_SHA = 'cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30'
NOTICE_SHA = '1407bdd5baa84194c1ce11afd0a3c3bba8cc3632f4c8549f7533a2b82e0f940b'
SCREEN = 'textures/ScalerPhone/Screen.dds'
OAR = 'meshes/actors/character/_1stperson/animations/OpenAnimationReplacer/ScalerPhone/'
def require(ok, message):
    if not ok:
        raise ValueError(message)
def sha(data):
    return hashlib.sha256(data).hexdigest()
def manifest(data):
    return (json.dumps(data, sort_keys=True, ensure_ascii=False, indent=2)+'\n').encode()
def verified(data, pin):
    if sha(data) == pin:
        return data
    lf = data.replace(b'\r\n', b'\n')
    for version in [lf, lf.replace(b'\n', b'\r\n')]:
        if sha(version) == pin:
            return version
    raise ValueError('source fingerprint mismatch: '+pin)
def save(file, sources):
    with zipfile.ZipFile(file, 'x') as z:
        for k, data in sorted(sources.items(), key=lambda item: (item[0] == 'NOTICE.txt', item[0])):
            info = zipfile.ZipInfo(k, (2026,12,12,0,0,0))
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
def docs():
    names = {'README.md':'docs/Package_README.md', '使用指南.md':'docs/User_Guide.md',
             'Translation_Guide.md':'docs/Translation_Guide.md',
             'Notices/HandsetRedesign.md':'docs/Handset_Asset_Notice.md',
             **{k:k for k in ('LICENSE','NOTICE','AI_DISCLOSURE.md','THIRD_PARTY_NOTICES.md','CHANGELOG.md')}}
    result = {}
    for k, f in names.items():
        body = (REPO/f).read_text(encoding='utf-8-sig')
        if k == 'CHANGELOG.md':
            body = body.split('## v1.0.0 RC5')[0].rstrip()+'\n'
        result[k] = body.encode('utf8')
    return result
def runtime_signatures():
    table = verified((REPO/ROOT/'derived.json').read_bytes(), '74b0bdca8a86c132864f7b081a4b3a7498af06e44ac1560170c6ecd0458598ff')
    leaves = json.loads(table)
    require(len(leaves)==37, 'wrong animation count')
    hashes = {}
    for label, row in leaves.items():
        side, stem = label.split('/')
        require(row['result']!=row['stock'] and len(row['indices'])==(1 if stem=='dw_shieldadjustment' else 21),label)
        name = {'L':'Left','R':'Right'}[side]
        hashes[OAR+'1P_'+name+'_Dagger/'+stem+'.hkx'] = row['result']
    return {**{k:v for k,v in BASE.items() if not k.startswith('Notices/')},
            **CONFIG, **hashes, 'ScalerPhone.esp':EN}

def signatures():
    # Historical RC6 installer verification retains the original file set and pins.
    return {**BASE, **runtime_signatures(), **{k:sha(d) for k,d in docs().items()}}

def release_docs():
    # If an upstream notice changes, review the merged text before allowing assembly.
    for name, pin in BASE.items():
        if name.startswith('Notices/'):
            verified((REPO/'distribution/notices'/Path(name).name).read_bytes(), pin)
    return {
        'LICENSE': verified((REPO/'LICENSE').read_bytes(), LICENSE_SHA),
        'NOTICE.txt': verified((REPO/'distribution/RC6-NOTICE.txt').read_bytes(), NOTICE_SHA),
    }

def release_signatures():
    return {**runtime_signatures(), 'LICENSE':LICENSE_SHA, 'NOTICE.txt':NOTICE_SHA}
def check_links(files):
    count = 0
    for k, data in files.items():
        if k.endswith('.md'):
            for url in re.findall(r'\]\(([^)]+)\)', data.decode('utf-8')):
                if url.startswith(('https://','http://','#')):
                    continue
                target = posixpath.normpath(posixpath.join(posixpath.dirname(k),url.split('#')[0]))
                require(target in files, k+' -> '+target)
                count += 1
    return count
def full_meta():
    return manifest(dict(product='ScalerPhone', version='1.0.0-RC6', runtimes=['SE 1.5.97', 'AE 1.6.1170'],
                         form='ScalerPhone.esp:800', locale='en', files=signatures()))
def overlay(fullsha):
    meta = manifest(dict(product='ScalerPhone', version='1.0.0-RC6', locale='zh-CN', full_sha256=fullsha,
                         files={'ScalerPhone.esp':ZH, SCREEN:ZSCREEN}))
    zh = ('# ScalerPhone v1.0.0-RC6 · 中文覆盖包\n\n仅搭配 '+FULL+'。核对 SHA-256 后，作为独立模组安装在主包下方，让同名 ESP 与 Screen.dds 同时获胜。'
          '停用旧中文层。手机名称与描述保持英文；切换 HUD、设置及动态屏语言请到 Scaler Phone → Settings 选择简体中文。\n\n'
          'Full SHA-256: '+fullsha+'\n').encode()
    return {PAIR:meta, 'Chinese_ESP_README.md':zh}
def contents(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        require(len(names)==len(set(n.casefold() for n in names)) and len(names)<=100,'entry count/duplicate')
        require(sum(v.file_size for v in z.infolist())<160*1024**2 and z.testzip() is None,'CRC/size')
        return {k:z.read(k) for k in names}
def verify_legacy(full, chinese, files):
    require(files.pop(ID,None)==full_meta(),'wrong Full manifest')
    require({k:sha(v) for k,v in files.items()}==signatures(),'unexpected Full contents')
    z = contents(chinese)
    expected = overlay(sha(full.read_bytes()))
    require(set(z)==set(expected)|{'ScalerPhone.esp',SCREEN},'wrong overlay layout')
    require(all(z[k]==v for k,v in expected.items()),'Full/overlay mismatch')
    require(sha(z['ScalerPhone.esp'])==ZH and sha(z[SCREEN])==ZSCREEN,'overlay resource mismatch')
    return {'full':len(files)+1, 'chinese':len(z), 'links':check_links(files)+check_links(z),
            'full_sha256':sha(full.read_bytes()),'chinese_sha256':sha(chinese.read_bytes())}
def pair_manifest(full, chinese):
    return dict(product='ScalerPhone', version='1.0.0-RC6', locale='zh-CN',
                full_sha256=sha(full.read_bytes()), chinese_sha256=sha(chinese.read_bytes()),
                files={'ScalerPhone.esp':ZH, SCREEN:ZSCREEN})

def verify(full, chinese, pair_path=None):
    files = contents(full)
    if ID in files:
        require(pair_path is None, 'historical ZIP uses its embedded pair manifest')
        return verify_legacy(full, chinese, files)
    require({k:sha(v) for k,v in files.items()}==release_signatures(), 'unexpected Full contents')
    zh = contents(chinese)
    require({k:sha(v) for k,v in zh.items()}=={'ScalerPhone.esp':ZH, SCREEN:ZSCREEN},
            'wrong Chinese overlay contents')
    expected = pair_manifest(full, chinese)
    pair_path = pair_path if pair_path is not None else full.parent/PAIR
    require(json.loads(pair_path.read_text(encoding='utf-8'))==expected, 'Full/overlay mismatch')
    return {'full':len(files), 'chinese':len(zh), 'full_sha256':expected['full_sha256'],
            'chinese_sha256':expected['chinese_sha256']}

def assemble(runtime, animations, dest):
    table = release_signatures()
    assembled = release_docs()
    for path, pin in table.items():
        if path in assembled:
            continue
        if path=='ScalerPhone.esp':
            source=REPO/'assets/records/phase-b/ScalerPhone.espENG'
        elif path.endswith(('.dll','.pex')):
            source=runtime/path
        elif path in CONFIG:
            source=REPO/ROOT/path
        elif path.endswith('.hkx'):
            source=animations/path
        elif path.endswith(('.js','.html')):
            source=REPO/'src/ui/hud'/Path(path).name
        elif path.endswith(('.txt','.ini')):
            source=REPO/'distribution'/path
        else:
            source=REPO/'assets/HandsetRedesign'/path
        data=source.read_bytes()
        if path.endswith(('.txt','.ini','.js','.html','.json')):
            data = verified(data,pin)
        require(sha(data)==pin,path)
        assembled[path]=data
    zh = {'ScalerPhone.esp':(REPO/'assets/records/phase-b/ScalerPhone.esp').read_bytes(),
          SCREEN:(REPO/'assets/HandsetRedesign/textures/ScalerPhone/Screen.zh-CN.dds').read_bytes()}
    require(sha(zh['ScalerPhone.esp'])==ZH and sha(zh[SCREEN])==ZSCREEN,'bad Chinese inputs')
    dest.mkdir()
    full, chinese = dest/FULL, dest/CHINESE
    save(full, assembled)
    save(chinese, zh)
    pair = pair_manifest(full, chinese)
    (dest/PAIR).write_bytes(manifest(pair))
    (dest/ID).write_bytes(manifest(dict(product='ScalerPhone', version=pair['version'],
        runtimes=['SE 1.5.97', 'AE 1.6.1170'], form='ScalerPhone.esp:800',
        locale='en', full_sha256=pair['full_sha256'], files=table)))
    (dest/'SHA256SUMS.txt').write_text(
        f"{pair['full_sha256']}  {FULL}\n{pair['chinese_sha256']}  {CHINESE}\n",
        encoding='utf-8', newline='\n')
    return verify(full, chinese)
if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime',type=Path,help='pinned Data tree with SKSE/Plugins/ScalerPhone.dll and Scripts/*.pex')
    parser.add_argument('--animations',type=Path,help='fresh dagger_grip.py output')
    parser.add_argument('--out',type=Path,help='new output directory')
    parser.add_argument('--verify-pair',nargs=2,type=Path,metavar=('FULL','CHINESE'))
    parser.add_argument('--pair-manifest',type=Path,
                        help='external pair JSON (default: beside the Full ZIP)')
    args=parser.parse_args()
    if args.verify_pair:
        result=verify(*args.verify_pair, pair_path=args.pair_manifest)
    else:
        if args.pair_manifest is not None:
            parser.error('--pair-manifest requires --verify-pair')
        if not all((args.runtime,args.animations,args.out)):
            parser.error('provide runtime, animations and out; or verify a pair')
        result=assemble(args.runtime,args.animations,args.out)
    print(json.dumps(result, indent=2))
