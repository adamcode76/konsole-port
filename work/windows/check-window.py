# SPDX-License-Identifier: GPL-2.0-or-later
"""Capture only the test process's actual native window, never the desktop."""
import argparse, ctypes, os, subprocess, sys, time, json
from pathlib import Path
from collections import Counter
from PIL import Image
import win32gui as ui
import win32ui
import win32process
import win32con

user = ctypes.WinDLL("user32", use_last_error=True)
user.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
user.PrintWindow.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]

def windows(pid):
    result = []
    def visit(hwnd, _):
        if win32process.GetWindowThreadProcessId(hwnd)[1] == pid and ui.IsWindowVisible(hwnd):
            result.append((hwnd, ui.GetWindowText(hwnd), ui.GetClassName(hwnd)))
    ui.EnumWindows(visit, None)
    return result

def screenshot(hwnd, target):
    x,y,right,bottom = ui.GetWindowRect(hwnd)
    w,h = right-x,bottom-y
    hdc = ui.GetWindowDC(hwnd)
    dc = win32ui.CreateDCFromHandle(hdc)
    buf = dc.CreateCompatibleDC()
    bitmap = win32ui.CreateBitmap()
    bitmap.CreateCompatibleBitmap(dc,w,h)
    original = buf.SelectObject(bitmap)
    try:
        if not user.PrintWindow(hwnd,buf.GetSafeHdc(),2):
            raise RuntimeError("PrintWindow failed")
        image = Image.frombytes("RGB",(w,h),bitmap.GetBitmapBits(True),"raw","BGRX",0,1)
        image.save(target)
        return {"width":w, "height":h, "most_common_rgb":Counter(image.getdata()).most_common(7)}
    finally:
        buf.SelectObject(original)
        ui.DeleteObject(bitmap.GetHandle())
        buf.DeleteDC()
        dc.DeleteDC()
        ui.ReleaseDC(hwnd,hdc)

if __name__ == "__main__":
    p=argparse.ArgumentParser()
    p.add_argument("exe",type=Path)
    p.add_argument("out",type=Path)
    p.add_argument("--data",type=Path)
    p.add_argument("--native-data",action="store_true",help="Read the real marker or system settings")
    p.add_argument("--wait",type=float,default=3.0)
    p.add_argument("--timeout",type=float,default=25)
    p.add_argument("--args",nargs=argparse.REMAINDER)
    a=p.parse_args()
    folder=a.out.resolve().parent
    folder.mkdir(parents=True,exist_ok=True)
    executable=a.exe.resolve()
    env=os.environ.copy()
    for key in list(env):
        if key.upper().startswith(("QT_","QML_", "KDE_","MSYSTEM","CMAKE_", "XDG_")):
            del env[key]
    data=(a.data or (folder/"settings")).resolve()
    data.mkdir(parents=True,exist_ok=True)
    if a.native_data:
        env.pop("KONSOLE_PORTABLE_ROOT",None)
    else:
        env["KONSOLE_PORTABLE_ROOT"]=str(data)
    env["PATH"]=os.pathsep.join(x for x in env["PATH"].split(os.pathsep) if "ucrt64" not in x.lower() and "msys64" not in x.lower())
    env["QT_FORCE_STDERR_LOGGING"]="1"
    env["POWERSHELL_TELEMETRY_OPTOUT"]="1"
    env["POWERSHELL_UPDATECHECK"]="Off"
    info=subprocess.STARTUPINFO()
    info.dwFlags|=subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow=win32con.SW_SHOWNOACTIVATE
    result={}
    start=time.monotonic()
    with a.out.with_suffix(".log").open("wb") as log:
        proc=subprocess.Popen([executable,"--separate","--workdir",str(folder),*(a.args or [])],cwd=folder,env=env,
                              startupinfo=info,stdout=log,stderr=log,stdin=subprocess.DEVNULL)
        try:
            while proc.poll() is None and time.monotonic()-start<a.timeout:
                handles=windows(proc.pid)
                if handles:
                    result["time_to_first_window_s"]=round(time.monotonic()-start,3)
                    time.sleep(a.wait)
                    handles=windows(proc.pid)
                    result["windows"]=handles
                    if handles:
                        handle=max(handles,key=lambda h:ui.GetClientRect(h[0])[2])[0]
                        result.update(screenshot(handle,a.out))
                        for hwnd,_,_ in handles:
                            ui.PostMessage(hwnd,win32con.WM_CLOSE,0,0)
                        break
                time.sleep(.05)
            try:
                proc.wait(timeout=4)
            except subprocess.TimeoutExpired:
                result["timeout"]=True
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait()
            result["exit"]=proc.returncode
    a.out.with_suffix(".json").write_text(json.dumps(result,indent=2),encoding="utf-8")
    print(json.dumps(result))
    sys.exit(int("width" not in result))
