// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_vr_settings.hpp"
#include <iterator>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
int main(){
    CHECK(ParseDaytonaSettings(EncodeDaytonaSettings(true)).flat);
    CHECK(ParseDaytonaSettings(EncodeDaytonaSettings(false)).kind==DaytonaSettingsKind::Valid);
    CHECK(!ParseDaytonaSettings("M2VRSETTINGS1\r\nflat_tiles=0\r\n").flat);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS1\r\nflat_tiles=1\r\n").flat);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS1\r\nflat_tiles=1\r\n").crlf);
    CHECK(!(ParseDaytonaSettings("M2VRSETTINGS1\r\nflat_tiles=1\r\n")==ParseDaytonaSettings(EncodeDaytonaSettings(true))));
    CHECK(ParseDaytonaSettings("M2VRSETTINGS1\nflat_tiles=2\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS1\nflat_tiles=1\nffb=1\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS1\nflat_tiles=1").kind==DaytonaSettingsKind::Invalid);
#ifdef _WIN32
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/(L"daytona-vr-settings-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(root));
    struct Cleanup {fs::path p;~Cleanup(){std::error_code ec;fs::remove_all(p,ec);}} cleanup{root};
    const auto path=root/L"settings.txt";
    DaytonaVrSettingsStore missing(path);CHECK(missing.Enabled()&&!missing.FlatTiles()&&!fs::exists(path));
    CHECK(missing.Save(true)&&fs::exists(path));
    DaytonaVrSettingsStore reload(path);CHECK(reload.Enabled()&&reload.FlatTiles());
    CHECK(reload.Save(false));
    DaytonaVrSettingsStore again(path);CHECK(again.Enabled()&&!again.FlatTiles());
    // A representation-only external edit is still an external edit. Never
    // silently overwrite it just because the current preference is equivalent.
    {std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<"M2VRSETTINGS1\r\nflat_tiles=0\r\n";}
    CHECK(!again.Save(true)&&!again.Enabled());
    {std::ifstream in(path,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(in)),{});
     CHECK(raw=="M2VRSETTINGS1\r\nflat_tiles=0\r\n");}
    DaytonaVrSettingsStore crlf(path);CHECK(crlf.Enabled()&&!crlf.FlatTiles());
    CHECK(crlf.Save(true));
    CHECK(!reload.Save(false)&&!reload.Enabled()); // another owner changed it
    {std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<"unknown settings";}
    DaytonaVrSettingsStore invalid(path);CHECK(!invalid.Enabled()&&!invalid.FlatTiles()&&!invalid.Save(true));
    {std::ifstream in(path);std::string s;std::getline(in,s);CHECK(s=="unknown settings");}
    CHECK(!crlf.Save(true)&&!crlf.Enabled());
    DaytonaVrSettingsStore disabled;CHECK(!disabled.Enabled()&&!disabled.Save(true));
    DaytonaVrSettingsStore directory(root);CHECK(!directory.Enabled());
    unsigned files=0;for(const auto& entry:fs::directory_iterator(root)){(void)entry;++files;}CHECK(files==1);
#endif
    return 0;
}
