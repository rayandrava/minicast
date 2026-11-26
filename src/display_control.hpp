#pragma once
#include "platform.hpp"
#include <memory>

namespace mini {
struct DisplayDevice {
    std::wstring id, name, connection;
    RECT bounds{};
    bool primary=false, audio=false;
    bool builtinSpeakers=false, displayAudioOutput=false;
    int brightness=-1, volume=-1;
    std::wstring brightnessStatus, volumeStatus;
};
struct DisplaySnapshot {
    uint64_t generation=0;
    bool busy=false;
    std::vector<DisplayDevice> devices;
    std::wstring feedback;
};
struct DisplayWrite {std::wstring id; bool volume=false; int value=0;};
inline const DisplayDevice* display_brightness_at(const std::vector<DisplayDevice>& devices,const RECT& bounds) {
    for(const auto& device:devices)
        if(!device.audio&&device.brightness>=0&&EqualRect(&device.bounds,&bounds))return &device;
    return nullptr;
}
// Keep requested values visible until their worker batch completes. A newer
// queued request must also win over the readback of an older in-flight write.
inline void overlay_display_writes(std::vector<DisplayDevice>& devices,const std::vector<DisplayWrite>& writes) {
    for(const auto& write:writes)for(auto& device:devices)if(device.id==write.id){
        (write.volume?device.volume:device.brightness)=write.value;break;
    }
}
// All driver and COM calls run on a single, demand-driven worker. Its shared
// state outlives the UI if a faulty driver blocks; shutdown never waits on it.
class DisplayControl {
    struct State;
    std::shared_ptr<State> state;
public:
    DisplayControl();
    ~DisplayControl();
    void refresh(HWND window, UINT message);
    void invalidate();
    DisplaySnapshot snapshot() const;
    bool set(uint64_t generation, const std::vector<DisplayWrite>& writes);
};
}
