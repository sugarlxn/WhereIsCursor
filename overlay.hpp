#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "ink.hpp"

struct Surface {
    HDC dc=nullptr;
    HBITMAP bitmap=nullptr;
    HGDIOBJ old=nullptr;
    uint32_t* bits=nullptr;
    int w=0,h=0;
    Surface()=default;
    Surface(const Surface&)=delete;
    ~Surface(){clear();}
    void clear() {
        if(old && old!=HGDI_ERROR) SelectObject(dc,old);
        if(bitmap) DeleteObject(bitmap);
        if(dc) DeleteDC(dc);
        old=nullptr; dc=nullptr; bitmap=nullptr; bits=nullptr; w=h=0;
    }
    bool create(int width,int height) {
        clear();
        BITMAPINFO info{};
        auto& b=info.bmiHeader;
        b.biSize=sizeof(b); b.biWidth=width; b.biHeight=-height;
        b.biPlanes=1; b.biBitCount=32; b.biCompression=BI_RGB;
        dc=CreateCompatibleDC(nullptr);
        if(!dc) return false;
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&bits),nullptr,0);
        if(!bitmap || !bits) return false;
        old=SelectObject(dc,bitmap);
        w=width; h=height;
        return old && old!=HGDI_ERROR;
    }
};

struct PointerImage {
    HCURSOR handle=nullptr;
    int width=0,height=0,hotX=0,hotY=0;
    std::vector<uint32_t> pixels;
    InkShape ink;
    bool capture(HCURSOR cursor) {
        ICONINFO icon{};
        if(!GetIconInfo(cursor,&icon)) return false;
        BITMAP bm{};
        bool color=icon.hbmColor!=nullptr;
        bool ok=GetObjectW(color?icon.hbmColor:icon.hbmMask,sizeof(bm),&bm)!=0;
        if(icon.hbmColor) DeleteObject(icon.hbmColor);
        if(icon.hbmMask) DeleteObject(icon.hbmMask);
        int w=bm.bmWidth, h=color?bm.bmHeight:bm.bmHeight/2;
        if(!ok || w<=0 || h<=0 || w>512 || h>512) return false;
        Surface black,white;
        if(!black.create(w,h) || !white.create(w,h)) return false;
        std::fill_n(black.bits,w*h,0u);
        std::fill_n(white.bits,w*h,0xFFFFFFFFu);
        if(!DrawIconEx(black.dc,0,0,cursor,w,h,0,nullptr,DI_NORMAL) ||
           !DrawIconEx(white.dc,0,0,cursor,w,h,0,nullptr,DI_NORMAL)) return false;
        GdiFlush();
        pixels.resize(w*h);
        std::vector<int> inverted;
        for(int i=0;i<w*h;++i) {
            uint32_t k=black.bits[i], v=white.bits[i];
            int trans=0; bool invert=false;
            for(int shift=0;shift<24;shift+=8) {
                int diff=int((v>>shift)&255)-int((k>>shift)&255);
                trans+=diff;
                if(diff<-8) invert=true;
            }
            if(invert) {pixels[i]=0xFFFFFFFFu; inverted.push_back(i);}
            else {
                unsigned alpha=255-std::clamp((trans+1)/3,0,255);
                pixels[i]=(alpha<<24)|(k&0x00FFFFFFu);
            }
        }
        InkShape::Palette palette=InkShape::Palette::FromSource;
        if(cursor==LoadCursorW(nullptr,IDC_ARROW) || cursor==LoadCursorW(nullptr,IDC_HAND))
            palette=InkShape::Palette::Light;
        else if(cursor==LoadCursorW(nullptr,IDC_IBEAM) || inverted.size()>pixels.size()/10)
            palette=InkShape::Palette::Dark;
        ink.capture(pixels,w,h,palette);
        // Background inversion cannot be expressed by alpha blending. Give
        // inverse-only glyphs a dark outline so the white I-beam stays visible.
        for(int i:inverted) for(int off:{-w,w,-1,1}) {
            int j=i+off;
            if(j>=0 && j<w*h && std::abs(j%w-i%w)<=1 && pixels[j]==0)
                pixels[j]=0xFF242424u;
        }
        width=w; height=h; hotX=icon.xHotspot; hotY=icon.yHotspot; handle=cursor;
        return true;
    }
};

class Overlay {
    HWND window=nullptr;
    Surface frame;
    PointerImage source;
    int previousWidth=0,previousHeight=0;
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp) {
        if(m==WM_NCHITTEST) return HTTRANSPARENT;
        if(m==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefWindowProcW(w,m,wp,lp);
    }
    bool initialize() {
        if(window) return true;
        WNDCLASSW cls{}; cls.hInstance=GetModuleHandleW(nullptr);
        cls.lpfnWndProc=proc; cls.lpszClassName=L"PointerLiftNativeOverlay";
        RegisterClassW(&cls);
        window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_TRANSPARENT|WS_EX_LAYERED,
            cls.lpszClassName,L"",WS_POPUP,0,0,1,1,nullptr,nullptr,cls.hInstance,nullptr);
        return window!=nullptr;
    }
public:
    ~Overlay(){if(window) DestroyWindow(window);}
    void hide() {
        if(window) ShowWindow(window,SW_HIDE);
        source.handle=nullptr; previousWidth=0;
    }
    bool draw(const CURSORINFO& ci,double scale) {
        if(!initialize()) return false;
        bool changed=source.handle!=ci.hCursor;
        if(changed && !source.capture(ci.hCursor)) return false;
        scale=std::min(scale,768.0/std::max(source.width,source.height));
        int w=std::max(1,int(std::lround(source.width*scale)));
        int h=std::max(1,int(std::lround(source.height*scale)));
        int pad=source.ink.available()?2:0;
        int fw=w+2*pad,fh=h+2*pad;
        POINT at{ci.ptScreenPos.x-LONG(std::lround(source.hotX*w/double(source.width)))-pad,
                 ci.ptScreenPos.y-LONG(std::lround(source.hotY*h/double(source.height)))-pad};
        // Refresh Z order even on a cached frame. Another topmost window can
        // move above the layer between animation ticks.
        constexpr UINT layerFlags=SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW;
        if(!changed && w==previousWidth && h==previousHeight)
            return SetWindowPos(window,HWND_TOPMOST,at.x,at.y,0,0,layerFlags)!=0;
        if(frame.w<fw || frame.h<fh) {
            if(!frame.create((fw+63)&~63,(fh+63)&~63)) return false;
        }
        if(source.ink.available()) {
            if(!source.ink.draw(frame.bits,frame.w,fw,fh,w/double(source.width),h/double(source.height),pad)) return false;
        } else resizeColor(w,h);
        SIZE size{fw,fh}; POINT origin{}; BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        if(!UpdateLayeredWindow(window,nullptr,&at,&size,frame.dc,&origin,0,&blend,ULW_ALPHA)) return false;
        if(!SetWindowPos(window,HWND_TOPMOST,0,0,0,0,layerFlags|SWP_NOMOVE)) return false;
        previousWidth=w; previousHeight=h;
        return true;
    }
private:
    void resizeColor(int w,int h) {
        // Bilinear interpolation in premultiplied BGRA, with a cached x mapping.
        struct Column {int a,b,f;};
        Column cols[768];
        for(int x=0;x<w;++x) {
            double sx=std::clamp((x+0.5)*source.width/w-0.5,0.0,double(source.width-1));
            int a=int(sx); cols[x]={a,std::min(a+1,source.width-1),int((sx-a)*256)};
        }
        for(int y=0;y<h;++y) {
            double sy=std::clamp((y+0.5)*source.height/h-0.5,0.0,double(source.height-1));
            int a=int(sy), f=int((sy-a)*256);
            auto top=source.pixels.data()+a*source.width;
            auto bottom=source.pixels.data()+std::min(a+1,source.height-1)*source.width;
            for(int x=0;x<w;++x) {
                auto c=cols[x]; uint32_t pixel=0;
                for(int shift=0;shift<32;shift+=8) {
                    auto channel=[shift](uint32_t p){return int((p>>shift)&255);};
                    int p=channel(top[c.a])*(256-c.f)+channel(top[c.b])*c.f;
                    int q=channel(bottom[c.a])*(256-c.f)+channel(bottom[c.b])*c.f;
                    pixel|=uint32_t((p*(256-f)+q*f+32768)>>16)<<shift;
                }
                frame.bits[y*frame.w+x]=pixel;
            }
        }
    }
};
