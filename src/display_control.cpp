#include "display_control.hpp"
#include "display_query.hpp"
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <devicetopology.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wbemidl.h>
#include <condition_variable>
#include <thread>
#include <mutex>
#include <map>
#include <cmath>

namespace mini {
namespace {
struct Bstr {BSTR p;explicit Bstr(const wchar_t* s):p(SysAllocString(s)){}~Bstr(){SysFreeString(p);}operator BSTR()const{return p;}};
std::wstring property(IWbemClassObject* object,const wchar_t* name) {
    VARIANT value;VariantInit(&value);std::wstring result;
    if(SUCCEEDED(object->Get(name,0,&value,nullptr,nullptr))&&value.vt==VT_BSTR&&value.bstrVal)result=value.bstrVal;
    VariantClear(&value);return result;
}
int number(IWbemClassObject* object,const wchar_t* name) {
    VARIANT value;VariantInit(&value);int result=-1;
    if(SUCCEEDED(object->Get(name,0,&value,nullptr,nullptr))){
        if(value.vt==VT_UI1)result=value.bVal;else if(value.vt==VT_I4)result=value.lVal;else if(value.vt==VT_BOOL)result=value.boolVal==VARIANT_FALSE?0:1;
    }VariantClear(&value);return result;
}
struct Endpoint {
    DisplayDevice device;
    HANDLE physical=nullptr;
    DWORD low=0,high=100,volumeHigh=100;
    bool vcpBrightness=false;
    std::wstring wmiPath;
    Com<IAudioEndpointVolume> audio;
    Endpoint()=default;Endpoint(Endpoint&& other)noexcept=default;
    Endpoint& operator=(Endpoint&& other)noexcept=default;
    Endpoint(const Endpoint&)=delete;
};
struct Backend {
    std::vector<Endpoint> endpoints;
    Com<IWbemServices> wmi;
    ~Backend(){clear();}
    void clear(){for(auto& e:endpoints)if(e.physical)DestroyPhysicalMonitor(e.physical);endpoints.clear();wmi.reset();}
    std::map<std::wstring,std::pair<std::wstring,int>> built_in() {
        std::map<std::wstring,std::pair<std::wstring,int>> result;
        Com<IWbemLocator> locator;
        if(FAILED(CoCreateInstance(CLSID_WbemLocator,nullptr,CLSCTX_INPROC_SERVER,IID_IWbemLocator,reinterpret_cast<void**>(locator.put()))))return result;
        if(FAILED(locator->ConnectServer(Bstr(L"ROOT\\WMI"),nullptr,nullptr,nullptr,WBEM_FLAG_CONNECT_USE_MAX_WAIT,nullptr,nullptr,wmi.put())))return result;
        if(FAILED(CoSetProxyBlanket(wmi.p,RPC_C_AUTHN_WINNT,RPC_C_AUTHZ_NONE,nullptr,RPC_C_AUTHN_LEVEL_CALL,RPC_C_IMP_LEVEL_IMPERSONATE,nullptr,EOAC_NONE)))return result;
        Com<IEnumWbemClassObject> objects;
        if(FAILED(wmi->ExecQuery(Bstr(L"WQL"),Bstr(L"SELECT * FROM WmiMonitorBrightness"),WBEM_FLAG_FORWARD_ONLY|WBEM_FLAG_RETURN_IMMEDIATELY,nullptr,objects.put())))return result;
        for(int n=0;n<32;++n){Com<IWbemClassObject> object;ULONG count=0;if(objects->Next(1500,1,object.put(),&count)!=S_OK||!count)break;
            auto instance=property(object.p,L"InstanceName");int value=number(object.p,L"CurrentBrightness");
            if(!instance.empty()&&value>=0&&value<=100&&number(object.p,L"Active")!=0)result[lower(instance)]={instance,value};
        }
        // Query method object paths rather than constructing WMI-escaped strings.
        if(FAILED(wmi->ExecQuery(Bstr(L"WQL"),Bstr(L"SELECT * FROM WmiMonitorBrightnessMethods"),WBEM_FLAG_FORWARD_ONLY|WBEM_FLAG_RETURN_IMMEDIATELY,nullptr,objects.put())))return {};
        std::map<std::wstring,std::pair<std::wstring,int>> methods;
        for(int n=0;n<32;++n){Com<IWbemClassObject> object;ULONG count=0;if(objects->Next(1500,1,object.put(),&count)!=S_OK||!count)break;
            auto found=result.find(lower(property(object.p,L"InstanceName")));
            auto path=property(object.p,L"__PATH");
            if(found!=result.end()&&!path.empty()&&number(object.p,L"Active")!=0)
                methods[found->first]={std::move(path),found->second.second};
        }return methods;
    }
    void discover() {
        clear();auto integrated=built_in();
        std::map<std::wstring,std::pair<std::wstring,std::wstring>> names;
        std::map<std::wstring,bool> internal;
        // Windows can change projection mode between sizing and reading the paths.
        for(int attempt=0;attempt<3;++attempt){
            UINT32 pathCount=0,modeCount=0;
            if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&pathCount,&modeCount)!=ERROR_SUCCESS||!pathCount||pathCount>=128||modeCount>=256)break;
            std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
            auto status=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&pathCount,paths.data(),&modeCount,modes.data(),nullptr);
            if(status==ERROR_INSUFFICIENT_BUFFER)continue;
            if(status==ERROR_SUCCESS){
                for(UINT32 i=0;i<pathCount;++i){auto& p=paths[i];DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};source.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(source),p.sourceInfo.adapterId,p.sourceInfo.id};
                    DISPLAYCONFIG_TARGET_DEVICE_NAME target{};target.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof(target),p.targetInfo.adapterId,p.targetInfo.id};
                    if(DisplayConfigGetDeviceInfo(&source.header)==ERROR_SUCCESS&&DisplayConfigGetDeviceInfo(&target.header)==ERROR_SUCCESS)
                        {names[source.viewGdiDeviceName]={target.monitorFriendlyDeviceName,target.monitorDevicePath};
                        auto technology=p.targetInfo.outputTechnology;internal[source.viewGdiDeviceName]=technology==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL||technology==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED||technology==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;}
                }
            }
            break;
        }
        std::vector<HMONITOR> monitors;
        EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM data)->BOOL{auto& list=*reinterpret_cast<std::vector<HMONITOR>*>(data);if(list.size()<32)list.push_back(monitor);return TRUE;},reinterpret_cast<LPARAM>(&monitors));
        for(auto monitor:monitors){
            MONITORINFOEXW info{};info.cbSize=sizeof(info);if(!GetMonitorInfoW(monitor,&info))continue;
            DISPLAY_DEVICEW dd{};dd.cb=sizeof(dd);EnumDisplayDevicesW(info.szDevice,0,&dd,0);
            std::wstring interfaceKey;
            for(DWORD index=0;index<16;++index){
                DISPLAY_DEVICEW device{};device.cb=sizeof(device);
                if(!EnumDisplayDevicesW(info.szDevice,index,&device,EDD_GET_DEVICE_INTERFACE_NAME))break;
                if((device.StateFlags&DISPLAY_DEVICE_ACTIVE)&&*device.DeviceID){
                    interfaceKey=display_instance_key(device.DeviceID);
                    break;
                }
            }
            DWORD count=0;std::vector<PHYSICAL_MONITOR> physical;
            if(GetNumberOfPhysicalMonitorsFromHMONITOR(monitor,&count)&&count>0&&count<=16){physical.resize(count);if(!GetPhysicalMonitorsFromHMONITOR(monitor,count,physical.data()))physical.clear();}
            size_t total=std::max<size_t>(1,physical.size());
            for(size_t i=0;i<total;++i){Endpoint e;auto name=names.find(info.szDevice);
                e.device.id=name!=names.end()&&!name->second.second.empty()?name->second.second:dd.DeviceID;
                if(e.device.id.empty())e.device.id=info.szDevice;
                if(total>1)e.device.id+=L"/"+std::to_wstring(i);
                e.device.name=name!=names.end()?name->second.first:L"";
                e.physical=physical.empty()?nullptr:physical[i].hPhysicalMonitor;
                if(e.device.name.empty())e.device.name=physical.empty()?dd.DeviceString:physical[i].szPhysicalMonitorDescription;
                if(e.device.name.empty())e.device.name=L"Display "+std::to_wstring(endpoints.size()+1);
                if(total>1)e.device.name+=L" "+std::to_wstring(i+1);
                e.device.bounds=info.rcMonitor;e.device.primary=(info.dwFlags&MONITORINFOF_PRIMARY)!=0;
                bool builtIn=internal[info.szDevice];
                e.device.connection=builtIn?L"Built-in display":e.device.primary?L"Primary display":L"External display";
                e.device.brightnessStatus=builtIn?L"Windows brightness control unavailable":L"Unavailable · check DDC/CI in the monitor menu";
                e.device.volumeStatus=builtIn?L"Use the Windows speaker output":L"Monitor speaker control unavailable";
                auto pathKey=display_instance_key(name!=names.end()?name->second.second:L"");
                // The legacy DeviceID often identifies only a model. The GDI
                // interface path can still identify the instance if CCD cannot.
                if(i==0)for(const auto& [instance,method]:integrated){
                    if(!display_instance_matches(instance,pathKey,interfaceKey))continue;
                    e.wmiPath=method.first;e.device.brightness=method.second;e.device.connection=L"Built-in display";e.device.brightnessStatus=L"Built-in brightness";break;
                }
                if(e.physical){DWORD value=0;
                    if(e.wmiPath.empty()){
                        if(GetMonitorBrightness(e.physical,&e.low,&value,&e.high)&&e.high>e.low)e.device.brightness=display_percent(value,e.low,e.high);
                        else if(GetVCPFeatureAndVCPFeatureReply(e.physical,0x10,nullptr,&value,&e.high)&&e.high>0){e.low=0;e.vcpBrightness=true;e.device.brightness=display_percent(value,0,e.high);}
                        if(e.device.brightness>=0)e.device.brightnessStatus=L"Hardware brightness · DDC/CI";
                    }
                    if(!builtIn&&e.wmiPath.empty()&&GetVCPFeatureAndVCPFeatureReply(e.physical,0x62,nullptr,&value,&e.volumeHigh)&&e.volumeHigh>0&&value<=e.volumeHigh){e.device.volume=display_percent(value,0,e.volumeHigh);e.device.volumeStatus=L"Monitor speakers · DDC/CI";}
                }endpoints.push_back(std::move(e));
            }
        }
        Com<IMMDeviceEnumerator> enumerator;Com<IMMDeviceCollection> collection;
        if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(enumerator.put())))||FAILED(enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,collection.put())))return;
        UINT count=0;collection->GetCount(&count);
        for(UINT i=0;i<std::min<UINT>(count,32);++i){Com<IMMDevice> device;Endpoint e;if(FAILED(collection->Item(i,device.put())))continue;
            LPWSTR id=nullptr;if(FAILED(device->GetId(&id)))continue;e.device.id=L"audio:"+std::wstring(id);CoTaskMemFree(id);
            if(FAILED(device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_INPROC_SERVER,nullptr,reinterpret_cast<void**>(e.audio.put()))))continue;
            Com<IPropertyStore> properties;PROPVARIANT value;PropVariantInit(&value);
            if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,properties.put()))&&SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName,&value))&&value.vt==VT_LPWSTR)e.device.name=value.pwszVal;
            PropVariantClear(&value);if(e.device.name.empty())e.device.name=L"Audio output";
            UINT form=UnknownFormFactor;
            constexpr PROPERTYKEY formFactorKey={{0x1da5d803,0xd492,0x4edd,{0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},0};
            if(properties&&SUCCEEDED(properties->GetValue(formFactorKey,&value))&&value.vt==VT_UI4)form=value.ulVal;
            PropVariantClear(&value);e.device.displayAudioOutput=form==DigitalAudioDisplayDevice;
            // Only an onboard speaker endpoint qualifies for automatic laptop pairing.
            if(form==Speakers){Com<IDeviceTopology> topology;Com<IConnector> connector;
                if(SUCCEEDED(device->Activate(__uuidof(IDeviceTopology),CLSCTX_INPROC_SERVER,nullptr,reinterpret_cast<void**>(topology.put())))&&SUCCEEDED(topology->GetConnector(0,connector.put()))){
                    LPWSTR adapterId=nullptr;
                    if(SUCCEEDED(connector->GetDeviceIdConnectedTo(&adapterId))&&adapterId){
                        auto adapter=lower(adapterId);CoTaskMemFree(adapterId);
                        e.device.builtinSpeakers=adapter.find(L"hdaudio#")!=std::wstring::npos||adapter.find(L"intelaudio#")!=std::wstring::npos;
                    }
                }
            }
            float level=0;if(FAILED(e.audio->GetMasterVolumeLevelScalar(&level)))continue;
            e.device.audio=true;e.device.volume=int(std::round(level*100));e.device.connection=L"Windows audio output";e.device.volumeStatus=L"Windows output volume";e.device.brightnessStatus=L"Select a display to adjust brightness";
            endpoints.push_back(std::move(e));
        }
    }
    bool set(Endpoint& e,bool volume,int percent) {
        if(volume&&e.audio){if(FAILED(e.audio->SetMasterVolumeLevelScalar(percent/100.f,nullptr)))return false;float actual=0;if(FAILED(e.audio->GetMasterVolumeLevelScalar(&actual)))return false;e.device.volume=int(std::round(actual*100));return true;}
        if(!volume&&!e.wmiPath.empty()&&wmi){
            Com<IWbemClassObject> cls,method,args,result;
            if(FAILED(wmi->GetObject(Bstr(L"WmiMonitorBrightnessMethods"),0,nullptr,cls.put(),nullptr))||FAILED(cls->GetMethod(L"WmiSetBrightness",0,method.put(),nullptr))||FAILED(method->SpawnInstance(0,args.put())))return false;
            VARIANT v;VariantInit(&v);v.vt=VT_UI1;v.bVal=BYTE(percent);if(FAILED(args->Put(L"Brightness",0,&v,0)))return false;
            v.vt=VT_I4;v.lVal=0;if(FAILED(args->Put(L"Timeout",0,&v,0)))return false;
            if(FAILED(wmi->ExecMethod(Bstr(e.wmiPath.c_str()),Bstr(L"WmiSetBrightness"),0,nullptr,args.p,result.put(),nullptr)))return false;
            // Some providers expose no ReturnValue despite the documented signature.
            // ExecMethod must succeed; any explicit error still fails, and readback
            // below is required before reporting a confirmed value.
            if(result){VARIANT returned;VariantInit(&returned);
                HRESULT status=result->Get(L"ReturnValue",0,&returned,nullptr,nullptr);
                bool absent=status==static_cast<HRESULT>(WBEM_E_NOT_FOUND)||(SUCCEEDED(status)&&(returned.vt==VT_EMPTY||returned.vt==VT_NULL));
                VariantClear(&returned);if(!absent&&(FAILED(status)||number(result.p,L"ReturnValue")!=0))return false;
            }
            auto current=built_in();bool found=false;for(const auto& item:current)if(item.second.first==e.wmiPath){e.device.brightness=item.second.second;found=true;break;}return found;
        }
        if(!e.physical)return false;
        bool ok=volume?SetVCPFeature(e.physical,0x62,display_raw(percent,0,e.volumeHigh)):
            e.vcpBrightness?SetVCPFeature(e.physical,0x10,display_raw(percent,e.low,e.high)):SetMonitorBrightness(e.physical,display_raw(percent,e.low,e.high));
        if(!ok)return false;
        DWORD actual=0,maximum=0,minimum=0;
        if(volume||e.vcpBrightness){if(!GetVCPFeatureAndVCPFeatureReply(e.physical,volume?0x62:0x10,nullptr,&actual,&maximum)||maximum==0)return false;}
        else if(!GetMonitorBrightness(e.physical,&minimum,&actual,&maximum)||maximum<=minimum)return false;
        (volume?e.device.volume:e.device.brightness)=display_percent(actual,minimum,maximum);return true;
    }
};
}
struct DisplayControl::State {
    mutable std::mutex mutex;std::condition_variable wake;
    bool started=false,stop=false,refresh=false;
    HWND window=nullptr;UINT message=0;
    DisplaySnapshot snapshot;
    std::vector<DisplayWrite> pending;
};
DisplayControl::DisplayControl():state(std::make_shared<State>()){}
DisplayControl::~DisplayControl(){std::lock_guard lock(state->mutex);state->stop=true;state->window=nullptr;state->pending.clear();state->wake.notify_one();}
DisplaySnapshot DisplayControl::snapshot() const {std::lock_guard lock(state->mutex);return state->snapshot;}
void DisplayControl::invalidate(){std::lock_guard lock(state->mutex);++state->snapshot.generation;state->refresh=false;state->pending.clear();state->snapshot.devices.clear();state->snapshot.feedback.clear();state->snapshot.busy=false;}
void DisplayControl::refresh(HWND window,UINT message) {
    std::lock_guard lock(state->mutex);state->window=window;state->message=message;
    ++state->snapshot.generation;state->snapshot.busy=true;state->snapshot.devices.clear();state->snapshot.feedback.clear();state->pending.clear();state->refresh=true;
    if(!state->started){state->started=true;std::thread([s=state]{
        HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        {
            Backend backend;
            for(;;){uint64_t generation;bool refresh;std::vector<DisplayWrite> jobs;
                {std::unique_lock lock(s->mutex);s->wake.wait(lock,[&]{return s->stop||s->refresh||!s->pending.empty();});if(s->stop)break;
                    generation=s->snapshot.generation;refresh=s->refresh;s->refresh=false;jobs.swap(s->pending);}
                int failed=0;
                if(refresh)backend.discover();
                for(const auto& job:jobs){
                    {std::lock_guard lock(s->mutex);if(s->stop||generation!=s->snapshot.generation)break;}
                    auto found=std::find_if(backend.endpoints.begin(),backend.endpoints.end(),[&](const auto& e){return e.device.id==job.id;});
                    if(found==backend.endpoints.end()||!backend.set(*found,job.volume,job.value)){++failed;if(found!=backend.endpoints.end()){(job.volume?found->device.volume:found->device.brightness)=-1;(job.volume?found->device.volumeStatus:found->device.brightnessStatus)=L"Could not confirm value · Retry detection";}}
                }
                std::lock_guard lock(s->mutex);if(s->stop)break;if(generation!=s->snapshot.generation)continue;
                s->snapshot.devices.clear();for(const auto& e:backend.endpoints)s->snapshot.devices.push_back(e.device);
                overlay_display_writes(s->snapshot.devices,s->pending);
                s->snapshot.busy=!s->pending.empty()||s->refresh;
                if(!jobs.empty())s->snapshot.feedback=failed?std::to_wstring(failed)+L" unconfirmed · Retry detection":L"";
                if(s->window)PostMessageW(s->window,s->message,0,0);
            }
        }
        if(SUCCEEDED(com))CoUninitialize();
    }).detach();}
    state->wake.notify_one();
}
bool DisplayControl::set(uint64_t generation,const std::vector<DisplayWrite>& writes) {
    std::lock_guard lock(state->mutex);
    if(state->stop||state->refresh||generation!=state->snapshot.generation||writes.empty()||writes.size()>64)return false;
    for(const auto& write:writes){auto found=std::find_if(state->snapshot.devices.begin(),state->snapshot.devices.end(),[&](const auto& e){return e.id==write.id;});
        if(found==state->snapshot.devices.end()||(write.volume?found->volume:found->brightness)<0||write.value<0||write.value>100)return false;}
    for(auto write:writes){auto found=std::find_if(state->pending.begin(),state->pending.end(),[&](const auto& other){return write.id==other.id&&write.volume==other.volume;});
        if(found!=state->pending.end())*found=write;else if(state->pending.size()<64)state->pending.push_back(std::move(write));else return false;}
    overlay_display_writes(state->snapshot.devices,writes);
    state->snapshot.busy=true;state->snapshot.feedback.clear();state->wake.notify_one();return true;
}
}
