// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string_view>
#include <string>
#include "daytona_vr_menu.hpp"
namespace model2vr_mame {
enum class DaytonaSettingsKind {Missing,Valid,Invalid};
struct DaytonaSettingsRead {
    DaytonaSettingsKind kind=DaytonaSettingsKind::Invalid;
    bool flat=false,crlf=false;
    DaytonaFlatLayers layers=DaytonaFlatLayers::Both;
    bool v2=false;
    DaytonaMenuSize size=DaytonaMenuSize::Standard;
    bool v3=false;
    DaytonaForegroundOpacity opacity=DaytonaForegroundOpacity::Full;
    bool v4=false;
    bool operator==(const DaytonaSettingsRead& other) const noexcept {
        return kind==other.kind&&flat==other.flat&&crlf==other.crlf&&layers==other.layers&&v2==other.v2&&size==other.size&&v3==other.v3&&opacity==other.opacity&&v4==other.v4;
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
// V3 adds only a bounded compositor size; it does not admit camera or force data.
inline constexpr std::string_view DaytonaSettingsSizeLine(DaytonaMenuSize size,bool crlf) noexcept {
    switch(size){
    case DaytonaMenuSize::Standard:return crlf?"menu_size=standard\r\n":"menu_size=standard\n";
    case DaytonaMenuSize::Large:return crlf?"menu_size=large\r\n":"menu_size=large\n";
    case DaytonaMenuSize::Compact:return crlf?"menu_size=compact\r\n":"menu_size=compact\n";
    }
    return {};
}
inline std::string EncodeDaytonaSettings3(bool flat,DaytonaFlatLayers layers,DaytonaMenuSize size,bool crlf=false){
    const auto base=EncodeDaytonaSettings(flat,layers,true,crlf);
    const auto suffix=DaytonaSettingsSizeLine(size,crlf);
    if(base.empty()||suffix.empty())return {};
    std::string out=crlf?"M2VRSETTINGS3\r\n":"M2VRSETTINGS3\n";
    out+=base.substr(base.find('\n')+1);out+=suffix;return out;
}
inline constexpr std::string_view DaytonaSettingsOpacityLine(DaytonaForegroundOpacity opacity,bool crlf) noexcept {
    switch(opacity){
    case DaytonaForegroundOpacity::Full:return crlf?"fg_opacity=100\r\n":"fg_opacity=100\n";
    case DaytonaForegroundOpacity::Half:return crlf?"fg_opacity=50\r\n":"fg_opacity=50\n";
    case DaytonaForegroundOpacity::Quarter:return crlf?"fg_opacity=25\r\n":"fg_opacity=25\n";
    }
    return {};
}
inline std::string EncodeDaytonaSettings4(bool flat,DaytonaFlatLayers layers,DaytonaMenuSize size,
    DaytonaForegroundOpacity opacity,bool crlf=false){
    const auto base=EncodeDaytonaSettings3(flat,layers,size,crlf);
    const auto suffix=DaytonaSettingsOpacityLine(opacity,crlf);
    if(base.empty()||suffix.empty())return {};
    std::string out=crlf?"M2VRSETTINGS4\r\n":"M2VRSETTINGS4\n";
    out+=base.substr(base.find('\n')+1);out+=suffix;return out;
}
inline DaytonaSettingsRead ParseDaytonaSettings(std::string_view s) noexcept {
    for(bool flat:{false,true})for(bool crlf:{false,true}){
        if(s==EncodeDaytonaSettings(flat,DaytonaFlatLayers::Both,false,crlf))
            return {DaytonaSettingsKind::Valid,flat,crlf};
        for(auto layers:{DaytonaFlatLayers::Both,DaytonaFlatLayers::Foreground,DaytonaFlatLayers::Background}){
            const auto v2=EncodeDaytonaSettings(flat,layers,true,crlf);
            if(s==v2)return {DaytonaSettingsKind::Valid,flat,crlf,layers,true};
            const std::string_view header3=crlf?"M2VRSETTINGS3\r\n":"M2VRSETTINGS3\n";
            const std::string_view header4=crlf?"M2VRSETTINGS4\r\n":"M2VRSETTINGS4\n";
            const bool v4=s.substr(0,header4.size())==header4;
            const auto header=v4?header4:header3;
            const auto body=v2.substr(v2.find('\n')+1);
            if(s.substr(0,header.size())!=header)continue;
            const auto rest=s.substr(header.size());
            if(rest.substr(0,body.size())!=body)continue;
            const auto tail=rest.substr(body.size());
            for(auto size:{DaytonaMenuSize::Standard,DaytonaMenuSize::Large,DaytonaMenuSize::Compact}){
                const auto size_line=DaytonaSettingsSizeLine(size,crlf);
                if(!v4&&tail==size_line)return {DaytonaSettingsKind::Valid,flat,crlf,layers,false,size,true};
                if(v4&&tail.substr(0,size_line.size())==size_line)
                    for(auto opacity:{DaytonaForegroundOpacity::Full,DaytonaForegroundOpacity::Half,DaytonaForegroundOpacity::Quarter})
                        if(tail.substr(size_line.size())==DaytonaSettingsOpacityLine(opacity,crlf))
                            return {DaytonaSettingsKind::Valid,flat,crlf,layers,false,size,false,opacity,true};
            }
        }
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
    // File identity and last-write stamp from the same handle as the
    // admitted bytes. Identical settings in a replacement file are still
    // an external edit, not permission to overwrite the replacement.
    struct FileStamp {
        DWORD volume=0,index_high=0,index_low=0,write_high=0,write_low=0;
        bool operator==(const FileStamp& other)const noexcept {
            return volume==other.volume&&index_high==other.index_high&&index_low==other.index_low&&
                write_high==other.write_high&&write_low==other.write_low;
        }
    } stamp_{};
    static DaytonaSettingsRead Read(const std::filesystem::path& p,FileStamp& stamp){
        stamp={};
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
        const auto parsed=ParseDaytonaSettings(std::string_view(data.data(),static_cast<std::size_t>(n)));
        if(parsed.kind==DaytonaSettingsKind::Valid)
            stamp={info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow,
                info.ftLastWriteTime.dwHighDateTime,info.ftLastWriteTime.dwLowDateTime};
        return parsed;
    }
public:
    explicit DaytonaVrSettingsStore(std::filesystem::path path={}):path_(std::move(path)){
        if(!path_.empty())try{
            // MAME and the XR worker share a process working directory.
            // Resolve a relative setting once, not again on every F11 save.
            // A later cwd change must never redirect the admitted store.
            if(!path_.is_absolute()){
                auto absolute=std::filesystem::absolute(path_);
                if(!absolute.is_absolute())return;
                path_=std::move(absolute);
            }
            state_=Read(path_,stamp_);
        }catch(...){state_={};}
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
    DaytonaMenuSize MenuSize()const noexcept{return state_.kind==DaytonaSettingsKind::Valid?state_.size:DaytonaMenuSize::Standard;}
    DaytonaForegroundOpacity ForegroundOpacity()const noexcept{return state_.kind==DaytonaSettingsKind::Valid?state_.opacity:DaytonaForegroundOpacity::Full;}
    bool Save(bool flat,DaytonaFlatLayers layers=DaytonaFlatLayers::Both,DaytonaMenuSize size=DaytonaMenuSize::Standard,
        DaytonaForegroundOpacity opacity=DaytonaForegroundOpacity::Full) noexcept {
        try{
            if(!Enabled()||!DaytonaValidOpacity(opacity)||!DaytonaValidMenuSize(size)||
               (layers!=DaytonaFlatLayers::Both&&layers!=DaytonaFlatLayers::Foreground&&layers!=DaytonaFlatLayers::Background))return false;
            FileStamp current_stamp;
            const auto now=Read(path_,current_stamp);
            if(!(now==state_)||!(current_stamp==stamp_)){state_={};return false;}
            if(now.kind==DaytonaSettingsKind::Valid&&now.flat==flat&&now.layers==layers&&now.size==size&&now.opacity==opacity)return true;
            const bool v4=now.v4||opacity!=DaytonaForegroundOpacity::Full;
            const bool v3=!v4&&(now.v3||size!=DaytonaMenuSize::Standard);
            const bool v2=!v4&&!v3&&(now.v2||layers!=DaytonaFlatLayers::Both);
            // Preserve the admitted file's line-ending style across updates
            // and version upgrades. A newly created file still uses LF.
            const auto data=v4?EncodeDaytonaSettings4(flat,layers,size,opacity,now.crlf):
                v3?EncodeDaytonaSettings3(flat,layers,size,now.crlf):std::string(EncodeDaytonaSettings(flat,layers,v2,now.crlf));
            if(data.empty())return false;
            std::filesystem::path temp;
            // Own only our successfully created temporary file. Clean it
            // even if a later read/path operation throws before replacement.
            struct TempCleanup {
                const std::filesystem::path& path;
                bool active=false;
                ~TempCleanup(){if(active)DeleteFileW(path.c_str());}
            } cleanup{temp};
            HANDLE file=INVALID_HANDLE_VALUE;
            const auto prefix=L".tmp."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L".";
            for(unsigned attempt=0;attempt<8;++attempt){
                temp=path_;temp+=prefix+std::to_wstring(attempt);
                file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(file!=INVALID_HANDLE_VALUE)break;
                const auto error=GetLastError();if(error!=ERROR_FILE_EXISTS&&error!=ERROR_ALREADY_EXISTS)return false;
            }
            if(file==INVALID_HANDLE_VALUE)return false;
            cleanup.active=true;
            DWORD written=0;
            const auto bytes=static_cast<DWORD>(data.size());
            const bool flushed=WriteFile(file,data.data(),bytes,&written,nullptr)&&written==bytes&&FlushFileBuffers(file);
            const bool closed=CloseHandle(file)!=0;
            const DWORD flags=MOVEFILE_WRITE_THROUGH|(now.kind==DaytonaSettingsKind::Valid?MOVEFILE_REPLACE_EXISTING:0);
            if(!flushed||!closed)return false;
            // Recheck exact admitted encoding after the temporary file is durable.
            // Windows path replacement is not compare-and-swap: a noncooperating
            // writer can still race the final move. Never claim a cross-process lock.
            FileStamp temp_stamp,final_stamp;
            const auto expected=ParseDaytonaSettings(data);
            if(expected.kind!=DaytonaSettingsKind::Valid||!(Read(temp,temp_stamp)==expected))return false;
            if(!(Read(path_,final_stamp)==now)||!(final_stamp==current_stamp)){
                state_={};return false;
            }
            if(!MoveFileExW(temp.c_str(),path_.c_str(),flags))return false;
            cleanup.active=false;
            // Adopt only the file we actually moved. Detect replacement or
            // mutation before readback; Windows rename is still not a CAS.
            const auto saved=Read(path_,final_stamp);
            if(!(saved==expected)||!(final_stamp==temp_stamp)){state_={};return false;}
            state_=saved;stamp_=final_stamp;return true;
        }catch(...){return false;}
    }
};
}
#endif
