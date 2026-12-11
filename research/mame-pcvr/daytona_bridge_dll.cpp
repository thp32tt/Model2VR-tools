// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_bridge_convert.hpp"
#include "daytona_xr_runtime.hpp"
#include "daytona_vr_menu.hpp"
#include "daytona_vr_settings.hpp"
#include <iostream>
#include <atomic>
#include <mutex>
#include <thread>
#include <optional>
#include <utility>
using namespace model2vr_mame;
namespace {
std::mutex lifecycle;
DaytonaSceneMailbox box;
std::thread worker;
std::atomic<int> status{DAYTONA_BRIDGE_STOPPED};
std::atomic<bool> stop_requested{false};
std::atomic<DaytonaBridgeWheelRead> wheel_reader{nullptr};
DaytonaBridgeWheelTelemetry ObserveWheel() noexcept {
    DaytonaBridgeWheelTelemetry sample{sizeof(sample),DAYTONA_BRIDGE_WHEEL_VERSION,DAYTONA_WHEEL_UNOBSERVED,0,0,0,0,0,0,0};
    const auto read=wheel_reader.load();
    if(read&&!stop_requested.load()){
        try{if(read(&sample)==1&&!stop_requested.load()&&DaytonaMenuWheelValid(sample))return sample;}
        catch(...){}
    }
    return DaytonaMenuWheelEmpty();
}
void Run(std::optional<DaytonaViewProfile> profile) noexcept {
    try{
        DaytonaXrRuntime runtime(box);
        if(!(profile?runtime.Open(*profile,&stop_requested):runtime.OpenMenuOnly(&stop_requested))){
            if(runtime.StartupCancelled()){
                std::cerr<<"DaytonaVR: XR startup cancelled before session begin\n";
                status.store(DAYTONA_BRIDGE_STOPPED);
            }else status.store(DAYTONA_BRIDGE_ERROR);
            return;
        }
        // A stop after the last Open checkpoint still precedes settings I/O
        // and any READY handling. No running session needs draining yet.
        if(stop_requested.load()){
            runtime.Close();status.store(DAYTONA_BRIDGE_STOPPED);return;
        }
        // Remain STARTING until the first actual READY/begin-session and
        // scene ownership. Do not make MAME capture scenes for an idle XR.
        bool exiting=false;
        std::uint64_t projections=0,menu_only=0,empty=0;
        const auto report=[&](const char* reason){
            std::cerr<<"DaytonaVR: XR "<<reason<<"; projection_frames="<<projections
                     <<" menu_only_frames="<<menu_only<<" empty_frames="<<empty
                     <<"; physical display UNTESTED by software counters\n";
        };
        auto settings=DaytonaVrSettingsStore::FromEnvironment();
        if(settings.Explicit()&&!settings.Enabled())
            std::cerr<<"DaytonaVR: invalid settings file; display settings remain session-local\n";
        DaytonaVrMenuState menu(settings.FlatTiles(),!profile.has_value(),settings.FlatLayers(),settings.MenuSize(),settings.ForegroundOpacity());
        auto settings_status=!settings.Explicit()?DaytonaMenuSettingsStatus::SessionOnly:
            settings.Enabled()?DaytonaMenuSettingsStatus::Ready:DaytonaMenuSettingsStatus::Invalid;
        runtime.SetMenuSettingsStatus(settings_status);
        auto deadline=std::chrono::steady_clock::time_point::max();
        while(true){
            if(stop_requested.load()&&!exiting){
                exiting=true;deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
                if(!runtime.RequestExit()){
                    report("exit request failed");status.store(DAYTONA_BRIDGE_ERROR);return;
                }
            }
            if(exiting&&std::chrono::steady_clock::now()>=deadline){
                report("exit deadline exceeded");runtime.Close();
                status.store(DAYTONA_BRIDGE_ERROR);return;
            }
            // Tick drains current lifecycle/focus events before invoking
            // controls. Do not apply a key against last tick's stale focus.
            const auto tick=runtime.Tick(menu.FlatTiles(),menu.Visible(),
                [&](bool focused,bool& flat,bool& visible){
                    const auto eligible=[&](){
                        DWORD pid=0;
                        return focused&&!exiting&&!stop_requested.load()&&
                            GetWindowThreadProcessId(GetForegroundWindow(),&pid)&&pid==GetCurrentProcessId();
                    };
                    auto buttons=runtime.ReadMenuTouch(eligible(),&stop_requested);
                    // OpenXR input can block. Never apply its snapshot after
                    // the game lost desktop focus or shutdown was requested.
                    const bool allowed=eligible();
                    if(!allowed)buttons.reset();
                    const bool f11=(GetAsyncKeyState(VK_F11)&0x8000)!=0;
                    const bool old_flat=menu.FlatTiles();const auto old_layers=menu.FlatLayers();
                    const auto old_size=menu.MenuSize();const auto old_opacity=menu.ForegroundOpacity();
                    auto action=menu.Poll(allowed,f11,(GetAsyncKeyState(VK_CONTROL)&0x8000)!=0,
                        (GetAsyncKeyState(VK_SHIFT)&0x8000)!=0,(GetAsyncKeyState(VK_MENU)&0x8000)!=0,
                        runtime.MenuAvailable(),runtime.MenuSubmitted());
                    const auto touch_action=menu.PollTouch(buttons,runtime.MenuTouchSubmitted(menu.TouchChoice()),
                        f11||action!=DaytonaMenuAction::None);
                    if(action==DaytonaMenuAction::None)action=touch_action;
                    runtime.SetMenuTouchChoice(menu.TouchChoice());
                    runtime.SetFlatLayers(menu.FlatLayers());
                    runtime.SetMenuSize(menu.MenuSize());
                    runtime.SetForegroundOpacity(menu.ForegroundOpacity());
                    if(action==DaytonaMenuAction::Recenter)runtime.RequestRecenter();
                    if(DaytonaShouldSaveHud(action,old_flat!=menu.FlatTiles()||old_layers!=menu.FlatLayers()||old_size!=menu.MenuSize()||old_opacity!=menu.ForegroundOpacity(),settings.Enabled(),settings_status)){
                        const bool saved=settings.Save(menu.FlatTiles(),menu.FlatLayers(),menu.MenuSize(),menu.ForegroundOpacity());
                        // External mutation/invalid data disables the store. Never offer
                        // a retry that would bypass that original admission fence.
                        settings_status=saved?DaytonaMenuSettingsStatus::Saved:
                            settings.Enabled()?DaytonaMenuSettingsStatus::SaveFailed:DaytonaMenuSettingsStatus::Invalid;
                        runtime.SetMenuSettingsStatus(settings_status);
                        if(!saved)std::cerr<<"DaytonaVR: display settings not saved; current session setting retained\n";
                    }
                    // Both camera-free and calibrated menus use the original
                    // game-owned reader. Eligibility excludes terminal stop
                    // before invoking the callback; no profile is needed.
                    const auto wheel_began=DaytonaMenuWheelObservation::Clock::now();
                    runtime.SetMenuWheelTelemetry(DaytonaMenuWheelEligible(menu.Visible(),focused,
                        exiting,stop_requested.load())?ObserveWheel():DaytonaMenuWheelEmpty(),wheel_began);
                    flat=menu.FlatTiles();visible=menu.Visible();
                },&stop_requested);
            if(tick==DaytonaRuntimeTick::Exit)break;
            if(tick==DaytonaRuntimeTick::Error){report("frame error");status.store(DAYTONA_BRIDGE_ERROR);return;}
            const bool active=!exiting&&!stop_requested.load();
            status.store(active&&runtime.SceneReady()?DAYTONA_BRIDGE_RUNNING:
                active&&runtime.MenuReady()?DAYTONA_BRIDGE_MENU_ONLY:DAYTONA_BRIDGE_STARTING);
            if(tick==DaytonaRuntimeTick::Frame){
                if(++projections==1)report("first stereo projection submitted");
            }else if(tick==DaytonaRuntimeTick::MenuOnly){
                if(++menu_only==1)report("first menu-only frame");
            }else if(tick==DaytonaRuntimeTick::Empty)++empty;
            if(tick==DaytonaRuntimeTick::Idle)std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        runtime.Close();report("stopped");status.store(DAYTONA_BRIDGE_STOPPED);
    }catch(...){status.store(DAYTONA_BRIDGE_ERROR);}
}
// The synchronous frontend owner may request cancellation before it can
// join. Close admission first; the XR owner observes the same stop token
// inside Tick and drains its own session. Repeated requests are harmless.
void RequestWorkerStop(){
    stop_requested.store(true);
    wheel_reader.store(nullptr);
    box.DisableSubscriptions();
}
int StartWorker(std::optional<DaytonaViewProfile> profile){
    std::lock_guard<std::mutex> guard(lifecycle);
    if(worker.joinable())return 0;
    wheel_reader.store(nullptr);
    if(profile)box.EnableSubscriptions();
    else box.DisableSubscriptions();
    stop_requested.store(false);status.store(DAYTONA_BRIDGE_STARTING);
    try{worker=std::thread(Run,std::move(profile));return 1;}
    catch(...){box.DisableSubscriptions();status.store(DAYTONA_BRIDGE_ERROR);return 0;}
}
}
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRStart(const DaytonaBridgeProfile* p){
    if(!p||p->size!=sizeof(*p)||p->version!=DAYTONA_BRIDGE_VERSION)return 0;
    const auto profile=ConvertDaytonaBridgeProfile(*p);
    if(!ValidateView(profile))return 0;
    return StartWorker(profile);
}
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRStartCalibrated(const DaytonaBridgeCalibration* p){
    // Read only the common size/version prefix before touching the payload.
    if(!p||p->size!=sizeof(*p)||p->version!=DAYTONA_BRIDGE_CALIBRATION_VERSION||
       !ValidateBridgeCalibration(*p))return 0;
    return StartWorker(ConvertDaytonaBridgeCalibration(*p));
}
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRStartMenuOnly(){
    return StartWorker(std::nullopt);
}
extern "C" __declspec(dllexport) uint64_t DAYTONA_BRIDGE_CALL DaytonaVRSceneEpoch(){
    if(status.load()!=DAYTONA_BRIDGE_RUNNING||stop_requested.load())return 0;
    return box.SubscriberEpoch();
}
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRPublishDeadline(const DaytonaBridgeFrame* f,uint64_t epoch,uint64_t deadline){
    if(!epoch||status.load()!=DAYTONA_BRIDGE_RUNNING||stop_requested.load()||
       box.SubscriberEpoch()!=epoch)return 0;
    const auto ticket=box.BeginPublication(epoch);
    if(!ticket.epoch)return 0;
    const auto now=BridgeClock::now();
    LARGE_INTEGER ticks{},frequency{};
    if(!QueryPerformanceFrequency(&frequency)||!QueryPerformanceCounter(&ticks)||
       ticks.QuadPart<=0||frequency.QuadPart<=0)return 0;
    const auto expires=DecodeBridgeDeadline(now,{static_cast<uint64_t>(ticks.QuadPart),
        static_cast<uint64_t>(frequency.QuadPart)},deadline);
    if(expires<=BridgeClock::now())return 0;
    // Bound obsolete import work while the runtime restarts or stops.
    // The QPC deadline is decoded once; conversion never renews it.
    const BridgeAdmission admit=[&](){
        return !stop_requested.load()&&status.load()==DAYTONA_BRIDGE_RUNNING&&
            box.PublicationCurrent(ticket)&&BridgeClock::now()<expires;
    };
    auto scene=ImportBridgeFrame(f,admit);
    if(!scene||!admit())return 0;
    // Publish rechecks the original token under the mailbox lock. Never
    // acquire a newer epoch after import, even if XR has restarted.
    // A reset may preserve the session epoch but retire the receiving
    // timeline. Commit the pre-import ticket, not a fresh timeline, and
    // observe cancellation/status again at the locked publication boundary.
    try{return box.PublishCaptured(ticket,std::move(scene),expires,[&]() noexcept {
        return !stop_requested.load()&&status.load()==DAYTONA_BRIDGE_RUNNING;
    })?1:0;}catch(...){return 0;}
}
// Epoch-only callers cannot establish original source freshness.
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRPublishEpoch(const DaytonaBridgeFrame*,uint64_t){return 0;}
// An older, unmatched EXE cannot prove which XR session owned its capture.
// Preserve the export for ABI discovery but reject untagged publication.
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRPublish(const DaytonaBridgeFrame*){return 0;}
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRSetWheelReader(DaytonaBridgeWheelRead read){
    std::lock_guard<std::mutex> guard(lifecycle);
    if(!read){wheel_reader.store(nullptr);return 1;}
    const auto current=status.load();
    if(!worker.joinable()||stop_requested.load()||current==DAYTONA_BRIDGE_STOPPED||current==DAYTONA_BRIDGE_ERROR)return 0;
    wheel_reader.store(read);
    if(stop_requested.load()){wheel_reader.store(nullptr);return 0;}
    return 1;
}
extern "C" __declspec(dllexport) int DAYTONA_BRIDGE_CALL DaytonaVRStatus(){return status.load();}
extern "C" __declspec(dllexport) void DAYTONA_BRIDGE_CALL DaytonaVRInvalidate(){
    // Same synchronous MAME owner as Publish. XR consumers only hold leases.
    box.InvalidateTimeline();
}
extern "C" __declspec(dllexport) void DAYTONA_BRIDGE_CALL DaytonaVRRequestStop(){
    RequestWorkerStop();
}
extern "C" __declspec(dllexport) void DAYTONA_BRIDGE_CALL DaytonaVRStop(){
    std::lock_guard<std::mutex> guard(lifecycle);
    RequestWorkerStop();
    if(worker.joinable())worker.join();
    status.store(DAYTONA_BRIDGE_STOPPED);
}
