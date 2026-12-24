#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check every source hash in .SRCINFO and preserve original source notices."""
import argparse
import io
import re
import subprocess
import tarfile
import tempfile
import zipfile
from pathlib import Path, PurePosixPath
from inputs import BSDTAR,CACHE,HERE,REPORTS,clean_member,filehash,is_notice,keep_text,load,open_zst,save,sha

def vcs_archive(members, root, upstream):
    # The signed MSYS2 source for winpthreads contains a bare Git repository.
    # Match makepkg's git archive algorithm. Omit hooks, configuration and links.
    target = re.search(r'#(?:commit|tag)=([a-zA-Z0-9._+-]+)$',upstream)
    if not target or target[1].startswith('-'):
        raise ValueError('Unsupported VCS source '+upstream)
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        for member,data in members.items():
            if not member.startswith(root+'/'): continue
            rel = clean_member(member[len(root)+1:])
            if rel in ('HEAD','packed-refs') or rel.startswith(('objects/pack/','refs/')):
                out = Path(tmp)/rel
                out.parent.mkdir(exist_ok=True,parents=True)
                out.write_bytes(data)
        (Path(tmp)/'refs').mkdir(exist_ok=True)
        return subprocess.check_output(['git','--git-dir',tmp,'-c','core.abbrev=no','-c','core.autocrlf=false','archive','--format=tar',target[1]])

def nested_notices(filename, data):
    def keep(name,contents):
        return keep_text(filename+'!/'+name,contents)
    if filename.endswith('.zip'):
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for e in z.infolist():
                if not e.is_dir() and e.file_size < 4096*1024 and is_notice(e.filename):
                    yield keep(e.filename,z.read(e))
        return
    if filename.endswith(('.lz','.zst')):
        data = subprocess.check_output([BSDTAR,'-cf','-','@-'],input=data)
    with tarfile.open(fileobj=io.BytesIO(data), mode='r:*') as tf:
        for m in tf:
            if m.isfile() and m.size < 4096*1024 and is_notice(m.name):
                yield keep(m.name,tf.extractfile(m).read())

def verify(s):
    src = CACHE/s['archive']
    if filehash(src) != s['sha256'] or filehash(CACHE/(s['archive']+'.sig')) != s['signatureSha256']:
        raise ValueError('Signed source changed since verification')
    report = HERE/'source-index'/(s['archive']+'.json')
    if report.exists() and load(report).get('sha256')==s['sha256']:
        return load(report)
    members = {}
    with open_zst(src) as tf:
        for m in tf:
            if not m.isfile(): continue
            member = clean_member(m.name)
            if not member.startswith(s['base']+'/'): raise ValueError('Wrong package base '+member)
            members[member.split('/',1)[1]] = tf.extractfile(m).read()
    metadata = members['.SRCINFO'].decode()
    recipe = members['PKGBUILD']
    def values(key):
        return re.findall(r'(?m)^\s*'+key+r' = (.+)$',metadata)
    if values('pkgbase') != [s['base']]: raise ValueError('Unexpected package base')
    version = (values('epoch')[0]+'~' if values('epoch') else '')+values('pkgver')[0]+'-'+values('pkgrel')[0]
    if version != s['version']: raise ValueError('Unexpected version '+version)
    inputs,notices = [],[]
    for source,expected in zip(values('source'),values('sha256sums'),strict=True):
        if '::' in source: name,url = source.split('::',1)
        else: name,url = source.split('?')[0].rsplit('/',1)[-1],source
        is_git = url.startswith('git+')
        data = vcs_archive(members,name,url) if is_git else members[name]
        computed = sha(data)
        if expected != 'SKIP' and expected.lower() != computed:
            raise ValueError(f"Invalid hash for {source}: expected {expected}, got {computed}")
        inputs.append({'file':name,'upstream':url if '://' in url else None,
                       'expectedSha256':expected,'sha256':computed,'size':len(data)})
        if is_git or re.search(r'\.(?:tgz|zip|tar(?:\.(?:xz|gz|bz2|lz|zst))?)$',name):
            notices.extend(n for n in nested_notices(name,data) if n)
    result = {'sha256':s['sha256'],'recipeSha256':sha(recipe),'inputs':inputs,'notices':notices,
              'helpers': sorted(set(re.findall(r'mingw-w64-PKGBUILD-common/([a-zA-Z0-9._-]+)',recipe.decode())))}
    save(report,result)
    return result

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--forecast',action='store_true')
    opt=parser.parse_args()
    plan = load(REPORTS/('forecast.json' if opt.forecast else 'downloads.json'))
    packages = {p['name']:p for p in load(REPORTS/('forecast-packages.json' if opt.forecast else 'inventory.json'))['packages']}
    failures = []
    for s in plan['results']:
        try:
            src = verify(s)
            for name in s['packages']:
                idx=HERE/'binary-index'/(packages[name]['binary']+'.json')
                if opt.forecast and not idx.is_file(): continue
                expected = load(idx)['recipeSha256']
                if expected != src['recipeSha256']:
                    override = HERE/'recipe-overrides'/s['base']/'PKGBUILD'
                    if not override.is_file() or filehash(override)!=expected:
                        raise ValueError('PKGBUILD does not match .BUILDINFO for '+name)
                    print('Using exact binary recipe override for',name,flush=True)
            print('Checked',s['archive'],len(src['inputs']),'inputs',len(src['notices']),'notices',flush=True)
        except Exception as err:
            failures.append(s['archive'])
            print('FAILED',s['archive'],repr(err),flush=True)
    if failures or plan['failures']:
        raise SystemExit('Source checks failed: '+', '.join(failures))
