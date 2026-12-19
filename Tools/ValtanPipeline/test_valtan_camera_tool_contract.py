import json
import shlex
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools/Build"))
from cpp_source_domains import _cpp_code_mask, cpp_function_body


# 호출 위치 · 모듈 본문
# (ROOT / relative)에서 텍스트를 읽는다.
def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


# 호출 위치 · 모듈 본문
# 입력 검사에서 not condition 조건이 성립하면 AssertionError 예외를 발생시킨다.
def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


camera_tool = read("Client/Private/CameraTool.cpp")
camera_header = read("Client/Public/CameraTool.h")
camera_document = read("Client/Private/ValtanCinematicCameraDocument.cpp")
camera_controller = read("Client/Private/ValtanCinematicCameraController.cpp")
camera_controller_header = read("Client/Public/ValtanCinematicCameraController.h")
valtan_level = read("Client/Private/Level_ValtanArena.cpp")
valtan_cues = read("Client/Private/Valtan_Cues.cpp")
valtan_patterns = read("Client/Private/Valtan_Internal.h")
main_app = read("Client/Private/MainApp.cpp")
resources = read("Client/Private/Presentation/ClientPresentationResources.cpp")
editor_previews = read("Client/Private/Tools/Sequencer/AuthoringPreviewUpdate.cpp")
tool_lifecycle = read("Client/Private/Tools/Developer/DeveloperToolLifecycle.cpp")
tool_workspace = read("Client/Private/Tools/Developer/ToolWorkspace.cpp")
boss_tool = read("Client/Private/ValtanBossTool.cpp")
camera_runtime = read("Engine/Private/Camera.cpp")
camera_runtime_header = read("Engine/Public/Camera.h")
gameplay_publisher = read("Tools/GameplayPipeline/Publish-GameplayBalance.ps1")
project = read("Client/Default/Client.vcxproj")
filters = read("Client/Default/Client.vcxproj.filters")

for forbidden in ("CameraCuts.json", "CameraCutDocument", "XMVectorCatmullRom"):
    require(forbidden not in camera_tool + camera_header,
            f"parallel legacy camera runtime leaked into Camera Tool: {forbidden}")

for required in (
    "Stage_CameraDraft",
    "Validate_Draft",
    "currentText != m_strBaselineText",
    "Reserve_UniqueSiblingPath",
    "CREATE_NEW",
    "ERROR_FILE_EXISTS",
    "ERROR_ALREADY_EXISTS",
    "FlushFileBuffers",
    "Parse_Text",
    "FILE_FLAG_DELETE_ON_CLOSE",
    "ReplaceFileW",
    'L".replaced-backup."',
    'L".conflict-recovery."',
    "replacedText != m_strBaselineText",
    "Begin_PresentationOverride",
    "Apply_PresentationPose",
    "End_PresentationOverride",
    "Is_PresentationOverrideOwnedBy",
    "CValtanCinematicCameraController::Sample_Cue",
    "CValtanCinematicCameraController::Apply_CueTracking",
    "CValtanCinematicCameraController::Remove_CueTracking",
    "g_ActorPreviewContext.iLevelIndex != currentLevel",
    "current replicated actor frame",
    "Tracking_Label",
    '"BOSS_FACING"',
    '"PLAYER_BOSS_FRAME"',
    "LookAt Dummy Collider",
    "Capture New Scene",
    "Apply Segment Speed",
    "Prototype_Component_Collider_WorldEntity",
    '"camera.scene.auto."',
    "std::isfinite(desiredMilliseconds)",
    "LookAt Dummy was disabled because",
    "Applied the moving LookAt Dummy",
    "Disable_LookAtDummy",
    "MAX_CAMERA_SHAKE_DURATION_MS",
    "minimumDuration > maximumDuration",
    "Is_ValidAuthoringPose(pose)",
    "MIN_LOOK_AT_DUMMY_RADIUS",
    "MAX_LOOK_AT_DUMMY_RADIUS",
    "Dummy Radius was rejected because it is not finite.",
    "std::isfinite(m_fLookAtDummyRadius)",
):
    require(required in camera_tool, f"Camera Tool contract missing: {required}")

require(camera_tool.count("currentText != m_strBaselineText") == 2,
        "Save must CAS-check exact source bytes before and immediately before replace")
require(camera_tool.count("ReplaceFileW(") == 2,
        "Save must atomically replace with a backup and use the same primitive for rollback")
require("Remove_Temporary(replacedBackup);" in camera_tool and
        "Concurrent source bytes were restored" in camera_tool,
        "Save must verify and recover the exact bytes displaced by atomic replace")
require("Preview pose was rejected; the prior camera pose was restored." in camera_tool,
        "unexpected preview apply failures must return the Tool-owned override")
require("NetworkManager" not in camera_tool and "Send_" not in camera_tool,
        "Camera Tool must not create a Client-local Server replay path")
require("Get_Transform()" not in camera_tool and "Valtan.h" not in camera_tool,
        "BOSS_XZ preview must not sample a local boss GameObject")
require("runtime actor transforms are not sampled by the Tool" not in camera_tool,
        "Camera Tool still advertises the retired base-pose-only preview")
for required in (
    "CAMERA_TOOL_ACTOR_PREVIEW_CONTEXT",
    "Publish_ActorPreviewContext",
    "Clear_ActorPreviewContext",
):
    require(required in camera_header + camera_tool,
            f"typed Camera Tool actor-preview seam missing: {required}")

for required in (
    '"cues"', '"deathCue"', '"PROJECT_AUTHORED"',
    "Is_StablePresentationAssetId(cue.strCueId)",
    "Is_StablePresentationAssetId(deathCue.strCueId)",
    '"BOSS_FACING"', '"PLAYER_BOSS_FRAME"', '"transitionInMs"',
    '"transitionOutMs"',
    '"sceneId"', '"interpolation"', '"CATMULL_ROM"',
    "sceneIds.insert(keyframe.strSceneId).second",
    "cueIds.insert(deathCue.strCueId).second",
    "VALTAN_CINEMATIC_CAMERA_CUE::MAX_TRANSITION_IN_MS",
    "value->Was_FloatingPointToken()",
):
    require(required in camera_document,
            f"v6 serializer/validator contract missing: {required}")

for retired in (
    "skyCues", "VALTAN_CINEMATIC_SKY_CUE", "Resolve_SkyState",
    "VALTAN_CINEMATIC_SKY_LAYER_POLICY", "Ready_ValtanSkyPresentation",
    "Apply_ValtanSkyPresentation", "Reset_ValtanSkyPresentation",
):
    require(retired not in camera_document + camera_controller +
            camera_controller_header + valtan_level,
            f"retired camera-owned sky authority remains: {retired}")

require("'schema','formatVersion','encounterId','provenance','cues','deathCue'" in
        gameplay_publisher and
        "cameraDocument.skyCues" not in gameplay_publisher and
        "$Value.transitionInMs" in gameplay_publisher and
        '"$Context transitionInMs" 0 1000' in gameplay_publisher and
        "$Value.transitionOutMs" in gameplay_publisher and
        '"$Context transitionOutMs" 0 1000' in gameplay_publisher and
        "'sceneId','timeMs','eye','lookAt','fovYDegrees'" in gameplay_publisher and
        "@('LINEAR','CATMULL_ROM')" in gameplay_publisher and
        "$cameraCueIds.Add($deathCueId)" in gameplay_publisher and
        "$deathCue -isnot [pscustomobject]" in gameplay_publisher and
        "Assert-CinematicCameraCueContract" in gameplay_publisher and
        "names an unknown pattern" in gameplay_publisher and
        "names an unknown or ambiguous stage" in gameplay_publisher and
        "duplicates an encounter stage tuple" in gameplay_publisher and
        "formatVersion' 6 6" in gameplay_publisher and
        "@($cameraDocument.cues).Count -gt 32" in gameplay_publisher and
        "$Context easing" in gameplay_publisher and
        "$Context shakeAmplitude" in gameplay_publisher and
        "shake amplitude/duration pair is invalid" in gameplay_publisher and
        "eye and lookAt must differ" in gameplay_publisher,
        "gameplay publisher is not enforcing camera-only formatVersion 6")

require("return Sample_Cue(*m_pActiveCue" in camera_controller,
        "product runtime is not consuming the same public sampler as Camera Tool")
for required in (
    "Resolve_BossFacingPoint",
    "Resolve_PlayerBossFramePoint",
    "Remove_BossFacingPoint",
    "Remove_PlayerBossFramePoint",
    "input.fBossYawDegrees",
    "input.vLocalPlayerPosition",
    "Apply_CueTracking(*m_pActiveCue, input, outPose)",
    "Apply_CueTransition",
    "m_TransitionFromPose = m_LastOutputPose",
    "m_LastOutputPose = outPose",
    "m_iStageIndex == input.iStageIndex - 1u",
    "Sample_BoundedTransition",
    "Begin_ExitTransition",
    "Update_ExitTransition",
    "m_ExitTransitionFromPose = m_LastOutputPose",
    "XMVectorCatmullRom",
    "VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM",
):
    require(required in camera_controller,
            f"dynamic camera frame runtime missing: {required}")
for required in (
    "fBossYawDegrees", "hasLocalPlayerPosition", "vLocalPlayerPosition",
    "static bool_t Apply_CueTracking",
    "static bool_t Remove_CueTracking",
    "static bool_t Sample_BoundedTransition",
    "bool_t Is_ExitTransitionActive() const",
):
    require(required in camera_controller_header,
            f"typed dynamic camera input missing: {required}")
for required in (
    "input.fBossYawDegrees = boss.fYawDegrees",
    "input.vLocalPlayerPosition",
    "input.hasLocalPlayerPosition = true",
    "CCameraTool::Publish_ActorPreviewContext(previewContext)",
    "CCameraTool::Clear_ActorPreviewContext",
    "Update_CinematicCameraExitTransition(fTimeDelta)",
    "m_ValtanCinematicCameraController.Update_ExitTransition",
    "CArenaCameraProfile::LookOffset(m_FollowCameraProfile)",
    "followPose.fFovYDegrees = m_FollowCameraProfile.fovYDegrees",
):
    require(required in valtan_level,
            f"Valtan Arena did not feed dynamic camera input: {required}")

boss_request = editor_previews.index("m_ActionWorkbenches.ValtanBoss()->Consume_CameraToolOpenRequest(cameraRequest)")
open_camera = editor_previews.index("Open_DebugTool(DEBUG_TOOL::CAMERA)", boss_request)
open_cue = editor_previews.index("m_ToolWorkspace.Find_Camera()->Open_Cue(cameraRequest)", open_camera)
require(boss_request < open_camera < open_cue, "Valtan Boss Tool camera request did not reach the camera workspace")
require("m_pCameraTool->On_LevelChanged()" in tool_workspace and
        "m_ToolWorkspace.Find_Camera()->Deactivate()" in tool_lifecycle,
        "camera workspace did not release the camera on level change or tool close")
# 레벨과 월드 연출이 확정한 배우 위치를 도구가 읽고, 마지막 카메라로 HUD를 투영한다.
frame = _cpp_code_mask(cpp_function_body(main_app, "void CMainApp::Update("))
previews = cpp_function_body(editor_previews, "void CDevTool_Manager::Update_AuthoringPreviews(")
camera_update = cpp_function_body(editor_previews, "void CDevTool_Manager::Update_Camera(")
level_presentation = _cpp_code_mask(
    cpp_function_body(resources, "void CClientPresentationResources::Update_Presentation(")
)
require(frame.index("CGameInstance::Get().Update_Engine(fTimeDelta)") <
        frame.index("scene.Update_World(") <
        frame.index("m_FrameHost->Update_AuthoringPreviews(fTimeDelta)") <
        frame.index("m_Levels->Presentation().Update_Presentation(fTimeDelta)") and
        "Update_Camera(dt)" in previews and
        "m_ToolWorkspace.Find_Camera()->Update(fTimeDelta" in camera_update and
        level_presentation.index("Update_CameraEnvironment(dt, Profiles, ui.Is_CharacterSelectionOpen())") <
        level_presentation.index("ui.Update_HUDProjection(dt)"),
        "Camera Tool must sample the updated world before HUD projection")
require("m_hasCameraToolOpenRequest = true" in boss_tool and
        "Open Camera Tool##" in boss_tool,
        "Valtan Boss Tool does not emit the typed camera deep link")

begin_override = camera_runtime.split("bool_t CCamera::Begin_PresentationOverride(", 1)[1].split("bool_t CCamera::Apply_PresentationPose(", 1)[0]
preemption, first_capture = begin_override.split("if (0u == iOwnerId", 1)
require("m_iPresentationOverrideOwnerId = iOwnerId" in preemption and
        "m_ePresentationOverridePriority = ePriority" in preemption and
        "m_PresentationSavedWorld =" not in preemption and
        "m_fPresentationSavedFovy =" not in preemption and
        "m_PresentationSavedWorld = *m_pTransformCom->Get_WorldMatrixPtr()" in first_capture and
        "m_fPresentationSavedFovy = m_fFovy" in first_capture,
        "camera preemption must preserve the pose/FOV captured by the first owner")
require("XMLoadFloat4x4(&m_PresentationSavedWorld)" in camera_runtime and
        "m_fFovy = m_fPresentationSavedFovy" in camera_runtime,
        "the final presentation owner must restore the pose/FOV from before the owner chain")
for required in (
    "AUTHORING_PREVIEW = 10u",
    "REFERENCE_TEST = 20u",
    "SERVER_CINEMATIC = 100u",
):
    require(required in camera_runtime_header,
            f"camera presentation priority contract missing: {required}")
require("SERVER_CINEMATIC" in read("Client/Private/Level_ValtanArena.cpp"),
        "Valtan Server cinematic did not acquire the high-priority camera owner")
require("REFERENCE_TEST" in read("Client/Private/Level_ValtanArena.cpp"),
        "Camera Tool could preempt Valtan reference test state without cleanup")
# 주석에 등장한 API 이름을 호출로 세지 않고 실제 종료 함수 안에서 방향 적용과 해제 순서를 검사한다.
exit_body = _cpp_code_mask(cpp_function_body(
    valtan_level, "bool_t CLevel_ValtanArena::Update_CinematicCameraExitTransition("))
require(exit_body.index("m_ValtanCinematicCameraController.Update_ExitTransition(") <
        exit_body.index("m_pCamera->Apply_PresentationPoseWithUp(") <
        exit_body.index("End_CinematicCameraOverride("),
        "cinematic exit releases ownership before the final follow pose")

for entry in ("CameraTool.h", "CameraTool.cpp"):
    require(entry in project and entry in filters,
            f"Client project/filter registration missing: {entry}")

data = json.loads(read("Data/Encounters/Valtan/ValtanCinematicCamera.json"))
require(data.get("formatVersion") == 6, "camera source is not formatVersion 6")
require(set(data) == {
    "schema", "formatVersion", "encounterId", "provenance",
    "cues", "deathCue",
}, "camera v6 camera-only root shape changed")
require(isinstance(data["deathCue"], dict) and data["deathCue"],
        "existing death cue must be preserved")

all_cues = list(data["cues"]) + [data["deathCue"]]
scene_ids = []
for cue in all_cues:
    require(cue.get("interpolation") in {"LINEAR", "CATMULL_ROM"},
            f"camera cue interpolation is invalid: {cue.get('cueId')}")
    for scene in cue.get("keyframes", []):
        required = {"sceneId", "timeMs", "eye", "lookAt", "fovYDegrees"}
        require(required <= set(scene) <= required | {"up", "cutBefore"},
                f"camera scene shape is invalid: {cue.get('cueId')}")
        if "cutBefore" in scene:
            require(isinstance(scene["cutBefore"], bool), f"invalid camera cut: {scene['sceneId']}")
        if "up" in scene:
            up = scene["up"]
            require(isinstance(up, list) and len(up) == 3, f"invalid camera up vector: {scene['sceneId']}")
            direction = [look - eye for look, eye in zip(scene["lookAt"], scene["eye"], strict=True)]
            cross = [up[(i+1) % 3] * direction[(i+2) % 3] - up[(i+2) % 3] * direction[(i+1) % 3]
                     for i in range(3)]
            require(sum(component ** 2 for component in cross) > 0.000001,
                    f"camera up is parallel to its view: {scene['sceneId']}")
        scene_ids.append(scene["sceneId"])
require(len(scene_ids) == len(set(scene_ids)),
        "camera scene IDs must be stable and globally unique")

cues = {row["cueId"]: row for row in data["cues"]}
entrance_shots = (
    ("camera.valtan.entrance.establish", "ESTABLISH", 8600),
    ("camera.valtan.entrance.arena-reveal", "ARENA_REVEAL", 5800),
    ("camera.valtan.entrance.hero-handoff", "HERO_HANDOFF", 10308),
)
wall_break_shots = (
    ("camera.valtan.arena-break-109.wide-reveal", "WIDE_REVEAL", 2300),
    ("camera.valtan.arena-break-109.recovery", "RECOVERY", 2700),
)
roar_shots = (
    ("camera.valtan.source.wall-break.step-04", "STEP_04", 2800),
    ("camera.valtan.source.wall-break.step-05", "STEP_05", 2200),
)
# Map Tool에서 복원한 절대월드 컷의 마지막 키는 그 구간의 서버 카메라 시각에서 끝난다.
for pattern, shots in (
    ("VALTAN_ENTRANCE_CINEMATIC", entrance_shots),
    ("VALTAN_ARENA_BREAK_109", wall_break_shots),
    ("VALTAN_SIX_PIZZA_106", roar_shots),
):
    for cue_id, stage_id, duration in shots:
        cue = cues[cue_id]
        require(cue["patternId"] == pattern and cue["stageId"] == stage_id and
                cue.get("trackingMode", "WORLD") == "WORLD" and
                cue.get("transitionInMs", 0) == cue.get("transitionOutMs", 0) == 0 and
                cue["durationMs"] == duration == cue["keyframes"][-1]["timeMs"] and
                cue["keyframes"][0]["timeMs"] == 0 and
                cue["interpolation"] == cue["easing"] == "LINEAR",
                f"source camera stage, world pose or clock differs: {cue_id}")
require({cue["cueId"] for cue in all_cues if cue.get("patternId") == "VALTAN_SIX_PIZZA_106"}
        == {cue_id for cue_id, _, _ in roar_shots},
        "six-pizza camera cues must belong to the two restored roar shots")

presentation = json.loads(read("Data/Valtan/Valtan.presentation.json"))
gameplay = json.loads(read("Data/Valtan/Valtan.gameplay.json"))
scripted_sequence = gameplay["decisionModel"]["scriptedSequence"]
product_sequence = json.loads(read(
    "Data/Encounters/Valtan/ValtanPatternRotations.json"))["scriptedSequence"]
require(
    {"sequenceId", "mode", "interStepPursuitMs", "patternIds", "entranceCinematicPatternId"} <= set(scripted_sequence) and
    scripted_sequence["entranceCinematicPatternId"] == "VALTAN_ENTRANCE_CINEMATIC" and
    product_sequence == scripted_sequence,
    "generated Server sequence must equal the canonical gameplay sequence",
)
entrance_gameplay = next(
    row for row in gameplay["patterns"]
    if row["patternId"] == "VALTAN_ENTRANCE_CINEMATIC"
)
require(
    entrance_gameplay["invulnerableWhileRunning"] is True and
    [row["durationMs"] for row in entrance_gameplay["stages"]] ==
    [8600, 5800, 10308] and
    all(row["hit"]["shape"]["kind"] == "NONE"
        for row in entrance_gameplay["stages"]) and
    sum(row["durationMs"] for row in entrance_gameplay["stages"]) == 24708,
    "Valtan entrance Server gate is not an invulnerable, non-damaging 24.708s sequence",
)
entrance_presentation = next(
    row for row in presentation["patterns"]
    if row["patternId"] == "VALTAN_ENTRANCE_CINEMATIC"
)
entrance_invocations = [
    stage["cameraInvocations"][0]
    for stage in entrance_presentation["stages"]
]
require(
    [(row["cameraCueId"], row["durationMs"]) for row in entrance_invocations] ==
    [(cue_id, duration) for cue_id, _, duration in entrance_shots] and
    all(row["trigger"] == "ENTER" and row["startOffsetMs"] == 0 and
        row["durationPolicy"] == "EXPLICIT" and row["durationMs"] == stage["durationMs"]
        for row, stage in zip(entrance_invocations, entrance_gameplay["stages"], strict=True)),
    "Valtan entrance camera invocation and final handoff wall do not close exactly",
)

raid_bgm_body = cpp_function_body(valtan_cues, "void CValtan::Update_RaidBgm(")
require(
    'constexpr const char_t* VALTAN_CINEMATIC_ENTRANCE_PATTERN_ID' in
    valtan_patterns and
    '"VALTAN_ENTRANCE_CINEMATIC";' in valtan_patterns and
    'constexpr const char_t* VALTAN_ENTRANCE_PATTERN_ID' in valtan_patterns and
    '"VALTAN_ENTRANCE_WHIRLWIND";' in valtan_patterns,
    "Valtan BGM must distinguish the camera-only entrance from the whirlwind entrance",
)

cinematic_check = "if (isCinematicEntrancePattern)"
entrance_check = "if (isEntrancePattern)"
late_join_check = "if (RAID_BGM_STATE::NONE == m_eRaidBgmState"
require(
    cinematic_check in raid_bgm_body and
    entrance_check in raid_bgm_body and
    late_join_check in raid_bgm_body,
    "Valtan BGM must retain cinematic, entrance, and late-join branches",
)

cinematic_begin = raid_bgm_body.index(cinematic_check)
entrance_begin = raid_bgm_body.index(entrance_check, cinematic_begin)
late_join_begin = raid_bgm_body.index(late_join_check, entrance_begin)
require(
    cinematic_begin < entrance_begin < late_join_begin,
    "The camera-only entrance must return before whirlwind and late-join handling",
)

cinematic_branch = raid_bgm_body[cinematic_begin:entrance_begin]
require(
    "return;" in cinematic_branch and
    "Transition_RaidBgm(RAID_BGM_STATE::M05_INTRO);" in cinematic_branch and
    "m_hasObservedEntrancePattern" not in cinematic_branch,
    "VALTAN_ENTRANCE_CINEMATIC starts the source Matinee53 M05 without marking whirlwind completion",
)

entrance_branch = raid_bgm_body[entrance_begin:late_join_begin]
require(
    "m_hasObservedEntrancePattern = true;" in entrance_branch and
    "Transition_RaidBgm(RAID_BGM_STATE::M05_INTRO);" in entrance_branch and
    "return;" in entrance_branch,
    "Only VALTAN_ENTRANCE_WHIRLWIND may mark the entrance and start M05",
)

post_late_join_check = "if (RAID_BGM_STATE::M05_INTRO == m_eRaidBgmState"
post_late_join_begin = raid_bgm_body.index(post_late_join_check, late_join_begin)
late_join_branch = raid_bgm_body[late_join_begin:post_late_join_begin]
require(
    "WORLD_ENTITY_ACTION::IDLE != action" in late_join_branch and
    "m_hasObservedEntrancePattern = false;" in late_join_branch and
    "Transition_RaidBgm(RAID_BGM_STATE::M06_PHASE_ONE);" in late_join_branch,
    "A non-idle first normal snapshot must keep late-join semantics and enter M06",
)

post_entrance_branch = raid_bgm_body[post_late_join_begin:]
require(
    "m_hasObservedEntrancePattern" in post_entrance_branch and
    "Transition_RaidBgm(RAID_BGM_STATE::M06_PHASE_ONE);" in
    post_entrance_branch,
    "The first normal snapshot after M05 must advance the sequence to M06",
)
six_pizza = next(row for row in presentation["patterns"]
                 if row["patternId"] == "VALTAN_SIX_PIZZA_106")
landing = next(row for row in six_pizza["stages"]
               if row["stageId"] == "STEP_03")
require(landing["actionId"] ==
        "valtan.sequence.center-six-pizza-charge.step-03",
        "six-pizza landing action tuple drifted")
require([(stage["stageId"], row["cameraCueId"], row["durationMs"])
         for stage in six_pizza["stages"] for row in stage["cameraInvocations"]] ==
        [(stage_id, cue_id, duration) for cue_id, stage_id, duration in roar_shots],
        "six-pizza must play the restored roar cues only on STEP_04 and STEP_05")

overlay = json.loads(read(
    "Tools/LevelPlacementExtractor/heartrb_valtan_core_overlay.json"))
runtime_profiles = json.loads(read(
    "Tools/LevelPlacementExtractor/heartrb_environment_runtime.json"))
chaos_prefix = "VALTAN_PHASE_CHAOS_"
require(not any(row["assetId"].startswith(chaos_prefix)
                for row in overlay["assets"] + overlay["placements"]),
        "retired ChaosGate map proxy remains in the authoring manifest")
require(not any(row["assetId"].startswith(chaos_prefix)
                for row in runtime_profiles["profiles"]),
        "retired ChaosGate map proxy profile remains in the runtime manifest")
debug_rows = [row for row in overlay["placements"]
              if row["sourceLevel"] ==
              "DEBUG_REFERENCE_VALTAN_PHASE_SPACEHOLE"]
require(len(debug_rows) == 3 and
        all(row["transformSource"] == "overlay" and
            row["sourcePlacementId"].startswith("debug-reference:")
            for row in debug_rows),
        "Debug reference camera SpaceHole proxies are not exactly segregated")

for relative in (
    "Data/Maps/Imported/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.mapplacements",
    "Data/Maps/Authoring/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.mapplacements",
    "Client/Bin/DataFiles/Map/LV_LUT_HEARTRB_ED.mapplacements",
):
    placements = read(relative)
    require(chaos_prefix not in placements,
            f"retired Product ChaosGate proxy placement remains: {relative}")
    require(placements.count("DEBUG_REFERENCE_VALTAN_PHASE_SPACEHOLE") == 3,
            f"Debug reference SpaceHole placement identity drifted: {relative}")

for directory in ("Data/Maps/Imported/LV_LUT_HEARTRB_ED", "Client/Bin/DataFiles/Map"):
    manifest = read(f"{directory}/LV_LUT_HEARTRB_ED.mapset").splitlines()
    rows = [shlex.split(line) for line in manifest[1:] if line.strip()]
    require(len(rows) == int(shlex.split(manifest[0])[-1]),
            f"camera proxy map shard list is incomplete: {directory}")
    reference_count = 0
    for _, catalog, _, _, _ in rows:
        assets = read(f"{directory}/{catalog}")
        require(chaos_prefix not in assets,
                f"retired Product ChaosGate proxy asset remains: {catalog}")
        reference_count += assets.count('"debug-reference-phase-proxy"')
    require(reference_count == 3,
            f"Debug reference SpaceHole asset classification drifted: {directory}")

# The explicit gameplay handoff commits the final moving-follow pose; ordinary End still restores.
handoff = camera_runtime.split("bool_t CCamera::End_PresentationOverrideToPose(", 1)[1].split("void CCamera::Update_PipeLine()", 1)[0]
require(handoff.index("Apply_PresentationPose") < handoff.index("m_PresentationSavedWorld =") < handoff.index("End_PresentationOverride(iOwnerId)"),
        "explicit handoff must validate/apply before committing and releasing")
require("easing == VALTAN_CINEMATIC_CAMERA_EASING::LINEAR" in camera_controller and "durationMs > MAX_BOUNDED_TRANSITION_MS" in camera_controller,
        "Area Camera needs bounded linear entry/return up to 10 seconds")

print("test_valtan_camera_tool_contract: PASS")
