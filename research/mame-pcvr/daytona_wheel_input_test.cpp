// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_wheel_input.hpp"
#include "daytona_cabinet_controls.hpp"
#include <limits>
using namespace model2vr_mame;
int main(){
    DaytonaAxisCalibration steer{-100,10,200,false};
    DaytonaPedalCalibration gas{0,100},brake{100,0};
    DaytonaCabinetInput out;
    if(!MapDaytonaWheel({10,0,100,0,true},steer,gas,brake,out)||out.steering!=128||out.gas!=32||out.brake!=32)return 1;
    if(!MapDaytonaWheel({-100,100,0,4,true},steer,gas,brake,out)||out.steering!=32||out.gas!=224||out.brake!=224||out.gear!=4)return 2;
    steer.invert=true;
    if(!MapDaytonaWheel({-200,50,50,1,true},steer,gas,brake,out)||out.steering!=224||out.gas!=128||out.brake!=128)return 3;
    if(MapDaytonaWheel({0,100,0,4,false},steer,gas,brake,out)||out.steering!=128||out.gas!=32||out.brake!=32||out.gear)return 4;
    if(MapDaytonaWheel({0,0,std::numeric_limits<double>::infinity(),1,true},steer,gas,brake,out))return 5;
    if(MapDaytonaWheel({0,0,0,1,true},steer,gas,{0,0},out)||out.steering!=128)return 6;
    // The optional deadzone suppresses only the beginning of calibrated
    // travel and remaps the rest to the original exact endpoints.
    DaytonaAxisCalibration dz{-100,0,100,false,0.1};
    DaytonaPedalCalibration dg{0,100,0.1},db{100,0,0.1};
    if(!MapDaytonaWheel({10,10,90,0,true},dz,dg,db,out)||out.steering!=128||out.gas!=32||out.brake!=32)return 14;
    if(!MapDaytonaWheel({55,55,45,0,true},dz,dg,db,out)||out.steering!=176||out.gas!=128||out.brake!=128)return 15;
    if(!MapDaytonaWheel({-55,100,0,0,true},dz,dg,db,out)||out.steering!=80||out.gas!=224||out.brake!=224)return 16;
    dz.invert=true;
    if(!MapDaytonaWheel({-100,0,100,0,true},dz,dg,db,out)||out.steering!=224||out.gas!=32||out.brake!=32)return 17;
    dg.deadzone=0.251;
    if(MapDaytonaWheel({100,100,0,0,true},dz,dg,db,out)||out.steering!=128||out.gas!=32||out.brake!=32)return 18;
    dg.deadzone=0;dz.deadzone=std::numeric_limits<double>::quiet_NaN();
    if(MapDaytonaWheel({0,0,0,0,true},dz,dg,db,out))return 19;
    // Curve applies after endpoint calibration and is optional per axis.
    DaytonaAxisCalibration curved{-100,0,100,false,0,0,0,2};
    DaytonaPedalCalibration cg{0,100,0,0,2},cb{100,0,0,0,0.5};
    if(!MapDaytonaWheel({-50,50,75,0,true},curved,cg,cb,out)||out.steering!=104||out.gas!=80||out.brake!=128)return 20;
    if(!MapDaytonaWheel({-50,50,75,0,true},curved,cg,cb,out,false)||out.steering!=80||out.gas!=128||out.brake!=80)return 21;
    if(!MapDaytonaWheel({100,100,100,0,true},curved,cg,cb,out)||out.steering!=224||out.gas!=224||out.brake!=32)return 22;
    curved.invert=true;
    if(!MapDaytonaWheel({-50,0,0,0,true},curved,cg,cb,out)||out.steering!=152||out.gas!=32||out.brake!=224)return 23;
    cg.response=2.01;
    if(MapDaytonaWheel({0,0,0,0,true},curved,cg,cb,out)||out.steering!=128||out.gas!=32||out.brake!=32)return 24;
    cg.response=1;curved.response=std::numeric_limits<double>::quiet_NaN();
    if(MapDaytonaWheel({0,0,0,0,true},curved,cg,cb,out))return 25;
    std::uint8_t prev=0x60,g=0;
    auto step=[&](std::uint8_t bits){g=DaytonaGearStep(bits,g,prev);return g;};
    if(step(0x40)!=0||step(0)!=0||step(0x40)!=1||step(0x40)!=1)return 7;
    if(step(0)!=1||step(0x60)!=1||step(0x20)!=1||step(0)!=1||step(0x20)!=0)return 8;
    if(step(0x50)!=4||step(0x40)!=4||step(0)!=4||step(0x40)!=4)return 9;
    if(step(0x03)!=0||step(0x20)!=0||step(0)!=0||step(0x08)!=3)return 10;
    g=255;if(step(0)!=0)return 11;
    DaytonaRecenterKey key;
    if(key.Poll(true,true)||key.Poll(true,false)||!key.Poll(true,true)||key.Poll(true,true))return 12;
    if(key.Poll(false,false)||key.Poll(true,true)||key.Poll(true,false)||!key.Poll(true,true))return 13;
    return 0;
}
