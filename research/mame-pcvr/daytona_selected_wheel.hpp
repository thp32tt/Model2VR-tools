// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_wheel_input.hpp"
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <locale>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
namespace model2vr_mame {
enum class SelectedWheelMode { Native, Explicit, Invalid };
struct SelectedWheelProfile {
    SelectedWheelMode mode=SelectedWheelMode::Native;
    std::string id;
    std::array<int,3> axes{};
    DaytonaAxisCalibration steering{};
    DaytonaPedalCalibration gas{},brake{};
    // Native GEARS bit order: neutral,1,2,3,4,paddle-down,paddle-up.
    std::array<int,7> buttons{{-1,-1,-1,-1,-1,-1,-1}};
    bool GearOverride()const noexcept {for(int b:buttons)if(b>=0)return true;return false;}
    static SelectedWheelProfile Parse(std::istream& in){
        SelectedWheelProfile p;p.mode=SelectedWheelMode::Invalid;
        if(!std::getline(in,p.id))return p;
        if(!p.id.empty()&&p.id.back()=='\r')p.id.pop_back();
        if(p.id.empty()||p.id.size()>1024)return p;
        for(int& a:p.axes)if(!(in>>a)||a<0||a>7)return p;
        if(p.axes[0]==p.axes[1]||p.axes[0]==p.axes[2]||p.axes[1]==p.axes[2])return p;
        int invert=-1;
        if(!(in>>p.steering.minimum>>p.steering.center>>p.steering.maximum>>invert
            >>p.gas.released>>p.gas.pressed>>p.brake.released>>p.brake.pressed)||
            (invert!=0&&invert!=1))return p;
        for(double v:{p.steering.minimum,p.steering.center,p.steering.maximum,
                      p.gas.released,p.gas.pressed,p.brake.released,p.brake.pressed})
            if(!std::isfinite(v)||v< -65536||v>65536)return p;
        p.steering.invert=invert!=0;
        std::uint32_t used=0;
        for(int& b:p.buttons){
            if(!(in>>b)||b< -1||b>31)return p;
            if(b>=0){const auto bit=std::uint32_t(1)<<b;if(used&bit)return p;used|=bit;}
        }
        in>>std::ws;if(!in.eof())return p;
        DaytonaCabinetInput check;
        if(!MapDaytonaWheel({0,0,0,0,true},p.steering,p.gas,p.brake,check))return p;
        p.mode=SelectedWheelMode::Explicit;return p;
    }
};
struct SelectedWheelSample {
    SelectedWheelMode mode=SelectedWheelMode::Native;
    bool fresh=false,gear_override=false;
    DaytonaCabinetInput cabinet{};
    std::uint8_t gear_bits=0;
    std::uint64_t generation=0; // increments at each observed live-to-lost boundary
};
class SelectedWheelState {
public:
    using Clock=std::chrono::steady_clock;
private:
    const SelectedWheelProfile profile_;
    std::mutex mutex_;
    SelectedWheelSample sample_;
    Clock::time_point last_{};
    std::uint64_t generation_=0;
    void Clear()noexcept {
        if(sample_.fresh)++generation_;
        sample_={profile_.mode,false,profile_.GearOverride(),{},0,generation_};last_={};
    }
public:
    explicit SelectedWheelState(SelectedWheelProfile profile={}):profile_(std::move(profile)){Clear();}
    bool Matches(std::string_view id)const noexcept {
        return profile_.mode==SelectedWheelMode::Explicit&&id==profile_.id;
    }
    void Lost(std::string_view id){
        if(!Matches(id))return;
        std::lock_guard<std::mutex> lock(mutex_);Clear();
    }
    bool Publish(std::string_view id,const std::array<std::int32_t,8>& axes,std::uint8_t available,
                 std::uint32_t buttons,unsigned button_count,Clock::time_point now=Clock::now()){
        if(!Matches(id))return false;
        std::lock_guard<std::mutex> lock(mutex_);
        for(int a:profile_.axes)if(!(available&(1u<<a))||axes[a]< -65536||axes[a]>65536){Clear();return false;}
        if(sample_.fresh&&now<last_){Clear();return false;}
        if(sample_.fresh&&now-last_>std::chrono::milliseconds(250))Clear();
        SelectedWheelSample next{profile_.mode,true,profile_.GearOverride(),{},0,generation_};
        for(unsigned i=0;i<profile_.buttons.size();++i){
            const auto b=profile_.buttons[i];if(b<0)continue;
            if(static_cast<unsigned>(b)>=button_count){Clear();return false;}
            if(buttons&(std::uint32_t(1)<<b))next.gear_bits|=std::uint8_t(1u<<i);
        }
        if(!MapDaytonaWheel({double(axes[profile_.axes[0]]),double(axes[profile_.axes[1]]),
             double(axes[profile_.axes[2]]),0,true},profile_.steering,profile_.gas,profile_.brake,next.cabinet)){
            Clear();return false;
        }
        sample_=next;last_=now;return true;
    }
    SelectedWheelSample Read(Clock::time_point now=Clock::now()){
        if(profile_.mode!=SelectedWheelMode::Explicit)return {profile_.mode,false,profile_.GearOverride(),{},0,0};
        std::lock_guard<std::mutex> lock(mutex_);
        if(sample_.fresh&&(now<last_||now-last_>std::chrono::milliseconds(250)))Clear();
        return sample_;
    }
};
inline SelectedWheelState& SelectedDaytonaWheel(){
    static SelectedWheelState state([]{
        const char* path=std::getenv("DAYTONAVR_WHEEL_PROFILE");
        if(!path)return SelectedWheelProfile{};
        std::ifstream in(path);in.imbue(std::locale::classic());
        auto p=SelectedWheelProfile::Parse(in);
        if(p.mode==SelectedWheelMode::Invalid)
            std::cerr<<"DAYTONAVR_WHEEL_PROFILE invalid; selected wheel input disabled\n";
        return p;
    }());
    return state;
}
}
