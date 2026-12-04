// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_view_profile.hpp"
#include <iostream>
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){
#else
int main(int argc,char** argv){
#endif
    if(argc!=2){std::cerr<<"Usage: DaytonaCameraCheck <explicit camera profile>\n";return 2;}
    DaytonaBridgeProfile p{};
    if(!model2vr_mame::ReadDaytonaBridgeProfile(std::filesystem::path(argv[1]),p)){
        std::cerr<<"Camera profile rejected: unreadable, malformed or outside numeric bounds\n";return 1;
    }
    std::cout<<"Camera profile structure accepted; real camera calibration UNTESTED\n";
    return 0;
}
