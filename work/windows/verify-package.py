# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare the signed-off stage with installed files, portable files and decompressed ZIP entries."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import zipfile

root = Path(__file__).resolve().parents[2]
out = root/"outputs"
stage = root/"work"/"stage"
installed = Path(os.environ["LOCALAPPDATA"])/"Programs"/"Konsole-Windows"
portable = out/"Konsole-Portable"
zip_path = out/"Konsole-27.03.70-Windows-x64-Portable.zip"

def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()

def verify(rel):
    value=digest(stage/rel)
    for folder in (installed, portable):
        if digest(folder/rel) != value:
            raise ValueError(str(folder/rel))
    return rel, value

files = sorted(p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file())
with concurrent.futures.ThreadPoolExecutor(6) as workers:
    hashes = dict(workers.map(verify, files))
if (installed/"konsole.portable").exists() or not (installed/"Uninstall.exe").is_file():
    raise ValueError("Invalid installed mode")
if not (portable/"konsole.portable").is_file():
    raise ValueError("Missing portable marker")
hashes["konsole.portable"]=hashlib.sha256(b"").hexdigest()
with zipfile.ZipFile(zip_path) as z:
    members=[entry for entry in z.infolist() if not entry.is_dir()]
    if sorted(x.filename for x in members)!=sorted("Konsole-Portable/"+name for name in hashes):
        raise ValueError("Unexpected ZIP contents")
    for entry in members:
        with z.open(entry) as data:
            if hashlib.file_digest(data,"sha256").hexdigest()!=hashes[entry.filename.split("/",1)[1]]:
                raise ValueError(entry.filename)
proof={"installed_files_compared":len(files), "portable_zip_files":len(hashes),
       "konsole.exe":hashes["konsole.exe"], "portable_zip":digest(zip_path),
       "installer":digest(out/"Konsole-27.03.70-Windows-x64-Setup.exe")}
print(json.dumps(proof))
(out/"Verification").mkdir(exist_ok=True)
(out/"Verification/Packages.json").write_text(json.dumps(proof,indent=2),encoding="utf8")
