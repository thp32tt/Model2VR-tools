#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the generated delivery hooks with the *actual* pinned MAME skip/non-live predicate.
No ROM, desktop renderer or OpenXR runtime is involved in this focused integration gate.
Arguments: patched MAME tree (as produced by apply_daytona_bridge.py), original screen.cpp.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

from apply_scene_tap import git_blob


def body(text, signature):
    start = text.index(signature)
    begin = text.index("{", start)
    return text[begin + 1:text.index("\n}", begin)]


def main():
    root, core = map(Path, sys.argv[1:])
    core = core.read_bytes().replace(b"\r\n", b"\n")
    if git_blob(core) != "e82e65facc1b2b2c90e7d08d0638d8c6d16d59a6":
        raise ValueError("Expected exact MAME 0.289 screen.cpp")
    sega = root / "src/mame/sega"
    video = (sega / "model2_v.cpp").read_text()
    driver = (sega / "model2.cpp").read_text()
    header = (root / "src/emu/screen.h").read_text()
    # Assert the native cadence we are testing; the patched driver must still use it.
    vblank = body(driver, "void model2_state::screen_vblank(int state)")
    assert 'm_framenum & 1' in vblank and vblank.count("geo_parse();") == 1
    assert "m_screen->set_video_attributes(VIDEO_UPDATE_AFTER_VBLANK);" in driver
    core = core.decode()
    begin = body(core, "TIMER_CALLBACK_MEMBER(screen_device::vblank_begin)")
    end = body(core, "TIMER_CALLBACK_MEMBER(screen_device::vblank_end)")
    assert "m_screen_vblank(1);" in begin and end.index("m_screen_vblank(0);") < end.index("frame_update();")
    gate = body(core, "bool screen_device::update_partial(int scanline)").split("// skip if we already rendered this line")[0]
    # The two core entry points share the same predicate; no pasted approximation.
    gate = gate[gate.index("if (!(m_video_attributes"):].strip()
    assert gate in body(core, "bool screen_device::update_partial(int vpos, int hpos)")
    flags = "\n".join(line for line in header.splitlines() if line.startswith("constexpr u32 VIDEO_"))
    screen_access = "\n".join(line for line in header.splitlines() if ("video_attributes()" in line or "set_video_attributes(u32" in line))
    render = body(video, "u32 model2_state::screen_update(")
    parse = body(video, "void model2_state::geo_parse()")
    after_parse = parse[parse.index("m_raster->model2vr_geometry_ticket.Seal(end_code);"):parse.index("if (model2vr_mame::DaytonaCameraObservations().Active()")]
    # Compile the generated hooks themselves. On an unmodified baseline these
    # hooks are absent; the executable fails at the first skipped frame.
    request = "void model2_state::daytona_require_screen_update(bool request)"
    method = body(video, request) if request in video else ""
    consume = "daytona_require_screen_update(false);"
    callback_start = render.rfind("#ifdef _WIN32", 0, render.index("const auto daytona_capture_epoch"))
    if consume in render:
        callback_start = render.index(consume)
        assert callback_start < render.index("TakeAdmission(daytona_screen_epoch)")
        for name in ("daytona_preclip_invalidate()", "daytona_scene_pause(bool paused)", "daytona_scene_exit()", "render_frame_start()"):
            assert consume in body(video, "void model2_state::" + name)
    background = "model2vr_trace.Plane(bitmap, false);"
    callback = render[callback_start:render.index(background)+len(background)]
    foreground = render[render.index("model2vr_trace.Plane(m_sys24_bitmap, true);"):render.index('if (std::string_view', render.index("const bool daytona_scene_published"))]
    code = r"""
#include "model2vr_scene_tap.hpp"
#include <cassert>
#include <cstdint>
using u32=std::uint32_t;
FLAGS
struct Rect {
    int bottom_=1;
    int left()const{return 0;} int right()const{return 1;} int top()const{return 0;} int bottom()const{return bottom_;}
};
struct Bitmap {
    int width()const{return 2;} int height()const{return 2;}
    std::uint32_t pix(int y,int x)const{return 0xff002211u+y*2+x;}
};
struct Polygon {
    unsigned num_vertices=3, luma=128;
    int texlod=1;
    unsigned texheader[4]{}; int viewport[4]={0,0,1,1},center[2]={0,0};
    model2vr_mame::GeometrySource model2vr_source{};
    struct {float x,y; std::array<float,4> p;} v[8]{};
};
struct screen_device {
    u32 m_video_attributes=VIDEO_UPDATE_AFTER_VBLANK;
    bool skip=false, live=true;
    std::uint64_t frame=0;
    auto frame_number()const{return frame;}
    Rect visible_area()const{return {};}
    screen_device& machine(){return *this;} screen_device& video(){return *this;} screen_device& render(){return *this;}
    bool skip_this_frame(){return skip;} bool is_live(screen_device&){return live;}
    SCREEN_ACCESS
    bool invokes_update(){
#define LOG_PARTIAL_UPDATES(x)
        CORE_GATE
        return true;
    }
};
struct TestBridge {
    bool running=true;
    std::uint64_t BeginCapture(){return running?model2vr_mame::DaytonaScenes().ProducerEpoch():0;}
    bool CheckStaging(std::uint64_t e){return e&&e==BeginCapture();}
};
namespace model2vr_mame { TestBridge& DaytonaBridge(){static TestBridge b;return b;} }
struct Raster {
    model2vr_mame::DaytonaGeometryTicket model2vr_geometry_ticket;
    model2vr_mame::DaytonaPreclipStage model2vr_preclip;
    unsigned poly_list_index=1;
};
struct Fixture {
    Raster r; Raster* m_raster=&r; screen_device screen; screen_device* m_screen=&screen;
    bool m_daytona_added_always_update=false, m_render_test_mode=false;
    void daytona_require_screen_update([[maybe_unused]] bool request){METHOD}
    int m_crtc_xoffset=0,m_crtc_yoffset=0;
    bool m_render_done=false;
    const char* name="daytona";
    Fixture& machine(){return *this;} Fixture& system(){return *this;}
    void seal(bool end_code){
#define _WIN32 1
        AFTER_PARSE
    }
    bool screen_update(bool partial=false){
        if(!screen.invokes_update())return false;
        ++screen.frame;
        const Rect cliprect{partial?0:1};
        Bitmap bitmap,m_sys24_bitmap;
        CALLBACK
        (void)daytona_capture_epoch;
        // Synthetic draw inputs stand in only for the ROM-dependent raster
        // data. Capture, clip/admission, completion and mailbox are production.
        using namespace model2vr_mame;
        static std::uint16_t palette[PaletteBytes/2]{}, colors[ColorBytes/2]{};
        static std::uint8_t luma[LumaBytes]{},gamma[GammaBytes]{};
        static std::uint32_t sheet[SheetBytes/4]{};
        model2vr_trace.Materials(palette,colors,luma,gamma,sheet,SheetBytes,sheet,SheetBytes);
        model2vr_trace.PolygonBeforeProjection(Polygon{},1,1);
        FOREGROUND
        return daytona_scene_published;
    }
};
int main(){
    using namespace model2vr_mame;
    auto& box=DaytonaScenes(); auto epoch=box.Subscribe(); assert(epoch);
    Fixture f; auto& t=f.r.model2vr_geometry_ticket; auto& s=f.screen;
    const u32 original=VIDEO_UPDATE_AFTER_VBLANK|VIDEO_SELF_RENDER;
    s.m_video_attributes=original;
    auto start=[&](bool complete=true){t.BeginCaptured(box.BeginPublication(epoch)); f.seal(complete);};
    for(int i=0;i<9;i++){
        s.skip=i%3!=1; s.live=i%3==0; start();
        assert(f.screen_update()); assert(s.m_video_attributes==original); assert(!f.screen_update());
    }
    s.skip=true; s.live=false;
    auto previous=box.Acquire(epoch,std::chrono::seconds(1));assert(previous&&previous->frame==9);
    start(); assert(!f.screen_update(true)); assert(s.m_video_attributes==original);
    assert(!s.invokes_update()); assert(box.Acquire(epoch)==previous);
    start(); box.InvalidateTimeline(); assert(!f.screen_update()); assert(s.m_video_attributes==original);
    start(false); assert(!s.invokes_update());
    f.r.poly_list_index=0; start(); assert(!s.invokes_update()); f.r.poly_list_index=1;
    f.m_render_test_mode=true; start(); assert(!s.invokes_update()); f.m_render_test_mode=false;
    DaytonaBridge().running=false; start(); assert(!s.invokes_update()); DaytonaBridge().running=true;
    t.BeginCaptured({});f.seal(true);assert(!s.invokes_update());
    start(); s.m_video_attributes|=VIDEO_VARIABLE_WIDTH;
    assert(f.screen_update()); assert(s.m_video_attributes==(original|VIDEO_VARIABLE_WIDTH));
    // Original ALWAYS_UPDATE ownership belongs to MAME and must survive.
    s.m_video_attributes=original|VIDEO_ALWAYS_UPDATE; start(); assert(f.screen_update());
    assert(s.m_video_attributes==(original|VIDEO_ALWAYS_UPDATE));
    box.Unsubscribe(epoch);
    // Desktop / menu-only has no scene subscription: a native visible
    // screen still redraws; a skipped screen stays skipped, indefinitely.
    s.m_video_attributes=original; s.skip=false; s.live=true;
    for(int i=0;i<6;++i){start();assert(s.invokes_update()&&!f.screen_update());assert(s.m_video_attributes==original);}
    s.skip=true; s.live=false;
    for(int i=0;i<6;++i){start();assert(!s.invokes_update());assert(s.m_video_attributes==original);}
    return 0;
}
"""
    for token, value in (("FLAGS", flags), ("SCREEN_ACCESS", screen_access), ("CORE_GATE", gate), ("METHOD", method),
                         ("AFTER_PARSE", after_parse), ("CALLBACK", callback), ("FOREGROUND", foreground)):
        code = code.replace(token, value)
    with tempfile.TemporaryDirectory() as work:
        cpp, exe = Path(work) / "delivery.cpp", Path(work) / "delivery"
        cpp.write_text(code)
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread", "-I", str(sega), str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print("PASS: generated Daytona screen request against MAME 0.289 frame-skip/non-live dispatch")


if __name__ == "__main__":
    main()
