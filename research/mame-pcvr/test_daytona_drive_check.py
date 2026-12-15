# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "드라이브 timeline.tsv"
    def run(data, expected=0, args=()):
        path.write_bytes(data.encode())
        result = subprocess.run([str(exe), str(path), *args], capture_output=True)
        assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
        if expected:
            assert not result.stdout
        return result.stdout
    v1 = "M2DRIVETIMELINE1\tdaytona\n1\t1\t0\tC\t0\t42\t0\n2\t1\t0\tP\t0\t7\t0\n"
    assert b"termination\tUNKNOWN" in run(v1)
    v2 = v1.replace("TIMELINE1", "TIMELINE2") + "3\t1\t1\tO\t64\t9\t0\n4\t1\t1\tT\t66\t1\t0\n"
    assert b"O\t64\t1" in run(v2)
    v3 = v2.replace("TIMELINE2", "TIMELINE3") + "5\t0\t0\tL\t3\t0\t0\n6\t0\t0\tA\t0\t128\t2\n7\t0\t1\tL\t4\t0\t0\n"
    for data in (v3, v3.replace("\n", "\r\n")):
        output = run(data)
        assert b"segments\t2" in output and b"termination\tEXIT_RECORDED" in output
        assert b"motor protocol and FFB UNTESTED" in output
        window = run(data, args=("--window", "3", "6"))
        rows = window.replace(b"\r\n", b"\n").split(b"row\tepoch\tsec\tatto\tevent\tchannel\tvalue\tsource\n")[1].splitlines()
        assert rows[:4] == [b"3\t1\t1\t1\tO\t64\t9\t0", b"4\t1\t1\t1\tT\t66\t1\t0",
                            b"5\t2\t0\t0\tL\t3\t0\t0", b"6\t2\t0\t0\tA\t0\t128\t2"]
        assert len(rows) == 5 and rows[-1].startswith(b"Raw emulated")
    gears = ("M2DRIVETIMELINE4\tdaytona\n"
             "1\t1\t0\tA\t3\t0\t3\n2\t1\t0\tA\t3\t2\t2\n"
             "3\t1\t0\tA\t3\t1\t0\n4\t1\t0\tA\t3\t6\t2\n"
             "5\t1\t0\tA\t3\t5\t2\n6\t1\t0\tA\t3\t7\t2\n"
             "7\t1\t0\tA\t3\t5\t3\n8\t0\t0\tL\t3\t0\t0\n"
             "9\t0\t0\tA\t0\t128\t2\n10\t0\t0\tA\t3\t0\t0\n")
    assert [line for line in run(gears).splitlines() if line.startswith(b"gear_latch_read\t")] == [
        b"gear_latch_read\t1\t1\t1\t0\t0\t3\tN\tSAFE_NEUTRAL",
        b"gear_latch_read\t2\t1\t1\t0\t2\t2\t1\tSELECTED",
        b"gear_latch_read\t3\t1\t1\t0\t1\t0\t2\tNATIVE",
        b"gear_latch_read\t4\t1\t1\t0\t6\t2\t3\tSELECTED",
        b"gear_latch_read\t5\t1\t1\t0\t5\t2\t4\tSELECTED",
        b"gear_latch_read\t6\t1\t1\t0\t7\t2\tUNKNOWN\tUNRECOGNIZED",
        b"gear_latch_read\t7\t1\t1\t0\t5\t3\tUNKNOWN\tUNRECOGNIZED",
        b"gear_latch_read\t10\t2\t0\t0\t0\t0\tN\tNATIVE",
    ]
    assert not any(line.startswith(b"gear_latch_read\t") for line in run(v3).splitlines())
    assert [line for line in run(gears).splitlines() if line.startswith(b"gear_latch_pair\t")] == [
        b"gear_latch_pair\t4\t5\t1\t2\t3\t4\t0\t0",
    ]
    pairs = ("M2DRIVETIMELINE4\tdaytona\n"
             "1\t0\t999999999999999999\tA\t3\t2\t2\n"
             "2\t1\t1\tA\t0\t128\t2\n"
             "3\t1\t2\tA\t3\t2\t2\n"
             "4\t1\t3\tA\t3\t7\t2\n"
             "5\t1\t4\tA\t3\t5\t2\n"
             "6\t0\t0\tL\t3\t0\t0\n"
             "7\t0\t1\tA\t3\t0\t2\n")
    assert [line for line in run(pairs).splitlines() if line.startswith(b"gear_latch_pair\t")] == [
        b"gear_latch_pair\t1\t3\t1\t2\t1\t1\t0\t3",
    ]
    adc = ("M2DRIVETIMELINE4\tdaytona\n"
           "1\t0\t900000000000000000\tA\t0\t0\t0\n"
           "2\t1\t0\tA\t1\t255\t0\n"
           "3\t1\t1\tA\t2\t32\t0\n"
           "4\t1\t150000000000000000\tA\t2\t64\t0\n" # exact 250 ms, no set
           "5\t1\t150000000000000001\tA\t0\t128\t0\n"
           "6\t1\t150000000000000002\tA\t1\t32\t1\n" # source change
           "7\t1\t150000000000000003\tA\t0\t128\t1\n"
           "8\t1\t150000000000000004\tA\t2\t224\t1\n"
           "9\t1\t150000000000000005\tA\t2\t32\t3\n" # safe neutral breaks set
           "10\t1\t150000000000000006\tA\t2\t32\t1\n"
           "11\t1\t150000000000000007\tL\t0\t0\t0\n"
           "12\t1\t150000000000000007\tL\t1\t0\t0\n"
           "13\t1\t150000000000000008\tA\t0\t128\t1\n"
           "14\t1\t150000000000000009\tA\t1\t32\t1\n"
           "15\t1\t150000000000000010\tA\t2\t255\t1\n") # invalid calibrated
    assert [line for line in run(adc).splitlines() if line.startswith(b"cabinet_adc_set\t")] == [
        b"cabinet_adc_set\t3\t1\t0\t1\t2\t3\t0\t255\t32\t0\t100000000000000001",
        b"cabinet_adc_set\t5\t1\t0\t5\t2\t4\t128\t255\t64\t0\t150000000000000001",
        b"cabinet_adc_set\t8\t1\t1\t7\t6\t8\t128\t32\t224\t0\t2",
    ]
    assert b"cabinet_adc_set\t" not in run(v3)
    command_adc = ("M2DRIVETIMELINE4\tdaytona\n"
                   "1\t0\t900000000000000000\tA\t0\t128\t0\n"
                   "2\t1\t0\tA\t1\t32\t0\n"
                   "3\t1\t0\tA\t2\t64\t0\n"
                   "4\t1\t149999999999999999\tC\t0\t42\t0\n"
                   "5\t1\t150000000000000000\tC\t0\t42\t0\n"
                   "6\t1\t150000000000000000\tA\t0\t128\t0\n"
                   "7\t1\t150000000000000000\tC\t0\t42\t0\n"
                   "8\t1\t150000000000000001\tA\t1\t32\t3\n"
                   "9\t1\t150000000000000002\tC\t0\t42\t0\n"
                   "10\t1\t150000000000000003\tA\t0\t128\t2\n"
                   "11\t1\t150000000000000004\tA\t1\t32\t2\n"
                   "12\t1\t150000000000000005\tA\t2\t224\t2\n"
                   "13\t1\t150000000000000005\tC\t0\t42\t0\n"
                   "14\t1\t150000000000000006\tL\t0\t0\t0\n"
                   "15\t1\t150000000000000006\tL\t1\t0\t0\n"
                   "16\t1\t150000000000000006\tC\t0\t42\t0\n")
    assert [line for line in run(command_adc).splitlines() if line.startswith(b"command_cabinet_adc_set\t")] == [
        b"command_cabinet_adc_set\t4\t1\t0\t1\t2\t3\t128\t32\t64\t0\t249999999999999999",
        b"command_cabinet_adc_set\t7\t1\t0\t6\t2\t3\t128\t32\t64\t0\t150000000000000000",
        b"command_cabinet_adc_set\t13\t1\t2\t10\t11\t12\t128\t32\t224\t0\t2",
    ]
    assert b"command_cabinet_adc_set\t" not in run(v3)
    events = [
        (0,0,"A",0,128,2), (0,0,"A",1,32,2), (0,0,"A",2,64,2),
        (0,1,"A",3,2,2), (0,1,"C",0,42,0), (0,1,"V",1,0,0),
        (0,2,"A",0,128,3), (0,2,"V",2,0,0),
        (0,3,"A",0,128,2), (0,3,"A",1,32,2), (0,3,"A",2,64,2),
        (0,3,"C",0,42,0), (0,4,"A",3,2,2), (0,4,"V",3,0,0),
        (0,5,"A",3,0,3), (0,5,"C",0,42,0),
        (0,6,"A",3,7,2), (0,6,"V",4,0,0),
        (0,7,"A",3,2,0), (0,7,"C",0,42,0),
        (0,250000000000000003,"V",5,0,0),
        (0,250000000000000007,"V",6,0,0),
        (0,250000000000000008,"L",0,0,0), (0,250000000000000008,"L",1,0,0),
        (0,250000000000000008,"V",7,0,0),
        (0,0,"L",3,0,0), (0,0,"A",3,1,0), (0,0,"A",0,128,1),
        (0,0,"A",1,32,1), (0,0,"A",2,224,1), (0,0,"V",8,0,0),
    ]
    context = "M2DRIVETIMELINE4\tdaytona\n" + "".join(
        "\t".join(map(str,(i,*event)))+"\n" for i,event in enumerate(events,1))
    assert [line for line in run(context).splitlines() if line.startswith(b"marker_input_context\t")] == [
        b"marker_input_context\tC\t5\t-\t1\t2\t1\t2\t3\t0\t1\t4\t2\t1\t0\t0\tCOMPATIBLE",
        b"marker_input_context\tV\t6\t1\t1\t2\t1\t2\t3\t0\t1\t4\t2\t1\t0\t0\tCOMPATIBLE",
        b"marker_input_context\tV\t8\t2\t1\t-\t-\t-\t-\t-\t-\t4\t2\t1\t0\t1\tGEAR_ONLY",
        b"marker_input_context\tC\t12\t-\t1\t2\t9\t10\t11\t0\t0\t4\t2\t1\t0\t2\tINDEPENDENT",
        b"marker_input_context\tV\t14\t3\t1\t2\t9\t10\t11\t0\t1\t13\t2\t1\t0\t0\tCOMPATIBLE",
        b"marker_input_context\tC\t16\t-\t1\t-\t-\t-\t-\t-\t-\t15\t3\t0\t0\t0\tGEAR_ONLY",
        b"marker_input_context\tC\t20\t-\t1\t-\t-\t-\t-\t-\t-\t19\t0\t1\t0\t0\tGEAR_ONLY",
        b"marker_input_context\tV\t21\t5\t1\t-\t-\t-\t-\t-\t-\t19\t0\t1\t0\t249999999999999996\tGEAR_ONLY",
        b"marker_input_context\tV\t31\t8\t2\t1\t28\t29\t30\t0\t0\t27\t0\t2\t0\t0\tCOMPATIBLE",
    ]
    mixed = ("M2DRIVETIMELINE4\tdaytona\n"
             "1\t0\t0\tA\t0\t128\t2\n2\t0\t0\tA\t1\t32\t2\n3\t0\t0\tA\t2\t64\t2\n"
             "4\t0\t0\tA\t3\t1\t0\n5\t0\t0\tC\t0\t42\t0\n"
             "6\t0\t1\tA\t3\t0\t3\n7\t0\t1\tC\t0\t42\t0\n"
             "8\t0\t2\tA\t0\t128\t2\n9\t0\t2\tA\t1\t32\t2\n10\t0\t2\tA\t2\t64\t2\n"
             "11\t0\t2\tV\t1\t0\t0\n12\t0\t3\tA\t3\t0\t3\n13\t0\t3\tC\t0\t42\t0\n"
             "14\t0\t4\tA\t0\t128\t2\n15\t0\t4\tA\t1\t32\t2\n16\t0\t4\tA\t2\t64\t2\n"
             "17\t0\t4\tA\t3\t1\t0\n18\t0\t4\tV\t2\t0\t0\n")
    output = run(mixed)
    assert [line for line in output.splitlines() if line.startswith(b"marker_input_context\t")] == [
        b"marker_input_context\tC\t5\t-\t1\t2\t1\t2\t3\t0\t0\t4\t0\t2\t0\t0\tMIXED_BINDINGS",
        b"marker_input_context\tC\t7\t-\t1\t-\t-\t-\t-\t-\t-\t6\t3\t0\t0\t0\tGEAR_ONLY",
        b"marker_input_context\tV\t11\t1\t1\t2\t8\t9\t10\t0\t0\t6\t3\t0\t0\t1\tINDEPENDENT",
        b"marker_input_context\tC\t13\t-\t1\t-\t-\t-\t-\t-\t-\t12\t3\t0\t0\t0\tGEAR_ONLY",
        b"marker_input_context\tV\t18\t2\t1\t2\t14\t15\t16\t0\t0\t17\t0\t2\t0\t0\tMIXED_BINDINGS",
    ]
    assert [line.split(b"\t")[1] for line in output.splitlines() if line.startswith(b"command_cabinet_adc_set\t")] == [b"5"]
    generation = ("M2DRIVETIMELINE5\tdaytona\n"
                  "1\t0\t0\tG\t1\t0\t2\n2\t0\t0\tA\t0\t128\t2\n3\t0\t0\tA\t1\t32\t2\n4\t0\t0\tA\t2\t64\t2\n"
                  "5\t0\t0\tA\t3\t2\t0\n6\t0\t1\tG\t2\t0\t2\n7\t0\t1\tA\t0\t128\t2\n8\t0\t1\tC\t0\t42\t0\n"
                  "9\t0\t2\tA\t1\t32\t2\n10\t0\t2\tA\t2\t64\t2\n11\t0\t2\tA\t3\t2\t0\n12\t0\t2\tV\t1\t0\t0\n")
    result = run(generation)
    assert [line for line in result.splitlines() if line.startswith(b"marker_input_context\t")] == [
        b"marker_input_context\tV\t12\t1\t1\t2\t7\t9\t10\t0\t1\t11\t0\t1\t0\t0\tMIXED_BINDINGS"]
    assert not any(line.startswith(b"command_cabinet_adc_set\t") for line in result.splitlines())
    assert not any(line.startswith(b"gear_latch_pair\t") for line in result.splitlines())
    assert [line for line in result.splitlines() if line.startswith(b"selected_generation\t")] == [
        b"selected_generation\t1\t1\t0\t0\t1\tLIVE", b"selected_generation\t6\t1\t0\t1\t2\tLIVE"]
    loss = generation + ("13\t0\t3\tG\t3\t0\t3\n14\t0\t3\tA\t3\t0\t3\n"
                         "15\t0\t4\tG\t3\t0\t2\n16\t0\t4\tA\t3\t2\t0\n"
                         "17\t0\t5\tL\t0\t0\t0\n18\t0\t5\tL\t1\t0\t0\n"
                         "19\t0\t5\tG\t3\t0\t2\n20\t0\t5\tA\t3\t2\t0\n")
    result = run(loss)
    assert not any(line.startswith(b"gear_latch_pair\t") for line in result.splitlines())
    assert b"selected_generation\t13\t1\t0\t3\t3\tNONFRESH" in result
    run(loss.replace("15\t0\t4\tG\t3\t0\t2", "15\t0\t4\tG\t3\t0\t3"), 1)
    run(loss.replace("14\t0\t3\tA\t3\t0\t3", "14\t0\t3\tA\t3\t2\t2"), 1)
    run(generation.replace("6\t0\t1\tG\t2\t0\t2", "6\t0\t1\tG\t0\t0\t2"), 1)
    run(generation.replace("M2DRIVETIMELINE5", "M2DRIVETIMELINE4"), 1)
    v4 = v3.replace("TIMELINE3", "TIMELINE4").replace("7\t0\t1\tL\t4\t0\t0\n",
        "7\t0\t1\tV\t4\t0\t0\n8\t0\t1\tL\t3\t0\t0\n9\t0\t1\tV\t8\t0\t0\n10\t0\t2\tL\t4\t0\t0\n")
    assert b"camera_parse\trow\tepoch\tsec\tatto\n4\t7\t2\t0\t1\n8\t9\t3\t0\t1" in run(v4).replace(b"\r\n",b"\n")
    assert b"capture_camera_markers\t2\ncapture_camera_marker\t4\t0\t1\ncapture_camera_marker\t8\t0\t1\n" in run(v4).replace(b"\r\n",b"\n")
    index = run(v4).replace(b"\r\n", b"\n")
    assert b"capture_camera_state\t4\t7\t1\n" in index
    assert b"capture_camera_value\t4\tA\t0\t6\t2\t0\t0\t128\t2\n" in index
    assert b"capture_camera_state\t8\t9\t0\n" in index
    assert b"capture_camera_value\t8\t" not in index
    assert b"capture_camera_state\t" not in run(v3)
    scoped = run(v4, args=("--camera-window", "4", "50"))
    assert b"camera_window\t4\t6\t7" in scoped
    rows = scoped.replace(b"\r\n", b"\n").split(b"row\tepoch\tsec\tatto\tevent\tchannel\tvalue\tsource\n")[1].splitlines()
    assert rows[:2] == [b"6\t2\t0\t0\tA\t0\t128\t2", b"7\t2\t0\t1\tV\t4\t0\t0"]
    assert len(rows) == 3
    assert b"0\tOBSERVED\t6\t2\t0\t0\t128\t2" in scoped
    zero_radius = run(v4, args=("--camera-window", "4", "0"))
    assert b"camera_window\t4\t7\t7" in zero_radius
    assert b"0\tOBSERVED\t6\t2\t0\t0\t128\t2" in zero_radius
    assert b"1\tUNKNOWN\t-\t-\t-\t-\t-\t-" in zero_radius
    after_reset = run(v4, args=("--camera-window", "8", "0"))
    assert b"camera_window\t8\t9\t9" in after_reset
    assert b"0\tUNKNOWN\t-\t-\t-\t-\t-\t-" in after_reset
    assert b"0\tOBSERVED" not in after_reset
    # Distinct same-tick observations before/after a V callback must not
    # be confused; pause/resume clears even same-tick pre-pause values.
    cabinet = ("M2DRIVETIMELINE4\tdaytona\n"
               "1\t1\t0\tA\t0\t1\t1\n2\t1\t0\tL\t0\t0\t0\n"
               "3\t1\t0\tL\t1\t0\t0\n4\t1\t0\tA\t2\t32\t2\n"
               "5\t1\t0\tA\t2\t64\t3\n6\t1\t0\tV\t1\t0\t0\n"
               "7\t1\t0\tA\t0\t2\t1\n8\t1\t0\tA\t2\t96\t2\n")
    snapshot = run(cabinet, args=("--camera-window","1","2047"))
    assert b"0\tUNKNOWN\t-\t-\t-\t-\t-\t-" in snapshot
    assert b"2\tOBSERVED\t5\t1\t1\t0\t64\t3" in snapshot
    assert b"2\tOBSERVED\t8" not in snapshot
    assert b"0\tOBSERVED" not in snapshot
    life = ("M2DRIVETIMELINE4\tdaytona\n1\t1\t0\tC\t0\t42\t0\n"
            "2\t1\t0\tL\t0\t0\t0\n3\t1\t0\tL\t1\t0\t0\n"
            "4\t1\t0\tV\t3\t0\t0\n5\t1\t0\tO\t64\t7\t0\n"
            "6\t1\t0\tL\t0\t0\t0\n7\t1\t0\tC\t0\t2\t0\n")
    assert b"camera_window\t3\t4\t5" in run(life, args=("--camera-window", "3", "2047"))
    callbacks = ("M2DRIVETIMELINE4\tdaytona\n"
                 "1\t1\t0\tC\t0\t99\t0\n2\t1\t0\tL\t0\t0\t0\n"
                 "3\t1\t0\tL\t1\t0\t0\n4\t1\t0\tC\t0\t42\t0\n"
                 "5\t1\t0\tP\t0\t6\t0\n6\t1\t0\tO\t64\t9\t0\n"
                 "7\t1\t0\tT\t66\t1\t0\n8\t1\t0\tO\t64\t8\t0\n"
                 "9\t1\t0\tW\t64\t255\t0\n10\t1\t0\tV\t1\t0\t0\n"
                 "11\t1\t0\tC\t0\t88\t0\n12\t1\t0\tV\t2\t0\t0\n"
                 "13\t0\t0\tL\t3\t0\t0\n14\t0\t0\tV\t3\t0\t0\n")
    evidence = run(callbacks).replace(b"\r\n", b"\n")
    assert b"command_byte\tobservations\n42\t1\n88\t1\n99\t1\n" in evidence
    assert b"command_callback\t42\tO\t64\t2\t8\t9\t6\t8\n" in evidence
    assert b"command_callback\t42\tP\t0\t1\t6\t6\t5\t5\n" in evidence
    assert b"command_callback\t42\tT\t66\t1\t1\t1\t7\t7\n" in evidence
    assert b"command_callback\t42\tW" not in evidence
    assert b"command_occurrence_callback\t4\tO\t64\t6\t8\t9\t8\t2\n" in evidence
    assert b"command_occurrence_callback\t4\tP\t0\t5\t5\t6\t6\t1\n" in evidence
    assert b"command_occurrence_callback\t4\tT\t66\t7\t7\t1\t1\t1\n" in evidence
    assert b"command_occurrence_callback\t4\tW" not in evidence
    assert b"command_occurrence_callback\t11\t" not in evidence
    # Pause/resume and reset remove command association even at equal time.
    association = ("M2DRIVETIMELINE4\tdaytona\n"
                   "1\t1\t0\tO\t64\t0\t0\n2\t1\t0\tC\t0\t255\t0\n"
                   "3\t1\t0\tO\t64\t255\t0\n4\t1\t0\tL\t0\t0\t0\n"
                   "5\t1\t0\tL\t1\t0\t0\n6\t1\t0\tO\t64\t8\t0\n"
                   "7\t1\t0\tC\t0\t255\t0\n8\t1\t0\tO\t64\t1\t0\n"
                   "9\t0\t0\tL\t3\t0\t0\n10\t0\t0\tO\t64\t9\t0\n")
    assoc = run(association).replace(b"\r\n", b"\n")
    assert b"command_byte\tobservations\n255\t2\n" in assoc
    assert b"command_callback\t255\tO\t64\t2\t1\t255\t3\t8\n" in assoc
    assert b"command_callback\tUNKNOWN\tO\t64\t3\t0\t9\t1\t10\n" in assoc
    assert b"command_interval\t255\tLIFECYCLE\t2\t2\t0\t2\n" in assoc
    assert b"command_occurrence_callback\t2\tO\t64\t3\t3\t255\t255\t1\n" in assoc
    assert b"command_occurrence_callback\t7\tO\t64\t8\t8\t1\t1\t1\n" in assoc
    assert assoc.count(b"command_occurrence_callback\t")==2
    # Repeated identical command bytes define separate intervals; raw
    # register transactions do not count as emitted port/CNT callbacks.
    intervals = ("M2DRIVETIMELINE4\tdaytona\n"
                 "1\t1\t0\tC\t0\t42\t0\n2\t1\t0\tW\t64\t8\t0\n"
                 "3\t1\t0\tC\t0\t42\t0\n4\t1\t0\tO\t64\t8\t0\n"
                 "5\t1\t0\tT\t66\t1\t0\n6\t1\t0\tC\t0\t42\t0\n"
                 "7\t1\t0\tL\t0\t0\t0\n8\t1\t0\tL\t1\t0\t0\n"
                 "9\t1\t0\tO\t64\t9\t0\n10\t1\t0\tC\t0\t42\t0\n")
    coverage = run(intervals).replace(b"\r\n", b"\n")
    assert b"command_byte\tobservations\n42\t4\n" in coverage
    assert b"command_interval\t42\tNEXT_COMMAND\t2\t1\t1\t2\n" in coverage
    assert b"command_interval\t42\tLIFECYCLE\t1\t0\t1\t0\n" in coverage
    assert b"command_interval\t42\tTRACE_END\t1\t0\t1\t0\n" in coverage
    assert b"command_occurrence\t1\t1\t1\t0\t42\tNEXT_COMMAND\t3\t-\t-\t0\n" in coverage
    assert b"command_occurrence\t3\t1\t1\t0\t42\tNEXT_COMMAND\t6\t4\t5\t2\n" in coverage
    assert b"command_occurrence\t6\t1\t1\t0\t42\tLIFECYCLE\t7\t-\t-\t0\n" in coverage
    assert b"command_occurrence\t10\t1\t1\t0\t42\tTRACE_END\t-\t-\t-\t0\n" in coverage
    terminal = run(intervals + "11\t1\t0\tL\t4\t0\t0\n").replace(b"\r\n", b"\n")
    assert b"command_interval\t42\tLIFECYCLE\t2\t0\t2\t0\n" in terminal
    assert b"command_interval\t42\tTRACE_END" not in terminal
    assert b"command_occurrence\t10\t1\t1\t0\t42\tLIFECYCLE\t11\t-\t-\t0\n" in terminal
    # First observation per key per repeated occurrence, not every callback.
    # Exact attosecond borrow, same-tick ordering, lifecycle rewind and
    # censored EOF must remain separate. Raw bus W/R is not a callback.
    offsets = ("M2DRIVETIMELINE4\tdaytona\n"
               "1\t1\t999999999999999999\tC\t0\t42\t0\n"
               "2\t2\t0\tW\t64\t8\t0\n3\t2\t1\tO\t64\t8\t0\n"
               "4\t2\t9\tO\t64\t9\t0\n5\t2\t9\tC\t0\t42\t0\n"
               "6\t2\t9\tO\t64\t7\t0\n7\t3\t0\tP\t0\t2\t0\n"
               "8\t3\t0\tC\t0\t42\t0\n9\t0\t0\tL\t3\t0\t0\n"
               "10\t0\t0\tO\t64\t1\t0\n11\t0\t1\tC\t0\t42\t0\n"
               "12\t1\t0\tO\t64\t6\t0\n")
    timing = run(offsets).replace(b"\r\n", b"\n")
    assert b"command_occurrence\t8\t1\t3\t0\t42\tLIFECYCLE\t9\t-\t-\t0\n" in timing
    assert b"command_occurrence\t11\t2\t0\t1\t42\tTRACE_END\t-\t12\t12\t1\n" in timing
    assert b"command_occurrence_callback\t1\tO\t64\t3\t4\t8\t9\t2\n" in timing
    assert b"command_occurrence_callback\t5\tO\t64\t6\t6\t7\t7\t1\n" in timing
    assert b"command_occurrence_callback\t8\t" not in timing
    assert b"command_occurrence_callback\t11\tO\t64\t12\t12\t6\t6\t1\n" in timing
    assert b"command_first_offset\t42\tNEXT_COMMAND\tO\t64\t2\t0\t0\t0\t2\n" in timing
    assert b"command_first_offset\t42\tNEXT_COMMAND\tP\t0\t1\t0\t999999999999999991\t0\t999999999999999991\n" in timing
    assert b"command_first_offset\t42\tTRACE_END\tO\t64\t1\t0\t999999999999999999\t0\t999999999999999999\n" in timing
    assert b"command_first_offset\t42\tLIFECYCLE" not in timing
    assert b"command_first_offset\t42\tNEXT_COMMAND\tW" not in timing
    assert b"command_last_offset\t42\tNEXT_COMMAND\tO\t64\t2\t0\t0\t0\t10\n" in timing
    assert b"command_last_offset\t42\tTRACE_END\tO\t64\t1\t0\t999999999999999999\t0\t999999999999999999\n" in timing
    assert b"command_last_offset\t42\tLIFECYCLE" not in timing
    assert b"command_last_offset\t42\tNEXT_COMMAND\tW" not in timing
    assert b"command_transition\t42\tNEXT_COMMAND\tO\t64\t8\t9\t1\t1\n" in timing
    assert b"command_transition\t42\tNEXT_COMMAND\tO\t64\t9\t7" not in timing
    transitions = ("M2DRIVETIMELINE4\tdaytona\n"
                   "1\t0\t0\tC\t0\t42\t0\n2\t0\t0\tO\t64\t8\t0\n"
                   "3\t0\t0\tO\t65\t4\t0\n4\t0\t0\tO\t64\t8\t0\n"
                   "5\t0\t0\tO\t64\t9\t0\n6\t0\t0\tO\t64\t8\t0\n"
                   "7\t0\t0\tO\t64\t9\t0\n8\t0\t0\tC\t0\t42\t0\n"
                   "9\t0\t0\tO\t64\t8\t0\n10\t0\t0\tO\t64\t9\t0\n"
                   "11\t0\t0\tC\t0\t42\t0\n12\t0\t0\tO\t64\t8\t0\n"
                   "13\t0\t0\tO\t64\t9\t0\n14\t0\t0\tL\t3\t0\t0\n"
                   "15\t0\t0\tO\t64\t7\t0\n16\t0\t0\tC\t0\t42\t0\n"
                   "17\t0\t0\tO\t64\t8\t0\n18\t0\t0\tO\t64\t9\t0\n")
    changes = run(transitions).replace(b"\r\n", b"\n")
    assert b"command_endpoint\t42\tNEXT_COMMAND\tO\t64\tFIRST\t8\t2\n" in changes
    assert b"command_endpoint\t42\tNEXT_COMMAND\tO\t64\tLAST\t9\t2\n" in changes
    assert b"command_endpoint\t42\tNEXT_COMMAND\tO\t65\tFIRST\t4\t1\n" in changes
    assert b"command_endpoint\t42\tNEXT_COMMAND\tO\t65\tLAST\t4\t1\n" in changes
    assert b"command_endpoint\t42\tLIFECYCLE\tO\t64\tFIRST\t8\t1\n" in changes
    assert b"command_endpoint\t42\tTRACE_END\tO\t64\tLAST\t9\t1\n" in changes
    assert b"command_endpoint\t42\tTRACE_END\tO\t64\tFIRST\t7" not in changes
    assert b"command_endpoint_pair\t42\tNEXT_COMMAND\tO\t64\t8\t9\t2\n" in changes
    assert b"command_endpoint_pair\t42\tNEXT_COMMAND\tO\t65\t4\t4\t1\n" in changes
    assert b"command_endpoint_pair\t42\tLIFECYCLE\tO\t64\t8\t9\t1\n" in changes
    assert b"command_endpoint_pair\t42\tTRACE_END\tO\t64\t8\t9\t1\n" in changes
    assert b"command_endpoint_pair\t42\tTRACE_END\tO\t64\t7" not in changes
    # Equal marginal histograms can conceal different endpoint pairs.
    # An absent callback in an occurrence must not fabricate a zero pair.
    paired = ("M2DRIVETIMELINE4\tdaytona\n"
              "1\t0\t0\tC\t0\t42\t0\n2\t0\t0\tO\t64\t1\t0\n"
              "3\t0\t0\tO\t64\t2\t0\n4\t0\t0\tO\t64\t1\t0\n"
              "5\t0\t0\tC\t0\t42\t0\n6\t0\t0\tO\t64\t2\t0\n"
              "7\t0\t0\tC\t0\t42\t0\n8\t0\t0\tC\t0\t42\t0\n")
    pairs = run(paired).replace(b"\r\n", b"\n")
    assert b"command_endpoint_pair\t42\tNEXT_COMMAND\tO\t64\t1\t1\t1\n" in pairs
    assert b"command_endpoint_pair\t42\tNEXT_COMMAND\tO\t64\t2\t2\t1\n" in pairs
    assert b"command_endpoint_pair\t42\tNEXT_COMMAND\tO\t64\t1\t2" not in pairs
    assert b"command_endpoint_pair\t42\tNEXT_COMMAND\tO\t64\t0" not in pairs
    assert b"command_endpoint_pair\t42\tTRACE_END" not in pairs
    edges = [line for line in changes.splitlines() if line.startswith(b"command_occurrence_edge\t")]
    assert edges == [
        b"command_occurrence_edge\t1\tO\t64\t2\t4\t8\t8",
        b"command_occurrence_edge\t1\tO\t64\t4\t5\t8\t9",
        b"command_occurrence_edge\t1\tO\t64\t5\t6\t9\t8",
        b"command_occurrence_edge\t1\tO\t64\t6\t7\t8\t9",
        b"command_occurrence_edge\t8\tO\t64\t9\t10\t8\t9",
        b"command_occurrence_edge\t11\tO\t64\t12\t13\t8\t9",
        b"command_occurrence_edge\t16\tO\t64\t17\t18\t8\t9",
    ]
    edge_times = [line for line in changes.splitlines() if line.startswith(b"command_occurrence_edge_time\t")]
    assert edge_times == [b"command_occurrence_edge_time\t" + b"\t".join(edge.split(b"\t")[1:6]) + b"\t0\t0" for edge in edges]
    timed_edges = ("M2DRIVETIMELINE4\tdaytona\n"
                   "1\t0\t0\tC\t0\t42\t0\n2\t0\t999999999999999990\tO\t64\t8\t0\n"
                   "3\t1\t1\tO\t65\t4\t0\n4\t1\t2\tO\t64\t8\t0\n"
                   "5\t0\t0\tL\t2\t0\t0\n6\t0\t0\tC\t0\t42\t0\n"
                   "7\t0\t0\tO\t64\t9\t0\n8\t9223372036854775807\t999999999999999999\tO\t64\t9\t0\n")
    timed = run(timed_edges).replace(b"\r\n", b"\n")
    assert [line for line in timed.splitlines() if line.startswith(b"command_occurrence_edge_time\t")] == [
        b"command_occurrence_edge_time\t1\tO\t64\t2\t4\t0\t12",
        b"command_occurrence_edge_time\t6\tO\t64\t7\t8\t9223372036854775807\t999999999999999999",
    ]
    assert [line for line in timed.splitlines() if line.startswith(b"command_occurrence_offset\t")] == [
        b"command_occurrence_offset\t1\tO\t64\t2\t4\t0\t999999999999999990\t1\t2",
        b"command_occurrence_offset\t1\tO\t65\t3\t3\t1\t1\t1\t1",
        b"command_occurrence_offset\t6\tO\t64\t7\t8\t0\t0\t9223372036854775807\t999999999999999999",
    ]
    assert b"command_transition\t42\tNEXT_COMMAND\tO\t64\t8\t9\t3\t2\n" in changes
    assert b"command_transition\t42\tNEXT_COMMAND\tO\t64\t8\t8\t1\t1\n" in changes
    assert b"command_transition\t42\tLIFECYCLE\tO\t64\t8\t9\t1\t1\n" in changes
    assert b"command_transition\t42\tTRACE_END\tO\t64\t8\t9\t1\t1\n" in changes
    assert b"command_transition\t42\tNEXT_COMMAND\tO\t65" not in changes
    assert b"command_transition\t42\tTRACE_END\tO\t64\t7\t8" not in changes
    cabinet_commands = ("M2DRIVETIMELINE4\tdaytona\n"
                        "1\t1\t0\tA\t0\t1\t1\n2\t1\t0\tC\t0\t42\t0\n"
                        "3\t1\t0\tA\t0\t128\t2\n4\t1\t0\tA\t0\t128\t3\n"
                        "5\t1\t0\tO\t64\t7\t0\n6\t1\t0\tL\t0\t0\t0\n"
                        "7\t1\t0\tA\t1\t4\t1\n8\t1\t0\tC\t0\t42\t0\n"
                        "9\t1\t1\tA\t3\t2\t2\n")
    assert [line for line in run(cabinet_commands).splitlines() if line.startswith(b"command_occurrence_cabinet\t")] == [
        b"command_occurrence_cabinet\t2\t3\t0\t128\t2\t1\t0",
        b"command_occurrence_cabinet\t2\t4\t0\t128\t3\t1\t0",
        b"command_occurrence_cabinet\t8\t9\t3\t2\t2\t1\t1",
    ]
    assert [line for line in run(cabinet_commands).splitlines() if line.startswith(b"command_occurrence_cabinet_offset\t")] == [
        b"command_occurrence_cabinet_offset\t2\t3\t0\t2\t0\t0",
        b"command_occurrence_cabinet_offset\t2\t4\t0\t3\t0\t0",
        b"command_occurrence_cabinet_offset\t8\t9\t3\t2\t0\t1",
    ]
    assert [line for line in run(cabinet_commands).splitlines() if line.startswith(b"command_cabinet_before\t")] == [
        b"command_cabinet_before\t2\t1\t0\t1\t1\t0\t0",
        b"command_cabinet_before\t8\t7\t1\t4\t1\t0\t0",
    ]
    cabinet_prior = ("M2DRIVETIMELINE4\tdaytona\n"
                     "1\t1\t999999999999999999\tA\t0\t100\t1\n"
                     "2\t2\t0\tC\t0\t7\t0\n3\t2\t0\tA\t0\t101\t2\n"
                     "4\t2\t0\tC\t0\t7\t0\n5\t2\t0\tL\t0\t0\t0\n"
                     "6\t2\t0\tC\t0\t7\t0\n7\t0\t0\tL\t2\t0\t0\n"
                     "8\t0\t0\tC\t0\t7\t0\n9\t0\t0\tA\t1\t10\t1\n"
                     "10\t9223372036854775807\t999999999999999999\tC\t0\t7\t0\n")
    assert [line for line in run(cabinet_prior).splitlines() if line.startswith(b"command_cabinet_before\t")] == [
        b"command_cabinet_before\t2\t1\t0\t100\t1\t0\t1",
        b"command_cabinet_before\t4\t3\t0\t101\t2\t0\t0",
        b"command_cabinet_before\t10\t9\t1\t10\t1\t9223372036854775807\t999999999999999999",
    ]
    cabinet_offset = ("M2DRIVETIMELINE4\tdaytona\n1\t1\t999999999999999999\tC\t0\t7\t0\n"
                      "2\t2\t0\tA\t0\t100\t1\n3\t0\t0\tL\t2\t0\t0\n"
                      "4\t0\t0\tA\t0\t100\t1\n5\t0\t0\tC\t0\t7\t0\n"
                      "6\t9223372036854775807\t999999999999999999\tA\t0\t100\t1\n")
    assert [line for line in run(cabinet_offset).splitlines() if line.startswith(b"command_occurrence_cabinet_offset\t")] == [
        b"command_occurrence_cabinet_offset\t1\t2\t0\t1\t0\t1",
        b"command_occurrence_cabinet_offset\t5\t6\t0\t1\t9223372036854775807\t999999999999999999",
    ]
    huge = ("M2DRIVETIMELINE4\tdaytona\n1\t0\t0\tC\t0\t7\t0\n"
            "2\t9223372036854775807\t999999999999999999\tO\t64\t1\t0\n")
    assert b"command_first_offset\t7\tTRACE_END\tO\t64\t1\t9223372036854775807\t999999999999999999\t9223372036854775807\t999999999999999999" in run(huge)
    assert b"capture_camera_state\t1\t10\t4\n" in evidence
    assert b"capture_camera_value\t1\tC\t0\t4\t1\t1\t0\t42\t0\n" in evidence
    assert b"capture_camera_value\t1\tP\t0\t5\t1\t1\t0\t6\t0\n" in evidence
    assert b"capture_camera_value\t1\tO\t64\t8\t1\t1\t0\t8\t0\n" in evidence
    assert b"capture_camera_value\t1\tT\t66\t7\t1\t1\t0\t1\t0\n" in evidence
    assert b"capture_camera_value\t1\tW\t" not in evidence
    assert b"capture_camera_value\t2\tC\t0\t11\t1\t1\t0\t88\t0\n" in evidence
    assert b"capture_camera_state\t3\t14\t0\n" in evidence
    assert b"capture_camera_value\t3\t" not in evidence
    run(callbacks + "15\t0\t0\tV\t3\t0\t0\n",1)
    for args in (("--camera-window","0","1"),("--camera-window","7","1"),
                 ("--camera-window","4","2048"),("--camera-window","4","-1")):
        run(v4, 1, args)
    run(v3, 1, ("--camera-window","4","1"))
    run(v4 + "11\t0\t3\tC\t0\t1\t0\n", 1, ("--camera-window","4","1"))
    for bad in (v4.replace("TIMELINE4","TIMELINE3"),v4.replace("V\t8","V\t4"),
                v4.replace("V\t4\t0\t0","V\t4\t1\t0"),v4.replace("V\t4","V\t0")):
        run(bad,1)
    for args in (("--window", "0", "0"), ("--window", "0", "1"), ("--window", "6", "5"),
                 ("--window", "1", "4097"), ("--window", "1", "65537"), ("--window", "1", "8"),
                 ("--window", "-1", "2"), ("--window", "1x", "2"), ("--other", "1", "2")):
        run(v3, 1, args)
    # The entire file must pass even when the requested window precedes the error.
    run(v3 + "8\t0\t1\tC\t0\t1\t0\n", 1, ("--window", "1", "2"))
    for data in ("", "M2DRIVETIMELINE3\tdaytona\n", v3[:-1],
                 v3.replace("TIMELINE3", "TIMELINE2"), v2.replace("TIMELINE2", "TIMELINE1"),
                 v3.replace("5\t0\t0\tL\t3", "5\t0\t0\tL\t0"),
                 v3.replace("5\t0\t0\tL\t3", "5\t0\t0\tC\t0"),
                 v3.replace("6\t0", "8\t0"), v3.replace("T\t66\t1", "T\t66\t2"),
                 v3.replace("O\t64", "O\t35"), v3.replace("C\t0\t42\t0", "C\t0\t42\t1"),
                 v3.replace("C\t0\t42", "C\t0\t+42"), v3.replace("1\t1\t0", "1\t1\t1000000000000000000"),
                 v3 + "8\t0\t1\tC\t0\t1\t0\n", v3.replace("7\t0\t1\tL\t4\t0\t0", "7\t0\t1\tL\t4\t1\t0"),
                 v3.replace("C\t0\t42", "C\t0\t42\x00"), v3.replace("C\t0\t42", "C\t0\t42\t0"),
                 v3.replace("C\t0\t42", "C\t0\t" + "0"*129)):
        run(data, 1)
    assert subprocess.run([str(exe)], capture_output=True).returncode == 2
    assert subprocess.run([str(exe), str(path.parent)], capture_output=True).returncode == 1
    assert subprocess.run([str(exe), str(path.parent / "missing")], capture_output=True).returncode == 1
    # Linkage can be exact for an old prefix even if nothing was observed
    # since reset/postload. Keep drive-clock segments distinct from pause.
    def exit_camera(*events):
        contents = "M2DRIVETIMELINE6\tdaytona\n" + "".join(
            f"{i}\t{sec}\t{atto}\t{kind}\t{channel}\t0\t0\n"
            for i,(sec,atto,kind,channel) in enumerate(events,1))
        rows = [row for row in run(contents).splitlines() if row.startswith(b"capture_exit_camera\t")]
        assert len(rows) == 1, rows
        return rows[0].split(b"\t")[1:]
    late=(119,6,'V',173)
    done=(120,0,'L',4)
    assert exit_camera(done)==[b"NONE"]
    assert exit_camera(late)==[b"UNKNOWN"]
    assert exit_camera(late,done)==[b"173",b"119",b"6"]
    assert exit_camera(late,(119,6,'L',0),(119,6,'L',1),done)==[b"173",b"119",b"6"]
    for boundary in (2,3):
        for sec in (0,119):
            reset=(sec,6,'L',boundary)
            assert exit_camera(late,reset,done)==[b"NONE"]
            assert exit_camera(late,reset,(sec,7,'V',234),done)==[b"234",str(sec).encode(),b"7"]
    # Compare only changes from one V marker to the next. The initial
    # camera epoch is unknown, duplicate pause/resume calls are idempotent,
    # and G fences the selected cabinet rather than camera observations.
    def camera_steps(*events):
        contents = "M2DRIVETIMELINE6\tdaytona\n" + "".join(
            f"{i}\t119\t6\t{kind}\t{channel}\t0\t{2 if kind=='G' else 0}\n"
            for i,(kind,channel) in enumerate(events,1))
        return [r.split(b"\t")[1:] for r in run(contents).splitlines()
                if r.startswith(b"capture_marker_step\t")]
    pause,resume,reset,postload,terminal = [('L', i) for i in range(5)]
    v_7,v_8,v_15,v_19 = [('V',i) for i in (7,8,15,19)]
    assert camera_steps(reset,postload,v_7,reset,postload,v_8,('G',1),v_15,pause,pause,reset,resume,resume,v_19,terminal)==[
        [b"7",b"0"],[b"8",b"2"],[b"15",b"0"],[b"19",b"3"]]
    assert camera_steps(v_7,pause,v_8)==[[b"7",b"0"],[b"8",b"PAUSED"]]
    assert camera_steps(v_7,reset,postload,terminal)==[[b"7",b"0"]]
    assert b"capture_marker_step\t" not in run(v4)
    # Same-launch camera markers and the exit record do not constitute
    # actual Z80 bus access. Count real R/W rows only, in the exit clock.
    def exit_io(events):
        contents="M2DRIVETIMELINE6\tdaytona\n"+"".join(
            f"{i}\t{sec}\t0\t{kind}\t{channel}\t0\t0\n"
            for i,(sec,kind,channel) in enumerate(events,1))
        rows=[line.split(b"\t")[1:] for line in run(contents).splitlines()
              if line.startswith(b"capture_exit_board_io\t")]
        assert len(rows)==1,rows
        return rows[0]
    rd=(90,'R',128)
    wr=(90,'W',128)
    end=(120,'L',4)
    assert exit_io([rd,wr])==[b'UNKNOWN']
    assert exit_io([(30,'V',1),(90,'V',2),end])==[b'0',b'0']
    assert exit_io([(30,'A',0),(90,'C',0),(90,'P',0),(90,'O',64),(90,'T',64),end])==[b'0',b'0']
    assert exit_io([rd,rd,end])==[b'2',b'0']
    assert exit_io([wr,end])==[b'0',b'1']
    assert exit_io([rd,(90,'L',0),(90,'L',1),wr,end])==[b'1',b'1']
    for kind in (2,3):
        assert exit_io([rd,wr,(90,'L',kind),end])==[b'0',b'0']
        assert exit_io([rd,(1,'L',kind),wr,end])==[b'0',b'1']
        assert exit_io([wr,(1,'L',kind),rd,rd,wr,end])==[b'2',b'1']
    # Real shift order, not eight copies of an inferred steering byte.
    def board(scan_values=(32,128,224), variant='', version=6):
        body=[('G',5,0,2),('C',0,0x52,0)]
        for n,steer in enumerate(scan_values):
            body.append(('A',0,steer,2))
            bits=[('R',128,(steer>>bit)&1,0) for bit in range(7,-1,-1)]
            scan=[('W',128,0,0),*bits,('R',38,82,0),('W',66,142,0),('O',66,142,0),
                  ('W',67,142,0),('O',67,142,0),('R',39,82,0),('W',35,82,0),
                  ('P',0,82,0),('W',70,71,0),('O',70,71,0)]
            if n==2:
                if variant=='alias':scan[2]=('R',129,1,0)
                if variant=='relatch':scan.insert(3,('W',131,0,0))
                if variant=='short':del scan[3]
                if variant=='extra':scan.insert(3,bits[0])
                if variant=='echo':scan[-2]=('W',70,72,0)
                if variant=='other':scan.insert(-1,('V',1,0,0))
                if variant=='generation':scan.insert(5,('G',6,0,2))
                if variant=='pause':scan.insert(5,('L',0,0,0))
                if variant=='no-p':del scan[15:17]
                if variant=='changed':scan[14]=('R',39,83,0)
                if variant=='D1':scan[3]=('R',128,2,0)
                if variant=='cross':body[-1]=('A',0,32,2)
                if variant.startswith("post-latch-") and variant!="post-latch-newer":
                    # An A0 after W80 cannot identify the ADC value already
                    # latched. It can precede the first read, land mid-byte,
                    # or arrive between the last read and W46.
                    offset=int(variant[11:])
                    assert 1<=offset<=17
                    scan.insert(offset,body.pop())
                if variant=='post-latch-newer':
                    scan.insert(2,('A',0,64,2))
            body.extend(scan)
        body.append(('L',4,0,0))
        return f'M2DRIVETIMELINE{version}\tdaytona\n'+''.join(
            f'{i}\t1\t{1000000000000000 if variant=="time" and i>=len(body)-1 else 0}\t{k}\t{ch}\t{v}\t{src}\n'
            for i,(k,ch,v,src) in enumerate(body,1))
    for v in (5,6):
        lines=run(board(version=v)).splitlines()
        assert b'board_adc_serial\t3\t3\t32\t224\tBOTH_SIDES' in lines
        assert b'board_selected_adc\t5\t3\t32\t224\t1\tBOTH_SIDES' in lines
        assert b'board_path_totals\t3\t2\t0\t1\t0' in lines
    assert b'board_adc_serial\t3\t1\t255\t255\tALL_FF' in run(board((255,)*3))
    assert b'board_adc_serial\t3\t1\t128\t128\tFIXED' in run(board((128,)*3))
    for fault in ('alias','relatch','short','extra','echo','other','generation','pause','D1','time','cross'):
        out=run(board(variant=fault))
        assert b'board_selected_adc\t5\t3\t32\t224\t1\tBOTH_SIDES' not in out,fault
    for fault in ('no-p','changed'):
        out=run(board(variant=fault))
        assert b'board_path_totals\t3\t2\t0\t1\t0' not in out
    # v5/v6 permit additional cabinet callbacks within a serialized scan.
    # The ADC audit must bind the A0 observation at W80, not at O46.
    for v in (5,6):
        bad=[]
        for offset in range(1,18):
            if offset in (11,13,16): continue  # synchronous output echoes are atomic
            out=run(board(variant='post-latch-'+str(offset),version=v))
            if b'board_selected_adc\t5\t3\t32\t224\t1\tBOTH_SIDES' in out: bad.append(offset)
            assert b'board_adc_serial\t3\t3\t32\t224\tBOTH_SIDES' in out
        newer=run(board(variant='post-latch-newer',version=v))
        assert not bad,(v,bad)
        assert b'board_selected_adc\t5\t3\t32\t224\t1\tBOTH_SIDES' in newer
    run(board()[:-1],1)
