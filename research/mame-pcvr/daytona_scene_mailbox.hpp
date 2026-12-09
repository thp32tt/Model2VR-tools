// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model2vr_geometry_source.hpp"
#include "model2vr_material.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>
namespace model2vr_mame {
struct LiveVertex { float x,y,z,u,v; };
struct LivePolygon {
    int bucket=0,window=0,lod=0;
    unsigned luma=0,corners=0;
    std::array<unsigned,4> texture{};
    std::array<int,4> viewport{};
    std::array<int,2> center{};
    GeometrySource source{};
    std::array<LiveVertex,8> vertices{};
};
struct LiveScene {
    std::uint64_t frame=0;
    std::array<int,2> crtc{};
    std::array<int,4> clip{};
    std::vector<LivePolygon> polygons;
    std::vector<std::uint8_t> material,background,foreground;
};
// A lease identifies the exact scene and its original publication deadline.
// A newer scene may arrive while this frame is rendered; it must not renew
// the age of this lease or invalidate a still-fresh in-flight scene.
class DaytonaSceneMailbox;
struct DaytonaSceneLease {
    std::shared_ptr<const LiveScene> scene;
    std::uint64_t epoch=0;
    std::chrono::steady_clock::time_point expires{};
    std::uint64_t timeline=0;
    const DaytonaSceneMailbox* owner=nullptr;
};
// Capture the receiving timeline before an expensive ABI import. A reset
// can retain the subscriber epoch while invalidating the old frame sequence.
struct DaytonaPublicationTicket {
    const DaytonaSceneMailbox* owner=nullptr;
    std::uint64_t epoch=0,timeline=0;
};
// One in-process subscriber. No borrowed MAME memory, no queue backlog.
// Producer drops on contention rather than waiting for the XR consumer.
class DaytonaSceneMailbox {
    using Clock=std::chrono::steady_clock;
    std::mutex mutex_;
    std::uint64_t epoch_=0,last_frame_=0,timeline_=0;
    // Advisory token is distinct from capture's try-lock admission. A busy
    // consumer is not a session transition. Publish still checks under lock.
    std::atomic<std::uint64_t> subscriber_epoch_{0};
    std::atomic<std::uint64_t> publication_timeline_{0};
    bool active_=false,have_frame_=false,subscriptions_enabled_=true;
    std::shared_ptr<const LiveScene> latest_;
    Clock::time_point published_{},source_expires_=Clock::time_point::max();
public:
    std::uint64_t Subscribe() {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!subscriptions_enabled_||active_||epoch_==UINT64_MAX)return 0;
        active_=true;have_frame_=false;latest_.reset();
        ++epoch_;subscriber_epoch_.store(epoch_);
        return epoch_;
    }
    void Unsubscribe(std::uint64_t epoch) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(active_&&epoch==epoch_){subscriber_epoch_.store(0);active_=false;latest_.reset();have_frame_=false;}
    }
    // The DLL stop owner may revoke an active subscriber immediately while
    // the XR thread is inside a blocking runtime call. Unlike ProducerEpoch,
    // this does not drop on contention or require the caller to know a token.
    void RevokeCurrent() {
        std::lock_guard<std::mutex> lock(mutex_);
        subscriber_epoch_.store(0);active_=false;latest_.reset();have_frame_=false;
    }
    // Terminal DLL shutdown closes admission under the same lock as Subscribe.
    // Only a new Start after worker join may reopen it; epoch never resets.
    void DisableSubscriptions() {
        std::lock_guard<std::mutex> lock(mutex_);
        subscriptions_enabled_=false;subscriber_epoch_.store(0);active_=false;latest_.reset();have_frame_=false;
    }
    void EnableSubscriptions() {
        std::lock_guard<std::mutex> lock(mutex_);
        subscriptions_enabled_=true;
    }
    // Reset/load is serialized with the single producer's Publish call.
    // Keep the XR subscriber's epoch, but revoke every outstanding lease
    // and allow a new emulated frame sequence (including lower numbers).
    void InvalidateTimeline() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++timeline_;publication_timeline_.store(timeline_);latest_.reset();have_frame_=false;
    }
    std::uint64_t SubscriberEpoch() const noexcept {return subscriber_epoch_.load();}
    std::uint64_t ProducerEpoch() {
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        return lock.owns_lock()&&active_?epoch_:0;
    }
    DaytonaPublicationTicket BeginPublication(std::uint64_t epoch) {
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        if(!lock.owns_lock()||!active_||!epoch||epoch!=epoch_)return {};
        return {this,epoch,timeline_};
    }
    // Advisory only: skip obsolete import work without taking the consumer
    // lock. PublishCaptured remains the authoritative mailbox check.
    bool PublicationCurrent(const DaytonaPublicationTicket& ticket) const noexcept {
        return ticket.owner==this&&ticket.epoch&&subscriber_epoch_.load()==ticket.epoch&&
            publication_timeline_.load()==ticket.timeline;
    }
private:
    template<class Admit> bool PublishImpl(std::uint64_t epoch,std::unique_ptr<LiveScene> scene,
        Clock::time_point source_expires,const DaytonaPublicationTicket* ticket,Admit&& admit) {
        if(!scene||scene->polygons.empty()||scene->polygons.size()>32768||
            scene->material.size()!=MaterialBytes)return false;
        const auto& c=scene->clip;
        if(c[0]<0||c[1]<0||c[2]<c[0]||c[3]<c[1]||c[2]>=512||c[3]>=512)return false;
        const auto size=std::size_t(c[2]-c[0]+1)*std::size_t(c[3]-c[1]+1)*4;
        if(scene->background.size()!=size||scene->foreground.size()!=size)return false;
        std::shared_ptr<const LiveScene> snapshot(std::move(scene));
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        const auto now=Clock::now();
        if(!lock.owns_lock()||!active_||epoch!=epoch_||now>=source_expires||
           (ticket&&(ticket->owner!=this||ticket->epoch!=epoch_||ticket->timeline!=timeline_))||
           (have_frame_&&snapshot->frame<=last_frame_)||!admit())return false;
        last_frame_=snapshot->frame;have_frame_=true;
        latest_.swap(snapshot);published_=now;source_expires_=source_expires;
        return true;
    }
public:
    bool Publish(std::uint64_t epoch,std::unique_ptr<LiveScene> scene,
        Clock::time_point source_expires=Clock::time_point::max()) {
        return PublishImpl(epoch,std::move(scene),source_expires,nullptr,[]() noexcept{return true;});
    }
    // Admit is a nonblocking atomic state read only; never call runtime,
    // mailbox or user callbacks under this lock. The stop owner still
    // revokes subscriptions under the same mutex after setting its flag.
    template<class Admit> bool PublishCaptured(const DaytonaPublicationTicket& ticket,
        std::unique_ptr<LiveScene> scene,Clock::time_point source_expires,Admit&& admit) {
        if(ticket.owner!=this||!ticket.epoch)return false;
        return PublishImpl(ticket.epoch,std::move(scene),source_expires,&ticket,std::forward<Admit>(admit));
    }
    DaytonaSceneLease AcquireLease(std::uint64_t epoch,
        std::chrono::milliseconds max_age=std::chrono::milliseconds(100)) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!active_||epoch!=epoch_||!latest_||max_age.count()<=0)return {};
        const auto expires=std::min(published_+max_age,source_expires_);
        if(Clock::now()>=expires)return {};
        return {latest_,epoch,expires,timeline_,this};
    }
    bool Valid(const DaytonaSceneLease& lease) {
        std::lock_guard<std::mutex> lock(mutex_);
        return active_&&lease.owner==this&&lease.scene&&lease.epoch==epoch_&&lease.timeline==timeline_&&Clock::now()<lease.expires;
    }
    // Serialize a short, nonblocking ownership transfer with reset/stop.
    // Never execute GPU/runtime calls or release resources in this callback.
    template<class Commit> bool CommitLease(const DaytonaSceneLease& lease,Commit&& commit) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!active_||lease.owner!=this||!lease.scene||lease.epoch!=epoch_||lease.timeline!=timeline_||
           Clock::now()>=lease.expires)return false;
        return commit();
    }
    std::shared_ptr<const LiveScene> Acquire(std::uint64_t epoch,
        std::chrono::milliseconds max_age=std::chrono::milliseconds(100)) {
        return AcquireLease(epoch,max_age).scene;
    }
};
inline DaytonaSceneMailbox& DaytonaScenes() {
    static DaytonaSceneMailbox mailbox;
    return mailbox;
}
}
