// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdio>
#include <cstdlib>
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
inline std::FILE* DaytonaOpenNewPath(const DaytonaPathChar* path) noexcept {
    return path&&*path?_wfopen(path,L"wx"):nullptr;
}
#else
using DaytonaPathChar=char;
inline const DaytonaPathChar* DaytonaPathEnv(const char* name) noexcept {
    return name?std::getenv(name):nullptr;
}
inline std::FILE* DaytonaOpenNewPath(const DaytonaPathChar* path) noexcept {
    return path&&*path?std::fopen(path,"wx"):nullptr;
}
#endif
inline std::FILE* DaytonaOpenTrace(const char* name) noexcept {
    return DaytonaOpenNewPath(DaytonaPathEnv(name));
}
}
