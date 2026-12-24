# SPDX-License-Identifier: GPL-2.0-or-later
import os,psutil,time,sys,tempfile,subprocess,ctypes,json
from pathlib import Path
exe=Path(sys.argv[1]).resolve()
shells=[["cmd.exe","/d","/q"],[str(exe.parent/"shells"/"pwsh"/"pwsh.exe"),"-NoLogo","-NoProfile"]]
reports={}
for shell in shells:
    with tempfile.TemporaryDirectory() as tmp:
        app=subprocess.Popen([exe,"--separate","--workdir",tmp,"-e",*shell],cwd=tmp,env=dict(os.environ,KONSOLE_PORTABLE_ROOT=tmp,POWERSHELL_TELEMETRY_OPTOUT="1",POWERSHELL_UPDATECHECK="Off"),stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        try:
            time.sleep(3)
            p=psutil.Process(app.pid)
            procs=[p,*p.children(recursive=True)]
            for k in procs:k.cpu_percent()
            time.sleep(6)
            rows=[]
            for k in procs:
                try:
                    m=k.memory_info()
                    rows.append(dict(exe=k.name(),private_MiB=round(m.private/2**20,1),working_set_MiB=round(m.rss/2**20,1),CPU_percent_machine=round(k.cpu_percent()/psutil.cpu_count(),3)))
                except psutil.NoSuchProcess:pass
            print(shell[0],rows,flush=True)
            reports[Path(shell[0]).name]=rows
        finally:
            import win32gui,win32process,win32con
            def close(hwnd,_):
                if win32process.GetWindowThreadProcessId(hwnd)[1]==app.pid and win32gui.IsWindowVisible(hwnd):
                    win32gui.PostMessage(hwnd,win32con.WM_CLOSE,0,0)
            win32gui.EnumWindows(close,None)
            try:app.wait(timeout=3)
            except subprocess.TimeoutExpired:app.kill();app.wait()
            time.sleep(.3)
Path(sys.argv[2]).write_text(json.dumps(reports,indent=2))
