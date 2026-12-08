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
    // V1 is backward compatible; V2 carries only the explicit tile subset.
    using Layers=DaytonaFlatLayers;
    for(bool flat:{false,true})for(bool crlf:{false,true})
        for(auto layers:{Layers::Both,Layers::Foreground,Layers::Background}){
            const auto parsed=ParseDaytonaSettings(EncodeDaytonaSettings(flat,layers,true,crlf));
            CHECK(parsed.kind==DaytonaSettingsKind::Valid&&parsed.flat==flat&&parsed.crlf==crlf&&parsed.layers==layers&&parsed.v2);
        }
    CHECK(!ParseDaytonaSettings(EncodeDaytonaSettings(true)).v2);
    CHECK(!(ParseDaytonaSettings(EncodeDaytonaSettings(true))==ParseDaytonaSettings(EncodeDaytonaSettings(true,Layers::Both,true))));
    CHECK(ParseDaytonaSettings("M2VRSETTINGS2\nflat_tiles=1\nlayers=unknown\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS2\nflat_tiles=1\nlayers=foreground\nffb=1\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS2\r\nflat_tiles=1\nlayers=foreground\r\n").kind==DaytonaSettingsKind::Invalid);
    using Size=DaytonaMenuSize;
    for(bool flat:{false,true})for(bool crlf:{false,true})
        for(auto layers:{Layers::Both,Layers::Foreground,Layers::Background})
            for(auto size:{Size::Standard,Size::Large,Size::Compact}){
                const auto encoded=EncodeDaytonaSettings3(flat,layers,size,crlf);
                const auto parsed=ParseDaytonaSettings(encoded);
                CHECK(parsed.kind==DaytonaSettingsKind::Valid&&parsed.flat==flat&&parsed.crlf==crlf&&parsed.layers==layers&&parsed.size==size&&!parsed.v2&&parsed.v3);
                CHECK(ParseDaytonaSettings(encoded+"ffb=1\n").kind==DaytonaSettingsKind::Invalid);
            }
    CHECK(ParseDaytonaSettings(EncodeDaytonaSettings(true,Layers::Both,true)).size==Size::Standard);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS3\nflat_tiles=1\nlayers=both\nmenu_size=invalid\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS3\nflat_tiles=1\nlayers=both\nmenu_size=large\r\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS3\nflat_tiles=1\nlayers=both\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(!(ParseDaytonaSettings(EncodeDaytonaSettings3(true,Layers::Both,Size::Standard))==ParseDaytonaSettings(EncodeDaytonaSettings(true,Layers::Both,true))));
    using Opacity=DaytonaForegroundOpacity;
    CHECK(ParseDaytonaSettings(EncodeDaytonaSettings3(true,Layers::Both,Size::Large)).opacity==Opacity::Full);
    for(bool flat:{false,true})for(bool crlf:{false,true})
        for(auto layers:{Layers::Both,Layers::Foreground,Layers::Background})
            for(auto size:{Size::Standard,Size::Large,Size::Compact})
                for(auto opacity:{Opacity::Full,Opacity::Half,Opacity::Quarter}){
                    const auto encoded=EncodeDaytonaSettings4(flat,layers,size,opacity,crlf);
                    const auto parsed=ParseDaytonaSettings(encoded);
                    CHECK(parsed.kind==DaytonaSettingsKind::Valid&&parsed.flat==flat&&parsed.crlf==crlf&&parsed.layers==layers&&
                        parsed.size==size&&parsed.opacity==opacity&&parsed.v4&&!parsed.v3&&!parsed.v2);
                    CHECK(ParseDaytonaSettings(encoded+"ffb=1\n").kind==DaytonaSettingsKind::Invalid);
                }
    CHECK(ParseDaytonaSettings("M2VRSETTINGS4\nflat_tiles=1\nlayers=both\nmenu_size=large\nfg_opacity=75\n").kind==DaytonaSettingsKind::Invalid);
    CHECK(ParseDaytonaSettings("M2VRSETTINGS4\nflat_tiles=1\nlayers=both\nmenu_size=large\n").kind==DaytonaSettingsKind::Invalid);
#ifdef _WIN32
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/(L"daytona-vr-settings-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(root));
    struct Cleanup {fs::path p;~Cleanup(){std::error_code ec;fs::remove_all(p,ec);}} cleanup{root};
    // Same relative filename in two working directories, with identical
    // admitted bytes: F11 must still save only to the original absolute path.
    {
        const auto original=root/L"original",other=root/L"other";
        CHECK(fs::create_directory(original)&&fs::create_directory(other));
        {std::ofstream out(original/L"relative.txt",std::ios::binary);out<<EncodeDaytonaSettings(false);}
        {std::ofstream out(other/L"relative.txt",std::ios::binary);out<<EncodeDaytonaSettings(false);}
        struct CwdRestore {fs::path p;~CwdRestore(){std::error_code ec;fs::current_path(p,ec);}} restore{fs::current_path()};
        fs::current_path(original);
        DaytonaVrSettingsStore relative(L"relative.txt");
        CHECK(relative.Enabled()&&!relative.FlatTiles());
        fs::current_path(other);
        CHECK(relative.Save(true));
        DaytonaVrSettingsStore saved(original/L"relative.txt"),untouched(other/L"relative.txt");
        CHECK(saved.Enabled()&&saved.FlatTiles()&&untouched.Enabled()&&!untouched.FlatTiles());
        fs::current_path(restore.p);
        CHECK(fs::remove_all(original)==2&&fs::remove_all(other)==2);
    }
    // An external same-byte replacement must revoke the actual F11
    // settings store, even when its parsed representation is identical.
    {
        const auto target=root/L"identity.txt",replacement=root/L"replacement.txt";
        {std::ofstream out(target,std::ios::binary);out<<EncodeDaytonaSettings(false);}
        DaytonaVrSettingsStore owner(target);CHECK(owner.Enabled()&&!owner.FlatTiles());
        {std::ofstream out(replacement,std::ios::binary);out<<EncodeDaytonaSettings(false);}
        CHECK(MoveFileExW(replacement.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH));
        CHECK(!owner.Save(true)&&!owner.Enabled());
        DaytonaVrSettingsStore other(target);CHECK(other.Enabled()&&!other.FlatTiles());
        CHECK(other.Save(true)&&other.Save(false));
        CHECK(fs::remove(target)&&!fs::exists(replacement));
    }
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
    {std::ifstream in(path,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(in)),{});
     CHECK(raw==EncodeDaytonaSettings(true,Layers::Both,false,true));}
    CHECK(crlf.Save(true,Layers::Foreground,Size::Large,Opacity::Half));
    CHECK(!crlf.Save(true,Layers::Foreground,static_cast<Size>(99),Opacity::Half)&&crlf.Enabled());
    CHECK(crlf.Save(false,Layers::Foreground,Size::Large,Opacity::Half));
    {std::ifstream in(path,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(in)),{});
     CHECK(raw==EncodeDaytonaSettings4(false,Layers::Foreground,Size::Large,Opacity::Half,true));}
    CHECK(!reload.Save(false)&&!reload.Enabled()); // another owner changed it
    {std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<"unknown settings";}
    DaytonaVrSettingsStore invalid(path);CHECK(!invalid.Enabled()&&!invalid.FlatTiles()&&!invalid.Save(true));
    {std::ifstream in(path);std::string s;std::getline(in,s);CHECK(s=="unknown settings");}
    CHECK(!crlf.Save(true)&&!crlf.Enabled());
    DaytonaVrSettingsStore disabled;CHECK(!disabled.Enabled()&&!disabled.Save(true));
    DaytonaVrSettingsStore directory(root);CHECK(!directory.Enabled());
    const auto split_path=root/L"split.txt";
    DaytonaVrSettingsStore split(split_path);
    CHECK(split.Enabled()&&!split.FlatTiles()&&split.FlatLayers()==Layers::Both);
    CHECK(split.Save(true)&&split.Save(true,Layers::Foreground));
    DaytonaVrSettingsStore split_reload(split_path);
    CHECK(split_reload.Enabled()&&split_reload.FlatTiles()&&split_reload.FlatLayers()==Layers::Foreground);
    CHECK(split_reload.Save(false,Layers::Foreground)&&split_reload.Save(false,Layers::Background));
    DaytonaVrSettingsStore split_again(split_path);
    CHECK(!split_again.FlatTiles()&&split_again.FlatLayers()==Layers::Background);
    CHECK(split_again.Save(false,Layers::Both));
    {std::ifstream in(split_path,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(in)),{});
     CHECK(raw==EncodeDaytonaSettings(false,Layers::Both,true));}
    {std::ofstream out(split_path,std::ios::binary|std::ios::trunc);out<<EncodeDaytonaSettings(false,Layers::Both,true,true);}
    CHECK(!split_again.Save(true,Layers::Foreground)&&!split_again.Enabled());
    CHECK(fs::remove(split_path));
    const auto size_path=root/L"size.txt";
    DaytonaVrSettingsStore size_store(size_path);
    CHECK(size_store.Enabled()&&size_store.MenuSize()==Size::Standard);
    CHECK(size_store.Save(true,Layers::Foreground,Size::Large));
    DaytonaVrSettingsStore size_reload(size_path);
    CHECK(size_reload.Enabled()&&size_reload.FlatTiles()&&size_reload.FlatLayers()==Layers::Foreground&&size_reload.MenuSize()==Size::Large);
    CHECK(size_reload.Save(true,Layers::Foreground,Size::Compact));
    CHECK(size_reload.Save(false,Layers::Both,Size::Standard));
    {std::ifstream in(size_path,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(in)),{});
     CHECK(raw==EncodeDaytonaSettings3(false,Layers::Both,Size::Standard));}
    {std::ofstream out(size_path,std::ios::binary|std::ios::trunc);out<<EncodeDaytonaSettings3(false,Layers::Both,Size::Standard,true);}
    CHECK(!size_reload.Save(true,Layers::Both,Size::Large)&&!size_reload.Enabled());
    CHECK(fs::remove(size_path));
    const auto opacity_path=root/L"opacity.txt";
    DaytonaVrSettingsStore opacity_store(opacity_path);
    CHECK(opacity_store.Save(true,Layers::Both,Size::Large,Opacity::Half));
    DaytonaVrSettingsStore opacity_reload(opacity_path);
    CHECK(opacity_reload.ForegroundOpacity()==Opacity::Half&&opacity_reload.MenuSize()==Size::Large);
    CHECK(opacity_reload.Save(false,Layers::Both,Size::Standard,Opacity::Full));
    {std::ifstream in(opacity_path,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(in)),{});
     CHECK(raw==EncodeDaytonaSettings4(false,Layers::Both,Size::Standard,Opacity::Full));}
    {std::ofstream out(opacity_path,std::ios::binary|std::ios::trunc);out<<EncodeDaytonaSettings4(false,Layers::Both,Size::Standard,Opacity::Full,true);}
    CHECK(!opacity_reload.Save(true,Layers::Both,Size::Large,Opacity::Quarter)&&!opacity_reload.Enabled());
    CHECK(fs::remove(opacity_path));
    unsigned files=0;for(const auto& entry:fs::directory_iterator(root)){(void)entry;++files;}CHECK(files==1);
#endif
    return 0;
}
