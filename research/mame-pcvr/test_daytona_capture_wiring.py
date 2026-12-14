# SPDX-License-Identifier: GPL-2.0-or-later
"""Pinned, patched MAME driver and clock wiring, without a ROM."""
from pathlib import Path
import sys
from apply_daytona_bridge import patch_schedule_header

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
        'FinishRaster(stderr, daytona_admission.camera_parse, screen.frame_number());')
for code in (video,driver):
    for i,line in enumerate(code.splitlines()):
        if any(call in line for call in ('RecordDaytonaDriveLifecycle(', 'RecordDaytonaCameraMarker(',
                                       'RecordDaytonaTimeline(', 'RecordDaytonaBusWrite(',
                                       'RecordDaytonaDriveTransaction(', 'camera.Seal(')):
            block='\n'.join(code.splitlines()[max(0,i-7):i+1])
            assert clock in block,block
print('Pinned MAME 0.289: all 19 driver and 7 camera/retirement capture-clock reads confirmed.')
