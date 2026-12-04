// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_wheel_input.hpp"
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
    return 0;
}
