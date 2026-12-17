#include "calibration.hpp"
#include "overlay.hpp"
#include "startup.hpp"
#include <shellapi.h>
#include <cwchar>

namespace {
constexpr UINT trayMessage=WM_APP+1;
constexpr UINT_PTR frameTimer=1;
HWND host=nullptr;
NOTIFYICONDATAW tray{};
Overlay overlay;
Calibration calibration;
Gesture detector;
bool paused=false, skipFullscreen=true,animating=false;
int level=1,maxScale=5;
double scale=1, desired=1;
DWORD signalTime=0,lastFrame=0,hold=135,screenCheck=0;
HANDLE device=nullptr;
int buttons=0;
DWORD buttonCheck=0;
bool haveAbsolute=false;
LONG absoluteX=0,absoluteY=0;
UINT taskbarCreated=0;

void preferences(bool save) {
    constexpr auto path=L"Software\\WhereIsCursor";
    constexpr auto legacyPath=L"Software\\PointerLiftNative";
    HKEY key=nullptr;
    if(save) {
        if(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS) return;
    } else if(RegOpenKeyExW(HKEY_CURRENT_USER,path,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS &&
              RegOpenKeyExW(HKEY_CURRENT_USER,legacyPath,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS) return;
    auto entry=[&](LPCWSTR name,int value,int low,int high) {
        DWORD number=value,type=0,bytes=sizeof(number);
        if(save) RegSetValueExW(key,name,0,REG_DWORD,(BYTE*)&number,sizeof(number));
        else if(RegQueryValueExW(key,name,nullptr,&type,(BYTE*)&number,&bytes)!=ERROR_SUCCESS ||
            type!=REG_DWORD || bytes!=sizeof(number) || number>DWORD(high) || number<DWORD(low)) return value;
        return int(number);
    };
    level=entry(L"Sensitivity",level,0,2);
    maxScale=entry(L"Maximum",maxScale,2,7);
    skipFullscreen=entry(L"SkipFullscreen",skipFullscreen,0,1)!=0;
    RegCloseKey(key);
}
void setLevel(int value) {level=value;detector.reset();preferences(true);}
void stop() {
    if(animating) {KillTimer(host,frameTimer);overlay.hide();}
    animating=false;scale=desired=1;
}
bool fullscreen(POINT pt) {
    HWND fg=GetForegroundWindow();
    HMONITOR monitor=MonitorFromPoint(pt,MONITOR_DEFAULTTONULL);
    if(!fg || !monitor || MonitorFromWindow(fg,MONITOR_DEFAULTTONULL)!=monitor) return false;
    if(IsZoomed(fg) && (GetWindowLongW(fg,GWL_STYLE)&WS_CAPTION)==WS_CAPTION) return false;
    RECT r{}; MONITORINFO m{};m.cbSize=sizeof(m);
    if(!GetWindowRect(fg,&r) || !GetMonitorInfoW(monitor,&m) || r.left>m.rcMonitor.left || r.top>m.rcMonitor.top ||
        r.right<m.rcMonitor.right || r.bottom<m.rcMonitor.bottom) return false;
    wchar_t cls[64]{};GetClassNameW(fg,cls,64);
    return wcscmp(cls,L"WorkerW") && wcscmp(cls,L"Progman") && wcscmp(cls,L"Shell_TrayWnd");
}
void frame(DWORD now) {
    CURSORINFO ci{};ci.cbSize=sizeof(ci);
    if(!GetCursorInfo(&ci) || ci.flags!=CURSOR_SHOWING || !ci.hCursor) {stop();return;}
    if(skipFullscreen && DWORD(now-screenCheck)>=160) {
        screenCheck=now;
        if(fullscreen(ci.ptScreenPos)) {stop();return;}
    }
    double target=DWORD(now-signalTime)>hold?1.0:desired;
    double elapsed=std::min<DWORD>(now-lastFrame,80);lastFrame=now;
    scale+=(target-scale)*(1-std::exp(-elapsed/(target>scale?52:73)));
    if((target==1 && scale<1.045) || !overlay.draw(ci,scale)) stop();
}
void pulse(bool preview,DWORD now) {
    if(!animating) {
        if(!SetTimer(host,frameTimer,15,nullptr)) return;
        animating=true; screenCheck=now-160;lastFrame=now-15;
        desired=1+(maxScale-1)*0.66;
    }
    if(preview) desired=maxScale;
    else desired=std::min(double(maxScale),desired+std::min<DWORD>(now-signalTime,40)*0.006);
    hold=preview?580:135;signalTime=now;
}
int physicalButtons() {
    int mask=0,index=0;
    for(int key:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2}) {
        if(GetAsyncKeyState(key)&0x8000) mask|=1<<index;
        ++index;
    }
    return mask;
}
void resetInput() {detector.reset();haveAbsolute=false;calibration.interrupt();}
void input(const RAWINPUT& raw,DWORD eventTime) {
    const RAWMOUSE& m=raw.data.mouse;
    if(device!=raw.header.hDevice) {device=raw.header.hDevice;resetInput();buttons=physicalButtons();}
    auto flags=m.usButtonFlags;
    bool transition=(flags&0x03ff)!=0;
    if(transition) {
        for(int i=0;i<5;++i) {
            if(flags&(1u<<(2*i))) buttons|=1<<i;
            if(flags&(2u<<(2*i))) buttons&=~(1<<i);
        }
        buttonCheck=eventTime; detector.reset();stop();
    }
    // A release on a secure desktop can be missing from this input queue.
    // Only resynchronize up-to-date packets, never queued historical samples.
    if(buttons && eventTime-buttonCheck>=120 && GetTickCount()-eventTime<24) {
        int current=physicalButtons();
        if(!current) {buttons=0;detector.reset();calibration.interrupt();}
        buttonCheck=eventTime;
    }
    int x=m.lLastX,y=m.lLastY;
    if(m.usFlags&MOUSE_MOVE_ABSOLUTE) {
        if(!haveAbsolute) {absoluteX=x;absoluteY=y;haveAbsolute=true;detector.reset();calibration.interrupt();}
        int width=GetSystemMetrics(m.usFlags&MOUSE_VIRTUAL_DESKTOP?SM_CXVIRTUALSCREEN:SM_CXSCREEN);
        int height=GetSystemMetrics(m.usFlags&MOUSE_VIRTUAL_DESKTOP?SM_CYVIRTUALSCREEN:SM_CYSCREEN);
        x=MulDiv(x-absoluteX,width,65535);y=MulDiv(y-absoluteY,height,65535);
        absoluteX=m.lLastX;absoluteY=m.lLastY;
    } else if(haveAbsolute) resetInput();
    calibration.packet(x,y,buttons!=0,transition,eventTime);
    if(paused || buttons || (!x && !y)) return;
    DWORD now=GetTickCount();
    if(detector.move(x,y,eventTime,level) && DWORD(now-eventTime)<110 && !physicalButtons())
        pulse(false,now);
    if(animating && DWORD(now-lastFrame)>=15) frame(now);
}
void menu() {
    HMENU h=CreatePopupMenu(),s=CreatePopupMenu(),z=CreatePopupMenu();
    if(!h || !s || !z) {if(h) DestroyMenu(h);if(s) DestroyMenu(s);if(z) DestroyMenu(z);return;}
    const wchar_t* names[]={L"低",L"标准",L"高"};
    for(int i=0;i<3;++i) AppendMenuW(s,MF_STRING|(level==i?MF_CHECKED:0),10+i,names[i]);
    for(int i=2;i<=7;++i) {
        auto str=std::to_wstring(i)+L" 倍";AppendMenuW(z,MF_STRING|(maxScale==i?MF_CHECKED:0),20+i,str.c_str());
    }
    AppendMenuW(h,MF_POPUP,(UINT_PTR)s,L"触发灵敏度");AppendMenuW(h,MF_POPUP,(UINT_PTR)z,L"最大放大倍数");
    AppendMenuW(h,MF_STRING,1,L"预览放大");AppendMenuW(h,MF_STRING,2,L"实鼠校准和验证…");
    AppendMenuW(h,MF_STRING|(paused?MF_CHECKED:0),3,L"暂停检测");
    AppendMenuW(h,MF_STRING|(skipFullscreen?MF_CHECKED:0),4,L"全屏时暂停");
    AppendMenuW(h,MF_STRING|(Startup::checked()?MF_CHECKED:0),6,L"开机自启动");
    AppendMenuW(h,MF_SEPARATOR,0,nullptr);AppendMenuW(h,MF_STRING,5,L"退出");
    POINT p{};GetCursorPos(&p);SetForegroundWindow(host);
    int id=TrackPopupMenu(h,TPM_RIGHTBUTTON|TPM_RETURNCMD,p.x,p.y,0,host,nullptr);
    DestroyMenu(h);PostMessageW(host,WM_NULL,0,0);
    if(id==1) pulse(true,GetTickCount());
    if(id==2) calibration.open(host,level,setLevel);
    if(id==3) {paused=!paused;resetInput();stop();}
    if(id==4) {skipFullscreen=!skipFullscreen;preferences(true);}
    if(id==5) PostMessageW(host,WM_CLOSE,0,0);
    if(id==6 && Startup::set(!Startup::checked())!=ERROR_SUCCESS)
        MessageBoxW(host,L"无法保存当前用户的开机自启动设置。",L"WhereIsCursor",MB_ICONERROR);
    if(id>=10 && id<=12) setLevel(id-10);
    if(id>=22 && id<=27) {maxScale=id-20;stop();preferences(true);}
}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if(taskbarCreated && m==taskbarCreated) {Shell_NotifyIconW(NIM_ADD,&tray);return 0;}
    if(m==WM_INPUT) {
        RAWINPUT raw{};UINT bytes=sizeof(raw);
        if(GetRawInputData((HRAWINPUT)lp,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw) && raw.header.dwType==RIM_TYPEMOUSE)
            input(raw,DWORD(GetMessageTime()));
        return DefWindowProcW(w,m,wp,lp);
    }
    if(m==WM_INPUT_DEVICE_CHANGE || m==WM_POWERBROADCAST) {
        resetInput();device=nullptr;buttons=physicalButtons();stop();
    }
    if(m==WM_TIMER && wp==frameTimer && animating) {frame(GetTickCount());return 0;}
    if(m==trayMessage) {
        if(lp==WM_RBUTTONUP) menu();
        if(lp==WM_LBUTTONDBLCLK) calibration.open(host,level,setLevel);
        return 0;
    }
    if(m==WM_DESTROY) {calibration.close();stop();Shell_NotifyIconW(NIM_DELETE,&tray);PostQuitMessage(0);return 0;}
    return DefWindowProcW(w,m,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int) {
    DrawingRuntime drawing;
    if(!drawing.token) return 1;
    // Share the existing lock with v1.0 so an upgrade cannot start two listeners.
    HANDLE mutex=CreateMutexW(nullptr,FALSE,L"Local\\PointerLiftNative.1");
    if(!mutex || GetLastError()==ERROR_ALREADY_EXISTS) {
        if(mutex) CloseHandle(mutex);
        MessageBoxW(nullptr,L"请从任务栏通知区域打开 WhereIsCursor。",L"WhereIsCursor",MB_OK);return 0;
    }
    preferences(false);
    WNDCLASSW cls{};cls.lpfnWndProc=proc;cls.hInstance=instance;cls.lpszClassName=L"WhereIsCursorHost";
    RegisterClassW(&cls);
    host=CreateWindowW(cls.lpszClassName,L"WhereIsCursor",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
    RAWINPUTDEVICE mouse{1,2,RIDEV_INPUTSINK|RIDEV_DEVNOTIFY,host};
    if(!host || !RegisterRawInputDevices(&mouse,1,sizeof(mouse))) {
        MessageBoxW(nullptr,L"无法注册 Raw Input 鼠标设备。",L"WhereIsCursor",MB_ICONERROR);return 1;
    }
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    tray.cbSize=sizeof(tray);tray.hWnd=host;tray.uID=1;tray.uCallbackMessage=trayMessage;
    tray.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    tray.hIcon=(HICON)LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED);
    lstrcpynW(tray.szTip,L"WhereIsCursor · 摇晃找鼠标",128);
    if(!Shell_NotifyIconW(NIM_ADD,&tray)) {MessageBoxW(nullptr,L"无法添加托盘图标。",L"WhereIsCursor",MB_ICONERROR);return 1;}
    int argc=0; auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(argv && argc>=2 && !wcscmp(argv[1],L"--calibrate"))
        calibration.open(host,level,setLevel,argc==3?argv[2]:L"");
    if(argv) LocalFree(argv);
    MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0) {TranslateMessage(&msg);DispatchMessageW(&msg);}
    CloseHandle(mutex);return 0;
}
