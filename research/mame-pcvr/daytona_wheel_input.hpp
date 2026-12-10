// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
namespace model2vr_mame {
// Original MAME Daytona input port range 0x20..0xe0, center 0x80.
// Device raw axis calibration is deliberately independent of vendor IDs.
// Optional operator-specified deadzones are fractions of calibrated travel,
// not raw DirectInput units or a presumed MOZA hardware setting.
struct DaytonaAxisCalibration { double minimum=0,center=0,maximum=0;bool invert=false;double deadzone=0,left_saturation=0,right_saturation=0,response=1; };
struct DaytonaPedalCalibration { double released=0,pressed=0;double deadzone=0,saturation=0,response=1; };
inline bool DaytonaValidDeadzone(double fraction) noexcept {
    return std::isfinite(fraction)&&fraction>=0&&fraction<=0.25;
}
// Operator-selected response exponent after measured deadzone/saturation.
// Unity preserves legacy arithmetic. Endpoints stay unchanged.
inline bool DaytonaValidResponse(double value) noexcept {
    return std::isfinite(value)&&value>=0.5&&value<=2.0;
}
// Stable ASCII descriptor for the immutable profile actually loaded by the
// game and the packaged calibrator. No device ID, raw data or force command.
inline std::string DaytonaResponseProfileDescriptor(const DaytonaAxisCalibration& steering,
    const DaytonaPedalCalibration& gas,const DaytonaPedalCalibration& brake){
    if(!DaytonaValidResponse(steering.response)||!DaytonaValidResponse(gas.response)||
       !DaytonaValidResponse(brake.response))return {};
    std::ostringstream out;out.imbue(std::locale::classic());
    out<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<steering.response<<' '<<gas.response<<' '<<brake.response;
    return out.str();
}
// Emit the complete line as one stdio operation so concurrent diagnostics
// cannot splice a partial descriptor into the capture stream.
inline std::string DaytonaResponseProfileLine(bool selected,const DaytonaAxisCalibration& steering,
    const DaytonaPedalCalibration& gas,const DaytonaPedalCalibration& brake){
    const auto values=DaytonaResponseProfileDescriptor(steering,gas,brake);
    if(values.empty())return {};
    return std::string("DaytonaVR loaded input response: ")+(selected?"selected ":"native ")+values+'\n';
}
inline void DaytonaLogResponseProfile(bool selected,const DaytonaAxisCalibration& steering,
    const DaytonaPedalCalibration& gas,const DaytonaPedalCalibration& brake){
    const auto line=DaytonaResponseProfileLine(selected,steering,gas,brake);
    if(!line.empty())std::fputs(line.c_str(),stderr);
}
inline double DaytonaResponse(double travel,double exponent) noexcept {
    return exponent==1||travel==0||travel==1?travel:std::pow(travel,exponent);
}
inline double DaytonaRemoveDeadzone(double magnitude,double fraction) noexcept {
    if(fraction==0)return magnitude;
    return magnitude<=fraction?0:(magnitude-fraction)/(1-fraction);
}
struct DaytonaWheelSample {double steering=0,gas=0,brake=0;unsigned gear=0;bool connected=false;};
struct DaytonaCabinetInput {std::uint8_t steering=0x80,gas=0x20,brake=0x20,gear=0;};
inline bool MapDaytonaWheel(const DaytonaWheelSample& raw,const DaytonaAxisCalibration& steer,
    const DaytonaPedalCalibration& gas,const DaytonaPedalCalibration& brake,DaytonaCabinetInput& output,bool apply_response=true){
    output={};
    if(!raw.connected||raw.gear>4||!std::isfinite(raw.steering)||!std::isfinite(raw.gas)||
       !std::isfinite(raw.brake)||!std::isfinite(steer.minimum)||!std::isfinite(steer.center)||
       !std::isfinite(steer.maximum)||steer.minimum>=steer.center||steer.center>=steer.maximum||
       !std::isfinite(steer.center-steer.minimum)||!std::isfinite(steer.maximum-steer.center)||
       !DaytonaValidDeadzone(steer.deadzone)||!DaytonaValidDeadzone(steer.left_saturation)||
       !DaytonaValidDeadzone(steer.right_saturation)||!DaytonaValidResponse(steer.response))return false;
    const auto clamp=[](double v,double lo,double hi){return std::min(hi,std::max(lo,v));};
    const auto v=clamp(raw.steering,steer.minimum,steer.maximum);
    double x=v<steer.center?(v-steer.center)/(steer.center-steer.minimum):
        (v-steer.center)/(steer.maximum-steer.center);
    if(steer.invert)x=-x;
    // Left/right refer to cabinet direction after inversion, not raw polarity.
    // Preserve the old arithmetic when the optional measured margin is zero.
    const auto steering_margin=x<0?steer.left_saturation:steer.right_saturation;
    x=std::copysign(steering_margin==0?DaytonaRemoveDeadzone(std::abs(x),steer.deadzone):
        clamp((std::abs(x)-steer.deadzone)/(1-steer.deadzone-steering_margin),0,1),x);
    if(apply_response)x=std::copysign(DaytonaResponse(std::abs(x),steer.response),x);
    auto pedal=[&](double r,const DaytonaPedalCalibration& c,std::uint8_t& dest){
        if(!std::isfinite(c.released)||!std::isfinite(c.pressed)||c.released==c.pressed||
            !std::isfinite(c.pressed-c.released)||!DaytonaValidDeadzone(c.deadzone)||
            !DaytonaValidDeadzone(c.saturation)||!DaytonaValidResponse(c.response))return false;
        r=clamp(r,std::min(c.released,c.pressed),std::max(c.released,c.pressed));
        const auto travel=(r-c.released)/(c.pressed-c.released);
        // Preserve the exact previous arithmetic when the extension is off.
        // Optional full-press saturation is a fraction of measured travel,
        // independent of the release deadzone and raw axis polarity.
        const double mapped=c.saturation==0?DaytonaRemoveDeadzone(travel,c.deadzone):
            clamp((travel-c.deadzone)/(1-c.deadzone-c.saturation),0,1);
        const double response=apply_response?c.response:1;
        dest=static_cast<std::uint8_t>(std::lround(c.deadzone==0&&c.saturation==0&&response==1?
            32+192*(r-c.released)/(c.pressed-c.released):32+192*DaytonaResponse(mapped,response)));
        return true;
    };
    DaytonaCabinetInput next;
    next.steering=static_cast<std::uint8_t>(std::lround(128+96*x));
    if(!pedal(raw.gas,gas,next.gas)||!pedal(raw.brake,brake,next.brake))return false;
    next.gear=static_cast<std::uint8_t>(raw.gear);output=next;return true;
}
}
