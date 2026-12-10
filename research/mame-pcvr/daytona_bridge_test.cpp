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
static uint64_t received_epoch=0;
static int DAYTONA_BRIDGE_CALL AcceptEpoch(const DaytonaBridgeFrame* f,uint64_t epoch){
    received_epoch=epoch;return Accept(f);
}
static uint64_t received_deadline=0;
static int DAYTONA_BRIDGE_CALL AcceptDeadline(const DaytonaBridgeFrame* f,uint64_t epoch,uint64_t deadline){
    received_deadline=deadline;return AcceptEpoch(f,epoch);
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
    // A receiving ABI import ticket survives neither a timeline reset nor
    // a new subscriber. The locked commit must also honor final cancellation.
    DaytonaSceneMailbox receiver,foreign;
    const auto rx=receiver.Subscribe(),other=foreign.Subscribe();
    const auto pre_reset=receiver.BeginPublication(rx);
    const auto allow=[]() noexcept{return true;};
    const auto expires=BridgeClock::now()+std::chrono::seconds(5);
    if(!rx||!other||!pre_reset.epoch||receiver.BeginPublication(rx+1).epoch||
       foreign.PublishCaptured(pre_reset,std::make_unique<LiveScene>(s),expires,allow))return 64;
    if(!receiver.PublicationCurrent(pre_reset)||foreign.PublicationCurrent(pre_reset))return 70;
    receiver.InvalidateTimeline();
    if(receiver.PublicationCurrent(pre_reset))return 71;
    if(receiver.PublishCaptured(pre_reset,std::make_unique<LiveScene>(s),expires,allow)||receiver.Acquire(rx))return 65;
    const auto post_reset=receiver.BeginPublication(rx);
    if(!receiver.PublicationCurrent(post_reset))return 72;
    if(!receiver.PublishCaptured(post_reset,std::make_unique<LiveScene>(s),expires,allow))return 66;
    auto newer=std::make_unique<LiveScene>(s);++newer->frame;
    std::atomic<bool> cancel{true};unsigned final_checks=0;
    if(receiver.PublishCaptured(post_reset,std::move(newer),expires,[&]() noexcept {
        ++final_checks;return !cancel.load();
    })||final_checks!=1||!receiver.Acquire(rx)||receiver.Acquire(rx)->frame!=s.frame)return 67;
    cancel.store(false);newer=std::make_unique<LiveScene>(s);++newer->frame;
    if(!receiver.PublishCaptured(post_reset,std::move(newer),expires,[&]() noexcept{return !cancel.load();}))return 68;
    receiver.Unsubscribe(rx);const auto new_rx=receiver.Subscribe();
    if(!new_rx||new_rx==rx||receiver.PublishCaptured(post_reset,std::make_unique<LiveScene>(s),expires,allow)||
       receiver.Acquire(new_rx))return 69;
    // A save-state may rewind the original screen frame number. Revoke the
    // previously acquired lease without destroying the XR subscription.
    DaytonaSceneMailbox destination;
    const auto xr_epoch=destination.Subscribe();
    if(destination.SubscriberEpoch()!=xr_epoch||!destination.Publish(xr_epoch,std::make_unique<LiveScene>(s)))return 20;
    const auto lease=destination.AcquireLease(xr_epoch,std::chrono::seconds(5));
    if(!destination.Valid(lease))return 21;
    // The same epoch/timeline numbers on another mailbox never authorize a
    // frame submission or a producer export from that mailbox.
    DaytonaSceneMailbox unrelated;const auto unrelated_epoch=unrelated.Subscribe();
    unsigned foreign_commits=0;
    if(unrelated_epoch!=xr_epoch||!unrelated.Publish(unrelated_epoch,std::make_unique<LiveScene>(s))||
       unrelated.Valid(lease)||unrelated.CommitLease(lease,[&](){++foreign_commits;return true;})||
       foreign_commits||ExportBridgeLeaseForEpoch(unrelated,lease,s.frame,42,AcceptEpoch))return 73;
    if(!destination.CommitLease(lease,[&](){++foreign_commits;return true;})||foreign_commits!=1)return 74;
    auto rewind=std::make_unique<LiveScene>(s);rewind->frame=2;
    if(destination.Publish(xr_epoch,std::make_unique<LiveScene>(*rewind)))return 22;
    destination.InvalidateTimeline();
    if(destination.Valid(lease)||destination.Acquire(xr_epoch)||destination.ProducerEpoch()!=xr_epoch||destination.SubscriberEpoch()!=xr_epoch)return 23;
    if(!destination.Publish(xr_epoch,std::move(rewind))||destination.Valid(lease))return 24;
    const auto fresh=destination.AcquireLease(xr_epoch);
    if(!fresh.scene||fresh.scene->frame!=2||!destination.Valid(fresh))return 25;
    if(!ExportBridgeFrame(s,Accept)||!imported||imported->frame!=25||
        imported->material[100]!=42||imported->polygons[0].vertices[2].v!=12||
        imported->polygons[0].source.focus_y!=180)return 1;
    if(ExportBridgeFrameForEpoch(s,0,AcceptEpoch)||received_epoch||
       !ExportBridgeFrameForEpoch(s,42,AcceptEpoch)||received_epoch!=42)return 27;
    // A captured frame carries the OLD remote epoch even after the DLL
    // mailbox is reopened. The old frame must not appear in the new session.
    destination.Unsubscribe(xr_epoch);
    const auto next_xr=destination.Subscribe();
    if(!next_xr||next_xr==xr_epoch||
       destination.Publish(xr_epoch,std::make_unique<LiveScene>(s))||
       destination.Acquire(next_xr))return 28;
    if(!destination.Publish(next_xr,std::make_unique<LiveScene>(s)))return 29;
    const auto stop_lease=destination.AcquireLease(next_xr,std::chrono::seconds(5));
    if(!destination.Valid(stop_lease))return 30;
    destination.RevokeCurrent();destination.RevokeCurrent();
    if(destination.Valid(stop_lease)||destination.ProducerEpoch()||
       destination.Publish(next_xr,std::make_unique<LiveScene>(s)))return 31;
    const auto after_stop=destination.Subscribe();
    if(!after_stop||after_stop==next_xr||destination.Valid(stop_lease))return 32;
    if(destination.SubscriberEpoch()!=after_stop||!destination.Publish(after_stop,std::make_unique<LiveScene>(s)))return 33;
    const auto closing_lease=destination.AcquireLease(after_stop,std::chrono::seconds(5));
    destination.DisableSubscriptions();destination.DisableSubscriptions();
    // An XR READY arriving after Stop must not recreate the subscriber.
    if(destination.Subscribe()||destination.ProducerEpoch()||destination.SubscriberEpoch()||destination.Valid(closing_lease)||
       destination.Publish(after_stop,std::make_unique<LiveScene>(s)))return 34;
    destination.EnableSubscriptions();const auto new_start=destination.Subscribe();
    if(!new_start||new_start==after_stop||destination.Valid(closing_lease)||
       destination.Publish(after_stop,std::make_unique<LiveScene>(s)))return 35;
    if(destination.SubscriberEpoch()!=new_start||!destination.Publish(new_start,std::make_unique<LiveScene>(s)))return 36;
    const auto export_lease=destination.AcquireLease(new_start,std::chrono::seconds(5));
    received_epoch=0;
    auto expired_lease=export_lease;expired_lease.expires=std::chrono::steady_clock::now()-std::chrono::seconds(1);
    if(ExportBridgeLeaseForEpoch(destination,expired_lease,s.frame,42,AcceptEpoch)||received_epoch||
       ExportBridgeLeaseForEpoch(destination,export_lease,s.frame+1,42,AcceptEpoch)||received_epoch||
       ExportBridgeLeaseForEpoch(destination,export_lease,s.frame,0,AcceptEpoch)||received_epoch)return 37;
    if(!ExportBridgeLeaseForEpoch(destination,export_lease,s.frame,43,AcceptEpoch)||received_epoch!=43)return 38;
    destination.InvalidateTimeline();received_epoch=0;
    if(destination.SubscriberEpoch()!=new_start||ExportBridgeLeaseForEpoch(destination,export_lease,s.frame,43,AcceptEpoch)||received_epoch)return 39;
    // Delayed ABI import cannot renew the source lifetime; an expired
    // candidate cannot evict the most recent complete frame.
    const auto now=BridgeClock::now();
    const BridgeClockSample sample{10000000,10000000};
    const auto deadline=EncodeBridgeDeadline(sample,now,now+std::chrono::milliseconds(80));
    if(deadline!=10800000||EncodeBridgeDeadline(sample,now,now)||
       DecodeBridgeDeadline(now,sample,deadline+1000000)!=BridgeClock::time_point{})return 41;
    const auto decoded=DecodeBridgeDeadline(now,{10400000,10000000},deadline);
    if(decoded!=now+std::chrono::milliseconds(40)||
       DecodeBridgeDeadline(now,{deadline,10000000},deadline)!=BridgeClock::time_point{})return 42;
    if(!destination.Publish(new_start,std::make_unique<LiveScene>(s),now+std::chrono::seconds(4)))return 43;
    const auto capped=destination.AcquireLease(new_start,std::chrono::seconds(10));
    if(!capped.scene||capped.expires!=now+std::chrono::seconds(4))return 44;
    auto later=std::make_unique<LiveScene>(s);++later->frame;
    if(destination.Publish(new_start,std::move(later),now-std::chrono::seconds(1)))return 45;
    const auto retained=destination.Acquire(new_start,std::chrono::seconds(10));
    if(!retained||retained->frame!=s.frame)return 45;
    received_deadline=0;
    if(!ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[&](){return sample;},AcceptDeadline)||
       received_epoch!=44||received_deadline!=11000000)return 46;
    if(ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[](){return BridgeClockSample{};},AcceptDeadline))return 47;
    // The real caller's final owner fence runs after QPC and before the ABI.
    unsigned owner_checks=0;bool sampled=false;received_deadline=0;
    if(ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[&](){
        sampled=true;return sample;
    },AcceptDeadline,[&](){++owner_checks;return !sampled;})||owner_checks!=1||received_deadline)return 59;
    if(!ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[&](){return sample;},
        AcceptDeadline,[&](){++owner_checks;return true;})||owner_checks!=2||!received_deadline)return 60;
    received_deadline=0;
    if(ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[](){return BridgeClockSample{};},
        AcceptDeadline,[&](){++owner_checks;return true;})||owner_checks!=2||received_deadline)return 61;
    // Remote owner loss during conversion stops before QPC/ABI. A
    // successful checkpoint is not a substitute for the final fence.
    unsigned remote_polls=0,clock_samples=0,final_fences=0;
    received_deadline=0;
    if(ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[&](){
        ++clock_samples;return sample;
    },AcceptDeadline,[&](){++final_fences;return true;},[&](){return ++remote_polls<2;})||
        remote_polls!=2||clock_samples||final_fences||received_deadline)return 78;
    remote_polls=0;
    if(!ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[&](){
        ++clock_samples;return sample;
    },AcceptDeadline,[&](){++final_fences;return true;},[&](){++remote_polls;return true;})||
        remote_polls<2||clock_samples!=1||final_fences!=1||!received_deadline)return 79;
    // The real exporter must recheck after sampling QPC as well: the
    // source timeline may have changed while obtaining the clock sample.
    received_deadline=0;
    if(ExportBridgeLeaseWithDeadline(destination,capped,s.frame,44,[&](){
        destination.InvalidateTimeline();return sample;
    },AcceptDeadline)||received_deadline)return 48;
    if(!destination.Publish(new_start,std::make_unique<LiveScene>(s),now+std::chrono::seconds(4)))return 62;
    const auto final_lease=destination.AcquireLease(new_start,std::chrono::seconds(10));
    if(ExportBridgeLeaseWithDeadline(destination,final_lease,s.frame,44,[&](){return sample;},
        AcceptDeadline,[&](){destination.InvalidateTimeline();return true;})||received_deadline)return 63;
    // Abort conversion before invoking the ABI, and abort import after
    // its material copy without exposing a partially owned scene.
    unsigned checks=0;
    if(ExportBridgeFrameWith(s,Accept,[&](){return ++checks<2;})||checks!=2)return 49;
    // A large actual ABI export must abandon an obsolete lease before
    // invoking the consumer, and initialize every unused vertex slot.
    {
        auto many=s;many.polygons.assign(130,p);
        unsigned polls=0,calls=0;
        const auto consumer=[&](const DaytonaBridgeFrame* f){
            ++calls;
            if(f->polygon_count!=130)return 0;
            for(unsigned i=0;i<f->polygon_count;++i)
                for(unsigned j=f->polygons[i].corners;j<8;++j)
                    for(float v:f->polygons[i].vertices[j])if(v!=0)return 0;
            const auto scene=ImportBridgeFrame(f);
            return scene&&scene->polygons.size()==130?1:0;
        };
        if(ExportBridgeFrameWith(many,consumer,[&](){return ++polls<3;})||polls!=3||calls)return 76;
        if(!ExportBridgeFrameWith(many,consumer)||calls!=1)return 77;
    }
    bool import_checked=false;
    if(!ExportBridgeFrameWith(s,[&](const DaytonaBridgeFrame* f){
        unsigned import_checks=0;
        const auto revoked=ImportBridgeFrame(f,[&](){return ++import_checks<5;});
        import_checked=!revoked&&import_checks==5;
        return import_checked?1:0;
    })||!import_checked)return 50;
    // Exercise the actual importer across multiple material blocks. The
    // seventh admission is already inside the material copy; cancellation
    // must return no scene rather than a truncated material/plane snapshot.
    s.material[65535]=11;s.material[65536]=22;s.material.back()=33;
    if(!ExportBridgeFrameWith(s,[&](const DaytonaBridgeFrame* f){
        unsigned polls=0;
        if(ImportBridgeFrame(f,[&](){return ++polls<7;})||polls!=7)return 0;
        polls=0;
        const auto complete=ImportBridgeFrame(f,[&](){++polls;return true;});
        return complete&&polls>7&&complete->material==s.material&&
            complete->background==s.background&&complete->foreground==s.foreground?1:0;
    }))return 75;
    destination.Unsubscribe(new_start);
    if(destination.SubscriberEpoch())return 40;
    s.material[100]=10;s.polygons[0].vertices[2].v=0;
    if(imported->material[100]!=42||imported->polygons[0].vertices[2].v!=12)return 2;
    if(ExportBridgeFrame(s,BadVersion))return 3;
    s.polygons[0].viewport[0]=-2049;
    if(ExportBridgeFrame(s,Accept))return 53;
    s.polygons[0].viewport[0]=-2048;s.polygons[0].center[1]=2047;
    bool rejected_import=false;
    if(!ExportBridgeFrameWith(s,[&](const DaytonaBridgeFrame* f){
        auto frame=*f;auto polygon=*f->polygons;
        polygon.center[1]=2048;frame.polygons=&polygon;
        rejected_import=!ImportBridgeFrame(&frame);
        return rejected_import?1:0;
    })||!rejected_import)return 54;
    s.polygons[0].center[1]=2048;
    if(ExportBridgeFrame(s,Accept))return 55;
    s.polygons[0]=p;
    s.polygons[0].corners=9;if(ExportBridgeFrame(s,Accept))return 4;
    // A permissive ABI callback must never see malformed alpha/order.
    unsigned calls=0;
    const auto permissive=[&](const DaytonaBridgeFrame*){++calls;return 1;};
    s.polygons[0]=p;s.foreground[3]=128;
    if(ExportBridgeFrameWith(s,permissive)||calls)return 5;
    s.foreground[3]=0;s.background[15]=0;
    if(ExportBridgeFrameWith(s,permissive)||calls)return 56;
    s.background[15]=255;s.polygons.push_back(p);s.polygons[1].bucket=4;
    if(ExportBridgeFrameWith(s,permissive)||calls)return 6;
    s.polygons[1].bucket=5;s.polygons[1].window=2;
    if(ExportBridgeFrameWith(s,permissive)||calls)return 57;
    s.polygons[1].window=1;
    if(!ExportBridgeFrameWith(s,permissive)||calls!=1||!ExportBridgeFrame(s,Accept))return 58;
#ifdef _WIN32
    // Load the real built DLL without a headset and exercise exported ABI rejection.
    HMODULE h=LoadLibraryW(L"DaytonaVRRenderer.dll");if(!h)return 7;
    auto get=[&](const char* name,auto& f){
        FARPROC ptr=GetProcAddress(h,name);std::memcpy(&f,&ptr,sizeof(f));return f!=nullptr;
    };
    DaytonaBridgeStart start=nullptr;DaytonaBridgeStartCalibrated start_calibrated=nullptr;
    DaytonaBridgeStartMenuOnly start_menu=nullptr;DaytonaBridgePublish publish=nullptr;
    DaytonaBridgeStop stop=nullptr;DaytonaBridgeRequestStop request_stop=nullptr;DaytonaBridgeStatus status=nullptr;
    DaytonaBridgeInvalidate invalidate=nullptr;
    DaytonaBridgeSceneEpoch scene_epoch=nullptr;
    DaytonaBridgePublishEpoch publish_epoch=nullptr;
    DaytonaBridgePublishDeadline publish_deadline=nullptr;
    DaytonaBridgeSetWheelReader set_wheel_reader=nullptr;
    if(!get("DaytonaVRStart",start)||!get("DaytonaVRStartCalibrated",start_calibrated)||
       !get("DaytonaVRStartMenuOnly",start_menu)||!get("DaytonaVRPublish",publish)||
       !get("DaytonaVRStop",stop)||!get("DaytonaVRRequestStop",request_stop)||!get("DaytonaVRStatus",status)||
       !get("DaytonaVRInvalidate",invalidate)||!get("DaytonaVRSceneEpoch",scene_epoch)||
       !get("DaytonaVRPublishEpoch",publish_epoch)||!get("DaytonaVRPublishDeadline",publish_deadline)||
       !get("DaytonaVRSetWheelReader",set_wheel_reader))return 8;
    // A stopped renderer may clear, but must not admit a host reader.
    if(set_wheel_reader(+[](DaytonaBridgeWheelTelemetry*)->int{return 1;})||!set_wheel_reader(nullptr))return 76;
    DaytonaBridgeProfile bad{};
    if(start(&bad)||publish(nullptr)||status()!=DAYTONA_BRIDGE_STOPPED)return 9;
    DaytonaBridgeCalibration bad_calibration{};
    if(start_calibrated(nullptr)||start_calibrated(&bad_calibration))return 51;
    bad_calibration.size=sizeof(bad_calibration);bad_calibration.version=DAYTONA_BRIDGE_CALIBRATION_VERSION;
    bad_calibration.base.size=sizeof(bad_calibration.base);bad_calibration.base.version=DAYTONA_BRIDGE_VERSION;
    bad_calibration.base.window=1;bad_calibration.base.viewport[2]=496;bad_calibration.base.viewport[3]=384;
    bad_calibration.base.focus[0]=200;bad_calibration.base.focus[1]=200;
    bad_calibration.base.axes[0]=1;bad_calibration.base.axes[1]=2;bad_calibration.base.axes[2]=-3;
    bad_calibration.base.units_per_m=1;bad_calibration.base.near_m=.01;bad_calibration.base.far_m=100;
    bad_calibration.origin_source[0]=std::numeric_limits<double>::infinity();
    if(start_calibrated(&bad_calibration)||status()!=DAYTONA_BRIDGE_STOPPED)return 52;
    invalidate();if(status()!=DAYTONA_BRIDGE_STOPPED||scene_epoch()||publish_epoch(nullptr,1)||publish_deadline(nullptr,1,1))return 26;
    // Idle cancellation is idempotent and cannot grant an ABI token.
    request_stop();request_stop();
    if(scene_epoch()||publish_deadline(nullptr,1,1)||status()!=DAYTONA_BRIDGE_STOPPED)return 59;
    stop();FreeLibrary(h);
#endif
    return 0;
}
