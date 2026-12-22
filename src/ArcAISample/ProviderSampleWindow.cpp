#include <Arc/AI/ProviderSample.h>
#include <Arc/AI/CompatibleProvider.h>
#include <Arc/AI/ModelSettings.h>
#include <algorithm>
#include <cwchar>
#include <fstream>
#include <nlohmann/json.hpp>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// The GDI Arc function conflicts with the engine namespace.
#define Arc ArcEngineUnusedGdiArc
#include <Windows.h>
#undef Arc
#endif

#ifdef _WIN32
namespace Arc::AI::Detail
{
using Json = nlohmann::json;
std::wstring sampleWide(std::string_view text)
{
    if (text.empty()) return {};
    const auto size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(size, L'\0'); MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size); return result;
}
std::string sampleUtf8(std::wstring_view text)
{
    if (text.empty()) return {};
    const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0'); WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr); return result;
}
std::wstring sampleText(HWND control)
{
    const auto size = GetWindowTextLengthW(control); std::wstring result(static_cast<std::size_t>(size) + 1, L'\0');
    GetWindowTextW(control, result.data(), size + 1); result.resize(size); return result;
}
struct SampleWindow
{
    enum { Capability=101, Model, Prompt, OutputLimit, Timeout, Cache, Send, Cancel, Reload, Output, Status, Metrics, Title, Intro, CapLabel, ModelLabel, PromptLabel, LimitLabel, TimeoutLabel, ReplyLabel, Settings };
    ProviderSample sample;
    std::filesystem::path path, report;
    std::map<int, HWND> controls;
    std::vector<std::string> capabilities;
    HWND window = nullptr;
    HFONT font = nullptr;
    int phase = 0;
    bool smokePassed = true, streamed = false, cancelled = false, pendingClose = false;
    ProjectUsage finalUsage;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::string shown, uiError;
    HWND add(int id, const wchar_t* type, const wchar_t* text, DWORD style = 0)
    {
        auto control = CreateWindowExW(type == std::wstring_view(L"EDIT") ? WS_EX_CLIENTEDGE : 0, type, text,
            WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        controls[id] = control; return control;
    }
    void populate()
    {
        capabilities.clear(); SendMessageW(controls[Capability], CB_RESETCONTENT, 0, 0);
        for (const auto& [name, provider] : sample.configuration().capabilities)
        { (void)provider; capabilities.push_back(name); const auto wide = sampleWide(name); SendMessageW(controls[Capability], CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str())); }
        choose("offline.reply");
    }
    void choose(std::string_view capability)
    {
        const auto it = std::find(capabilities.begin(), capabilities.end(), capability);
        const auto index = it == capabilities.end() ? 0 : static_cast<int>(it - capabilities.begin());
        SendMessageW(controls[Capability], CB_SETCURSEL, index, 0); modelFromSelection();
    }
    std::string selected() const
    {
        const auto index = SendMessageW(controls.at(Capability), CB_GETCURSEL, 0, 0);
        return index >= 0 && static_cast<std::size_t>(index) < capabilities.size() ? capabilities[index] : std::string{};
    }
    void modelFromSelection()
    {
        const auto route = sample.configuration().capabilities.find(selected());
        if (route == sample.configuration().capabilities.end()) return;
        SetWindowTextW(controls[Model], sampleWide(sample.configuration().providers.at(route->second).model).c_str());
    }
    void create(HWND handle)
    {
        window = handle;
        add(Title, L"STATIC", L"AI Provider Sample");
        add(Intro, L"STATIC", L"Choose a capability, send a short prompt, and watch the reply. Offline Mock works without a network.");
        add(CapLabel,L"STATIC",L"Capability"); add(ModelLabel,L"STATIC",L"Model");
        add(Capability,L"COMBOBOX",L"",CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
        add(Model,L"EDIT",L"",ES_AUTOHSCROLL | WS_TABSTOP);
        add(PromptLabel,L"STATIC",L"Prompt");
        add(Prompt,L"EDIT",L"Reply OK.",ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP);
        SendMessageW(controls[Prompt], EM_SETLIMITTEXT, 4096, 0);
        add(LimitLabel,L"STATIC",L"Output limit (tokens)"); add(OutputLimit,L"EDIT",L"32",ES_NUMBER | WS_TABSTOP);
        add(TimeoutLabel,L"STATIC",L"Timeout (ms)"); add(Timeout,L"EDIT",L"5000",ES_NUMBER | WS_TABSTOP);
        add(Cache,L"BUTTON",L"Use memory cache",BS_AUTOCHECKBOX | WS_TABSTOP);
        add(Send,L"BUTTON",L"Send",BS_DEFPUSHBUTTON | WS_TABSTOP); add(Cancel,L"BUTTON",L"Cancel",BS_PUSHBUTTON | WS_TABSTOP);
        add(Reload,L"BUTTON",L"Reload config",BS_PUSHBUTTON | WS_TABSTOP);
        add(Settings,L"BUTTON",L"Model settings...",BS_PUSHBUTTON | WS_TABSTOP);
        add(Status,L"STATIC",L"Ready"); add(Metrics,L"STATIC",L"No requests yet. Use Model settings to choose a service and enter its key.");
        add(ReplyLabel,L"STATIC",L"Reply"); add(Output,L"EDIT",L"",ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_TABSTOP);
        populate(); layout(); SetTimer(window, 1, 20, nullptr); refresh();
    }
    void layout()
    {
        if (controls.empty()) return;
        const auto dpi = GetDpiForWindow(window); const auto scale = [dpi](int value) { return MulDiv(value, static_cast<int>(dpi), 96); };
        if (!font) font = CreateFontW(-MulDiv(11, static_cast<int>(dpi), 72),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        for (const auto& [id, control] : controls) { (void)id; SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE); }
        RECT rect{}; GetClientRect(window,&rect); const int width = MulDiv(rect.right,96,static_cast<int>(dpi)), height = MulDiv(rect.bottom,96,static_cast<int>(dpi));
        auto move = [&](int id,int x,int y,int w,int h) { MoveWindow(controls[id],scale(x),scale(y),scale(w),scale(h),TRUE); };
        move(Title,24,20,width-48,27); move(Intro,24,55,width-48,42);
        move(CapLabel,24,103,270,22); move(ModelLabel,320,103,width-344,22);
        move(Capability,24,130,272,240); move(Model,320,130,width-344,30);
        move(PromptLabel,24,177,200,22); move(Prompt,24,204,width-48,92);
        move(LimitLabel,24,310,155,22); move(OutputLimit,185,306,70,30);
        move(TimeoutLabel,279,310,111,22); move(Timeout,392,306,82,30); move(Cache,500,307,width-524,30);
        move(Send,24,351,100,34); move(Cancel,136,351,100,34); move(Reload,width-164,351,140,34);
        move(Settings,248,351,160,34);
        move(Status,24,404,width-48,24); move(Metrics,24,436,width-48,48);
        move(ReplyLabel,24,500,200,22); move(Output,24,530,width-48,std::max(60,height-554));
    }
    void command(int id)
    {
        if (id == Cancel) sample.cancel();
        else if(id==Settings) {
            auto configuration=sample.configuration();AIError error;
            if(editModelSettings(window,configuration,"sample.custom",path,error)&&sample.useConfiguration(configuration,error))
                {populate();choose("sample.custom");shown.clear();uiError.clear();}
            else if(!error.message.empty())uiError=error.message;
        }
        else if (id == Reload)
        {
            AIError error; if (sample.load(path,error)) { populate(); shown.clear(); uiError.clear(); } else uiError=error.message;
        }
        else if (id == Send)
        {
            AIError error;
            if (!sample.selectModel(selected(),sampleUtf8(sampleText(controls[Model])),error)) { uiError=error.message; refresh(); return; }
            uiError.clear();
            const auto outputLimit = std::wcstoul(sampleText(controls[OutputLimit]).c_str(),nullptr,10);
            const auto timeout = std::wcstoul(sampleText(controls[Timeout]).c_str(),nullptr,10);
            const auto result = sample.send(selected(), sampleUtf8(sampleText(controls[Prompt])),SendMessageW(controls[Cache],BM_GETCHECK,0,0)==BST_CHECKED,
                static_cast<std::uint32_t>(outputLimit),Milliseconds{timeout});
            if (!result && !report.empty()) smokePassed = false;
            shown.clear(); SetWindowTextW(controls[Output],L"");
        }
        refresh();
    }
    void refresh()
    {
        const bool busy = sample.busy();
        for (int id : {Send,Reload,Settings,Capability,Model,OutputLimit,Timeout,Cache}) EnableWindow(controls[id],!busy);
        EnableWindow(controls[Cancel],busy);
        SetWindowTextW(controls[Status],sampleWide(uiError.empty()?sample.status():uiError).c_str());
        if (shown != sample.text()) { shown = sample.text(); SetWindowTextW(controls[Output],sampleWide(shown).c_str()); }
        if (const auto d = sample.diagnostic())
        {
            const auto usage = sample.usage();
            std::string metric = "First text: " + (d->firstToken ? std::to_string(d->firstToken->count()) + " ms" : "--") +
                "    Total: " + std::to_string(d->elapsed.count()) + " ms    Attempts: " + std::to_string(d->attempts) + "    Cache: " + (d->cacheHit ? "hit" : "miss");
            metric += "\r\nTokens in/out: " + (d->usage.inputTokens ? std::to_string(*d->usage.inputTokens) : "unknown") + "/" +
                (d->usage.outputTokens ? std::to_string(*d->usage.outputTokens) : "unknown") + "    Cost: " +
                (d->costKnown ? std::to_string(d->costMicros) + " micro " + d->currency + (d->costEstimated ? " (estimate)" : "") : "unknown");
            metric += "    Project calls: " + std::to_string(usage.transportAttempts);
            SetWindowTextW(controls[Metrics],sampleWide(metric).c_str());
        }
    }
    void click(int id) { SendMessageW(window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),reinterpret_cast<LPARAM>(controls[id])); }
    void smoke()
    {
        if (report.empty()) return;
        if (!smokePassed || std::chrono::steady_clock::now()-start > std::chrono::seconds(10)) { smokePassed=false; DestroyWindow(window); return; }
        const auto d = sample.diagnostic();
        if (sample.busy() && !sample.text().empty()) streamed = true;
        switch (phase)
        {
        case 0: choose("offline.reply"); SendMessageW(controls[Cache],BM_SETCHECK,BST_CHECKED,0); click(Send); phase=1; break;
        case 1:
            if (!sample.busy()) { smokePassed=sample.text()=="Mock OK" && d && !d->cacheHit; click(Send); phase=2; } break;
        case 2:
            if (!sample.busy()) { smokePassed=d && d->cacheHit; choose("offline.slow"); click(Send); phase=3; } break;
        case 3:
            if (sample.busy() && !sample.text().empty() && !cancelled) { click(Cancel); cancelled=true; }
            if (!sample.busy()) { smokePassed=d && d->status==RequestStatus::Cancelled; choose("offline.timeout"); SetWindowTextW(controls[Timeout],L"200"); click(Send); phase=4; } break;
        case 4:
            if (!sample.busy()) { smokePassed=d && d->status==RequestStatus::TimedOut; choose("offline.reply"); SetWindowTextW(controls[Model],L"mock-alt"); SetWindowTextW(controls[Timeout],L"5000"); click(Send); phase=5; } break;
        case 5:
            if (!sample.busy()) { smokePassed=d && d->model=="mock-alt" && sample.text()=="Mock OK"; choose("offline.slow"); click(Send); phase=6; } break;
        case 6: pendingClose=sample.busy(); finalUsage=sample.usage(); phase=7; DestroyWindow(window); break;
        default: break;
        }
    }
    static LRESULT CALLBACK procedure(HWND handle,UINT message,WPARAM w,LPARAM l)
    {
        auto* self = reinterpret_cast<SampleWindow*>(GetWindowLongPtrW(handle,GWLP_USERDATA));
        if (message==WM_NCCREATE) { self=static_cast<SampleWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams); SetWindowLongPtrW(handle,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self)); }
        if (!self) return DefWindowProcW(handle,message,w,l);
        switch (message)
        {
        case WM_CREATE: self->create(handle); return 0;
        case WM_SIZE: self->layout(); return 0;
        case WM_COMMAND:
            if (LOWORD(w)==Capability && HIWORD(w)==CBN_SELCHANGE) self->modelFromSelection();
            else if (HIWORD(w)==BN_CLICKED) self->command(LOWORD(w)); return 0;
        case WM_TIMER: self->sample.update(); self->refresh(); self->smoke(); return 0;
        case WM_GETMINMAXINFO: {
            const auto dpi=GetDpiForWindow(handle); reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={MulDiv(780,static_cast<int>(dpi),96),MulDiv(720,static_cast<int>(dpi),96)}; return 0; }
        case WM_DPICHANGED: {
            const auto oldFont=self->font; self->font=nullptr; const auto* rect=reinterpret_cast<RECT*>(l);
            SetWindowPos(handle,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);
            self->layout(); if(oldFont)DeleteObject(oldFont); return 0; }
        case WM_CLOSE: DestroyWindow(handle); return 0;
        case WM_DESTROY: KillTimer(handle,1); self->sample.shutdown(); PostQuitMessage(0); return 0;
        default: return DefWindowProcW(handle,message,w,l);
        }
    }
    ~SampleWindow() { if (font) DeleteObject(font); }
};
}
#endif
namespace Arc::AI
{
int runProviderSampleWindow(const std::filesystem::path& configuration,const std::filesystem::path& report)
{
#ifdef _WIN32
    Detail::SampleWindow state; state.path=configuration; state.report=report;
    AIError error; if (!state.sample.load(configuration,error)) return 2;
    const auto module=GetModuleHandleW(nullptr); const wchar_t* name=L"ArcEngineAIProviderSample";
    WNDCLASSW type{}; type.lpfnWndProc=Detail::SampleWindow::procedure; type.hInstance=module; type.lpszClassName=name;
    type.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512)); type.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    if (!RegisterClassW(&type) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return 2;
    const auto dpi=GetDpiForSystem();
    const auto window=CreateWindowExW(WS_EX_APPWINDOW,name,L"ArcEngine - AI Provider Sample",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,MulDiv(960,static_cast<int>(dpi),96),MulDiv(790,static_cast<int>(dpi),96),nullptr,nullptr,module,&state);
    if (!window) return 2;
    ShowWindow(window,report.empty()?SW_SHOW:SW_HIDE); UpdateWindow(window);
    MSG message{}; while (GetMessageW(&message,nullptr,0,0)>0) { if (!IsDialogMessageW(window,&message)) { TranslateMessage(&message); DispatchMessageW(&message); } }
    if (!report.empty())
    {
        const bool passed=state.smokePassed && state.phase==7 && state.streamed && state.pendingClose && CompatibleProvider::liveWorkers()==0;
        std::ofstream output(report,std::ios::binary);
        output << Detail::Json{{"passed",passed},{"nativeControls",true},{"streamedBeforeCompletion",state.streamed},
            {"pendingClose",state.pendingClose},{"phases",state.phase},{"transportAttempts",state.finalUsage.transportAttempts},
            {"cacheHits",state.finalUsage.cacheHits},{"liveWorkers",CompatibleProvider::liveWorkers()}}.dump(2);
        return passed && output.good() ? 0 : 1;
    }
    return 0;
#else
    (void)configuration; (void)report; return 2;
#endif
}
}

#include "ModelSettingsWindow.h"
