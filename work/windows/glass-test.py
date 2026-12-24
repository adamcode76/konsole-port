# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure DWM over an application-owned stripe target, never the user's desktop."""
import ctypes as ct
import json,os,sys,time,subprocess
from pathlib import Path
import win32con as wc
import win32gui as g
import win32ui as gui
import win32process
import win32api
import numpy as np
from PIL import Image

user=ct.WinDLL("user32")
user.SetProcessDpiAwarenessContext(ct.c_void_p(-4))
dwm=ct.WinDLL("dwmapi")
dwm.DwmGetWindowAttribute.argtypes=[ct.c_void_p,ct.c_uint,ct.c_void_p,ct.c_uint]
BASE=Path(__file__).resolve().parents[1]
EXE=Path(sys.argv[1]).resolve()
OUT=BASE/"evidence"/"indigo-blur"
OUT.mkdir(exist_ok=True,parents=True)
area=win32api.GetMonitorInfo(win32api.EnumDisplayMonitors()[-1][0])["Work"]
X,Y=area[0]+80,area[1]+76
width,height=810,490
def window_proc(hwnd,msg,w,l):
    if msg==wc.WM_PAINT:
        dc,paint=g.BeginPaint(hwnd)
        if hwnd==globals().get("solid"):
            brush=g.CreateSolidBrush(0x0036A8FA)
            g.FillRect(dc,(0,0,465,610),brush)
            g.DeleteObject(brush)
            g.EndPaint(hwnd,paint)
            return 0
        for top,bot,step in [(0,340,110),(340,610,10)]:
            for x in range(0,930,step):
                shade=(16,254)[(x//step)%2]
                b=g.CreateSolidBrush(shade*0x010101)
                g.FillRect(dc,(x,top,x+step,bot),b)
                g.DeleteObject(b)
        g.EndPaint(hwnd,paint)
        return 0
    return g.DefWindowProc(hwnd,msg,w,l)

def pump(seconds):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        g.PumpWaitingMessages()
        time.sleep(.012)

def measure(hwnd,name):
    left,top,right,bottom=g.GetWindowRect(hwnd)
    # Only read visible points inside our own window with our own backdrop.
    region=(left+22,top+45,right-26,bottom-20)
    x,y,r,b=region
    if not (x>=X and y>=Y and r<=X+930 and b<=Y+610 and
            all(g.GetAncestor(g.WindowFromPoint((i,j)),wc.GA_ROOT)==hwnd for i in range(x,r,22) for j in range(y,b,20))):
        raise RuntimeError("Test target is covered")
    dc=g.GetDC(0)
    src=gui.CreateDCFromHandle(dc)
    dst=src.CreateCompatibleDC()
    bitmap=gui.CreateBitmap()
    bitmap.CreateCompatibleBitmap(src,r-x,b-y)
    old=dst.SelectObject(bitmap)
    try:
        dst.BitBlt((0,0),(r-x,b-y),src,(x,y),wc.SRCCOPY | 0x40000000)
        rgb=Image.frombytes("RGB",(r-x,b-y),bitmap.GetBitmapBits(True),"raw","BGRX",0,1)
        rgb.save(OUT/(name+".png"))
        pix=np.asarray(rgb).astype(float)
        def stats(offset):
            samples=np.median(pix[offset:offset+22,30:-30,0],axis=0)
            return [round(float(z),2) for z in [samples.min(),samples.max(),samples.mean(),samples.std()]]
        return {"wide":stats(Y+250-y),"narrow":stats(Y+400-y)}
    finally:
        dst.SelectObject(old)
        g.DeleteObject(bitmap.GetHandle())
        dst.DeleteDC()
        src.DeleteDC()
        g.ReleaseDC(0,dc)

def test(name,opacity,blur):
    root=OUT/name
    files=root/"konsole"
    files.mkdir(parents=True,exist_ok=True)
    base=(BASE/"konsole/data/color-schemes/IndigoNight.colorscheme").read_text(encoding="utf8")
    (files/"Measurement.colorscheme").write_text(base.replace("Description=Indigo Night","Description=Measurement")
        .replace("Opacity=1",f"Opacity={opacity}").replace("Blur=false",f"Blur={'true' if blur else 'false'}"),encoding="utf8")
    (files/"Measurement.profile").write_text("[General]\nName=Measurement\nCommand=cmd\nParent=FALLBACK/\n\n[Appearance]\nColorScheme=Measurement\n",encoding="utf8")
    env=dict(os.environ,KONSOLE_PORTABLE_ROOT=str(root),QT_FORCE_STDERR_LOGGING="1")
    env.pop("QT_PLUGIN_PATH",None)
    with (OUT/(name+".log")).open("w") as log:
        app=subprocess.Popen([EXE,"--separate","--profile","Measurement","--workdir","C:\\","-e","C:\\Windows\\System32\\cmd.exe","/d","/q"],
                 cwd=OUT,env=env,stdin=subprocess.DEVNULL,stdout=log,stderr=log)
        wins=[]
        try:
            def visit(hwnd,_):
                if win32process.GetWindowThreadProcessId(hwnd)[1]==app.pid and g.IsWindowVisible(hwnd):
                    wins.append(hwnd)
            for _ in range(300):
                g.EnumWindows(visit,None)
                if wins or app.poll() is not None:break
                pump(.05)
            if not wins:raise RuntimeError(f"no top level hwnd, code={app.poll()}")
            pump(.42)
            wins.clear()
            g.EnumWindows(visit,None)
            hwnd=next(h for h in wins if g.GetClassName(h).startswith("Qt"))
            g.ShowWindow(target,wc.SW_SHOWNOACTIVATE)
            g.ShowWindow(target,wc.SW_SHOWNOACTIVATE)
            g.SetWindowPos(target,wc.HWND_TOPMOST,X,Y,930,610,wc.SWP_NOACTIVATE|wc.SWP_SHOWWINDOW)
            g.SetWindowPos(hwnd,wc.HWND_TOPMOST,X+45,Y+40,width,height,wc.SWP_SHOWWINDOW)
            g.SetWindowPos(target,hwnd,X,Y,930,610,wc.SWP_NOACTIVATE|wc.SWP_SHOWWINDOW)
            g.InvalidateRect(target,None,True)
            g.UpdateWindow(target)
            try:g.SetForegroundWindow(hwnd)
            except Exception:pass
            pump(1.65)
            dwm.DwmFlush()
            for _ in range(5):
                g.SetWindowPos(target,wc.HWND_TOPMOST,X,Y,930,610,wc.SWP_NOACTIVATE|wc.SWP_SHOWWINDOW)
                g.SetWindowPos(hwnd,wc.HWND_TOPMOST,X+45,Y+40,width,height,wc.SWP_SHOWWINDOW)

                pump(.32)
                behind=g.GetWindow(hwnd,wc.GW_HWNDNEXT)
                while behind and behind!=target:
                    l,t,r,b=g.GetWindowRect(behind)
                    own=win32process.GetWindowThreadProcessId(behind)[1]==app.pid
                    if not own and g.IsWindowVisible(behind) and l<X+855 and r>X+45 and t<Y+530 and b>Y+40:break
                    behind=g.GetWindow(behind,wc.GW_HWNDNEXT)
                if behind==target and g.WindowFromPoint((X+20,Y+200))==target:
                    break
            else:
                for wnd in [hwnd,target,behind,g.WindowFromPoint((X+20,Y+200))]:
                    if wnd:print(wnd,g.GetClassName(wnd),g.GetWindowRect(wnd),flush=True)
                raise RuntimeError("The pattern is not directly behind the test window")
            values={"active":g.GetForegroundWindow()==hwnd}
            for attr in [38]:
                value=ct.c_int(-1)
                hr=dwm.DwmGetWindowAttribute(hwnd,attr,ct.byref(value),4)
                values[str(attr)]=value.value if not hr else hex(hr & 0xffffffff)
            for _ in range(5):
                values.update(measure(hwnd,name))
                if values['wide'][0]>1 and values['narrow'][0]>1: break
                pump(.15)
            print(name,values,flush=True)
            if name=="blur41":
                # The viewport must stay in screen coordinates when the frame moves.
                g.SetWindowPos(hwnd,wc.HWND_TOPMOST,X+97,Y+75,730,440,wc.SWP_NOACTIVATE)
                pump(.55)
                moved=measure(hwnd,"moved")
                values["moved"]=moved
                # Reproduce a layered, inactive NVIDIA overlay above
                # the wallpaper. Its DWM thumbnail is a solid black surface.
                g.SetWindowPos(overlay,hwnd,X,Y,930,610,wc.SWP_NOACTIVATE|wc.SWP_SHOWWINDOW)
                pump(.55)
                values["overlay"]=measure(hwnd,"overlay")
                assert abs(values["overlay"]["wide"][2]-moved["wide"][2])<3,values["overlay"]
                assert values["overlay"]["wide"][3]>30
                # Cover half the stripe target with a second, solid test window.
                g.ShowWindow(solid,wc.SW_SHOWNOACTIVATE)
                g.SetWindowPos(solid,wc.HWND_TOPMOST,X,Y,465,610,wc.SWP_NOACTIVATE|wc.SWP_SHOWWINDOW)
                g.SetWindowPos(hwnd,wc.HWND_TOPMOST,X+97,Y+75,730,440,wc.SWP_NOACTIVATE)
                g.InvalidateRect(solid,None,True)
                g.UpdateWindow(solid)
                pump(.65)
                order=[]
                g.EnumWindows(lambda h,_:order.append({hwnd:"main",target:"stripes",solid:"solid"}.get(h,"blur")) if (h in (target,solid,hwnd) or win32process.GetWindowThreadProcessId(h)[1]==app.pid and g.IsWindowVisible(h)) else None,None)
                assert order==["main","blur","solid","stripes"] and g.WindowFromPoint((X+30,Y+280))==solid,order
                assert g.GetWindow(solid,wc.GW_HWNDNEXT)==overlay
                values["stacked"]=measure(hwnd,"stacked")
                g.ShowWindow(solid,wc.SW_HIDE)
                g.ShowWindow(overlay,wc.SW_HIDE)
                pump(.45)
                values["restored"]=measure(hwnd,"restored")
                print("motion",values["moved"],values["stacked"],values["restored"],flush=True)
            return values
        finally:
            for w in wins:
                if g.IsWindow(w) and g.GetClassName(w).startswith("Qt"):g.PostMessage(w,wc.WM_CLOSE,0,0)
            pump(.3)
            try:app.wait(timeout=4)
            except subprocess.TimeoutExpired:
                app.terminate()
                app.wait()

klass=g.WNDCLASS()
klass.lpszClassName="KonsoleOwnedBackdrop"
klass.hInstance=win32api.GetModuleHandle(None)
klass.lpfnWndProc=window_proc
atom=g.RegisterClass(klass)
target=g.CreateWindowEx(wc.WS_EX_NOACTIVATE|wc.WS_EX_TOOLWINDOW,atom,"Konsole backdrop test",wc.WS_POPUP,
                        X,Y,930,610,0,0,klass.hInstance,None)
solid=g.CreateWindowEx(wc.WS_EX_NOACTIVATE|wc.WS_EX_TOOLWINDOW,atom,"Konsole test layer",wc.WS_POPUP,
                       X,Y,465,610,0,0,klass.hInstance,None)
overlay_class=g.WNDCLASS()
overlay_class.lpszClassName="CEF-OSC-WIDGET"
overlay_class.hInstance=klass.hInstance
overlay_class.lpfnWndProc=g.DefWindowProc
overlay=g.CreateWindowEx(wc.WS_EX_NOACTIVATE|wc.WS_EX_TOOLWINDOW|wc.WS_EX_LAYERED,g.RegisterClass(overlay_class),
                         "",wc.WS_POPUP,X,Y,930,610,0,0,klass.hInstance,None)
g.SetLayeredWindowAttributes(overlay,0,1,wc.LWA_ALPHA)
try:
    results={}
    for name,opacity,blur in [("clear41",.59,False),("blur41",.59,True),("blur100",0.,True)]:
        results[name]=test(name,opacity,blur)
        (OUT/"results.json").write_text(json.dumps(results,indent=2))
    # The wide stripes must survive, and the ten-pixel stripes must blend.
    # A uniform fallback tint or painting over the terminal fails this test.
    clear,blurred,full=(results[k] for k in ("clear41","blur41","blur100"))
    assert clear["narrow"][3]>35 and blurred["narrow"][3]<3 and full["narrow"][3]<3
    assert blurred["wide"][3]>30 and full["wide"][3]>75
    assert .36 < blurred["wide"][3]/full["wide"][3] < .46
    assert blurred["moved"]["narrow"][3]<3 and blurred["moved"]["wide"][3]>30
    assert blurred["stacked"]["narrow"][3]>12 and blurred["restored"]["narrow"][3]<3
    assert abs(blurred["restored"]["wide"][2]-blurred["moved"]["wide"][2])<3
    for name in ("blur41","blur100"):
        rgb=np.asarray(Image.open(OUT/(name+".png")).convert("RGB"),dtype=int)
        # Indigo Night's foreground glyph interiors remain at their full color.
        assert np.sum(np.max(abs(rgb[:95]-[226,226,250]),axis=2)<4)>100
    print("PASS: blur, opacity, glyphs, geometry, stacking and restoration")
finally:
    g.DestroyWindow(overlay)
    g.DestroyWindow(solid)
    g.DestroyWindow(target)
