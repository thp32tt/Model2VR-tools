// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_recenter_schedule.hpp"
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
int main(){
    DaytonaRecenterSchedule s;
    CHECK(!s.Schedule(0)&&!s.Schedule(-1)&&!s.Due(0)&&!s.Due(-1));
    s.Commit(0);s.Commit(-1);CHECK(s.Pending());
    CHECK(s.Due(1));s.Commit(1);CHECK(!s.Due(1));
    CHECK(s.Schedule(30)&&s.Schedule(10)&&s.Schedule(20)&&s.Schedule(20));
    CHECK(!s.Schedule(0)&&!s.Schedule(-1));s.Commit(0);
    CHECK(!s.Due(9)&&s.Due(10));
    // Tracking loss: do not commit; retry on subsequent display time.
    CHECK(s.Due(11));s.Commit(11);CHECK(!s.Due(19));
    s.Request();CHECK(s.Due(19));s.Commit(19);CHECK(s.Due(20));
    s.Commit(25);CHECK(!s.Due(29)&&s.Due(30));
    s.Commit(30);CHECK(!s.Due(100));
    for(int i=0;i<16;++i)CHECK(s.Schedule(100+i));
    CHECK(s.Schedule(100)&&!s.Schedule(116));
    CHECK(s.Due(108));s.Commit(108);CHECK(!s.Due(108)&&s.Due(109));
    CHECK(s.Schedule(116));s.Commit(116);CHECK(!s.Due(117));
    return 0;
}
