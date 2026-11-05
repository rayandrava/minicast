// Display Control stays inside the native palette. Search never performs writes.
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
void accept_displays(){
    auto next=displays.snapshot();if(next.generation!=displayState.generation){cancel_display_drag();popup=0;}
    displayState=std::move(next);if(mode==Mode::Displays){rebuild();if(!displayState.feedback.empty())notify(displayState.feedback);}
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
            if(d->brightness<0&&(!volume||volume->volume<0))continue;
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

std::pair<float,float> display_slider_range(int) const {return {282.f,434.f};}
float display_slider_y(int slot) const {
    return 153.f+(slot==1&&display_slider_current(0)>=0?68.f:0.f);
}
void paint_display_slider(int slot,float y,const std::wstring& label) {
    constexpr float x=282,width=434,height=52;
    int value=display_slider_current(slot);if(value<0)return;
    auto now=std::chrono::steady_clock::now();
    float elapsed=displayFadeTime[slot].time_since_epoch().count()?std::chrono::duration<float,std::milli>(now-displayFadeTime[slot]).count():16.f;
    displayFadeTime[slot]=now;
    auto& motion=displayMotion[slot];auto device=display_slider_device(slot);
    if(!device||displayMotionId[slot]!=device->id){motion={};if(device)displayMotionId[slot]=device->id;}
    if(motion.valid){
        motion.step(elapsed/1000.f);
        if(displayDrag==slot){value=motion.value();displayDragValue=value;}
        else if(!motion.animating())motion.valid=false;
        if(motion.animating())SetTimer(hwnd,TIMER_DISPLAY_FADE,16,nullptr);
    }
    float shown=motion.valid?motion.visual():float(value);
    auto [left,span]=display_slider_range(slot);float handle=left+span*shown/100.f;
    // A restrained press/edge deformation gives feedback without delaying travel.
    float expansion=motion.press.value;float squeeze=motion.edge.value;
    rect(x,y,width,height,light?color(0,0,0,.045f):color(255,255,255,.045f),12);
    target->PushAxisAlignedClip(D2D1::RectF(x,y,shown==0?x:shown==100?x+width:handle,y+height),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rect(x,y,width,height,light?color(0,0,0,.085f):color(255,255,255,.105f),12);target->PopAxisAlignedClip();
    if(displayDrag==slot){
        for(int percent=0;percent<=100;percent+=5){float tx=std::clamp(left+span*percent/100.f,x+1,x+width-1);bool major=percent%20==0;
            float h=major?12.f:6.f;bool snapped=motion.anchor==percent;
            rect(tx-(major?.75f:.5f),y+(height-h)/2,major?1.5f:1.f,h,
                snapped?ink():light?color(0,0,0,major?.27f:.13f):color(255,255,255,major?.32f:.14f),.5f);
        }
    }
    float handleWidth=4+2*expansion+3*squeeze,handleHeight=24+5*expansion-5*squeeze;
    float visibleHandle=std::clamp(handle,x+handleWidth/2+1,x+width-handleWidth/2-1);
    rect(visibleHandle-handleWidth/2,y+(height-handleHeight)/2,handleWidth,handleHeight,ink(),handleWidth/2);
    body->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    auto percentage=std::to_wstring(value)+L"%";
    auto measure=[&](const std::wstring& content){DWRITE_TEXT_METRICS metrics{};
        if(auto layout=textLayouts.get(textFactory.p,body.p,content,width,height))layout->GetMetrics(&metrics);
        return metrics.widthIncludingTrailingWhitespace;};
    float labelEnd=x+15+measure(label),valueStart=x+width-16-measure(percentage);
    float desired[]={displayDrag==slot?display_text_opacity(handle,x+15,labelEnd):1.f,
        displayDrag==slot?display_text_opacity(handle,valueStart,x+width-16):1.f};
    for(int part=0;part<2;++part){
        float& alpha=displayTextAlpha[slot][part];
        alpha+=(desired[part]-alpha)*(1.f-std::exp(-std::min(elapsed,32.f)/45.f));
        if(std::abs(alpha-desired[part])<.005f)alpha=desired[part];
        else SetTimer(hwnd,TIMER_DISPLAY_FADE,16,nullptr);
    }
    auto labelInk=ink(),valueInk=ink();labelInk.a=displayTextAlpha[slot][0];valueInk.a=displayTextAlpha[slot][1];
    text(label,x+15,y,width-115,height,body.p,labelInk);
    aligned(percentage,x+width-90,y,74,height,body.p,valueInk,DWRITE_TEXT_ALIGNMENT_TRAILING);
    body->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}
void paint_displays() {
    paint_list();rect(250,66,1,368,rule());auto device=selected_display();
    if(!device){aligned(displayState.busy?L"Reading your displays…":L"No matching devices",278,165,440,60,body.p,muted(),DWRITE_TEXT_ALIGNMENT_CENTER);return;}
    text(display_name(*device),282,82,434,30,heading.p,ink());
    text(device->connection,283,117,430,21,small.p,muted());
    if(display_slider_current(0)>=0)paint_display_slider(0,display_slider_y(0),L"Brightness");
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
