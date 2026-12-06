// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_native_calibration.hpp"
#include <sstream>
#include <cstdlib>
using namespace model2vr_mame;
static void require(bool condition){if(!condition)std::abort();}
static DaytonaNativeCalibration parse(const char* s){
    std::istringstream in(s);return DaytonaNativeCalibration::Parse(in);
}
int main(){
    auto a=DaytonaNativeCalibration{}.Apply(50,90,200);
    require(a.steering==50&&a.gas==90&&a.brake==200);
    auto p=parse("40 120 200 1 220 40 35 210");
    require(p.mode==DaytonaNativeCalibration::Mode::Calibrated);
    a=p.Apply(40,220,35);require(a.steering==224&&a.gas==32&&a.brake==32);
    a=p.Apply(200,40,210);require(a.steering==32&&a.gas==224&&a.brake==224);
    a=p.Apply(120,130,122);require(a.steering==128&&a.gas==128&&a.brake==127);
    // Same calibrated travel mapping as the selected DirectInput path.
    // Native MAME ownership is unchanged, and omitted deadzones are zero.
    p=parse("40 120 200 1 220 40 35 210 deadzone 0.1 0.1 0.2");
    require(p.mode==DaytonaNativeCalibration::Mode::Calibrated);
    a=p.Apply(112,202,70);require(a.steering==128&&a.gas==32&&a.brake==32);
    a=p.Apply(40,40,210);require(a.steering==224&&a.gas==224&&a.brake==224);
    a=p.Apply(200,220,35);require(a.steering==32&&a.gas==32&&a.brake==32);
    a=p.Apply(76,121,140);require(a.steering==176&&a.gas==128&&a.brake==128);
    for(auto s:{"","40 120 200 2 220 40 35 210","40 40 200 0 220 40 35 210",
                "40 120 200 0 220 220 35 210","0 120 200 0 220 40 35 210",
                "40 120 200 0 220 40 35 210 extra","nan 120 200 0 220 40 35 210",
                "40 120 200 0 220 40 35 210 deadzone -0.1 0 0",
                "40 120 200 0 220 40 35 210 deadzone 0 0 0.26",
                "40 120 200 0 220 40 35 210 deadzone 0 0",
                "40 120 200 0 220 40 35 210 deadzone 0 0 0 deadzone 0 0 0"}){
        p=parse(s);require(p.mode==DaytonaNativeCalibration::Mode::Invalid);
        a=p.Apply(224,224,224);require(a.steering==128&&a.gas==32&&a.brake==32);
    }
}
