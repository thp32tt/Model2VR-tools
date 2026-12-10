// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_native_capture_calibration.hpp"
#include <sstream>
#include <cstdlib>
using namespace model2vr_mame;
static void require(bool condition){if(!condition)std::abort();}
static DaytonaNativeCalibration parse(const char* s){
    std::istringstream in(s);return DaytonaNativeCalibration::Parse(in);
}
int main(){
    // Real recorder produces the same raw ADC chronology used by the
    // packaged calibrator. All selected endpoints are operator-labelled.
    const std::string trace="M2DRIVETIMELINE4\tdaytona\n"
        "1\t1\t0\tA\t0\t200\t0\n"
        "2\t1\t1\tA\t0\t120\t0\n"
        "3\t1\t2\tA\t0\t40\t0\n"
        "4\t1\t3\tA\t1\t220\t0\n"
        "5\t1\t4\tA\t1\t40\t0\n"
        "6\t1\t5\tA\t2\t35\t0\n"
        "7\t1\t6\tA\t2\t210\t0\n"
        "8\t1\t7\tL\t4\t0\t0\n";
    const DaytonaNativeCaptureRows ids{1,2,3,4,5,6,7};
    DaytonaNativeEndpoints endpoints{};
    std::istringstream raw(trace);
    require(DaytonaReadNativeCapture(raw,ids,endpoints));
    require(endpoints==DaytonaNativeEndpoints{200,120,40,220,40,35,210});
    const auto generated=DaytonaBuildNativeProfile(endpoints,std::array<double,3>{.1,.1,.2});
    require(!generated.empty()&&parse(generated.c_str()).mode==DaytonaNativeCalibration::Mode::Calibrated);
    auto mapped=parse(generated.c_str()).Apply(200,220,35);
    require(mapped.steering==32&&mapped.gas==32&&mapped.brake==32);
    const auto reject=[&](std::string input,DaytonaNativeCaptureRows selection=DaytonaNativeCaptureRows{1,2,3,4,5,6,7}){
        std::istringstream stream(input);DaytonaNativeEndpoints unchanged{1,2,3,4,5,6,7};
        require(!DaytonaReadNativeCapture(stream,selection,unchanged)&&unchanged==DaytonaNativeEndpoints{1,2,3,4,5,6,7});
    };
    reject(trace,{1,2,3,4,4,6,7});
    reject(trace,{1,2,4,3,5,6,7});
    reject(trace.substr(0,trace.size()-1));
    reject(std::string(129,'X')+"\n"+trace);
    reject(trace+std::string(129,'X')+"\n");
    auto nul=trace;nul.insert(nul.find("200"),1,'\0');reject(nul);
    std::string crlf;
    for(char ch:trace){if(ch=='\n')crlf+='\r';crlf+=ch;}
    std::istringstream windows(crlf);
    require(DaytonaReadNativeCapture(windows,ids,endpoints));
    reject(trace+"9\t1\t8\tA\t0\t128\t0\n");
    auto calibrated=trace;calibrated.replace(calibrated.find("220\t0"),5,"220\t1");reject(calibrated);
    const auto first_three=trace.substr(0,trace.find("4\t1\t3\tA"));
    const auto rest="6\t1\t5\tA\t1\t220\t0\n"
        "7\t1\t6\tA\t1\t40\t0\n"
        "8\t1\t7\tA\t2\t35\t0\n"
        "9\t1\t8\tA\t2\t210\t0\n";
    const DaytonaNativeCaptureRows split{1,2,3,6,7,8,9};
    reject(first_three+"4\t1\t3\tL\t0\t0\t0\n5\t1\t4\tL\t1\t0\t0\n"+rest,split);
    reject(first_three+"4\t0\t0\tL\t2\t0\t0\n5\t1\t4\tC\t0\t1\t0\n"+rest,split);
    reject(first_three+"4\t1\t3\tA\t1\t32\t3\n5\t1\t4\tC\t0\t1\t0\n"+rest,split);
    // A valid legacy V3 trace and a valid bounded prefix remain admissible.
    auto legacy=trace;legacy[15]='3';
    std::istringstream v3(legacy);
    require(DaytonaReadNativeCapture(v3,ids,endpoints));
    std::istringstream prefix(trace.substr(0,trace.find("8\t1\t7\tL")));
    require(DaytonaReadNativeCapture(prefix,ids,endpoints));
    auto old=trace;old[15]='2';reject(old);
    require(DaytonaBuildNativeProfile({40,40,200,220,40,35,210}).empty());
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
    // Inverted gas and normal brake reach the measured full-press margin,
    // while their independent release deadzones remain unchanged.
    p=parse("40 120 200 1 220 40 32 224 deadzone 0 0.125 0.125 pedal_saturation 0.125 0.125");
    require(p.mode==DaytonaNativeCalibration::Mode::Calibrated);
    a=p.Apply(120,220,32);require(a.gas==32&&a.brake==32);
    a=p.Apply(120,130,128);require(a.gas==128&&a.brake==128);
    a=p.Apply(120,60,200);require(a.gas==224&&a.brake==224);
    const auto saturated=DaytonaBuildNativeProfile({200,120,40,220,40,32,224},
        std::array<double,3>{0,.125,.125},std::array<double,2>{.125,.125});
    require(!saturated.empty()&&parse(saturated.c_str()).Apply(120,60,200).gas==224);
    require(DaytonaBuildNativeProfile({200,120,40,220,40,32,224},{},std::array<double,2>{.26,0}).empty());
    for(auto s:{"40 120 200 1 220 40 32 224 pedal_saturation 0.3 0",
                "40 120 200 1 220 40 32 224 pedal_saturation 0.1 -0.1",
                "40 120 200 1 220 40 32 224 pedal_saturation 0.1",
                "40 120 200 1 220 40 32 224 pedal_saturation 0 0 pedal_saturation 0 0"})
        require(parse(s).mode==DaytonaNativeCalibration::Mode::Invalid);
    const auto curved=DaytonaBuildNativeProfile({200,120,40,220,40,32,224},{},{},{},
        std::array<double,3>{2,2,0.5});
    require(!curved.empty());
    auto cp=parse(curved.c_str());require(cp.mode==DaytonaNativeCalibration::Mode::Calibrated);
    a=cp.Apply(80,130,80);require(a.steering==152&&a.gas==80&&a.brake==128);
    a=cp.Apply(120,220,32);require(a.steering==128&&a.gas==32&&a.brake==32);
    a=cp.Apply(40,40,224);require(a.steering==224&&a.gas==224&&a.brake==224);
    require(DaytonaBuildNativeProfile({200,120,40,220,40,32,224},{},{},{},std::array<double,3>{1,2.01,1}).empty());
    for(auto bad:{"40 120 200 1 220 40 32 224 response_curve 0.49 1 1",
                  "40 120 200 1 220 40 32 224 response_curve 1 1",
                  "40 120 200 1 220 40 32 224 response_curve 1 1 1 response_curve 1 1 1"})
        require(parse(bad).mode==DaytonaNativeCalibration::Mode::Invalid);
    // Asymmetric steering margins are cabinet left/right even when raw polarity is inverted.
    p=parse("40 120 200 1 220 40 32 224 deadzone .125 0 0 steering_saturation .25 .125");
    require(p.mode==DaytonaNativeCalibration::Mode::Calibrated);
    require(p.Apply(180,220,32).steering==32&&p.Apply(50,220,32).steering==224);
    require(p.Apply(120,220,32).steering==128&&p.Apply(130,220,32).steering==128);
    require(p.Apply(155,220,32).steering==80&&p.Apply(80,220,32).steering==176);
    const auto steering_profile=DaytonaBuildNativeProfile({200,120,40,220,40,32,224},
        std::array<double,3>{.125,0,0},{},std::array<double,2>{.25,.125});
    require(!steering_profile.empty()&&parse(steering_profile.c_str()).Apply(180,220,32).steering==32);
    for(auto s:{"40 120 200 1 220 40 32 224 steering_saturation .26 0",
                "40 120 200 1 220 40 32 224 steering_saturation 0 -0.1",
                "40 120 200 1 220 40 32 224 steering_saturation .1",
                "40 120 200 1 220 40 32 224 steering_saturation 0 0 steering_saturation 0 0"})
        require(parse(s).mode==DaytonaNativeCalibration::Mode::Invalid);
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
