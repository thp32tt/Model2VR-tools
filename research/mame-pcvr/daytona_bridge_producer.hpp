// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
namespace model2vr_mame {
// The emulator owns this gate, not the XR worker. A successful asynchronous
// Start is not permission to copy scene buffers until the renderer is ready.
// Temporary STARTING (including a stopped XR session waiting for READY)
// revokes scene ownership but retains the explicit arm. Terminal status
// revokes both. Never unsubscribe a different owner's mailbox epoch.
template<class Mailbox> class DaytonaBridgeProducer {
    Mailbox& box_;
    uint64_t epoch_=0,remote_epoch_=0,remote_high_water_=0;
    bool armed_=false,paused_=false,ended_=false;
public:
    explicit DaytonaBridgeProducer(Mailbox& box):box_(box){}
    DaytonaBridgeProducer(const DaytonaBridgeProducer&)=delete;
    DaytonaBridgeProducer& operator=(const DaytonaBridgeProducer&)=delete;
    void Suspend(){if(epoch_)box_.Unsubscribe(epoch_);epoch_=0;remote_epoch_=0;}
    void Stop(){Suspend();armed_=false;paused_=false;}
    // Actual machine exit is terminal until a deliberate new bridge Open.
    // Keep DLL lifetime separate: its owner still joins/unloads at Close.
    bool EndMachine(){
        if(ended_)return false;
        Stop();ended_=true;return true;
    }
    bool Ended()const noexcept{return ended_;}
    // MAME pause may run while screen_update continues. Do not re-subscribe
    // until a real resume; after exit even a late resume has no effect.
    bool SetPaused(bool paused){
        if(ended_||paused_==paused)return false;
        paused_=paused;Suspend();return true;
    }
    void Arm(){Stop();ended_=false;remote_high_water_=0;armed_=true;}
    bool Armed()const noexcept{return armed_;}
    uint64_t Epoch()const noexcept{return epoch_;}
    uint64_t RemoteEpoch()const noexcept{return remote_epoch_;}
    // Capture tickets are local mailbox epochs, never recycled on resume.
    uint64_t CaptureEpoch()const noexcept{return armed_&&!paused_&&remote_epoch_?epoch_:0;}
    bool MatchesCapture(uint64_t capture)const noexcept{return capture&&capture==CaptureEpoch();}
    // XR can stop and start entirely between emulator screen updates.
    // A new remote epoch must invalidate the source snapshot even if both
    // observed statuses are RUNNING; never relabel an old captured frame.
    bool AdmitSession(int status,uint64_t remote){
        if(status!=DAYTONA_BRIDGE_RUNNING)return Admit(status);
        if(!armed_)return false;
        // The exact paired DLL's mailbox token increases for each new
        // subscription, including across transient STARTING/zero reads.
        // A delayed older observation cannot become a fresh capture owner.
        // Equality remains legal after a local pause/reset; only explicit
        // new Open/Arm resets this high-water mark for a new DLL lifetime.
        if(!remote||remote<remote_high_water_){Suspend();return false;}
        remote_high_water_=remote;
        if(remote_epoch_!=remote)Suspend();
        if(!Admit(status))return false;
        remote_epoch_=remote;
        return true;
    }
    // During a bounded export, observations may only revoke the original
    // owner, never subscribe a new one. Retain a newer remote token even
    // when the status changes around its read.
    template<class Status,class Epoch>
    bool CheckCapture(uint64_t capture,uint64_t remote,Status&& status_read,Epoch&& epoch_read){
        if(!MatchesCapture(capture)||!remote||remote!=remote_epoch_)return false;
        const int before=status_read();
        if(before!=DAYTONA_BRIDGE_RUNNING){Admit(before);return false;}
        const uint64_t observed=epoch_read();
        if(observed>remote_high_water_)remote_high_water_=observed;
        const int after=status_read();
        if(after!=DAYTONA_BRIDGE_RUNNING){Admit(after);return false;}
        if(observed!=remote){Suspend();return false;}
        return MatchesCapture(capture)&&remote_epoch_==remote;
    }
    // Final publication must not subscribe on behalf of a completed old
    // frame. Double-observe the original token; only the next explicit
    // capture boundary may admit a new session.
    template<class Status,class Epoch>
    bool ConfirmCapture(uint64_t capture,uint64_t remote,Status&& status_read,Epoch&& epoch_read){
        return CheckCapture(capture,remote,status_read,epoch_read)&&
               CheckCapture(capture,remote,status_read,epoch_read);
    }
    // The ABI exposes status and epoch as separate reads. Reject a torn
    // observation before acquiring expensive MAME geometry. A terminal
    // second status disarms; a changed/zero epoch only suspends. Final
    // publication must still enforce the exact remote token.
    template<class Status,class Epoch>
    bool ObserveSession(Status&& status_read,Epoch&& epoch_read,int& status){
        if(!armed_)return false;
        status=status_read();
        if(status!=DAYTONA_BRIDGE_RUNNING)return Admit(status);
        const uint64_t first=epoch_read();
        // A nonzero token is from this explicitly armed DLL lifetime,
        // even when the surrounding RUNNING samples disagree. Never
        // permit a lower token to reappear after a torn observation.
        if(first>remote_high_water_)remote_high_water_=first;
        status=status_read();
        if(status!=DAYTONA_BRIDGE_RUNNING)return Admit(status);
        const uint64_t second=epoch_read();
        if(second>remote_high_water_)remote_high_water_=second;
        // The second token read can itself overlap shutdown. Observe
        // status once more before granting local ownership; an observed
        // terminal state takes precedence over a token mismatch.
        status=status_read();
        if(status!=DAYTONA_BRIDGE_RUNNING)return Admit(status);
        if(!first||first!=second){Suspend();return false;}
        return AdmitSession(status,second);
    }
    bool Admit(int status){
        if(!armed_)return false;
        if(status==DAYTONA_BRIDGE_STARTING){Suspend();return false;}
        if(status!=DAYTONA_BRIDGE_RUNNING){Stop();return false;}
        if(paused_)return false;
        if(!epoch_){epoch_=box_.Subscribe();if(!epoch_)armed_=false;}
        return epoch_!=0;
    }
};
}
