// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_convert.hpp"
#include "daytona_view_profile.hpp"
#include "daytona_bridge_producer.hpp"
#include "daytona_wheel_telemetry.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <locale>
#include <cstring>
#include <string>
namespace model2vr_mame {
// Owned by Windows main, called by the emulation screen-update thread.
// Open/close are outside emulation; frames are forwarded synchronously.
class DaytonaBridgeClient {
    HMODULE module_=nullptr;
    DaytonaBridgeStart start_=nullptr;
    DaytonaBridgePublishDeadline publish_=nullptr;
    DaytonaBridgeSceneEpoch scene_epoch_=nullptr;
    DaytonaBridgeStop stop_=nullptr;
    DaytonaBridgeRequestStop request_stop_=nullptr;
    DaytonaBridgeStatus status_=nullptr;
    DaytonaBridgeInvalidate invalidate_=nullptr;
    DaytonaBridgeProducer<DaytonaSceneMailbox> producer_{DaytonaScenes()};
    template<class T> bool Resolve(const char* name,T& out){
        FARPROC proc=GetProcAddress(module_,name);
        static_assert(sizeof(proc)==sizeof(out));
        std::memcpy(&out,&proc,sizeof(out));return out!=nullptr;
    }
    // The frontend initializes the immutable selected state before handing
    // a callback to the renderer. The callback runs only until Stop joins
    // the worker, before DLL unload and before EXE static destruction.
    static int DAYTONA_BRIDGE_CALL ReadWheel(DaytonaBridgeWheelTelemetry* out) noexcept {
        try{return ReadDaytonaWheelTelemetry(SelectedDaytonaWheel(),out,SelectedWheelState::Clock::time_point::min(),&DaytonaCommittedGear())?1:0;}
        catch(...){return 0;}
    }
    void RegisterWheelReader() noexcept {
        try{
            DaytonaBridgeSetWheelReader set_reader=nullptr;
            if(!Resolve("DaytonaVRSetWheelReader",set_reader))return; // optional additive ABI
            (void)SelectedDaytonaWheel();
            DaytonaCommittedGear().Clear();
            (void)set_reader(&ReadWheel);
        }catch(...){/* optional diagnostic, never disable the game or XR */}
    }
    static bool LoadProfile(DaytonaBridgeCalibration& p){
        wchar_t path[32768]{};
        const DWORD n=GetEnvironmentVariableW(L"DAYTONAVR_PROFILE",path,32768);
        if(!n||n>=32768)return false;
        return ReadDaytonaBridgeCalibration(std::filesystem::path(path),p);
    }
public:
    bool Open(){
        if(module_)return false;
        try{
            wchar_t menu_value[2]{};
            const auto menu_n=GetEnvironmentVariableW(L"DAYTONAVR_MENU_ONLY",menu_value,2);
            const bool menu_only=menu_n==1&&menu_value[0]==L'1';
            if((menu_n&&!menu_only)||(menu_only&&GetEnvironmentVariableW(L"DAYTONAVR_PROFILE",nullptr,0))){
                std::cerr<<"DaytonaVR: conflicting or invalid menu-only configuration; desktop only\n";
                return false;
            }
            DaytonaBridgeCalibration profile{};
            if(!menu_only&&!LoadProfile(profile)){
                if(GetEnvironmentVariableW(L"DAYTONAVR_PROFILE",nullptr,0))
                    std::cerr<<"DaytonaVR: invalid or unreadable camera profile; desktop only\n";
                return false;
            }
            wchar_t exe[32768]{};
            const auto n=GetModuleFileNameW(nullptr,exe,32768);
            if(!n||n>=32768)return false;
            const auto path=std::filesystem::path(exe).parent_path()/L"DaytonaVRRenderer.dll";
            module_=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            if(!module_){
                const auto error=GetLastError();
                std::cerr<<"DaytonaVR: renderer DLL load failed ("<<error<<"); desktop only\n";
                return false;
            }
            if(!Resolve("DaytonaVRStop",stop_)||!Resolve("DaytonaVRStatus",status_)||
               !Resolve("DaytonaVRRequestStop",request_stop_)){
                Close();return false;
            }
            if(menu_only){
                DaytonaBridgeStartMenuOnly start_menu=nullptr;
                if(!Resolve("DaytonaVRStartMenuOnly",start_menu)||start_menu()!=1){
                    std::cerr<<"DaytonaVR: menu-only startup rejected; desktop only\n";
                    Close();return false;
                }
                // Never arm the MAME producer or resolve game publication
                // entrypoints for this explicitly settings-only session.
                // The original game still owns DirectInput; expose only its
                // existing read-only cabinet observations, not a second owner.
                RegisterWheelReader();
                std::cerr<<"DaytonaVR: menu-only XR startup requested; F11, no game projection\n";
                return true;
            }
            if(!Resolve("DaytonaVRStart",start_)||!Resolve("DaytonaVRPublishDeadline",publish_)||
               !Resolve("DaytonaVRSceneEpoch",scene_epoch_)||
               !Resolve("DaytonaVRInvalidate",invalidate_)){
                std::cerr<<"DaytonaVR: renderer ABI missing; desktop only\n";
                Close();return false;
            }
            bool started=false;
            if(DaytonaHasOrigin(profile)){
                DaytonaBridgeStartCalibrated calibrated=nullptr;
                // Never silently fall back to an origin-free camera.
                started=Resolve("DaytonaVRStartCalibrated",calibrated)&&calibrated(&profile)==1;
            }else started=start_(&profile.base)==1;
            if(!started){
                std::cerr<<"DaytonaVR: renderer ABI/profile start rejected; desktop only\n";
                Close();return false;
            }
            RegisterWheelReader();
            producer_.Arm();
            std::cerr<<"DaytonaVR: XR startup requested; waiting for renderer\n";
            return true;
        }catch(...){
            std::cerr<<"DaytonaVR: renderer startup exception; desktop only\n";
            Close();return false;
        }
    }
    // Refresh before collecting expensive geometry/planes, and again at
    // delivery. No capture may cross an XR session or MAME pause boundary.
    uint64_t BeginCapture(){
        if(!producer_.Armed()||!publish_||!status_||!scene_epoch_)return false;
        int status=DAYTONA_BRIDGE_STARTING;
        const auto old_epoch=producer_.Epoch();
        const bool was_active=old_epoch!=0;
        if(!producer_.ObserveSession(status_,scene_epoch_,status)){
            if(!producer_.Armed())
                std::cerr<<"DaytonaVR: renderer stopped or failed ("<<status<<"); desktop continues, scene capture disabled\n";
            else if(was_active)
                std::cerr<<"DaytonaVR: XR session not ready; live capture suspended, desktop continues\n";
            return false;
        }
        if(old_epoch!=producer_.Epoch())
            std::cerr<<"DaytonaVR: renderer ready; live scene producer subscribed (physical XR unverified)\n";
        return producer_.CaptureEpoch();
    }
    bool CheckStaging(uint64_t capture_epoch){
        return status_&&scene_epoch_&&producer_.CheckCapture(capture_epoch,producer_.RemoteEpoch(),status_,scene_epoch_);
    }
    bool Forward(uint64_t frame,bool published_this_update,uint64_t capture_epoch){
        // Always observe transitions, even on partial/no-scene updates.
        if(!BeginCapture()||!published_this_update||!producer_.MatchesCapture(capture_epoch))return false;
        auto& source=DaytonaScenes();
        const auto lease=source.AcquireLease(producer_.Epoch());
        const auto remote=producer_.RemoteEpoch();
        return ExportBridgeLeaseWithDeadline(source,lease,frame,remote,[](){
            LARGE_INTEGER ticks{},frequency{};
            if(!QueryPerformanceFrequency(&frequency)||!QueryPerformanceCounter(&ticks)||
               ticks.QuadPart<=0||frequency.QuadPart<=0)return BridgeClockSample{};
            return BridgeClockSample{static_cast<uint64_t>(ticks.QuadPart),static_cast<uint64_t>(frequency.QuadPart)};
        },publish_,[&](){
            // Observe the original owner twice after expensive conversion.
            // Never subscribe a replacement on behalf of an old frame.
            return producer_.ConfirmCapture(capture_epoch,remote,status_,scene_epoch_);
        },[&](){
            // Revoke on observed loss, never admit a new owner during export.
            // Full status/epoch reconciliation remains at BeginCapture.
            return producer_.CheckCapture(capture_epoch,remote,status_,scene_epoch_);
        });
    }
    // Called by the same MAME owner as Forward, never concurrently with
    // export of a scene. Reset the source epoch and revoke DLL-side leases.
    void InvalidateTimeline(){
        if(producer_.Ended())return;
        producer_.Suspend();
        if(invalidate_)invalidate_();
    }
    // Pause and resume invalidate the DLL snapshot as well as the source
    // epoch. Forward cannot admit even a paused MAME redraw as a new scene.
    void SetPaused(bool paused){
        if(producer_.SetPaused(paused)&&invalidate_)invalidate_();
    }
    // Terminal admission revoke at the actual emulation exit notifier.
    // Cancel both calibrated and menu-only XR without joining here. The
    // frontend scope remains the sole owner of DLL join and unload.
    void EndMachine(){
        producer_.EndMachine();
        // A menu-only Open does not arm/reset the producer. Always relay
        // cancellation to the currently loaded worker, even on a reused client.
        if(request_stop_)request_stop_();
    }
    void Close(){
        producer_.Stop();
        if(stop_)stop_();
        if(module_)FreeLibrary(module_);
        module_=nullptr;start_=nullptr;publish_=nullptr;stop_=nullptr;request_stop_=nullptr;status_=nullptr;invalidate_=nullptr;scene_epoch_=nullptr;
    }
};
inline DaytonaBridgeClient& DaytonaBridge(){static DaytonaBridgeClient c;return c;}
class DaytonaBridgeScope {
public:
    explicit DaytonaBridgeScope(bool enable){if(enable)DaytonaBridge().Open();}
    ~DaytonaBridgeScope(){DaytonaBridge().Close();}
    DaytonaBridgeScope(const DaytonaBridgeScope&)=delete;
    DaytonaBridgeScope& operator=(const DaytonaBridgeScope&)=delete;
};
}
#endif
