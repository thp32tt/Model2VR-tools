// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace model2vr_mame {
// Native GEARS bits 0..4 are the original latched H-pattern; bits 5/6
// are optional down/up paddles. Explicit gear always wins. No motor output.
inline std::uint8_t DaytonaGearStep(std::uint8_t buttons, std::uint8_t current,
                                   std::uint8_t& previous) noexcept {
    const auto paddles=std::uint8_t(buttons&0x60);
    const auto rising=std::uint8_t(paddles&~previous);
    previous=paddles;
    if(current>4)current=0;
    for(std::uint8_t i=0;i<5;++i)
        if(buttons&(1u<<i))return i;
    if(paddles==0x40&&rising==0x40&&current<4)return current+1;
    if(paddles==0x20&&rising==0x20&&current>0)return current-1;
    return current;
}
// Require an observed release while eligible, so focus/session loss or a
// held shortcut during startup cannot cause an unexpected recenter.
class DaytonaRecenterKey {
    bool armed_=false;
public:
    bool Poll(bool eligible,bool pressed) noexcept {
        if(!eligible){armed_=false;return false;}
        if(!pressed){armed_=true;return false;}
        const bool fire=armed_;armed_=false;return fire;
    }
};
}
