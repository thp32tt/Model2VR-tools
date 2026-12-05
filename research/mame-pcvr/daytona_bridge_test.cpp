// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_bridge_convert.hpp"
#include "daytona_bridge_producer.hpp"
#ifdef _WIN32
#include "daytona_bridge_client.hpp"
#endif
using namespace model2vr_mame;
static std::unique_ptr<LiveScene> imported;
static int DAYTONA_BRIDGE_CALL Accept(const DaytonaBridgeFrame* f){
    imported=ImportBridgeFrame(f);return imported?1:0;
}
static int DAYTONA_BRIDGE_CALL BadVersion(const DaytonaBridgeFrame* f){
    auto invalid=*f;++invalid.version;return ImportBridgeFrame(&invalid)?1:0;
}
int main(){
    LiveScene s;s.frame=25;s.crtc={1,2};s.clip={0,0,1,1};
    s.material.resize(MaterialBytes);s.material[100]=42;
    s.background.resize(16);s.foreground.resize(16);
    for(unsigned i=3;i<16;i+=4)s.background[i]=255;
    LivePolygon p;p.window=1;p.bucket=5;p.corners=3;p.luma=128;
    float m[12]={1,0,0,0,1,0,0,0,1,1,2,3};
    p.source=GeometrySource::Object(200,180,m);p.texture={1,2,3,4};
    p.vertices[0]={1,2,3,4,5};p.vertices[1]={4,5,6,7,8};p.vertices[2]={8,9,10,11,12};
    s.polygons.push_back(p);
    // Production mailbox: asynchronous startup and a terminal XR error must
    // not leave the actual MAME producer doing needless live-scene copies.
    DaytonaSceneMailbox local;
    DaytonaBridgeProducer<DaytonaSceneMailbox> gate(local);
    gate.Arm();
    if(gate.Admit(DAYTONA_BRIDGE_STARTING)||local.ProducerEpoch())return 10;
    if(!gate.Admit(DAYTONA_BRIDGE_RUNNING))return 11;
    const auto first=gate.Epoch();
    if(!local.Publish(first,std::make_unique<LiveScene>(s))||!local.Acquire(first))return 12;
    if(gate.Admit(DAYTONA_BRIDGE_ERROR)||local.ProducerEpoch()||local.Acquire(first))return 13;
    if(gate.Admit(DAYTONA_BRIDGE_RUNNING))return 14;
    gate.Arm();if(!gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Epoch()==first||local.Acquire(gate.Epoch()))return 15;
    const auto running=gate.Epoch();
    if(!local.Publish(running,std::make_unique<LiveScene>(s)))return 17;
    if(gate.Admit(DAYTONA_BRIDGE_STARTING)||!gate.Armed()||local.ProducerEpoch()||local.Acquire(running))return 18;
    if(!gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Epoch()==running||local.Acquire(gate.Epoch()))return 19;
    gate.Stop();if(local.ProducerEpoch())return 16;
    if(!ExportBridgeFrame(s,Accept)||!imported||imported->frame!=25||
        imported->material[100]!=42||imported->polygons[0].vertices[2].v!=12||
        imported->polygons[0].source.focus_y!=180)return 1;
    s.material[100]=10;s.polygons[0].vertices[2].v=0;
    if(imported->material[100]!=42||imported->polygons[0].vertices[2].v!=12)return 2;
    if(ExportBridgeFrame(s,BadVersion))return 3;
    s.polygons[0].corners=9;if(ExportBridgeFrame(s,Accept))return 4;
    s.polygons[0]=p;s.foreground[3]=128;if(ExportBridgeFrame(s,Accept))return 5;
    s.foreground[3]=0;s.polygons.push_back(p);s.polygons[1].bucket=4;
    if(ExportBridgeFrame(s,Accept))return 6;
#ifdef _WIN32
    // Load the real built DLL without a headset and exercise exported ABI rejection.
    HMODULE h=LoadLibraryW(L"DaytonaVRRenderer.dll");if(!h)return 7;
    auto get=[&](const char* name,auto& f){
        FARPROC ptr=GetProcAddress(h,name);std::memcpy(&f,&ptr,sizeof(f));return f!=nullptr;
    };
    DaytonaBridgeStart start=nullptr;DaytonaBridgePublish publish=nullptr;
    DaytonaBridgeStop stop=nullptr;DaytonaBridgeStatus status=nullptr;
    if(!get("DaytonaVRStart",start)||!get("DaytonaVRPublish",publish)||
       !get("DaytonaVRStop",stop)||!get("DaytonaVRStatus",status))return 8;
    DaytonaBridgeProfile bad{};
    if(start(&bad)||publish(nullptr)||status()!=DAYTONA_BRIDGE_STOPPED)return 9;
    stop();FreeLibrary(h);
#endif
    return 0;
}
