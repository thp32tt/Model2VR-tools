// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_path.hpp"
#include <filesystem>
#include "daytona_wheel_input.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <locale>
namespace model2vr_mame {
// Values from native MAME ports, not raw DirectInput units.
struct DaytonaNativeCalibration {
    enum class Mode { Native, Calibrated, Invalid };
    Mode mode=Mode::Native;
    DaytonaAxisCalibration steering{};
    DaytonaPedalCalibration gas{},brake{};
    static DaytonaNativeCalibration Parse(std::istream& in) {
        DaytonaNativeCalibration p;
        p.mode=Mode::Invalid;
        int invert=-1;
        if(!(in>>p.steering.minimum>>p.steering.center>>p.steering.maximum>>invert
            >>p.gas.released>>p.gas.pressed>>p.brake.released>>p.brake.pressed))return p;
        if(invert!=0&&invert!=1)return p;
        bool deadzone_seen=false,saturation_seen=false,steering_saturation_seen=false,response_seen=false;
        in>>std::ws;
        while(!in.eof()){
            std::string option;
            if(!(in>>option))return p;
            if(option=="deadzone"&&!deadzone_seen){
                if(!(in>>p.steering.deadzone>>p.gas.deadzone>>p.brake.deadzone))return p;
                deadzone_seen=true;
            }else if(option=="pedal_saturation"&&!saturation_seen){
                if(!(in>>p.gas.saturation>>p.brake.saturation))return p;
                saturation_seen=true;
            }else if(option=="steering_saturation"&&!steering_saturation_seen){
                if(!(in>>p.steering.left_saturation>>p.steering.right_saturation))return p;
                steering_saturation_seen=true;
            }else if(option=="response_curve"&&!response_seen){
                if(!(in>>p.steering.response>>p.gas.response>>p.brake.response))return p;
                response_seen=true;
            }else return p;
            in>>std::ws;
        }
        for(double v:{p.steering.minimum,p.steering.center,p.steering.maximum,
                      p.gas.released,p.gas.pressed,p.brake.released,p.brake.pressed})
            if(!std::isfinite(v)||v<32||v>224)return p;
        p.steering.invert=invert!=0;
        DaytonaCabinetInput check;
        if(!MapDaytonaWheel({128,32,32,0,true},p.steering,p.gas,p.brake,check))return p;
        p.mode=Mode::Calibrated;
        return p;
    }
    static DaytonaNativeCalibration Read(const std::filesystem::path& path){
        DaytonaNativeCalibration invalid;invalid.mode=Mode::Invalid;
        return DaytonaReadInputProfile(path,invalid);
    }
    DaytonaCabinetInput Apply(std::uint8_t s,std::uint8_t g,std::uint8_t b) const {
        if(mode==Mode::Native)return {s,g,b,0};
        DaytonaCabinetInput out;
        if(mode==Mode::Calibrated)
            MapDaytonaWheel({double(s),double(g),double(b),0,true},steering,gas,brake,out);
        return out;
    }
};
inline const DaytonaNativeCalibration& NativeDaytonaCalibration(){
    static const auto profile=[]{
        const auto* path=DaytonaPathEnv("DAYTONAVR_INPUT_PROFILE");
        if(!path)return DaytonaNativeCalibration{};
        auto p=DaytonaNativeCalibration::Read(std::filesystem::path(path));
        if(p.mode==DaytonaNativeCalibration::Mode::Invalid)
            std::cerr<<"DAYTONAVR_INPUT_PROFILE invalid; steering centered and pedals released\n";
        else
            std::cerr<<"DaytonaVR loaded input response: native "
                <<DaytonaResponseProfileDescriptor(p.steering,p.gas,p.brake)<<"\n";
        return p;
    }();
    return profile;
}
}
