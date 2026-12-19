"""Compare the full native sequencer layout against its previous scan and time forced rebuilds.

Run from an x64 developer shell with python -m unittest Tools.CompositionPipeline.test_native_composition_layout
"""

from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class NativeCompositionLayoutTests(unittest.TestCase):
    def test_layout_matches_reference_and_reports_rebuild_cost(self):
        compiler = next((path for name in ("cl", "clang++", "g++") if (path := shutil.which(name))), None)
        if not compiler:
            self.skipTest("Run in a C++20 developer shell to compare the native layouts")
        public = ROOT / "Client/Public"
        header = (public / "CompositionSequencer.h").read_text(encoding="utf-8")
        # 이 헤더 사본만 테스트에 노출한다. 제품 멤버와 allocator를 사용하고 ImGui 창은 열지 않는다.
        self.assertEqual(header.count("\nprivate:\n"), 1)
        header = header.replace("\nprivate:\n", "\npublic:\n"
            "    void Rebuild_Reference(const COMPOSITION_TIMELINE&, std::uint64_t);\n")
        production = (ROOT / "Client/Private/Tools/Sequencer/CompositionSequencer.cpp").read_text(encoding="utf-8")
        start = production.index("void CCompositionSequencer::Rebuild_Layout(")
        method = production[start : production.index("\n}", start) + 2]
        fixture = (Path(__file__).parent / "native/composition_layout_fixture.cpp").read_text(encoding="utf-8")
        includes = (public, ROOT / "Engine/Public", ROOT / "Engine/External/imgui")
        with tempfile.TemporaryDirectory(prefix="sequencer-layout-") as directory:
            folder = Path(directory)
            (folder / "layout_test_access.h").write_text(header, encoding="utf-8")
            source = folder / "layout.cpp"
            source.write_text(fixture.replace("// @PRODUCTION@", method), encoding="utf-8")
            binary = folder / ("layout.exe" if os.name == "nt" else "layout")
            if Path(compiler).name.lower() in ("cl", "cl.exe"):
                flags = ["/nologo", "/O2", "/EHsc", "/std:c++20", "/utf-8", *(f"/I{p}" for p in includes), str(source), f"/Fe:{binary}"]
            else:
                flags = ["-O2", "-std=c++20", "-D_declspec(x)=", *(f"-I{p}" for p in includes), str(source), "-o", str(binary)]
            build = subprocess.run([compiler, *flags], cwd=folder, capture_output=True, timeout=120)
            self.assertEqual(build.returncode, 0, (build.stdout + build.stderr).decode(errors="replace"))
            run = subprocess.run([str(binary)], cwd=folder, capture_output=True, timeout=60)
            self.assertEqual(run.returncode, 0, (run.stdout + run.stderr).decode(errors="replace"))
            print(run.stdout.decode(), end="")


if __name__ == "__main__":
    unittest.main()
