#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

struct Delta { double x=0, y=0; uint32_t time=0; };
struct Gesture {
    static constexpr int capacity=48;
    std::array<Delta,capacity> history{};
    int next=0, count=0;
    uint32_t bucketStart=0, last=0;
    double dx=0, dy=0;
    bool started=false;
    double runX=0,runY=0,peakLength=0,approachX=0,approachY=0,retreatX=0,retreatY=0;
    uint32_t runStart=0;

    void reset() {
        started=false; count=0; next=0; dx=dy=0;
        runX=runY=peakLength=approachX=approachY=retreatX=retreatY=0;
    }
    void trackApproach(double x,double y,uint32_t t) {
        // A prolonged sweep followed by broad returns on the same axis often
        // occurs when navigating between screens. Short shakes remain eligible.
        if(x*runX+y*runY<0) {
            retreatX+=x;retreatY+=y;
            if(retreatX*retreatX+retreatY*retreatY<14*14) return;
            runX=retreatX;runY=retreatY;runStart=t;
        } else {
            runX+=x+retreatX;runY+=y+retreatY;
        }
        retreatX=retreatY=0;
        double length2=runX*runX+runY*runY;
        if(t-runStart>=260 && length2>peakLength*peakLength) {
            peakLength=std::sqrt(length2);approachX=runX/peakLength;approachY=runY/peakLength;
        }
    }

    // Sensor counts, independent of pointer acceleration and desktop clipping.
    bool move(double x,double y,uint32_t t,int level) {
        if (!started || t-last>150) {
            reset(); started=true; bucketStart=runStart=t;
        }
        last=t;
        if (t-bucketStart<10) { dx+=x; dy+=y; return false; }
        history[next]={dx,dy,bucketStart};
        trackApproach(dx,dy,bucketStart);
        next=(next+1)%capacity;
        count=std::min(count+1,capacity);
        dx=x; dy=y; bucketStart=t;
        return matches(t,level);
    }
    bool matches(uint32_t t,int level) const {
        const double minimum=level==0 ? 34 : (level==1 ? 21 : 12);
        int n=count;
        while(n && t-history[(next-n+capacity)%capacity].time>440) --n;
        if(n<7) return false;
        auto at=[&](int i)->const Delta& {return history[(next-n+i+capacity)%capacity];};
        // Orientation tensor: left/right reinforce one axis, as do both diagonals.
        double xx=0, yy=0, xy=0;
        for(int i=0;i<n;++i) {
            const auto& d=at(i);
            xx+=d.x*d.x; yy+=d.y*d.y; xy+=d.x*d.y;
        }
        double trace=xx+yy;
        if(trace<minimum*minimum*0.20) return false;
        double anisotropy=std::hypot(xx-yy,2*xy);
        if(anisotropy<trace*0.64) return false;
        double ax,ay;
        if(xx>=yy) {ax=xx-yy+anisotropy; ay=2*xy;}
        else {ax=2*xy; ay=yy-xx+anisotropy;}
        double norm=std::hypot(ax,ay); ax/=norm; ay/=norm;

        int direction=0, valid=0;
        double position=0, start=0, peak=0;
        double amplitudes[3]={};
        uint32_t beginning=at(0).time, peakTime=beginning, reversal=beginning;
        for(int i=0;i<n;++i) {
            const auto& d=at(i);
            position+=ax*d.x+ay*d.y;
            if(!direction) {
                if(std::abs(position-start)<minimum*0.35) continue;
                direction=position>start?1:-1;
            }
            if((position-peak)*direction>=0) {peak=position; peakTime=d.time; continue;}
            if((peak-position)*direction<minimum*0.42) continue;
            double length=std::abs(peak-start);
            uint32_t duration=peakTime-beginning;
            if(length>=minimum && duration>=10 && duration<=170) {
                amplitudes[valid%3]=length;
                ++valid;
            } else valid=0;
            start=peak; beginning=peakTime; reversal=d.time;
            peak=position; peakTime=d.time; direction=-direction;
        }
        if(valid<3 || t-reversal>95) return false;
        auto limits=std::minmax_element(amplitudes,amplitudes+3);
        if(peakLength>minimum*12 && std::abs(ax*approachX+ay*approachY)>0.92 &&
           *limits.second>peakLength*0.15) return false;
        return *limits.first>=0.24*(*limits.second);
    }
};
