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
    std::fclose(f);f=std::tmpfile();if(!f)return 13;
    DaytonaDriveTimeline all(f);
    if(!all.Record('A',0,128,2,4,0)||!all.Record('C',0,42,0,4,0)||
       !all.Record('W',0x23,7,0,4,0)||!all.Record('P',0,7,0,4,0)||
       !all.Record('R',0x80,1,0,4,0)||!all.Record('R',0x80,1,0,4,0)||
       !all.Record('A',0,128,2,4,1)||!all.Record('A',0,128,3,4,2))return 14;
    // A duplicate cabinet read advances time but not sequence; a rewind
    // fails closed, and no later event may reopen the evidence stream.
    if(!all.Record('A',0,128,3,4,3)||all.Record('C',0,1,0,4,2)||
       all.Record('W',0x23,1,0,5,0))return 15;
    std::rewind(f);
    const char* timeline[]={"M2DRIVETIMELINE4\tdaytona\n","1\t4\t0\tA\t0\t128\t2\n",
        "2\t4\t0\tC\t0\t42\t0\n","3\t4\t0\tW\t35\t7\t0\n","4\t4\t0\tP\t0\t7\t0\n",
        "5\t4\t0\tR\t128\t1\t0\n","6\t4\t0\tR\t128\t1\t0\n","7\t4\t2\tA\t0\t128\t3\n"};
    for(const auto* row:timeline)if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 16;
    if(std::fgets(line,sizeof(line),f))return 17;
    std::fclose(f);f=std::tmpfile();if(!f)return 18;
    DaytonaDriveTimeline invalid(f);
    if(invalid.Record('P',1,0,0,0,0)||invalid.Record('C',0,0,0,0,1))return 19;
    std::fclose(f);f=std::tmpfile();if(!f)return 20;
    DaytonaDriveTimeline armed(f,30);
    if(!armed.Record('A',0,128,2,29,999999999999999999LL)||
       !armed.Record('A',0,128,2,30,0)||!armed.Record('W',0x40,255,0,30,0))return 21;
    std::rewind(f);
    const char* armed_rows[]={"M2DRIVETIMELINE4\tdaytona\n","1\t30\t0\tA\t0\t128\t2\n","2\t30\t0\tW\t64\t255\t0\n"};
    for(const auto* row:armed_rows)if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 22;
    if(std::fgets(line,sizeof(line),f)||armed.Record('W',0x40,1,0,29,0))return 23;
    if(DaytonaTimelineStart(nullptr)!=0||DaytonaTimelineStart("")!=0||
       DaytonaTimelineStart("30")!=30||DaytonaTimelineStart("9223372036854775807")!=9223372036854775807LL||
       DaytonaTimelineStart("9223372036854775808")!=-1||DaytonaTimelineStart("-1")!=-1||
       DaytonaTimelineStart("12s")!=-1||DaytonaTimelineStart(" 1")!=-1)return 24;
    std::fclose(f);f=std::tmpfile();if(!f)return 25;
    DaytonaDriveTimeline pins(f);
    if(!pins.Record('W',0x4f,255,0,6,0)||!pins.Record('O',0x40,9,0,6,0)||
       !pins.Record('O',0x47,0,0,6,0)||!pins.Record('T',0x42,1,0,6,0)||
       !pins.Record('P',0,7,0,6,0))return 26;
    std::rewind(f);
    const char* pin_rows[]={"M2DRIVETIMELINE4\tdaytona\n","1\t6\t0\tW\t79\t255\t0\n",
        "2\t6\t0\tO\t64\t9\t0\n","3\t6\t0\tO\t71\t0\t0\n",
        "4\t6\t0\tT\t66\t1\t0\n","5\t6\t0\tP\t0\t7\t0\n"};
    for(const auto* row:pin_rows)if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 27;
    if(std::fgets(line,sizeof(line),f)||pins.Record('T',0x42,2,0,6,1)||
       pins.Record('O',0x40,1,0,6,2))return 28;
    std::fclose(f);f=std::tmpfile();if(!f)return 29;
    DaytonaDriveTimeline duplicate(f);
    if(duplicate.Record('O',0x23,7,0,0,0))return 30;
    std::fclose(f);f=std::tmpfile();if(!f)return 31;
    DaytonaDriveTimeline lifecycle(f,30);
    if(!lifecycle.Record('L',2,0,0,0,0)||!lifecycle.Record('A',0,128,2,30,0)||
       !lifecycle.Record('L',0,0,0,30,1)||!lifecycle.Record('L',1,0,0,30,1)||
       !lifecycle.Record('A',0,128,2,30,2)||!lifecycle.Record('A',0,128,2,30,3)||
       !lifecycle.Record('L',3,0,0,20,0)||!lifecycle.Record('A',0,128,2,20,0)||
       !lifecycle.Record('L',4,0,0,20,1)||lifecycle.Record('C',0,0,0,20,2))return 32;
    std::rewind(f);
    const char* life_rows[]={"M2DRIVETIMELINE4\tdaytona\n","1\t30\t0\tA\t0\t128\t2\n",
        "2\t30\t1\tL\t0\t0\t0\n","3\t30\t1\tL\t1\t0\t0\n",
        "4\t30\t2\tA\t0\t128\t2\n","5\t20\t0\tL\t3\t0\t0\n",
        "6\t20\t0\tA\t0\t128\t2\n","7\t20\t1\tL\t4\t0\t0\n"};
    for(const auto* row:life_rows)if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 33;
    if(std::fgets(line,sizeof(line),f))return 34;
    if(lifecycle.State()!=DaytonaTimelineState::ExitRecorded||lifecycle.Count()!=7||
       invalid.State()!=DaytonaTimelineState::InvalidEvent||
       all.State()!=DaytonaTimelineState::ClockRewind||armed.State()!=DaytonaTimelineState::ClockRewind)return 35;
    std::fclose(f);
    DaytonaDriveTimeline disabled(nullptr),open_failed(nullptr,0,true),bad_start(nullptr,-1,true);
    if(disabled.State()!=DaytonaTimelineState::Disabled||open_failed.State()!=DaytonaTimelineState::OpenFailed||
       bad_start.State()!=DaytonaTimelineState::InvalidStart||open_failed.Record('C',0,1,0,0,0))return 36;
    f=std::tmpfile();if(!f)return 37;
    DaytonaDriveTimeline pending(f,1);
    if(!pending.Record('C',0,1,0,0,0)||pending.State()!=DaytonaTimelineState::Waiting||
       pending.Count()!=0||!pending.Record('C',0,1,0,1,0)||pending.State()!=DaytonaTimelineState::Recording)return 38;
    for(std::uint64_t i=1;i<DaytonaDriveBusTrace::Limit;++i)
        if(!pending.Record('R',0x20,0,0,1,static_cast<std::int64_t>(i)))return 39;
    if(pending.State()!=DaytonaTimelineState::LimitReached||pending.Count()!=DaytonaDriveBusTrace::Limit||
       pending.Record('L',4,0,0,2,0))return 40;
    std::fclose(f);f=std::tmpfile();if(!f)return 41;
    DaytonaDriveTimeline camera(f,10);
    if(!camera.Record('V',2,0,0,9,0)||camera.Count()!=0||
       !camera.Record('V',4,0,0,10,0)||!camera.Record('L',3,0,0,1,0)||
       !camera.Record('V',8,0,0,1,1)||camera.Record('V',4,0,0,1,2)||
       camera.State()!=DaytonaTimelineState::InvalidEvent)return 42;
    std::rewind(f);
    for(const char* row:{"M2DRIVETIMELINE4\tdaytona\n","1\t10\t0\tV\t4\t0\t0\n",
        "2\t1\t0\tL\t3\t0\t0\n","3\t1\t1\tV\t8\t0\t0\n"})
        if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 43;
    if(std::fgets(line,sizeof(line),f))return 44;
    std::fclose(f);f=std::tmpfile();if(!f)return 45;
    DaytonaDriveTimeline early_exit(f,90);
    if(!early_exit.Record('A',0,128,2,10,0)||!early_exit.Record('L',4,0,0,20,0)||
       early_exit.State()!=DaytonaTimelineState::ExitBeforeStart||early_exit.Active()||early_exit.Count()!=0||
       early_exit.Record('A',0,128,2,90,0)||early_exit.Record('L',4,0,0,90,1))return 46;
    std::rewind(f);if(std::fgets(line,sizeof(line),f))return 47;
    if(std::strcmp(DaytonaTimelineStateName(early_exit.State()),"EXIT_BEFORE_START"))return 48;
    std::fclose(f);f=std::tmpfile();if(!f)return 49;
    DaytonaDriveTimeline heartbeat(f);
    // Exactly 200 ms across the second boundary, independent of gear;
    // source switch and return re-emit unchanged values of other axes.
    if(!heartbeat.Record('A',0,128,0,1,900000000000000000LL)||
       !heartbeat.Record('A',1,32,0,1,900000000000000000LL)||
       !heartbeat.Record('A',3,2,0,1,900000000000000000LL)||
       !heartbeat.Record('A',0,128,0,2,99999999999999999LL)||
       !heartbeat.Record('A',0,128,0,2,100000000000000000LL)||
       !heartbeat.Record('A',3,2,0,2,100000000000000000LL)||
       !heartbeat.Record('A',1,32,1,2,100000000000000001LL)||
       !heartbeat.Record('A',0,128,0,2,100000000000000002LL)||
       !heartbeat.Record('A',1,32,0,2,100000000000000003LL)||
       !heartbeat.Record('A',3,2,0,2,100000000000000004LL)||
       !heartbeat.Record('L',3,0,0,0,0)||
       !heartbeat.Record('A',0,128,0,0,0)||
       !heartbeat.Record('A',3,2,0,0,0)||
       !heartbeat.Record('L',4,0,0,0,1))return 50;
    std::rewind(f);
    for(const char* row:{"M2DRIVETIMELINE4\tdaytona\n",
        "1\t1\t900000000000000000\tA\t0\t128\t0\n",
        "2\t1\t900000000000000000\tA\t1\t32\t0\n",
        "3\t1\t900000000000000000\tA\t3\t2\t0\n",
        "4\t2\t100000000000000000\tA\t0\t128\t0\n",
        "5\t2\t100000000000000000\tA\t3\t2\t0\n",
        "6\t2\t100000000000000001\tA\t1\t32\t1\n",
        "7\t2\t100000000000000002\tA\t0\t128\t0\n",
        "8\t2\t100000000000000003\tA\t1\t32\t0\n",
        "9\t2\t100000000000000004\tA\t3\t2\t0\n",
        "10\t0\t0\tL\t3\t0\t0\n",
        "11\t0\t0\tA\t0\t128\t0\n",
        "12\t0\t0\tA\t3\t2\t0\n",
        "13\t0\t1\tL\t4\t0\t0\n"})
        if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 51;
    if(std::fgets(line,sizeof(line),f)||heartbeat.Count()!=13||
       heartbeat.State()!=DaytonaTimelineState::ExitRecorded)return 52;
    std::fclose(f);f=std::tmpfile();if(!f)return 53;
    DaytonaDriveTimeline loss(f);
    if(!loss.Record('A',0,128,2,0,0)||!loss.Record('A',1,32,2,0,0)||
       !loss.Record('A',2,64,2,0,0)||!loss.Record('A',3,2,0,0,0)||
       !loss.Record('A',3,0,3,0,1)||!loss.Record('A',3,0,3,0,2)||
       !loss.Record('A',0,128,2,0,3)||!loss.Record('A',1,32,2,0,3)||
       !loss.Record('A',2,64,2,0,3)||!loss.Record('A',3,0,3,0,4)||
       !loss.Record('A',0,128,2,0,5)||!loss.Record('A',1,32,2,0,5)||
       !loss.Record('A',2,64,2,0,5)||!loss.Record('A',3,2,0,0,5)||
       !loss.Record('L',4,0,0,0,6))return 54;
    std::rewind(f);
    for(const char* row:{"M2DRIVETIMELINE4\tdaytona\n",
        "1\t0\t0\tA\t0\t128\t2\n","2\t0\t0\tA\t1\t32\t2\n",
        "3\t0\t0\tA\t2\t64\t2\n","4\t0\t0\tA\t3\t2\t0\n",
        "5\t0\t1\tA\t3\t0\t3\n",
        "6\t0\t3\tA\t0\t128\t2\n","7\t0\t3\tA\t1\t32\t2\n","8\t0\t3\tA\t2\t64\t2\n",
        "9\t0\t4\tA\t3\t0\t3\n",
        "10\t0\t5\tA\t0\t128\t2\n","11\t0\t5\tA\t1\t32\t2\n","12\t0\t5\tA\t2\t64\t2\n",
        "13\t0\t5\tA\t3\t2\t0\n","14\t0\t6\tL\t4\t0\t0\n"})
        if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 55;
    if(std::fgets(line,sizeof(line),f)||loss.Count()!=14)return 56;
    std::fclose(f);f=std::tmpfile();if(!f)return 57;
    DaytonaDriveTimeline generations(f,0,false,true);
    if(!generations.RecordSelectedCabinet(0,128,2,0,0,1,true)||
       !generations.RecordSelectedCabinet(1,32,2,0,0,1,true)||
       !generations.RecordSelectedCabinet(2,64,2,0,0,1,true)||
       !generations.RecordSelectedCabinet(3,2,0,0,0,1,true)||
       !generations.RecordSelectedCabinet(0,128,2,0,1,2,true)||
       !generations.Record('C',0,42,0,0,1)||
       !generations.RecordSelectedCabinet(1,32,2,0,2,2,true)||
       !generations.RecordSelectedCabinet(2,64,2,0,2,2,true)||
       !generations.RecordSelectedCabinet(3,2,0,0,2,2,true)||
       !generations.Record('L',4,0,0,0,3))return 58;
    std::rewind(f);
    for(const char* row:{"M2DRIVETIMELINE5\tdaytona\n","1\t0\t0\tG\t1\t0\t2\n",
        "2\t0\t0\tA\t0\t128\t2\n","3\t0\t0\tA\t1\t32\t2\n",
        "4\t0\t0\tA\t2\t64\t2\n","5\t0\t0\tA\t3\t2\t0\n",
        "6\t0\t1\tG\t2\t0\t2\n","7\t0\t1\tA\t0\t128\t2\n",
        "8\t0\t1\tC\t0\t42\t0\n","9\t0\t2\tA\t1\t32\t2\n",
        "10\t0\t2\tA\t2\t64\t2\n","11\t0\t2\tA\t3\t2\t0\n","12\t0\t3\tL\t4\t0\t0\n"})
        if(!std::fgets(line,sizeof(line),f)||std::strcmp(line,row))return 59;
    if(std::fgets(line,sizeof(line),f)||generations.Count()!=12)return 60;
    std::fclose(f);return 0;
}
