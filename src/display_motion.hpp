#pragma once
#include <algorithm>
#include <cmath>

namespace mini {
struct DisplaySpring {
    float value=0,velocity=0;
    void step(float target,float seconds,float frequency=32.f) {
        float t=std::clamp(seconds,0.f,.1f),offset=value-target;
        float c=velocity+frequency*offset,decay=std::exp(-frequency*t);
        value=target+(offset+c*t)*decay;
        velocity=(velocity-frequency*c*t)*decay;
        if(std::abs(value-target)<.001f&&std::abs(velocity)<.01f){value=target;velocity=0;}
    }
};
struct DisplayIconMotion {
    bool initialized=false;
    DisplaySpring level;
    void reset(float value) {initialized=true;level={value,0};}
    float update(float value,float seconds,bool immediate) {
        if(!initialized||immediate)reset(value);
        else level.step(value,seconds);
        return std::clamp(level.value,0.f,100.f);
    }
    bool moving(float value) const {return initialized&&(level.value!=value||level.velocity!=0);}
};
// Direct pointer tracking plus a small spring only for magnetic attraction.
// Percent/second makes intent detection independent of DPI and track width.
struct DisplayMotion {
    bool dragging=false,valid=false;
    float raw=0,lastPointer=0,speed=0,instantSpeed=0,idle=0,dwell=0;
    int anchor=-1,candidate=-1;
    DisplaySpring magnet,press,edge;
    void begin(float percent) {
        *this={};dragging=valid=true;raw=std::clamp(percent,0.f,100.f);lastPointer=percent;
    }
    void sample(float percent,float seconds) {
        float dt=std::max(seconds,.001f);
        instantSpeed=std::abs(percent-lastPointer)/dt;
        speed+=(instantSpeed-speed)*(1.f-std::exp(-dt/.045f));
        lastPointer=percent;raw=std::clamp(percent,0.f,100.f);idle=0;
        if(anchor>=0&&(std::abs(raw-anchor)>2.8f||instantSpeed>65.f))anchor=-1;
        if(std::max(speed,instantSpeed)>18.f){dwell=0;candidate=-1;}
    }
    void step(float seconds) {
        float dt=std::clamp(seconds,0.f,.1f);idle+=dt;
        float effectiveSpeed=std::max(speed,instantSpeed)*std::exp(-std::max(0.f,idle-.025f)/.065f);
        if(dragging&&anchor<0){
            int nearest=int(std::round(raw/20.f))*20;
            if(nearest>0&&nearest<100&&std::abs(raw-nearest)<=1.8f&&effectiveSpeed<18.f){
                if(candidate!=nearest){candidate=nearest;dwell=0;}
                dwell+=dt;if(dwell>=.09f)anchor=nearest;
            }else {candidate=-1;dwell=0;}
        }
        magnet.step(dragging&&anchor>=0?anchor-raw:0.f,dt);
        press.step(dragging?1.f:0.f,dt,28.f);
        float overshoot=std::abs(lastPointer-raw);
        edge.step(dragging?overshoot/(overshoot+8.f):0.f,dt,26.f);
    }
    float visual() const {return std::clamp(raw+magnet.value,0.f,100.f);}
    int value() const {return anchor>=0?anchor:int(std::round(raw));}
    int release() {
        int committed=value();float before=visual();raw=float(committed);
        magnet.value=before-raw;dragging=false;anchor=-1;return committed;
    }
    bool animating() const {
        return dragging||std::abs(magnet.value)>.001f||std::abs(magnet.velocity)>.01f||press.value>.001f||edge.value>.001f;
    }
};
}
