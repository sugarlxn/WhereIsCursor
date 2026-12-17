#pragma once
#include "gesture.hpp"
#include <windows.h>
#include <commdlg.h>
#include <string>
#include <vector>
#include <cstdio>

struct Sample {uint32_t ms; int x,y; bool held,reset;};
struct Trial {std::vector<Sample> samples; std::array<bool,3> hits{};};
class Calibration {
    HWND owner=nullptr,window=nullptr,label=nullptr,button=nullptr;
    bool recording=false, hotkey=false, pendingReset=false;
    std::vector<Trial> trials;
    uint32_t start=0;
    int chosen=1, baseline=1;
    bool applied=false;
    std::wstring reportPath;
    void (*apply)(int)=nullptr;
    static constexpr int scenarios=5;
    static const wchar_t* name(int i) {
        static const wchar_t* names[]={L"小幅快速来回摇动",L"沿对角线快速来回摇动",L"把指针贴到屏幕边缘，再向边缘方向来回摇动",L"快速单向跨屏（单屏可从一侧移向另一侧）",L"按住左键来回拖选文字"};
        return names[i%scenarios];
    }
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp) {
        if(m==WM_NCCREATE) SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        auto self=(Calibration*)GetWindowLongPtrW(w,GWLP_USERDATA);
        if(self) {
            if(m==WM_COMMAND && LOWORD(wp)==1) {self->toggle(); return 0;}
            if(m==WM_COMMAND && LOWORD(wp)==2) {self->save(); return 0;}
            if(m==WM_HOTKEY) {self->toggle(); return 0;}
            if(m==WM_DESTROY) {
                UnregisterHotKey(w,1); self->window=nullptr; self->recording=false;
                self->trials.clear(); return 0;
            }
        }
        return DefWindowProcW(w,m,wp,lp);
    }
    std::pair<int,int> errors(int offset,int level) const {
        int miss=0, falseAlarm=0;
        for(int i=0;i<5;++i) {
            bool detected=trials[offset+i].hits[level];
            if(i<3 && !detected) ++miss;
            if(i>=3 && detected) ++falseAlarm;
        }
        return {miss,falseAlarm};
    }
    void refresh() {
        int n=int(trials.size())-(recording?1:0);
        std::wstring message;
        if(n==10) {
            auto e=errors(5,chosen);
            message=L"验证轮（独立的 5 次动作）\r\n漏触发 "+std::to_wstring(e.first)+L" / 3，误触发 "+std::to_wstring(e.second)+L" / 2。\r\n建议灵敏度："+std::wstring(chosen==0?L"低":chosen==1?L"标准":L"高");
            SetWindowTextW(button,applied?L"已应用":L"应用灵敏度");
            EnableWindow(button,!applied);
            EnableWindow(GetDlgItem(window,2),TRUE);
        } else {
            message=(n<5?L"校准轮  ":L"验证轮  ")+std::to_wstring(n%5+1)+L" / 5\r\n"+name(n)+L"。\r\n";
            message+=recording?L"正在采集。完成一次动作后结束本次采样。":L"准备好后开始采样，每次只做一个动作。";
            message+=hotkey?L"\r\nF8 开始 / 结束，可在其他应用中操作。":L"\r\nF8 已被占用，请使用下方按钮。";
            SetWindowTextW(button,recording?L"结束本次采样":L"开始采样");
        }
        SetWindowTextW(label,message.c_str());
    }
    void toggle() {
        if(trials.size()==10 && !recording) {
            if(!applied) {apply(chosen); applied=true; refresh();} return;
        }
        if(!recording) {
            trials.emplace_back(); recording=true; pendingReset=true; start=GetTickCount(); refresh(); return;
        }
        recording=false;
        auto& trial=trials.back();
        bool moved=false,dragged=false;
        for(auto& s:trial.samples) if(s.x || s.y) {moved=true; dragged|=s.held;}
        if(!moved || (trials.size()%5==0 && !dragged)) {
            trials.pop_back(); refresh();
            MessageBoxW(window,L"没有采集到该动作的有效移动，请重试。拖选场景需要按住鼠标键移动。",L"采样",MB_OK); return;
        }
        for(int level=0;level<3;++level) {
            Gesture detector;
            for(auto& s:trial.samples) {
                if(s.reset || s.held) detector.reset();
                if(!s.held && (s.x || s.y) && detector.move(s.x,s.y,s.ms,level)) trial.hits[level]=true;
            }
        }
        if(trials.size()==5) {
            chosen=baseline;
            auto cost=[&](int level) {auto e=errors(0,level);return e.first*2+e.second*3;};
            for(int level:{1,0,2}) if(cost(level)<cost(chosen)) chosen=level;
        }
        if(trials.size()==10 && !reportPath.empty()) writeCsv(reportPath.c_str());
        refresh();
    }
    void save() {
        wchar_t path[MAX_PATH]=L"WhereIsCursor-traces.csv";
        OPENFILENAMEW dlg{}; dlg.lStructSize=sizeof(dlg); dlg.hwndOwner=window;
        dlg.lpstrFile=path; dlg.nMaxFile=MAX_PATH; dlg.lpstrDefExt=L"csv";
        dlg.lpstrFilter=L"CSV\0*.csv\0"; dlg.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR;
        if(!GetSaveFileNameW(&dlg)) return;
        writeCsv(path);
    }
    void writeCsv(const wchar_t* path) {
        FILE* out=_wfopen(path,L"wb");
        if(!out) {MessageBoxW(window,L"无法写入文件。",L"导出",MB_OK);return;}
        fprintf(out,"phase,scenario,ms,dx,dy,held,reset,detected_trial_low,detected_trial_standard,detected_trial_high,chosen_level_0_to_2\n");
        const char* ids[]={"small","diagonal","edge","cross_screen","selection"};
        for(size_t i=0;i<trials.size();++i) {
            auto& tr=trials[i];
            for(auto& s:tr.samples) fprintf(out,"%s,%s,%u,%d,%d,%d,%d,%d,%d,%d,%d\n",i<5?"train":"validation",ids[i%5],unsigned(s.ms),s.x,s.y,s.held,s.reset,tr.hits[0],tr.hits[1],tr.hits[2],chosen);
        }
        bool failed=ferror(out)!=0;
        if(fclose(out)!=0 || failed) MessageBoxW(window,L"文件写入未完成。",L"导出",MB_OK);
    }
public:
    void open(HWND parent,int level,void (*callback)(int),const wchar_t* report=L"") {
        if(window) {ShowWindow(window,SW_RESTORE); SetForegroundWindow(window); return;}
        reportPath=report; owner=parent; apply=callback; baseline=chosen=level; applied=false; trials.clear();
        auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=proc;
        cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
        cls.hCursor=LoadCursor(nullptr,IDC_ARROW); cls.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
        cls.lpszClassName=L"WhereIsCursorCalibration"; RegisterClassW(&cls);
        window=CreateWindowW(cls.lpszClassName,L"WhereIsCursor · 实鼠校准",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
            CW_USEDEFAULT,CW_USEDEFAULT,540,270,parent,nullptr,instance,this);
        if(!window) return;
        auto child=[&](LPCWSTR type,LPCWSTR title,DWORD style,int x,int y,int w,int h,int id) {
            HWND c=CreateWindowW(type,title,WS_VISIBLE|WS_CHILD|style,x,y,w,h,window,(HMENU)(INT_PTR)id,instance,nullptr);
            SendMessageW(c,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),TRUE); return c;
        };
        label=child(L"STATIC",L"",0,16,12,492,90,0);
        child(L"EDIT",L"可在这里按住左键来回拖选这段文字，测试是否误触。",WS_BORDER|ES_AUTOHSCROLL,16,111,492,30,0);
        button=child(L"BUTTON",L"",BS_PUSHBUTTON,16,164,130,32,1);
        HWND exportBtn=child(L"BUTTON",L"导出轨迹 CSV",BS_PUSHBUTTON,160,164,130,32,2);
        EnableWindow(exportBtn,FALSE);
        hotkey=RegisterHotKey(window,1,MOD_NOREPEAT,VK_F8)!=0;
        refresh(); ShowWindow(window,SW_SHOW); SetForegroundWindow(window);
    }
    void interrupt(){pendingReset=true;}
    void packet(int x,int y,bool held,bool reset,uint32_t t) {
        if(!recording || int32_t(t-start)<0) return;
        // Bound an abandoned recording. Discard it, so truncation never counts as a result.
        if(t-start>20000 || trials.back().samples.size()>=200000) {
            recording=false; trials.pop_back(); refresh(); return;
        }
        trials.back().samples.push_back({t-start,x,y,held,reset||pendingReset});
        pendingReset=false;
    }
    void close(){if(window) DestroyWindow(window);}
};
