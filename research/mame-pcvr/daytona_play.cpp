// SPDX-License-Identifier: GPL-2.0-or-later
// Windows player for the local, user-owned ROM directory. No shell script
// interpreter, download, input inference or physical force actuation.
#include "daytona_play.hpp"
#include "daytona_play_evidence.hpp"
#include "daytona_selected_wheel.hpp"
#include "daytona_view_profile.hpp"
#include <bcrypt.h>
#include <filesystem>
#include <cwchar>
#include <memory>
#include <sstream>
#include <utility>

using namespace daytona_play;
namespace fs=std::filesystem;
namespace {
void require(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
class Handle {
    HANDLE value=INVALID_HANDLE_VALUE;
public:
    Handle()=default;
    explicit Handle(HANDLE h):value(h){}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    Handle(Handle&& h) noexcept:value(std::exchange(h.value,INVALID_HANDLE_VALUE)){}
    ~Handle(){close();}
    void close(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=INVALID_HANDLE_VALUE;}
    HANDLE get()const{return value;}
};
Handle lockFile(const fs::path& path){
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    require(file.get()!=INVALID_HANDLE_VALUE&&GetFileType(file.get())==FILE_TYPE_DISK&&
            GetFileInformationByHandle(file.get(),&info)&&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)),
            "Missing, busy or invalid local file: "+path.filename().string());
    return file;
}
std::string textFile(const fs::path& path,std::size_t max){
    auto file=lockFile(path);std::string data(max+1,'\0');DWORD n=0;
    require(ReadFile(file.get(),data.data(),static_cast<DWORD>(data.size()),&n,nullptr)&&n<=max,
            "Cannot read local text file, or size limit exceeded.");
    data.resize(n);
    while(!data.empty()&&(data.back()=='\r'||data.back()=='\n'))data.pop_back();
    return data;
}
std::string sha256(HANDLE file){
    struct Algorithm {
        BCRYPT_ALG_HANDLE h=nullptr;
        ~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}
    } alg;
    struct Hash {
        BCRYPT_HASH_HANDLE h=nullptr;
        ~Hash(){if(h)BCryptDestroyHash(h);}
    } hash;
    require(BCryptOpenAlgorithmProvider(&alg.h,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&
        BCryptCreateHash(alg.h,&hash.h,nullptr,0,nullptr,0,0)>=0,"Cannot open SHA-256.");
    std::array<unsigned char,65536> data{};DWORD n=0;
    for(;;){
        require(ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&n,nullptr)!=0,"Package read failed.");
        if(!n)break;
        require(BCryptHashData(hash.h,data.data(),n,0)>=0,"Package hash failed.");
    }
    std::array<unsigned char,32> digest{};
    require(BCryptFinishHash(hash.h,digest.data(),static_cast<ULONG>(digest.size()),0)>=0,"Cannot finalize SHA-256.");
    std::string out;const char* hex="0123456789abcdef";
    for(auto b:digest){out+=hex[b>>4];out+=hex[b&15];}
    return out;
}
void environment(const wchar_t* key,const wchar_t* value){
    if(!SetEnvironmentVariableW(key,value)&&!(value==nullptr&&GetLastError()==ERROR_ENVVAR_NOT_FOUND))
        throw std::runtime_error("Cannot isolate the game process environment.");
}

class Output {
    std::unique_ptr<std::FILE,decltype(&std::fclose)> file{nullptr,&std::fclose};
    std::size_t remaining=16*1024*1024;
public:
    void enable(const fs::path& folder){
        const auto name=folder/"game-verbose.log";
        file.reset(model2vr_mame::DaytonaOpenNewPath(name.c_str(),true));
        require(bool(file),"Cannot create debug log. Try a writable folder or leave logging off.");
        std::cout<<"Debug log: "<<folder.filename().string()<<"/game-verbose.log"<<" (may contain local paths and device identifiers)\n";
    }
    void write(std::string_view s){
        std::cout.write(s.data(),static_cast<std::streamsize>(s.size()));std::cout.flush();
        if(!file)return;
        const auto amount=std::min(remaining,s.size());
        const bool ok=std::fwrite(s.data(),1,amount,file.get())==amount&&std::fflush(file.get())==0;
        remaining-=amount;
        if(!ok||s.size()!=amount){
            file.reset();std::cerr<<"Debug log truncated (write error or 16 MiB limit); game continues.\n";
        }
    }
};
struct Display {
    std::wstring device;
    Mode desktop{};
    std::vector<Mode> modes;
    Display(){
        DISPLAY_DEVICEW d{};d.cb=sizeof(d);
        for(DWORD i=0;i<128&&EnumDisplayDevicesW(nullptr,i,&d,0);++i){
            if((d.StateFlags&DISPLAY_DEVICE_PRIMARY_DEVICE)&&(d.StateFlags&DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)){
                device=d.DeviceName;break;
            }
        }
        if(device.empty())return;
        // Only an OS display identifier, never text from the user or an INI file.
        static constexpr wchar_t prefix[]=L"\\\\.\\DISPLAY";
        constexpr auto n=std::size(prefix)-1;
        if(device.size()<=n||device.compare(0,n,prefix)!=0||
           !std::all_of(device.begin()+n,device.end(),[](wchar_t c){return c>=L'0'&&c<=L'9';})){
            // A virtual/offline desktop cannot select an exclusive size; do
            // not block an unrelated OpenXR request on a mirror identifier.
            device.clear();return;
        }
        desktop=current();
        DEVMODEW dm{};dm.dmSize=sizeof(dm);
        for(DWORD i=0;i<32768&&EnumDisplaySettingsW(device.c_str(),i,&dm);++i){
            if(dm.dmBitsPerPel==32&&!(dm.dmDisplayFlags&DM_INTERLACED))
                modes.push_back({dm.dmPelsWidth,dm.dmPelsHeight,dm.dmDisplayFrequency});
        }
    }
    Mode current() const{
        DEVMODEW dm{};dm.dmSize=sizeof(dm);
        if(device.empty()||!EnumDisplaySettingsW(device.c_str(),ENUM_CURRENT_SETTINGS,&dm))return {};
        return {dm.dmPelsWidth,dm.dmPelsHeight,dm.dmDisplayFrequency};
    }
};
struct WindowProbe {
    DWORD pid;unsigned width=0,height=0;
    static BOOL CALLBACK find(HWND window,LPARAM param){
        auto& p=*reinterpret_cast<WindowProbe*>(param);DWORD owner=0;GetWindowThreadProcessId(window,&owner);
        if(owner!=p.pid||!IsWindowVisible(window)||IsIconic(window))return TRUE;
        wchar_t name[32]{};RECT rect{};
        if(!GetClassNameW(window,name,static_cast<int>(std::size(name)))||std::wcscmp(name,L"MAME")||
           !GetClientRect(window,&rect)||rect.right<=0||rect.bottom<=0)return TRUE;
        p.width=static_cast<unsigned>(rect.right);p.height=static_cast<unsigned>(rect.bottom);return FALSE;
    }
};
class WindowsHost {
    fs::path root;
    const Display& screen;
    std::vector<Handle> locks;
    std::string revision;
    fs::path folder;
    Output log;
public:
    WindowsHost(const fs::path& folder,const Display& display):root(folder),screen(display){}
    void verify(){
        std::cout<<"Checking package hashes (not a signature)...\n"<<std::flush;
        auto files=parseManifest(textFile("SHA256.txt",65536));
        for(const auto& entry:files){
            auto file=lockFile(entry.first);
            require(sha256(file.get())==entry.second,"Package hash mismatch: "+entry.first);
            locks.push_back(std::move(file));
        }
        for(const auto& f:fs::directory_iterator(root)){
            const auto ext=f.path().extension().wstring();
            if(!_wcsicmp(ext.c_str(),L".exe")||!_wcsicmp(ext.c_str(),L".dll"))
                require(files.count(lowercase(f.path().filename().string()))!=0,"Unlisted binary in game directory.");
        }
        revision=textFile("integration-revision.txt",128);
        require(revision.size()==40&&std::all_of(revision.begin(),revision.end(),ishex),"Invalid integration SHA.");
    }
    void clearEnvironment(){
        // Only modifies this launcher's inherited environment, not system settings.
        for(auto key:{L"DAYTONAVR_PROFILE",L"DAYTONAVR_MENU_ONLY",L"DAYTONAVR_SETTINGS",L"DAYTONAVR_WHEEL_PROFILE",
            L"DAYTONAVR_INPUT_PROFILE",L"DAYTONAVR_PRECLIP",L"DAYTONAVR_WHEEL_PROBE",L"DAYTONAVR_WHEEL_PROBE_ID",
            L"MODEL2VR_DAYTONA_CAMERA_TRACE",L"MODEL2VR_DAYTONA_CAMERA_START_SECONDS",L"MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES",
            L"MODEL2VR_DAYTONA_RIG_STILL",
            L"MODEL2VR_DAYTONA_DRIVE_TIMELINE",L"MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS",
            L"MODEL2VR_DAYTONA_DRIVE_IO_TRACE",L"MODEL2VR_DAYTONA_DRIVE_BUS_TRACE",L"MODEL2VR_DAYTONA_CABINET_TRACE",
            L"MODEL2VR_MAME_DRIVE_TRACE",L"MODEL2VR_MAME_SCENE_TRACE"})environment(key,nullptr);
    }
    void setLog(bool enabled){
        if(enabled){
            folder=root/("daytona-play-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
            require(fs::create_directory(folder),"Cannot create local debug folder. Turn logging off or use a writable folder.");
            log.enable(folder);
        }
        log.write("Verified local package "+revision+"; motor output OFF.\n");
    }
    void validateCamera(){
        require(fs::is_regular_file("camera-profile.txt"),
                "VR needs a calibrated camera-profile.txt. No guessed defaults; choose D to play 2D.");
        locks.push_back(lockFile("camera-profile.txt"));
        DaytonaBridgeCalibration calibration{};
        require(model2vr_mame::ReadDaytonaBridgeCalibration("camera-profile.txt",calibration),
                "Invalid camera-profile.txt. VR needs an independently calibrated profile.");
    }
    void validateWheel(){
        locks.push_back(lockFile("selected-wheel.txt"));
        require(model2vr_mame::SelectedWheelProfile::Read("selected-wheel.txt").mode==model2vr_mame::SelectedWheelMode::Explicit,
                "Invalid selected-wheel.txt. Use a calibrated, explicitly selected device.");
    }
    void enableCamera(){environment(L"DAYTONAVR_PROFILE",(root/L"camera-profile.txt").c_str());}
    void enableWheel(){environment(L"DAYTONAVR_WHEEL_PROFILE",(root/L"selected-wheel.txt").c_str());}
    void enableTelemetry(const Choice& c){
        require(c.log&&!folder.empty(),"Missing opt-in local diagnostics directory.");
        environment(L"MODEL2VR_DAYTONA_CAMERA_TRACE",(folder/L"camera.tsv").c_str());
        environment(L"MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES",L"60");
        if(!c.vr){
            environment(L"MODEL2VR_DAYTONA_RIG_STILL",(folder/L"camera-witness.bmp").c_str());
            log.write("Optional 2D proof: reach the desired view, then press the normal Snapshot key (default F12) once. Witness kept locally.\n");
        }
        environment(L"MODEL2VR_DAYTONA_DRIVE_TIMELINE",(folder/L"drive-timeline.tsv").c_str());
        // Never infer a device from its position. The native probe uses the
        // selected profile's exact ID. Its sample cap does not end the game.
        if(c.wheel)environment(L"DAYTONAVR_WHEEL_PROBE",(folder/L"wheel.tsv").c_str());
        log.write(c.wheel?"Local traces requested: camera, drive, selected wheel; no force.\n":
                          "Local traces requested: camera, drive; no selected device, no force.\n");
    }
    int run(const std::vector<std::string>& args,bool audit,const Choice& c){
        require(fs::is_directory("roms"),"Put your original ROM ZIPs in the roms folder beside 00-PLAY-DAYTONA.bat.");
        std::wstring command=L"DaytonaVR.exe";
        for(const auto& token:args){command+=L' ';command.append(token.begin(),token.end());}
        if(!audit){
            if(!screen.device.empty())command+=L" -screen "+screen.device;
            log.write(std::string("Play: ")+(c.vr?"VR: active OpenXR recommendations, mirror window cap 1280x720":
                "2D requested="+(c.exclusive?c.exclusive->name():"desktop "+screen.desktop.name()))+
                (c.wheel?"; input=selected\n":"; input=standard\n"));
        }else log.write("Checking local ROM set...\n");

        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
        HANDLE r=nullptr,w=nullptr;
        require(CreatePipe(&r,&w,&sa,65536)!=0,"Cannot open game output pipe.");
        Handle read(r),write(w);
        require(SetHandleInformation(r,HANDLE_FLAG_INHERIT,0)!=0,"Cannot isolate game output.");
        Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
        require(input.get()!=INVALID_HANDLE_VALUE,"Cannot open game input.");
        STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;
        si.hStdInput=input.get();si.hStdOutput=si.hStdError=w;
        PROCESS_INFORMATION pi{};
        require(CreateProcessW((root/L"DaytonaVR.exe").c_str(),command.data(),nullptr,nullptr,TRUE,0,
                              nullptr,root.c_str(),&si,&pi)!=0,"Cannot start DaytonaVR.exe. Check Windows and the full package.");
        Handle process(pi.hProcess),thread(pi.hThread);write.close();
        // Drain native stdout/stderr even when logging is off or capped. Never
        // wait for EOF from a grandchild process after the game has exited.
        SessionReceipt receipt;
        RomAuditReceipt audit_report;
        CapturedFrameReceipt camera_report;
        std::array<char,16384> data{};bool observed=false;std::string last;
        ULONGLONG next=0;bool pipeOpen=true;DWORD state=WAIT_TIMEOUT;
        do{
            state=WaitForSingleObject(process.get(),10);
            require(state==WAIT_TIMEOUT||state==WAIT_OBJECT_0,"Cannot wait for the game.");
            for(int i=0;i<64&&pipeOpen;++i){
                DWORD ready=0,received=0;
                if(!PeekNamedPipe(read.get(),nullptr,0,nullptr,&ready,nullptr)){pipeOpen=false;break;}
                if(!ready)break;
                if(!ReadFile(read.get(),data.data(),std::min(ready,static_cast<DWORD>(data.size())),&received,nullptr)||!received){
                    pipeOpen=false;break;
                }
                const std::string_view bytes(data.data(),received);
                if(audit)audit_report.feed(bytes);
                else{
                    if(c.vr)receipt.feed(bytes);
                    if(c.log)camera_report.feed(bytes);
                }
                log.write(bytes);
            }
            if(!audit&&state==WAIT_TIMEOUT&&GetTickCount64()>=next){
                next=GetTickCount64()+400;
                WindowProbe probe{pi.dwProcessId};
                EnumWindows(WindowProbe::find,reinterpret_cast<LPARAM>(&probe));
                if(!probe.width)continue;
                const auto mode=screen.current();
                const auto line="MAME client="+std::to_string(probe.width)+"x"+std::to_string(probe.height)+
                    "; OS primary="+(mode.width?mode.name():"unknown")+
                    (c.exclusive&&mode.width&&mode.size()!=c.exclusive->size()?"; requested display size differs":"")+"\n";
                if(line!=last){log.write(line);last=line;}
                observed=true;
            }
        }while(state==WAIT_TIMEOUT);
        DWORD code=0;
        require(GetExitCodeProcess(process.get(),&code)!=0,"No native exit code.");
        if(!audit&&!observed)log.write("MAME window size unobserved.\n");
        if(audit)log.write(audit_report.summary(code));
        else{
            log.write(camera_report.summary(c.vr,c.log,code));
            if(c.vr)log.write(receipt.summary(code));
        }
        log.write(std::string(audit?"ROM audit":"Game")+" exit="+std::to_string(code)+"\n");
        return code>255?1:static_cast<int>(code);
    }
};
}
int main(){
    try{
        std::array<wchar_t,32768> p{};auto n=GetModuleFileNameW(nullptr,p.data(),static_cast<DWORD>(p.size()));
        require(n&&n<p.size(),"Cannot determine the package directory.");
        auto root=fs::path(p.data()).parent_path();fs::current_path(root);
        require(root.wstring().find(L';')==std::wstring::npos,"Use a package directory without semicolons.");
        std::string saved;
        try{
          if(fs::exists("display-2d.txt")){
            auto value=textFile("display-2d.txt",32);
            if(auto size=parseMode(value))saved=size->size();
            else std::cerr<<"Ignoring invalid display-2d.txt; expected WIDTHxHEIGHT.\n";
        }
        }catch(const std::exception&){std::cerr<<"Ignoring unreadable display-2d.txt.\n";}
        Display display;
        auto c=choose(std::cin,std::cout,display.desktop,display.modes,saved);
        if(!c)return 0;
        WindowsHost host(root,display);return launch(host,*c);
    }catch(const std::exception& e){
        std::cerr<<"Stopped: "<<e.what()<<"\n";return 1;
    }
}
