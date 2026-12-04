// SPDX-License-Identifier: GPL-2.0-or-later
#include "model2vr_drive_trace.hpp"
#include <string>
using namespace model2vr_mame;
#define CHECK(x) do { if (!(x)) return __LINE__; } while (false)
int main() {
    std::FILE* f=std::tmpfile();
    CHECK(f);
    {
        DriveTrace t(f);
        CHECK(t.record("daytona",DriveSource::MainCommand,0xff,0,0));
        CHECK(t.record("daytona",DriveSource::BoardPortD,0x80,0,0));
        CHECK(t.record("daytona",DriveSource::MainCommand,0,1,42));
        CHECK(!t.record("daytona",DriveSource::MainCommand,1,1,41));
        CHECK(!t.record("daytona",DriveSource::MainCommand,1,2,0));
        std::rewind(f);
        char buf[256]{};
        auto n=std::fread(buf,1,sizeof(buf),f);
        CHECK(std::string(buf,n)=="M2DRIVE1\tdaytona\n1\t0\t0\t1\t255\n2\t0\t0\t2\t128\n3\t1\t42\t1\t0\n");
    }
    std::fclose(f);
    f=std::tmpfile(); CHECK(f);
    {
        DriveTrace t(f);
        for (std::uint64_t i=0;i<kDriveTraceLimit;++i)
            CHECK(t.record("daytona",DriveSource::MainCommand,static_cast<unsigned>(i%256),0,static_cast<std::int64_t>(i)));
        CHECK(!t.record("daytona",DriveSource::MainCommand,0,1,0));
    }
    std::fclose(f);
    f=std::tmpfile(); CHECK(f);
    { DriveTrace t(f); CHECK(!t.record("daytona",DriveSource::MainCommand,256,0,0)); CHECK(!t.record("daytona",DriveSource::MainCommand,0,0,0)); }
    std::fclose(f);
    f=std::tmpfile(); CHECK(f);
    { DriveTrace t(f); CHECK(t.record("daytona",DriveSource::MainCommand,0,0,0)); CHECK(!t.record("srallyc",DriveSource::MainCommand,0,0,0)); }
    std::fclose(f);
    return 0;
}
