// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string_view>
namespace model2vr_mame {
enum class DaytonaSettingsKind {Missing,Valid,Invalid};
struct DaytonaSettingsRead {DaytonaSettingsKind kind=DaytonaSettingsKind::Invalid;bool flat=false;};
inline std::string_view EncodeDaytonaSettings(bool flat) noexcept {
    return flat?"M2VRSETTINGS1\nflat_tiles=1\n":"M2VRSETTINGS1\nflat_tiles=0\n";
}
inline DaytonaSettingsRead ParseDaytonaSettings(std::string_view s) noexcept {
    if(s==EncodeDaytonaSettings(false)||s=="M2VRSETTINGS1\r\nflat_tiles=0\r\n")return {DaytonaSettingsKind::Valid,false};
    if(s==EncodeDaytonaSettings(true)||s=="M2VRSETTINGS1\r\nflat_tiles=1\r\n")return {DaytonaSettingsKind::Valid,true};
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
        const auto attrs=GetFileAttributesW(p.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES){
            return GetLastError()==ERROR_FILE_NOT_FOUND?DaytonaSettingsRead{DaytonaSettingsKind::Missing,false}:DaytonaSettingsRead{};
        }
        if(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))return {};
        std::ifstream in(p,std::ios::binary);std::array<char,129> data{};
        in.read(data.data(),static_cast<std::streamsize>(data.size()));
        const auto n=in.gcount();
        if(!in.eof()||in.bad()||n<=0||n>=static_cast<std::streamsize>(data.size()))return {};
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
    bool Save(bool flat) noexcept {
        try{
            if(!Enabled())return false;
            const auto now=Read(path_);
            if(now.kind!=state_.kind||now.flat!=state_.flat){state_={};return false;}
            if(now.kind==DaytonaSettingsKind::Valid&&now.flat==flat)return true;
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
            const auto data=EncodeDaytonaSettings(flat);DWORD written=0;
            const auto size=static_cast<DWORD>(data.size());
            const bool flushed=WriteFile(file,data.data(),size,&written,nullptr)&&written==size&&FlushFileBuffers(file);
            const bool closed=CloseHandle(file)!=0;
            const DWORD flags=MOVEFILE_WRITE_THROUGH|(now.kind==DaytonaSettingsKind::Valid?MOVEFILE_REPLACE_EXISTING:0);
            if(!flushed||!closed||!MoveFileExW(temp.c_str(),path_.c_str(),flags)){
                DeleteFileW(temp.c_str());return false;
            }
            state_={DaytonaSettingsKind::Valid,flat};return true;
        }catch(...){return false;}
    }
};
}
#endif
