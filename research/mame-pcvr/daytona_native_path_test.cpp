// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_native_path.hpp"
#include "daytona_view_profile.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
int main(){
    namespace fs=std::filesystem;
    const auto dir=fs::temp_directory_path()/("daytona-native-path-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    struct Cleanup{fs::path path;~Cleanup(){std::error_code ec;fs::remove_all(path,ec);}} cleanup{dir};
    const auto path=dir/fs::u8path(u8"\uD55C\uAE00 camera.tsv");
#ifdef _WIN32
    CHECK(_wputenv_s(L"DAYTONA_TEST_PATH",path.c_str())==0);
#else
    CHECK(setenv("DAYTONA_TEST_PATH",path.c_str(),1)==0);
#endif
    const auto* actual=DaytonaPathEnv("DAYTONA_TEST_PATH");
    CHECK(actual&&fs::path(actual)==path);
    auto* file=DaytonaOpenTrace("DAYTONA_TEST_PATH");CHECK(file);
    CHECK(std::fputs("capture\n",file)>=0&&std::fclose(file)==0);
    CHECK(!DaytonaOpenTrace("DAYTONA_TEST_PATH"));
    std::ifstream in(path);std::string line;CHECK(std::getline(in,line)&&line=="capture");
#ifdef _WIN32
    CHECK(_wputenv_s(L"DAYTONA_TEST_PATH",L"")==0);
#else
    CHECK(unsetenv("DAYTONA_TEST_PATH")==0);
#endif
    CHECK(!DaytonaOpenTrace("DAYTONA_TEST_PATH"));
    // The same handle admission serves both native wheel/input profiles
    // and the actual calibrated XR startup path.
    std::array<char,4097> bytes{};std::size_t size=99;
    CHECK(DaytonaReadProfileBytes(path,bytes,size));
    CHECK(std::string(bytes.data(),size)=="capture\n"||std::string(bytes.data(),size)=="capture\r\n");
    CHECK(!DaytonaReadProfileBytes(dir,bytes,size)&&size==0);
    CHECK(!DaytonaReadProfileBytes(dir/"missing",bytes,size)&&size==0);
    const auto profile=dir/"profile.txt";
    const std::string calibration="1 0 0 496 384 0 0 200 200 1 2 -3 1 .01 100";
    {std::ofstream out(profile,std::ios::binary);out<<calibration;}
    DaytonaBridgeCalibration parsed{};
    CHECK(ReadDaytonaBridgeCalibration(profile,parsed)&&parsed.base.window==1);
    {std::ofstream out(profile,std::ios::binary);out<<calibration<<std::string(4096-calibration.size(),' ');}
    CHECK(DaytonaReadProfileBytes(profile,bytes,size)&&size==4096&&ReadDaytonaBridgeCalibration(profile,parsed));
    {std::ofstream out(profile,std::ios::binary|std::ios::app);out<<' ';}
    CHECK(!DaytonaReadProfileBytes(profile,bytes,size)&&size==0&&!ReadDaytonaBridgeCalibration(profile,parsed));
    CHECK(parsed.base.window==1); // rejection must not mutate the caller's calibration
    {std::ofstream out(profile,std::ios::binary|std::ios::trunc);}
    CHECK(!DaytonaReadProfileBytes(profile,bytes,size)&&size==0);
#ifndef _WIN32
    const auto fifo=dir/"fifo";
    CHECK(::mkfifo(fifo.c_str(),0600)==0);
    CHECK(!DaytonaReadProfileBytes(fifo,bytes,size)&&size==0&&!ReadDaytonaBridgeCalibration(fifo,parsed));
    CHECK(!DaytonaReadProfileBytes("/dev/null",bytes,size)&&size==0);
    {std::ofstream out(profile,std::ios::binary);out<<calibration;}
    const auto link=dir/"profile-link";fs::create_symlink(profile,link);
    CHECK(ReadDaytonaBridgeCalibration(link,parsed));
#endif
    return 0;
}
