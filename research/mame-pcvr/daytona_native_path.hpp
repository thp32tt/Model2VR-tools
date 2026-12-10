// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdio>
#include <cstdlib>
#include <array>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace model2vr_mame {
// Environment names are fixed ASCII; Windows path values must remain UTF-16
// from the native CRT environment through file creation and profile opening.
#ifdef _WIN32
using DaytonaPathChar=wchar_t;
inline const DaytonaPathChar* DaytonaPathEnv(const char* name) noexcept {
    wchar_t wide[128]{};unsigned i=0;
    if(!name)return nullptr;
    for(;name[i];++i){
        if(i>=127||static_cast<unsigned char>(name[i])>=128)return nullptr;
        wide[i]=static_cast<wchar_t>(name[i]);
    }
    return _wgetenv(wide);
}
inline std::FILE* DaytonaOpenNewPath(const DaytonaPathChar* path,bool binary=false) noexcept {
    return path&&*path?_wfopen(path,binary?L"wbx":L"wx"):nullptr;
}
#else
using DaytonaPathChar=char;
inline const DaytonaPathChar* DaytonaPathEnv(const char* name) noexcept {
    return name?std::getenv(name):nullptr;
}
inline std::FILE* DaytonaOpenNewPath(const DaytonaPathChar* path,bool binary=false) noexcept {
    return path&&*path?std::fopen(path,binary?"wbx":"wx"):nullptr;
}
#endif
inline std::FILE* DaytonaOpenTrace(const char* name) noexcept {
    return DaytonaOpenNewPath(DaytonaPathEnv(name));
}
// Inspect and read the same native handle. A path replacement after open
// cannot redirect this read; reject non-disk/non-regular handles, short reads
// and oversized input. Symlinks to ordinary files remain supported. POSIX
// nonblocking open prevents a substituted FIFO from hanging startup.
// This is not a snapshot guarantee against concurrent in-place POSIX writes.
inline bool DaytonaReadProfileBytes(const std::filesystem::path& path,
    std::array<char,4097>& bytes,std::size_t& size) noexcept {
    size=0;
    if(path.empty())return false;
#ifdef _WIN32
    const HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
        OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    struct Guard {HANDLE h;~Guard(){CloseHandle(h);}} guard{h};
    BY_HANDLE_FILE_INFORMATION info{};
    if(GetFileType(h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(h,&info)||
       (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||info.nFileSizeHigh||
       !info.nFileSizeLow||info.nFileSizeLow>4096)return false;
    DWORD n=0;
    if(!ReadFile(h,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)||
       n!=info.nFileSizeLow)return false;
    size=static_cast<std::size_t>(n);
#else
    const int fd=::open(path.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if(fd<0)return false;
    struct Guard {int fd;~Guard(){::close(fd);}} guard{fd};
    struct stat info{};
    if(::fstat(fd,&info)!=0||!S_ISREG(info.st_mode)||info.st_size<=0||info.st_size>4096)return false;
    std::size_t n=0;
    while(n<bytes.size()){
        const auto got=::read(fd,bytes.data()+n,bytes.size()-n);
        if(got<0){if(errno==EINTR)continue;return false;}
        if(!got)break;
        n+=static_cast<std::size_t>(got);
    }
    if(n!=static_cast<std::size_t>(info.st_size))return false;
    size=n;
#endif
    return true;
}
// Shared admission for actual native input and preflight parsers.
template<class Profile> Profile DaytonaReadInputProfile(const std::filesystem::path& path,Profile invalid) noexcept {
    try{
        std::array<char,4097> bytes{};std::size_t n=0;
        if(!DaytonaReadProfileBytes(path,bytes,n))return invalid;
        std::istringstream fields(std::string(bytes.data(),n));
        fields.imbue(std::locale::classic());
        return Profile::Parse(fields);
    }catch(...){return invalid;}
}
}
