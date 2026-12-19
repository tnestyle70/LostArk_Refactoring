"""Execute the production group-edit function against deterministic owner transactions.

Run from a C++20 developer shell (cl, clang++, g++, or CXX). This fixture tests
mixed edit orchestration and rollback, not native UI input or source validation.
"""
from pathlib import Path
import os
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


# 호출 위치 · WorkbenchGroupEditNativeTests.test_mixed_move_delete_and_late_owner_rollback
# (ROOT / 'Client/Private/ValtanActionWorkbench.cpp')에서 텍스트를 읽는다.
def production_group_edit():
    text = (ROOT / "Client/Private/ValtanActionWorkbench.cpp").read_text(encoding="utf-8")
    start = text.index("struct Client::CValtanActionWorkbench::TIMELINE_GROUP_EDIT_ROW")
    definitions = [text[start:text.index("\n};", start) + 3]]
    for signature in (
        "bool_t Client::CValtanActionWorkbench::Apply_TimelineGroupEdit(",
        "bool Client::CValtanActionWorkbench::Clear_EditableCollider(",
        "bool Client::CValtanActionWorkbench::Stage_TimelineGroupEdit(",
    ):
        start = text.index(signature)
        end = text.index("\n}\n", start) + len("\n}")
        definitions.append(text[start:end])
    return "\n\n".join(definitions)


class WorkbenchGroupEditNativeTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. compiled.returncode의 기댓값은 0이다.
    def test_mixed_move_delete_and_late_owner_rollback(self):
        configured = os.environ.get("CXX")
        command = ([configured.strip('"')] if configured and Path(configured.strip('"')).is_file()
                   else shlex.split(configured) if configured else [])
        if not command:
            compiler = next((shutil.which(name) for name in ("cl", "clang++", "g++") if shutil.which(name)), None)
            if compiler is None:
                self.skipTest("A C++20 developer shell is required for the native Workbench regression")
            command = [compiler]
        fixture = (Path(__file__).parent / "native/workbench_group_edit_fixture.cpp").read_text(encoding="utf-8")
        self.assertEqual(fixture.count("// @PRODUCTION_GROUP_EDIT@"), 1)
        fixture = fixture.replace("// @PRODUCTION_GROUP_EDIT@", production_group_edit())
        with tempfile.TemporaryDirectory(prefix="valtan-group-edit-") as folder:
            folder = Path(folder)
            source = folder / "group_edit.cpp"
            executable = folder / ("group_edit.exe" if os.name == "nt" else "group_edit")
            source.write_text(fixture, encoding="utf-8")
            msvc = Path(command[0]).name.lower() in ("cl", "cl.exe", "clang-cl", "clang-cl.exe")
            arguments = (["/nologo", "/EHsc", "/std:c++20", str(source), "/Fe:" + str(executable)] if msvc
                         else ["-std=c++20", str(source), "-o", str(executable)])
            compiled = subprocess.run(command + arguments, cwd=folder, capture_output=True, text=True, errors="replace", timeout=90)
            self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
            result = subprocess.run([str(executable)], cwd=folder, capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("group move/delete transaction checks", result.stdout)
            print(result.stdout.strip())


if __name__ == "__main__":
    unittest.main()
