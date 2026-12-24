#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Match each deployed file to the exact package entry, not a guessed DLL prefix."""
import collections
from concurrent.futures import ThreadPoolExecutor
import re
import subprocess
import sys
from pathlib import Path, PurePosixPath
from inputs import HERE, WORK, STAGE, REPORTS, REPO, PREFIX, filehash, load, save

def files(root):
    if root.is_dir():
        for p in sorted(root.rglob('*')):
            if p.is_file():
                yield p,p.relative_to(root).as_posix()

def hashed(root,exclude_notices=False):
    entries=[(p,r) for p,r in files(root) if not exclude_notices or
             (not r.lower().startswith(('licenses/','licences/')) and r.lower()!='third-party-notices.txt')]
    with ThreadPoolExecutor(max_workers=4) as pool:
        for (p,r),digest in zip(entries,pool.map(filehash,(f for f,r in entries))):
            yield p,r,digest

def main():
    if '--runtime-only' not in sys.argv and not (STAGE/'konsole.exe').is_file(): raise SystemExit(f'Missing {STAGE}/konsole.exe')
    catalog = load(REPORTS/'catalog.json')
    available = {p['name']:p for p in catalog['packages']}
    wanted = {PREFIX+'nsis'}
    candidates = collections.defaultdict(list)
    for name,p in available.items():
        idx = load(HERE/'binary-index'/(p['binary']+'.json'))
        for pathname,size,digest in idx['files']:
            candidates[digest].append((name,pathname))
    config = HERE/'local-payload.json'
    local = load(config) if config.exists() else {}
    locally_built = collections.defaultdict(list)
    for f,path,digest in hashed(WORK/'install'):
        locally_built[digest].append(path)
    conpty = load(WORK/'conpty-redist/provenance.json') if (WORK/'conpty-redist/provenance.json').exists() else {}
    vetted = {f['name'].lower():f['sha256'].lower() for f in conpty.get('files',[])}
    font_index = {x.lower():filehash(f) for f,x in files(WORK/'fonts')}
    payload = []
    unmatched = []
    qt_changed = False
    for file,rel,digest in hashed(STAGE,True):
        lower = rel.lower()
        row={'file':rel,'sha256':digest,'size':file.stat().st_size}
        base = file.name.lower()
        if lower in local:
            entry=local[lower]
            if entry.get('sha256','').lower()!=digest or not entry.get('source'):
                raise ValueError('Invalid local-payload.json override '+rel)
            row.update(entry)
            if entry.get('package'): wanted.add(entry['package'])
        elif lower == 'plugins/kf6/kio/libsftp.dll' and filehash(WORK/'sftp/b/bin/kf6/kio/libsftp.dll') == digest:
            row.update(owner='KIO Extras',source='bundle-audit/kio-extras-21309c7.tar.gz')
        elif lower.startswith('shells/pwsh/'):
            original=WORK/'shells/pwsh'/rel[len('shells/pwsh/'):]
            if not original.is_file() or filehash(original)!=digest: unmatched.append(rel)
            row['owner']='PowerShell'
        elif base in ('conpty.dll','openconsole.exe') and vetted.get(base)==digest:
            row['owner']='ConPTY'
        elif lower.startswith('data/fonts/') and font_index.get(base)==digest:
            row['owner']='Fonts'
        elif digest in locally_built and any(PurePosixPath(x).name.lower()==base for x in locally_built[digest]):
            row['owner']='Konsole'
        elif digest in candidates and row['size']>0:
            matches = candidates[digest]
            def score(v):
                name,pp = v
                pp=pp.lower()
                return (pp.endswith('/'+lower), pp.endswith('/'+base), pp.startswith(REPO+'/bin/'), -len(pp))
            owner,origin=max(matches,key=score)
            wanted.add(owner)
            row.update(owner=owner,source=origin)
        elif lower=='qt6core.dll' and (WORK/'qt-portable/konsole-portable.patch').is_file():
            row.update(owner=PREFIX+'qt6-base',source='qt-portable/konsole-portable.patch',modified=True)
            qt_changed=True
            wanted.add(PREFIX+'qt6-base')
        elif (re.match(r'^(?:lib)?konsole(?:private|app|part|plugins?)?[-.0-9]*\.(dll|exe)$',base)
              or lower.startswith(('plugins/konsole','data/konsole/','data/doc/html/','data/kxmlgui5/konsole/','data/kxmlgui6/konsole/'))
              or lower in ('konsole_conpty_clear.exe','shells/bin/opencode.exe','data/config.kcfg/konsole.kcfg')
              or re.search(r'/(?:lib)?konsole[^/]*\.(?:dll|mo|qm|rc|desktop|kcfg|xml)$',lower)):
            row['owner']='Konsole'
        elif lower.endswith(('.ini','.txt','.md','.conf','.portable','.profile','.colorscheme','.json','.ico','.rc','.keytab','.cmd','.ps1')) or row['size']==0:
            row['owner']='Local packaging'
        else:
            row['owner']='Unidentified'
            unmatched.append(rel)
        payload.append(row)
    pkgs = [available[name] for name in sorted(wanted)]
    revision = (subprocess.check_output(['git','-C',str(WORK/'konsole'),'rev-parse','HEAD'],text=True).strip()
                if (WORK/'konsole/.git').exists() else '6ad9d22b92ce7817e1bdbfabf265b990cff7cf1b')
    save(REPORTS/'inventory.json',dict(packages=pkgs,konsoleBase=revision,modifiedQtCore=qt_changed,
                                       payload=payload,unmatched=unmatched,binaryDatabaseSha256=catalog['binaryDatabaseSha256']))
    print(f'{len(payload)} files, {len(pkgs)} packages, {len(unmatched)} unresolved')
    if unmatched:
        for entry in unmatched[:30]: print('Unresolved',entry)
        raise SystemExit('See reports/inventory.json and document local builds in local-payload.json.')

if __name__=='__main__': main()
