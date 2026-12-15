# SPDX-License-Identifier: GPL-2.0-or-later
"""Pinned, patched MAME driver and clock wiring, without a ROM."""
from pathlib import Path
import sys
from apply_daytona_bridge import patch_schedule_header,patch_snapshot_host

src=Path(sys.argv[1])/'src'
driver=(src/'mame/sega/model2.cpp').read_text()
video=(src/'mame/sega/model2_v.cpp').read_text()
scheduler=(src/'emu/schedule.h').read_text()
getter='attotime daytona_capture_time() const noexcept { return m_basetime; }'
assert scheduler.count(getter)==1
try:
    patch_schedule_header(scheduler.encode())
except ValueError:
    pass
else:
    raise AssertionError('unexpected scheduler source admitted')
clock='machine().scheduler().daytona_capture_time()'
assert driver.count(clock)==19 and video.count(clock)==7
# Z80 serial steering must be latched by the original MSM6253 only once.
# No cabinet A/gear commit, synthetic read or second input device.
binding='subdevice<msm6253_device>("driveadc")->set_input_cb<0>(*this, FUNC(model2o_state::daytona_drive_steering_r));'
assert driver.count(binding)==1, "unassigned drive board ADC0 reads 0xff"
config=driver.split("void model2o_state::daytona(machine_config &config)",1)[1].split("\n}",1)[0]
assert config.index('sj25_0207_01(config);')<config.index(binding)
callback=driver.split('ioport_value model2o_state::daytona_drive_steering_r()',1)[1].split("\n}",1)[0]
assert callback.count("SelectedDaytonaWheel().ReadCabinet(false)")==1
assert callback.count('ioport("STEER")->read()')==1 and 'DaytonaDriveSteering' in callback
assert not any(call in callback for call in ('RecordDaytona', 'Publish', 'ReadGear', 'daytona_steer_r()'))
assert driver.count('subdevice<msm6253_device>("driveadc")->address_w(offset, data);')==1
assert driver.count('subdevice<msm6253_device>("driveadc")->d0_r(space);')==1

assert callback.count('CurrentDaytonaDriveCycle().Latch(sample)')==1
serial=driver.split('u8 model2_state::daytona_driveadc_r(',1)[1].split("\n}",1)[0]
assert serial.index('d0_r(space)')<serial.index('!machine().side_effects_disabled()')<serial.index('if (offset==0) model2vr_mame::CurrentDaytonaDriveCycle().Serial(data)')
out=driver.split('void model2_state::daytona_driveio2_w(',1)[1].split("\n}",1)[0]
assert out.index('offset==6')<out.index('CurrentDaytonaDriveCycle().Write(')<out.index('->write(offset, data)')<out.index('OfferDriveCycle(')
assert driver.count('if constexpr (Channel==0x46) model2vr_mame::CurrentDaytonaDriveCycle().Output(')==1
assert driver.count('OfferDriveCycle(')==1
for kind in ('C','P'):
    assert f"const auto stamp={clock}; model2vr_mame::RecordDaytonaTimeline('{kind}',0,data,0,stamp.seconds(),stamp.attoseconds());" in driver
assert f'const auto t={clock}; model2vr_mame::DaytonaCameraObservations().Begin(t.seconds(),t.attoseconds());' in video
# Real clipped list membership is observed before projection. Query projected
# positions and original z after projection, before textured rendering mutates z.
def ordered(*anchors):
    indices=[]
    for anchor in anchors:
        assert video.count(anchor)==1,anchor
        indices.append(video.index(anchor))
    assert indices==sorted(indices),anchors
ordered('DaytonaCameraObservations().Capture(object', 'if (clipped_verts > 2)',
        'polygon *poly = &raster->poly_list[raster->poly_list_index++];',
        'DaytonaCameraObservations().RetainRasterSlot(raster->poly_list_index - 1);')
ordered('model2vr_trace.PolygonBeforeProjection(*poly, z, window);',
        'model2_3d_project(poly);',
        'daytona_camera->ProjectedRaster(unsigned(poly - raster->poly_list), *poly, window);',
        'm_renderer->model2_3d_render(poly, cliprect);')
ordered('TakeAdmission(daytona_screen_epoch);',
        'BeginRaster(daytona_admission.camera_parse, !m_render_test_mode && !m_render_done, m_crtc_xoffset, m_crtc_yoffset, m_raster->poly_list_index);',
        'render_polygons(bitmap, cliprect, model2vr_trace);',
        'WriteDaytonaCameraScreenLink(stderr, daytona_admission,',
        'FinishRaster(stderr, daytona_admission.camera_parse, screen.frame_number(), model2vr_mame::DaytonaCabinetViewLampMask(m_lamps), witness_full, &witness);',
        'if (!model2vr_mame::WriteDaytonaRigStill(')
assert 'witness_full = daytona_geometry == model2vr_mame::DaytonaGeometryOutcome::NoAdmission' in video
assert video.rindex('copybitmap_trans(bitmap, m_sys24_bitmap, 0, 0, 0, 0, cliprect, 0);') < video.index('WriteDaytonaRigStill(')
host=(src/'emu/video.cpp').read_text()
assert host.count('model2vr_mame::RequestDaytonaRigStill();')==1
try:
    patch_snapshot_host(host.encode())
except ValueError:
    pass
else:
    raise AssertionError('unexpected snapshot host source admitted')
f12=host.split('void video_manager::save_active_screen_snapshots()\n{',1)[1].split('\n}',1)[0]
assert f12.count('machine().system().name) == "daytona"')==1
assert f12.index('!machine().paused()')<f12.index('RequestDaytonaRigStill()')<f12.index('if (m_snap_native)')
assert 'RequestDaytonaRigStill' not in host.split('if (m_seconds_to_run != 0 && emutime.seconds() >= m_seconds_to_run)',1)[1]
print('Pinned manual F12 to the next complete desktop raster; no timed-snapshot or native ordinary F12 change.')
for code in (video,driver):
    for i,line in enumerate(code.splitlines()):
        if any(call in line for call in ('RecordDaytonaDriveLifecycle(', 'RecordDaytonaCameraMarker(',
                                       'RecordDaytonaTimeline(', 'RecordDaytonaBusWrite(',
                                       'RecordDaytonaDriveTransaction(', 'camera.Seal(')):
            block='\n'.join(code.splitlines()[max(0,i-7):i+1])
            assert clock in block,block
print('Pinned MAME 0.289: all 19 driver and 7 camera/retirement capture-clock reads confirmed.')
