// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace daytona_play {
namespace launch_evidence_detail {
// A record must belong to this child process, fit the bound, end in a
// newline and contain no zero byte. Never keep raw logs or untrusted paths.
class Rows {
    std::array<char,2048> text_{};
    std::size_t used_=0;
    bool bad_=false;
public:
    template<class Accept> void feed(std::string_view bytes,const Accept& accept) noexcept {
        if(bad_)return;
        for(char c:bytes){
            if(c=='\n'){
                std::string_view s(text_.data(),used_);
                if(!s.empty()&&s.back()=='\r')s.remove_suffix(1);
                if(!accept(s)){bad_=true;return;}
                used_=0;
            }else{
                if(!c||used_==text_.size()){bad_=true;return;}
                text_[used_++]=c;
            }
        }
    }
    bool closed()const noexcept{return !used_&&!bad_;}
};
inline bool take(std::string_view& row,std::string_view key)noexcept{
    if(row.substr(0,key.size())!=key)return false;
    row.remove_prefix(key.size());return true;
}
inline bool num(std::string_view s,std::uint64_t& v)noexcept{
    if(s.empty()||s.size()>19||(s.size()>1&&s.front()=='0'))return false;
    const auto p=std::from_chars(s.data(),s.data()+s.size(),v);
    return p.ec==std::errc{}&&p.ptr==s.data()+s.size();
}
template<std::size_t N> bool fields(std::string_view row,const char* const (&keys)[N],
                                   std::array<std::string_view,N>& values) noexcept{
    for(unsigned i=0;i<N;++i){
        const auto space=row.find(' ');
        if((space==row.npos)!=(i==N-1))return false;
        auto token=row.substr(0,space);
        if(!take(token,keys[i])||!take(token,"=")||token.empty())return false;
        values[i]=token;
        if(space!=row.npos)row.remove_prefix(space+1);
    }
    return true;
}
inline bool hex16(std::string_view s)noexcept{
    return s.size()==16&&std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
inline bool rect(std::string_view s)noexcept{
    for(unsigned i=0;i<4;++i){
        const auto at=s.find(',');
        std::uint64_t n=0;
        if((at==s.npos)!=(i==3)||!num(s.substr(0,at),n)||
           (i<2?n>4096:!n||n>(i==2?1024u:768u)))return false;
        if(at!=s.npos)s.remove_prefix(at+1);
    }
    return true;
}
} // namespace launch_evidence_detail

// The pinned MAME 0.289 Model 1 I/O device names and audit grammar. A
// missing ROM is not a missing ZIP, and bad length/hash is not repaired
// by changing an archive's name. The actual MAME exit still gates play.
class RomAuditReceipt {
    enum class Finding { None,Missing,Length,Checksum };
    static constexpr std::array<const char*,3> bios_{"epr-14869.25","epr-14869b.25","epr-14869c.25"};
    std::array<Finding,3> items_{};
    launch_evidence_detail::Rows rows_;
    bool set_bad_=false,sum_bad_=false,set_absent_=false,contradiction_=false;
    bool accept(std::string_view s)noexcept{
        using namespace launch_evidence_detail;
        if(s=="romset daytona is bad"){if(set_bad_)contradiction_=true;set_bad_=true;return true;}
        if(s=="1 romsets found, 0 were OK."){if(sum_bad_)contradiction_=true;sum_bad_=true;return true;}
        if(s=="romset \"daytona\" not found!"){if(set_absent_)contradiction_=true;set_absent_=true;return true;}
        if(s=="romset daytona is good"||s=="romset daytona is best available"||s=="1 romsets found, 1 were OK.")
            contradiction_=true;
        if(!take(s,"daytona     : "))return true;
        for(unsigned i=0;i<bios_.size();++i){
            auto entry=s;
            if(!take(entry,bios_[i])||!take(entry," (65536 bytes) - "))continue;
            Finding f=Finding::None;
            if(entry=="NOT FOUND (model1io)"||entry=="NOT FOUND")f=Finding::Missing;
            else if(entry=="INCORRECT CHECKSUM:")f=Finding::Checksum;
            else if(take(entry,"INCORRECT LENGTH: ")&&entry.size()>6&&entry.substr(entry.size()-6)==" bytes"){
                std::uint64_t n=0;entry.remove_suffix(6);
                if(num(entry,n)&&n!=65536)f=Finding::Length;
            }
            if(f!=Finding::None){
                if(items_[i]!=Finding::None)contradiction_=true;
                else items_[i]=f;
            }
        }
        return true;
    }
public:
    void feed(std::string_view bytes)noexcept{rows_.feed(bytes,[this](auto row){return accept(row);});}
    std::string summary(unsigned code)const{
        if(code==0)return {};
        if(code!=2)return "ROM_AUDIT_NOT_COMPLETED: Check the Windows build and the audit output.\n";
        const bool specific=rows_.closed()&&!contradiction_;
        const auto named=std::count_if(items_.begin(),items_.end(),[](Finding x){return x!=Finding::None;});
        if(specific&&set_absent_&&!set_bad_&&!sum_bad_&&!named)
            return "DAYTONA_SET_NOT_FOUND: Put your own Daytona USA parent set (daytona.zip) in roms. No game started.\n";
        if(!specific||set_absent_||!set_bad_||!sum_bad_||!named)
            return "ROM_SET_INCOMPLETE_OR_INCORRECT: See MAME's audit above. No specific device can be confirmed.\n";
        std::string out;
        const auto append=[&](Finding type,const char* label){
            bool any=false;
            for(unsigned i=0;i<bios_.size();++i)if(items_[i]==type){
                if(!any)out+=label;
                out+=' ';out+=bios_[i];any=true;
            }
            if(any)out+='\n';
        };
        append(Finding::Missing,"MODEL1IO_MISSING: Missing Model 1 I/O data:");
        append(Finding::Length,"MODEL1IO_BAD_LENGTH: Wrong length for Model 1 I/O:");
        append(Finding::Checksum,"MODEL1IO_BAD_CHECKSUM: Wrong checksum for Model 1 I/O:");
        out+="Use the matching data from your own Daytona set, not a renamed archive. For a split set put daytona.zip and model1io.zip in roms. A complete combined set needs no separate model1io.zip.\n";
        return out;
    }
};

// 'Queued' means the same native screen sample was fully projected and
// accepted at the MAME bridge. It does NOT identify the scene submitted
// to xrEndFrame, report the optics or physical cockpit, or validate FFB.
// 'Still' is the local writer's receipt; offline --verify-still separately
// checks the screenshot contents, same-parse audit and camera data.
class CapturedFrameReceipt {
    using U=std::uint64_t;
    struct Key {U parse=0,frame=0,sec=0,atto=0;};
    Key fresh_{},queued_{},still_{};
    bool full_=false,forwarded_=false,desktop_=false,ended_=false,complete_=false,positive_=false;
    unsigned groups_=0;
    launch_evidence_detail::Rows rows_;
    template<std::size_t N> bool matches(const std::array<std::string_view,N>& f)const noexcept{
        U p=0,v=0;
        return num(f[0],p)&&num(f[1],v)&&p&&p==fresh_.parse&&v==fresh_.frame;
    }
    static bool num(std::string_view s,U& v)noexcept{return launch_evidence_detail::num(s,v);}
    bool accept(std::string_view s)noexcept{
        using namespace launch_evidence_detail;
        if(take(s,"DaytonaVR camera screen: ")){
            std::array<std::string_view,8> f{};
            Key key;
            U geom=0,full=0,published=0,forwarded=0;
            if(!fields(s,{"parse","frame","sec","atto","geometry","full","published","forwarded"},f)||
               !num(f[0],key.parse)||key.parse<=fresh_.parse||!num(f[1],key.frame)||!num(f[2],key.sec)||
               !num(f[3],key.atto)||key.atto>=1000000000000000000ULL||
               !num(f[4],geom)||geom>5||!num(f[5],full)||full>1||!num(f[6],published)||published>1||
               !num(f[7],forwarded)||forwarded>published)return false;
            fresh_=key;full_=bool(full);forwarded_=geom==4&&bool(forwarded);
            desktop_=geom==2&&!published;ended_=complete_=positive_=false;groups_=0;
        }else if(take(s,"DaytonaVR camera raster: ")){
            std::array<std::string_view,9> f{};
            U group=0,pre=0,retain=0,project=0,corners=0,pos=0;
            if(!fields(s,{"parse","frame","group","preclip","retained","projected","corners","positive_z","origin"},f)||
               !matches(f)||ended_||!num(f[2],group)||group!=groups_+1||group>64||
               !num(f[3],pre)||!pre||pre>32768||!num(f[4],retain)||retain>pre||!num(f[5],project)||project!=retain||
               !num(f[6],corners)||corners<3*project||corners>8*project||
               !num(f[7],pos)||pos>project||f[8].find(',')==std::string_view::npos)return false;
            ++groups_;positive_=positive_||pos!=0;
        }else if(take(s,"DaytonaVR camera raster end: ")){
            std::array<std::string_view,4> f{};
            U groups=0;
            if(!fields(s,{"parse","frame","status","groups"},f)||!matches(f)||ended_||
               !num(f[3],groups)||groups!=groups_)return false;
            if(f[2]=="COMPLETE"){
                if(!groups_)return false;
                complete_=full_&&positive_;
                if(complete_&&forwarded_)queued_=fresh_;
            }else if((f[2]!="INVALID"&&f[2]!="BYPASSED")||groups_)return false;
            ended_=true;
        }else if(take(s,"DaytonaVR camera retire: ")){
            std::array<std::string_view,4> f{};
            U parse=0;
            if(!fields(s,{"parse","sec","atto","reason"},f)||!num(f[0],parse)||!parse||
               parse==fresh_.parse||parse==queued_.parse||parse==still_.parse)return false;
        }else if(take(s,"DaytonaVR rig still: ")){
            // A local write failure is not a completed image receipt.
            if(s=="WRITE_FAILED (local file not accepted).")return true;
            std::array<std::string_view,11> f{};
            U epoch=0,parse=0,frame=0,groups=0,sec=0,atto=0,lamps=0;
            if(!fields(s,{"epoch","parse","frame","sec","atto","groups","lamps","rect","bgr_fnv","cockpit","metre"},f)||
               !desktop_||!ended_||!complete_||still_.parse||!num(f[0],epoch)||!epoch||
               !num(f[1],parse)||parse!=fresh_.parse||!num(f[2],frame)||frame!=fresh_.frame||
               !num(f[3],sec)||!num(f[4],atto)||sec>fresh_.sec||
               (sec==fresh_.sec&&atto>fresh_.atto)||atto>=1000000000000000000ULL||
               !num(f[5],groups)||groups!=groups_||(f[6]!="-1"&&(!num(f[6],lamps)||lamps>15))||
               !rect(f[7])||!hex16(f[8])||f[9]!="UNVERIFIED"||f[10]!="UNVERIFIED")return false;
            still_=fresh_;
        }
        return true;
    }
public:
    void feed(std::string_view bytes)noexcept{rows_.feed(bytes,[this](auto row){return accept(row);});}
    std::string summary(bool vr,bool requested,unsigned code)const{
        const auto& k=vr?queued_:still_;
        std::string status;
        if(!requested)status="CAMERA_NOT_REQUESTED";
        else if(code||!rows_.closed()||!k.parse)status="CAMERA_FRAME_UNCONFIRMED";
        else {
            status=vr?"CAMERA_FRAME_MATCHED_QUEUED":"CAMERA_FRAME_MATCHED_STILL";
            status+=" parse="+std::to_string(k.parse)+" native_frame="+std::to_string(k.frame);
        }
        return status+"; camera origin/scale unverified; HMD_STEREO_UNVERIFIED; FFB_PHYSICAL_OFF_UNTESTED\n";
    }
};
} // namespace daytona_play
