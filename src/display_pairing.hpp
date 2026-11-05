#pragma once
#include "display_control.hpp"
#include <map>
#include <algorithm>
#include <cwctype>
namespace mini {
inline std::map<std::wstring,std::wstring> display_audio_pairs(const std::vector<DisplayDevice>& devices,const std::map<std::wstring,std::wstring>& overrides) {
    std::map<std::wstring,std::wstring> result;
    auto fold=[](std::wstring s){std::transform(s.begin(),s.end(),s.begin(),::towlower);return s;};
    auto available=[&](const std::wstring& id){return std::any_of(devices.begin(),devices.end(),[&](const auto& d){return d.audio&&d.volume>=0&&d.id==id;});};
    auto used=[&](const std::wstring& id){return std::any_of(result.begin(),result.end(),[&](const auto& p){return p.second==id;});};
    for(const auto& d:devices)if(!d.audio){auto it=overrides.find(d.id);if(it!=overrides.end()&&available(it->second)&&!used(it->second))result[d.id]=it->second;}
    int panels=0,speakers=0;std::wstring speaker;
    for(const auto& d:devices){if(!d.audio&&d.connection==L"Built-in display")++panels;if(d.audio&&d.builtinSpeakers&&d.volume>=0){++speakers;speaker=d.id;}}
    for(const auto& d:devices)if(!d.audio&&!overrides.contains(d.id)){
        if(d.connection==L"Built-in display"){if(panels==1&&speakers==1&&!used(speaker))result[d.id]=speaker;continue;}
        auto model=fold(d.name);if(model.size()<4)continue;
        int sameModel=0;for(const auto& other:devices)if(!other.audio&&fold(other.name)==model)++sameModel;
        if(sameModel!=1)continue;
        std::vector<std::wstring> matches;
        for(const auto& audio:devices)if(audio.audio&&audio.displayAudioOutput&&audio.volume>=0&&!used(audio.id)){
            auto name=fold(audio.name);auto pos=name.find(model);
            if(pos!=std::wstring::npos&&(pos==0||!iswalnum(name[pos-1]))&&(pos+model.size()==name.size()||!iswalnum(name[pos+model.size()])))matches.push_back(audio.id);
        }
        if(matches.size()==1)result[d.id]=matches.front();
    }
    return result;
}
}
