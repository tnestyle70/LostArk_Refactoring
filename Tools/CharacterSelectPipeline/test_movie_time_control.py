"""Run the Client's clock reader and time conversions without starting a Level."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools/Build"))
from cpp_source_domains import cpp_function_definition


PROBE = r'''
#include "MovieDataFormat.h"
#include "DataJson.h"
#include "WorldSequenceDocument.h"
#include <cassert>
#include <cmath>
#include <fstream>
#include <iterator>
using namespace Client;
constexpr auto MAX_MS = CWorldSequenceDocument::MAX_DURATION_MS;

FUNCTIONS

int main()
{
    std::ifstream file("phases.json");
    const std::string text(std::istreambuf_iterator<char>(file), {});
    DATA_JSON_VALUE inputs;
    std::string status;
    assert(CDataJson::Parse(text, inputs, status));
    for (const auto& input : inputs.Get_Array())
    {
        MovieData::PHASE phase;
        phase.durationMs = static_cast<uint32_t>(input.Find("durationMs")->Get_Number());
        const bool valid = ParsePhaseClock(input, phase, status);
        assert(valid == input.Find("valid")->Get_Boolean());
        if (!valid) continue;

        const auto* enabled = input.Find("timeControlEnabled");
        const auto* keys = input.Find("clockKeys");
        assert(phase.timeControlEnabled == (!enabled || enabled->Get_Boolean()));
        assert(phase.clockKeys.size() == (keys ? keys->Get_Array().size() : 0));
        const bool curved = phase.timeControlEnabled && keys;
        if (!curved)
        {
            assert(phase.WallDurationMs() == phase.durationMs);
            for (const double t : {0., phase.durationMs * .37, double(phase.durationMs)})
                assert(phase.SourceTimeMs(t) == t && phase.MovieTimeMs(t) == t);
            assert(phase.SourceTimeMs(-1.) == 0.);
            assert(phase.MovieTimeMs(phase.durationMs + 1.) == phase.durationMs);
            continue;
        }
        const auto& samples = keys->Get_Array();
        assert(phase.WallDurationMs() == samples.back().Find("timeMs")->Get_Number());
        for (size_t i = 1; i < samples.size(); ++i)
        {
            const double t = (samples[i-1].Find("timeMs")->Get_Number() + samples[i].Find("timeMs")->Get_Number()) * .5;
            const double a = samples[i-1].Find("sourceMs")->Get_Number();
            const double b = samples[i].Find("sourceMs")->Get_Number();
            const double source = (a+b) * .5;
            assert(std::abs(phase.SourceTimeMs(t) - source) < 1e-6);
            // 정지 구간의 여러 무비 시각이 같은 원본 시각에 대응한다.
            if (a != b) assert(std::abs(phase.MovieTimeMs(source) - t) < 1e-5);
        }
    }
}
'''


class MovieTimeControl(unittest.TestCase):
    def test_native_phase_clocks(self):
        manifest = json.loads((ROOT / "Data/Camera/ClassSelection.cinematics.json").read_bytes())
        phases = [scene[name] for scene in manifest["scenes"] for name in ("intro", "loop")]
        # 실제 데이터 변화와 무관하게 생략, 일반 곡선, 정지 구간을 매번 검사한다.
        phases.extend([{"durationMs": 100}, {"durationMs": 100, "clockKeys": [
            {"timeMs": 0, "sourceMs": 0}, {"timeMs": 30, "sourceMs": 0},
            {"timeMs": 200, "sourceMs": 100}]}])
        inputs = []
        for phase in phases:
            fields = {k: phase[k] for k in ("durationMs", "clockKeys") if k in phase}
            inputs.extend([{**fields, "valid": True},
                           {**fields, "valid": True, "timeControlEnabled": True},
                           {**fields, "valid": True, "timeControlEnabled": False}])
        inputs.extend([{"durationMs": 100, "valid": False, "timeControlEnabled": 0},
                       {"durationMs": 100, "valid": False, "timeControlEnabled": False,
                        "clockKeys": [{"timeMs": 0, "sourceMs": 0}, {"timeMs": 0, "sourceMs": 100}]}])

        source = (ROOT / "Client/Private/MovieDataParser.cpp").read_text("utf-8-sig")
        names = ("bool Number(", "bool ParsePhaseClock(")
        functions = "\n\n".join(cpp_function_definition(source, name) for name in names)
        vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
        vs = subprocess.check_output([str(vswhere), "-latest", "-prerelease", "-products", "*",
            "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
            text=True).strip()
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / "probe.cpp").write_text(PROBE.replace("FUNCTIONS", functions), encoding="utf-8")
            (work / "phases.json").write_text(json.dumps(inputs), encoding="utf-8")
            includes = [ROOT / "Client/Public", ROOT / "Engine/Public", ROOT / "Shared/Public", ROOT / "EngineSDK/Inc"]
            flags = ["/nologo", "/std:c++20", "/EHsc", "/utf-8", "/DNOMINMAX", "/DUNICODE",
                     "/D_UNICODE", "/D_HAS_STD_BYTE=0"] + [f'/I"{p}"' for p in includes]
            build = work / "build.cmd"
            build.write_text(f'@echo off\ncall "{vs}/VC/Auxiliary/Build/vcvars64.bat" >nul || exit /b 1\n'
                + "cl " + " ".join(flags) + f' probe.cpp "{ROOT}/Client/Private/MovieDataFormat.cpp" "{ROOT}/Engine/Private/DataParser.cpp"\n', encoding="utf-8")
            compiled = subprocess.run(["cmd", "/d", "/c", str(build)], cwd=work, capture_output=True)
            self.assertEqual(compiled.returncode, 0, (compiled.stdout + compiled.stderr).decode(errors="replace"))
            subprocess.run([str(work / "probe.exe")], cwd=work, check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
