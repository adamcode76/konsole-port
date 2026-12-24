# SPDX-License-Identifier: GPL-2.0-or-later
"""Package complete Konsole and redistribution tooling, excluding personal data and build products."""
from pathlib import Path
import subprocess
import zipfile
import json
import hashlib

work = Path(__file__).resolve().parents[1]
out = work.parent/"outputs"
out.mkdir(exist_ok=True)
files = set()
repo = work/"konsole"
if (repo/".git").exists():
    listing = subprocess.check_output(["git", "-C", str(repo), "ls-files", "-z", "--cached", "--others", "--exclude-standard"])
    files.update(repo/name.decode() for name in listing.split(b"\0") if name)
else:
    files.update(p for p in repo.rglob("*") if p.is_file())
for directory in ("windows","installer","tests/conpty","tests/process","bench","gui-tests","bundle-audit",
                  "qt-portable","cli-tests","compliance","sftp","conpty-redist"):
    for f in (work/directory).iterdir():
        if f.is_file() and (f.suffix in {".cpp",".h",".c",".py",".ps1",".md",".mjs",".patch",".nsi",".nsh",".nuspec"}
                             or f.name in {"CMakeLists.txt","LICENSE","LICENSE.txt","provenance.json","verification.json","msys2-helpers.json"}):
            files.add(f)
for directory in ("fonts","compliance/common","compliance/recipe-overrides"):
    files.update(p for p in (work/directory).rglob("*") if p.is_file() and "__pycache__" not in p.parts)
for name in ("pkg.txt","pacman.conf","pac.sh","bundle-audit/kio-extras-21309c7.tar.gz","compliance/reports/catalog.json"):
    files.add(work/name)
archive=out/"Konsole-27.03.70-Windows-Source.zip"
manifest={}
with zipfile.ZipFile(archive,"w",zipfile.ZIP_DEFLATED,compresslevel=5) as z:
    z.write(work/"BUILD-WINDOWS.md","BUILD-WINDOWS.md")
    for f in sorted(files):
        name=f.relative_to(work.parent).as_posix()
        if f.suffix.lower() in {".exe",".dll",".pdb",".obj",".lnk",".pyc"}:
            raise ValueError(name)
        manifest[name]=hashlib.sha256(f.read_bytes()).hexdigest()
        z.write(f,name)
    z.writestr("Source-SHA256.json",json.dumps(manifest,indent=2))
with zipfile.ZipFile(archive) as z:
    for name,value in manifest.items():
        if hashlib.sha256(z.read(name)).hexdigest()!=value: raise ValueError(name)
    print(len(manifest),"files checked,",sum(n.startswith("work/konsole/") for n in manifest),"Konsole files,",archive.stat().st_size,"bytes")
