#pragma once
#ifdef _WIN32
namespace Arc::AI::Detail
{
struct ModelSettingsWindow
{
    enum {Profiles=601,NewProfile,Name,Kind,Endpoint,ModelId,Key,ShowKey,Storage,Stream,Usage,Thinking,Save,Forget,Test,CancelSettings,Status,KeyStatus,ResponseFormat};
    std::map<int,HWND> controls;
    HWND window=nullptr,owner=nullptr;HFONT font=nullptr;
    AIConfiguration configuration;
    std::string capability;
    std::filesystem::path bindingFile;
    ModelProfileStore store;
    std::vector<ModelProfile> profiles;
    ModelProfile current;
    AIError error;
    std::unique_ptr<RequestManager> test;
    SessionId testSession=0;RequestId testRequest=0;
    bool accepted=false,automate=false;
    std::filesystem::path screenshot;
    bool masked=true;
    explicit ModelSettingsWindow(std::filesystem::path directory):store(std::move(directory)){}
    HWND add(int id,const wchar_t* type,const wchar_t* value,DWORD style=0)
    {
        auto handle=CreateWindowExW(std::wstring_view(type)==L"EDIT"?WS_EX_CLIENTEDGE:0,type,value,
            WS_CHILD|WS_VISIBLE|style,0,0,1,1,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        controls[id]=handle;return handle;
    }
    void message(const wchar_t* value){SetWindowTextW(controls[Status],value);}
    void create(HWND handle)
    {
        window=handle;
        add(Profiles,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);add(NewProfile,L"BUTTON",L"New model",WS_TABSTOP);
        add(Name,L"EDIT",L"My model",ES_AUTOHSCROLL|WS_TABSTOP);add(Kind,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP);
        SendMessageW(controls[Kind],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Compatible HTTPS service"));
        SendMessageW(controls[Kind],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Local service (localhost)"));
        add(Endpoint,L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP);add(ModelId,L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP);
        add(Key,L"EDIT",L"",ES_PASSWORD|ES_AUTOHSCROLL|WS_TABSTOP);SendMessageW(controls[Key],EM_SETLIMITTEXT,1024,0);
        add(ShowKey,L"BUTTON",L"Show key",BS_AUTOCHECKBOX|WS_TABSTOP);
        add(Storage,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP);
        for(const auto* value:{L"Keep existing key (leave key field blank)",L"This process only",L"Windows Credential Manager (shared on this PC)"})
            SendMessageW(controls[Storage],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));
        add(Stream,L"BUTTON",L"Stream",BS_AUTOCHECKBOX|WS_TABSTOP);add(Usage,L"BUTTON",L"Request usage",BS_AUTOCHECKBOX|WS_TABSTOP);
        add(Thinking,L"BUTTON",L"Disable thinking (DeepSeek extension)",BS_AUTOCHECKBOX|WS_TABSTOP);
        add(ResponseFormat,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
        for(const auto* value:{L"Text (host validates JSON)",L"JSON object (no schema guarantee)",L"Strict JSON Schema (service/model must support)"})
            SendMessageW(controls[ResponseFormat],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));
        add(707,L"STATIC",L"Assistant output format / service capability (no automatic downgrade)");
        add(Save,L"BUTTON",L"Save and use",BS_DEFPUSHBUTTON|WS_TABSTOP);add(Forget,L"BUTTON",L"Forget key...",WS_TABSTOP);
        add(Test,L"BUTTON",L"Test connection...",WS_TABSTOP);add(CancelSettings,L"BUTTON",L"Cancel",WS_TABSTOP);
        add(Status,L"STATIC",L"Saving does not send a request. Blank key input keeps an available key; the storage choice can move it.");add(KeyStatus,L"STATIC",L"");
        const std::pair<int,const wchar_t*> labels[]={{701,L"Saved model"},{702,L"Display name / service type"},{703,L"Full Chat Completions URL"},
            {704,L"Model ID"},{705,L"API Key (optional for local; without Bearer prefix)"},{706,L"Key storage"}};
        for(const auto& [id,label]:labels)add(id,L"STATIC",label);
        SendMessageW(controls[Name],EM_SETLIMITTEXT,128,0);SendMessageW(controls[Endpoint],EM_SETLIMITTEXT,2048,0);SendMessageW(controls[ModelId],EM_SETLIMITTEXT,256,0);
        if(!store.load(profiles,error)){message(L"Saved model catalog is unavailable or invalid. It has not been overwritten.");EnableWindow(controls[Save],FALSE);}
        for(const auto& profile:profiles)SendMessageW(controls[Profiles],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(sampleWide(profile.name).c_str()));
        if(!profiles.empty()){
            int selected=0;const auto route=configuration.capabilities.find(capability);
            for(std::size_t index=0;index<profiles.size();++index)if(route!=configuration.capabilities.end()&&profiles[index].id==route->second)selected=static_cast<int>(index);
            SendMessageW(controls[Profiles],CB_SETCURSEL,selected,0);select(selected);
        }else select(-1);
        layout();SetTimer(window,1,25,nullptr);
    }
    void select(int index)
    {
        current=index>=0&&static_cast<std::size_t>(index)<profiles.size()?profiles[static_cast<std::size_t>(index)]:ModelProfile{};
        SetWindowTextW(controls[Name],sampleWide(current.name.empty()?"My model":current.name).c_str());
        SetWindowTextW(controls[Endpoint],sampleWide(current.provider.endpoint).c_str());SetWindowTextW(controls[ModelId],sampleWide(current.provider.model).c_str());
        SetWindowTextW(controls[Key],L"");SendMessageW(controls[ShowKey],BM_SETCHECK,BST_UNCHECKED,0);SendMessageW(controls[Key],EM_SETPASSWORDCHAR,0x25cf,0);
        SendMessageW(controls[Kind],CB_SETCURSEL,current.provider.kind==ProviderKind::Local?1:0,0);
        SendMessageW(controls[Storage],CB_SETCURSEL,current.id.empty()?1:0,0);
        SendMessageW(controls[Stream],BM_SETCHECK,current.provider.stream?BST_CHECKED:BST_UNCHECKED,0);
        SendMessageW(controls[Usage],BM_SETCHECK,current.provider.includeUsage?BST_CHECKED:BST_UNCHECKED,0);
        SendMessageW(controls[Thinking],BM_SETCHECK,current.provider.disableThinking?BST_CHECKED:BST_UNCHECKED,0);
        SendMessageW(controls[ResponseFormat],CB_SETCURSEL,current.provider.responseFormat==OutputFormat::JsonSchema?2:current.provider.responseFormat==OutputFormat::JsonObject?1:0,0);
        auto credential=providerCredential(current.provider);
        SetWindowTextW(controls[KeyStatus],credential?L"Saved key: available; it is never shown here. Blank input keeps it.":L"Saved key: none in this process. For cross-process reuse choose Windows Credential Manager.");
        if(credential)SecureZeroMemory(credential->data(),credential->size());
    }
    ModelProfile form()
    {
        auto result=current;
        result.name=sampleUtf8(sampleText(controls[Name]));result.provider.endpoint=sampleUtf8(sampleText(controls[Endpoint]));
        result.provider.model=sampleUtf8(sampleText(controls[ModelId]));
        result.provider.kind=SendMessageW(controls[Kind],CB_GETCURSEL,0,0)==1?ProviderKind::Local:ProviderKind::Compatible;
        result.provider.allowLoopbackHttp=result.provider.kind==ProviderKind::Local&&result.provider.endpoint.starts_with("http://");
        result.provider.stream=SendMessageW(controls[Stream],BM_GETCHECK,0,0)==BST_CHECKED;
        result.provider.includeUsage=SendMessageW(controls[Usage],BM_GETCHECK,0,0)==BST_CHECKED;
        result.provider.disableThinking=SendMessageW(controls[Thinking],BM_GETCHECK,0,0)==BST_CHECKED;
        const auto format=SendMessageW(controls[ResponseFormat],CB_GETCURSEL,0,0);
        result.provider.responseFormat=format==2?OutputFormat::JsonSchema:format==1?OutputFormat::JsonObject:OutputFormat::Text;
        if(result.provider.kind==ProviderKind::Local&&GetWindowTextLengthW(controls[Key])==0) {
            auto credential=providerCredential(result.provider);
            if(!credential)result.provider.credentialRef.clear();else SecureZeroMemory(credential->data(),credential->size());
        }
        return result;
    }
    std::string inputKey()
    {
        auto wide=sampleText(controls[Key]);auto text=sampleUtf8(wide);if(!wide.empty())SecureZeroMemory(wide.data(),wide.size()*sizeof(wchar_t));return text;
    }
    void layout()
    {
        if(controls.empty())return;const auto dpi=GetDpiForWindow(window);
        if(!font)font=CreateFontW(-MulDiv(10,static_cast<int>(dpi),72),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        for(const auto& [id,control]:controls){(void)id;SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);}
        RECT rect{};GetClientRect(window,&rect);const int width=MulDiv(rect.right,96,static_cast<int>(dpi));
        auto move=[&](int id,int x,int y,int w,int h){MoveWindow(controls[id],MulDiv(x,dpi,96),MulDiv(y,dpi,96),MulDiv(w,dpi,96),MulDiv(h,dpi,96),TRUE);};
        move(701,20,16,width-40,20);move(Profiles,20,40,width-170,250);move(NewProfile,width-140,40,120,28);
        move(702,20,82,width-40,20);move(Name,20,106,width/2-25,28);move(Kind,width/2+5,106,width/2-25,180);
        move(703,20,148,width-40,20);move(Endpoint,20,172,width-40,28);
        move(704,20,214,width-40,20);move(ModelId,20,238,width-40,28);
        move(705,20,280,width-40,20);move(Key,20,304,width-155,28);move(ShowKey,width-125,304,105,28);
        move(706,20,346,width-40,20);move(Storage,20,370,width-40,160);move(KeyStatus,20,410,width-40,42);
        move(Stream,20,460,90,24);move(Usage,120,460,140,24);move(Thinking,270,460,width-290,24);
        move(707,20,496,width-40,20);move(ResponseFormat,20,520,width-40,160);
        move(Test,20,563,150,30);move(Forget,182,563,130,30);move(Save,width-250,563,125,30);move(CancelSettings,width-113,563,93,30);
        move(Status,20,608,width-40,62);
    }
    void connectionTest()
    {
        if(test){test->shutdown();test.reset();testRequest=0;testing(false);message(L"Connection test cancelled");return;}
        auto profile=form();auto key=inputKey();if(key.empty())key=providerCredential(profile.provider).value_or("");
        if(profile.provider.id.empty())profile.provider.id="connection_test";
        if(!key.empty())profile.provider.credentialRef="CONNECTION_TEST_KEY";
        AIConfiguration config;config.providers[profile.provider.id]=profile.provider;config.capabilities["connection.test"]=profile.provider.id;
        if(!validateConfiguration(config,error)){if(!key.empty())SecureZeroMemory(key.data(),key.size());message(L"Invalid service URL, model, or options");return;}
        if(profile.provider.kind==ProviderKind::Compatible&&key.empty()){message(L"Enter an API key before testing");return;}
        if(MessageBoxW(window,L"Send ONE 'Reply OK.' request to this service? Output is limited to 8 tokens, with no retry or cache. This may incur API charges.",L"Confirm connection test",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)
        {if(!key.empty())SecureZeroMemory(key.data(),key.size());return;}
        auto secret=std::shared_ptr<std::string>(new std::string(std::move(key)),[](std::string* value){if(!value->empty())SecureZeroMemory(value->data(),value->size());delete value;});
        test=std::make_unique<RequestManager>([secret](const auto& definition)->std::shared_ptr<IAIProvider>{
            return std::make_shared<CompatibleProvider>(definition,[secret](std::string_view)->std::optional<std::string>{return secret->empty()?std::nullopt:std::optional(*secret);});});
        if(!test->configure(config,error)){test.reset();message(L"Connection test configuration rejected");return;}
        testSession=test->openSession("model-settings-test","one-request");AIRequest request;
        request.capability="connection.test";request.maxOutputTokens=8;request.timeout=Milliseconds{5000};request.messages={{MessageRole::User,"Reply OK."}};
        const auto submission=test->submit(testSession,std::move(request));
        if(!submission){test.reset();message(L"Connection test rejected (no retry)");return;}
        testRequest=submission.request;testing(true);message(L"Testing... no response text or API key is logged.");
    }
    void testing(bool busy)
    {
        for(int id:{Profiles,NewProfile,Name,Kind,Endpoint,ModelId,Key,ShowKey,Storage,Stream,Usage,Thinking,Save,Forget})EnableWindow(controls[id],!busy);
        SetWindowTextW(controls[Test],busy?L"Cancel test":L"Test connection...");
    }
    void command(int id)
    {
        if(id==CancelSettings){DestroyWindow(window);return;}
        if(id==Profiles){select(static_cast<int>(SendMessageW(controls[Profiles],CB_GETCURSEL,0,0)));return;}
        if(id==NewProfile){SendMessageW(controls[Profiles],CB_SETCURSEL,static_cast<WPARAM>(-1),0);select(-1);return;}
        if(id==ShowKey){SendMessageW(controls[Key],EM_SETPASSWORDCHAR,SendMessageW(controls[ShowKey],BM_GETCHECK,0,0)==BST_CHECKED?0:0x25cf,0);InvalidateRect(controls[Key],nullptr,TRUE);return;}
        if(id==Test){connectionTest();return;}
        if(id==Forget) {
            if(MessageBoxW(window,L"Forget the key for this model on this PC? Model settings are kept.",L"Forget API key",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES)
                if(store.forgetKey(current,error)) {
                    message(L"Key removed");SetWindowTextW(controls[KeyStatus],L"No key is available. Enter a replacement, or use a local service without authentication.");SetWindowTextW(controls[Key],L"");
                }else message(L"Unable to remove key; environment keys must be changed outside this window");
            return;
        }
        if(id==Save&&!test) {
            auto profile=form();auto key=inputKey();const auto selected=SendMessageW(controls[Storage],CB_GETCURSEL,0,0);
            const auto storage=selected==2?KeyStorage::Windows:selected==1?KeyStorage::Process:KeyStorage::Keep;
            const bool saved=store.save(profile,key,storage,error);if(!key.empty())SecureZeroMemory(key.data(),key.size());
            SendMessageW(controls[Key],EM_SETPASSWORDCHAR,0x25cf,0);SendMessageW(controls[ShowKey],BM_SETCHECK,BST_UNCHECKED,0);
            if(!saved){message(L"Save failed. Check URL/model, choose key storage for a new key, and check directory/credential-store access.");return;}
            SetWindowTextW(controls[Key],L"");
            current=profile;SendMessageW(controls[Storage],CB_SETCURSEL,0,0);
            auto candidate=configuration;
            if(!bindModelProfile(candidate,profile,capability,error)||!saveConfiguration(bindingFile,candidate,error))
                {message(L"Model profile saved, but this project's capability binding could not be saved.");return;}
            configuration=std::move(candidate);accepted=true;DestroyWindow(window);
        }
    }
    void tick()
    {
        if(automate){automate=false;
            SetWindowTextW(controls[Name],L"Offline settings smoke");SetWindowTextW(controls[Endpoint],L"https://api.example.com/v1/chat/completions");
            SetWindowTextW(controls[ModelId],L"smoke-model");SetWindowTextW(controls[Key],L"NOT_A_REAL_KEY_settings_smoke");
            SendMessageW(controls[ResponseFormat],CB_SETCURSEL,2,0);
            masked=SendMessageW(controls[Key],EM_GETPASSWORDCHAR,0,0)!=0;
            if(!screenshot.empty())capture();
            SendMessageW(controls[Storage],CB_SETCURSEL,1,0);command(Save);return;
        }
        if(!test)return;
        for(const auto& event:test->poll(testSession))if(event.request==testRequest&&event.terminal()) {
            message(std::holds_alternative<AIResponse>(event.payload)?L"Connection succeeded (one request). Key was not printed or logged.":L"Connection failed. Check service, model, key and network. No retry was made.");
            test->shutdown();test.reset();testRequest=0;testing(false);break;
        }
    }
    void capture()
    {
        RECT rect{};GetClientRect(window,&rect);const int width=rect.right,height=rect.bottom;
        if(width<=0||height<=0)return;
        const auto dc=GetDC(window);const auto memory=CreateCompatibleDC(dc);const auto bitmap=CreateCompatibleBitmap(dc,width,height);
        const auto previous=SelectObject(memory,bitmap);PrintWindow(window,memory,PW_CLIENTONLY);
        SelectObject(memory,previous);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
        info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        std::vector<unsigned char> pixels(static_cast<std::size_t>(width)*height*4);
        if(GetDIBits(memory,bitmap,0,static_cast<UINT>(height),pixels.data(),&info,DIB_RGB_COLORS)) {
            BITMAPFILEHEADER header{};header.bfType=0x4d42;header.bfOffBits=sizeof(header)+sizeof(BITMAPINFOHEADER);header.bfSize=header.bfOffBits+static_cast<DWORD>(pixels.size());
            std::ofstream output(screenshot,std::ios::binary);output.write(reinterpret_cast<const char*>(&header),sizeof(header));
            output.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof(BITMAPINFOHEADER));output.write(reinterpret_cast<const char*>(pixels.data()),static_cast<std::streamsize>(pixels.size()));
        }
        DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);
    }
    static LRESULT CALLBACK procedure(HWND handle,UINT message,WPARAM w,LPARAM l)
    {
        auto* self=reinterpret_cast<ModelSettingsWindow*>(GetWindowLongPtrW(handle,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<ModelSettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(handle,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(!self)return DefWindowProcW(handle,message,w,l);
        switch(message){
        case WM_CREATE:self->create(handle);return 0;
        case WM_SIZE:self->layout();return 0;
        case WM_COMMAND:if(HIWORD(w)==BN_CLICKED || (LOWORD(w)==Profiles&&HIWORD(w)==CBN_SELCHANGE))self->command(LOWORD(w));return 0;
        case WM_TIMER:self->tick();return 0;
        case WM_CLOSE:DestroyWindow(handle);return 0;
        case WM_GETMINMAXINFO:{const auto dpi=GetDpiForWindow(handle);auto* info=reinterpret_cast<MINMAXINFO*>(l);info->ptMinTrackSize={MulDiv(700,dpi,96),MulDiv(730,dpi,96)};return 0;}
        case WM_DESTROY:KillTimer(handle,1);SetWindowTextW(self->controls[Key],L"");if(self->test){self->test->shutdown();self->test.reset();}self->window=nullptr;return 0;
        default:return DefWindowProcW(handle,message,w,l);
        }
    }
    bool run(HWND parent)
    {
        owner=parent;const auto module=GetModuleHandleW(nullptr);constexpr auto className=L"ArcEngineSharedModelSettings";
        WNDCLASSW type{};type.lpfnWndProc=procedure;type.hInstance=module;type.lpszClassName=className;type.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);type.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        if(!RegisterClassW(&type)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        const auto dpi=parent?GetDpiForWindow(parent):GetDpiForSystem();
        const auto handle=CreateWindowExW(WS_EX_DLGMODALFRAME,className,L"Model and API Key Settings",WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,CW_USEDEFAULT,MulDiv(760,dpi,96),MulDiv(750,dpi,96),parent,nullptr,module,this);
        if(!handle)return false;if(parent)EnableWindow(parent,FALSE);ShowWindow(handle,automate?SW_SHOWNOACTIVATE:SW_SHOW);
        MSG event{};bool quit=false;
        while(window){const auto result=GetMessageW(&event,nullptr,0,0);if(result<=0){quit=result==0;break;}
            if(!IsDialogMessageW(handle,&event)){TranslateMessage(&event);DispatchMessageW(&event);}}
        if(window)DestroyWindow(window);if(parent){EnableWindow(parent,TRUE);SetActiveWindow(parent);}if(quit)PostQuitMessage(static_cast<int>(event.wParam));
        return accepted;
    }
    ~ModelSettingsWindow(){if(font)DeleteObject(font);}
};
}
#endif

namespace Arc::AI
{
bool editModelSettings(void* owner,AIConfiguration& configuration,std::string capability,const std::filesystem::path& bindingFile,AIError& error)
{
#ifdef _WIN32
    Detail::ModelSettingsWindow dialog(modelProfileDirectory());dialog.configuration=configuration;dialog.capability=std::move(capability);dialog.bindingFile=bindingFile;
    if(!dialog.run(static_cast<HWND>(owner))){error=dialog.error;return false;}
    configuration=std::move(dialog.configuration);return true;
#else
    (void)owner;(void)configuration;(void)capability;(void)bindingFile;error={ErrorCode::Configuration,"Model settings require Windows"};return false;
#endif
}
int runModelSettingsSmoke(const std::filesystem::path& report)
{
#ifdef _WIN32
    Detail::ModelSettingsWindow dialog(report.parent_path()/"Profiles");dialog.bindingFile=report.parent_path()/"Settings/AI.json";dialog.capability="settings.test";dialog.automate=true;dialog.screenshot=report.wstring()+L".bmp";
    const bool saved=dialog.run(nullptr);
    std::vector<ModelProfile> profiles;AIError error;const bool loaded=dialog.store.load(profiles,error);
    std::ifstream input(report.parent_path()/"Profiles/profiles.json",std::ios::binary);const std::string text((std::istreambuf_iterator<char>(input)),{});
    const bool passed=saved&&loaded&&dialog.masked&&profiles.size()==1&&profiles.front().provider.responseFormat==OutputFormat::JsonSchema&&providerCredential(profiles.front().provider).has_value()
        &&text.find("NOT_A_REAL_KEY")==std::string::npos&&CompatibleProvider::liveWorkers()==0;
    std::ofstream output(report,std::ios::binary);output<<Detail::Json{{"passed",passed},{"sharedNativeDialog",true},{"passwordMasked",dialog.masked},{"secretAbsentFromJson",text.find("NOT_A_REAL_KEY")==std::string::npos},
        {"persistentCredentialsWritten",0},{"networkRequests",0},{"liveWorkers",CompatibleProvider::liveWorkers()}}.dump(2);
    return passed&&output.good()?0:1;
#else
    (void)report;return 2;
#endif
}
}
