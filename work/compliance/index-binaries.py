#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate downloaded binaries against pacman's signed catalog and read file ownership."""
import concurrent.futures
import gzip
import re
from inputs import HERE, WORK, REPORTS, PKG_CACHE, REPO, filehash, load, open_zst, save, keep_text, is_notice

def decode_mtree(text):
    rows = []
    for ln in text.splitlines():
        if not ln.startswith('./' + REPO + '/') or 'sha256digest=' not in ln:
            continue
        parts = ln.split()
        props = dict(e.split('=',1) for e in parts[1:] if '=' in e)
        name = re.sub(rb'\\([0-7]{3})', lambda m: bytes([int(m[1],8)]),parts[0][2:].encode()).decode()
        rows.append([name,int(props["size"]),props["sha256digest"]])
    return rows

def index(p):
    file = PKG_CACHE / p['binary']
    if not file.exists():
        file = WORK/'fast/extra'/p['binary']
    saved = HERE/'binary-index'/(p['binary']+'.json')
    if filehash(file) != p['binarySha256']:
        raise ValueError('Downloaded binary package hash mismatch: ' + p['binary'])
    if saved.is_file() and load(saved).get('sha256') == p['binarySha256']:
        return
    notices = []
    with open_zst(file) as archive:
        build = mtree = None
        for item in archive:
            if not item.isfile():
                continue
            if item.name == '.BUILDINFO':
                build = archive.extractfile(item).read()
            elif item.name == '.MTREE':
                mtree = gzip.decompress(archive.extractfile(item).read()).decode('utf-8')
            elif (item.name.startswith(REPO + '/share/licenses/') or
                  (item.name.startswith(REPO + '/share/doc/') and is_notice(item.name))) and item.size < 4096*1024:
                n = keep_text(item.name,archive.extractfile(item).read())
                if n: notices.append(n)
    if not (build and mtree):
        raise ValueError('Missing package provenance in ' + p['binary'])
    pkgbuild = re.search(rb'(?m)^pkgbuild_sha256sum = ([0-9a-f]{64})$',build)
    if not pkgbuild:
        raise ValueError('Missing PKGBUILD digest in ' + p['binary'])
    (HERE/'build-info').mkdir(exist_ok=True)
    (HERE/'build-info'/(p['binary']+'.txt')).write_bytes(build)
    save(saved,{'sha256':p['binarySha256'], 'recipeSha256':pkgbuild[1].decode(),
                'files':decode_mtree(mtree), 'notices':notices})
    print('Indexed',p['name'],flush=True)

if __name__ == '__main__':
    packages = load(REPORTS/'catalog.json')['packages']
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(index,packages))
    print('Verified',len(packages),'binary package checksums')
