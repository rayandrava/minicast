#pragma once
#include <string>
#include <cstdint>
#include <sstream>
#include <optional>
#include <algorithm>
#include <cwctype>
#include <cmath>

namespace mini {
// DisplayConfig uses an interface path; WMI uses a PnP instance plus an
// optional numeric instance suffix. Match the complete device, not its model.
inline std::wstring display_instance_key(std::wstring value,bool wmi=false) {
    std::transform(value.begin(),value.end(),value.begin(),::towlower);
    if(value.starts_with(L"\\\\?\\"))value.erase(0,4);
    std::replace(value.begin(),value.end(),L'#',L'\\');
    if(auto guid=value.find(L"\\{");guid!=std::wstring::npos)value.resize(guid);
    if(wmi){auto suffix=value.rfind(L'_');
        if(suffix!=std::wstring::npos&&suffix+1<value.size()&&
            std::all_of(value.begin()+suffix+1,value.end(),[](wchar_t c){return c>=L'0'&&c<=L'9';}))value.resize(suffix);
    }
    return value;
}
inline bool display_instance_matches(const std::wstring& instance,const std::wstring& pathKey,const std::wstring& interfaceKey) {
    auto key=display_instance_key(instance,true);
    return !key.empty()&&key==(pathKey.empty()?interfaceKey:pathKey);
}
struct DisplayQuery {
    bool volume=false, relative=false;
    int value=0;
    std::wstring target;
};
inline std::optional<DisplayQuery> parse_display_query(const std::wstring& text) {
    std::wistringstream input(text);std::wstring verb,word;input>>verb;
    std::transform(verb.begin(),verb.end(),verb.begin(),::towlower);
    if(verb!=L"brightness"&&verb!=L"dim"&&verb!=L"volume")return {};
    DisplayQuery result;result.volume=verb==L"volume";
    std::wstring last;
    while(input>>word){if(!last.empty()){if(!result.target.empty())result.target+=L" ";result.target+=last;}last=word;}
    if(last.empty())return {};
    if(last.back()==L'%')last.pop_back();
    if(last.empty())return {};
    result.relative=last.front()==L'+'||last.front()==L'-';
    size_t first=result.relative?1:0;
    if(first==last.size()||last.size()>4)return {};
    int value=0;for(size_t i=first;i<last.size();++i){if(last[i]<L'0'||last[i]>L'9')return {};value=value*10+last[i]-L'0';}
    if(value>100)return {};
    result.value=last.front()==L'-'?-value:value;
    return result;
}
inline int display_percent(unsigned value,unsigned minimum,unsigned maximum) {
    if(maximum<=minimum)return -1;
    return int((uint64_t(std::clamp(value,minimum,maximum)-minimum)*100+(maximum-minimum)/2)/(maximum-minimum));
}
inline unsigned display_raw(int percent,unsigned minimum,unsigned maximum) {
    if(maximum<=minimum)return minimum;
    return minimum+unsigned((uint64_t(std::clamp(percent,0,100))*(maximum-minimum)+50)/100);
}
inline int display_slider_value(float x,float left,float width) {
    return std::clamp(int((x-left)/width*100.f+.5f),0,100);
}
inline float display_text_opacity(float handle,float left,float right) {
    float distance=std::max({left-handle,handle-right,0.f});
    float t=std::clamp(distance/24.f,0.f,1.f);
    return t*t*(3.f-2.f*t);
}
}
