// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
namespace model2vr_mame {
// The emulator owns this gate, not the XR worker. A successful asynchronous
// Start is not permission to copy scene buffers until the renderer is ready.
// Terminal status revokes the producer epoch; only an explicit new Arm may
// subscribe again. Never unsubscribe a different owner's mailbox epoch.
template<class Mailbox> class DaytonaBridgeProducer {
    Mailbox& box_;
    uint64_t epoch_=0;
    bool armed_=false;
public:
    explicit DaytonaBridgeProducer(Mailbox& box):box_(box){}
    DaytonaBridgeProducer(const DaytonaBridgeProducer&)=delete;
    DaytonaBridgeProducer& operator=(const DaytonaBridgeProducer&)=delete;
    void Stop(){if(epoch_)box_.Unsubscribe(epoch_);epoch_=0;armed_=false;}
    void Arm(){Stop();armed_=true;}
    bool Armed()const noexcept{return armed_;}
    uint64_t Epoch()const noexcept{return epoch_;}
    bool Admit(int status){
        if(!armed_)return false;
        if(status==DAYTONA_BRIDGE_STARTING&&!epoch_)return false;
        if(status!=DAYTONA_BRIDGE_RUNNING){Stop();return false;}
        if(!epoch_){epoch_=box_.Subscribe();if(!epoch_)armed_=false;}
        return epoch_!=0;
    }
};
}
