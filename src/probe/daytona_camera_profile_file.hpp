#pragma once
#include "daytona_calibrated_camera.hpp"
#include <Windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
namespace m2vr::daytona {
// Version binding only, not proof of scene identity or of in-memory code.
inline bool RunningExeDigest(std::string& out) {
    std::array<wchar_t,32768> path{};
    const DWORD n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if(!n||n>=path.size())return false;
    std::ifstream file(std::filesystem::path(path.data()),std::ios::binary);
    if(!file)return false;
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    std::vector<unsigned char> object;
    struct Cleanup {
        BCRYPT_ALG_HANDLE& alg; BCRYPT_HASH_HANDLE& hash;
        ~Cleanup(){if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);}
    } cleanup{alg,hash};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    DWORD length=0,got=0;
    if(BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&length),
       sizeof length,&got,0)<0||got!=sizeof length||!length||length>1048576u)return false;
    object.resize(length);
    if(BCryptCreateHash(alg,&hash,object.data(),length,nullptr,0,0)<0)return false;
    std::array<unsigned char,65536> block{};
    while(file){
        file.read(reinterpret_cast<char*>(block.data()),block.size());
        const auto count=file.gcount();
        if(count&&BCryptHashData(hash,block.data(),static_cast<ULONG>(count),0)<0)return false;
    }
    if(!file.eof()||file.bad())return false;
    std::array<unsigned char,32> digest{};
    if(BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)<0)return false;
    constexpr char hex[]="0123456789abcdef";
    out.clear();for(unsigned char b:digest){out+=hex[b>>4];out+=hex[b&15];}
    return true;
}
inline bool LoadLocalCameraProfile(bool& requested,CameraProfile& out) noexcept {
    requested=false;
    try{
        std::array<wchar_t,32768> path{};
        SetLastError(ERROR_SUCCESS);
        const DWORD n=GetEnvironmentVariableW(L"MODEL2VR_CAMERA_PROFILE",path.data(),
            static_cast<DWORD>(path.size()));
        if(!n){requested=GetLastError()!=ERROR_ENVVAR_NOT_FOUND;return false;}
        requested=true;
        if(n>=path.size())return false;
        std::ifstream file(std::filesystem::path(path.data()),std::ios::binary);
        if(!file)return false;
        // V6 can carry two shader identities and optical data per rule.
        std::vector<char> bytes(65537u);
        file.read(bytes.data(),bytes.size());
        if(file.bad()||!file.eof()||file.gcount()<=0||
           file.gcount()>=static_cast<std::streamsize>(bytes.size()))return false;
        std::istringstream in(std::string(bytes.data(),static_cast<std::size_t>(file.gcount())));
        CameraProfile p{};std::string actual;
        if(!ReadCameraProfile(in,p)||!RunningExeDigest(actual)||actual!=p.exe_sha256)return false;
        out=std::move(p);return true;
    }catch(...){return false;}
}
}
