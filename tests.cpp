#include "gesture.hpp"
#include "overlay.hpp"
#include "startup.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <fstream>
#include <sstream>

void check(bool ok,const char* name) {
    if(!ok) {std::fprintf(stderr,"FAIL %s\n",name);std::exit(1);}
}
bool trace(int scenario,int period,int amplitude,double angle,int interval,int phase) {
    Gesture g;
    bool matched=false;
    double prevX=0,prevY=0;
    for(int t=0;t<period*4;t+=interval) {
        double theta=t*6.283185307/period;
        double primary=amplitude*std::sin(theta);
        double secondary=amplitude*0.04*std::sin(theta*2.1);
        if(scenario==3) primary=t*6.0;
        if(scenario==5) secondary=amplitude*std::cos(theta);
        double x=std::round(primary*std::cos(angle)-secondary*std::sin(angle));
        double y=std::round(primary*std::sin(angle)+secondary*std::cos(angle));
        double dx=x-prevX,dy=y-prevY; prevX=x;prevY=y;
        if(scenario==4) {g.reset();continue;}
        if(t && (dx || dy)) matched|=g.move(dx,dy,uint32_t(t+phase),1);
    }
    return matched;
}
void traces() {
    const char* names[]={"small","diagonal","edge raw deltas","one-way crossing","selection gated","circle"};
    for(int i=0;i<6;++i) {
        int total=0,errors=0;
        for(int freq:{1,4,8}) for(int period:{105,140,180}) for(int variant:{0,1,2,3}) {
            double angle=(i==1?0.70:0.0)+variant*0.035;
            int amplitude=i==0?18+variant*3:45+variant*9;
            bool hit=trace(i,period,amplitude,angle,freq,variant*17);
            ++total; errors+=(hit!=(i<3));
        }
        std::printf("synthetic %s: %d errors / %d\n",names[i],errors,total);
        check(!errors,names[i]);
    }
}
void cursorTest() {
    auto instance=GetModuleHandleW(nullptr);
    HWND editor=CreateWindowW(L"EDIT",L"WhereIsCursor",WS_POPUP|WS_BORDER|ES_MULTILINE,
        -29000,-29000,200,80,nullptr,nullptr,instance,nullptr);
    check(editor!=nullptr,"native EDIT");
    SendMessageW(editor,WM_SETCURSOR,(WPARAM)editor,MAKELPARAM(HTCLIENT,WM_MOUSEMOVE));
    // Read the EDIT control's selected shape on its owning thread.
    HCURSOR shape=GetCursor();
    check(shape==LoadCursorW(nullptr,IDC_IBEAM),"EDIT selects I-beam");
    PointerImage text,arrow,hand;
    check(text.capture(shape) && arrow.capture(LoadCursorW(nullptr,IDC_ARROW)) &&
        hand.capture(LoadCursorW(nullptr,IDC_HAND)),"capture native shapes");
    check(text.pixels!=arrow.pixels,"I-beam differs from arrow pixels");
    unsigned visible=0,empty=0;
    for(auto px:text.pixels) {if(px>>24) ++visible; else ++empty;}
    check(visible && empty,"I-beam has ink and transparency");
    CURSORINFO ci{}; ci.cbSize=sizeof(ci);ci.hCursor=shape;ci.ptScreenPos={-29000,-29000};
    Overlay overlay;
    check(overlay.draw(ci,4),"4x native I-beam frame");
    HWND layer=FindWindowW(L"WhereIsCursorOverlay",nullptr);
    RECT bounds{};check(layer && GetWindowRect(layer,&bounds),"overlay bounds");
    int textPad=text.ink.available()?2:0,arrowPad=arrow.ink.available()?2:0;
    check(bounds.left+textPad+4*text.hotX==ci.ptScreenPos.x && bounds.top+textPad+4*text.hotY==ci.ptScreenPos.y,"I-beam hotspot");
    ci.hCursor=arrow.handle;
    check(overlay.draw(ci,4) && GetWindowRect(layer,&bounds) && bounds.left+arrowPad+4*arrow.hotX==ci.ptScreenPos.x,"live switch to arrow");
    int handPad=hand.ink.available()?2:0;
    ci.hCursor=hand.handle;
    check(overlay.draw(ci,4) && GetWindowRect(layer,&bounds) &&
        bounds.left+handPad+4*hand.hotX==ci.ptScreenPos.x &&
        bounds.top+handPad+4*hand.hotY==ci.ptScreenPos.y,"live switch to hand at its hotspot");
    HWND cover=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,
        bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,nullptr,nullptr,instance,nullptr);
    check(cover!=nullptr,"competing topmost window");
    auto above=[](HWND upper,HWND lower) {
        for(HWND window=GetWindow(lower,GW_HWNDPREV);window;window=GetWindow(window,GW_HWNDPREV))
            if(window==upper) return true;
        return false;
    };
    HWND foreground=GetForegroundWindow();
    for(double zoom:{4.0,5.0}) {
        check(SetWindowPos(cover,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW) &&
            above(cover,layer),"competing window moves above overlay");
        check(overlay.draw(ci,zoom) && above(layer,cover),"redraw reasserts topmost Z order");
    }
    check(GetForegroundWindow()==foreground,"topmost overlay does not activate");
    DestroyWindow(cover);
    for(auto img:{&text,&arrow,&hand}) {
        check(img->ink.available(),"native monochrome vector outline");
        Surface pixels;
        int w=img->width*5+4,h=img->height*5+4;
        check(pixels.create(w,h) && img->ink.draw(pixels.bits,w,w,h,5,5,2),"5x vector rendering");
        int black=0,light=0,transparent=0;
        for(int i=0;i<w*h;++i) {
            auto p=pixels.bits[i];int alpha=p>>24;
            if(alpha>245 && (p&255)<40) ++black;
            if(alpha>210 && (p&255)>200) ++light;
            if(!alpha) ++transparent;
        }
        check(black>0 && light>0 && transparent>0,"both colors and transparent background");
        check(img==&text?black>light:light>black,"I-beam uses black fill, arrow and hand use white fill");
    }
    check(SendMessageW(layer,WM_NCHITTEST,0,0)==HTTRANSPARENT,"pass clicks through");
    overlay.hide();check(!IsWindowVisible(layer),"overlay stops");DestroyWindow(editor);
    std::puts("PASS native EDIT selects I-beam, live arrow and hand, hotspot, topmost Z order, click-through");
}
int main(int argc,char** argv) {
    DrawingRuntime runtime;check(runtime.token!=0,"GDI+ startup");
    if(argc==3 && std::string(argv[1])=="--replay") {
        std::ifstream stream(argv[2]);check(bool(stream),"open real trace CSV");
        std::string line,phase,scene; std::getline(stream,line);
        Gesture detectors[3]; bool hits[3]{};
        auto report=[&] {
            if(!phase.empty()) std::printf("%s %s: %d %d %d\n",phase.c_str(),scene.c_str(),hits[0],hits[1],hits[2]);
        };
        while(std::getline(stream,line)) {
            std::istringstream columns(line); std::string p,s,rest;
            std::getline(columns,p,',');std::getline(columns,s,',');std::getline(columns,rest);
            if(p!=phase || s!=scene) {report();phase=p;scene=s;
                for(int i=0;i<3;++i){detectors[i].reset();hits[i]=false;}}
            unsigned t;int x,y,held,reset;
            check(std::sscanf(rest.c_str(),"%u,%d,%d,%d,%d",&t,&x,&y,&held,&reset)==5,"CSV sample");
            for(int i=0;i<3;++i) {
                if(reset || held) detectors[i].reset();
                if(!held && (x || y)) hits[i]|=detectors[i].move(x,y,t,i);
            }
        }
        report();return 0;
    }
    traces();
    if(argc==1 || std::strcmp(argv[1],"--gesture-only")) cursorTest();
    HICON icon=(HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(1),IMAGE_ICON,16,16,LR_SHARED);
    check(icon!=nullptr,"embedded small icon");
    std::wstring testKey=L"Software\\WhereIsCursor-RunCheck-"+std::to_wstring(GetCurrentProcessId());
    HKEY key=nullptr;
    check(RegCreateKeyExW(HKEY_CURRENT_USER,testKey.c_str(),0,nullptr,REG_OPTION_VOLATILE,KEY_ALL_ACCESS,nullptr,&key,nullptr)==ERROR_SUCCESS,"isolated test key");
    auto legacy=Startup::command(L"PointerLiftNative.exe");
    check(!legacy.empty() && RegSetValueExW(key,Startup::legacyValueName,0,REG_SZ,
        reinterpret_cast<const BYTE*>(legacy.c_str()),DWORD((legacy.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS,
        "simulate old executable in the same folder");
    RegCloseKey(key);
    check(!Startup::checked(HKEY_CURRENT_USER,testKey.c_str()) &&
        Startup::set(true,HKEY_CURRENT_USER,testKey.c_str())==ERROR_SUCCESS &&
        Startup::checked(HKEY_CURRENT_USER,testKey.c_str()) &&
        !Startup::matches(HKEY_CURRENT_USER,testKey.c_str(),Startup::legacyValueName,legacy) &&
        Startup::set(false,HKEY_CURRENT_USER,testKey.c_str())==ERROR_SUCCESS &&
        !Startup::checked(HKEY_CURRENT_USER,testKey.c_str()),"startup toggle on/off");
    RegDeleteKeyW(HKEY_CURRENT_USER,testKey.c_str());
    std::puts("PASS cursor palette pixels, multi-size icon, startup command round trip");
}
