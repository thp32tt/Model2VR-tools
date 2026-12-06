// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string_view>
#include "daytona_vr_menu.hpp"
namespace model2vr_mame {
enum class DaytonaSettingsKind {Missing,Valid,Invalid};
struct DaytonaSettingsRead {
    DaytonaSettingsKind kind=DaytonaSettingsKind::Invalid;
    bool flat=false,crlf=false;
    DaytonaFlatLayers layers=DaytonaFlatLayers::Both;
    bool v2=false;
    bool operator==(const DaytonaSettingsRead& other) const noexcept {
        return kind==other.kind&&flat==other.flat&&crlf==other.crlf&&layers==other.layers&&v2==other.v2;
    }
};
// Preserve the original V1 encoding when no layer preference is present.
// V2 is explicit, bounded and has no camera/force configuration fields.
inline std::string_view EncodeDaytonaSettings(bool flat,DaytonaFlatLayers layers=DaytonaFlatLayers::Both,
    bool v2=false,bool crlf=false) noexcept {
    if(layers==DaytonaFlatLayers::Both&&!v2){
        if(crlf)return flat?"M2VRSETTINGS1\r\nflat_tiles=1\r\n":"M2VRSETTINGS1\r\nflat_tiles=0\r\n";
        return flat?"M2VRSETTINGS1\nflat_tiles=1\n":"M2VRSETTINGS1\nflat_tiles=0\n";
    }
    if(layers==DaytonaFlatLayers::Both){
        if(crlf)return flat?"M2VRSETTINGS2\r\nflat_tiles=1\r\nlayers=both\r\n":"M2VRSETTINGS2\r\nflat_tiles=0\r\nlayers=both\r\n";
        return flat?"M2VRSETTINGS2\nflat_tiles=1\nlayers=both\n":"M2VRSETTINGS2\nflat_tiles=0\nlayers=both\n";
    }
    if(layers==DaytonaFlatLayers::Foreground){
        if(crlf)return flat?"M2VRSETTINGS2\r\nflat_tiles=1\r\nlayers=foreground\r\n":"M2VRSETTINGS2\r\nflat_tiles=0\r\nlayers=foreground\r\n";
        return flat?"M2VRSETTINGS2\nflat_tiles=1\nlayers=foreground\n":"M2VRSETTINGS2\nflat_tiles=0\nlayers=foreground\n";
    }
    if(layers==DaytonaFlatLayers::Background){
        if(crlf)return flat?"M2VRSETTINGS2\r\nflat_tiles=1\r\nlayers=background\r\n":"M2VRSETTINGS2\r\nflat_tiles=0\r\nlayers=background\r\n";
        return flat?"M2VRSETTINGS2\nflat_tiles=1\nlayers=background\n":"M2VRSETTINGS2\nflat_tiles=0\nlayers=background\n";
    }
    return {};
}
inline DaytonaSettingsRead ParseDaytonaSettings(std::string_view s) noexcept {
    for(bool flat:{false,true})for(bool crlf:{false,true}){
        if(s==EncodeDaytonaSettings(flat,DaytonaFlatLayers::Both,false,crlf))
            return {DaytonaSettingsKind::Valid,flat,crlf};
        for(auto layers:{DaytonaFlatLayers::Both,DaytonaFlatLayers::Foreground,DaytonaFlatLayers::Background})
            if(s==EncodeDaytonaSettings(flat,layers,true,crlf))
                return {DaytonaSettingsKind::Valid,flat,crlf,layers,true};
    }
    return {};
}
}
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
namespace model2vr_mame {
// Explicit local settings file, owned only by the XR thread. A malformed or
// externally changed file is never intentionally replaced. No camera or FFB
// settings are admitted by this version. Missing file defaults to HUD off.
class DaytonaVrSettingsStore {
    std::filesystem::path path_;
    DaytonaSettingsRead state_{};
    static DaytonaSettingsRead Read(const std::filesystem::path& p){
        // Inspect and read the same opened file, not an attribute check followed
        // by a second path lookup. Deny concurrent writes/deletes during read.
        const HANDLE file=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE)
            return GetLastError()==ERROR_FILE_NOT_FOUND?DaytonaSettingsRead{DaytonaSettingsKind::Missing,false}:DaytonaSettingsRead{};
        struct CloseRead {HANDLE file;~CloseRead(){CloseHandle(file);}} guard{file};
        BY_HANDLE_FILE_INFORMATION info{};
        if(GetFileType(file)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file,&info)||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||
           info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>128)return {};
        std::array<char,128> data{};DWORD n=0;
        if(!ReadFile(file,data.data(),info.nFileSizeLow,&n,nullptr)||n!=info.nFileSizeLow)return {};
        return ParseDaytonaSettings(std::string_view(data.data(),static_cast<std::size_t>(n)));
    }
public:
    explicit DaytonaVrSettingsStore(std::filesystem::path path={}):path_(std::move(path)){
        if(!path_.empty())try{state_=Read(path_);}catch(...){state_={};}
    }
    static DaytonaVrSettingsStore FromEnvironment(){
        wchar_t path[32768]{};const auto n=GetEnvironmentVariableW(L"DAYTONAVR_SETTINGS",path,32768);
        if(!n||n>=32768)return DaytonaVrSettingsStore{};
        return DaytonaVrSettingsStore(std::filesystem::path(path));
    }
    bool Explicit()const noexcept{return !path_.empty();}
    bool Enabled()const noexcept{return Explicit()&&state_.kind!=DaytonaSettingsKind::Invalid;}
    bool FlatTiles()const noexcept{return state_.kind==DaytonaSettingsKind::Valid&&state_.flat;}
    DaytonaFlatLayers FlatLayers()const noexcept{return state_.kind==DaytonaSettingsKind::Valid?state_.layers:DaytonaFlatLayers::Both;}
    bool Save(bool flat,DaytonaFlatLayers layers=DaytonaFlatLayers::Both) noexcept {
        try{
            if(!Enabled())return false;
            const auto now=Read(path_);
            if(!(now==state_)){state_={};return false;}
            if(now.kind==DaytonaSettingsKind::Valid&&now.flat==flat&&now.layers==layers)return true;
            const bool v2=now.v2||layers!=DaytonaFlatLayers::Both;
            const auto data=EncodeDaytonaSettings(flat,layers,v2);
            if(data.empty())return false;
            std::filesystem::path temp;
            HANDLE file=INVALID_HANDLE_VALUE;
            const auto prefix=L".tmp."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L".";
            for(unsigned attempt=0;attempt<8;++attempt){
                temp=path_;temp+=prefix+std::to_wstring(attempt);
                file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(file!=INVALID_HANDLE_VALUE)break;
                const auto error=GetLastError();if(error!=ERROR_FILE_EXISTS&&error!=ERROR_ALREADY_EXISTS)return false;
            }
            if(file==INVALID_HANDLE_VALUE)return false;
            DWORD written=0;
            const auto size=static_cast<DWORD>(data.size());
            const bool flushed=WriteFile(file,data.data(),size,&written,nullptr)&&written==size&&FlushFileBuffers(file);
            const bool closed=CloseHandle(file)!=0;
            const DWORD flags=MOVEFILE_WRITE_THROUGH|(now.kind==DaytonaSettingsKind::Valid?MOVEFILE_REPLACE_EXISTING:0);
            if(!flushed||!closed){DeleteFileW(temp.c_str());return false;}
            // Recheck exact admitted encoding after the temporary file is durable.
            // Windows path replacement is not compare-and-swap: a noncooperating
            // writer can still race the final move. Never claim a cross-process lock.
            if(!(Read(path_)==now)){
                state_={};DeleteFileW(temp.c_str());return false;
            }
            if(!MoveFileExW(temp.c_str(),path_.c_str(),flags)){
                DeleteFileW(temp.c_str());return false;
            }
            state_={DaytonaSettingsKind::Valid,flat,false,layers,v2};return true;
        }catch(...){return false;}
    }
};
}
#endif
