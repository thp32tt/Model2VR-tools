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
// Bounded in-memory summary consumed only from this game's native pipe.
// Never infer HMD delivery from session creation, menu or process status.
class SessionReceipt {
    struct Extent {
        std::uint64_t w=0,h=0;
        std::string text()const{return std::to_string(w)+"x"+std::to_string(h);}
        bool operator==(const Extent& other)const{return w==other.w&&h==other.h;}
    };
    using Counts=std::array<std::uint64_t,3>;
    Counts first_{},last_{};
    Extent eyes_[2]{};
    unsigned count_=0;
    bool invalid_=false,targets_=false,producer_=false,scene_=false,stopped_=false;
    std::array<char,2048> line_{};
    std::size_t used_=0;
    static bool take(std::string_view& s,std::string_view prefix)noexcept {
        if(s.substr(0,prefix.size())!=prefix)return false;
        s.remove_prefix(prefix.size());return true;
    }
    static bool number(std::string_view& s,std::uint64_t& n)noexcept {
        const auto length=s.find_first_not_of("0123456789");
        const auto k=length==s.npos?s.size():length;
        if(!k||k>18||(k>1&&s.front()=='0'))return false;
        n=0;for(char c:s.substr(0,k))n=n*10+unsigned(c-'0');
        s.remove_prefix(k);return true;
    }
    static bool extent(std::string_view& s,Extent& d)noexcept {
        return number(s,d.w)&&d.w&&d.w<=UINT32_MAX&&take(s,"x")&&number(s,d.h)&&d.h&&d.h<=UINT32_MAX;
    }
    static bool counters(std::string_view s,Counts& c)noexcept {
        return take(s,"; projection_frames=")&&number(s,c[0])&&take(s," menu_only_frames=")&&number(s,c[1])&&
               take(s," empty_frames=")&&number(s,c[2])&&s=="; physical display UNTESTED by software counters";
    }
    static bool target(std::string_view s,unsigned index,Extent& actual)noexcept {
        Extent requested;
        std::uint64_t eye=0;
        if(!number(s,eye)||eye!=index||!take(s," requested=")||!extent(s,requested)||
           !take(s," effective=")||!extent(s,actual)||actual.w>4096||actual.h>4096||
           actual.w>requested.w||actual.h>requested.h)return false;
        const bool same=requested==actual;
        if(!take(s,same?" policy=runtime-recommended":" policy=uniform-cap"))return false;
        const auto a=requested.w*actual.h,b=requested.h*actual.w;
        return (a>=b?a-b:b-a)<=std::max(requested.w,requested.h)/2&&
               s==" samples=1; swapchain verified, not stream resolution";
    }
    bool accept(std::string_view s)noexcept {
        if(!s.empty()&&s.back()=='\r')s.remove_suffix(1);
        if(!take(s,"DaytonaVR: "))return true;
        if(s.find("desktop only")!=s.npos||s.find("renderer stopped or failed")!=s.npos)return false;
        for(auto prefix:{"XR frame error","XR exit request failed","XR exit deadline exceeded",
                         "OpenXR instance loss","OpenXR session loss","OpenXR event loss",
                         "menu-only XR startup","menu-only OpenXR session"})
            if(take(s,prefix))return false;
        if(take(s,"OpenXR render eye=")){
            if(count_>=2||stopped_||!target(s,count_,eyes_[count_]))return false;
            ++count_;return true;
        }
        if(take(s,"D3D11 eye targets=")){
            std::uint64_t fmt=0;Extent left,right;
            if(targets_||stopped_||count_!=2||!extent(s,left)||!take(s," / ")||!extent(s,right)||
               !(eyes_[0]==left)||!(eyes_[1]==right)||!take(s,"; DXGI format=")||!number(s,fmt)||
               (fmt!=28&&fmt!=29)||s!="; session created, projection not yet verified")return false;
            targets_=true;return true;
        }
        if(s=="renderer ready; live scene producer subscribed (physical XR unverified)"){
            producer_=targets_&&!stopped_;return producer_;
        }
        if(s=="XR session not ready; live capture suspended, desktop continues"){
            producer_=scene_=false;return true;
        }
        if(s=="SCENE: BOTH EYES READY; software evidence only"){
            scene_=producer_&&!stopped_;return scene_;
        }
        if(take(s,"XR first stereo projection submitted"))
            return !stopped_&&producer_&&scene_&&!first_[0]&&counters(s,first_)&&first_[0]==1;
        if(take(s,"XR stopped")){
            if(stopped_||!targets_||!counters(s,last_)||bool(first_[0])!=bool(last_[0]))return false;
            for(unsigned i=0;i<3;++i)if(last_[i]<first_[i])return false;
            stopped_=true;
        }
        return true;
    }
public:
    void feed(std::string_view input)noexcept {
        if(invalid_)return;
        for(char ch:input){
            if(ch=='\n'){
                if(!accept({line_.data(),used_})){invalid_=true;return;}
                used_=0;
            }else{
                if(!ch||used_==line_.size()){invalid_=true;return;}
                line_[used_++]=ch;
            }
        }
    }
    std::string summary(unsigned code)const {
        if(code||invalid_||used_||!stopped_)
            return "XR game projection unconfirmed. Check OpenXR runtime and calibration. Headset display unverified.\n";
        if(!last_[0])return "No game projection reported. Menu and desktop output do not count as stereo gameplay.\n";
        return "XR software submissions="+std::to_string(last_[0])+"; menu="+std::to_string(last_[1])+
               "; empty="+std::to_string(last_[2])+"; eyes="+eyes_[0].text()+" / "+eyes_[1].text()+
               ". Headset display unverified.\n";
    }
};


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
