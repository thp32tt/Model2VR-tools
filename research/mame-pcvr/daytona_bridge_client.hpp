// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_convert.hpp"
#include "daytona_bridge_producer.hpp"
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
    DaytonaBridgePublish publish_=nullptr;
    DaytonaBridgeStop stop_=nullptr;
    DaytonaBridgeStatus status_=nullptr;
    DaytonaBridgeProducer<DaytonaSceneMailbox> producer_{DaytonaScenes()};
    template<class T> bool Resolve(const char* name,T& out){
        FARPROC proc=GetProcAddress(module_,name);
        static_assert(sizeof(proc)==sizeof(out));
        std::memcpy(&out,&proc,sizeof(out));return out!=nullptr;
    }
    static bool LoadProfile(DaytonaBridgeProfile& p){
        wchar_t path[32768]{};
        const DWORD n=GetEnvironmentVariableW(L"DAYTONAVR_PROFILE",path,32768);
        if(!n||n>=32768)return false;
        std::ifstream f{std::filesystem::path(path)};
        f.imbue(std::locale::classic());
        p.size=sizeof(p);p.version=DAYTONA_BRIDGE_VERSION;
        if(!(f>>p.window))return false;
        for(auto& v:p.viewport)if(!(f>>v))return false;
        for(auto& v:p.center)if(!(f>>v))return false;
        for(auto& v:p.focus)if(!(f>>v))return false;
        for(auto& v:p.axes)if(!(f>>v))return false;
        if(!(f>>p.units_per_m>>p.near_m>>p.far_m))return false;
        f>>std::ws;return f.eof();
    }
public:
    bool Open(){
        if(module_)return false;
        try{
            DaytonaBridgeProfile profile{};
            if(!LoadProfile(profile)){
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
            if(!Resolve("DaytonaVRStart",start_)||!Resolve("DaytonaVRPublish",publish_)||
               !Resolve("DaytonaVRStop",stop_)||!Resolve("DaytonaVRStatus",status_)||start_(&profile)!=1){
                std::cerr<<"DaytonaVR: renderer ABI/profile start rejected; desktop only\n";
                Close();return false;
            }
            producer_.Arm();
            std::cerr<<"DaytonaVR: XR startup requested; waiting for renderer\n";
            return true;
        }catch(...){
            std::cerr<<"DaytonaVR: renderer startup exception; desktop only\n";
            Close();return false;
        }
    }
    bool Forward(uint64_t frame){
        if(!producer_.Armed()||!publish_||!status_)return false;
        const int status=status_();
        const bool was_active=producer_.Epoch()!=0;
        if(!producer_.Admit(status)){
            if(!producer_.Armed())
                std::cerr<<"DaytonaVR: renderer stopped or failed ("<<status<<"); desktop continues, scene capture disabled\n";
            return false;
        }
        if(!was_active)
            std::cerr<<"DaytonaVR: renderer ready; live scene producer subscribed (physical XR unverified)\n";
        auto snapshot=DaytonaScenes().Acquire(producer_.Epoch());
        return snapshot&&snapshot->frame==frame&&ExportBridgeFrame(*snapshot,publish_);
    }
    void Close(){
        producer_.Stop();
        if(stop_)stop_();
        if(module_)FreeLibrary(module_);
        module_=nullptr;start_=nullptr;publish_=nullptr;stop_=nullptr;status_=nullptr;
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
