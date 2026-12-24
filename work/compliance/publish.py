#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Assemble the notices directory and accompanying dependency source ZIP."""
import datetime
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import zipfile
from inputs import HERE,WORK,REPORTS,CACHE,NOTICES,PREFIX,filehash,load,save,write

COMMON = 'https://github.com/msys2/MINGW-packages/tree/fef1bbac9eb4a480367550c9eaf878bbff35c222/mingw-w64-PKGBUILD-common'
ARCHIVE = 'Konsole-Dependency-Sources.zip'
LICENSES = NOTICES/'licenses'

def take(src,dst):
    dst.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(src,dst)

def notice_name(n):
    name = re.sub('[^A-Za-z0-9._+-]+','-',PurePosixPath(n['path']).name)[:48]
    return 'texts/'+name+'-'+n['sha256'][:16]+'.txt'

def fresh():
    if NOTICES.exists():
        old = HERE/('notices.previous.'+datetime.datetime.now().strftime('%Y%m%d%H%M%S%f'))
        if NOTICES.resolve().parent!=HERE.resolve() or old.resolve().parent!=HERE.resolve() or NOTICES.is_symlink():
            raise ValueError('Unsafe notices directory')
        NOTICES.rename(old)
    LICENSES.mkdir(parents=True)

def main():
    inv=load(REPORTS/'inventory.json')
    signed=load(REPORTS/'downloads.json')
    if inv['unmatched'] or signed['failures']:
        raise ValueError('Unresolved input files or downloads')
    fresh()
    app=WORK/'konsole'
    for f in [*app.glob('COPYING*'), *app.glob('LICENSES/*'), app/'REUSE.toml']:
        if f.is_file(): take(f,LICENSES/'Konsole'/f.relative_to(app))
    take(HERE/'common/LICENSE',LICENSES/'MSYS2/LICENSE.txt')
    owners={p['owner'] for p in inv['payload']}
    if 'KIO Extras' in owners:
        extras=WORK/'bundle-audit/kio-extras'
        for f in [*extras.glob('LICENSES/*'),extras/'sftp/AUTHORS',extras/'sftp/README.md']:
            if f.is_file(): take(f,LICENSES/'KIO-Extras'/f.relative_to(extras))
    additional=[]
    if 'ConPTY' in owners:
        p=WORK/'conpty-redist'
        info=load(p/'provenance.json')
        for f in ['LICENSE.txt','NOTICE.md','provenance.json','Microsoft.Windows.Console.ConPTY.nuspec']:
            take(p/f,LICENSES/'ConPTY'/f)
        additional.append(f"Microsoft.Windows.Console.ConPTY {info['version']} (MIT)\n{info['sourceArchive']}\nSee licenses/ConPTY for Microsoft copyright, notices and provenance.")
    if 'PowerShell' in owners:
        p=WORK/'shells/pwsh'
        for f in ['LICENSE.txt','ThirdPartyNotices.txt']:
            take(p/f,LICENSES/'PowerShell'/f)
        binary=WORK/'downloads/PowerShell-7.7.1-win-x64.zip'
        if filehash(binary)!='8f4c3878c8da9a5a599c23294fd585ab3c4269a4ec140cf18b7904cdca132a48':
            raise ValueError('Recheck the version and provenance of PowerShell')
        save(LICENSES/'PowerShell/provenance.json',dict(
            binary='https://github.com/PowerShell/PowerShell/releases/download/v7.7.1/'+binary.name,
            sha256=filehash(binary),source='https://github.com/PowerShell/PowerShell/tree/daabea22391b831f47fb68d6bf97618cc12bd6b1',
            frameworks=load(p/'pwsh.runtimeconfig.json')['runtimeOptions']['includedFrameworks']))
        additional.append('PowerShell 7.7.1 (MIT), Microsoft Corporation\nhttps://github.com/PowerShell/PowerShell/tree/v7.7.1\nSee licenses/PowerShell for the license and third-party notices including .NET.')
    if 'Fonts' in owners:
        for f in ['Hack-LICENSE.md','NotoSans-LICENSE.txt','SOURCES.txt']:
            take(WORK/'fonts'/f,LICENSES/'Fonts'/f)
        additional.append('Hack and Noto Sans\nSee licenses/Fonts for their original license terms, source revisions and file checksums.')
    if inv['modifiedQtCore']:
        qt=WORK/'qt-portable'
        for f in ['README.md','LICENSE','konsole-portable.patch']:
            take(qt/f,LICENSES/'QtCore-local'/f)
        additional.append('Qt6Core.dll was rebuilt with a local Windows path change on 2026-12-24.\nSee licenses/QtCore-local for the patch, licensing and replacement instructions.')
    header = f"""Konsole for Windows • local build

© 1997–2026 The Konsole Developers and contributors
https://invent.kde.org/utilities/konsole.git
Base revision {inv['konsoleBase']}

This independently modified build includes Windows changes dated 2026-12-24.
The Konsole application source is distributed under GPL-2.0-or-later.
The KIO SFTP worker from KDE kio-extras 21309c7183919282b788640ea55cd6ddcee706dc
is licensed under LGPL-2.0-or-later. See licenses/KIO-Extras. Its complete
source archive and standalone CMake build are included in the Konsole source.
Individual source files, libraries, artwork and documentation retain their own
copyrights and licenses. See licenses/Konsole, including COPYING, COPYING.LIB,
COPYING.DOC and LICENSES. The software is provided without warranty to the
extent allowed by the applicable terms.

The accompanying Konsole source contains the local application changes and
build scripts. {ARCHIVE} contains exact MSYS2 sources,
patches, build recipes, package provenance and applicable local Qt changes.
Keep these materials available alongside the binaries when redistributing.

The application links dynamically to Qt 6 and KDE Frameworks 6. See the
package index below for the applicable licenses, including LGPL and GPL
terms. You may modify and replace these libraries with ABI-compatible builds
and reverse engineer the application to debug those changes. Close Konsole
and its helper processes before replacing DLLs in a writable extracted copy.

licenses/SOURCES.json lists the package versions, source archives, upstream
locations, input checksums, signature fingerprints and build recipe hashes.
licenses/FILES.json maps the staged payload to its sources. The generated
notice files themselves are excluded. License texts are stored once, with
each original source path mapped in the corresponding package index. Some
upstream packages include additional terms for tools or files outside this
distribution. The unmodified sources identify the terms for each component.

The installer uses the NSIS stub and plug-ins. See licenses/packages/nsis.txt.
MSYS2 packaging helper scripts come from
{COMMON}

"""
    record={'konsoleBase':inv['konsoleBase'],'modifiedQtCore':inv['modifiedQtCore'],
            'repositoryDatabaseSha256':inv['binaryDatabaseSha256'],'commonRecipes':COMMON,'packages':[],'sources':[]}
    save(LICENSES/'FILES.json',inv['payload'])
    texts={}
    rows=[]
    sources={}
    helpers=set()
    overrides=set()
    for s in signed['results']:
        idx=load(HERE/'source-index'/(s['archive']+'.json'))
        if idx['sha256']!=s['sha256']: raise ValueError('Source audit mismatch')
        helpers.update(idx['helpers'])
        sources[s['archive']]=idx
        record['sources'].append({**s,'inputs':idx['inputs'],'archiveRecipeSha256':idx['recipeSha256']})
    for pkg in inv['packages']:
        short=pkg['name'].removeprefix(PREFIX)
        src=sources[pkg['sourceArchive']]
        binary=load(HERE/'binary-index'/(pkg['binary']+'.json'))
        if binary['sha256']!=pkg['binarySha256']: raise ValueError('Binary index mismatch')
        entry={**pkg,'binaryRecipeSha256':binary['recipeSha256']}
        if binary['recipeSha256']!=src['recipeSha256']:
            folder=HERE/'recipe-overrides'/pkg['base']
            if filehash(folder/'PKGBUILD')!=binary['recipeSha256']: raise ValueError('Missing exact binary recipe')
            entry['recipeOverride']=(folder/'ORIGIN.txt').read_text(encoding='utf-8-sig').strip()
            overrides.add(pkg['base'])
        record['packages'].append(entry)
        terms=' | '.join(t.removeprefix('spdx:') for t in pkg['licenses'])
        rows.append(f"{pkg['name']} {pkg['version']}\n{terms}\nlicenses/packages/{short}.txt")
        index=[pkg['name']+' '+pkg['version'],pkg['description'],terms,pkg['homepage'],pkg['packagePage'],
               pkg['sourceUrl'],'','Original notice paths and corresponding files relative to licenses/','']
        for n in binary['notices']+src['notices']:
            key=n['sha256']
            if key not in texts:
                original=HERE/'texts'/key
                if filehash(original)!=key: raise ValueError('Damaged license text')
                texts[key]=notice_name(n)
                take(original,LICENSES/texts[key])
            index.append(n['path']+'\n  '+texts[key])
        if not binary['notices'] and not src['notices']:
            index.append('See the copyright and license statements within the upstream source files.')
        write(LICENSES/'packages'/(short+'.txt'),'\n'.join(index)+'\n')
    save(LICENSES/'SOURCES.json',record)
    write(NOTICES/'THIRD-PARTY-NOTICES.txt',header+'\n\n'.join(additional+['MSYS2 packages']+rows)+'\n')
    instructions = """Dependency source bundle for the local Windows build of Konsole

SOURCES.json records each exact MSYS2 package and every source input. Archives
under archives/ include upstream code, PKGBUILD, .SRCINFO and package patches.
Their detached signatures accompany them. The original binary .BUILDINFO records
are under build-info/. SHA256SUMS covers the source archives and signatures.

In an MSYS2 UCRT64 shell, unpack each needed .src.tar.zst beside the supplied
mingw-w64-PKGBUILD-common directory. Install its normal build dependencies.
Where recipe-overrides/<base>/PKGBUILD is present, copy that exact recipe over
the unpacked version. Its SHA-256 matches the original binary .BUILDINFO. The
source archive for Phonon 4.12.0-3 predates a packaging-only Qt variant change
with the same release number and the same upstream source hash.

Run makepkg-mingw from each unpacked recipe directory. See the corresponding
PKGBUILD and .BUILDINFO for the build options and dependency versions. Ordinary
build tools and external packaging infrastructure are separate prerequisites.
For any local Qt change use qt-portable/README.md and the supplied QtBase
archive. Replace a shared library with an ABI-compatible DLL while the program
is closed. The modified Konsole application and installer scripts are in the
separate application source bundle.
"""
    checks=[]
    archive=HERE/ARCHIVE
    with zipfile.ZipFile(archive.with_suffix('.zip.part'),'w',compression=zipfile.ZIP_DEFLATED,compresslevel=4) as z:
        z.writestr('README.txt',instructions)
        z.write(LICENSES/'SOURCES.json','SOURCES.json')
        for s in signed['results']:
            for suffix,key in [('', 'sha256'),('.sig','signatureSha256')]:
                fname=s['archive']+suffix
                if filehash(CACHE/fname)!=s[key]: raise ValueError('Source changed during assembly')
                z.write(CACHE/fname,'archives/'+fname,compress_type=zipfile.ZIP_STORED)
                checks.append(s[key]+'  archives/'+fname)
        for p in inv['packages']:
            name=p['binary']+'.txt'
            z.write(HERE/'build-info'/name,'build-info/'+name)
        for name in sorted(helpers|{'LICENSE'}):
            z.write(HERE/'common'/name,'mingw-w64-PKGBUILD-common/'+name)
        for base in sorted(overrides):
            for f in ['PKGBUILD','ORIGIN.txt']:
                z.write(HERE/'recipe-overrides'/base/f,'recipe-overrides/'+base+'/'+f)
        if inv['modifiedQtCore']:
            for f in ['README.md','LICENSE','konsole-portable.patch','rebuild.py','probe.cpp','verify.py','verification.json']:
                src=WORK/'qt-portable'/f
                if f=='verification.json' and not src.exists(): continue
                z.write(src,'qt-portable/'+f)
        z.writestr('SHA256SUMS','\n'.join(checks)+'\n')
    archive.with_suffix('.zip.part').replace(archive)
    with zipfile.ZipFile(archive) as z:
        bad=z.testzip()
        if bad: raise ValueError('Corrupt archive member '+bad)
    print('Generated',NOTICES,'and',archive)
    print(len(inv['packages']),'packages,',len(sources),'sources,',len(texts),'unique texts,',archive.stat().st_size,'bytes')

if __name__=='__main__': main()
