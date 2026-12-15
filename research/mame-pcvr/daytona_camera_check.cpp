// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_view_profile.hpp"
#include "model2vr_geometry_source.hpp"
#include <cstdio>
#include <charconv>
#include <string_view>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
using namespace model2vr_mame;
namespace {
void Require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
template<class... T> bool ReadFields(const std::string& line,T&... values){
    std::istringstream in(line);in.imbue(std::locale::classic());
    if(!(DaytonaReadCameraField(in,values)&&...))return false;
    in>>std::ws;return in.eof();
}
struct Group {
    DaytonaBridgeProfile p{};
    unsigned kind=0,polys=0,corners=0;
    float zmin=0,zmax=0,xmin=0,xmax=0,ymin=0,ymax=0;
    bool xy_observed=false;
};
struct Record {std::int64_t id=0,sec=0,atto=0,epoch=0;unsigned polygons=0;std::vector<Group> groups;};
std::vector<Record> ReadTrace(const std::filesystem::path& path){
    Require(std::filesystem::is_regular_file(path),"not a regular camera trace");
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    Require(bool(in)&&in.tellg()>0&&in.tellg()<=16*1024*1024,"missing or oversized camera trace");
    in.seekg(0);std::string line;std::size_t total_bytes=0;
    auto next=[&](){
        line.clear();char c=0;
        while(in.get(c)){
            Require(++total_bytes<=16*1024*1024&&c!='\0',"oversized or invalid camera trace");
            if(c=='\n'){if(!line.empty()&&line.back()=='\r')line.pop_back();return true;}
            Require(line.size()<1024,"oversized camera trace row");line.push_back(c);
        }
        Require(line.empty()&&in.eof()&&!in.bad(),"partial or invalid camera trace row");return false;
    };
    Require(next()&&(line=="M2CAMERA1\tdaytona"||line=="M2CAMERA2\tdaytona"||line=="M2CAMERA3\tdaytona"),"invalid camera trace header");
    const bool epoch_observed=line=="M2CAMERA3\tdaytona";
    const bool xy_observed=epoch_observed||line=="M2CAMERA2\tdaytona";
    std::vector<Record> records;
    while(next()){
        Record record;std::string tag;unsigned n=0,total=0;
        const bool begin_ok=epoch_observed?ReadFields(line,tag,record.id,record.sec,record.atto,n,total,record.epoch):
            ReadFields(line,tag,record.id,record.sec,record.atto,n,total);
        Require(begin_ok&&(!epoch_observed||record.epoch>0)&&tag=="BEGIN"&&record.id>0&&
            (records.empty()||record.id>records.back().id)&&records.size()<600&&record.sec>=0&&record.atto>=0&&
            record.atto<1000000000000000000LL&&n>0&&n<=64&&total>0&&total<=32768,"invalid camera record begin");
        if(epoch_observed&&!records.empty()){
            const auto& prior=records.back();
            Require(record.epoch>=prior.epoch&&(record.epoch!=prior.epoch||
                record.sec>prior.sec||(record.sec==prior.sec&&record.atto>=prior.atto)),
                "camera epoch or same-epoch timestamp moved backwards");
        }
        unsigned sum=0;
        for(unsigned i=0;i<n;++i){
            Group g;auto& p=g.p;p.size=sizeof(p);p.version=DAYTONA_BRIDGE_VERSION;
            Require(next(),"incomplete camera group");
            const bool parsed=xy_observed?
                ReadFields(line,tag,p.window,p.viewport[0],p.viewport[1],p.viewport[2],p.viewport[3],
                    p.center[0],p.center[1],g.kind,p.focus[0],p.focus[1],g.polys,g.corners,g.zmin,g.zmax,g.xmin,g.xmax,g.ymin,g.ymax):
                ReadFields(line,tag,p.window,p.viewport[0],p.viewport[1],p.viewport[2],p.viewport[3],
                    p.center[0],p.center[1],g.kind,p.focus[0],p.focus[1],g.polys,g.corners,g.zmin,g.zmax);
            g.xy_observed=xy_observed;
            Require(parsed&&(!xy_observed||(std::isfinite(g.xmin)&&std::isfinite(g.xmax)&&g.xmin<=g.xmax&&
                std::isfinite(g.ymin)&&std::isfinite(g.ymax)&&g.ymin<=g.ymax))&&tag=="G"&&
                p.window>=0&&p.window<=255&&DaytonaWindowCoordinatesRepresentable(ConvertDaytonaBridgeProfile(p))&&
                g.kind<=2&&std::isfinite(p.focus[0])&&std::isfinite(p.focus[1])&&
                std::isfinite(g.zmin)&&std::isfinite(g.zmax)&&g.zmin<=g.zmax&&g.polys>0&&g.polys<=total-sum&&
                g.corners>=3*g.polys&&g.corners<=4*g.polys,"invalid camera group");
            if(epoch_observed){
                // Native V3 uses DaytonaGeometrySourceValid before collecting
                // and merges equal (window, viewport, center, kind, focus)
                // keys BEFORE computing each group's counters and extrema.
                // Matrix elements are not serialized; check represented
                // source fields only, never claim matrix provenance.
                GeometrySource source{};
                source.kind=static_cast<GeometryKind>(g.kind);
                source.focus_x=p.focus[0];source.focus_y=p.focus[1];
                Require(DaytonaGeometrySourceValid(source),"inconsistent camera group kind and focus");
                const auto key=ConvertDaytonaBridgeProfile(p);
                for(const auto& prior:record.groups){
                    const auto other=ConvertDaytonaBridgeProfile(prior.p);
                    Require(prior.kind!=g.kind||key.focus!=other.focus||
                        !SameDaytonaView(key,other.window,other.viewport,other.center),
                        "duplicate native camera group key");
                }
            }
            sum+=g.polys;record.groups.push_back(g);
        }
        std::int64_t end=0;
        Require(sum==total&&next()&&ReadFields(line,tag,end)&&tag=="END"&&end==record.id,"incomplete camera record");
        record.polygons=sum;records.push_back(std::move(record));
    }
    Require(in.eof()&&!in.bad()&&!records.empty(),"no complete camera records");return records;
}
// Validate the complete capture first, then scope analysis to one observed
// native lifecycle epoch. A legacy trace or absent epoch cannot be selected.
std::vector<Record> SelectEpoch(std::vector<Record> records,const std::string& option,const std::string& value){
    std::int64_t epoch=0;
    Require(option=="--epoch"&&ReadFields(value,epoch)&&epoch>0,"invalid camera epoch selection");
    Require(records.front().epoch>0,"legacy trace has no observed camera epochs");
    records.erase(std::remove_if(records.begin(),records.end(),[&](const Record& r){return r.epoch!=epoch;}),records.end());
    Require(!records.empty(),"selected camera epoch was not observed");
    return records;
}
enum class Match { Absent, Mixed, Match };
Match MatchRecord(const Record& r,const DaytonaViewProfile& p,unsigned* selected=nullptr){
    unsigned polygons=0;
    if(selected)*selected=0;
    for(const auto& g:r.groups){
        const auto q=ConvertDaytonaBridgeProfile(g.p);
        const auto match=DaytonaClassifyView(p,q.window,q.viewport,q.center,g.kind==1,q.focus[0],q.focus[1]);
        if(match==DaytonaViewMatch::Mixed)return Match::Mixed;
        if(match==DaytonaViewMatch::Match)polygons+=g.polys;
    }
    if(selected)*selected=polygons;
    return polygons?Match::Match:Match::Absent;
}
bool Candidate(const Record& r,const Group& g){
    const auto& p=g.p;
    if(g.kind!=1||!DaytonaWindowKeyValid(ConvertDaytonaBridgeProfile(p))||!Bounded(p.focus[0])||!Bounded(p.focus[1])||
       std::abs(p.focus[0])<1e-6||std::abs(p.focus[1])<1e-6)return false;
    return MatchRecord(r,ConvertDaytonaBridgeProfile(p))==Match::Match;
}
// Diagnostic only: corroborate declared source metadata with the exact
// local bitmap payload, not with a nearby auto-stop screenshot.
std::string WitnessBytes(const std::filesystem::path& p,std::size_t max){
    Require(std::filesystem::is_regular_file(p),"expected an ordinary local witness file");
    std::ifstream f(p,std::ios::binary|std::ios::ate);
    const auto n=f.tellg();
    Require(bool(f)&&n>0&&static_cast<std::uintmax_t>(n)<=max,"missing or oversized witness file");
    std::string bytes(static_cast<std::size_t>(n),'\0');f.seekg(0);
    Require(bool(f.read(bytes.data(),static_cast<std::streamsize>(n)))&&f.peek()==std::char_traits<char>::eof()&&
        !f.bad(),"changed, short or invalid witness file");
    return bytes;
}
template<class T> T RigNumber(std::string_view word,int radix=10){
    T value{};
    const auto parsed=std::from_chars(word.data(),word.data()+word.size(),value,radix);
    Require(parsed.ptr==word.data()+word.size()&&parsed.ec==std::errc{}&&!word.empty(),"invalid witness number");
    return value;
}
template<std::size_t N> auto RigSplit(std::string_view line,char delim){
    std::array<std::string_view,N> out{};
    for(std::size_t i=0;i<N;++i){
        const auto at=line.find(delim);
        Require((at==std::string_view::npos)==(i==N-1),"wrong witness field count");
        out[i]=line.substr(0,at);
        if(at!=std::string_view::npos)line.remove_prefix(at+1);
    }
    return out;
}
template<std::size_t N> auto RigFields(std::string_view line,const char* const (&keys)[N]){
    auto out=RigSplit<N>(line,' ');
    for(std::size_t i=0;i<N;++i){
        const std::string_view k(keys[i]);
        Require(out[i].size()>k.size()+1&&out[i].substr(0,k.size())==k&&out[i][k.size()]=='=',"unexpected witness field");
        out[i].remove_prefix(k.size()+1);
    }
    return out;
}
template<class F> void RigLogLines(std::string_view bytes,const F& accept){
    Require(!bytes.empty()&&bytes.back()=='\n'&&bytes.find('\0')==std::string_view::npos,"truncated or invalid witness log");
    for(std::size_t offset=0;offset<bytes.size();){
        const auto end=bytes.find('\n',offset);
        auto row=bytes.substr(offset,end-offset);
        if(!row.empty()&&row.back()=='\r')row.remove_suffix(1);
        accept(row,offset);
        offset=end+1;
    }
}
void VerifyRigStill(const std::vector<Record>& records,const std::filesystem::path& log,
                    const std::filesystem::path& bitmap){
    const auto bytes=WitnessBytes(log,16*1024*1024);
    const std::string_view marker="DaytonaVR rig still: ";
    std::size_t at=0;std::string_view receipt;
    RigLogLines(bytes,[&](std::string_view row,std::size_t offset){
        if(row.substr(0,marker.size())==marker){
            Require(receipt.empty()&&row.size()>marker.size()&&row.size()<512,"duplicate or invalid still receipt");
            at=offset;receipt=row.substr(marker.size());
        }
    });
    Require(!receipt.empty(),"no exact native still receipt; a timed screenshot alone cannot establish this");
    auto f=RigFields(receipt,{"epoch","parse","frame","sec","atto","groups","lamps","rect","bgr_fnv","cockpit","metre"});
    const auto epoch=RigNumber<std::int64_t>(f[0]),id=RigNumber<std::int64_t>(f[1]);
    const auto frame=RigNumber<std::uint64_t>(f[2]);const auto sec=RigNumber<std::int64_t>(f[3]),atto=RigNumber<std::int64_t>(f[4]);
    const auto n=RigNumber<unsigned>(f[5]);const auto lamps=RigNumber<int>(f[6]);
    const auto rect=RigSplit<4>(f[7],',');
    const auto x=RigNumber<unsigned>(rect[0]),y=RigNumber<unsigned>(rect[1]);
    const auto w=RigNumber<unsigned>(rect[2]),h=RigNumber<unsigned>(rect[3]);
    Require(x<=4096&&y<=4096&&w&&w<=1024&&h&&h<=768&&lamps>=-1&&lamps<=15&&
        f[8].size()==16&&f[9]=="UNVERIFIED"&&f[10]=="UNVERIFIED","invalid native still receipt");
    const auto digest=RigNumber<std::uint64_t>(f[8],16);
    const auto rec=std::find_if(records.begin(),records.end(),[&](const Record& r){return r.id==id;});
    Require(id>0&&epoch>0&&rec!=records.end()&&rec->epoch==epoch&&rec->sec==sec&&rec->atto==atto&&n==rec->groups.size(),
        "no exact still parse/epoch/camera metadata match");
    const auto bmp=WitnessBytes(bitmap,54+1024*768*3);
    const unsigned stride=(w*3+3)&~3u,body=stride*h;
    Require(bmp.size()==54+body&&bmp[0]=='B'&&bmp[1]=='M',"bitmap length or type differs from receipt");
    const auto read=[&](unsigned i){std::uint32_t v=0;for(unsigned k=0;k<4;++k)v|=std::uint32_t(static_cast<unsigned char>(bmp[i+k]))<<(8*k);return v;};
    Require(read(2)==bmp.size()&&read(6)==0&&read(10)==54&&read(14)==40&&read(18)==w&&read(22)==h&&
        read(26)==(1u|(24u<<16))&&read(30)==0&&read(34)==body&&read(38)==0&&read(42)==0&&read(46)==0&&read(50)==0,
        "wrong native witness BMP fields");
    std::uint64_t fp=14695981039346656037ULL;
    for(unsigned i=0;i<body;++i){
        const auto byte=static_cast<unsigned char>(bmp[54+i]);
        Require(i%stride<3*w||!byte,"nonzero witness line padding");
        fp=(fp^byte)*1099511628211ULL;
    }
    Require(fp==digest,"native still pixel fingerprint mismatch");
    bool screen=false,closed=false,has_forward_object=false,saw_lamps=false;
    std::array<unsigned,64> positives{};
    std::array<std::array<int,2>,64> raster_origin{};
    unsigned seen=0;
    const auto for_key=[&](const auto& fields,bool frame_needed=true){
        if(RigNumber<std::int64_t>(fields[0])!=id)return false;
        if(frame_needed)Require(RigNumber<std::uint64_t>(fields[1])==frame,"still raster frame identity mismatch");
        return true;
    };
    RigLogLines(bytes,[&](std::string_view row,std::size_t offset){
        const auto rest=[&](std::string_view p){return row.substr(0,p.size())==p?row.substr(p.size()):std::string_view{};};
        if(auto a=rest("DaytonaVR camera screen: ");!a.empty()){
            const auto fields=RigFields(a,{"parse","frame","sec","atto","geometry","full","published","forwarded"});
            if(!for_key(fields))return;
            const auto ss=RigNumber<std::int64_t>(fields[2]),sa=RigNumber<std::int64_t>(fields[3]);
            Require(!screen&&offset<at&&ss>=sec&&sa>=0&&sa<1000000000000000000LL&&(ss>sec||sa>=atto)&&
                fields[4]=="2"&&fields[5]=="1"&&fields[6]=="0"&&fields[7]=="0","not a fresh full desktop screen for this witness");
            screen=true;
        }else if(auto a=rest("DaytonaVR camera retire: ");!a.empty()){
            const auto fields=RigFields(a,{"parse","sec","atto","reason"});
            Require(!for_key(fields,false),"still camera parse was retired");
        }else if(auto a=rest("DaytonaVR camera raster: ");!a.empty()){
            const auto fields=RigFields(a,{"parse","frame","group","preclip","retained","projected","corners","positive_z","origin"});
            if(!for_key(fields))return;
            const auto group=RigNumber<unsigned>(fields[2]),pre=RigNumber<unsigned>(fields[3]),keep=RigNumber<unsigned>(fields[4]);
            const auto got=RigNumber<unsigned>(fields[5]),corners=RigNumber<unsigned>(fields[6]),positive=RigNumber<unsigned>(fields[7]);
            Require(screen&&!closed&&offset<at&&group==seen+1&&group<=n&&pre==rec->groups[seen].polys&&
                keep<=pre&&got==keep&&corners>=3*got&&corners<=8*got&&positive<=got,"inconsistent native projected raster group");
            const auto origin=RigSplit<2>(fields[8],',');
            const auto ox=RigNumber<int>(origin[0]),oy=RigNumber<int>(origin[1]);
            Require(ox>=-100000&&ox<=100000&&oy>=-100000&&oy<=100000,"invalid raster principal point");
            raster_origin[seen]={ox,oy};
            positives[seen]=positive;
            const auto& g=rec->groups[seen++];
            if(g.kind==1&&g.p.focus[0]!=0&&g.p.focus[1]!=0&&positive)has_forward_object=true;
        }else if(auto a=rest("DaytonaVR camera raster end: ");!a.empty()){
            const auto fields=RigFields(a,{"parse","frame","status","groups"});
            if(!for_key(fields))return;
            Require(screen&&!closed&&offset<at&&fields[2]=="COMPLETE"&&RigNumber<unsigned>(fields[3])==n&&seen==n,
                "missing complete raster witness");
            closed=true;
        }else if(auto a=rest("DaytonaVR cabinet lamps: ");!a.empty()){
            const auto fields=RigFields(a,{"epoch","parse","frame","vr_mask","cockpit"});
            if(RigNumber<std::int64_t>(fields[1])!=id)return;
            Require(screen&&closed&&!saw_lamps&&offset<at&&lamps>=0&&RigNumber<int>(fields[3])==lamps&&
                RigNumber<std::int64_t>(fields[0])==epoch&&RigNumber<std::uint64_t>(fields[2])==frame&&fields[4]=="UNVERIFIED",
                "mismatched cabinet lamp corroboration");
            saw_lamps=true;
        }
    });
    Require(screen&&closed&&has_forward_object&&saw_lamps==(lamps>=0),"incomplete visual raster evidence");
    const auto dx=raster_origin[0][0]-rec->groups[0].p.center[0],dy=raster_origin[0][1]-(384-rec->groups[0].p.center[1]);
    for(unsigned i=0;i<n;++i)Require(raster_origin[i][0]-rec->groups[i].p.center[0]==dx&&
        raster_origin[i][1]-(384-rec->groups[i].p.center[1])==dy,"inconsistent CRTC offsets");
    std::cout<<"matched_current_native_bitmap\t"<<epoch<<'\t'<<id<<'\t'<<frame<<'\t'<<w<<'\t'<<h<<'\n';
    for(unsigned i=0;i<n;++i)if(positives[i]&&Candidate(*rec,rec->groups[i]))
        std::cout<<"candidate_group\t"<<i+1<<"\tprincipal_in_still\t"<<raster_origin[i][0]-int(x)<<
            '\t'<<raster_origin[i][1]-int(y)<<'\n';
    std::cout<<"cockpit_identity\tUNVERIFIED\nunits_per_m\tUNIDENTIFIABLE\nphysical_calibration\tUNTESTED\n";
}

// Projection geometry only. The pre-CRTC principal point is not a physical
// camera position. For positive depth the MAME object perspective origin
// is the ray intersection in de-focused camera space, not the driver's seat.
void AuditRig(const std::vector<Record>& records,const std::string& parse,const std::string& group,
              const std::filesystem::path* references){
    std::int64_t id=0;unsigned index=0;
    Require(ReadFields(parse,id)&&ReadFields(group,index)&&id>0&&index,"invalid rig key");
    const auto r=std::find_if(records.begin(),records.end(),[&](const Record& a){return a.id==id;});
    Require(r!=records.end()&&r->epoch>0&&index<=r->groups.size(),"rig needs an observed epoch/parse/group");
    const auto& g=r->groups[index-1];
    Require(Candidate(*r,g)&&g.xy_observed&&g.zmax>0,"rig needs an unambiguous object group");
    auto p=ConvertDaytonaBridgeProfile(g.p);
    p.axes={p.focus[0]>0?1:-1,p.focus[1]>0?2:-2,-3};
    p.origin_source={0,0,0};
    if(references){
        // Require at least two distinct rulers using focused source endpoints.
        // Bounds are a necessary check, NOT proof of vertex correspondence.
        Require(std::filesystem::is_regular_file(*references)&&std::filesystem::file_size(*references)<=65536,
                "invalid or oversized ruler file");
        std::ifstream in(*references,std::ios::binary);std::string row,tag;
        std::int64_t epoch=0,record=0;unsigned n=0;
        Require(bool(std::getline(in,row))&&ReadFields(row,tag,epoch,record,n)&&tag=="M2RIG1"&&
                epoch==r->epoch&&record==r->id&&n==index,"mismatched rig epoch/parse/group");
        using Point=std::array<double,3>;
        struct Ruler {std::string key; Point a,b;double metres;};
        std::vector<Ruler> rulers;std::vector<double> ratios;
        const auto raw=[&](const Point& v){
            Require(v[0]>=g.xmin&&v[0]<=g.xmax&&v[1]>=g.ymin&&v[1]<=g.ymax&&
                    v[2]>=g.zmin&&v[2]<=g.zmax&&v[2]>0,"ruler outside source bounds");
            return Point{v[0]/p.focus[0],v[1]/p.focus[1],v[2]};
        };
        const auto distance=[](const Point& a,const Point& b){
            return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
        };
        while(std::getline(in,row)){
            Ruler m{};auto& a=m.a;auto& b=m.b;
            Require(rulers.size()<128&&row.size()<=1024&&
                    ReadFields(row,m.key,m.metres,a[0],a[1],a[2],b[0],b[1],b[2])&&
                    !m.key.empty()&&m.key.size()<=64&&m.key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")==std::string::npos&&
                    Bounded(m.metres)&&m.metres>0,"invalid physical ruler");
            a=raw(a);b=raw(b);
            if(b<a)std::swap(a,b);
            for(const auto& prior:rulers)Require(prior.key!=m.key&&(prior.a!=a||prior.b!=b),"duplicate ruler");
            const double ratio=distance(a,b)/m.metres;
            Require(std::isfinite(ratio)&&ratio>=.0001&&ratio<=1e6,"invalid units per metre");
            rulers.push_back(m);ratios.push_back(ratio);
        }
        Require(in.eof()&&!in.bad()&&ratios.size()>=2,"need two independent physical references");
        std::sort(ratios.begin(),ratios.end());
        p.units_per_m=(ratios[ratios.size()/2]+ratios[(ratios.size()-1)/2])/2;
        // Existing tools/build_daytona_camera_profile.py scale policy, now
        // checked through the native tracking transform. Do not write a rig.
        for(const auto& m:rulers){
            Point a{},b{};
            Require(DaytonaSourceToTracking(p,m.a,a)&&DaytonaSourceToTracking(p,m.b,b)&&
                    std::abs(distance(a,b)/m.metres-1)<=.03,"metric references disagree");
        }
    }
    std::cout.imbue(std::locale::classic());
    std::cout<<std::setprecision(std::numeric_limits<double>::max_digits10)
             <<"epoch_parse_group\t"<<r->epoch<<'\t'<<r->id<<'\t'<<index<<'\n'
             <<"principal_before_crtc\t"<<p.center[0]<<'\t'<<384-p.center[1]<<'\n'
             <<"optical_axes\t"<<p.axes[0]<<'\t'<<p.axes[1]<<"\t-3\n"
             <<"optical_origin\t0\t0\t0\n";
    if(references)std::cout<<"conditional_units_per_m\t"<<p.units_per_m<<"\nlandmark_identity\tUNVERIFIED\n";
    else std::cout<<"units_per_m\tUNIDENTIFIABLE\n";
    std::cout<<"cockpit_identity\tUNTESTED\nphysical_calibration\tUNTESTED\n";
    // An audit never manufactures a launch profile. Two entered rulers
    // can agree numerically without identifying actual cockpit landmarks.
    std::cout<<"game_hmd_start\t"<<(references?"HOLD_LANDMARK_IDENTITY":"HOLD_METRIC_REFERENCES")<<'\n';
}

void Prefix(std::ostream& out,const DaytonaBridgeProfile& p){
    out<<p.window;for(auto v:p.viewport)out<<' '<<v;for(auto v:p.center)out<<' '<<v;
    for(auto v:p.focus)out<<' '<<v;
}
void Inspect(const std::vector<Record>& records,bool linked){
    std::cout.imbue(std::locale::classic());std::cout<<std::setprecision(std::numeric_limits<float>::max_digits10);
    std::cout<<"parse\tgroup\tadmission\tobserved window viewport center focus\tpolygons\tzmin\tzmax\tsec\tatto\n";
    for(const auto& r:records)for(std::size_t i=0;i<r.groups.size();++i){const auto& g=r.groups[i];
        std::cout<<r.id<<'\t'<<i+1<<'\t'<<(Candidate(r,g)?"CANDIDATE":"REJECTED")<<'\t';
        Prefix(std::cout,g.p);std::cout<<'\t'<<g.polys<<'\t'<<g.zmin<<'\t'<<g.zmax<<'\t'<<r.sec<<'\t'<<r.atto<<'\n';}
    std::cout<<"capture_records\t"<<records.size()<<"\ncapture_last_parse\t"<<records.back().id
             <<"\ncapture_native_epochs\t"<<(records.front().epoch?1:0)<<'\n';
    if(records.front().epoch)for(const auto& r:records)
        std::cout<<"capture_parse\t"<<r.id<<'\t'<<r.sec<<'\t'<<r.atto<<'\n';
    // Capture may start well after startup. Compare transitions, not
    // absolute camera epochs or elapsed time, against the V6 callbacks.
    if(linked&&records.front().epoch){
        auto prior=records.front().epoch;
        for(const auto& r:records){
            std::cout<<"capture_parse_step\t"<<r.id<<'\t'<<r.epoch-prior<<'\n';
            prior=r.epoch;
        }
    }
    std::cout<<"Observed metadata only; camera axes and metric calibration UNTESTED\n";
}
// Only object groups admitted by the same live view/focus predicate can
// have focus undone. These are aggregate ranges, not paired landmarks.
void Bounds(const std::vector<Record>& records){
    std::cout.imbue(std::locale::classic());
    std::cout<<std::setprecision(std::numeric_limits<double>::max_digits10);
    std::cout<<"parse\tgroup\tadmission\tsource_x_min\tsource_x_max\tsource_y_min\tsource_y_max\tsource_z_min\tsource_z_max\n";
    for(const auto& r:records)for(std::size_t i=0;i<r.groups.size();++i){
        const auto& g=r.groups[i];const bool candidate=Candidate(r,g);
        std::cout<<r.id<<'\t'<<i+1<<'\t';
        if(!candidate)std::cout<<"REJECTED\tNA\tNA\tNA\tNA\tNA\tNA\n";
        else if(!g.xy_observed)std::cout<<"LEGACY_DEPTH_ONLY\tNA\tNA\tNA\tNA\t"<<g.zmin<<'\t'<<g.zmax<<'\n';
        else{
            const double xa=double(g.xmin)/g.p.focus[0],xb=double(g.xmax)/g.p.focus[0];
            const double ya=double(g.ymin)/g.p.focus[1],yb=double(g.ymax)/g.p.focus[1];
            std::cout<<"OBSERVED\t"<<std::min(xa,xb)<<'\t'<<std::max(xa,xb)<<'\t'
                <<std::min(ya,yb)<<'\t'<<std::max(ya,yb)<<'\t'<<g.zmin<<'\t'<<g.zmax<<'\n';
        }
    }
    std::cout<<"Aggregate source bounds only; no paired landmarks, camera origin, axes or metric calibration established\n";
}
// Summarize exact observed view/focus keys across all complete records.
// MatchRecord shares the live renderer's admission predicates; no inference
// of cockpit, physical axes, metric scale or chronology across resets.
void Candidates(const std::vector<Record>& records){
    struct CandidateCount {
        DaytonaBridgeProfile p{};
        unsigned matched=0,mixed=0,absent=0,majority=0;
        std::uint64_t selected=0,on_matches=0;
    };
    std::vector<CandidateCount> keys;
    for(const auto& r:records)for(const auto& g:r.groups){
        if(!Candidate(r,g))continue;
        const auto p=ConvertDaytonaBridgeProfile(g.p);
        const auto it=std::find_if(keys.begin(),keys.end(),[&](const CandidateCount& k){
            const auto q=ConvertDaytonaBridgeProfile(k.p);
            return SameDaytonaView(p,q.window,q.viewport,q.center)&&p.focus==q.focus;
        });
        if(it==keys.end()){
            Require(keys.size()<256,"too many distinct camera candidates; capture a shorter stable scene");
            keys.push_back({g.p});
        }
    }
    // Use a common denominator across keys. A frequent, sparse overlay
    // can outnumber observations of the dense scene. Never credit partial
    // geometry from a mixed record, or infer area from a polygon count.
    std::uint64_t scene_polygons=0;
    for(const auto& r:records)scene_polygons+=r.polygons;
    for(auto& k:keys)for(const auto& r:records){
        unsigned selected=0;
        switch(MatchRecord(r,ConvertDaytonaBridgeProfile(k.p),&selected)){
            case Match::Match:
                ++k.matched;k.selected+=selected;k.on_matches+=r.polygons;
                if(selected>r.polygons/2)++k.majority;
                break;
            case Match::Mixed: ++k.mixed;break;
            case Match::Absent: ++k.absent;break;
        }
    }
    std::stable_sort(keys.begin(),keys.end(),[](const CandidateCount& a,const CandidateCount& b){
        if(a.selected!=b.selected)return a.selected>b.selected;
        return a.matched!=b.matched?a.matched>b.matched:a.mixed<b.mixed;
    });
    std::cout.imbue(std::locale::classic());
    std::cout<<std::setprecision(std::numeric_limits<float>::max_digits10);
    std::cout<<"observed window viewport center focus\tmatched\tmixed\tabsent\trecords"
             <<"\tselected_polygons\tscene_polygons_on_matches\tall_scene_polygons\tmajority_records\n";
    for(const auto& k:keys){
        Prefix(std::cout,k.p);
        std::cout<<'\t'<<k.matched<<'\t'<<k.mixed<<'\t'<<k.absent<<'\t'<<records.size()
                 <<'\t'<<k.selected<<'\t'<<k.on_matches<<'\t'<<scene_polygons<<'\t'<<k.majority<<'\n';
    }
    std::cout<<"Metadata coverage only; camera axes and metric calibration UNTESTED\n";
}
// A large total can combine unrelated views before and after interruptions.
// Return only adjacent native samples with the same renderer-admissible key
// owning a strict majority. A tie, mixed key, skipped parse or lifecycle
// change is a boundary. Sampling cadence is supplied, never inferred.
void MajorityRuns(const std::vector<Record>& records,const std::string& interval){
    int step=0;
    Require(ReadFields(interval,step)&&step>=1&&step<=60,"invalid camera sample interval");
    Require(records.front().epoch>0,"majority runs require observed native camera epochs");
    std::cout.imbue(std::locale::classic());
    std::cout<<std::setprecision(std::numeric_limits<float>::max_digits10);
    std::cout<<"epoch\tfirst_parse\tfirst_group\tlast_parse\tobservations\tfirst_sec\tfirst_atto\tlast_sec\tlast_atto"
               "\tselected_polygons\tscene_polygons\tobserved window viewport center focus\n";
    std::size_t first=0,group=0;
    std::uint64_t selected=0,scene=0;
    auto flush=[&](std::size_t end){
        if(!selected)return;
        const auto& a=records[first];const auto& b=records[end-1];
        std::cout<<a.epoch<<'\t'<<a.id<<'\t'<<group+1<<'\t'<<b.id<<'\t'<<end-first
                 <<'\t'<<a.sec<<'\t'<<a.atto<<'\t'<<b.sec<<'\t'<<b.atto<<'\t'<<selected<<'\t'<<scene<<'\t';
        Prefix(std::cout,a.groups[group].p);std::cout<<'\n';
        selected=scene=0;
    };
    for(std::size_t i=0;i<records.size();++i){
        const auto& r=records[i];
        const auto hit=std::find_if(r.groups.begin(),r.groups.end(),[&](const Group& g){
            return g.polys>r.polygons/2&&Candidate(r,g);
        });
        if(hit==r.groups.end()){flush(i);continue;}
        if(selected){
            const auto& prev=records[i-1];
            const auto key=ConvertDaytonaBridgeProfile(records[first].groups[group].p);
            const auto next=ConvertDaytonaBridgeProfile(hit->p);
            if(prev.epoch!=r.epoch||r.id-prev.id!=step||
               !SameDaytonaView(key,next.window,next.viewport,next.center)||key.focus!=next.focus)
                flush(i);
        }
        if(!selected){first=i;group=static_cast<std::size_t>(hit-r.groups.begin());}
        selected+=hit->polys;scene+=r.polygons;
    }
    flush(records.size());
    std::cout<<"Adjacent sampled majorities only; continuity between samples, cockpit identity and calibration UNTESTED\n";
}
// Explicit native callback epochs, not inferred resets from emulated time.
// A skipped epoch need not have any captured geometry.
void Epochs(const std::vector<Record>& records){
    std::cout<<"epoch\tfirst_parse\tlast_parse\tobservations\tfirst_sec\tfirst_atto\tlast_sec\tlast_atto\n";
    if(!records.front().epoch){
        std::cout<<"UNKNOWN\tNA\tNA\t"<<records.size()<<"\tNA\tNA\tNA\tNA\n";
        std::cout<<"Legacy trace: lifecycle epochs unobserved\n";return;
    }
    for(std::size_t i=0;i<records.size();){
        std::size_t end=i+1;
        while(end<records.size()&&records[end].epoch==records[i].epoch)++end;
        const auto& a=records[i];const auto& b=records[end-1];
        std::cout<<a.epoch<<'\t'<<a.id<<'\t'<<b.id<<'\t'<<(end-i)<<'\t'
            <<a.sec<<'\t'<<a.atto<<'\t'<<b.sec<<'\t'<<b.atto<<'\n';
        i=end;
    }
    std::cout<<"Observed callback epochs only; gaps may contain unsampled parses or lifecycle boundaries\n";
}
void MatchTrace(const std::vector<Record>& records,const DaytonaViewProfile& p){
    unsigned matched=0,mixed=0,absent=0;
    std::cout<<"parse\tmetadata_match\tsec\tatto\tepoch\n";
    for(const auto& r:records){
        const auto result=MatchRecord(r,p);
        const char* label="ABSENT";
        if(result==Match::Match){++matched;label="MATCH";}
        else if(result==Match::Mixed){++mixed;label="MIXED_OR_FOCUS_MISMATCH";}
        else ++absent;
        std::cout<<r.id<<'\t'<<label<<'\t'<<r.sec<<'\t'<<r.atto<<'\t'<<(r.epoch?std::to_string(r.epoch):"UNKNOWN")<<'\n';
    }
    std::cout<<"matched\t"<<matched<<"\nmixed\t"<<mixed<<"\nabsent\t"<<absent
        <<"\nMetadata only; "<<(records.front().epoch?"native callback epoch IDs observed. ":"legacy trace has no lifecycle epoch IDs. ")
        <<"Actual live geometry, camera axes and metric calibration UNTESTED\n";
}
// Report whether aggregate observed geometry is in front of the operator's
// nominal clip range. No HMD pose, visibility, near/far inference or world
// classification is asserted. Only the exact live view/focus key participates.
void DepthEnvelope(const std::vector<Record>& records,const DaytonaViewProfile& p){
    std::cout.imbue(std::locale::classic());
    std::cout<<std::setprecision(std::numeric_limits<double>::max_digits10);
    std::cout<<"parse\tmetadata_match\tnominal_depth_min_m\tnominal_depth_max_m\tclip_relation\tepoch\n";
    const auto axis=static_cast<unsigned>(std::abs(p.axes[2])-1);
    for(const auto& r:records){
        std::cout<<r.id<<'\t';
        const auto match=MatchRecord(r,p);
        const auto epoch=r.epoch?std::to_string(r.epoch):"UNKNOWN";
        if(match!=Match::Match){
            std::cout<<(match==Match::Absent?"ABSENT":"MIXED_OR_FOCUS_MISMATCH")
                <<"\tNA\tNA\tUNOBSERVED\t"<<epoch<<'\n';continue;
        }
        double lo=std::numeric_limits<double>::infinity(),hi=-lo;
        bool observed=true;
        for(const auto& g:r.groups){
            const auto q=ConvertDaytonaBridgeProfile(g.p);
            if(!SameDaytonaView(p,q.window,q.viewport,q.center))continue;
            if(axis!=2&&!g.xy_observed){observed=false;break;}
            const double a=axis==0?double(g.xmin)/p.focus[0]:
                           axis==1?double(g.ymin)/p.focus[1]:double(g.zmin);
            const double b=axis==0?double(g.xmax)/p.focus[0]:
                           axis==1?double(g.ymax)/p.focus[1]:double(g.zmax);
            lo=std::min(lo,std::min(a,b));hi=std::max(hi,std::max(a,b));
        }
        std::array<double,2> range{};
        if(!observed||!DaytonaNominalDepthRange(p,lo,hi,range)){
            std::cout<<"MATCH\tNA\tNA\tUNOBSERVED\t"<<epoch<<'\n';continue;
        }
        const char* relation=range[1]<p.near_m?"BEFORE_NEAR":
            range[0]>p.far_m?"BEYOND_FAR":
            range[0]>=p.near_m&&range[1]<=p.far_m?"WITHIN":
            "INTERSECTS_CLIP";
        std::cout<<"MATCH\t"<<range[0]<<'\t'<<range[1]<<'\t'<<relation<<'\t'<<epoch<<'\n';
    }
    std::cout<<"Nominal aggregate source bounds only; actual eye visibility, camera axes, origin and metric calibration UNTESTED\n";
}
void WriteNew(const std::filesystem::path& path,const std::string& profile){
#ifdef _WIN32
    auto* f=_wfopen(path.c_str(),L"wx");
#else
    auto* f=std::fopen(path.c_str(),"wx");
#endif
    Require(f!=nullptr,"cannot create new camera profile; existing files are not overwritten");
    const bool wrote=std::fwrite(profile.data(),1,profile.size(),f)==profile.size();
    const bool closed=std::fclose(f)==0;
    if(!wrote||!closed){std::error_code ec;std::filesystem::remove(path,ec);throw std::runtime_error("profile write failed");}
}
template<class Char> int Run(int argc,Char** argv){
    try{
        if(argc==3&&(std::filesystem::path(argv[1])=="--inspect"||std::filesystem::path(argv[1])=="--inspect-linked")){
            Inspect(ReadTrace(std::filesystem::path(argv[2])),std::filesystem::path(argv[1])=="--inspect-linked");return 0;}
        if(argc==4&&std::filesystem::path(argv[1])=="--majority-runs"){
            MajorityRuns(ReadTrace(std::filesystem::path(argv[2])),std::filesystem::path(argv[3]).string());return 0;}
        if(argc==3&&std::filesystem::path(argv[1])=="--epochs"){
            Epochs(ReadTrace(std::filesystem::path(argv[2])));return 0;}
        if((argc==3||argc==5)&&(std::filesystem::path(argv[1])=="--bounds"||
                              std::filesystem::path(argv[1])=="--candidates")){
            auto records=ReadTrace(std::filesystem::path(argv[2]));
            if(argc==5)records=SelectEpoch(std::move(records),std::filesystem::path(argv[3]).string(),std::filesystem::path(argv[4]).string());
            if(std::filesystem::path(argv[1])=="--bounds")Bounds(records);
            else Candidates(records);
            return 0;
        }
        if((argc==4||argc==6)&&(std::filesystem::path(argv[1])=="--match"||
                              std::filesystem::path(argv[1])=="--depth-envelope")){
            DaytonaBridgeCalibration c{};
            Require(ReadDaytonaBridgeCalibration(std::filesystem::path(argv[2]),c),"invalid camera profile");
            auto records=ReadTrace(std::filesystem::path(argv[3]));
            if(argc==6)records=SelectEpoch(std::move(records),std::filesystem::path(argv[4]).string(),std::filesystem::path(argv[5]).string());
            if(std::filesystem::path(argv[1])=="--depth-envelope")
                DepthEnvelope(records,ConvertDaytonaBridgeCalibration(c));
            else MatchTrace(records,ConvertDaytonaBridgeCalibration(c));
            return 0;
        }
        if(argc==5&&std::filesystem::path(argv[1])=="--verify-still"){
            VerifyRigStill(ReadTrace(std::filesystem::path(argv[2])),std::filesystem::path(argv[3]),std::filesystem::path(argv[4]));
            return 0;
        }
        if((argc==5||argc==6)&&std::filesystem::path(argv[1])=="--audit-rig"){
            const auto refs=argc==6?std::filesystem::path(argv[5]):std::filesystem::path{};
            AuditRig(ReadTrace(std::filesystem::path(argv[2])),std::filesystem::path(argv[3]).string(),
                     std::filesystem::path(argv[4]).string(),argc==6?&refs:nullptr);return 0;
        }
        if((argc==12||argc==16)&&std::filesystem::path(argv[1])=="--build"){
            const auto records=ReadTrace(std::filesystem::path(argv[2]));
            std::int64_t id=0;unsigned index=0;
            auto arg=[&](int i){return std::filesystem::path(argv[i]).string();};
            Require(ReadFields(arg(3),id)&&ReadFields(arg(4),index)&&id>0&&index,"invalid parse/group selection");
            const auto it=std::find_if(records.begin(),records.end(),[&](const Record& r){return r.id==id;});
            Require(it!=records.end()&&index<=it->groups.size()&&Candidate(*it,it->groups[index-1]),"selected group is not a renderer-admissible camera candidate");
            auto p=it->groups[index-1].p;
            Require(ReadFields(arg(5),p.axes[0])&&ReadFields(arg(6),p.axes[1])&&ReadFields(arg(7),p.axes[2])&&
                ReadFields(arg(8),p.units_per_m)&&ReadFields(arg(9),p.near_m)&&ReadFields(arg(10),p.far_m)&&
                ValidateView(ConvertDaytonaBridgeProfile(p)),"invalid explicit axes or distance calibration");
            DaytonaBridgeCalibration c{};c.size=sizeof(c);c.version=DAYTONA_BRIDGE_CALIBRATION_VERSION;c.base=p;
            if(argc==16){
                Require(arg(12)=="--origin","unknown calibration option");
                for(unsigned i=0;i<3;++i)
                    Require(ReadFields(arg(13+i),c.origin_source[i]),"invalid explicit origin");
            }
            Require(ValidateBridgeCalibration(c),"invalid explicit source origin");
            std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(std::numeric_limits<double>::max_digits10);
            Prefix(out,p);for(auto v:p.axes)out<<' '<<v;
            out<<' '<<p.units_per_m<<' '<<p.near_m<<' '<<p.far_m<<'\n';
            if(argc==16)out<<"origin_source "<<c.origin_source[0]<<' '<<c.origin_source[1]<<' '<<c.origin_source[2]<<'\n';
            WriteNew(std::filesystem::path(argv[11]),out.str());
            std::cout<<"Observed camera fields combined with operator-supplied axes/units; physical calibration UNTESTED\n";return 0;
        }
        if(argc!=2){std::cerr<<"Usage: DaytonaCameraCheck <profile> | --inspect camera.tsv | --inspect-linked camera.tsv | --bounds camera.tsv [--epoch N] | --epochs camera.tsv | --majority-runs camera.tsv sample_parses | --candidates camera.tsv [--epoch N] | --match profile camera.tsv [--epoch N] | --verify-still camera.tsv game-verbose.log camera-witness.bmp | --audit-rig camera.tsv parse group [reference-rulers] | --depth-envelope profile camera.tsv [--epoch N] | --build camera.tsv parse group axisX axisY axisZ units_per_m near_m far_m new-profile [--origin sourceX sourceY sourceZ]\n";return 2;}
        DaytonaBridgeCalibration c{};
        Require(ReadDaytonaBridgeCalibration(std::filesystem::path(argv[1]),c),"Camera profile rejected: unreadable, malformed or outside numeric bounds");
        std::cout<<"Camera profile structure accepted; real camera calibration UNTESTED\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){return Run(argc,argv);}
#else
int main(int argc,char** argv){return Run(argc,argv);}
#endif
