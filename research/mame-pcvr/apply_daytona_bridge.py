#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply the exact MAME 0.289 Daytona Windows bridge, scene and drive taps."""
import argparse
from pathlib import Path
from apply_scene_tap import instrument, instrument_header, git_blob
from apply_drive_trace import instrument as instrument_drive
WINMAIN_BLOB="6d2b493a515d54a9d71287728ef3d790a23995e1"
DINPUT_BLOB="87df7b8f9979fe4652404c2c1dab6440af797365"
def replace_once(text,old,new):
    if text.count(old)!=1:
        raise ValueError("Daytona bridge anchor mismatch")
    return text.replace(old,new)
SCREEN_H_BLOB="8def429c15f0f0d2c769350b3a667c726864f3bb"
SCHEDULE_H_BLOB="b8515c0a00dfc27a959f3100899f61ffbdb4a85d"
def patch_schedule_header(original):
    # MAME time() is CPU-local while executing, or a timer expiration in a
    # timer callback. Observe the scheduler's own saved/restored slice base
    # instead. No scheduler writes, artificial offsets, sorting or clamping.
    if git_blob(original)!=SCHEDULE_H_BLOB:
        raise ValueError("Expected exact MAME 0.289 schedule.h")
    anchor="\tattotime time() const noexcept;"
    return replace_once(original.decode(),anchor,anchor+
        "\n\tattotime daytona_capture_time() const noexcept { return m_basetime; }").encode()
def patch_screen_header(original):
    if git_blob(original)!=SCREEN_H_BLOB:
        raise ValueError("Expected exact MAME 0.289 screen.h")
    anchor="\tscreen_device &set_video_attributes(u32 flags)"
    return replace_once(original.decode(),anchor,
        "\tu32 video_attributes() const noexcept { return m_video_attributes; }\n"+anchor).encode()
def patch_snapshot_host(original):
    if git_blob(original)!="f93ea6d41f6aa48c07dcfd40d60473ea5481b14c":
        raise ValueError("Expected exact MAME 0.289 video.cpp")
    s=replace_once(original.decode(),'#include "ui/uimain.h"',
        '#include "ui/uimain.h"\n#include "../mame/sega/daytona_camera_probe.hpp"')
    # The real manual snapshot request is separate from automatic timed
    # screenshots. The existing native snapshot continues without changes.
    anchor="void video_manager::save_active_screen_snapshots()\n{"
    return replace_once(s,anchor,anchor+
        '\n\tif (!machine().paused() && std::string_view(machine().system().name) == "daytona")\n'
        '\t\tmodel2vr_mame::RequestDaytonaRigStill();').encode()

def patch_winmain(original):
    if git_blob(original)!=WINMAIN_BLOB:
        raise ValueError("Expected exact MAME 0.289 winmain.cpp")
    s=original.decode("utf-8")
    s=replace_once(s,"int main(int argc, char *argv[])\n{",
        '#include "../../mame/sega/daytona_bridge_client.hpp"\n\nint main(int argc, char *argv[])\n{')
    return replace_once(s,"std::vector<std::string> args = osd_get_command_line(argc, argv);",
        'std::vector<std::string> args = osd_get_command_line(argc, argv);\n'
        '\tif (args.size()==1) { args.emplace_back("daytona"); args.emplace_back("-joystick"); args.emplace_back("-joystickprovider"); args.emplace_back("dinput"); }\n\tmodel2vr_mame::DaytonaBridgeScope daytona_vr(args.size()>1 && args[1]=="daytona");').encode()
def patch_dinput(original):
    if git_blob(original)!=DINPUT_BLOB:
        raise ValueError("Expected exact MAME 0.289 input_dinput.cpp")
    s=original.decode("utf-8")
    s=replace_once(s,'#include "input_dinput.h"',
        '#include "input_dinput.h"\n#include "../../../mame/sega/daytona_selected_wheel.hpp"\n#include "../../../mame/sega/daytona_dinput_effect.hpp"')
    # The stock joystick callback sets axis mode, then add_device configures
    # deadzone/range. Bind after both and before the first poll. Never grant
    # a physical takeover from an environment variable or an unknown command.
    marker="class joystick_input_dinput : public dinput_module"
    s=replace_once(s,marker,r"""struct daytona_window
{
    HWND operator()() const
    {
#if defined(OSD_WINDOWS)
        auto const &windows = osd_common_t::window_list();
        if (windows.empty()) return nullptr;
        auto const &window = dynamic_cast<win_window_info &>(*windows.front());
        return window.attached_mode() ? nullptr : window.platform_window();
#else
        return nullptr;
#endif
    }
};
using daytona_joystick = model2vr_mame::DaytonaSelectedJoystick<dinput_joystick_device, daytona_window>;
static bool daytona_before_retry(dinput_device const &device)
{
    auto const *joystick = dynamic_cast<daytona_joystick const *>(&device);
    return !joystick || joystick->BeforeDaytonaRetry();
}

"""+marker)
    s=replace_once(s,"create_device<dinput_joystick_device>(", "create_device<daytona_joystick>(")
    s=replace_once(s,"\t\t\tadd_device(DEVICE_CLASS_JOYSTICK, std::move(devinfo));",
        "\t\t{\n"
        "\t\t\tauto &added = add_device(DEVICE_CLASS_JOYSTICK, std::move(devinfo));\n"
        "\t\t\tif (model2vr_mame::DaytonaPathEnv(\"DAYTONAVR_WHEEL_PROBE\"))\n"
        "\t\t\t\tadded.AuditDaytonaInput(model2vr_mame::SelectedDaytonaWheel(), instance->guidInstance, instance->guidProduct);\n"
        "\t\t\tauto const reason = added.BindDaytona(model2vr_mame::SelectedDaytonaWheel(), instance->guidInstance, false);\n"
        "\t\t\tif (reason == model2vr_mame::DaytonaLeaseReason::Unqualified)\n"
        '\t\t\t\tosd_printf_verbose("DaytonaVR FFB lease: BLOCKED_UNVERIFIED_BOARD_AND_POLARITY; no cooperative-level change; output=OFF\\n");\n'
        "\t\t}")
    # Only the joystick module owns selected wheel input.
    s=replace_once(s,"class joystick_input_dinput : public dinput_module\n{\npublic:",
        "class joystick_input_dinput : public dinput_module\n{\npublic:\n"
        "\tvoid input_init(running_machine &machine) override\n\t{\n"
        "\t\tmodel2vr_mame::SelectedDaytonaWheel().SetProviderAvailable(false);\n"
        "\t\tmodel2vr_mame::DaytonaWheelProbeState().SetProviderAvailable(false);\n"
        "\t\tdinput_module::input_init(machine);\n"
        "\t\tmodel2vr_mame::SelectedDaytonaWheel().SetProviderAvailable(true);\n"
        "\t\tmodel2vr_mame::DaytonaWheelProbeState().SetProviderAvailable(true);\n\t}\n"
        "\tvoid exit() override\n\t{\n"
        "\t\tmodel2vr_mame::SelectedDaytonaWheel().SetProviderAvailable(false);\n"
        "\t\tmodel2vr_mame::DaytonaWheelProbeState().SetProviderAvailable(false);\n"
        "\t\tdinput_module::exit();\n\t}\n")
    # The upstream helper can recover DIERR_INPUTLOST/NOTACQUIRED and
    # return DI_OK in the same poll. Expose that boundary before Acquire;
    # exact selected/probe IDs filter unrelated devices.
    s=replace_once(s,"\t\tresult = m_device->Acquire();",
        "\t\tmodel2vr_mame::SelectedDaytonaWheel().Lost(id());\n"
        "\t\tmodel2vr_mame::DaytonaWheelProbeState().Lost(id());\n"
        "\t\tif (!daytona_before_retry(*this)) return result;\n"
        "\t\tresult = m_device->Acquire();")
    # Poll and immediate-state retrieval can lose foreground acquisition
    # independently. Preserve the original shared helper for native/probe-only
    # devices. For a selected wheel, make at most one Acquire per poll and
    # never convert a failed state read into an admitted sample.
    s=replace_once(s,"\tif ((result == DIERR_INPUTLOST) || (result == DIERR_NOTACQUIRED))",
        "\tconst bool daytona_poll_lost = (result == DIERR_INPUTLOST) || (result == DIERR_NOTACQUIRED);\n"
        "\tif (daytona_poll_lost)")
    s=replace_once(s,"\t\tresult = m_device->GetDeviceState(m_format->dwDataSize, pState);",
        "\t{\n\t\tresult = m_device->GetDeviceState(m_format->dwDataSize, pState);\n"
        "\t\tif (result == DIERR_INPUTLOST && !daytona_poll_lost && model2vr_mame::SelectedDaytonaWheel().Matches(id()))\n"
        "\t\t{\n"
        "\t\t\tmodel2vr_mame::SelectedDaytonaWheel().Lost(id());\n"
        "\t\t\tmodel2vr_mame::DaytonaWheelProbeState().Lost(id());\n"
        "\t\t\tif (!daytona_before_retry(*this)) return result;\n"
        "\t\t\t(void)m_device->Acquire(); // Keep the original GetDeviceState failure; a later poll must prove recovery.\n"
        "\t\t}\n\t}")
    s=replace_once(s,"void dinput_joystick_device::reset()\n{",
        "void dinput_joystick_device::reset()\n{\n"
        "\tmodel2vr_mame::SelectedDaytonaWheel().Lost(id());\n"
        "\tmodel2vr_mame::DaytonaWheelProbeState().Lost(id());")
    start=s.index("void dinput_joystick_device::poll(bool relative_reset)")
    end=s.index("void dinput_joystick_device::configure(input_device &device)",start)
    segment=s[start:end]
    # DIPROPRANGE uses signed 32-bit LONGs; a full-width or reversed axis
    # can overflow before the upstream double conversion. Widen operands,
    # keeping the same clamp/lround and all ordinary calibrated results.
    segment=replace_once(segment,"m_joystick.rangemax[axisnum] - m_joystick.rangemin[axisnum]",
        "double(m_joystick.rangemax[axisnum]) - double(m_joystick.rangemin[axisnum])")
    segment=replace_once(segment,"double const offset = *axis - m_joystick.rangemin[axisnum];",
        "double const offset = double(*axis) - double(m_joystick.rangemin[axisnum]);")
    segment=replace_once(segment,"\t// poll the device first",
        "\tconst auto daytona_poll_started = model2vr_mame::SelectedWheelState::Clock::now();\n"
        "\t// poll the device first")
    segment=replace_once(segment,"\t\t}\n\t}\n}\n\n",
        "\t\t}\n"
        "\t\tconst model2vr_mame::DaytonaSelectedPollSource selected{model2vr_mame::SelectedDaytonaWheel(),this};\n"
        "\t\tauto &probe = model2vr_mame::DaytonaWheelProbeState();\n"
        "\t\tif (selected.Matches(id()) || probe.Matches(id())) {\n"
        "\t\t\tconst auto &js=m_joystick.state;\n"
        "\t\t\tstd::array<std::int32_t,8> axes{js.lX,js.lY,js.lZ,js.lRx,js.lRy,js.lRz,js.rglSlider[0],js.rglSlider[1]};\n"
        "\t\t\tstd::uint8_t available=0;\n"
        "\t\t\tfor (unsigned a=0;a<8;++a) {\n"
        "\t\t\t\tif (m_joystick.rangemax[a]!=m_joystick.rangemin[a]) available|=std::uint8_t(1u<<a);\n"
        "\t\t\t\telse axes[a]=0; // absent axes are not normalized MAME observations\n"
        "\t\t\t}\n"
        "\t\t\tconst auto count=std::min<unsigned>(32u,std::min<unsigned>(m_caps.dwButtons, sizeof(m_joystick.state.rgbButtons)));\n"
        "\t\t\tstd::uint32_t buttons=0;\n"
        "\t\t\tfor (unsigned b=0;b<count&&b<32;++b) if (m_joystick.state.rgbButtons[b]&0x80) buttons|=std::uint32_t(1)<<b;\n"
        "\t\t\tconst auto daytona_poll_finished = model2vr_mame::SelectedWheelState::Clock::now();\n"
        "\t\t\tselected.PublishFromPoll(id(),axes,available,buttons,count,daytona_poll_started,daytona_poll_finished, model2vr_mame::SelectedWheelState::Clock::now);\n"
        "\t\t\tprobe.PublishFromPoll(id(),axes,available,buttons,count,daytona_poll_started,daytona_poll_finished, model2vr_mame::SelectedWheelState::Clock::now);\n"
        "\t\t}\n"
        "\t} else {\n"
        "\t\tif (model2vr_mame::SelectedDaytonaWheel().Matches(id())) {\n"
        "\t\t\t// MAME bindings read this same cache, including ordinary cabinet/UI buttons.\n"
        "\t\t\tm_joystick.state = {};\n"
        "\t\t\tstd::fill(std::begin(m_joystick.state.rgdwPOV), std::end(m_joystick.state.rgdwPOV), 0xffff);\n"
        "\t\t}\n"
        "\t\tconst auto daytona_poll_finished = model2vr_mame::SelectedWheelState::Clock::now();\n"
        "\t\tmodel2vr_mame::SelectedDaytonaWheel().LostFromPoll(id(),daytona_poll_started,daytona_poll_finished, model2vr_mame::SelectedWheelState::Clock::now);\n"
        "\t\tmodel2vr_mame::DaytonaWheelProbeState().LostFromPoll(id(),daytona_poll_started,daytona_poll_finished, model2vr_mame::SelectedWheelState::Clock::now);\n"
        "\t}\n"
        "}\n\n")
    s=s[:start]+segment+s[end:]
    s=replace_once(s,"\t// take a guess at which axes might be pedals depending on type and remap onto negative half of range",
        "\t// Daytona FFB capability observation, on the existing device only.\n\t// No effect creation, cooperative-level change, actuator command or torque.\n\tif (model2vr_mame::SelectedDaytonaWheel().Matches(id()) || model2vr_mame::DaytonaWheelProbeState().Matches(id()))\n\t{\n\t\tconst bool advertised = (m_caps.dwFlags & DIDC_FORCEFEEDBACK) != 0;\n\t\tconst auto daytona_identity_hex = model2vr_mame::DaytonaWheelIdHex(id());\n\t\tosd_printf_verbose(\"DaytonaVR FFB capability: id_utf8_hex=%s advertised=%u caps=0x%08X sample_us=%u resolution_us=%u driver=%u\\n\",\n\t\t\tdaytona_identity_hex.c_str(), unsigned(advertised), unsigned(m_caps.dwFlags), unsigned(m_caps.dwFFSamplePeriod),\n\t\t\tunsigned(m_caps.dwFFMinTimeResolution), unsigned(m_caps.dwFFDriverVersion));\n\t\tconst int selected_steering = model2vr_mame::SelectedDaytonaWheel().SelectedSteeringAxis(id());\n\t\tconst char *steering_actuator = \"missing\";\n\t\tfor (unsigned a=0;a<8;++a)\n\t\t{\n\t\t\tif (axisitems[a] == ITEM_ID_INVALID) continue;\n\t\t\tDIDEVICEOBJECTINSTANCE obj = {};\n\t\t\tobj.dwSize = sizeof(obj);\n\t\t\tconst DWORD offset = DWORD(offsetof(DIJOYSTATE2, lX) + a*sizeof(LONG));\n\t\t\tconst HRESULT queried = m_device->GetObjectInfo(&obj, offset, DIPH_BYOFFSET);\n\t\t\tif (int(a) == selected_steering)\n\t\t\t\tsteering_actuator = queried != DI_OK ? \"query_failed\" : ((obj.dwFlags & DIDOI_FFACTUATOR) ? \"declared\" : \"not_declared\");\n\t\t\tif (queried == DI_OK)\n\t\t\t\tosd_printf_verbose(\"DaytonaVR FFB axis: index=%u format_offset=%u actuator=%u object_type=0x%08X flags=0x%08X force_resolution_raw=%u\\n\",\n\t\t\t\t\ta, unsigned(offset), unsigned((obj.dwFlags & DIDOI_FFACTUATOR) != 0),\n\t\t\t\t\tunsigned(obj.dwType), unsigned(obj.dwFlags), unsigned(obj.dwFFForceResolution));\n\t\t\telse\n\t\t\t\tosd_printf_verbose(\"DaytonaVR FFB axis: index=%u query_failed=0x%08X\\n\", a, unsigned(queried));\n\t\t}\n\t\tif (selected_steering >= 0)\n\t\t\tosd_printf_verbose(\"DaytonaVR FFB selected steering: index=%u actuator_status=%s\\n\", unsigned(selected_steering), steering_actuator);\n\t\tif (advertised)\n\t\t{\n\t\t\tconst std::array<const GUID *,5> kinds{&GUID_ConstantForce,&GUID_Spring,&GUID_Damper,&GUID_Friction,&GUID_Sine};\n\t\t\tconst std::array<const char *,5> names{\"constant\",\"spring\",\"damper\",\"friction\",\"sine\"};\n\t\t\tfor (unsigned i=0;i<kinds.size();++i)\n\t\t\t{\n\t\t\t\tDIEFFECTINFO effect = {};\n\t\t\t\teffect.dwSize = sizeof(effect);\n\t\t\t\tconst HRESULT queried = m_device->GetEffectInfo(&effect, *kinds[i]);\n\t\t\t\tif (queried == DI_OK)\n\t\t\t\t\tosd_printf_verbose(\"DaytonaVR FFB effect: kind=%s advertised=1 type=0x%08X static=0x%08X dynamic=0x%08X\\n\",\n\t\t\t\t\t\tnames[i], unsigned(effect.dwEffType), unsigned(effect.dwStaticParams), unsigned(effect.dwDynamicParams));\n\t\t\t\telse\n\t\t\t\t\tosd_printf_verbose(\"DaytonaVR FFB effect: kind=%s query_failed=0x%08X\\n\", names[i], unsigned(queried));\n\t\t\t}\n\t\t}\n\t\tosd_printf_verbose(\"DaytonaVR FFB capability end: read-only; motor output disabled; physical FFB UNTESTED\\n\");\n\t}\n\n"
        "\t// take a guess at which axes might be pedals depending on type and remap onto negative half of range")
    s=replace_once(s,"\t// populate the POV hats",
        "\t// Final native normalization ranges, after MAME's pedal remapping.\n"
        "\tif (model2vr_mame::SelectedDaytonaWheel().Matches(id()) || model2vr_mame::DaytonaWheelProbeState().Matches(id()))\n"
        "\t\tfor (unsigned a=0;a<8;++a)\n"
        "\t\t\tif (axisitems[a] != ITEM_ID_INVALID && m_joystick.rangemin[a] != m_joystick.rangemax[a])\n"
        "\t\t\t\tosd_printf_verbose(\"DaytonaVR wheel normalization: axis=%u min=%ld max=%ld\\n\", a, long(m_joystick.rangemin[a]), long(m_joystick.rangemax[a]));\n"
        "\t// populate the POV hats")
    return replace_once(s,"void dinput_joystick_device::configure(input_device &device)\n{",
        "void dinput_joystick_device::configure(input_device &device)\n{\n"
        "\t// A same-ID reconfiguration invalidates prior normalized ranges and samples.\n"
        "\tconst bool daytona_selected = model2vr_mame::SelectedDaytonaWheel().Matches(id());\n"
        "\tconst bool daytona_probed = model2vr_mame::DaytonaWheelProbeState().Matches(id());\n"
        "\tif (daytona_selected) model2vr_mame::SelectedDaytonaWheel().ResetGear();\n"
        "\tif (daytona_probed) model2vr_mame::DaytonaWheelProbeState().ResetBoundary();\n"
        "\tif (daytona_selected || daytona_probed) {\n"
        "\t\tstd::fill(std::begin(m_joystick.rangemin), std::end(m_joystick.rangemin), 0);\n"
        "\t\tstd::fill(std::begin(m_joystick.rangemax), std::end(m_joystick.rangemax), 0);\n\t}\n"
        '\tosd_printf_verbose("DaytonaVR wheel candidate: %s\\n", id().c_str());\n'
        '\tconst auto daytona_candidate_hex = model2vr_mame::DaytonaWheelIdHex(id());\n'
        '\tif (!daytona_candidate_hex.empty()) osd_printf_verbose("DaytonaVR wheel candidate utf8_hex: %s\\n", daytona_candidate_hex.c_str());').encode()
def patch_video(original):
    s=instrument(original).decode()
    s=replace_once(s,'#include "model2vr_scene_tap.hpp"',
        '#include "model2vr_scene_tap.hpp"\n#include "daytona_camera_probe.hpp"\n#include "daytona_drive_bus.hpp"\n#ifdef _WIN32\n#include "daytona_bridge_client.hpp"\n#endif')
    # Capture original rasterizer input before the four arcade view planes.
    # Geometry parsing and the original desktop polygon list remain intact.
    s=replace_once(s,"\tif (cull == false)\n\t{",
        "\tif (cull == false)\n\t{\n"
        "\t\tif (model2vr_mame::DaytonaCameraObservations().Active())\n"
        "\t\t\tmodel2vr_mame::DaytonaCameraObservations().Capture(object, NumVerts, raster->cur_window, raster->viewport, raster->center[raster->center_sel], raster->model2vr_active_source);\n"
        "\t\tif (raster->model2vr_preclip.Active())\n"
        "\t\t\traster->model2vr_preclip.Capture(object, NumVerts, float_to_zval(zvalue, raster->z_adjust),\n"
        "\t\t\t\traster->cur_window, raster->viewport, raster->center[raster->center_sel], raster->model2vr_active_source);")
    # Bind surviving native list slots to their exact sampled preclip groups.
    # No writes to MAME polygon memory, no scene/VR subscription required.
    s=replace_once(s,"\t\t\tpoly->model2vr_source = raster->model2vr_active_source;",
        "\t\t\tpoly->model2vr_source = raster->model2vr_active_source;\n"
        "\t\t\tif (model2vr_mame::DaytonaCameraObservations().Active())\n"
        "\t\t\t\tmodel2vr_mame::DaytonaCameraObservations().RetainRasterSlot(raster->poly_list_index - 1);")
    s=replace_once(s,"\tfor (int window = raster->cur_window; window >= 0; window--)",
        "\tauto* daytona_camera = model2vr_mame::DaytonaCameraObservations().RasterActive() ? &model2vr_mame::DaytonaCameraObservations() : nullptr;\n"
        "\tfor (int window = raster->cur_window; window >= 0; window--)")
    s=replace_once(s,"\t\t\t\t\t\tmodel2_3d_project(poly);",
        "\t\t\t\t\t\tmodel2_3d_project(poly);\n"
        "\t\t\t\t\t\tif (daytona_camera)\n"
        "\t\t\t\t\t\t\tdaytona_camera->ProjectedRaster(unsigned(poly - raster->poly_list), *poly, window);")
    s=replace_once(s,"\tmodel2vr_trace.Plane(bitmap, false);",
        "\tmodel2vr_trace.Plane(bitmap, false);\n"
        '\tmodel2vr_mame::DaytonaRigKey witness{};\n'
        "\tif (daytona_admission.camera_parse)\n"
        "\t\tmodel2vr_mame::DaytonaCameraObservations().BeginRaster(daytona_admission.camera_parse, !m_render_test_mode && !m_render_done, m_crtc_xoffset, m_crtc_yoffset, m_raster->poly_list_index);")
    s=replace_once(s,"void model2_state::render_frame_start()\n{",
        # Use the ordinary MAME end-of-VBLANK redraw, not an out-of-band desktop
        # render. Its skip/non-live predicate would otherwise eat the only chance
        # to consume this parse. Own ONLY a bit this driver added itself.
        "void model2_state::daytona_require_screen_update(bool request)\n{\n"
        "\tif (request) {\n"
        "\t\tconst u32 flags = m_screen->video_attributes();\n"
        "\t\tif (!(flags & VIDEO_ALWAYS_UPDATE)) {\n"
        "\t\t\tm_screen->set_video_attributes(flags | VIDEO_ALWAYS_UPDATE);\n"
        "\t\t\tm_daytona_added_always_update = true;\n\t\t}\n"
        "\t} else if (m_daytona_added_always_update) {\n"
        "\t\tm_screen->set_video_attributes(m_screen->video_attributes() & ~VIDEO_ALWAYS_UPDATE);\n"
        "\t\tm_daytona_added_always_update = false;\n\t}\n}\n\n"
        "void model2_state::daytona_preclip_invalidate()\n{\n\tdaytona_require_screen_update(false);\n\tif (m_raster) {\n"
        "\t\tmodel2vr_mame::RetireDaytonaGeometry(m_raster->model2vr_geometry_ticket, model2vr_mame::DaytonaCameraRetireReason::ResetOrLoad, [this](){return machine().scheduler().daytona_capture_time();});\n"
        "\t\tm_raster->model2vr_preclip.Invalidate();\n\t}\n\tmodel2vr_mame::DaytonaCameraObservations().ResetSampling();\n"
        "#ifdef _WIN32\n\tif (std::string_view(machine().system().name) == \"daytona\")\n"
        "\t\tmodel2vr_mame::DaytonaBridge().InvalidateTimeline();\n#endif\n}\n\n"
        "void model2_state::daytona_scene_pause(bool paused)\n{\n\tdaytona_require_screen_update(false);\n"
        "#ifdef _WIN32\n\tmodel2vr_mame::DaytonaBridge().SetPaused(paused);\n#else\n\t(void)paused;\n#endif\n"
        "\tif (m_raster) {\n"
        "\t\tmodel2vr_mame::RetireDaytonaGeometry(m_raster->model2vr_geometry_ticket, model2vr_mame::DaytonaCameraRetireReason::PauseBoundary, [this](){return machine().scheduler().daytona_capture_time();});\n"
        "\t\tm_raster->model2vr_preclip.Invalidate();\n\t}\n"
        "\tmodel2vr_mame::DaytonaCameraObservations().SetSuspended(paused);\n}\n\n"
        "void model2_state::daytona_scene_exit()\n{\n\tdaytona_require_screen_update(false);\n"
        "#ifdef _WIN32\n\tmodel2vr_mame::DaytonaBridge().EndMachine();\n#endif\n"
        "\tif (m_raster) {\n"
        "\t\tmodel2vr_mame::RetireDaytonaGeometry(m_raster->model2vr_geometry_ticket, model2vr_mame::DaytonaCameraRetireReason::Exit, [this](){return machine().scheduler().daytona_capture_time();});\n"
        "\t\tm_raster->model2vr_preclip.Invalidate();\n\t}\n"
        "\tmodel2vr_mame::FinishDaytonaCameraObservations();\n}\n\n"
        "void model2_state::render_frame_start()\n{\n\tdaytona_require_screen_update(false);")
    s=replace_once(s,"\t/* reset the polygon list index */",
        "#ifdef _WIN32\n"
        "\tif (std::string_view(machine().system().name) == \"daytona\")\n"
        "\t\tmodel2vr_mame::DaytonaBridge().BeginCapture();\n"
        "\tconst auto daytona_parse_check = +[](std::uint64_t epoch){return model2vr_mame::DaytonaBridge().CheckStaging(epoch);};\n"
        "#else\n"
        "\tconst model2vr_mame::DaytonaPreclipStage::StagingCheck daytona_parse_check = nullptr;\n"
        "#endif\n"
        "\tconst auto daytona_parse_epoch = std::string_view(machine().system().name) == \"daytona\" ? model2vr_mame::DaytonaScenes().ProducerEpoch() : 0;\n"
        "\tmodel2vr_mame::RetireDaytonaGeometry(raster->model2vr_geometry_ticket, model2vr_mame::DaytonaCameraRetireReason::NewParse, [this](){return machine().scheduler().daytona_capture_time();});\n"
        "\tconst auto daytona_parse_publication = model2vr_mame::DaytonaScenes().BeginPublication(daytona_parse_epoch);\n"
        "\traster->model2vr_geometry_ticket.BeginCaptured(daytona_parse_publication);\n"
        "\traster->model2vr_preclip.Begin(model2vr_mame::DaytonaPreclipEnabled() ? daytona_parse_publication.epoch : 0, daytona_parse_check, daytona_parse_publication);\n"
        "\tif (std::string_view(machine().system().name) == \"daytona\") { const auto t=machine().scheduler().daytona_capture_time(); model2vr_mame::DaytonaCameraObservations().Begin(t.seconds(),t.attoseconds()); }\n"
        "\t/* reset the polygon list index */")
    s=replace_once(s,"\t\tinput = geo_process_command(m_geo.get(), opcode, input, &end_code);\n\t}\n}",
        "\t\tinput = geo_process_command(m_geo.get(), opcode, input, &end_code);\n\t}\n"
        "\tm_raster->model2vr_geometry_ticket.Seal(end_code);\n"
        "\tm_raster->model2vr_preclip.Seal(end_code);\n"
        "#ifdef _WIN32\n"
        "\tconst auto daytona_pending = m_raster->model2vr_geometry_ticket.PendingScreenEpoch();\n"
        "\tdaytona_require_screen_update(daytona_pending && !m_render_test_mode &&\n"
        "\t\t(m_raster->poly_list_index != 0 || m_raster->model2vr_preclip.HasSealed()) &&\n"
        "\t\tmodel2vr_mame::DaytonaBridge().CheckStaging(daytona_pending));\n"
        "#endif\n"
        "\tif (model2vr_mame::DaytonaCameraObservations().Active()) {\n"
        "\t\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\t\tauto &camera=model2vr_mame::DaytonaCameraObservations();\n"
        "\t\tif (camera.Seal(end_code,t.seconds(),t.attoseconds())) {\n"
        "\t\t\tm_raster->model2vr_geometry_ticket.AttachCameraParse(camera.LastSealedParse());\n"
        "\t\t\tmodel2vr_mame::RecordDaytonaCameraMarker(camera.LastSealedParse(),t.seconds(),t.attoseconds());\n\t\t}\n\t}\n}")
    s=replace_once(s,"\tm_raster = std::make_unique<raster_state>();",
        "\tm_raster = std::make_unique<raster_state>();\n"
        "\tmachine().save().register_postload(save_prepost_delegate(FUNC(model2_state::daytona_preclip_invalidate), this));")
    s=replace_once(s,"\t/* if we have nothing to render, bail */\n\tif (raster->poly_list_index == 0)\n\t\treturn;",
        "\tconst bool preclip = model2vr_trace.UsePreclip(raster->model2vr_preclip);\n"
        "\t/* if we have nothing to render, bail */\n\tif (raster->poly_list_index == 0 && !preclip)\n\t\treturn;")
    s=replace_once(s,"\tm_renderer->destmap().fill(0x00000000, cliprect);",
        "\tif (raster->poly_list_index == 0)\n\t\treturn; // preclip-only: keep the original desktop behavior\n"
        "\tm_renderer->destmap().fill(0x00000000, cliprect);")
    s=replace_once(s,"!m_render_done && m_raster->poly_list_index != 0,",
        "!m_render_done && (m_raster->poly_list_index != 0 || m_raster->model2vr_preclip.HasSealed()),")
    # Only complete visible screen updates may publish a live VR scene.
    # Partial updates still retain original desktop and optional trace behavior.
    s=replace_once(s,'std::string_view(machine().system().name) == "daytona");\n\tmodel2vr_trace.Plane(bitmap, false);',
        'std::string_view(machine().system().name) == "daytona" && daytona_geometry_ready && model2vr_mame::DaytonaFullVisibleClip(cliprect, screen.visible_area()), daytona_screen_epoch, daytona_admission.expires, daytona_staging_check, daytona_admission.publication);\n\tmodel2vr_trace.Plane(bitmap, false);')
    # Admission must precede SceneFrame construction; recheck at export.
    s=replace_once(s,"\tmodel2vr_mame::SceneFrame model2vr_trace(",
        "\tdaytona_require_screen_update(false);\n"
        "#ifdef _WIN32\n"
        "\tconst auto daytona_capture_epoch = std::string_view(machine().system().name) == \"daytona\" ? model2vr_mame::DaytonaBridge().BeginCapture() : 0;\n"
        "\tconst auto daytona_staging_check = +[](std::uint64_t epoch){return model2vr_mame::DaytonaBridge().CheckStaging(epoch);};\n"
        "#else\n"
        "\tconst model2vr_mame::SceneFrame::StagingCheck daytona_staging_check = nullptr;\n"
        "#endif\n"
        "\tconst auto daytona_screen_epoch = model2vr_mame::DaytonaScenes().ProducerEpoch();\n"
        "\tconst auto daytona_admission = m_raster->model2vr_geometry_ticket.TakeAdmission(daytona_screen_epoch);\n"
        "\tconst auto daytona_geometry = daytona_admission.outcome;\n"
        "\tconst bool daytona_geometry_ready = daytona_geometry == model2vr_mame::DaytonaGeometryOutcome::Ready;\n"
        "\tmodel2vr_mame::SceneFrame model2vr_trace(")
    # Test-mode and already-rendered branches bypass UsePreclip entirely.
    # Consume the unowned stage at the real screen-update boundary as well.
    s=replace_once(s,"\tmodel2vr_trace.Finish();",
        "\tm_raster->model2vr_preclip.Invalidate();\n\tmodel2vr_trace.Finish();")
    s=replace_once(s,"\tmodel2vr_trace.Finish();",
        '\tconst bool daytona_scene_published = model2vr_trace.Finish(model2vr_mame::SceneFrame::Clock::now(), daytona_admission.expires);\n'
        '\tif (std::string_view(machine().system().name) == "daytona") {\n'
        '\t\tmodel2vr_mame::RecordDaytonaClipCadence(screen.frame_number(), cliprect, screen.visible_area(), daytona_scene_published, daytona_geometry);\n'
        '\t\tbool daytona_forwarded = false;\n'
        '#ifdef _WIN32\n'
        '\t\tdaytona_forwarded = model2vr_mame::DaytonaBridge().Forward(screen.frame_number(), daytona_scene_published, daytona_capture_epoch);\n'
        '#endif\n'
        '\t\tif (daytona_admission.camera_parse) {\n'
        '\t\t\tconst auto t = machine().scheduler().daytona_capture_time();\n'
        '\t\t\tmodel2vr_mame::WriteDaytonaCameraScreenLink(stderr, daytona_admission, screen.frame_number(), t.seconds(), t.attoseconds(), model2vr_mame::DaytonaFullVisibleClip(cliprect, screen.visible_area()), daytona_scene_published, daytona_forwarded);\n'
        '\t\t\tconst auto& visible = screen.visible_area();\n'
        '\t\t\tconst bool witness_full = daytona_geometry == model2vr_mame::DaytonaGeometryOutcome::NoAdmission && model2vr_mame::DaytonaFullVisibleClip(cliprect, visible) && visible.min_x >= 0 && visible.min_y >= 0 && visible.max_x < bitmap.width() && visible.max_y < bitmap.height();\n'
        '\t\t\tmodel2vr_mame::DaytonaCameraObservations().FinishRaster(stderr, daytona_admission.camera_parse, screen.frame_number(), model2vr_mame::DaytonaCabinetViewLampMask(m_lamps), witness_full, &witness);\n'
        '\t\t}\n'
        '\t}')
    # The earlier scene-tap finish precedes the last foreground tile copy.
    # Copy the exact FINAL native bitmap only after that original operation.
    return replace_once(s,"\tcopybitmap_trans(bitmap, m_sys24_bitmap, 0, 0, 0, 0, cliprect, 0);\n\n\treturn 0;\n}",
        "\tcopybitmap_trans(bitmap, m_sys24_bitmap, 0, 0, 0, 0, cliprect, 0);\n"
        "\tif (witness.parse) {\n"
        "\t\tconst auto& visible = screen.visible_area();\n"
        "\t\tif (!model2vr_mame::WriteDaytonaRigStill(stderr, model2vr_mame::DaytonaPathEnv(model2vr_mame::DaytonaRigStillEnv), witness, visible.min_x, visible.min_y, visible.width(), visible.height(), [&bitmap](int y, int x) noexcept { return bitmap.pix(y, x); }))\n"
        '\t\t\tstd::fprintf(stderr, "DaytonaVR rig still: WRITE_FAILED (local file not accepted).\\n");\n'
        "\t}\n\n\treturn 0;\n}").encode()
def patch_header(original):
    s=instrument_header(original).decode()
    s=replace_once(s,'#include "model2vr_geometry_source.hpp"',
        '#include "model2vr_geometry_source.hpp"\n#include "daytona_preclip_stage.hpp"')
    s=replace_once(s,"\tmodel2vr_mame::GeometrySource model2vr_active_source{};",
        "\tmodel2vr_mame::GeometrySource model2vr_active_source{};\n"
        "\tmodel2vr_mame::DaytonaPreclipStage model2vr_preclip;\n"
        "\tmodel2vr_mame::DaytonaGeometryTicket model2vr_geometry_ticket;")
    s=replace_once(s,"\tvoid render_frame_start();",
        "\tvoid render_frame_start();\n\tvoid daytona_require_screen_update(bool request);\n"
        "\tbool m_daytona_added_always_update = false;\n\tvoid daytona_preclip_invalidate();\n"
        "\tvoid daytona_scene_pause(bool paused);\n\tvoid daytona_scene_exit();\n\tvoid daytona_wheel_pause();\n\tvoid daytona_wheel_resume();\n\tvoid daytona_wheel_exit();\n\tvoid daytona_wheel_postload();")
    s=replace_once(s,"\tu8 m_gearsel = 0;",
        "\tu8 m_gearsel = 0;\n\tu8 m_daytona_paddle_previous = 0x60;\n\tu64 m_daytona_wheel_generation = 0;")
    s=replace_once(s,"\tvoid daytona_output_w(u8 data);",
        "\tioport_value daytona_drive_steering_r();\n\tu8 daytona_steer_r();\n\tu8 daytona_accel_r();\n\tu8 daytona_brake_r();\n\tvoid daytona_output_w(u8 data);")
    return replace_once(s,"\tvoid driveio_port_w(u8 data);",
        "\tvoid driveio_port_w(u8 data);\n"
        "\ttemplate <unsigned Channel> void daytona_drive_output(u8 data);\n"
        "\ttemplate <unsigned Channel> void daytona_drive_control(int state);\n"
        "\tvoid daytona_driveio1_w(offs_t offset, u8 data);\n"
        "\tvoid daytona_driveio2_w(offs_t offset, u8 data);\n"
        "\tvoid daytona_driveadc_w(offs_t offset, u8 data);\n"
        "\tu8 daytona_driveio1_r(offs_t offset);\n"
        "\tu8 daytona_driveio2_r(offs_t offset);\n"
        "\tu8 daytona_driveadc_r(address_space &space, offs_t offset);").encode()
def patch_driver(original):
    s=instrument_drive(original).decode()
    s=replace_once(s,'#include "model2vr_drive_trace.hpp"',
        '#include "model2vr_drive_trace.hpp"\n#include "daytona_cabinet_controls.hpp"\n#include "daytona_drive_bus.hpp"\n#include "daytona_native_calibration.hpp"\n#include "daytona_selected_wheel.hpp"\n#include "daytona_wheel_telemetry.hpp"\n#include "daytona_cabinet_trace.hpp"\n#include <string_view>')
    # Join the actual main/board callbacks with Z80 bus read/write chronology.
    for source,kind in (("MainCommand","C"),("BoardPortD","P")):
        anchor=(f"\tmodel2vr_mame::RecordDriveEvent(machine().system().name, model2vr_mame::DriveSource::{source}, data, model2vr_time.seconds(), model2vr_time.attoseconds());")
        s=replace_once(s,anchor,anchor+
            "\n\tif (!machine().side_effects_disabled() && std::string_view(machine().system().name) == \"daytona\")"
            " { const auto stamp=machine().scheduler().daytona_capture_time();"
            f" model2vr_mame::RecordDaytonaTimeline('{kind}',0,data,0,stamp.seconds(),stamp.attoseconds()); }}")
    s=replace_once(s,"\tsave_item(NAME(m_ctrlmode));",
        "\tsave_item(NAME(m_ctrlmode));\n"
        "\tsave_item(NAME(m_gearsel));\n\tsave_item(NAME(m_daytona_paddle_previous));\n"
        "\tif (std::string_view(machine().system().name) == \"daytona\") {\n"
        "\t\tmachine().add_notifier(MACHINE_NOTIFY_PAUSE, machine_notify_delegate(&model2_state::daytona_wheel_pause, this));\n"
        "\t\tmachine().add_notifier(MACHINE_NOTIFY_RESUME, machine_notify_delegate(&model2_state::daytona_wheel_resume, this));\n"
        "\t\tmachine().add_notifier(MACHINE_NOTIFY_EXIT, machine_notify_delegate(&model2_state::daytona_wheel_exit, this));\n"
        "\t\tmachine().save().register_postload(save_prepost_delegate(FUNC(model2_state::daytona_wheel_postload), this));\n\t}")
    s=replace_once(s,"void model2_state::machine_reset()\n{",
        "void model2_state::daytona_wheel_pause()\n{\n"
        "\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
        "\tmodel2vr_mame::RecordDaytonaDriveLifecycle(model2vr_mame::DaytonaDriveLifecycle::Pause,t.seconds(),t.attoseconds());\n"
        "\tmodel2vr_mame::DaytonaCommittedGear().SetSuspended(true);\n"
        "\tmodel2vr_mame::SelectedDaytonaWheel().SetSuspended(true);\n"
        "\tmodel2vr_mame::DaytonaWheelProbeState().SetSuspended(true);\n"
        "\tdaytona_scene_pause(true);\n"
        "\tm_daytona_paddle_previous = 0x60;\n}\n\n"
        "void model2_state::daytona_wheel_resume()\n{\n"
        "\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
        "\tmodel2vr_mame::RecordDaytonaDriveLifecycle(model2vr_mame::DaytonaDriveLifecycle::Resume,t.seconds(),t.attoseconds());\n"
        "\tmodel2vr_mame::SelectedDaytonaWheel().SetSuspended(false);\n"
        "\tmodel2vr_mame::DaytonaCommittedGear().SetSuspended(false);\n"
        "\tmodel2vr_mame::DaytonaWheelProbeState().SetSuspended(false);\n"
        "\tdaytona_scene_pause(false);\n"
        "\tm_daytona_paddle_previous = 0x60;\n}\n\n"
        "void model2_state::daytona_wheel_exit()\n{\n"
        "\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
        "\tmodel2vr_mame::RecordDaytonaDriveLifecycle(model2vr_mame::DaytonaDriveLifecycle::Exit,t.seconds(),t.attoseconds());\n"
        "\tmodel2vr_mame::DaytonaCommittedGear().Finish();\n"
        "\tmodel2vr_mame::SelectedDaytonaWheel().ReportBoardAudit();\n"
        "\tmodel2vr_mame::SelectedDaytonaWheel().Finish();\n"
        "\tmodel2vr_mame::DaytonaWheelProbeState().SetSuspended(true);\n"
        "\tdaytona_scene_exit();\n"
        "\tm_daytona_paddle_previous = 0x60;\n"
        "\tmodel2vr_mame::FinishDaytonaWheelProbe();\n}\n\n"
        "void model2_state::daytona_wheel_postload()\n{\n"
        "\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
        "\tmodel2vr_mame::RecordDaytonaDriveLifecycle(model2vr_mame::DaytonaDriveLifecycle::Postload,t.seconds(),t.attoseconds());\n"
        "\tmodel2vr_mame::DaytonaCommittedGear().Clear();\n"
        "\tmodel2vr_mame::SelectedDaytonaWheel().ResetGear();\n"
        "\tmodel2vr_mame::DaytonaWheelProbeState().ResetBoundary();\n"
        "\tm_daytona_paddle_previous = 0x60;\n}\n\n"
        "void model2_state::machine_reset()\n{\n"
        "\tif (std::string_view(machine().system().name) == \"daytona\") {\n"
        "\t\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\t\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
        "\t\tmodel2vr_mame::RecordDaytonaDriveLifecycle(model2vr_mame::DaytonaDriveLifecycle::Reset,t.seconds(),t.attoseconds());\n"
        "\t\tmodel2vr_mame::DaytonaCommittedGear().Clear();\n"
        "\t\tm_gearsel = 0;\n\t\tm_daytona_paddle_previous = 0x60;\n"
        "\t\tmodel2vr_mame::SelectedDaytonaWheel().ResetGear();\n"
        "\t\tmodel2vr_mame::DaytonaWheelProbeState().ResetBoundary();\n"
        "\t\tdaytona_preclip_invalidate();\n\t}")
    s=replace_once(s,"\tconst u8 gearvalue[5] = { 0, 2, 1, 6, 5 };",
        "\tconst u8 gearvalue[5] = { 0, 2, 1, 6, 5 };\n"
        "\tif (std::string_view(machine().system().name) == \"daytona\") {\n"
        "\t\tconst bool commit = !machine().side_effects_disabled();\n"
        "\t\tconst auto gear_observed = model2vr_mame::SelectedWheelState::Clock::now();\n"
        "\t\tconst auto batch = model2vr_mame::SelectedDaytonaWheel().ReadGear(commit);\n"
        "\t\tconst auto &selected = batch.sample;\n"
        "\t\tstd::uint8_t previous=m_daytona_paddle_previous;\n"
        "\t\tstd::uint64_t generation=m_daytona_wheel_generation;\n"
        "\t\tconst auto gear=model2vr_mame::StepSelectedDaytonaGear(batch,res,m_gearsel,previous,generation);\n"
        "\t\tconst unsigned source=selected.mode==model2vr_mame::SelectedWheelMode::Native?0:!selected.fresh?3:selected.gear_override?2:0;\n"
        "\t\tif (commit) {\n"
        "\t\t\tmodel2vr_mame::RecordDaytonaWheelAdmission(selected);\n"
        "\t\t\tm_gearsel=gear; m_daytona_paddle_previous=previous; m_daytona_wheel_generation=generation;\n"
        "\t\t\tmodel2vr_mame::DaytonaCommittedGear().Publish(selected,gear,gear_observed);\n"
        "\t\t\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\t\t\tmodel2vr_mame::RecordDaytonaCabinet(3,gearvalue[gear],source,t.seconds(),t.attoseconds());\n"
        "\t\t\tmodel2vr_mame::RecordDaytonaTimeline('A',3,gearvalue[gear],source,t.seconds(),t.attoseconds(),selected.mode==model2vr_mame::SelectedWheelMode::Explicit,selected.generation,selected.fresh);\n"
        "\t\t}\n"
        "\t\treturn gearvalue[gear];\n\t}")
    s=replace_once(s,"static INPUT_PORTS_START( daytona )\n\tPORT_INCLUDE(model2)\n\tPORT_INCLUDE(gears)",
        "static INPUT_PORTS_START( daytona )\n\tPORT_INCLUDE(model2)\n\tPORT_INCLUDE(gears)\n"
        "\n\tPORT_MODIFY(\"GEARS\")\n"
        "\tPORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_BUTTON10) PORT_NAME(\"Shift Down (Paddle)\")\n"
        "\tPORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_BUTTON11) PORT_NAME(\"Shift Up (Paddle)\")")
    # Original Daytona Model 1 I/O board ADC callbacks. Read native MAME
    # ports, preserving binding, input ownership and default analog behavior.
    analog=""
    for channel,(name,field,port) in enumerate((("steer","steering","STEER"),("accel","gas","ACCEL"),("brake","brake","BRAKE"))):
        analog+=(f"u8 model2o_state::daytona_{name}_r()\n{{\n"
            f"\tif (std::string_view(machine().system().name) != \"daytona\") return u8(ioport(\"{port}\")->read());\n"
            "\tconst bool commit = !machine().side_effects_disabled();\n"
            "\tconst auto adc_observed = model2vr_mame::SelectedWheelState::Clock::now();\n"
            "\tconst auto selected = model2vr_mame::SelectedDaytonaWheel().ReadCabinet(commit);\n"
            "\tif (commit) model2vr_mame::RecordDaytonaWheelAdmission(selected);\n"
            "\tmodel2vr_mame::DaytonaCabinetInput input;\n"
            "\tunsigned source=0;\n"
            "\tif (selected.mode != model2vr_mame::SelectedWheelMode::Native) { input=selected.cabinet; source=selected.fresh?2:3; }\n"
            "\telse {\n"
            "\t\tconst auto s=u8(ioport(\"STEER\")->read()), g=u8(ioport(\"ACCEL\")->read()), b=u8(ioport(\"BRAKE\")->read());\n"
            "\t\tconst auto &profile=model2vr_mame::NativeDaytonaCalibration();\n"
            "\t\tinput=profile.Apply(s,g,b);\n"
            "\t\tsource=profile.mode==model2vr_mame::DaytonaNativeCalibration::Mode::Native?0:\n"
            "\t\t\tprofile.mode==model2vr_mame::DaytonaNativeCalibration::Mode::Calibrated?1:3;\n"
            "\t}\n"
            "\tconst auto t=machine().scheduler().daytona_capture_time();\n"
            "\tif (commit) {\n"
            f"\t\tif (selected.mode == model2vr_mame::SelectedWheelMode::Native) model2vr_mame::DaytonaCommittedGear().PublishNativeAdc({channel},input.{field},source,model2vr_mame::SelectedWheelState::Clock::now());\n"
            f"\t\telse if (selected.mode == model2vr_mame::SelectedWheelMode::Explicit) model2vr_mame::DaytonaCommittedGear().PublishSelectedAdc(selected,{channel},input.{field},adc_observed);\n"
            f"\t\tmodel2vr_mame::RecordDaytonaCabinet({channel},input.{field},source,t.seconds(),t.attoseconds());\n"
            f"\t\tmodel2vr_mame::RecordDaytonaTimeline('A',{channel},input.{field},source,t.seconds(),t.attoseconds(),selected.mode==model2vr_mame::SelectedWheelMode::Explicit,selected.generation,selected.fresh);\n"
            "\t}\n"
            f"\treturn input.{field};\n"
            "}\n\n")
    # MAME 0.289 leaves this board ADC unassigned (all ones). Latch
    # wheel position once per address_w, never once per serial bit. The
    # independent drive CPU poll must not publish fake game ADC events,
    # consume gear edges or renew an expired selected sample.
    analog+=(
        "ioport_value model2o_state::daytona_drive_steering_r()\n{\n"
        "\tif (std::string_view(machine().system().name) != \"daytona\") return 0xff;\n"
        "\tconst auto sample=model2vr_mame::SelectedDaytonaWheel().ReadCabinet(false);\n"
        "\tif (!machine().side_effects_disabled()) model2vr_mame::CurrentDaytonaDriveCycle().Latch(sample);\n"
        "\treturn model2vr_mame::DaytonaDriveSteering(sample,[this](){\n"
        "\t\t// Pedals are independent; do not sample their ports here.\n"
        "\t\tconst auto steer=u8(ioport(\"STEER\")->read());\n"
        "\t\treturn model2vr_mame::NativeDaytonaCalibration().Apply(steer,0x20,0x20).steering;\n"
        "\t});\n}\n\n")
    s=replace_once(s,"void model2o_state::daytona(machine_config &config)",analog+"void model2o_state::daytona(machine_config &config)")
    config="void model2o_state::daytona(machine_config &config)\n{\n\tmodel2o(config);\n\tsj25_0207_01(config);"
    s=replace_once(s,config,config+
        '\n\tsubdevice<msm6253_device>("driveadc")->set_input_cb<0>(*this, FUNC(model2o_state::daytona_drive_steering_r));')
    s=replace_once(s,
        '\tioboard.drive_write_callback().set(FUNC(model2o_state::drive_board_w));\n'
        '\tioboard.an_callback<0>().set_ioport("STEER");\n'
        '\tioboard.an_callback<1>().set_ioport("ACCEL");\n'
        '\tioboard.an_callback<2>().set_ioport("BRAKE");',
        '\tioboard.drive_write_callback().set(FUNC(model2o_state::drive_board_w));\n'
        '\tioboard.an_callback<0>().set(FUNC(model2o_state::daytona_steer_r));\n'
        '\tioboard.an_callback<1>().set(FUNC(model2o_state::daytona_accel_r));\n'
        '\tioboard.an_callback<2>().set(FUNC(model2o_state::daytona_brake_r));')
    # The original driveio1/2 register writes and ADC selection are preserved.
    # Board port D is a communication callback, not proof of torque.
    wrappers=""
    for name,base,device,tag,handler in (
        ("daytona_driveio1_w",0x20,"sega_315_5296_device","driveio1","write"),
        ("daytona_driveio2_w",0x40,"sega_315_5296_device","driveio2","write"),
        ("daytona_driveadc_w",0x80,"msm6253_device","driveadc","address_w")):
        # Only a synchronous $46 device write surrounding its nested echo.
        # Never reconstruct a pin from register writes or DDR transitions.
        start_cycle=end_cycle=""
        if base==0x80:
            # address_w always replaces the shift register. Only the
            # synchronous ADC0 callback may open the following cycle.
            start_cycle="\t\t\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
        if base==0x40:
            start_cycle=("\t\t\tif (offset==6)\n"
                         "\t\t\t\tmodel2vr_mame::CurrentDaytonaDriveCycle().Write(data,t.seconds(),t.attoseconds());\n")
            end_cycle=("\tif (offset==6 && !machine().side_effects_disabled() && std::string_view(machine().system().name)==\"daytona\")\n"
                       "\t\tmodel2vr_mame::SelectedDaytonaWheel().OfferDriveCycle(model2vr_mame::CurrentDaytonaDriveCycle());\n")
        wrappers+=(
            f"void model2_state::{name}(offs_t offset, u8 data)\n{{\n"
            "\tif (std::string_view(machine().system().name) == \"daytona\") {\n"
            "\t\tif (machine().side_effects_disabled())\n"
            "\t\t\tmodel2vr_mame::CurrentDaytonaDriveCycle().Abort();\n"
            "\t\telse {\n"
            "\t\t\tconst auto t = machine().scheduler().daytona_capture_time();\n"
            f"\t\t\tmodel2vr_mame::RecordDaytonaBusWrite(0x{base:02x} + offset, data, t.seconds(), t.attoseconds());\n"
            +start_cycle+
            "\t\t}\n\t}\n"
            f"\tsubdevice<{device}>(\"{tag}\")->{handler}(offset, data);\n"
            +end_cycle+"}\n\n")
    # Preserve exactly one original read, including MSM6253 serial shifting.
    # Debugger/non-side-effect reads must not become game chronology.
    for name,base,device,tag,args,call in (
        ("daytona_driveio1_r",0x20,"sega_315_5296_device","driveio1","offs_t offset","read(offset)"),
        ("daytona_driveio2_r",0x40,"sega_315_5296_device","driveio2","offs_t offset","read(offset)"),
        ("daytona_driveadc_r",0x80,"msm6253_device","driveadc","address_space &space, offs_t offset","d0_r(space)")):
        wrappers+=(
            f"u8 model2_state::{name}({args})\n{{\n"
            f"\tconst u8 data=subdevice<{device}>(\"{tag}\")->{call};\n"
            "\tif (!machine().side_effects_disabled() && std::string_view(machine().system().name) == \"daytona\") {\n"
            "\t\tconst auto t=machine().scheduler().daytona_capture_time();\n"
            f"\t\tmodel2vr_mame::RecordDaytonaDriveTransaction(false,0x{base:02x} + offset,data,t.seconds(),t.attoseconds());\n"
            +("\t\tif (offset==0) model2vr_mame::CurrentDaytonaDriveCycle().Serial(data);\n"
              "\t\telse model2vr_mame::CurrentDaytonaDriveCycle().Abort();\n" if base==0x80 else "")+
            "\t}\n\treturn data;\n}\n\n")
    # Use the original 315-5296 device's emitted callbacks, not guessed
    # latch/DDR math. Existing board 1 port D remains the P event.
    wrappers+=(
        "template <unsigned Channel>\nvoid model2_state::daytona_drive_output(u8 data)\n{\n"
        "\tif (!machine().side_effects_disabled() && std::string_view(machine().system().name) == \"daytona\") {\n"
        "\t\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\t\tmodel2vr_mame::RecordDaytonaTimeline('O',Channel,data,0,t.seconds(),t.attoseconds());\n"
        "\t\tif constexpr (Channel==0x46) model2vr_mame::CurrentDaytonaDriveCycle().Output(data,t.seconds(),t.attoseconds());\n"
        "\t}\n}\n\n"
        "template <unsigned Channel>\nvoid model2_state::daytona_drive_control(int state)\n{\n"
        "\tif (!machine().side_effects_disabled() && std::string_view(machine().system().name) == \"daytona\") {\n"
        "\t\tconst auto t=machine().scheduler().daytona_capture_time();\n"
        "\t\tmodel2vr_mame::RecordDaytonaTimeline('T',Channel,state,0,t.seconds(),t.attoseconds());\n"
        "\t}\n}\n\n")
    s=replace_once(s,"void model2_state::drive_io_map(address_map &map)",wrappers+"void model2_state::drive_io_map(address_map &map)")
    chip2='\tSEGA_315_5296(config, "driveio2"); // unknown clock'
    pin_config='\tsega_315_5296_device &driveio2(SEGA_315_5296(config, "driveio2")); // unknown clock\n'
    for chip,base in (("driveio1",0x20),("driveio2",0x40)):
        for port,letter in enumerate("abcdefgh"):
            if chip=="driveio1" and port==3: continue
            pin_config+=f"\t{chip}.out_p{letter}_callback().set(FUNC(model2_state::daytona_drive_output<{base+port}>));\n"
        for pin in range(3):
            pin_config+=f"\t{chip}.out_cnt{pin}_callback().set(FUNC(model2_state::daytona_drive_control<{base+pin}>));\n"
    s=replace_once(s,chip2,pin_config.rstrip("\n"))
    for tag,reader,writer,read_wrapper,write_wrapper in (
        ("driveio1","sega_315_5296_device::read","sega_315_5296_device::write","daytona_driveio1_r","daytona_driveio1_w"),
        ("driveio2","sega_315_5296_device::read","sega_315_5296_device::write","daytona_driveio2_r","daytona_driveio2_w"),
        ("driveadc","msm6253_device::d0_r","msm6253_device::address_w","daytona_driveadc_r","daytona_driveadc_w")):
        s=replace_once(s,f'.rw("{tag}", FUNC({reader}), FUNC({writer}));',
            f'.r(FUNC(model2_state::{read_wrapper})).w(FUNC(model2_state::{write_wrapper}));')
    return s.encode()
def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("mame_root",type=Path);ap.add_argument("--apply",action="store_true")
    a=ap.parse_args()
    sega=a.mame_root/"src/mame/sega"
    win=a.mame_root/"src/osd/windows/winmain.cpp"
    dinput=a.mame_root/"src/osd/modules/input/input_dinput.cpp"
    source={a.mame_root/"src/emu/schedule.h":patch_schedule_header,
            a.mame_root/"src/emu/video.cpp":patch_snapshot_host,
            a.mame_root/"src/emu/screen.h":patch_screen_header,sega/"model2_v.cpp":patch_video,sega/"model2.h":patch_header,
            sega/"model2.cpp":patch_driver,win:patch_winmain,dinput:patch_dinput}
    original={p:p.read_bytes() for p in source}
    # Windows Git may materialize CRLF. Each patch function still validates
    # the exact upstream Git blob after line-ending normalization; no fuzzy patch.
    patched={p:fn(original[p].replace(b"\r\n",b"\n")) for p,fn in source.items()}
    names=("model2vr_scene_tap.hpp","model2vr_geometry_source.hpp","model2vr_material.hpp",
           "daytona_scene_mailbox.hpp","model2vr_drive_trace.hpp","daytona_bridge_abi.h",
           "daytona_bridge_convert.hpp","daytona_bridge_client.hpp","daytona_bridge_producer.hpp","daytona_cabinet_controls.hpp","daytona_drive_bus.hpp",
           "daytona_wheel_input.hpp","daytona_native_calibration.hpp","daytona_preclip_stage.hpp",
           "daytona_selected_wheel.hpp","daytona_dinput_effect.hpp","daytona_cabinet_trace.hpp","daytona_camera_probe.hpp","daytona_rig_witness.hpp","daytona_view_profile.hpp","daytona_native_path.hpp","daytona_wheel_telemetry.hpp")
    headers={sega/n:Path(__file__).with_name(n).read_bytes() for n in names}
    if any(p.exists() for p in headers):
        raise ValueError("Refusing to overwrite existing bridge headers")
    if a.apply:
        created=[]
        try:
            for p,data in headers.items():
                with p.open("xb") as f:
                    created.append(p);f.write(data)
            for p,data in patched.items():p.write_bytes(data)
        except Exception:
            for p,data in original.items():p.write_bytes(data)
            for p in created:p.unlink()
            raise
    print("APPLIED" if a.apply else "CHECK PASS: pinned Daytona Windows bridge")
if __name__=="__main__":main()
