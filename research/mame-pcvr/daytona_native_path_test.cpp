// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_native_path.hpp"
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
    return 0;
}
