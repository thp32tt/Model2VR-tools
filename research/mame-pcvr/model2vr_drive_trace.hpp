// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace model2vr_mame {
enum class DriveSource : unsigned { MainCommand = 1, BoardPortD = 2 };
inline constexpr std::uint64_t kDriveTraceLimit = 8192;

// Diagnostic only. Neither byte stream has been established as motor torque.
class DriveTrace {
    std::FILE* file_;
    std::uint64_t count_=0;
    std::int64_t seconds_=0, attoseconds_=0;
    char game_[64]{};
    bool stopped_=false;
public:
    explicit DriveTrace(std::FILE* file) noexcept : file_(file) {}
    DriveTrace(const DriveTrace&)=delete;
    DriveTrace& operator=(const DriveTrace&)=delete;
    bool record(const char* game, DriveSource source, unsigned byte,
                std::int64_t seconds, std::int64_t attoseconds) noexcept {
        if (!file_ || stopped_ || count_>=kDriveTraceLimit) return false;
        if (!game || !*game || std::strlen(game)>=sizeof(game_) ||
            std::strspn(game,"abcdefghijklmnopqrstuvwxyz0123456789_")!=std::strlen(game) ||
            (source!=DriveSource::MainCommand && source!=DriveSource::BoardPortD) ||
            byte>255 || seconds<0 || attoseconds<0 || attoseconds>=1000000000000000000LL ||
            (count_ && (std::strcmp(game_,game)!=0 || seconds<seconds_ ||
              (seconds==seconds_ && attoseconds<attoseconds_)))) {
            stopped_=true; return false;
        }
        if (!count_) {
            std::strcpy(game_,game);
            if (std::fprintf(file_,"M2DRIVE1\t%s\n",game_)<0) { stopped_=true; return false; }
        }
        if (std::fprintf(file_,"%llu\t%lld\t%lld\t%u\t%u\n",
                static_cast<unsigned long long>(count_+1),
                static_cast<long long>(seconds),static_cast<long long>(attoseconds),
                static_cast<unsigned>(source),byte)<0 || std::fflush(file_)!=0) {
            stopped_=true; return false;
        }
        ++count_; seconds_=seconds; attoseconds_=attoseconds;
        return true;
    }
};

inline void RecordDriveEvent(const char* game, DriveSource source, unsigned byte,
                             std::int64_t seconds, std::int64_t attoseconds) {
    struct Sink {
        std::FILE* file=nullptr;
        DriveTrace trace;
        std::mutex mutex;
        static std::FILE* open() noexcept {
            const char* path=std::getenv("MODEL2VR_MAME_DRIVE_TRACE");
            // Exclusive create: never replace existing evidence.
            return path && *path ? std::fopen(path,"wx") : nullptr;
        }
        Sink() : file(open()),trace(file) {}
        ~Sink() { if (file) std::fclose(file); }
    };
    static Sink sink;
    if (!sink.file) return;
    std::lock_guard<std::mutex> guard(sink.mutex);
    sink.trace.record(game,source,byte,seconds,attoseconds);
}
}
