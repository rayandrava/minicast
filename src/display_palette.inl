// Display Control stays inside the native palette. Search never performs writes.
static constexpr float DISPLAY_SLIDER_WIDTH=434,DISPLAY_SLIDER_HEIGHT=52;
static constexpr int DISPLAY_SLIDER_RADIUS=12;
static constexpr int BRIGHTNESS_TOAST_PADDING=12;
static constexpr int BRIGHTNESS_TOAST_RADIUS=DISPLAY_SLIDER_RADIUS+BRIGHTNESS_TOAST_PADDING;
static constexpr int BRIGHTNESS_TOAST_HEADING_Y=12,BRIGHTNESS_TOAST_HEADING_HEIGHT=30;
static constexpr int BRIGHTNESS_TOAST_HEADING_GAP=14;
static constexpr int BRIGHTNESS_TOAST_SLIDER_Y=BRIGHTNESS_TOAST_HEADING_Y+BRIGHTNESS_TOAST_HEADING_HEIGHT+BRIGHTNESS_TOAST_HEADING_GAP;
static constexpr int BRIGHTNESS_TOAST_WIDTH=int(DISPLAY_SLIDER_WIDTH)+2*BRIGHTNESS_TOAST_PADDING;
static constexpr int BRIGHTNESS_TOAST_HEIGHT=BRIGHTNESS_TOAST_SLIDER_Y+int(DISPLAY_SLIDER_HEIGHT)+BRIGHTNESS_TOAST_PADDING;
static constexpr int BRIGHTNESS_TOAST_SHADOW_MARGIN=16;
static constexpr UINT BRIGHTNESS_TOAST_TIMEOUT=3600;
std::wstring display_name(const DisplayDevice& device) const {
    auto found=displayNames.find(device.id);return found==displayNames.end()?(device.connection==L"Built-in display"?L"Laptop":device.name):found->second;
}
const DisplayDevice* display_by_id(const std::wstring& id) const {
    for(const auto& device:displayState.devices)if(device.id==id)return &device;return nullptr;
}
const DisplayDevice* selected_display() const {
    return selected>=0&&selected<int(rows.size())?display_by_id(rows[selected].value):nullptr;
}
void load_display_settings() {
    if(displayLoaded)return;displayLoaded=true;
    auto bytes=read_bytes(dir/L"displays.txt",256*1024);std::istringstream input(std::string(bytes.begin(),bytes.end()));std::string line;
    while(std::getline(input,line)){std::istringstream row(line);std::string kind,id,name;row>>kind>>std::quoted(id)>>std::quoted(name);
        if(!row||id.empty()||name.empty())continue;
        if(kind=="name"&&displayNames.size()<128)displayNames[widen(id)]=widen(name);
        if(kind=="audio"&&displayAudio.size()<128)displayAudio[widen(id)]=widen(name);
        if(kind=="group"&&displayGroups.size()<32&&displayGroups[widen(id)].size()<32)displayGroups[widen(id)].push_back(widen(name));
        if(kind=="preset"&&displayPresets.size()<32){int volume,value;if(row>>volume>>value&&volume>=0&&volume<=1&&value>=0&&value<=100&&displayPresets[widen(id)].size()<64)displayPresets[widen(id)].push_back({widen(name),volume==1,value});}
    }
}
bool save_display_settings() {
    std::ostringstream output;
    for(const auto& [id,name]:displayNames)output<<"name "<<std::quoted(narrow(id))<<' '<<std::quoted(narrow(name))<<'\n';
    for(const auto& [id,name]:displayAudio)output<<"audio "<<std::quoted(narrow(id))<<' '<<std::quoted(narrow(name))<<'\n';
    for(const auto& [name,ids]:displayGroups)for(const auto& id:ids)output<<"group "<<std::quoted(narrow(name))<<' '<<std::quoted(narrow(id))<<'\n';
    for(const auto& [name,values]:displayPresets)for(const auto& value:values)output<<"preset "<<std::quoted(narrow(name))<<' '<<std::quoted(narrow(value.id))<<' '<<value.volume<<' '<<value.value<<'\n';
    auto data=output.str();if(!write_atomic(dir/L"displays.txt",{data.begin(),data.end()})){notify(L"Could not save display preferences");return false;}return true;
}
void cancel_display_drag(){if(displayDrag>=0){displayMotion[displayDrag]={};displayDrag=-1;ReleaseCapture();invalidate();}}
void refresh_displays(){cancel_display_drag();displays.refresh(hwnd,MSG_DISPLAYS);displayState=displays.snapshot();if(mode==Mode::Displays)rebuild();}
POINT brightness_toast_cursor() const {
    POINT point{-1,-1};
    if(!GetCursorPos(&point)||!ScreenToClient(brightnessToast,&point))return {-1,-1};
    return point;
}
D2D1_POINT_2F brightness_toast_position(POINT point) const {
    UINT dpi=GetDpiForWindow(brightnessToast);
    float scale=dpi?dpi/96.f:1.f;
    return D2D1::Point2F(point.x/scale-BRIGHTNESS_TOAST_SHADOW_MARGIN,point.y/scale-BRIGHTNESS_TOAST_SHADOW_MARGIN);
}
bool brightness_toast_hit(POINT point) const {
    auto pos=brightness_toast_position(point);
    constexpr float radius=BRIGHTNESS_TOAST_RADIUS;
    float dx=pos.x-std::clamp(pos.x,radius,BRIGHTNESS_TOAST_WIDTH-radius);
    float dy=pos.y-std::clamp(pos.y,radius,BRIGHTNESS_TOAST_HEIGHT-radius);
    return dx*dx+dy*dy<=radius*radius;
}
bool brightness_slider_hit(POINT point) const {
    auto pos=brightness_toast_position(point);
    return pos.x>=BRIGHTNESS_TOAST_PADDING&&pos.x<=BRIGHTNESS_TOAST_PADDING+DISPLAY_SLIDER_WIDTH&&
        pos.y>=BRIGHTNESS_TOAST_SLIDER_Y&&pos.y<=BRIGHTNESS_TOAST_SLIDER_Y+DISPLAY_SLIDER_HEIGHT;
}
void restart_brightness_toast_timeout() {
    KillTimer(hwnd,TIMER_BRIGHTNESS_TOAST);
    if(!brightnessToastHovered&&brightnessDragValue<0)SetTimer(hwnd,TIMER_BRIGHTNESS_TOAST,BRIGHTNESS_TOAST_TIMEOUT,nullptr);
}
void set_brightness_toast_hover(bool hovered) {
    if(hovered==brightnessToastHovered)return;
    brightnessToastHovered=hovered;
    if(hovered){
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,brightnessToast,0};
        brightnessToastHovered=TrackMouseEvent(&tracking)!=FALSE;
    }
    restart_brightness_toast_timeout();
}
void close_brightness_toast() {
    KillTimer(hwnd,TIMER_BRIGHTNESS_TOAST);
    if(brightnessToast){KillTimer(brightnessToast,TIMER_BRIGHTNESS_FRAME);ShowWindow(brightnessToast,SW_HIDE);}
    brightnessToastHovered=false;
    brightnessToastDevice.clear();
    brightnessDragValue=-1;
    brightnessIconMotion={};brightnessIconTick={};
    brightnessSurface.reset();
}
void start_brightness_drag(POINT point) {
    if(brightnessValue<0||brightnessToastDevice.empty()||!brightness_slider_hit(point))return;
    sample_brightness_drag(point);
    restart_brightness_toast_timeout();
    SetTimer(brightnessToast,TIMER_BRIGHTNESS_FRAME,16,nullptr);
}
void sample_brightness_drag(POINT point) {
    auto position=brightness_toast_position(point);
    int level=display_slider_value(position.x,BRIGHTNESS_TOAST_PADDING,DISPLAY_SLIDER_WIDTH);
    if(level==brightnessDragValue)return;
    brightnessDragValue=level;
    InvalidateRect(brightnessToast,nullptr,FALSE);
}
void cancel_brightness_drag() {
    if(brightnessDragValue<0)return;
    brightnessDragValue=-1;
    restart_brightness_toast_timeout();
    InvalidateRect(brightnessToast,nullptr,FALSE);
}
void finish_brightness_drag() {
    int value=std::exchange(brightnessDragValue,-1);
    if(value<0)return;
    set_brightness_toast_hover(brightness_toast_hit(brightness_toast_cursor()));
    restart_brightness_toast_timeout();
    displayState=displays.snapshot();
    auto device=display_by_id(brightnessToastDevice);
    if(!device||displayState.generation!=brightnessToastGeneration){
        show_brightness_toast(-1,L"Display changed. Try again.");
        return;
    }
    if(write_brightness(*device,value))brightnessValue=value;
    InvalidateRect(brightnessToast,nullptr,FALSE);
}
void brightness_toast_frame() {
    KillTimer(brightnessToast,TIMER_BRIGHTNESS_FRAME);
    if(brightnessDragValue>=0){
        // The popup stays non-activating. Sample while dragging so release
        // outside it still completes even without foreground mouse capture.
        POINT point{};
        if(GetCursorPos(&point)&&ScreenToClient(brightnessToast,&point))sample_brightness_drag(point);
        int button=GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON;
        if(!(GetAsyncKeyState(button)&0x8000))finish_brightness_drag();
    }
    if(IsWindowVisible(brightnessToast))InvalidateRect(brightnessToast,nullptr,FALSE);
}
void expire_brightness_toast() {
    KillTimer(hwnd,TIMER_BRIGHTNESS_TOAST);
    if(brightnessDragValue>=0||brightnessToastHovered)return;
    if(brightnessToast&&brightness_toast_hit(brightness_toast_cursor())){
        set_brightness_toast_hover(true);
        return;
    }
    close_brightness_toast();
}
void show_brightness_toast(int value,std::wstring detail,std::wstring deviceId={}) {
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(brightnessMonitor,&info))return;
    if(!brightnessToast){
        brightnessToast=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED,
            BRIGHTNESS_TOAST_CLASS,L"Brightness",WS_POPUP,0,0,1,1,hwnd,nullptr,instance,nullptr);
        if(!brightnessToast)return;
    }
    if(brightnessToastDevice!=deviceId||brightnessToastGeneration!=displayState.generation)brightnessDragValue=-1;
    brightnessToastDevice=std::move(deviceId);
    brightnessToastGeneration=displayState.generation;
    brightnessValue=value;
    brightnessDetail=std::move(detail);
    if(value<0){
        KillTimer(brightnessToast,TIMER_BRIGHTNESS_FRAME);
        brightnessIconMotion={};brightnessIconTick={};
    }
    const auto& work=info.rcWork;
    if(MonitorFromWindow(brightnessToast,MONITOR_DEFAULTTONULL)!=brightnessMonitor)
        SetWindowPos(brightnessToast,nullptr,work.left,work.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    UINT toastDpi=GetDpiForWindow(brightnessToast);
    int width=MulDiv(BRIGHTNESS_TOAST_WIDTH+2*BRIGHTNESS_TOAST_SHADOW_MARGIN,toastDpi,96);
    int height=MulDiv(BRIGHTNESS_TOAST_HEIGHT+2*BRIGHTNESS_TOAST_SHADOW_MARGIN,toastDpi,96);
    SetWindowPos(brightnessToast,HWND_TOPMOST,work.left+(work.right-work.left-width)/2,
        work.bottom-height-MulDiv(54-BRIGHTNESS_TOAST_SHADOW_MARGIN,toastDpi,96),width,height,SWP_NOACTIVATE|SWP_NOREDRAW);
    if(!paint_brightness_toast()){close_brightness_toast();return;}
    ShowWindow(brightnessToast,SW_SHOWNOACTIVATE);
    set_brightness_toast_hover(brightness_toast_hit(brightness_toast_cursor()));
    restart_brightness_toast_timeout();
}
void draw_brightness_toast(PalettePaint paint) {
    constexpr float left=BRIGHTNESS_TOAST_PADDING,headingY=BRIGHTNESS_TOAST_HEADING_Y,sliderY=BRIGHTNESS_TOAST_SLIDER_Y;
    paint_palette_background(paint,false,BRIGHTNESS_TOAST_WIDTH,BRIGHTNESS_TOAST_HEIGHT,BRIGHTNESS_TOAST_RADIUS);
    if(brightnessValue>=0){
        text(paint,brightnessDetail,left+12,headingY,DISPLAY_SLIDER_WIDTH-24,BRIGHTNESS_TOAST_HEADING_HEIGHT,heading.p,ink());
        int value=brightnessDragValue>=0?brightnessDragValue:brightnessValue;
        float iconLevel=brightnessIconMotion.initialized?brightnessIconMotion.level.value:float(value);
        draw_display_slider(paint,left,sliderY,L"Brightness",value,DisplayMotion{},iconLevel);
    }else{
        text(paint,L"Brightness",left+12,headingY,DISPLAY_SLIDER_WIDTH-24,BRIGHTNESS_TOAST_HEADING_HEIGHT,heading.p,ink());
        text(paint,brightnessDetail,left+12,sliderY+8,DISPLAY_SLIDER_WIDTH-24,24,small.p,muted());
    }
}
void draw_brightness_toast_layer(PalettePaint paint,float scale) {
    constexpr float margin=BRIGHTNESS_TOAST_SHADOW_MARGIN;
    paint.target->Clear(color(0,0,0,0));
    paint.target->SetTransform(D2D1::Matrix3x2F::Translation(margin,margin)*D2D1::Matrix3x2F::Scale(scale,scale));
    // Keep the entire silhouette in one alpha surface so the desktop backdrop
    // cannot show through as a second set of corners behind the card.
    for(int spread=11;spread>=1;--spread){
        float opacity=light?.015f:.022f;
        rect(paint,-float(spread),4.f-spread,BRIGHTNESS_TOAST_WIDTH+2.f*spread,
            BRIGHTNESS_TOAST_HEIGHT+2.f*spread,color(0,0,0,opacity),BRIGHTNESS_TOAST_RADIUS+float(spread));
    }
    draw_brightness_toast(paint);
}
bool paint_brightness_toast() {
    if(!init_drawing_resources())return false;
    RECT client{};
    if(!GetClientRect(brightnessToast,&client))return false;
    auto* render=brightnessSurface.prepare(factory.p,client.right,client.bottom);
    if(!render)return false;
    Com<ID2D1SolidColorBrush> pen;
    if(FAILED(render->CreateSolidColorBrush(ink(),pen.put())))return false;
    if(brightnessValue>=0){
        auto now=std::chrono::steady_clock::now();
        float seconds=brightnessIconTick.time_since_epoch().count()?std::chrono::duration<float>(now-brightnessIconTick).count():.016f;
        brightnessIconTick=now;
        float value=float(brightnessDragValue>=0?brightnessDragValue:brightnessValue);
        brightnessIconMotion.update(value,seconds,!animateDisplayIcons||brightnessDragValue>=0);
        if(brightnessDragValue>=0||brightnessIconMotion.moving(value))SetTimer(brightnessToast,TIMER_BRIGHTNESS_FRAME,16,nullptr);
    }
    float factor=GetDpiForWindow(brightnessToast)/96.f;
    render->BeginDraw();
    draw_brightness_toast_layer({render,pen.p},factor);
    if(SUCCEEDED(render->EndDraw())&&brightnessSurface.present(brightnessToast))return true;
    brightnessSurface.reset();
    return false;
}
void invalidate_displays(bool settle) {
    cancel_display_drag();
    displayFocus=-1;
    popup=0;
    brightnessDelta=0;
    brightnessTarget.clear();
    close_brightness_toast();
    displays.invalidate();
    displayState=displays.snapshot();
    KillTimer(hwnd,TIMER_DISPLAY_SETTLE);
    displaySettling=settle;
    if(settle)SetTimer(hwnd,TIMER_DISPLAY_SETTLE,350,nullptr);
    if(mode==Mode::Displays)rebuild();
}
void settle_displays() {
    KillTimer(hwnd,TIMER_DISPLAY_SETTLE);
    displaySettling=false;
    if(brightnessDelta||(mode==Mode::Displays&&IsWindowVisible(hwnd)))refresh_displays();
}
const DisplayDevice* brightness_device() const {
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(brightnessMonitor,&info))return nullptr;
    return display_brightness_at(displayState.devices,info.rcMonitor);
}
void apply_brightness_delta() {
    auto device=brightness_device();
    int delta=brightnessDelta;
    brightnessDelta=0;
    if(!device){show_brightness_toast(-1,L"Unavailable on this display");return;}
    write_brightness(*device,std::clamp(device->brightness+delta,0,100));
}
bool write_brightness(const DisplayDevice& device,int value) {
    if(value==device.brightness&&brightnessTarget!=device.id){
        show_brightness_toast(value,display_name(device),device.id);
        return true;
    }
    if(value!=device.brightness&&!displays.set(displayState.generation,{{device.id,false,value}})){
        show_brightness_toast(-1,L"Display changed. Try again.");
        return false;
    }
    if(!brightnessIconMotion.initialized)brightnessIconMotion.reset(float(device.brightness));
    brightnessTarget=device.id;
    brightnessGeneration=displayState.generation;
    displayState=displays.snapshot();
    if(mode==Mode::Displays)invalidate();
    return true;
}
void adjust_brightness(int delta) {
    cancel_brightness_drag();
    load_display_settings();
    POINT cursor{};
    auto monitor=GetCursorPos(&cursor)?MonitorFromPoint(cursor,MONITOR_DEFAULTTONULL):nullptr;
    if(!monitor)monitor=MonitorFromWindow(GetForegroundWindow(),MONITOR_DEFAULTTOPRIMARY);
    if(monitor!=brightnessMonitor){brightnessDelta=0;brightnessTarget.clear();close_brightness_toast();}
    brightnessMonitor=monitor;
    brightnessDelta=std::clamp(brightnessDelta+delta,-100,100);
    if(displaySettling)return;
    displayState=displays.snapshot();
    if(brightness_device()){cancel_display_drag();apply_brightness_delta();}
    else if(!displayState.busy){
        refresh_displays();
        show_brightness_toast(-1,L"Checking this display…");
    }
}
void accept_displays(){
    auto next=displays.snapshot();if(next.generation!=displayState.generation){cancel_display_drag();popup=0;}
    displayState=std::move(next);if(mode==Mode::Displays){rebuild();if(!displayState.feedback.empty())notify(displayState.feedback);}
    if(displayState.busy)return;
    if(brightnessDelta)apply_brightness_delta();
    if(displayState.busy||brightnessTarget.empty())return;
    if(displayState.generation==brightnessGeneration){
        auto device=display_by_id(brightnessTarget);
        if(device&&device->brightness>=0)show_brightness_toast(device->brightness,display_name(*device),device->id);
        else show_brightness_toast(-1,L"Could not confirm brightness");
    }
    brightnessTarget.clear();
}
std::map<std::wstring,std::wstring> display_pairs() const {return display_audio_pairs(displayState.devices,displayAudio);}
const DisplayDevice* display_volume_device(const DisplayDevice& device) const {
    auto pairs=display_pairs();auto found=pairs.find(device.id);
    return found==pairs.end()?&device:display_by_id(found->second);
}
std::vector<std::wstring> display_matches(std::wstring target) const {
    target=lower(trim(target));std::vector<std::wstring> ids;
    auto group=displayGroups.find(target);if(group!=displayGroups.end()){for(const auto& id:group->second)if(display_by_id(id))ids.push_back(id);return ids;}
    LONG edge=0;bool haveEdge=false;
    if(target==L"left"||target==L"right")for(const auto& d:displayState.devices)if(!d.audio){LONG value=target==L"left"?d.bounds.left:d.bounds.right;if(!haveEdge||(target==L"left"?value<edge:value>edge))edge=value;haveEdge=true;}
    RECT active{};if(previous&&IsWindow(previous)){MONITORINFO info{sizeof(info)};if(GetMonitorInfoW(MonitorFromWindow(previous,MONITOR_DEFAULTTONEAREST),&info))active=info.rcMonitor;}
    for(const auto& d:displayState.devices){bool match=false;
        if(target.empty())match=true;
        else if(target==L"all")match=!d.audio;
        else if(target==L"outputs")match=d.audio;
        else if(target==L"external")match=!d.audio&&d.connection!=L"Built-in display";
        else if(target==L"primary")match=!d.audio&&d.primary;
        else if(target==L"left"||target==L"right")match=!d.audio&&(target==L"left"?d.bounds.left:d.bounds.right)==edge;
        else if(target==L"current")match=!d.audio&&EqualRect(&d.bounds,&active);
        else match=contains_folded(display_name(d),target)||contains_folded(d.name,target);
        if(match)ids.push_back(d.id);
    }return ids;
}
bool display_special_query(const std::wstring& q) const {
    auto value=lower(q);return value.starts_with(L"rename ")||value.starts_with(L"save ")||value.starts_with(L"desk ")||value.starts_with(L"group ");
}
void build_display_rows(const std::wstring& q) {
    auto parsed=parse_display_query(q);auto normalized=lower(q);
    auto filter=parsed?parsed->target:display_special_query(q)?L"":q;
    if(!parsed&&(normalized.starts_with(L"brightness")||normalized.starts_with(L"volume")||normalized.starts_with(L"dim ")))filter=L"";
    auto ids=display_matches(filter);auto pairs=display_pairs();std::vector<std::wstring> visible;int i=0;
    for(auto id:ids){
        // Searching an attached audio output finds its combined device card.
        for(const auto& pair:pairs)if(pair.second==id){id=pair.first;break;}
        if(std::find(visible.begin(),visible.end(),id)!=visible.end())continue;
        if(auto d=display_by_id(id)){auto volume=display_volume_device(*d);
            if(d->audio&&(!volume||volume->volume<0))continue;
            visible.push_back(id);rows.push_back({display_name(*d),d->connection,d->audio?L"volume-2":L"monitor",Action::DisplayDevice,i++,d->id});
        }
    }
}
std::vector<DisplayWrite> display_preview() const {
    std::vector<DisplayWrite> writes;auto parsed=parse_display_query(query);
    if(parsed){auto ids=display_matches(parsed->target);auto t=lower(parsed->target);
        bool group=t==L"all"||t==L"external"||t==L"outputs"||displayGroups.contains(t);
        if(!group){auto selected=selected_display();ids=selected?std::vector<std::wstring>{selected->id}:std::vector<std::wstring>{};}
        for(const auto& id:ids)if(auto source=display_by_id(id)){auto d=parsed->volume?display_volume_device(*source):source;if(!d)continue;
            int current=parsed->volume?d->volume:d->brightness;
            if(current>=0&&!std::any_of(writes.begin(),writes.end(),[&](const auto& w){return w.id==d->id&&w.volume==parsed->volume;}))
                writes.push_back({d->id,parsed->volume,parsed->relative?std::clamp(current+parsed->value,0,100):parsed->value});}
    }else if(lower(query).starts_with(L"desk ")){auto found=displayPresets.find(lower(trim(query.substr(5))));if(found!=displayPresets.end())for(const auto& w:found->second)if(auto d=display_by_id(w.id))if((w.volume?d->volume:d->brightness)>=0)writes.push_back(w);}
    return writes;
}
void apply_display_writes(const std::vector<DisplayWrite>& writes,bool remember=true) {
    if(writes.empty()){notify(L"No supported controls match this command");return;}
    if(displays.set(displayState.generation,writes)){
        if(remember){displayUndo.clear();for(const auto& w:writes)if(auto d=display_by_id(w.id))displayUndo.push_back({w.id,w.volume,w.volume?d->volume:d->brightness});}
        overlay_display_writes(displayState.devices,writes);displayState.busy=true;toast.clear();invalidate();
    }else notify(L"Displays changed · Retry detection");
}
std::wstring display_primary() const {
    auto q=lower(trim(query));if(q.starts_with(L"rename "))return L"Rename";if(q.starts_with(L"save "))return L"Save preset";if(q.starts_with(L"group "))return L"Save group";
    if(parse_display_query(query)||q.starts_with(L"desk "))return L"Apply";return L"";
}
void activate_display() {
    auto q=trim(query),normalized=lower(q);
    if(normalized.starts_with(L"rename ")){auto device=selected_display();auto name=trim(q.substr(7));if(!device||name.empty()||name.size()>48){notify(L"Select a device and use rename followed by up to 48 characters");return;}
        auto old=displayNames;displayNames[device->id]=name;if(!save_display_settings())displayNames=std::move(old);else {SetWindowTextW(edit,L"");update_query();notify(L"Display renamed");}return;}
    if(normalized.starts_with(L"save ")){auto name=lower(trim(q.substr(5)));if(name.empty()||name.size()>48||(displayPresets.size()>=32&&!displayPresets.contains(name))){notify(L"Use a preset name up to 48 characters · maximum 32 presets");return;}
        if(displayState.busy){notify(L"Wait for controls to finish updating");return;}
        std::vector<DisplayWrite> values;auto pairs=display_pairs();
        for(const auto& d:displayState.devices){
            if(d.audio&&std::any_of(pairs.begin(),pairs.end(),[&](const auto& pair){return pair.second==d.id;}))continue;
            if(d.brightness>=0)values.push_back({d.id,false,d.brightness});
            if(auto volume=display_volume_device(d))if(volume->volume>=0)values.push_back({volume->id,true,volume->volume});
        }
        if(values.empty()){notify(L"No supported controls to save");return;}auto old=displayPresets;displayPresets[name]=values;if(!save_display_settings())displayPresets=std::move(old);else notify(L"Saved · use desk "+name);return;}
    if(normalized.starts_with(L"group ")){auto equal=q.find(L'=');if(equal==std::wstring::npos){notify(L"Use group work = Dell, LG");return;}auto name=lower(trim(q.substr(6,equal-6)));std::vector<std::wstring> ids;std::wistringstream parts(q.substr(equal+1));std::wstring part;
        while(std::getline(parts,part,L',')){auto matches=display_matches(part);if(matches.size()!=1){notify(L"Each group member must match one device");return;}if(std::find(ids.begin(),ids.end(),matches[0])==ids.end())ids.push_back(matches[0]);}
        if(name.empty()||name.size()>48||ids.empty()||ids.size()>32||name==L"all"||name==L"external"||name==L"outputs"||name==L"left"||name==L"right"||name==L"primary"||name==L"current"||(displayGroups.size()>=32&&!displayGroups.contains(name))){notify(L"Use a unique group name and 1–32 devices");return;}
        auto old=displayGroups;displayGroups[name]=ids;if(!save_display_settings())displayGroups=std::move(old);else notify(L"Group saved · brightness "+name+L" 60");return;}
    if(parse_display_query(q)||normalized.starts_with(L"desk ")){apply_display_writes(display_preview());return;}
    displayFocus=display_slider_current(0)>=0?0:display_slider_current(1)>=0?1:-1;invalidate();
}
const DisplayDevice* display_slider_device(int slot) const {
    auto device=selected_display();if(!device)return nullptr;
    return slot==0?device:slot==1?display_volume_device(*device):nullptr;
}
int display_slider_current(int slot) const {auto d=display_slider_device(slot);return !d?-1:slot==0?d->brightness:d->volume;}

std::pair<float,float> display_slider_range(int) const {return {282.f,DISPLAY_SLIDER_WIDTH};}
float display_slider_y(int slot) const {
    return 153.f+(slot==1&&display_slider_current(0)>=0?68.f:0.f);
}
void paint_display_slider(int slot,float y,const std::wstring& label) {
    int value=display_slider_current(slot);if(value<0)return;
    auto now=std::chrono::steady_clock::now();
    float elapsed=displayFadeTime[slot].time_since_epoch().count()?std::chrono::duration<float,std::milli>(now-displayFadeTime[slot]).count():16.f;
    displayFadeTime[slot]=now;
    auto& motion=displayMotion[slot];auto device=display_slider_device(slot);
    auto& icon=displayIconMotion[slot];
    if(!device||displayMotionId[slot]!=device->id){motion={};icon={};if(device)displayMotionId[slot]=device->id;}
    if(motion.valid){
        motion.step(elapsed/1000.f);
        if(displayDrag==slot){value=motion.value();displayDragValue=value;}
        else if(!motion.animating())motion.valid=false;
        if(motion.animating())SetTimer(hwnd,TIMER_DISPLAY_FADE,16,nullptr);
    }
    float iconTarget=motion.valid?motion.visual():float(value);
    float iconLevel=icon.update(iconTarget,elapsed/1000.f,!animateDisplayIcons||motion.valid);
    if(icon.moving(iconTarget))SetTimer(hwnd,TIMER_DISPLAY_FADE,16,nullptr);
    draw_display_slider({target.p,brush.p},display_slider_range(slot).first,y,label,value,motion,iconLevel,slot,elapsed);
}
void draw_slider_icon(PalettePaint paint,float cx,float cy,float size,float level,bool volume,D2D1_COLOR_F tint) {
    if(!displayIconStroke){
        auto rounded=D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND,D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,D2D1_LINE_JOIN_ROUND);
        factory->CreateStrokeStyle(rounded,nullptr,0,displayIconStroke.put());
    }
    level=std::clamp(level/100.f,0.f,1.f);
    paint.brush->SetColor(tint);
    auto point=[&](float x,float y){return D2D1::Point2F(cx+x*size,cy+y*size);};
    constexpr float stroke=1.15f;
    auto line=[&](D2D1_POINT_2F a,D2D1_POINT_2F b){
        paint.target->DrawLine(a,b,paint.brush,stroke,displayIconStroke.p);
    };
    if(!volume){
        constexpr float pi=3.14159265f;
        float reveal=std::clamp(level*7.f,0.f,1.f);
        reveal=reveal*reveal*(3.f-2.f*reveal);
        float tilt=(1.f-reveal)*pi/2.f;
        float distance=std::lerp(.32f,.383f,level);
        float halfRay=std::lerp(.046f,.072f,level);
        for(int ray=0;ray<8;++ray){
            float angle=ray*pi/4.f;
            float x=std::cos(angle)*distance,y=std::sin(angle)*distance;
            float dx=std::cos(angle+tilt)*halfRay,dy=std::sin(angle+tilt)*halfRay;
            line(point(x-dx,y-dy),point(x+dx,y+dy));
        }
        float disk=std::lerp(.14f,.209f,level)*size;
        tint.a*=reveal;paint.brush->SetColor(tint);
        if(reveal>0)paint.target->DrawEllipse(D2D1::Ellipse(point(0,0),disk,disk),paint.brush,stroke);
        return;
    }
    // Stable speaker silhouette. The sound arcs and mute mark occupy the
    // same space and hand off as the level crosses zero.
    float speakerHeight=std::lerp(.38f,.43f,level);
    D2D1_POINT_2F speaker[]={point(-.46f,-.15f),point(-.31f,-.15f),point(-.06f,-speakerHeight),
        point(-.06f,speakerHeight),point(-.31f,.15f),point(-.46f,.15f)};
    for(size_t i=0;i<std::size(speaker);++i)line(speaker[i],speaker[(i+1)%std::size(speaker)]);
    auto waveTint=tint;
    tint.a*=1.f-std::clamp(level*16.f,0.f,1.f);
    paint.brush->SetColor(tint);
    if(tint.a>0){
        line(point(.12f,-.115f),point(.35f,.115f));
        line(point(.35f,-.115f),point(.12f,.115f));
    }
    for(int wave=0;wave<3;++wave){
        float progress=std::clamp((level-wave*.31f)/.24f,0.f,1.f);
        if(progress<=0)continue;
        auto ink=waveTint;
        ink.a*=progress;
        paint.brush->SetColor(ink);
        float radius=.20f+wave*.138f;
        float sweep=std::lerp(.41f,.80f,progress);
        auto previous=point(std::cos(-sweep)*radius-.056f,std::sin(-sweep)*radius);
        for(int segment=1;segment<=6;++segment){
            float angle=sweep*(segment/3.f-1.f);
            auto next=point(std::cos(angle)*radius-.056f,std::sin(angle)*radius);
            line(previous,next);previous=next;
        }
    }
}
void draw_display_slider(PalettePaint paint,float x,float y,const std::wstring& label,int value,
                         const DisplayMotion& motion,float iconLevel,int slot=-1,float elapsed=0) {
    constexpr float width=DISPLAY_SLIDER_WIDTH,height=DISPLAY_SLIDER_HEIGHT;
    constexpr float iconX=14,iconSpace=19,labelX=iconX+iconSpace+4;
    bool dragging=slot>=0&&displayDrag==slot;
    float shown=motion.valid?motion.visual():float(value);
    float handle=x+width*shown/100.f;
    // A restrained press/edge deformation gives feedback without delaying travel.
    float expansion=motion.press.value;float squeeze=motion.edge.value;
    rect(paint,x,y,width,height,light?color(0,0,0,.045f):color(255,255,255,.045f),DISPLAY_SLIDER_RADIUS);
    paint.target->PushAxisAlignedClip(D2D1::RectF(x,y,handle,y+height),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rect(paint,x,y,width,height,light?color(0,0,0,.085f):color(255,255,255,.105f),DISPLAY_SLIDER_RADIUS);
    paint.target->PopAxisAlignedClip();
    if(dragging){
        for(int percent=0;percent<=100;percent+=5){float tx=std::clamp(x+width*percent/100.f,x+1,x+width-1);bool major=percent%20==0;
            float h=major?12.f:6.f;bool snapped=motion.anchor==percent;
            rect(paint,tx-(major?.75f:.5f),y+(height-h)/2,major?1.5f:1.f,h,
                snapped?ink():light?color(0,0,0,major?.27f:.13f):color(255,255,255,major?.32f:.14f),.5f);
        }
    }
    float handleWidth=4+2*expansion+3*squeeze,handleHeight=24+5*expansion-5*squeeze;
    float visibleHandle=std::clamp(handle,x+handleWidth/2+1,x+width-handleWidth/2-1);
    body->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    auto percentage=std::to_wstring(value)+L"%";
    auto labelInk=ink(),valueInk=ink();
    constexpr float labelWidth=width-labelX-100;
    auto* labelLayout=textLayouts.get(textFactory.p,body.p,label,labelWidth,height);
    DWRITE_TEXT_METRICS labelMetrics{},percentMetrics{};
    DWRITE_OVERHANG_METRICS labelOverhang{};
    float textInkHeight=12,iconY=y+height/2;
    if(labelLayout){
        labelLayout->GetMetrics(&labelMetrics);
        if(SUCCEEDED(labelLayout->GetOverhangMetrics(&labelOverhang))){
            float inkHeight=height+labelOverhang.top+labelOverhang.bottom;
            if(inkHeight>0&&inkHeight<=iconSpace){
                textInkHeight=inkHeight;
                iconY=y-labelOverhang.top+inkHeight/2;
            }
        }
    }
    float iconSize=std::clamp(textInkHeight*1.35f,16.f,19.f);
    if(auto layout=textLayouts.get(textFactory.p,body.p,percentage,74,height))layout->GetMetrics(&percentMetrics);
    float labelEnd=x+labelX+labelMetrics.widthIncludingTrailingWhitespace;
    float valueStart=x+width-16-percentMetrics.widthIncludingTrailingWhitespace;
    if(slot>=0){
        float desired[]={dragging?display_text_opacity(handle,x+iconX,labelEnd):1.f,
            dragging?display_text_opacity(handle,valueStart,x+width-16):1.f};
        for(int part=0;part<2;++part){
            float& alpha=displayTextAlpha[slot][part];
            alpha+=(desired[part]-alpha)*(1.f-std::exp(-std::min(elapsed,32.f)/45.f));
            if(std::abs(alpha-desired[part])<.005f)alpha=desired[part];
            else SetTimer(hwnd,TIMER_DISPLAY_FADE,16,nullptr);
        }
        labelInk.a=displayTextAlpha[slot][0];valueInk.a=displayTextAlpha[slot][1];
    }
    float handleLeft=visibleHandle-handleWidth/2,handleTop=y+(height-handleHeight)/2;
    auto overlap=[&](float first,float last){
        float distance=std::max({first-visibleHandle,visibleHandle-last,0.f});
        return 1.f-std::clamp((distance-handleWidth/2)/2.f,0.f,1.f);
    };
    float iconClearance=(iconSize+2.f)*overlap(x+iconX,x+iconX+iconSpace);
    float textClearance=(textInkHeight+4.f)*std::max(overlap(x+labelX,labelEnd)*labelInk.a,
        overlap(valueStart,x+width-16)*valueInk.a);
    float cutout=std::min(std::max(iconClearance,textClearance),handleHeight-4.f);
    if(cutout<.5f)rect(paint,handleLeft,handleTop,handleWidth,handleHeight,ink(),handleWidth/2);
    else{
        float cap=(handleHeight-cutout)/2;
        float radius=std::min(handleWidth,cap)/2;
        rect(paint,handleLeft,handleTop,handleWidth,cap,ink(),radius);
        rect(paint,handleLeft,handleTop+cap+cutout,handleWidth,cap,ink(),radius);
    }
    draw_slider_icon(paint,x+iconX+iconSpace/2,iconY,iconSize,iconLevel,slot==1,ink());
    text(paint,label,x+labelX,y,labelWidth,height,body.p,labelInk);
    aligned(paint,percentage,x+width-90,y,74,height,body.p,valueInk,DWRITE_TEXT_ALIGNMENT_TRAILING);
    body->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}
void paint_displays() {
    paint_list();rect(250,66,1,368,rule());auto device=selected_display();
    if(!device){aligned(displayState.busy||displaySettling?L"Reading your displays…":L"No matching devices",278,165,440,60,body.p,muted(),DWRITE_TEXT_ALIGNMENT_CENTER);return;}
    text(display_name(*device),282,82,434,30,heading.p,ink());
    text(device->connection,283,117,430,21,small.p,muted());
    if(display_slider_current(0)>=0)paint_display_slider(0,display_slider_y(0),L"Brightness");
    else if(!device->audio)text(device->brightnessStatus,284,display_slider_current(1)>=0?216:153,430,24,small.p,muted());
    if(display_slider_current(1)>=0)paint_display_slider(1,display_slider_y(1),L"Volume");
    if(parse_display_query(query)||lower(query).starts_with(L"desk ")){
        auto preview=display_preview();std::wstring summary=preview.empty()?L"No supported controls match":std::to_wstring(preview.size())+L" control(s)";
        auto volume=display_volume_device(*device);
        for(const auto& value:preview)if(value.id==device->id||(volume&&value.id==volume->id))
            summary+=L" · "+std::wstring(value.volume?L"volume ":L"brightness ")+std::to_wstring(value.value)+L"%";
        text(summary,284,332,428,48,small.p,muted());
    }
}
void drag_display(float x){
    if(displayDrag<0)return;
    auto now=std::chrono::steady_clock::now();
    float dt=std::chrono::duration<float>(now-displayPointerTime).count();displayPointerTime=now;
    auto& motion=displayMotion[displayDrag];
    motion.sample((x+displayDragOffset-displayDragLeft)/displayDragWidth*100.f,dt);
    displayDragValue=motion.value();invalidate();
}
void finish_display_drag(){
    if(displayDrag<0)return;int slot=displayDrag,value=displayMotion[slot].release();auto id=displayDragId;auto generation=displayDragGeneration;displayDrag=-1;ReleaseCapture();
    if(generation!=displayState.generation){notify(L"Display changed · adjustment cancelled");return;}
    apply_display_writes({{id,slot!=0,value}});
}
void click_display(float x,float y){
    for(int slot=0;slot<2;++slot){if(display_slider_current(slot)<0)continue;float top=display_slider_y(slot);
        if(x>=282&&x<=716&&y>=top&&y<=top+52){
            auto [left,span]=display_slider_range(slot);displayFocus=slot;displayDrag=slot;
            displayDragId=display_slider_device(slot)->id;displayDragGeneration=displayState.generation;
            displayDragLeft=left;displayDragWidth=span;
            displayDragOffset=x<left||x>left+span?left+span*display_slider_current(slot)/100.f-x:0;
            auto& motion=displayMotion[slot];motion.begin((x+displayDragOffset-left)/span*100.f);
            displayMotionId[slot]=displayDragId;displayDragValue=motion.value();
            displayPointerTime=std::chrono::steady_clock::now();displayFadeTime[slot]=displayPointerTime;
            SetCapture(hwnd);SetFocus(edit);invalidate();return;
        }
    }
}
bool display_key(WPARAM key,bool ctrl,bool shift){
    if(ctrl&&key=='R'){refresh_displays();return true;}
    if(ctrl&&key=='Z'){display_action(21);return true;}
    if(key==VK_TAB){for(int n=0;n<3;++n){displayFocus+=shift?-1:1;if(displayFocus>1)displayFocus=-1;if(displayFocus< -1)displayFocus=1;if(displayFocus==-1||display_slider_current(displayFocus)>=0)break;}invalidate();return true;}
    if(displayFocus<0)return false;
    if(key==VK_UP||key==VK_DOWN){displayFocus=-1;return false;}
    if(key==VK_LEFT||key==VK_RIGHT||key==VK_HOME||key==VK_END){int value=display_slider_current(displayFocus);if(value<0)return true;
        value=key==VK_HOME?0:key==VK_END?100:std::clamp(value+(key==VK_LEFT?-1:1)*(shift?10:1),0,100);
        apply_display_writes({{display_slider_device(displayFocus)->id,displayFocus!=0,value}});return true;}
    return false;
}
void display_action(int action){
    if(action==20){refresh_displays();return;}
    if(action==21){auto undo=displayUndo;std::vector<DisplayWrite> valid;for(auto w:undo)if(auto d=display_by_id(w.id))if((w.volume?d->volume:d->brightness)>=0)valid.push_back(w);apply_display_writes(valid,false);return;}
    if(action==22||action==23){SetWindowTextW(edit,action==22?L"rename ":L"save ");update_query();SendMessageW(edit,EM_SETSEL,-1,-1);SetFocus(edit);return;}
    auto device=selected_display();if(!device||device->audio){notify(L"Select a display first");return;}
    if(action==24){
        displayPairTarget=device->id;displayPairChoices={L"",L"-"};popupActions={{L"Automatic",L"",300},{L"Separate audio",L"",301}};
        auto pairs=display_pairs();auto current=pairs.find(device->id);
        for(const auto& d:displayState.devices)if(d.audio&&d.volume>=0){
            displayPairChoices.push_back(d.id);
            popupActions.push_back({display_name(d),current!=pairs.end()&&current->second==d.id?L"✓":L"",int(300+displayPairChoices.size()-1)});
        }
        popup=1;popupSelected=0;invalidate();return;
    }
    if(action==25){auto b=device->bounds;auto name=display_name(*device);HWND label=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",name.c_str(),WS_POPUP|WS_BORDER|SS_CENTER|SS_CENTERIMAGE,b.left+(b.right-b.left-300)/2,b.top+50,300,70,hwnd,nullptr,instance,nullptr);
        if(label){SendMessageW(label,WM_SETFONT,reinterpret_cast<WPARAM>(inputFont),TRUE);ShowWindow(label,SW_SHOWNOACTIVATE);SetTimer(label,1,1800,[](HWND window,UINT,UINT_PTR id,DWORD){KillTimer(window,id);DestroyWindow(window);});}}
}

void choose_display_audio(int choice){
    if(choice<0||choice>=int(displayPairChoices.size())||!display_by_id(displayPairTarget))return;
    auto old=displayAudio;auto id=displayPairChoices[choice];
    if(id.empty())displayAudio.erase(displayPairTarget);
    else {
        if(id!=L"-"){if(!display_by_id(id))return;for(auto& pair:displayAudio)if(pair.second==id)pair.second=L"-";}
        displayAudio[displayPairTarget]=id;
    }
    if(!save_display_settings())displayAudio=std::move(old);
    cancel_display_drag();displayFocus=-1;rebuild();
}
