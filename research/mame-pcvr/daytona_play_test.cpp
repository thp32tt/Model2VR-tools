// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_play.hpp"
#include <sstream>
#include <cstdlib>
using namespace daytona_play;
#define CHECK(ok) do{if(!(ok))throw std::runtime_error("Check failed at line "+std::to_string(__LINE__));}while(0)
namespace {
struct Host {
    int fail=0,audit=0,game=0,started=0;
    bool checked=false,clear=false,logging=false,cv=false,wv=false,camera=false,wheel=false,telemetry=false;
    std::vector<std::string> tokens;
    void verify(){if(fail==1)throw std::runtime_error("Manifest");checked=true;}
    void clearEnvironment(){CHECK(checked);clear=true;camera=wheel=false;}
    void setLog(bool on){CHECK(clear);logging=on;}
    void validateCamera(){if(fail==2)throw std::runtime_error("Calibration");cv=true;}
    void validateWheel(){if(fail==3)throw std::runtime_error("Selection");wv=true;}
    void enableTelemetry(const Choice& c){CHECK(audit==1&&c.log&&wheel==c.wheel&&camera==c.vr);telemetry=true;}
    void enableCamera(){CHECK(cv);camera=true;}
    void enableWheel(){CHECK(wv);wheel=true;}
    int run(const std::vector<std::string>& args,bool verifyOnly,const Choice& c){
        CHECK(checked&&clear&&logging==c.log);
        if(verifyOnly){
            CHECK(!camera&&!wheel&&!telemetry&&args.front()=="-verifyroms"&&args.back()=="roms");
            CHECK(c.vr==cv&&c.wheel==wv);
            ++audit;return fail==4?2:fail==5?3:0;
        }
        CHECK(audit==1&&telemetry==c.log&&camera==c.vr&&wheel==c.wheel&&args.front()=="daytona");
        tokens=args;++started;return game;
    }
    bool has(std::string_view s) const {return std::find(tokens.begin(),tokens.end(),s)!=tokens.end();}
};
bool refuses(std::string s){try{parseManifest(s);return false;}catch(const std::runtime_error&){return true;}}
}
// Windows CI only: run this *test binary* as a mock child in a throwaway
// package, not the staged game. Export no bypass in DaytonaPlay itself.
int main(int argc,char** argv){
    if(argc>1){
        auto exists=[](const char* key){return std::getenv(key)!=nullptr;};
        std::vector<std::string> tokens(argv+1,argv+argc);
        auto has=[&](std::string_view s){return std::find(tokens.begin(),tokens.end(),s)!=tokens.end();};
        if(has("-verifyroms")){
            CHECK(!exists("DAYTONAVR_WHEEL_PROFILE")&&!exists("DAYTONAVR_PROFILE"));
            CHECK(!exists("MODEL2VR_DAYTONA_DRIVE_TIMELINE")&&!exists("DAYTONAVR_WHEEL_PROBE"));
            std::cout<<"Synthetic audit only\n";return 0;
        }
        CHECK(has("daytona")&&has("-keepaspect")&&has("dinput")&&!has("-str")&&!has("-seconds_to_run"));
        CHECK(!exists("DAYTONAVR_MENU_ONLY")&&!exists("DAYTONAVR_INPUT_PROFILE")&&!exists("DAYTONAVR_WHEEL_PROBE_ID"));
        if(has("-window")){
            CHECK(has("1280x720")&&has("-noswitchres")&&has("-verbose")&&!has("-switchres"));
            CHECK(exists("DAYTONAVR_WHEEL_PROFILE")&&exists("DAYTONAVR_PROFILE")&&exists("DAYTONAVR_WHEEL_PROBE"));
            CHECK(exists("MODEL2VR_DAYTONA_DRIVE_TIMELINE")&&exists("MODEL2VR_DAYTONA_CAMERA_TRACE"));
            std::cout<<"Synthetic VR+W+L request received\n";return 0;
        }
        CHECK(has("-nowindow")&&has("d3d")&&!has("-verbose")&&!has("-switchres"));
        CHECK(!exists("DAYTONAVR_WHEEL_PROFILE")&&!exists("DAYTONAVR_PROFILE")&&!exists("DAYTONAVR_WHEEL_PROBE"));
        CHECK(!exists("MODEL2VR_DAYTONA_DRIVE_TIMELINE")&&!exists("MODEL2VR_DAYTONA_CAMERA_TRACE"));
        std::cout<<"Synthetic desktop request received\n";return 9;
    }
    const Mode desktop{3440,1440,144};
    const std::vector<Mode> modes{{1280,720,60},{1920,1080,60},{2560,1440,60},{3440,1440,60},
        {3440,1440,144},{3440,1440,165},{3840,2160,120},{2560,1080,100},{1440,900,0}};
    auto input=[&](std::string s,std::string saved=""){
        std::istringstream in(s);std::ostringstream out;return choose(in,out,desktop,modes,saved);
    };
    CHECK(!input("q\n"));
    for(auto s:{"","0x480","640x0","0639x1000","16385x8640","640X99999999999999",
        "1920x1080@60","-640x480","640 x480","640x480 ","640x480&cmd","1e3x1080","640x480x480","1","x720"}){
        CHECK(!parseMode(s));if(*s&&std::string(s)!="1")CHECK(!input(std::string(s)+"\nQ\n"));
    }
    CHECK(!input("800x600\n1440x900\nq\n")); // absent and unusable refresh
    CHECK(input("qQ\n1\n")->exclusive->size()=="1280x720");
    CHECK(input("4\n")->exclusive->name()=="3440x1440@144");
    CHECK(input("2560X1080\r\n")->exclusive->name()=="2560x1080@100");
    CHECK(input("\n","3440x1440")->exclusive->name()=="3440x1440@144");
    CHECK(!input("D\n","3440x1440")->exclusive);
    CHECK(input("V\n","3440x1440")->vr&&!input("V\n","3440x1440")->exclusive);
    for(const auto& s:{std::string(100,'9'),std::string("1\0q\n",4),std::string("4")}){
        bool bad=false;try{input(s);}catch(...){bad=true;}CHECK(bad);
    }
    for(const auto* sel:{"1","2","3","4","5","2560x1080","D","","V"}){
        for(int mask=0;mask<4;mask++){
            std::string s;if(mask&1)s+="L\n";if(mask&2)s+="W\n";s+=sel;s+='\n';
            auto c=*input(s);Host h;h.camera=h.wheel=true;h.game=7;
            CHECK(launch(h,c)==7&&h.started==1&&h.audit==1&&h.camera==c.vr&&h.wheel==bool(mask&2));
            CHECK(h.has("-keepaspect")&&h.has("-noreadconfig")&&h.has("dinput")&&h.has("-verbose")==bool(mask&1));
            CHECK(h.has("-window")==c.vr&&h.has("-switchres")==bool(c.exclusive));
            CHECK(!h.has("-seconds_to_run")&&!h.has("-str")&&!h.has("-bench"));
            if(c.vr)CHECK(h.has("1280x720")&&!h.has("3440x1440@144")&&h.has("-noswitchres"));
            else CHECK(h.has("d3d")&&h.has("-nowindow")&&(c.exclusive?h.has(c.exclusive->name()):h.has("-noswitchres")));
        }
    }
    for(int i=1;i<=5;i++){
        Host h;h.fail=i;bool refused=false;
        try{launch(h,*input("W\nV\n"));}catch(...){refused=true;}
        CHECK(refused&&h.started==0&&h.audit==(i>=4)&&!h.camera&&!h.wheel);
    }
    std::string m;
    for(const char* n:{"DaytonaPlay.exe","00-PLAY-DAYTONA.bat","DaytonaVR.exe","DaytonaVRRenderer.dll",
        "openxr_loader.dll","DaytonaWheelCalibrate.exe","DaytonaCameraCheck.exe","DaytonaDriveCheck.exe",
        "Launch-DaytonaVR.ps1","Start-DaytonaCapture.ps1","00-CAPTURE-DAYTONA.bat","integration-revision.txt",
        "mame-revision.txt","daytonavr.flt","driver-list.xml"})m+=std::string(64,'A')+" *"+n+"\r\n";
    CHECK(parseManifest(m).size()==15&&parseManifest("\xef\xbb\xbf"+m).at("daytonaplay.exe")==std::string(64,'a'));
    CHECK(refuses(m.substr(m.find('\n')+1))&&refuses(m+m)&&refuses(m+"\r\n")&&refuses("g"+m.substr(1)));
    for(const char* suffix:{"sha256.txt","DaytonaPlay.EXE","../game",".hidden","game.","game.bat:zone","a b","x"})
        CHECK(refuses(m+std::string(64,'b')+" *"+suffix));
    std::cout<<"PASS native play policy: 36 desktop/VR launches, 5 refusal gates, mode, manifest, isolation and exit tests\n";
}
