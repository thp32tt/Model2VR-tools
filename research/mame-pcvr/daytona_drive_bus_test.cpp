// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_drive_bus.hpp"
#include <cstring>
using namespace model2vr_mame;
int main(){
    auto* f=std::tmpfile();if(!f)return 1;
    DaytonaDriveBusTrace t(f);
    if(!t.Record(0x2f,255,0,1)||!t.Record(0x40,7,0,1)||!t.Record(0x83,0,1,0))return 2;
    if(t.Record(0x30,0,1,0)||t.Record(0x40,0,1,1))return 3;
    std::rewind(f);char line[128]{};
    const char* rows[]={"M2DRIVEBUS1\tdaytona\n","1\t0\t1\t47\t255\n","2\t0\t1\t64\t7\n","3\t1\t0\t131\t0\n"};
    for(const auto* row:rows)if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 4;
    if(std::fgets(line,sizeof(line),f))return 5;
    std::fclose(f);f=std::tmpfile();if(!f)return 6;
    DaytonaDriveBusTrace bad(f);
    if(!bad.Record(0x20,1,2,0)||bad.Record(0x20,2,1,0)||bad.Record(0x20,3,3,0))return 7;
    std::fclose(f);f=std::tmpfile();if(!f)return 8;
    DaytonaDriveTransactionTrace io(f);
    if(!io.Record(true,0x80,0,3,0)||!io.Record(false,0x80,1,3,0)||
       !io.Record(false,0x80,1,3,0)||!io.Record(false,0x80,0,3,1))return 9;
    if(io.Record(false,0x20,1,2,0)||io.Record(true,0x20,1,4,0))return 10;
    std::rewind(f);
    const char* io_rows[]={"M2DRIVEIO1\tdaytona\n","1\t3\t0\tW\t128\t0\n",
        "2\t3\t0\tR\t128\t1\n","3\t3\t0\tR\t128\t1\n","4\t3\t1\tR\t128\t0\n"};
    for(const auto* row:io_rows)if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 11;
    if(std::fgets(line,sizeof(line),f))return 12;
    std::fclose(f);return 0;
}
