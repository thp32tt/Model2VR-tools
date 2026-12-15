// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_play_evidence.hpp"
#include <algorithm>
#include <iostream>
using namespace daytona_play;
namespace evidence_fixture {
constexpr std::string_view missing="daytona     : epr-14869b.25 (65536 bytes) - NOT FOUND (model1io)\r\n";
constexpr std::string_view wrong_crc="daytona     : epr-14869.25 (65536 bytes) - INCORRECT CHECKSUM:\r\n";
constexpr std::string_view wrong_size="daytona     : epr-14869c.25 (65536 bytes) - INCORRECT LENGTH: 65535 bytes\r\n";
constexpr std::string_view bad_set="romset daytona is bad\r\n1 romsets found, 0 were OK.\r\n";
constexpr std::string_view screen2="DaytonaVR camera screen: parse=42 frame=24 sec=15 atto=12 geometry=2 full=1 published=0 forwarded=0\r\n";
constexpr std::string_view screen4="DaytonaVR camera screen: parse=42 frame=24 sec=15 atto=12 geometry=4 full=1 published=1 forwarded=1\r\n";
constexpr std::string_view group="DaytonaVR camera raster: parse=42 frame=24 group=1 preclip=9 retained=5 projected=5 corners=17 positive_z=5 origin=248,94\r\n";
constexpr std::string_view end="DaytonaVR camera raster end: parse=42 frame=24 status=COMPLETE groups=1\r\n";
constexpr std::string_view still="DaytonaVR rig still: epoch=1 parse=42 frame=24 sec=15 atto=11 groups=1 lamps=2 rect=8,0,496,384 bgr_fnv=face0100abcde012 cockpit=UNVERIFIED metre=UNVERIFIED\r\n";
std::string joined(std::initializer_list<std::string_view> l){std::string s;for(auto w:l)s+=w;return s;}
std::string changed(std::string s,std::string_view a,std::string_view b){
    if(auto i=s.find(a);i!=s.npos)s.replace(i,a.size(),b);
    else throw std::runtime_error("mutation not present");
    return s;
}
bool has(std::string_view s,std::string_view key){return s.find(key)!=s.npos;}

inline void TestLaunchEvidence(){
    const auto ro=[&](const std::string& result,unsigned code=2,std::size_t split=0){
        RomAuditReceipt a;a.feed(std::string_view(result).substr(0,split));a.feed(std::string_view(result).substr(split));
        return a.summary(code);
    };
    const auto diagnosis=joined({missing,wrong_crc,"EXPECTED: dummy digest\r\n   FOUND: dummy bytes\r\n",wrong_size,bad_set});
    const auto typed=ro(diagnosis);
    CHECK(has(typed,"MODEL1IO_MISSING")&&has(typed,"MODEL1IO_BAD_LENGTH")&&has(typed,"MODEL1IO_BAD_CHECKSUM")&&!has(typed,"dummy"));
    for(std::size_t i=0;i<=diagnosis.size();++i)CHECK(ro(diagnosis,2,i)==typed);
    CHECK(ro(joined({bad_set,wrong_size,wrong_crc,missing}))==typed);
    CHECK(has(ro("romset \"daytona\" not found!\n"),"DAYTONA_SET_NOT_FOUND"));
    CHECK(!has(ro("romset \"daytona\" not found!\n"),"model1io.zip"));
    CHECK(has(ro(joined({missing,bad_set})),"A complete combined set needs no separate"));
    CHECK(!has(ro(joined({missing,bad_set})),"MODEL1IO_BAD"));
    CHECK(!has(ro(joined({wrong_crc,bad_set})),"MODEL1IO_MISSING"));
    CHECK(!has(ro(joined({wrong_size,bad_set})),"MODEL1IO_MISSING"));
    CHECK(!has(ro(diagnosis,3),"MODEL1IO_")&&!has(ro(diagnosis,0),"MODEL1IO_"));
    for(const auto& x:{joined({missing}),joined({missing,missing,bad_set}),changed(diagnosis,"epr-14869b","epr-14869d"),
         changed(diagnosis,"65536","65535"),changed(diagnosis,"NOT FOUND (model1io)","NOT FOUND (other)"),
         changed(diagnosis,"0 were OK.","1 were OK."),diagnosis.substr(0,diagnosis.size()-1)}){
        CHECK(!has(ro(x),"MODEL1IO_MISSING"));
    }
    // All combinations of fingerprint failure per BIOS, all output orders.
    // There's no directory existence or user bytes in these fixtures.
    unsigned firmware_cases=0;
    constexpr const char* names[]={"epr-14869.25","epr-14869b.25","epr-14869c.25"};
    constexpr const char* outcomes[]={"","NOT FOUND (model1io)","INCORRECT LENGTH: 0 bytes","INCORRECT CHECKSUM:"};
    for(unsigned codes=0;codes<64;++codes){
        std::array<unsigned,3> order{0,1,2};
        do{
            std::string raw;
            unsigned mask=0;
            for(unsigned i:order){
                auto code=(codes>>(i*2))&3;
                if(!code)continue;
                raw+="daytona     : ";raw+=names[i];raw+=" (65536 bytes) - ";raw+=outcomes[code];raw+='\n';
                mask|=1u<<code;
            }
            raw+=bad_set;
            const auto result=ro(raw);
            CHECK(has(result,"MODEL1IO_MISSING:")==bool(mask&2));
            CHECK(has(result,"MODEL1IO_BAD_LENGTH:")==bool(mask&4));
            CHECK(has(result,"MODEL1IO_BAD_CHECKSUM:")==bool(mask&8));
            ++firmware_cases;
        }while(std::next_permutation(order.begin(),order.end()));
    }
    CHECK(!has(ro(diagnosis+"romset daytona is good\n"),"MODEL1IO_"));
    const auto frame=[&](const std::string& s,bool vr=true,bool log=true,unsigned rc=0,std::size_t at=0){
        CapturedFrameReceipt f;
        f.feed(std::string_view(s).substr(0,at));f.feed(std::string_view(s).substr(at));
        return f.summary(vr,log,rc);
    };
    const auto q=joined({screen4,group,end});
    const auto d=joined({screen2,group,end,still});
    CHECK(has(frame(q),"CAMERA_FRAME_MATCHED_QUEUED")&&has(frame(d,false),"CAMERA_FRAME_MATCHED_STILL"));
    CHECK(has(frame(q),"HMD_STEREO_UNVERIFIED")&&has(frame(q),"FFB_PHYSICAL_OFF_UNTESTED"));
    CHECK(has(frame(q,true,false),"CAMERA_NOT_REQUESTED"));
    CHECK(!has(frame(q,true,true,7),"CAMERA_FRAME_MATCHED"));
    for(std::size_t i=0;i<=q.size();++i)CHECK(frame(q,true,true,0,i)==frame(q));
    for(std::size_t i=0;i<=d.size();++i)CHECK(frame(d,false,true,0,i)==frame(d,false));
    for(const auto& x:{joined({screen4,end}),joined({screen4,group}),
        joined({screen4,end,group}),joined({screen4,group,group,end}),changed(q,"full=1","full=0"),
        changed(q,"geometry=4","geometry=3"),changed(q,"published=1","published=0"),changed(q,"forwarded=1","forwarded=0"),
        changed(q,"positive_z=5","positive_z=0"),changed(q,"COMPLETE","INVALID"),changed(q,"retained=5","retained=6"),
        changed(q,"frame=24 status","frame=23 status"),changed(q,"parse=42 frame=24 status","parse=41 frame=24 status"),q.substr(0,q.size()-1),
        joined({q,"DaytonaVR camera retire: parse=42 sec=15 atto=100 reason=exit\n"})}){
        CHECK(!has(frame(x),"CAMERA_FRAME_MATCHED"));
    }
    for(const auto& x:{joined({screen2,group,end}), joined({screen2,group,end,still,still}), joined({still,screen2,group,end}),
        changed(d,"bgr_fnv=face0100","bgr_fnv=zzzzzzzz"),changed(d,"frame=24 sec=15 atto=11","frame=25 sec=15 atto=11")}){
        CHECK(!has(frame(x,false),"CAMERA_FRAME_MATCHED"));
    }
    CHECK(!has(frame(q,false),"CAMERA_FRAME_MATCHED")&&!has(frame(d,true),"CAMERA_FRAME_MATCHED"));
    std::cout<<"PASS native-typed ROM and camera/HMD/FFB distinctions: "<<firmware_cases
             <<" BIOS combinations/orders; "<<diagnosis.size()+q.size()+d.size()+3
             <<" separate pipe splits; no hardware proof\n";
}
} // namespace evidence_fixture
