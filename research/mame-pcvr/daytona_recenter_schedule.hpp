// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
namespace model2vr_mame {
// Local-space changes take effect at the runtime's changeTime, not at event
// receipt. Manual/session recenter must not erase a future space change.
class DaytonaRecenterSchedule {
    bool immediate_=true;
    std::array<std::int64_t,16> times_{};
    std::size_t count_=0;
public:
    void Request() noexcept {immediate_=true;}
    bool Schedule(std::int64_t time) noexcept {
        if(time<=0)return false;
        std::size_t i=0;
        while(i<count_&&times_[i]<time)++i;
        if(i<count_&&times_[i]==time)return true;
        if(count_==times_.size())return false;
        for(std::size_t j=count_;j>i;--j)times_[j]=times_[j-1];
        times_[i]=time;++count_;return true;
    }
    bool Due(std::int64_t display_time)const noexcept {
        return display_time>0&&(immediate_||(count_&&times_[0]<=display_time));
    }
    // Includes a future LOCAL space change even when the current anchor is valid.
    bool Pending() const noexcept {return immediate_||count_!=0;}
    // Called only after a valid tracked anchor AND both valid eye poses.
    void Commit(std::int64_t display_time) noexcept {
        if(display_time<=0)return;
        immediate_=false;
        std::size_t n=0;
        while(n<count_&&times_[n]<=display_time)++n;
        for(std::size_t i=n;i<count_;++i)times_[i-n]=times_[i];
        count_-=n;
    }
};
}
