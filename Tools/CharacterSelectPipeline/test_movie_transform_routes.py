"""Check Movie actor routing using authored data and the Client's native TRS editor."""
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


class MovieTransformRoutes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        area = "LV_LOBBY_CLASSSELECT_SL00"
        doc = ROOT / f"Data/Maps/Authoring/{area}/{area}.worldsequences.json"
        cls.world = json.loads(doc.read_bytes())
        cls.scenes = json.loads((ROOT / "Data/Camera/ClassSelection.cinematics.json").read_bytes())["scenes"]
        cls.session = (ROOT / "Client/Private/Tools/Sequencer/ClassSelectionWorkbenchSession.cpp").read_text("utf-8-sig")

    def test_installed_actor_and_material_bindings_have_transform_tracks(self):
        instances = {i["instanceId"]: i for i in self.world["instances"]}
        templates = {t["sequenceId"]: t for t in self.world["templates"]}
        for scene in self.scenes:
            for phase_name in ("intro", "loop"):
                phase = scene[phase_name]
                with self.subTest(scene=scene["classId"], phase=phase_name):
                    model_slots = set()
                    for identity in phase["instanceIds"]:
                        sequence = templates[instances[identity]["templateId"]]
                        for track in sequence["tracks"]:
                            model_slots.add((identity, track["slotId"]))
                        for clip in sequence.get("animationTracks", []):
                            self.assertIn((identity, clip["slotId"]), model_slots)
                    for material in phase.get("materialTracks", []):
                        self.assertIn((material["instanceId"], material["slotId"]), model_slots)

    def test_box_detail_uses_the_movie_and_map_owners(self):
        session = self.session
        details = cpp_function_definition(session, "void Render_Details(")
        self.assertIn("Select_WorldBox(box->modelTransformBoxId)", details)
        self.assertIn("Render_Authoring(*box)", details)
        self.assertIn("m_Callbacks.inspection.Open_Background(m_State.selectedClassId, area", details)
        self.assertIn("m_Callbacks.inspection.state(m_State.selectedClassId, m_ViewLoop).backgroundAreaId", details)
        source = (ROOT / "Client/Private/ClassSelectionPresentation.cpp").read_text("utf-8-sig")
        timeline = cpp_function_definition(source, "CClassSelectionPresentation::Get_Timeline(")
        self.assertIn("Make_ModelBoxId(id, track.slotId)", timeline)
        self.assertIn("Make_ModelBoxId(track.instanceId, track.slotId)", timeline)
        authoring = (ROOT / "Client/Private/ClassSelectionPresentation_Authoring.cpp").read_text("utf-8-sig")
        apply = cpp_function_definition(authoring, "bool CClassSelectionPresentation::Apply_AuthoringBox(")
        self.assertIn("m_Resources.Patch_TransformTrack(sequenceId, candidate, status)", apply)
        self.assertIn("m_Active->Patch_TransformTrack(sequenceId, candidate, status)", apply)
        callbacks = (ROOT / "Client/Private/Tools/Sequencer/ClassMovieAuthoring.cpp").read_text("utf-8-sig")
        registration = cpp_function_definition(callbacks, "void CDevTool_Manager::Connect_SequencerMovieCallbacks(")
        for callback, handler, operation in (
            ("undoAuthoring", "Undo_MovieEditing", "Undo_Authoring"),
            ("redoAuthoring", "Redo_MovieEditing", "Redo_Authoring"),
            ("saveAuthoring", "Save_MovieEditing", "Save_Authoring"),
            ("reloadAuthoring", "Reload_MovieEditing", "Reload_Authoring"),
        ):
            self.assertIn(f"classSelection.{callback} = &{handler};", registration)
            section = cpp_function_definition(callbacks, f"static auto {handler}(")
            self.assertIn("Get_ClassSelectionPresentation()." + operation, section)
        resources = cpp_function_definition(session, "void Render_MovieResources(")
        self.assertIn("Select_Box(row, box)", resources)
        self.assertIn("m_ShowDetailsRequested = true", resources)
        request = cpp_function_definition(session, "Client::COMPOSITION_WORKBENCH_VIEW_REQUEST Consume_WorkbenchViewRequest(")
        self.assertIn("request.showDetails = std::exchange(m_ShowDetailsRequested, false)", request)


    def test_native_selected_box_and_trs(self):
        # ImGui만 대체한다. 실제 세션의 선택 함수, 타임라인 자료형, JSON reader, TRS 편집기를 그대로 컴파일한다.
        route = cpp_function_definition(self.session, "bool Select_WorldBox(")
        box_exclusion = cpp_function_definition(self.session, "bool IsSingleMovieObjectBox(")
        probe = r'''
#include "ClassSelectionTimeline.h"
#include "ClassMovieInspection.h"
#include "SequencerMovieTransformCodec.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <fstream>
#include <sstream>
using namespace Client;
using namespace Client::SequencerMovieTransform;
BOX_EXCLUSION
struct Selection {
    CLASS_MOVIE_TIMELINE* m_Timeline;
    bool m_RowDirty = false, m_Drag = false;
    std::string selected;
    bool Select_Box(const CLASS_MOVIE_TIMELINE_ROW&, const CLASS_MOVIE_TIMELINE_BOX& box) { selected = box.id; return true; }
    ROUTE_METHOD
};
int main() {
    CLASS_MOVIE_INSPECTION_STATE intro, loop;
    CLASS_MOVIE_WORLD_ITEM actor;
    actor.id = "intro.actor"; actor.objectId = "shared.actor";
    intro.items = {actor};
    assert(IsSingleMovieObjectBox(actor, intro, loop));
    auto other = actor;
    other.id = "loop.actor"; loop.items = {other};
    assert(!IsSingleMovieObjectBox(actor, intro, loop));
    loop.items.clear(); intro.items.push_back(other);
    assert(!IsSingleMovieObjectBox(actor, intro, loop));
    intro.items.back().objectId = "other.actor";
    assert(IsSingleMovieObjectBox(actor, intro, loop));
    CLASS_MOVIE_TIMELINE timeline;
    for (const std::string instance : {"instance.left", "instance.right"}) {
        CLASS_MOVIE_TIMELINE_BOX box;
        box.id = CLASS_MOVIE_TIMELINE::Make_ModelBoxId(instance, "actor");
        box.resource = "same.wmodel";
        timeline.rows.push_back({"World Model", box.id, "same model", {box}});
    }
    Selection selection{&timeline};
    assert(selection.Select_WorldBox("instance.right.transform.actor") && selection.selected == timeline.rows[1].id);
    selection.m_RowDirty = true;
    assert(!selection.Select_WorldBox(timeline.rows[0].id) && selection.selected == timeline.rows[1].id);
    selection.m_RowDirty = false; selection.m_Drag = true;
    assert(!selection.Select_WorldBox(timeline.rows[0].id));
    selection.m_Drag = false;
    assert(!selection.Select_WorldBox("stale.transform.actor") && selection.selected == timeline.rows[1].id);

    std::ifstream stream("row.json"); std::ostringstream text; text << stream.rdbuf();
    DATA_JSON_VALUE row, edited; std::string error;
    assert(CDataJson::Parse(text.str(), row, error));
    const auto& keys = row.Find("keys")->Get_Array(); assert(keys.size() >= 2);
    MOVIE_MODEL_TRANSFORM_EDIT edit; std::array<double,4> q;
    assert(ReadMovieModelTransform(keys[0], edit, q));
    assert(q[3] < 0. && Validation::Is_NormalizedQuaternion(q));
    assert(!Validation::Is_NormalizedQuaternion({0.,0.,0.,0.}));
    const double original = edit.position[0];
    edit.position[0] += .25; edit.rotationDegrees = {10.,20.,30.}; edit.scale[0] *= 1.2;
    edit.positionChanged = edit.rotationChanged = edit.scaleChanged = true; edit.entirePhase = false;
    assert(EditMovieModelTransform(row, 0, edit, edited, error));
    MOVIE_MODEL_TRANSFORM_EDIT actual;
    assert(ReadMovieModelTransform(edited.Find("keys")->Get_Array()[0], actual, q));
    assert(std::abs(actual.position[0]-edit.position[0]) < 1e-5 && std::abs(actual.scale[0]-edit.scale[0]) < 1e-5);
    const auto expected = MovieModelRotationQuaternion(edit.rotationDegrees);
    for(size_t k=0;k<4;++k) assert(std::abs(q[k]-expected[k]) < 1e-5);
    assert(keys[0].Find("positionOffset")->Get_Array()[0].Get_Number() == original);
    const double sibling = keys[1].Find("positionOffset")->Get_Array()[0].Get_Number();
    assert(edited.Find("keys")->Get_Array()[1].Find("positionOffset")->Get_Array()[0].Get_Number() == sibling);
    edit.entirePhase = true;
    assert(EditMovieModelTransform(row, 0, edit, edited, error));
    assert(std::abs(edited.Find("keys")->Get_Array()[1].Find("positionOffset")->Get_Array()[0].Get_Number() - sibling - .25) < 1e-5);
}
'''.replace("ROUTE_METHOD", route).replace("BOX_EXCLUSION", box_exclusion)
        row = next(track for template in self.world["templates"] for track in template["tracks"]
                   if len(track["keys"]) >= 2 and track["keys"][0]["rotationQuaternion"][3] < 0)
        vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
        vs = subprocess.check_output([str(vswhere), "-latest", "-prerelease", "-products", "*",
            "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
            text=True).strip()
        sequencer = ROOT / "Client/Private/Tools/Sequencer"
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory)
            (target / "probe.cpp").write_text(probe, encoding="utf-8")
            (target / "row.json").write_text(json.dumps(row), encoding="utf-8")
            includes = [ROOT / "Client/Public", ROOT / "Engine/Public", ROOT / "Shared/Public", sequencer]
            inputs = ["probe.cpp", ROOT / "Engine/Private/DataParser.cpp", sequencer / "SequencerMovieTransformCodec.cpp"]
            flags = ["/nologo","/std:c++20","/EHsc","/utf-8","/DNOMINMAX","/DUNICODE","/D_UNICODE"]
            command = "cl " + " ".join(flags + [f'/I"{p}"' for p in includes] + [f'"{p}"' for p in inputs])
            runner = target / "build.cmd"
            runner.write_text(f'@echo off\ncall "{vs}/VC/Auxiliary/Build/vcvars64.bat" >nul\n{command}\n', encoding="utf-8")
            result = subprocess.run(["cmd","/d","/c",str(runner)], cwd=target, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout.decode(errors="replace") + result.stderr.decode(errors="replace"))
            subprocess.run([str(target / "probe.exe")], cwd=target, check=True, timeout=30)

if __name__ == "__main__":
    unittest.main()
