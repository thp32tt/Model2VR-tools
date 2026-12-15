#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the generated MAME joystick methods against scripted DirectInput return codes.

Use a *patched* input_dinput.cpp (from apply_daytona_bridge.py). The real selected
profile parser, poll/journal admission and gearbox are linked; only OSD/COM are
substitutes. No Windows driver, ROM, physical travel or FFB is exercised.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
generated = Path(sys.argv[1]).read_text(encoding="utf-8")

def method(signature):
    start = generated.index(signature)
    return generated[start:generated.index("\n}\n", start) + 3]

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    source = work / "provider.cpp"
    source.write_text((here / "daytona_dinput_recovery_fixture.cpp.in").read_text().replace(
        "// INSERT_GENERATED_PROVIDER", "\n".join(method(key) for key in (
            "HRESULT dinput_device::poll_dinput(", "void dinput_joystick_device::poll("))), encoding="utf-8")
    exe = work / "provider"
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-fsanitize=signed-integer-overflow",
                    "-fno-sanitize-recover=signed-integer-overflow", "-pthread", "-I", str(here), str(source), "-o", str(exe)], check=True)
    profile = work / "wheel.txt"
    profile.write_text("fixture-wheel\n0 1 2 -65536 0 65536 0 0 65536 0 65536 "
                       "-1 0 1 2 3 -1 -1 hpattern_release_neutral pedals_release_rearm shifter_neutral_rearm\n")
    for mode in ("selected", "native", "other", "probe", "wide"):
        env = {k:v for k,v in os.environ.items() if not k.startswith("DAYTONAVR_")}
        if mode in ("selected", "other"):
            env["DAYTONAVR_WHEEL_PROFILE"] = str(profile)
        if mode in ("selected", "probe"):
            env.update(DAYTONAVR_WHEEL_PROBE=str(work / (mode + ".tsv")), DAYTONAVR_WHEEL_PROBE_ID="fixture-wheel")
        subprocess.run([str(exe), mode], env=env, check=True)
    # The already attached passive probe sees the loss, not a replacement
    # sample synthesized from Acquire. Only an actual later poll starts S.
    for mode in ("selected", "probe"):
        rows = (work / (mode + ".tsv")).read_text().splitlines()
        assert rows[0] == "M2WHEELPROBE1\tfixture-wheel"
        states = [row.split("\t")[2] for row in rows[1:]]
        assert states[:3] == ["S", "S", "L"]
        if mode == "probe":
            assert states == ["S", "S", "L"]
        else:
            assert states[3] == "S" and states[-1] == "L"
    # Both recovery paths must release the selected lease before touching
    # Acquire. Lease owner is attached AFTER stock joystick configuration.
    provider = generated[generated.index("class joystick_input_dinput"):generated.index("} // anonymous namespace",generated.index("class joystick_input_dinput"))]
    assert "create_device<daytona_joystick>" in provider
    assert provider.index("add_device(DEVICE_CLASS_JOYSTICK") < provider.index("BindDaytona(")
    assert provider.index("add_device(DEVICE_CLASS_JOYSTICK") < provider.index("AuditDaytonaInput(") < provider.index("BindDaytona(")
    assert "instance->guidInstance, instance->guidProduct" in provider
    poll = method("void dinput_joystick_device::poll(")
    assert "DaytonaSelectedPollSource selected{model2vr_mame::SelectedDaytonaWheel(),this}" in poll
    assert poll.count("selected.PublishFromPoll(") == 1
    assert "instance->guidInstance, false" in provider
    assert generated.count("if (!daytona_before_retry(*this)) return result;") == 2
    assert "DaytonaLeaseReason::Unqualified" in provider
    print("Generated DirectInput poll + GetDeviceState recovery passed (scripted device; physical FFB UNTESTED)")
