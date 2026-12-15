// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace daytona_play {
struct Mode {
    unsigned width=0,height=0,hz=0;
    std::string size() const {return std::to_string(width)+"x"+std::to_string(height);}
    std::string name() const {return size()+"@"+std::to_string(hz);}
};
inline char lower(char c){return c>='A'&&c<='Z'?static_cast<char>(c+'a'-'A'):c;}
inline std::string lowercase(std::string s){for(auto& c:s)c=lower(c);return s;}
inline bool alnum(char c){return (c>='0'&&c<='9')||(lower(c)>='a'&&lower(c)<='z');}
inline bool ishex(char c){return (c>='0'&&c<='9')||(lower(c)>='a'&&lower(c)<='f');}

inline std::optional<Mode> parseMode(std::string_view s){
    auto number=[](std::string_view x)->unsigned{
        if(x.empty()||x.size()>5||x[0]=='0')return 0;
        unsigned n=0;
        for(char c:x){if(c<'0'||c>'9')return 0;n=n*10+unsigned(c-'0');}
        return n;
    };
    const auto p=s.find_first_of("xX");
    if(p==std::string_view::npos)return {};
    const auto w=number(s.substr(0,p)),h=number(s.substr(p+1));
    if(w<640||h<480||w>16384||h>16384)return {};
    return Mode{w,h,0};
}
inline bool usable(const Mode& m){
    return m.width>=640&&m.height>=480&&m.width<=16384&&m.height<=16384&&m.hz>=23&&m.hz<=1000;
}
// Select an actual progressive 32-bit mode. MAME 0.289 D3D scores both
// size and refresh; naming only the size can select a different mode.
inline std::optional<Mode> supported(const Mode& need,const std::vector<Mode>& modes,const Mode& desktop){
    std::optional<Mode> best;
    for(auto m:modes){
        if(!usable(m)||m.width!=need.width||m.height!=need.height)continue;
        auto distance=[&](unsigned hz){return hz>desktop.hz?hz-desktop.hz:desktop.hz-hz;};
        if(!best||distance(m.hz)<distance(best->hz)||
            (distance(m.hz)==distance(best->hz)&&m.hz<best->hz))best=m;
    }
    return best;
}
struct Choice {
    bool vr=false,wheel=false,log=false;
    std::optional<Mode> exclusive;
};
inline std::string prompt(std::istream& in) {
    std::string s;
    for(;;){
        const int c=in.get();
        if(c==std::char_traits<char>::eof())throw std::runtime_error("No selection; no game started.");
        if(c=='\n')return s;
        if(c=='\r'&&in.peek()=='\n'){in.get();return s;}
        if(c<32||c>126||s.size()==32)throw std::runtime_error("Invalid selection; no game started.");
        s.push_back(static_cast<char>(c));
    }
}
inline std::optional<Choice> choose(std::istream& in,std::ostream& out,const Mode& desktop,
                                    const std::vector<Mode>& modes,std::string saved){
    Choice c;
    constexpr std::array<const char*,5> presets{{"1280x720","1920x1080","2560x1440","3440x1440","3840x2160"}};
    out<<"Daytona | Enter: "<<(saved.empty()?"native desktop":saved)<<"   D: native desktop ("<<desktop.size()<<")\n";
    for(std::size_t i=0;i<presets.size();++i)
        out<<(i+1)<<": "<<presets[i]<<(supported(*parseMode(presets[i]),modes,desktop)?"":" (unavailable)")<<"\n";
    out<<"Or enter WIDTHxHEIGHT. A fixed 2D selection requests temporary fullscreen; aspect is preserved.\n"
         "V: VR (camera-profile.txt required; active OpenXR eye sizes, desktop presets ignored)\n"
         "W: toggle selected-wheel.txt (input only)   L: toggle local debug log   Q: quit\n"
         "L includes local device IDs/paths and bounded camera/drive data; W+L also records wheel input.\n";
    for(;;){
        out<<"Wheel="<<(c.wheel?"selected":"standard")<<"  Motor=OFF  Log="<<(c.log?"ON":"OFF")<<" > "<<std::flush;
        auto v=lowercase(prompt(in));
        if(v=="q")return {};
        if(v=="l"){c.log=!c.log;continue;}
        if(v=="w"){c.wheel=!c.wheel;continue;}
        if(v=="v"){c.vr=true;return c;}
        if(v=="d"||(v.empty()&&saved.empty()))return c;
        if(v.empty())v=saved;
        else if(v.size()==1&&v[0]>='1'&&v[0]<='5')v=presets[unsigned(v[0]-'1')];
        auto desired=parseMode(v);
        if(!desired){out<<"Invalid size; enter e.g. 3440x1440, or D for desktop.\n";continue;}
        c.exclusive=supported(*desired,modes,desktop);
        if(!c.exclusive){out<<"Unsupported display mode. Choose a listed size or D for desktop.\n";continue;}
        return c;
    }
}
inline std::vector<std::string> gameArgs(const Choice& c){
    std::vector<std::string> args{"daytona","-noreadconfig","-rompath","roms","-joystick","-joystickprovider","dinput","-keepaspect"};
    if(c.vr){
        // Windowed MAME mirror cap only. Neither option reaches XR eye allocation.
        args.insert(args.end(),{"-window","-nomaximize","-noswitchres","-resolution","1280x720"});
    }else{
        args.insert(args.end(),{"-video","d3d","-nowindow"});
        if(c.exclusive)args.insert(args.end(),{"-switchres","-resolution",c.exclusive->name()});
        else args.emplace_back("-noswitchres");
    }
    if(c.log)args.emplace_back("-verbose");
    return args;
}

using Manifest=std::map<std::string,std::string>;
inline Manifest parseManifest(std::string_view bytes){
    if(bytes.empty()||bytes.size()>65536)throw std::runtime_error("Invalid manifest size.");
    if(bytes.substr(0,3)=="\xef\xbb\xbf")bytes.remove_prefix(3);
    Manifest files;
    while(!bytes.empty()){
        auto end=bytes.find('\n');
        auto row=bytes.substr(0,end);
        bytes.remove_prefix(end==std::string_view::npos?bytes.size():end+1);
        if(!row.empty()&&row.back()=='\r')row.remove_suffix(1);
        if(row.size()<68||row.size()>194||row.substr(64,2)!=" *"||
           !std::all_of(row.begin(),row.begin()+64,ishex))throw std::runtime_error("Malformed manifest entry.");
        auto name=lowercase(std::string(row.substr(66)));
        if(!alnum(name.front())||!alnum(name.back())||name=="sha256.txt"||files.size()>=64||
           !std::all_of(name.begin(),name.end(),[](char c){return alnum(c)||c=='.'||c=='_'||c=='+'||c=='-';})||
           !files.emplace(name,lowercase(std::string(row.substr(0,64)))).second)
            throw std::runtime_error("Invalid or duplicate package name.");
    }
    for(const auto* required:{"daytonaplay.exe","00-play-daytona.bat","daytonavr.exe","daytonavrrenderer.dll",
       "openxr_loader.dll","daytonawheelcalibrate.exe","daytonacameracheck.exe","daytonadrivecheck.exe",
       "launch-daytonavr.ps1","start-daytonacapture.ps1","00-capture-daytona.bat","integration-revision.txt",
       "mame-revision.txt","daytonavr.flt","driver-list.xml"})
        if(!files.count(required))throw std::runtime_error(std::string("Missing manifest hash: ")+required);
    return files;
}

// A single sequence for simulated and Windows launches. Never implicitly
// downgrade a rejected VR request to desktop, or infer any device/profile.
template<class Host> int launch(Host& host,const Choice& c){
    host.verify();
    host.clearEnvironment();
    host.setLog(c.log);
    if(c.vr)host.validateCamera();
    if(c.wheel)host.validateWheel();
    const int status=host.run({"-verifyroms","daytona","-noreadconfig","-rompath","roms"},true,c);
    if(status!=0){
        if(status==2)throw std::runtime_error("ROM audit failed. Check your own daytona.zip and, for split sets, model1io.zip in roms. No game started.");
        throw std::runtime_error("ROM audit did not complete; no game started.");
    }
    if(c.vr)host.enableCamera();
    if(c.wheel)host.enableWheel();
    if(c.log)host.enableTelemetry(c);
    return host.run(gameArgs(c),false,c);
}
} // namespace daytona_play
