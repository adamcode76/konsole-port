#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read package metadata and text notices. Never execute a recipe or extract arbitrary paths."""
from __future__ import annotations
import contextlib
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
WORK = Path(os.environ.get("KONSOLE_WORK", HERE.parent)).resolve()
SDK = Path(os.environ.get("KONSOLE_SDK", WORK / "sdk")).resolve()
STAGE = Path(os.environ.get("KONSOLE_STAGE", WORK / "stage")).resolve()
MSYS = Path(os.environ.get("MSYS2_ROOT", "C:/msys64"))
ZSTD, BSDTAR = (MSYS / "usr/bin" / n for n in ["zstd.exe","bsdtar.exe"])
CACHE, REPORTS, NOTICES, DIST = (HERE / d for d in ["cache","reports","notices","dependency-sources"])
PKG_CACHE = SDK / 'var/cache/pacman/pkg'
REPO = os.environ.get("MSYSTEM_REPO","ucrt64")
PREFIX = {"ucrt64":"mingw-w64-ucrt-x86_64-", "mingw64":"mingw-w64-x86_64-"}[REPO]
def sha(data):
    return hashlib.sha256(data).hexdigest()

def filehash(filename):
    with open(filename,"rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()

def load(file):
    return json.loads(Path(file).read_text(encoding="utf-8-sig"))

def write(file, data):
    file = Path(file)
    file.parent.mkdir(parents=True,exist_ok=True)
    if isinstance(data,bytes):
        file.write_bytes(data)
    else:
        file.write_text(data,encoding='utf-8',newline='\n')

def save(file,data):
    write(file,json.dumps(data,ensure_ascii=False,indent=2)+'\n')

@contextlib.contextmanager
def open_zst(archive):
    with subprocess.Popen([ZSTD,'-qdc','--',archive],stdout=subprocess.PIPE,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0)) as p:
        try:
            with tarfile.open(fileobj=p.stdout, mode='r|', bufsize=1024*1024) as tf:
                yield tf
            while p.stdout.read(1024*1024):
                pass
        finally:
            p.stdout.close()
        if p.wait() != 0:
            raise ValueError(f"zstd failed to decode {archive}")

def clean_member(name):
    pp = PurePosixPath(name)
    if pp.is_absolute() or '..' in pp.parts or re.search(r'[\\:\x00]',name):
        raise ValueError(f'Unsupported archive path {name!r}')
    return pp.as_posix()

def is_notice(filename):
    pp = PurePosixPath(filename)
    name = pp.name.casefold()
    if name.endswith(('.cpp','.c','.py','.h','.h.in','.qml','.java','.cmake','.ts','.sh','.nsh','.svg','.png','.ico','.js','.css','.template','.qdoc','.qrc')):
        return False
    return bool(re.match(r'^(?:copying|copyright|licen[cs]es?|notice|licence|authors|third[-_]?party(?:notices)?|unlicense|patents?|legal)(?:$|[-_. ])',name)
                or (pp.parent.name.lower() == 'licenses' and name.endswith(('.md','.txt','.license','.html')))
                or name in ('qt_attribution.json','reuse.toml','copying3','copying3.lib','ftl.txt','gplv2.txt','gplv3.txt'))

def keep_text(file, data):
    if not data.strip() or b'\x00' in data[:2048]:
        return None
    key = sha(data)
    out = HERE/'texts'/key
    if not out.is_file(): write(out,data)
    return {'path':file, 'sha256':key, 'bytes':len(data)}
