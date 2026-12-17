#pragma once
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

struct DrawingRuntime {
    ULONG_PTR token=0;
    DrawingRuntime(){Gdiplus::GdiplusStartupInput input;Gdiplus::GdiplusStartup(&token,&input,nullptr);}
    ~DrawingRuntime(){if(token) Gdiplus::GdiplusShutdown(token);}
};

class InkShape {
    using Point=Gdiplus::PointF;
    using Ring=std::vector<Point>;
    using Rings=std::vector<Ring>;
    Rings body, detail;
    bool lightBody=false;

    static void simplify(const Ring& ring,size_t first,size_t last,Ring& result) {
        const Point a=ring[first], b=ring[last];
        double vx=b.X-a.X,vy=b.Y-a.Y, length=vx*vx+vy*vy;
        double worst=0.92*0.92;size_t split=0;
        for(size_t i=first+1;i<last;++i) {
            double x=ring[i].X-a.X,y=ring[i].Y-a.Y;
            double along=length?std::clamp((x*vx+y*vy)/length,0.0,1.0):0;
            double d=(x-along*vx)*(x-along*vx)+(y-along*vy)*(y-along*vy);
            if(d>worst){worst=d;split=i;}
        }
        if(split){simplify(ring,first,split,result);simplify(ring,split,last,result);}
        else result.push_back(b);
    }
    static Rings contours(const std::vector<unsigned char>& mask,int w,int h) {
        int stride=w+1;
        std::vector<unsigned char> edges(stride*(h+1));
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            int i=y*w+x,v=y*stride+x;
            if(!mask[i]) continue;
            if(!y || !mask[i-w]) edges[v]|=1;
            if(x+1==w || !mask[i+1]) edges[v+1]|=2;
            if(y+1==h || !mask[i+w]) edges[v+stride+1]|=4;
            if(!x || !mask[i-1]) edges[v+stride]|=8;
        }
        const int step[]={1,stride,-1,-stride};
        Rings paths;
        for(int start=0;start<int(edges.size());++start) while(edges[start]) {
            Ring raw; int v=start,dir=0;
            while(!(edges[v]&(1<<dir))) ++dir;
            do {
                raw.emplace_back(float(v%stride),float(v/stride));
                edges[v]&=~(1<<dir);v+=step[dir];
                if(v==start) break;
                for(int turn:{1,0,3,2}) {
                    int candidate=(dir+turn)%4;
                    if(edges[v]&(1<<candidate)){dir=candidate;break;}
                }
            } while(edges[v]);
            if(raw.size()<3) continue;
            raw.push_back(raw.front());
            Ring compact{raw.front()};
            simplify(raw,0,raw.size()-1,compact);
            compact.pop_back();
            if(compact.size()>=3) paths.push_back(std::move(compact));
        }
        return paths;
    }
    static void addPaths(Gdiplus::GraphicsPath& path,const Rings& rings) {
        for(auto& ring:rings) path.AddPolygon(ring.data(),int(ring.size()));
    }
public:
    enum class Palette { FromSource, Dark, Light };
    bool available() const {return !body.empty();}
    void capture(const std::vector<uint32_t>& pixels,int w,int h,Palette palette) {
        body.clear();detail.clear();
        int count=0,colored=0,light=0;
        std::vector<unsigned char> mask(w*h),lines(w*h);
        for(int i=0;i<w*h;++i) {
            uint32_t p=pixels[i];int a=p>>24;
            if(a<105) continue;
            int r=(p>>16)&255,g=(p>>8)&255,b=p&255;
            if(std::max({r,g,b})-std::min({r,g,b})>a*0.12) ++colored;
            light+=(r+g+b)>a*1.6;
            mask[i]=1;++count;
        }
        if(!count || colored*30>count) return;
        body=contours(mask,w,h);
        // Keep internal hand/arrow details, excluding the theme's exterior rim.
        bool lightFill=light*2>=count;
        lightBody=palette==Palette::Light || (palette==Palette::FromSource && lightFill);
        for(int y=1;y+1<h;++y) for(int x=1;x+1<w;++x) {
            int i=y*w+x;
            if(!(mask[i] && mask[i-1] && mask[i+1] && mask[i-w] && mask[i+w])) continue;
            auto p=pixels[i];double luminance=((p>>16)&255)/double(std::max(1u,p>>24));
            lines[i]=lightFill ? luminance<0.24 : luminance>0.80;
        }
        detail=contours(lines,w,h);
    }
    bool draw(uint32_t* bits,int stride,int width,int height,double sx,double sy,int padding) const {
        using namespace Gdiplus;
        Bitmap target(width,height,stride*4,PixelFormat32bppPARGB,(BYTE*)bits);
        Graphics g(&target);
        if(target.GetLastStatus()!=Ok || g.Clear(Color(0,0,0,0))!=Ok) return false;
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        Matrix transform(float(sx),0,0,float(sy),float(padding),float(padding));
        g.SetTransform(&transform);
        GraphicsPath silhouette(FillModeAlternate);
        addPaths(silhouette,body);
        const Color black(255,15,19,26), white(255,255,255,255);
        Pen rim(lightBody?black:Color(255,247,249,252),float((lightBody?3.8:2.8)/std::min(sx,sy)));
        rim.SetLineJoin(LineJoinRound);
        SolidBrush ink(lightBody?white:black), accent(lightBody?black:Color(255,231,237,245));
        if(lightBody) {
            if(g.FillPath(&ink,&silhouette)!=Ok || g.DrawPath(&rim,&silhouette)!=Ok) return false;
        } else if(g.DrawPath(&rim,&silhouette)!=Ok || g.FillPath(&ink,&silhouette)!=Ok) return false;
        if(!detail.empty()) {
            GraphicsPath inner(FillModeAlternate);addPaths(inner,detail);
            if(g.FillPath(&accent,&inner)!=Ok) return false;
        }
        g.Flush(FlushIntentionSync);
        return true;
    }
};
