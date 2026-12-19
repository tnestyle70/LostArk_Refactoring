#include "imgui.h"
#include "Client_StdDefines.h"
#include "UIInputRouter.h"
#include "ProfilerTool.h"
#include "RenderingBenchmark.h"
#include "GameInstance.h"
#include "Level_Bern.h"
#include "Engine_RenderTypes.h"
#include "ClientWindowDisplay.h"
#include "UserSettingsDocument.h"
#include <cstring>
#include <dxgi.h>
#include <cctype>
#include <cstdio>

NS_BEGIN(Client::ProfilerCatalog)
// SCOPE_CATALOG: kept in sync with actual CProfilerScope/GpuScope call sites.
constexpr const char* CPU_SCOPE_CATALOG[] = {
	"Render.SSGI",
	"Render.SSGI.GatherHalf",
	"Render.SSGI.ResolveHalf",
	"Render.SSR",
	"Render.ScreenSpaceLighting",
	"Render.ScreenSpaceLighting.Copy",
	"Profiler.Memory.Sample",
	"Profiler.Comparison.RowsBuild",
	"Profiler.Comparison.FrameSnapshot",
	"Profiler.Comparison.FramePair",
	"Animation.Blend",
	"Animation.Bones.Combine",
	"Animation.Channels.Sample",
	"Animation.Channels.Update",
	"Animation.History.DebugVerify",
	"Animation.History.Sample",
	"Animation.Play",
	"Animation.SkinPalette.Bind",
	"Animation.SkinPalette.Build",
	"Animation.Transition.Build",
	"Catalog.PlayerSkills.Initialize",
	"Character.EffectCues.Admit",
	"Character.FaceMorph.Admit",
	"Character.FaceSliders.Admit",
	"Character.Initialize",
	"Character.SkillBindings.Admit",
	"CharacterAssets.Authoring.Capture",
	"CharacterAssets.Authoring.Prepare",
	"CharacterAssets.Commit",
	"CharacterAssets.FaceMorph.Prepare",
	"CharacterAssets.LevelTransition.Drain",
	"CharacterAssets.Prepare.Worker",
	"CharacterAssets.Retire.Worker",
	"Client.Render",
	"Client.Update",
	"Effect.Decal.Render",
	"Effect.FollowAnchors.Update",
	"Effect.LevelPresentation.VisibleUpdate",
	"Effect.Material.Bind",
	"Effect.Mesh.BindAndDraw",
	"Effect.Mesh.DrawSubmission",
	"Effect.Mesh.InstanceBuild",
	"Effect.Mesh.InstanceUpload",
	"Effect.Mesh.Render",
	"Effect.Occurrence.LateUpdate",
	"Effect.Occurrence.Render",
	"Effect.Occurrence.Update",
	"Effect.Particle.Render",
	"Effect.Particle.Spawn",
	"Effect.Particle.Update",
	"Effect.Playback.FixedStep",
	"Effect.Playback.FrameRebuild",
	"Effect.Playback.HistoryUpdate",
	"Effect.Playback.Update",
	"Effect.Prepare.Commit",
	"Effect.Prepare.Document",
	"Effect.Prepare.Metadata",
	"Effect.Prepare.Renderer",
	"Effect.Prepare.WorkerTarget",
	"Effect.Prewarm.Advance",
	"Effect.ProductGroups.Update",
	"Effect.Rect.Render",
	"Effect.Service.Update",
	"Effect.Spawn.Commit",
	"Effect.Spawn.CommitWorldRoots",
	"Effect.Sprite.DepthSort",
	"Effect.Sprite.DrawSubmission",
	"Effect.Sprite.InstanceBuild",
	"Effect.Sprite.InstanceUpload",
	"Effect.Trail.Render",
	"Effect.TrailAfterimage.Simulate",
	"EffectSequencer.LaneLayout",
	"EffectSequencer.Render",
	"EffectTool.AllEffects.Character",
	"EffectTool.AllEffects.Valtan",
	"EffectTool.CompositionResourcesWindow",
	"EffectTool.DataFilesBrowser",
	"EffectTool.SequencerWindow",
	"EffectTool.Valtan.LinkedSources",
	"EffectTool.Valtan.PlaybackMetadata",
	"EffectTool.Valtan.SavedSources",
	"EffectTool.AllEffectsWindow",
	"EffectTool.ArtistF.MaterialPreparation",
	"EffectTool.ArtistF.SourcePreparation",
	"EffectTool.AuthoringWindow",
	"EffectTool.DataFilesWindow",
	"EffectTool.DetailWindow",
	"EffectTool.DocumentLoad",
	"EffectTool.DocumentLoad.CanonicalBaseline",
	"EffectTool.DocumentLoad.Parse",
	"EffectTool.DocumentLoad.ValidateDrawable",
	"EffectTool.InitialIndexStep",
	"EffectTool.ModelViewWindow",
	"EffectTool.Render",
	"EffectTool.ResourceGrid",
	"EffectTool.ThumbnailTrim",
	"EffectTool.UnifiedEffectTree",
	"EffectTool.UnifiedFamilyRows",
	"EffectToolV2.AuthoringWorkspace",
	"EffectToolV2.ResourceScanStep",
	"EffectToolV2.ResourceFilter",
	"EffectToolV2.ResourceBrowser",
	"EffectToolV2.ThumbnailLoad",
	"EffectToolV2.DocumentPanel",
	"Engine.Camera.Update",
	"Engine.Input.Update",
	"Engine.LateUpdate",
	"Engine.LevelUpdate",
	"Engine.ObjectUpdate",
	"Engine.Physics",
	"Engine.PostPhysicsUpdate",
	"Engine.PriorityUpdate",
	"Engine.Sound.Update",
	"ImGui.Composition.Details",
	"ImGui.Composition.PatternTree",
	"ImGui.Composition.PatternTree.Rebuild",
	"ImGui.Composition.Patterns",
	"ImGui.Composition.PresentationIndex.Rebuild",
	"ImGui.Composition.PresentationResources",
	"ImGui.Composition.Resources",
	"ImGui.Composition.Resources.Filter",
	"ImGui.Composition.Resources.Tree.Draw",
	"ImGui.Composition.Resources.Tree.Rebuild",
	"ImGui.Composition.Timeline",
	"ImGui.Composition.Timeline.Draw",
	"ImGui.Composition.Timeline.Layout",
	"ImGui.Composition.Toolbar",
	"Kouku.Presentation.BundleSample",
	"Kouku.Presentation.EncounterVisuals",
	"Kouku.Presentation.FrameLights",
	"Kouku.Presentation.PreviewPreparation",
	"Kouku.Presentation.SharedPresentation",
	"Kouku.Presentation.Update",
	"ImGui.BackendSubmit",
	"ImGui.BuildAndSubmit",
	"ImGui.DX11.BackupState",
	"ImGui.DX11.DeviceObjects",
	"ImGui.DX11.DrawSubmission",
	"ImGui.DX11.GrowBuffers",
	"ImGui.DX11.MapBuffers",
	"ImGui.DX11.RestoreState",
	"ImGui.DX11.SetupState",
	"ImGui.DX11.TextureUpdate",
	"ImGui.DX11.UploadBuffers",
	"ImGui.DeveloperTools",
	"ImGui.FinalizeDrawData",
	"ImGui.Hub.Build",
	"ImGui.Hub.CameraAndPlayer",
	"ImGui.Hub.FollowCamera",
	"ImGui.Hub.KoukuArena",
	"ImGui.Hub.KoukuCompletePlay",
	"ImGui.Hub.KoukuUIPreview",
	"ImGui.Hub.LevelNavigation",
	"ImGui.Hub.SequenceViewer.Build",
	"ImGui.Hub.SequenceViewer.Refresh",
	"ImGui.Hub.SequenceViewer.Update",
	"ImGui.Hub.ServerArena",
	"ImGui.Hub.ValtanCompletePlay",
	"ImGui.NewFrame",
	"ImGui.NewFrame.Core",
	"ImGui.NewFrame.DX11",
	"ImGui.NewFrame.Win32",
	"ImGui.PlatformRender",
	"ImGui.PlatformUpdate",
	"ImGui.PlatformViewport.Present",
	"ImGui.PlatformViewport.Render",
	"ImGui.ProfilerDetails",
	"ImGui.ProfilerOverlay",
	"ImGui.RenderDrawData",
	"ImGui.Tool.Animation.Build",
	"ImGui.Tool.Animation.Update",
	"ImGui.Tool.Balance.Build",
	"ImGui.Tool.Balance.Update_ServerRuntimeSetPublishJob",
	"ImGui.Tool.Balance.Update_ValtanSaveJob",
	"ImGui.Tool.Camera.Build",
	"ImGui.Tool.Camera.Update",
	"UI.Runtime.Chat.Update",
	"ImGui.Tool.Composition.Build",
	"ImGui.Tool.CompositionProfiler.Build",
	"ImGui.Tool.EffectV1.Build",
	"ImGui.Tool.EffectV1.Update",
	"ImGui.Tool.EffectV1.Update_AuthoringWorkspace",
	"ImGui.Tool.EffectV2.Build",
	"ImGui.Tool.EffectV2.Update_AuthoringWorkspace",
	"ImGui.Tool.Equipment.Build",
	"ImGui.Tool.HUDLayout.Build",
	"ImGui.Tool.KoukuBoss.Build",
	"ImGui.Tool.Map.Build",
	"ImGui.Tool.Map.Update",
	"ImGui.Tool.Open",
	"UI.Runtime.Party.Update",
	"ImGui.Tool.Rendering.Build",
	"ImGui.Tool.SequenceBenchmark.Build",
	"ImGui.Tool.ValtanBoss.Build",
	"ImGui.Tool.ValtanBoss.Render_LogicPatternWindow",
	"ImGui.Tool.ValtanBoss.Update",
	"ImGui.Tool.ValtanComposition.Update_SaveState",
	"ImGui.Tool.WorldObjects.Build",
	"ImGui.Tool.WorldObjects.Update",
	"Level.Kouku.Camera.Create",
	"Level.Kouku.CameraShots.Load",
	"Level.Kouku.Controller.Prepare",
	"Level.Kouku.DebugTriggers.Load",
	"Level.Kouku.DeployCommit",
	"Level.Kouku.InitialVisibility",
	"Level.Kouku.Initialize",
	"Level.Kouku.MapLights.Load",
	"Level.Kouku.MapPlacementCommit",
	"Level.Kouku.Replication.Initialize",
	"Level.Kouku.SelfMotion.Load",
	"Level.Kouku.StageMarkers.Load",
	"Level.Kouku.UI.Create",
	"Level.Kouku.WorldSequence.Load",
	"Loader.EffectPreparation",
	"Loader.LevelLoad",
	"MainApp.DebugTools.Update",
	"MainApp.Engine.Update",
	"MainApp.InputAndUI.Update",
	"MainApp.LevelAndEnvironment.Update",
	"MainApp.Presentation.Prepare",
	"Map.Batch.BindAndDraw",
	"Map.Batch.CullAndPack",
	"Map.Batch.InstanceUpload",
	"Map.Batch.ShadowPrepare",
	"Map.Batch.ShadowUpload",
	"Map.Batch.Visibility",
	"Model.Load.Animations",
	"Model.Load.Binary",
	"Model.Load.Bones",
	"Model.Load.Decode",
	"Model.Load.Materials",
	"Model.Load.MaterialWorker",
	"Model.Load.MaterialJoin",
	"Model.Load.Meshes",
	"Texture.Cache.Lookup",
	"Texture.Cache.SameKeyWait",
	"Texture.Load.FileAndUpload",
	"Navigation.AStar",
	"Navigation.FindPath",
	"Navigation.Follow",
	"Navigation.Request",
	"Navigation.RoundCorners",
	"Navigation.Simplify",
	"Network.DrainAndDispatch",
	"Network.PlayerAssets.Advance",
	"Network.PlayerPresentation.CommitSpawn",
	"Network.PlayerPresentation.Replace",
	"Picking.CopyPixel",
	"Picking.MapWait",
	"Picking.ReadPixel",
	"Picking.Readback",
	"Profiler.Capture.Snapshot",
	"Profiler.Panel.Refresh",
	"Map.Batch.Material.Bind",
	"Map.Batch.Pass.Apply",
	"Map.Batch.Mesh.Submit",
	"Mesh.Instanced.Validate",
	"Mesh.Instanced.LOD",
	"Mesh.Instanced.BindIA",
	"Mesh.Instanced.Draw",
	"Mesh.Instanced.Stats",
	"Map.Shadow.Material.Bind",
	"Map.Shadow.Pass.Apply",
	"Map.Shadow.Mesh.Submit",
	"Effect.Particle.Update.Worker",
	"Effect.Particle.Update.Join",
	"Render.BeginFrame",
	"Render.Blend",
	"Render.Bloom",
	"Render.BossShowcase",
	"Render.Combined",
	"Render.Debug",
	"Render.DisplayOverlays",
	"Render.Draw",
	"Render.Final",
	"Render.Lights",
	"Render.Lights.WorldReceivers",
	"Render.Lights.CharacterReceivers",
	"Render.Lights.StageAndSubmit",
	"Render.Lights.UploadAndDraw",
	"Render.NonBlend",
	"Render.NonLight",
	"Render.Portraits",
	"Render.Present",
	"Render.Priority",
	"Render.FinalCameraSubmission",
	"Render.Picking",
	"Render.SSAO",
	"Render.SceneColorSnapshot",
	"Render.SceneHDR",
	"Render.ScreenPosts",
	"Render.Shadow",
	"Render.Shadow.CacheAdmission",
	"Render.Shadow.CacheCopy",
	"Render.Shadow.StaticBuild",
	"Render.Shadow.Dynamic",
	"Render.SubmitFrameProviders",
	"Render.UI",
	"Render.UIText",
	"Render.World",
	"Replication.Update",
	"Shader.BuildBindings",
	"Shader.CreateEffect",
	"Shader.CreateInputLayouts",
	"Shader.Load",
	"Shader.ReadBytecode",
	"Tool.Composition.ReloadCanonical",
	"Tool.Composition.SaveReload",
	"Tool.ValtanBossTool.ReloadCanonicalGraph",
	"UI.Runtime.BossHealthBar.Update",
	"UI.Runtime.BossImmuneGauge.Update",
	"UI.Runtime.CharacterSelectWindow.Update",
	"UI.Runtime.ChargeGauge.Update",
	"UI.Runtime.CombatHUD.Update",
	"UI.Runtime.EstherGauge.Update",
	"UI.Runtime.ItemQuickSlots.Update",
	"UI.Runtime.ItemUpgrade.Update",
	"UI.Runtime.LanceMasterIdentityGauge.Update",
	"UI.Runtime.LobbyButtons.Update",
	"UI.Runtime.Minimap.Update",
	"UI.Runtime.PlayerHealthManaBar.Update",
	"UI.Runtime.QuickSlotFlash.Update",
	"UI.Runtime.SkillCooldowns.Update",
	"UI.Runtime.SkillIcons.Update",
	"WorldSequence.CollectLoadTargets",
	"WorldSequence.CommitPrepared",
	"WorldSequence.Document.Load",
	"WorldSequence.Document.Parse",
	"WorldSequence.Document.Validate",
	"WorldSequence.PrepareArea",
};
constexpr const char* GPU_SCOPE_CATALOG[] = {
	"Render.SSGI",
	"Render.SSGI.GatherHalf",
	"Render.SSGI.ResolveHalf",
	"Render.SSR",
	"Render.ScreenSpaceLighting.Copy",
	"ImGui.BackendSubmit",
	"ImGui.PlatformViewport.Present",
	"ImGui.PlatformViewport.Render",
	"ImGui.RenderDrawData",
	"Picking.CopyPixel",
	"Render.BeginFrame",
	"Render.Blend",
	"Render.Bloom",
	"Render.BossShowcase",
	"Render.Combined",
	"Render.Debug",
	"Render.DisplayOverlays",
	"Render.Draw",
	"Render.Final",
	"Render.Lights",
	"Render.Lights.WorldReceivers",
	"Render.Lights.CharacterReceivers",
	"Render.NonBlend",
	"Render.NonLight",
	"Render.Portraits",
	"Render.Priority",
	"Render.FinalCameraSubmission",
	"Render.Picking",
	"Render.SSAO",
	"Render.SceneColorCopy",
	"Render.SceneHDR",
	"Render.ScreenPosts",
	"Render.Shadow",
	"Render.Shadow.CacheCopy",
	"Render.Shadow.StaticBuild",
	"Render.Shadow.Dynamic",
	"Render.UI",
	"Render.UIText",
};
constexpr const char* COUNTER_LABELS[] = {
	"계측된 Engine draw 호출",
	"인스턴싱 draw 호출",
	"인스턴싱 제출 인스턴스",
	"제출 인덱스 (인스턴스 반영)",
	"렌더 큐: 우선",
	"렌더 큐: 그림자",
	"렌더 큐: 불투명",
	"렌더 큐: 투명",
	"맵 배치 레코드",
	"맵 가시 인스턴스",
	"맵 배치 묶음",
	"맵 개별 오브젝트",
	"텍스처 요청",
	"텍스처 경로 캐시 적중",
	"텍스처 내용 캐시 적중",
	"새 텍스처 SRV 생성 성공",
	"텍스처 GPU 추정 바이트",
	"클라이언트 경로 탐색 요청",
	"클라이언트 탐색 노드",
	"클라이언트 경로 탐색 시간 (us)",
	"클라이언트 경로 셀",
	"장면 색 복사",
	"장면 색 복사 바이트 (원본 크기)",
	"ImGui draw 목록",
	"ImGui 정점",
	"ImGui 인덱스",
	"ImGui draw 명령",
	"ImGui 실제 draw 호출",
	"ImGui 콜백",
	"ImGui 렌더 창",
	"ImGui 활성 창",
	"ImGui 외부 뷰포트",
	"ImGui 정점 업로드 바이트",
	"ImGui 인덱스 업로드 바이트",
	"ImGui 상수 업로드 바이트",
	"ImGui 텍스처 업로드 바이트",
	"ImGui 버퍼 확장",
	"ImGui 텍스처 생성",
	"ImGui 텍스처 갱신",
	"ImGui 장치 객체 생성",
	"ImGui 버퍼 Map 실패",
	"피킹 GPU 읽기",
	"피킹 읽기 바이트",
	"간접 draw 호출",
	"간접 인덱스 (LOD0 상한)",
	"그림자 캐시 적중",
	"그림자 캐시 실패",
	"정적 그림자 제출 후보",
	"동적 그림자 제출 후보",
	"맵 컬링 후보",
	"맵 컬링 통과",
	"맵 LOD0 draw",
	"맵 LOD1 draw",
	"맵 LOD2+ draw",
	"맵 원본 LOD0 인덱스",
	"맵 선택 LOD 제출 인덱스",
	"광원 제출 레코드 (수광 패스별 중복)",
	"광원 draw 호출",
	"광원 레코드 업로드 바이트",
	"생성 LOD가 있는 맵 draw",
	"로컬 광원 컬링 후보",
	"로컬 광원 컬링 제외",
	"이펙트 bounds 후보",
	"이펙트 bounds 컬링 제외",
	"트리거 마커 표본 시도",
	"트리거 진입 이력 요청",
	"주변 이펙트 정지",
	"주변 이펙트 진행",
	"ImGui Present 시도",
	"ImGui Present 지연 (busy)",
	"ImGui Present 실패",
	"ImGui Present 가림",
	"맵 가시성 캐시 적중",
	"맵 가시성 재계산",
	"빈 맵 배치 렌더",
	"가시 맵 배치 렌더",
	"맵 배치 bounds 제외",
	"맵 인스턴스 업로드 바이트",
	"저작 숨김 NPC 갱신",
	"bounds 무효화 주변 이펙트 갱신",
	"NPC 컬링 후보",
	"NPC 컬링 제외",
	"NPC 지연 pose 평가",
	"메시 제출 호출",
	"메시 인스턴스 제출",
	"메시 인덱스 제출",
	"고유 CMesh 객체",
	"고유 메시 계측 누락",
	"주변 이펙트 시간 제한 적용",
	"주변 이펙트 제외 시간 합계 (effect-us, CPU 시간 아님)",
	"주변 이펙트 fixed-step 합계",
	"주변 이펙트 단일 갱신 최대 fixed-step",
	"맵 공간 묶음 수",
	"맵 공간 묶음 근거리 제출",
	"맵 공간 묶음 원거리 제출",
	"맵 공간 묶음 원본 제출 수",
	"맵 공간 묶음 제출 인덱스",
	"맵 공간 묶음 원본 인덱스",
	"맵 공간 묶음 GPU 버퍼 바이트",
	"맵 공간 묶음 무효화",
	"맵 공간 묶음 활성 수",
	"맵 공간 묶음 HLOD 활성 수",
	"동일 모델 결합 전 source draw",
	"동일 모델 결합 draw",
	"조명 bank 결합 전 source draw",
	"조명 bank 결합 draw",
	"가림 검사 후보 배치",
	"가림 검사 실행 배치",
	"가림 제외 배치",
	"가림 제외 mesh 제출 (인스턴싱 결합 전)",
	"가림 제외 인덱스",
	"가림 깊이 생성 배치",
	"가림 깊이 래스터 삼각형",
	"거리 검사 인스턴스",
	"거리 제외 인스턴스",
	"거리 제외 원본 인덱스",
	"동일 카메라·정적 배치 가림 결과 재사용",
	"맵 CPU 준비 batch",
	"맵 CPU 큰 작업 묶음",
	"맵 CPU caller 완료 작업",
	"맵 CPU worker 완료 작업",
	"맵 CPU 보조 callback 제출",
	"공유 대상 애니메이션 샘플 요청",
	"애니메이션 샘플 캐시 재사용",
	"파티클 root 역행렬 요청",
	"파티클 root 역행렬 캐시 재사용",
	"파티클 CPU caller 완료 작업",
	"파티클 CPU worker 완료 작업",
	"파티클 CPU 보조 callback 제출",
	"저폴리 컷신 소유권 (0/1)",
	"저폴리 패키지 미지원 배치 (보유량)",
	"저폴리 준비 대상 배치 (보유량)",
	"저폴리 준비 성공 배치 (보유량)",
	"저폴리 준비 계약 거절 배치 (보유량)",
	"저폴리 준비 오류 배치 (보유량)",
	"저폴리 index·staging 보고 오류 (보유량)",
	"저폴리 최종 카메라 검사 배치",
	"저폴리 이전 제출 실패로 비활성화된 배치",
	"저폴리 카메라 없음 배치",
	"저폴리 mesh LOD OFF 배치",
	"저폴리 환경 대체 모드 배치",
	"저폴리 원본 재질 OFF 배치",
	"저폴리 FINAL 이외 재질 보기 배치",
	"저폴리 MapPBR 활성 배치",
	"저폴리 재질 바인딩 수집 배치",
	"저폴리 frustum 진단·우회 배치",
	"저폴리 투영 카메라 계약 오류 배치",
	"저폴리 검사 대상 인스턴스",
	"저폴리 원본 표시·suppression 탈락 인스턴스",
	"저폴리 표면 거리 탈락 인스턴스",
	"저폴리 near-plane·반경 탈락 인스턴스",
	"저폴리 화면 직경 탈락 인스턴스",
	"저폴리 frustum 탈락 인스턴스",
	"저폴리 기하 조건 통과 인스턴스",
	"저폴리 IB·shader 사전 준비 실패 배치",
	"저폴리 원본 색상 제출 대체 선택 인스턴스",
	"저폴리 실제 DrawIndexed 제출",
	"저폴리 실제 제출 인덱스",
	"저폴리 실제 제출 단계 실패",
	"저폴리 실패 뒤 원본 LOD0 실제 제출",
	"저폴리 실패 뒤 원본 LOD0 제출 인덱스",
};
static_assert(std::size(COUNTER_LABELS) == static_cast<size_t>(Engine::EProfilerCounter::Count));
NS_END

using Client::ProfilerCatalog::CPU_SCOPE_CATALOG;
using Client::ProfilerCatalog::GPU_SCOPE_CATALOG;
using Client::ProfilerCatalog::COUNTER_LABELS;

const int Client::CProfilerTool::TABLE_FLAGS = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
											   ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
											   ImGuiTableFlags_SizingStretchProp;

NS_BEGIN(Client)
CProfilerTool::CProfilerTool(ID3D11Device* device)
{
	// 판단 1. device의 멤버 GetCreationFlags에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!device)
	{
		return;
	}

	m_CaptureContext.DeviceCreationFlags = device->GetCreationFlags();
	Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
	Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
	DXGI_ADAPTER_DESC desc{};

	if (FAILED(device->QueryInterface(IID_PPV_ARGS(dxgiDevice.GetAddressOf()))) ||
		FAILED(dxgiDevice->GetAdapter(adapter.GetAddressOf())) || FAILED(adapter->GetDesc(&desc)))
	{
		return;
	}

	const int bytes = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);

	if (bytes > 1)
	{
		string text(static_cast<size_t>(bytes), '\0');

		WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, text.data(), bytes, nullptr, nullptr);
		text.pop_back();
		m_CaptureContext.Adapter = std::move(text);
	}
}

// D3D 장치가 있을 때만 캡처 환경의 장치 생성 플래그와 어댑터 설명을 진단용으로 수집한다.
// 생성 위치 · CDevTool_Manager::Open_Profiler(DevToolWindows.cpp)에서 이 형식의 소유 객체를 생성한다.
bool CProfilerTool::Consume_ToggleShortcut(bool focused, bool& wasDown)
{
	const auto& input = CUIInputRouter::Get();

	const bool down = focused && input.Is_ShortcutKeyDown(VK_F7);
	const bool toggle = down && !wasDown && !ImGui::GetIO().WantTextInput && !input.Is_TextInputActive();
	wasDown = down;

	return toggle;
}

// 새 캡처를 시작할 때 이전 프레임 기록과 이동 표본을 비우고 도구의 표본 갱신 시각을 초기화한다.
void CProfilerTool::Begin_Capture(Engine::CProfiler& profiler)
{
	profiler.Reset_History();
	CProfilerCaptureIO::Reset_MovementSamples();
	profiler.Set_Enabled(true);
	m_fLastRefreshTime = -1.0;
}

void CProfilerTool::Open()
{
	m_bOpen = true;
}

void CProfilerTool::Render(
	Engine::CProfiler* profiler, CRenderingBenchmark& benchmark, CRenderingProfileService& profiles)
{
	if (!m_bOpen)
	{
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(1060.f, 720.f), ImGuiCond_FirstUseEver);

	// 판단 1. Render_CaptureSwitch 호출은 Begin 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!ImGui::Begin("Profiler###LostArkProfilerToolV1", &m_bOpen))
	{
		ImGui::End();
		return;
	}

	// 판단 2. Render_CaptureSwitch 호출에 필요한 profiler의 조건을 먼저 확인한다. !profiler인 경우에는 이 호출을 끝낸다.
	if (!profiler)
	{
		ImGui::TextUnformatted("Engine Profiler를 사용할 수 없습니다.");
		ImGui::End();
		return;
	}

	// Capture 입력에서 확정한 값을 같은 프레임의 갱신·요약·선택 탭에 순서대로 전달한다.
	const bool enabled = Render_CaptureSwitch(*profiler, benchmark);

	Update_Capture_Collect(*profiler, enabled);
	Render_Capture_Summary();
	Render_Section(*profiler, benchmark, profiles);
	ImGui::End();
}

// snapshot.Frames가 비어 있는 경우 이 단계에서 반환한다. CProfilerCaptureIO::Copy_MovementSamples에 snapshot, context를 인자로 전달한다.
void CProfilerTool::Request_Save(Engine::CProfiler& profiler)
{
	if (m_Exporter.IsSaving())
	{
		return;
	}

	string error;

	if (!CProfilerCaptureIO::Validate_Name(m_CaptureName.data(), &error))
	{
		m_strCaptureStatus = error;
		return;
	}

	Engine::FProfilerCaptureSnapshot snapshot;
	{
		// Engine::CProfilerScope scope(&profiler, "Profiler.Capture.Snapshot");
		snapshot = profiler.Snapshot(Save_FrameWindow());
	}

	// 판단 1. snapshot.Frames에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (snapshot.Frames.empty())
	{
		m_strCaptureStatus = "완료 프레임이 없습니다. 수집을 켜고 기다린 뒤 저장하세요.";
		return;
	}

	auto context = Sample_Context();
	CProfilerCaptureIO::Copy_MovementSamples(snapshot, context);

	const uint64_t frame = snapshot.Frames.back().FrameNumber;
	std::filesystem::path output;

	if (!CProfilerCaptureIO::Make_NamedPath(m_CaptureName.data(), frame, output, &error))
	{
		m_strCaptureStatus = error;
		return;
	}

	// Describe this immutable export, not the live history that keeps changing while it is saved.
	const auto& coverage = snapshot.CaptureWindow;
	size_t gpuPending = 0, gpuDropped = 0;
	uint64_t cpuScopesDropped = 0, gpuScopesDropped = 0;

	for (const auto& savedFrame : snapshot.Frames)
	{
		gpuPending += savedFrame.GpuStatus == Engine::EProfilerGpuFrameStatus::Pending;
		gpuDropped += savedFrame.GpuStatus == Engine::EProfilerGpuFrameStatus::Dropped;
		cpuScopesDropped += savedFrame.DroppedCpuScopes;
		gpuScopesDropped += savedFrame.DroppedGpuScopes;
	}

	const string coverageText =
		"일반 프레임 " + std::to_string(snapshot.Frames.size()) + "개 (" +
		std::to_string(coverage.FirstSavedFrameNumber) + " - " + std::to_string(coverage.LastSavedFrameNumber) +
		") | 보관 중 제외 " + std::to_string(coverage.ExcludedRetainedFrames) + " | 초기화 이후 퇴출 " +
		std::to_string(coverage.EvictedFramesSinceReset) + " | 저장 GPU 결과 대기 " + std::to_string(gpuPending) +
		" / 누락 " + std::to_string(gpuDropped) + " | 저장 CPU/GPU 구간 누락 " + std::to_string(cpuScopesDropped) +
		"/" + std::to_string(gpuScopesDropped) + " | 거리 기록 없음";

	if (m_Exporter.BeginSave(std::move(snapshot), output, &error, std::move(context)))
	{
		m_strSavingCoverage = coverageText;
		m_strCaptureStatus = "백그라운드에서 JSON 저장 중... " + m_strSavingCoverage;
	}
	else
	{
		m_strCaptureStatus = error;
	}
}

void CProfilerTool::Update_SaveState()
{
	FProfilerCaptureSaveResult saveResult;

	if (!m_Exporter.Poll(saveResult))
	{
		return;
	}

	// 저장 성공은 기존 exporter worker의 실제 commit 결과로만 표시한다.
	m_strCaptureStatus = saveResult.Succeeded
							 ? "Saved " + Capture_PathLabel(saveResult.OutputPath) + "\n" + m_strSavingCoverage
							 : saveResult.Error;

	// 판단 1. 저장 요청을 보낸 경로와 실제로 저장된 파일은 구별한다. 쓰기가 성공하고 목록을 다시 읽은 뒤에만 새 캡처를 찾는다.
	if (saveResult.Succeeded && Refresh_CaptureFiles())
	{
		for (const auto& file : m_CaptureFiles)
		{
			if (file.FileName == saveResult.OutputPath.filename())
			{
				m_strSelectedCaptureId = file.StableId;
				break;
			}
		}
	}
}

// 화면의 “Capture” 값을 바꾸면 profiler.Set_Enabled를 호출해 편집 명령을 적용한다.
bool CProfilerTool::Render_CaptureSwitch(Engine::CProfiler& profiler, CRenderingBenchmark& benchmark)
{
	if (!m_bCaptureFilesLoaded)
	{
		Refresh_CaptureFiles();
	}

	bool enabled = profiler.Is_Enabled();

	// 판단 1. ‘Capture’의 값이 실제로 바뀐 경우에만 profiler.Set_Enabled을 호출한다.
	if (ImGui::Checkbox("Capture", &enabled))
	{
		profiler.Set_Enabled(enabled);
		m_fLastRefreshTime = -1.0;
	}

	Continue_ControlRow("초기화");

	if (ImGui::Button("초기화"))
	{
		profiler.Reset_History();
		CProfilerCaptureIO::Reset_MovementSamples();
		m_fLastRefreshTime = -1.0;
	}

	Continue_ControlRow("캡처 · 저장");
	ImGui::BeginDisabled(benchmark.Is_ProfilerMeasurementOwned());

	if (ImGui::Button("캡처 · 저장"))
	{
		m_iSection = 7;
	}

	ImGui::EndDisabled();

	return enabled;
}

// 호출 위치 · CProfilerTool::Render
// 입력 profiler를 Refresh에 전달한다.
void CProfilerTool::Update_Capture_Collect(Engine::CProfiler& profiler, const bool enabled)
{
	const double now = ImGui::GetTime();

	if (m_fLastRefreshTime < 0.0 ||
		((enabled || (m_bLiveValid && m_Live.LatestFrameGpuStatus == Engine::EProfilerGpuFrameStatus::Pending)) &&
		 now - m_fLastRefreshTime >= m_fRefreshIntervalSeconds))
	{
		Refresh(profiler);
		m_fLastRefreshTime = now;
	}
}

void CProfilerTool::Render_Capture_Summary()
{
	// CPU와 GPU는 독립 계측이다. 좁은 창에서도 합산 없이 각 값을 읽을 수 있게 세 행으로 배치한다.
	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##ProfilerSummary", 2, ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("항목", ImGuiTableColumnFlags_WidthFixed, 92.f);
		ImGui::TableSetupColumn("값");
		ImGui::TableNextColumn();
		ImGui::TextDisabled("Frame / FPS");
		ImGui::TableNextColumn();

		if (m_bLiveValid && m_Live.FrameIntervalMs > 0.0)
		{
			ImGui::Text("%.2f ms / %.1f", m_Live.FrameIntervalMs, 1000.0 / m_Live.FrameIntervalMs);
		}
		else
		{
			ImGui::TextDisabled("--");
		}

		ImGui::TableNextColumn();
		ImGui::TextDisabled("CPU 평균");
		ImGui::TableNextColumn();

		if (m_iWindowFrames)
		{
			ImGui::Text("%.2f ms", m_fWindowCpuAvgMs);
		}
		else
		{
			ImGui::TextDisabled("--");
		}

		ImGui::TableNextColumn();
		ImGui::TextDisabled("GPU 평균");
		ImGui::TableNextColumn();

		if (m_iGpuFrameValidFrames)
		{
			ImGui::Text("%.2f ms", m_fWindowGpuAvgMs);
		}
		else
		{
			ImGui::TextDisabled("-- / %s", m_bLiveValid ? Gpu_Status(m_Live.LatestFrameGpuStatus) : "미수집");
		}

		ImGui::EndTable();
	}

	if (m_Exporter.IsSaving())
	{
		ImGui::TextDisabled("JSON 저장 중...");
	}
	else if (m_strCaptureStatus.starts_with("Saved "))
	{
		ImGui::TextDisabled("JSON 저장 완료");

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_strCaptureStatus.c_str());
		}
	}
	else if (!m_strCaptureStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strCaptureStatus.c_str());
	}

	if (m_bLiveValid && (m_Live.TotalDroppedCpuScopes || m_Live.TotalDroppedGpuFrames || m_Live.TotalDroppedGpuScopes ||
						 m_Live.TotalDroppedModelAnimationSamples))
	{
		ImGui::TextWrapped(
			"누락 CPU %llu · GPU 프레임 %llu / 구간 %llu · 애니메이션 %llu",
			static_cast<unsigned long long>(m_Live.TotalDroppedCpuScopes),
			static_cast<unsigned long long>(m_Live.TotalDroppedGpuFrames),
			static_cast<unsigned long long>(m_Live.TotalDroppedGpuScopes),
			static_cast<unsigned long long>(m_Live.TotalDroppedModelAnimationSamples));
	}

	ImGui::Separator();
}

void CProfilerTool::Render_Section(
	Engine::CProfiler& profiler, CRenderingBenchmark& benchmark, CRenderingProfileService& profiles)
{
	// Sequencer처럼 목록과 선택 내용을 분리한다. 화면 선택은 기존 캡처와 집계 상태를 변경하지 않는다.
	static constexpr const char* sections[] = {
		"요약",
		"CPU 시간",
		"GPU 시간",
		"Draw · 정점",
		"컬링",
		"스레드 부하",
		"타임라인",
		"캡처 · 저장",
		"메모리",
		"전체 작업량",
		"ImGui",
		"긴 작업",
		"병목 후보"};

	m_iSection = (std::clamp)(m_iSection, 0, static_cast<int32_t>(std::size(sections)) - 1);

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##ProfilerWorkspace", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
	{
		float navigationWidth = 118.f;

		for (const char* section : sections)
		{
			navigationWidth =
				(std::max)(navigationWidth,
						   ImGui::CalcTextSize(section).x + ImGui::GetStyle().FramePadding.x * 2.f + 16.f);
		}

		ImGui::TableSetupColumn("목록", ImGuiTableColumnFlags_WidthFixed, navigationWidth);
		ImGui::TableSetupColumn("내용", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableNextColumn();

		if (ImGui::BeginChild("##ProfilerNavigation", ImVec2(0.f, 0.f)))
		{
			for (int32_t i = 0; i < static_cast<int32_t>(std::size(sections)); ++i)
			{
				if (i == 8)
				{
					ImGui::Separator();
				}

				// 측정 중 페이지 변경으로 UI 작업량이 OFF/ON 구간마다 달라지는 것을 막는다.
				ImGui::BeginDisabled(benchmark.Is_ProfilerMeasurementOwned());

				if (ImGui::Selectable(sections[i], m_iSection == i))
				{
					m_iSection = i;
				}

				ImGui::EndDisabled();

				// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", sections[i]);
				}
			}
		}

		ImGui::EndChild();
		ImGui::TableNextColumn();
		ImGui::PushID(m_iSection);

		if (ImGui::BeginChild("##ProfilerDetails", ImVec2(0.f, 0.f)))
		{
			ImGui::TextUnformatted(sections[m_iSection]);

			if (m_iSection == 1 || m_iSection == 2 || m_iSection == 3 || m_iSection == 6 || m_iSection == 10 ||
				m_iSection == 11)
			{
				ImGui::SetNextItemWidth(-1.f);
				ImGui::InputTextWithHint("##ProfilerFilter", "구간 검색", m_Filter.data(), m_Filter.size());
			}

			// 판단 1-2. 0은 Render_FrameOverview, 1은 Render_Bottlenecks에서 처리한다.
			switch (m_iSection)
			{
			case 0:
				Render_FrameOverview();
				break;
			case 1:
				Render_Bottlenecks();
				break;
			case 2:
				Render_Gpu();
				break;
			case 3:
				Render_Gpu(true);
				break;
			case 4:
				Render_Culling(profiler, benchmark, profiles);
				break;
			case 5:
				Render_Threads(profiler, benchmark.Is_ProfilerMeasurementOwned());
				break;
			case 6:
				Render_Timeline(profiler);
				break;
			case 7:
				Render_CaptureControls(profiler);
				break;
			case 8:
				Render_Memory(profiler);
				break;
			case 9:
				Render_Counters();
				break;
			case 10:
				Render_ImGui();
				break;
			case 11:
				Render_LongOperations();
				break;
			case 12:
				Render_Candidates(profiler);
				break;
			}
		}

		ImGui::EndChild();
		ImGui::PopID();
		ImGui::EndTable();
	}
}

void CProfilerTool::Refresh(Engine::CProfiler& profiler)
{
	if (!m_bCatalogRegistered)
	{
		for (const char* name : CPU_SCOPE_CATALOG)
		{
			profiler.Register_ScopeName(name);
		}

		for (const char* name : GPU_SCOPE_CATALOG)
		{
			profiler.Register_ScopeName(name);
		}

		m_bCatalogRegistered = true;
	}

	// Engine::CProfilerScope scope(&profiler, "Profiler.Panel.Refresh");
	m_iMainThreadId = profiler.Get_MainThreadId();
	m_iHistoryFrames = profiler.Get_HistoryFrameCount();
	profiler.Get_ScopeNames(m_ScopeNames);

	const size_t window = static_cast<size_t>((std::max)(m_iWindowFrameInput, 1));

	m_SaveWindowCoverage = profiler.Get_CaptureWindow(Save_FrameWindow());
	profiler.Get_ScopeAggregates(window, m_Aggregates);
	profiler.Get_GpuScopeAggregates(window, m_GpuAggregates, m_iGpuValidFrames, m_iGpuPartialFrames);
	profiler.Get_WindowFrameStats(
		window,
		m_fWindowCpuAvgMs,
		m_fWindowCpuMaxMs,
		m_fWindowGpuAvgMs,
		m_fWindowGpuMaxMs,
		m_iWindowFrames,
		&m_iGpuFrameValidFrames);
	profiler.Get_LongOperations(m_LongOperations);
	m_bLiveValid = profiler.Get_LiveStats(m_Live);

	auto latest = profiler.Snapshot(1);

	m_LatestFrame = latest.Frames.empty() ? Engine::FProfilerFrame{} : std::move(latest.Frames.back());
	//최신 raw main 구간은 UI 프레임마다 재검색하지 않고 기존 Refresh 주기에 집계한다.
	m_LatestCpuScopeMs.clear();
	m_bLatestCpuTimingsComplete = latest.TicksPerSecond != 0 && !m_LatestFrame.DroppedCpuScopes;

	for (const auto& sample : m_LatestFrame.CpuScopes)
	{
		// 판단 1. 이번 순회의 ID 기준은 m_iMainThreadId이다. sample.ThreadId 값이 다르면 이 항목을 건너뛴다.
		if (sample.ThreadId != m_iMainThreadId)
		{
			continue;
		}

		if (sample.EndTick < sample.BeginTick || sample.BeginTick < m_LatestFrame.FrameBeginTick ||
			sample.EndTick > m_LatestFrame.FrameEndTick)
		{
			m_bLatestCpuTimingsComplete = false;
			continue;
		}

		if (latest.TicksPerSecond)
		{
			m_LatestCpuScopeMs[Scope_Name(sample.NameId)] +=
				f64_t(sample.EndTick - sample.BeginTick) * 1000.0 / f64_t(latest.TicksPerSecond);
		}
	}

	m_fUnattributedCpuMs = m_LatestFrame.CpuFrameMs;
	vector<pair<uint64_t, uint64_t>> intervals;

	// 판단 2. intervals에 넣을 값은 m_LatestFrame.CpuScopes의 각 항목에서 가져온다.
	for (const auto& sample : m_LatestFrame.CpuScopes)
	{
		// 판단 2-1. 이번 순회의 ID 기준은 m_iMainThreadId이다. sample.ThreadId 값이 다르면 이 항목을 건너뛴다.
		if (sample.ThreadId != m_iMainThreadId)
		{
			continue;
		}

		const auto begin = (std::max)(sample.BeginTick, m_LatestFrame.FrameBeginTick);
		const auto end = (std::min)(sample.EndTick, m_LatestFrame.FrameEndTick);

		if (end > begin)
		{
			intervals.emplace_back(begin, end);
		}
	}

	std::sort(intervals.begin(), intervals.end());
	uint64_t covered = 0, end = m_LatestFrame.FrameBeginTick;

	for (const auto& range : intervals)
	{
		if (range.second > end)
		{
			covered += range.second - (std::max)(end, range.first);
		}

		end = (std::max)(end, range.second);
	}

	m_fUnattributedCpuMs = (std::max)(0.0, m_LatestFrame.CpuFrameMs - profiler.Ticks_ToMs(covered));
	m_bCpuRowsDirty = true;
	m_bComparisonRefresh = true;
	m_bTimelineRefresh = true;
}

// 저장할 캡처 범위를 정한다. 일부 프레임만 저장하면 사용자가 입력한 프레임 수를 허용 범위로 제한한다.
size_t CProfilerTool::Save_FrameWindow() const noexcept
{
	return m_bSaveWindowOnly
			   ? static_cast<size_t>(
					 std::clamp(m_iSaveFrameInput, 1, static_cast<int32_t>(Engine::CProfiler::MAX_HISTORY_FRAMES)))
			   : Engine::CProfiler::MAX_HISTORY_FRAMES;
}

// 호출 위치 · CProfilerTool::Refresh
// id 값이 m_ScopeNames.size() 미만인 경우 m_ScopeNames[id].c_str()를 반환한다. 그 밖에는 "<unknown>"를 반환한다.
const char_t* CProfilerTool::Scope_Name(uint32_t id) const
{
	return id < m_ScopeNames.size() ? m_ScopeNames[id].c_str() : "<unknown>";
}

// id 값이 m_iMainThreadId와 같은 경우 "메인" : "작업 스레드 " + std:를 반환한다. 그 밖에는 to_string(id)를 반환한다.
string CProfilerTool::Thread_Label(uint32_t id) const
{
	return id == m_iMainThreadId ? "메인" : "작업 스레드 " + std::to_string(id);
}

void CProfilerTool::Render_Bottlenecks(bool_t bImGuiOnly)
{
	// 판단 1. 전체는 자식을 포함하고 Self는 관측된 직접 자식만 제외한다. 누락 표본은 0으로 표시하지 않으며 worker 비용을 메인 시간에 더하지 않는다.
	if (ImGui::Checkbox("Self 순", &m_bCpuSortSelf))
	{
		m_bCpuRowsDirty = true;
	}

	Continue_ControlRow("메인 스레드만", ImGui::GetFrameHeight());

	// 판단 2. ‘메인 스레드만’의 값이 실제로 바뀐 경우에만 m_bCpuRowsDirty에 true 값을 저장한다.
	if (ImGui::Checkbox("메인 스레드만", &m_bMainThreadOnly))
	{
		m_bCpuRowsDirty = true;
	}

	Rebuild_CpuRows(bImGuiOnly);

	if (m_bCpuSortSelf && std::any_of(
							  m_Aggregates.begin(),
							  m_Aggregates.end(),
							  [](const auto& row)
							  {
								  return !row.SelfComplete;
							  }))
	{
		ImGui::TextWrapped("CPU 누락 · Self 미계측 / 전체 시간순");
	}

	const double frames = static_cast<double>((std::max)(m_iWindowFrames, size_t{1}));

	if (!ImGui::BeginTable("##CpuSections", 6, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0.f, 0.f), 850.f))
	{
		return;
	}

	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn("구간", ImGuiTableColumnFlags_WidthStretch, 3.f);

	for (const char* label : {"스레드", "전체 ms", "Self ms", "호출 최대 ms", "호출 / F"})
	{
		ImGui::TableSetupColumn(label);
	}

	ImGui::TableHeadersRow();
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(m_VisibleCpuRows.size()));

	while (clipper.Step())
	{
		for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
		{
			const auto& visible = m_VisibleCpuRows[static_cast<size_t>(i)];

			if (!visible.Aggregate)
			{
				Unobserved_Row(visible.Name, 6);
				continue;
			}

			const auto& row = *visible.Aggregate;
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			Scope_Label(visible.Name);
			ImGui::TableNextColumn();

			if (row.ThreadId == m_iMainThreadId)
			{
				ImGui::TextUnformatted("메인");
			}
			else
			{
				ImGui::Text("작업 %u", row.ThreadId);
			}

			ImGui::TableNextColumn();
			ImGui::Text("%.3f", row.InclusiveMs / frames);
			ImGui::TableNextColumn();

			if (row.SelfComplete)
			{
				ImGui::Text("%.3f", row.SelfMs / frames);
			}
			else
			{
				ImGui::TextDisabled("--");

				// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("CPU 표본 누락: Self 미계측");
				}
			}

			ImGui::TableNextColumn();
			ImGui::Text("%.3f", row.MaxMs);
			ImGui::TableNextColumn();
			ImGui::Text("%.2f", static_cast<double>(row.Calls) / frames);
		}
	}

	ImGui::EndTable();
}

// 현재 도구 창에 “도구 백엔드 작업량” 항목을 구성해 표시한다.
void CProfilerTool::Render_ImGui()
{
	if (m_bLiveValid)
	{
		const auto count = [&](Engine::EProfilerCounter counter)
		{
			return static_cast<unsigned long long>(m_Live.Counters[static_cast<size_t>(counter)]);
		};

		ImGui::Text(
			"CPU 프레임 %llu | 창 %llu / 활성 %llu | 뷰포트 %llu | draw %llu / 명령 %llu",
			static_cast<unsigned long long>(m_Live.FrameNumber),
			count(Engine::EProfilerCounter::ImGuiRenderWindows),
			count(Engine::EProfilerCounter::ImGuiActiveWindows),
			count(Engine::EProfilerCounter::ImGuiPlatformViewports),
			count(Engine::EProfilerCounter::ImGuiDrawCalls),
			count(Engine::EProfilerCounter::ImGuiDrawCommands));
		ImGui::Text(
			"외부 창 제출 %llu | 지연 %llu | 오류 %llu | 가림 %llu",
			count(Engine::EProfilerCounter::ImGuiPresentAttempts),
			count(Engine::EProfilerCounter::ImGuiPresentBusy),
			count(Engine::EProfilerCounter::ImGuiPresentFailures),
			count(Engine::EProfilerCounter::ImGuiPresentOccluded));
		ImGui::Text(
			"정점 %llu / 인덱스 %llu | 정점+인덱스 업로드 %.1f KiB | 버퍼 확장 %llu | Map 실패 %llu",
			count(Engine::EProfilerCounter::ImGuiVertices),
			count(Engine::EProfilerCounter::ImGuiIndices),
			(count(Engine::EProfilerCounter::ImGuiVertexUploadBytes) +
			 count(Engine::EProfilerCounter::ImGuiIndexUploadBytes)) /
				1024.0,
			count(Engine::EProfilerCounter::ImGuiBufferGrowths),
			count(Engine::EProfilerCounter::ImGuiBufferMapFailures));
	}

	for (const auto& row : m_GpuAggregates)
	{
		if (string_view(Scope_Name(row.NameId)) == "ImGui.RenderDrawData")
		{
			ImGui::Text(
				"GPU draw 구간: 평균 %.3f ms / P95 %.3f ms (완전 프레임 %zu개, 모든 뷰포트)",
				row.InclusiveMs / static_cast<double>((std::max)(m_iGpuValidFrames, size_t{1})),
				row.P95FrameMs,
				m_iGpuValidFrames);
		}
	}

	// 판단 1. ‘도구 백엔드 작업량’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::TreeNode("도구 백엔드 작업량"))
	{
		// 판단 1-1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable("##ImGuiWorkload", 2, TABLE_FLAGS, ImVec2(0.f, 160.f)))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("작업 항목");
			ImGui::TableSetupColumn("최근 CPU 프레임");
			ImGui::TableHeadersRow();

			for (size_t i = static_cast<size_t>(Engine::EProfilerCounter::ImGuiDrawLists);
				 i <= static_cast<size_t>(Engine::EProfilerCounter::ImGuiBufferMapFailures);
				 ++i)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(COUNTER_LABELS[i]);
				ImGui::TableNextColumn();

				if (m_bLiveValid)
				{
					ImGui::Text("%llu", static_cast<unsigned long long>(m_Live.Counters[i]));
				}
				else
				{
					ImGui::TextDisabled("--");
				}
			}

			ImGui::EndTable();
		}

		ImGui::TreePop();
	}

	Render_Bottlenecks(true);
}

// bImGuiOnly 값을 m_bCpuRowsImGuiOnly에 기록한다. m_Filter의 data 결과를 m_strCpuRowFilter에 기록한다.
void CProfilerTool::Rebuild_CpuRows(bool_t bImGuiOnly)
{
	if (!m_bCpuRowsDirty && m_strCpuRowFilter == m_Filter.data() && m_bCpuRowsImGuiOnly == bImGuiOnly &&
		m_bCpuRowsShowUnobserved == m_bShowUnobserved)
	{
		return;
	}

	m_VisibleCpuRows.clear();

	const auto matches = [&](const char* name)
	{
		const string_view text(name);
		const bool isImGui = text.starts_with("ImGui.") || text.starts_with("Profiler.Panel.") ||
							 text.starts_with("Profiler.Capture.") || text.starts_with("EffectTool.") ||
							 text.starts_with("EffectSequencer.");

		return (!bImGuiOnly || isImGui) && (Contains_CaseInsensitive(text, m_Filter.data()) ||
											Contains_CaseInsensitive(Scope_Description(text), m_Filter.data()));
	};

	// 판단 1. m_VisibleCpuRows에 넣을 값은 m_Aggregates의 각 항목에서 가져온다.
	for (const auto& row : m_Aggregates)
	{
		if ((!m_bMainThreadOnly || row.ThreadId == m_iMainThreadId) && matches(Scope_Name(row.NameId)))
		{
			m_VisibleCpuRows.push_back({Scope_Name(row.NameId), &row});
		}
	}

	std::stable_sort(
		m_VisibleCpuRows.begin(),
		m_VisibleCpuRows.end(),
		[&](const auto& left, const auto& right)
		{
			const auto cost = [&](const auto& row)
			{
				return m_bCpuSortSelf && row.Aggregate->SelfComplete ? row.Aggregate->SelfMs
																	 : row.Aggregate->InclusiveMs;
			};

			return cost(left) > cost(right);
		});

	if (m_bShowUnobserved)
	{
		for (const char* name : CPU_SCOPE_CATALOG)
		{
			if (matches(name) && std::none_of(
									 m_Aggregates.begin(),
									 m_Aggregates.end(),
									 [&](const auto& row)
									 {
										 return (!m_bMainThreadOnly || row.ThreadId == m_iMainThreadId) &&
												string_view(name) == Scope_Name(row.NameId);
									 }))
			{
				m_VisibleCpuRows.push_back({name, nullptr});
			}
		}
	}

	m_strCpuRowFilter = m_Filter.data();
	m_bCpuRowsImGuiOnly = bImGuiOnly;
	m_bCpuRowsShowUnobserved = m_bShowUnobserved;
	m_bCpuRowsDirty = false;
}

void CProfilerTool::Render_Gpu(bool_t bDraws)
{
	// GPU 평균은 완전한 완료 프레임만 분모로 쓴다. 패스 draw는 해당 구간의 CPU 제출 횟수이며 pipeline 표본이 완전할 때만 IA/VS 값을 표시한다.
	ImGui::TextWrapped("유효 %zu / %zu F · 부분 제외 %zu F", m_iGpuValidFrames, m_iWindowFrames, m_iGpuPartialFrames);

	if (m_bLiveValid)
	{
		ImGui::TextWrapped(
			"CPU #%llu → GPU %s",
			static_cast<unsigned long long>(m_Live.FrameNumber),
			Gpu_Status(m_Live.LatestFrameGpuStatus));

		if (m_Live.GpuValid)
		{
			ImGui::TextWrapped(
				"GPU #%llu · 지연 %u F · 누락 %u",
				static_cast<unsigned long long>(m_Live.GpuFrameNumber),
				m_Live.GpuLatencyFrames,
				m_Live.DroppedGpuScopes);
		}

		if (!m_Live.GpuScopesSupported)
		{
			ImGui::TextDisabled("GPU 패스 query 미지원");
		}
	}

	ImGui::Checkbox("Self 순", &m_bGpuSortSelf);
	std::stable_sort(
		m_GpuAggregates.begin(),
		m_GpuAggregates.end(),
		[&](const auto& left, const auto& right)
		{
			return (m_bGpuSortSelf ? left.SelfMs : left.InclusiveMs) >
				   (m_bGpuSortSelf ? right.SelfMs : right.InclusiveMs);
		});

	const auto matches = [&](const char* name)
	{
		return Contains_CaseInsensitive(name, m_Filter.data()) ||
			   Contains_CaseInsensitive(Scope_Description(name), m_Filter.data());
	};

	// 판단 1. ‘마지막 유효 GPU 프레임 시간 순서’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (m_bLiveValid && m_Live.GpuValid && ImGui::TreeNode("마지막 유효 GPU 프레임 시간 순서"))
	{
		// 판단 1-1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable("##GpuIntervals", 5, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0, 180.f), 800.f))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("패스", ImGuiTableColumnFlags_WidthStretch, 3.f);

			for (const char* label : {"시작 ms", "종료 ms", "전체 ms", "자체 ms"})
			{
				ImGui::TableSetupColumn(label);
			}

			ImGui::TableHeadersRow();

			for (const auto& row : m_Live.GpuScopes)
			{
				if (!matches(Scope_Name(row.NameId)))
				{
					continue;
				}

				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::Text(
					"%*s%s | %s",
					static_cast<int>(row.Depth * 2),
					"",
					Scope_Description(Scope_Name(row.NameId)),
					Scope_Name(row.NameId));

				for (double value : {row.BeginMs, row.EndMs, row.DurationMs, row.SelfMs})
				{
					ImGui::TableNextColumn();
					ImGui::Text("%.3f", value);
				}
			}

			ImGui::EndTable();
		}

		ImGui::TreePop();
	}

	const double frames = static_cast<double>((std::max)(m_iGpuValidFrames, size_t{1}));

	if (!bDraws)
	{
		// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable("##GpuPasses", 10, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0, 0), 1250.f))
		{
			ImGui::TableSetupScrollFreeze(1, 1);
			ImGui::TableSetupColumn("패스", ImGuiTableColumnFlags_WidthFixed, 240.f);

			for (const char* label :
				 {"Self ms", "전체 ms", "Self P95", "전체 P95", "최대 ms", "PS 호출", "VS 호출", "IA 정점", "IA 도형"})
			{
				ImGui::TableSetupColumn(label);
			}

			ImGui::TableHeadersRow();

			for (const auto& row : m_GpuAggregates)
			{
				if (!matches(Scope_Name(row.NameId)))
				{
					continue;
				}

				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				Scope_Label(Scope_Name(row.NameId));

				for (double value :
					 {row.SelfMs / frames,
					  row.InclusiveMs / frames,
					  row.SelfP95FrameMs,
					  row.P95FrameMs,
					  row.MaxFrameMs})
				{
					ImGui::TableNextColumn();
					ImGui::Text("%.3f", value);
				}

				for (uint64_t value : {row.PSInvocations, row.VSInvocations, row.IAVertices, row.IAPrimitives})
				{
					ImGui::TableNextColumn();

					if (row.PipelineSamples && row.PipelineSamples == row.Calls)
					{
						ImGui::Text("%.0f", value / frames);
					}
					else
					{
						ImGui::TextDisabled("--");
					}
				}
			}

			if (m_bShowUnobserved)
			{
				for (const char* name : GPU_SCOPE_CATALOG)
				{
					if (matches(name) && std::none_of(
											 m_GpuAggregates.begin(),
											 m_GpuAggregates.end(),
											 [&](const auto& row)
											 {
												 return name == string_view(Scope_Name(row.NameId));
											 }))
					{
						Unobserved_Row(name, 10);
					}
				}
			}

			ImGui::EndTable();
		}
	}

	if (bDraws)
	{
		if (ImGui::BeginTable("##GpuDrawWork", 11, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0, 0), 1450.f))
		{
			ImGui::TableSetupScrollFreeze(1, 1);
			ImGui::TableSetupColumn("패스", ImGuiTableColumnFlags_WidthFixed, 240.f);

			for (const char* label :
				 {"전체 ms",
				  "Draw",
				  "Inst. draw",
				  "Instances",
				  "Indices",
				  "Mesh draw",
				  "Mesh inst.",
				  "Mesh indices",
				  "IA 정점",
				  "VS 호출"})
			{
				ImGui::TableSetupColumn(label);
			}

			ImGui::TableHeadersRow();

			for (const auto& row : m_GpuAggregates)
			{
				if (!matches(Scope_Name(row.NameId)))
				{
					continue;
				}

				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				Scope_Label(Scope_Name(row.NameId));
				ImGui::TableNextColumn();
				ImGui::Text("%.3f", row.InclusiveMs / frames);

				for (uint64_t value :
					 {row.Draw.DrawCalls,
					  row.Draw.InstancedDrawCalls,
					  row.Draw.Instances,
					  row.Draw.Indices,
					  row.Draw.MeshDrawCalls,
					  row.Draw.MeshInstances,
					  row.Draw.MeshIndices})
				{
					ImGui::TableNextColumn();
					ImGui::Text("%.1f", value / frames);
				}

				for (uint64_t value : {row.IAVertices, row.VSInvocations})
				{
					ImGui::TableNextColumn();

					if (row.PipelineSamples && row.PipelineSamples == row.Calls)
					{
						ImGui::Text("%.0f", value / frames);
					}
					else
					{
						ImGui::TextDisabled("--");
					}
				}
			}

			ImGui::EndTable();
		}
	}
}

void CProfilerTool::Render_FrameOverview()
{
	// CPU와 GPU는 병렬이므로 합산하지 않는다. GPU는 완료 프레임 번호를 표시하며 IA/VS/PS를 고유 geometry 수로 해석하지 않는다.
	if (!m_bLiveValid)
	{
		ImGui::TextDisabled("Capture를 켜면 표시합니다.");
		return;
	}

	const auto count = [&](Engine::EProfilerCounter counter)
	{
		return static_cast<unsigned long long>(m_Live.Counters[static_cast<size_t>(counter)]);
	};
	using Counter = Engine::EProfilerCounter;
	ImGui::Text("CPU #%llu", static_cast<unsigned long long>(m_Live.FrameNumber));

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##FrameAccounting", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
	{
		const auto timing = [](const char* label, double ms)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(label);
			ImGui::TableNextColumn();
			ImGui::Text("%.3f ms", ms);
		};

		timing("CPU 처리", m_Live.CpuFrameMs);
		timing("계측된 CPU", (std::max)(0.0, m_Live.CpuFrameMs - m_fUnattributedCpuMs));
		timing("계측 밖 CPU", m_fUnattributedCpuMs);

		if (m_Live.FrameIntervalMs > 0.0)
		{
			timing("프레임 간격", m_Live.FrameIntervalMs);
			timing("이전 CPU 처리", m_Live.PreviousCpuFrameMs);
			timing("이전 종료→현재 시작", m_Live.FrameGapMs);
		}

		ImGui::EndTable();
	}

	ImGui::SeparatorText("제출 작업량 / CPU 프레임");

	if (ImGui::BeginTable("##FrameDrawCounts", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
	{
		const auto row = [&](const char* label, Counter counter)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(label);
			ImGui::TableNextColumn();
			ImGui::Text("%llu", count(counter));
		};

		row("Engine draw", Counter::DrawCalls);
		row("ImGui draw", Counter::ImGuiDrawCalls);
		row("Instanced draw", Counter::InstancedDrawCalls);
		row("Instances", Counter::Instances);
		row("Indices", Counter::Indices);
		row("Mesh draw", Counter::MeshDrawCalls);
		row("고유 CMesh", Counter::UniqueMeshes);
		ImGui::EndTable();
	}

	if (count(Counter::DroppedMeshSamples))
	{
		ImGui::TextWrapped("고유 메시 표본 %llu개 누락: 고유 수는 하한입니다.", count(Counter::DroppedMeshSamples));
	}

	ImGui::SeparatorText("GPU 입력 · 셰이더 호출");

	if (m_Live.GpuValid)
	{
		ImGui::Text(
			"GPU #%llu · 지연 %u F",
			static_cast<unsigned long long>(m_Live.GpuFrameNumber),
			m_Live.GpuLatencyFrames);

		if (ImGui::BeginTable("##FramePipelineCounts", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
		{
			const auto row = [](const char* label, uint64_t value)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(label);
				ImGui::TableNextColumn();
				ImGui::Text("%llu", static_cast<unsigned long long>(value));
			};

			row("IA 정점", m_Live.Pipeline.IAVertices);
			row("IA 도형", m_Live.Pipeline.IAPrimitives);
			row("VS 호출", m_Live.Pipeline.VSInvocations);
			row("PS 호출", m_Live.Pipeline.PSInvocations);
			ImGui::EndTable();
		}
	}
	else
	{
		ImGui::TextDisabled("%s", Gpu_Status(m_Live.LatestFrameGpuStatus));
	}

	// 판단 2. ‘조명 · 결합 작업량’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("조명 · 결합 작업량"))
	{
		// 판단 2-1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable("##FrameLightingCounts", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
		{
			const auto row = [&](const char* label, Counter counter)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(label);
				ImGui::TableNextColumn();
				ImGui::Text("%llu", count(counter));
			};

			row("Mesh instances", Counter::MeshInstances);
			row("Mesh indices", Counter::MeshIndices);
			row("결합 전 draw", Counter::MapIdenticalInstanceSourceDraws);
			row("결합 후 draw", Counter::MapIdenticalInstanceDraws);
			row("조명 bank 전 draw", Counter::MapLightingBankSourceDraws);
			row("조명 bank 후 draw", Counter::MapLightingBankDraws);
			row("광원 레코드", Counter::LightRecords);
			row("광원 draw", Counter::LightDrawCalls);
			row("광원 업로드 bytes", Counter::LightUploadBytes);
			row("광원 컬링 입력", Counter::LightCullingCandidates);
			row("광원 컬링 제외", Counter::LightCullingRejected);
			ImGui::EndTable();
		}

		if (ImGui::BeginTable("##LightingCost", 3, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0.f, 180.f), 600.f))
		{
			ImGui::TableSetupColumn("GPU 패스", ImGuiTableColumnFlags_WidthStretch, 3.f);
			ImGui::TableSetupColumn("전체 ms / F");
			ImGui::TableSetupColumn("Self ms / F");
			ImGui::TableHeadersRow();

			const double frames = static_cast<double>((std::max)(size_t{1}, m_iGpuValidFrames));

			for (const auto& row : m_GpuAggregates)
			{
				const string_view name(Scope_Name(row.NameId));

				if (!name.starts_with("Render.Lights") && !name.starts_with("Render.Shadow") && name != "Render.SSAO" &&
					name != "Render.Combined")
				{
					continue;
				}

				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				Scope_Label(Scope_Name(row.NameId));
				ImGui::TableNextColumn();
				ImGui::Text("%.3f", row.InclusiveMs / frames);
				ImGui::TableNextColumn();
				ImGui::Text("%.3f", row.SelfMs / frames);
			}

			ImGui::EndTable();
		}

		if (!m_iGpuValidFrames)
		{
			ImGui::TextDisabled("유효 GPU 패스 결과 없음");
		}
	}
}

// 화면의 “JSON 저장” 항목의 입력 분기에서 Request_Save를 호출해 편집 명령을 적용한다.
void CProfilerTool::Render_CaptureControls(Engine::CProfiler& profiler)
{
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint("##CaptureName", "캡처 이름", m_CaptureName.data(), m_CaptureName.size());
	ImGui::BeginDisabled(m_Exporter.IsSaving());

	// 판단 1. ‘JSON 저장’에 선택 입력이 들어온 프레임에만 Request_Save을 호출한다.
	if (ImGui::Button("JSON 저장"))
	{
		Request_Save(profiler);
	}

	ImGui::EndDisabled();
	ImGui::Text("보관 %zu / %zu 프레임", m_iHistoryFrames, Engine::CProfiler::MAX_HISTORY_FRAMES);

	if (ImGui::CollapsingHeader("수집 · 저장 범위"))
	{
		ImGui::SetNextItemWidth((std::min)(100.f, ImGui::GetContentRegionAvail().x));

		if (ImGui::DragInt(
				"분석 프레임",
				&m_iWindowFrameInput,
				1.f,
				1,
				static_cast<int>(Engine::CProfiler::MAX_HISTORY_FRAMES),
				"%d",
				ImGuiSliderFlags_AlwaysClamp))
		{
			m_fLastRefreshTime = -1.0;
		}

		bool detailed = profiler.Is_DetailedScopesEnabled();

		if (ImGui::Checkbox("상세 CPU · 메시 draw", &detailed))
		{
			profiler.Set_DetailedScopesEnabled(detailed);
			profiler.Reset_History();
			CProfilerCaptureIO::Reset_MovementSamples();
			m_fLastRefreshTime = -1.0;
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("상세 계측은 추가 비용이 있습니다. 변경하면 이전 수집 이력을 초기화합니다.");
		}

		ImGui::Checkbox("미관측 구간 표시", &m_bShowUnobserved);

		if (ImGui::Checkbox("최근 프레임만 저장", &m_bSaveWindowOnly))
		{
			m_fLastRefreshTime = -1.0;
		}

		ImGui::BeginDisabled(!m_bSaveWindowOnly);
		ImGui::SetNextItemWidth((std::min)(100.f, ImGui::GetContentRegionAvail().x));

		if (ImGui::DragInt(
				"저장 프레임",
				&m_iSaveFrameInput,
				1.f,
				1,
				static_cast<int>(Engine::CProfiler::MAX_HISTORY_FRAMES),
				"%d",
				ImGuiSliderFlags_AlwaysClamp))
		{
			m_fLastRefreshTime = -1.0;
		}

		ImGui::EndDisabled();
	}

	ImGui::TextWrapped(
		"저장 %llu프레임 · #%llu–%llu",
		static_cast<unsigned long long>(m_SaveWindowCoverage.SavedFrames),
		static_cast<unsigned long long>(m_SaveWindowCoverage.FirstSavedFrameNumber),
		static_cast<unsigned long long>(m_SaveWindowCoverage.LastSavedFrameNumber));

	if (m_SaveWindowCoverage.ExcludedRetainedFrames || m_SaveWindowCoverage.EvictedFramesSinceReset)
	{
		ImGui::TextWrapped(
			"범위 제외 %llu · 보관 한도 초과 %llu",
			static_cast<unsigned long long>(m_SaveWindowCoverage.ExcludedRetainedFrames),
			static_cast<unsigned long long>(m_SaveWindowCoverage.EvictedFramesSinceReset));
	}

	if (!m_strCaptureStatus.empty() && ImGui::CollapsingHeader("저장 결과 상세"))
	{
		ImGui::TextWrapped("%s", m_strCaptureStatus.c_str());
	}

	ImGui::Separator();
	Render_CaptureFiles();
}

void CProfilerTool::Render_Culling(
	Engine::CProfiler& profiler, CRenderingBenchmark& benchmark, CRenderingProfileService& profiles)
{
	auto& game = Engine::CGameInstance::Get();

	auto visibility = game.Get_MapVisibilitySettings();
	auto optimization = game.Get_RenderOptimizationSettings();
	const bool_t sceneAllowsOcclusion =
		game.Get_CurrentLevelID() == ETOUI(LEVEL::BERN) && !game.Is_SceneEnvironmentReplaced();
	using Counter = Engine::EProfilerCounter;

	//선택값은 현재 세션, 처리 시간과 제외량은 동일한 마지막 CPU 완료 프레임에서 읽는다.
	//GPU는 비동기 완료 프레임이므로 CPU 행과 같은 프레임인 것처럼 합산하지 않는다.
	ImGui::TextWrapped("체크박스: 현재 세션 설정 / 수치: 마지막 완료 프레임. ms는 처리 비용이며 절감 시간이 아닙니다.");

	if (m_bLiveValid)
	{
		ImGui::Text(
			"CPU #%llu · %.3f ms / 프레임 간격 %.3f ms",
			static_cast<unsigned long long>(m_LatestFrame.FrameNumber),
			m_LatestFrame.CpuFrameMs,
			m_LatestFrame.FrameIntervalMs);
	}
	else
	{
		ImGui::TextDisabled("Capture를 켜면 처리 비용과 제외량을 표시합니다.");
	}

	if (!profiler.Is_Enabled())
	{
		ImGui::TextDisabled("수집 중지: 아래 Capture 수치는 마지막 수집 결과입니다.");
	}

	if (m_bLiveValid && m_Live.GpuValid)
	{
		ImGui::Text(
			"GPU #%llu · %.3f ms · %u프레임 지연",
			static_cast<unsigned long long>(m_Live.GpuFrameNumber),
			m_Live.GpuFrameMs,
			m_Live.GpuLatencyFrames);
	}

	Engine::FProfilerGeometryStats geometry{};

	if (profiler.Get_GeometryStats(geometry))
	{
		ImGui::Text(
			"전체 geometry (Capture 독립) #%llu · %u프레임 지연",
			static_cast<unsigned long long>(geometry.FrameNumber),
			geometry.LatencyFrames);

		if (geometry.VertexValid)
		{
			ImGui::Text("정점(VS 실행) %llu", static_cast<unsigned long long>(geometry.VSInvocations));
		}
		else
		{
			ImGui::TextDisabled("정점(VS 실행) --");
		}

		ImGui::SameLine();

		if (geometry.IndexValid)
		{
			ImGui::Text("/ 제출 인덱스 %llu", static_cast<unsigned long long>(geometry.TotalIndices));
		}
		else
		{
			ImGui::TextDisabled("/ 제출 인덱스 --");
		}

		ImGui::TextDisabled("VS: UI 포함 GPU 실행 / 인덱스: Engine direct + indirect 참조 수");
	}

	ImGui::Separator();

	const auto count = [&](Counter counter)
	{
		return static_cast<unsigned long long>(m_LatestFrame.Counters[static_cast<size_t>(counter)]);
	};
	const auto cpuMs = [&](const char_t* name) -> optional<f64_t>
	{
		if (!m_bLiveValid || !m_bLatestCpuTimingsComplete)
		{
			return nullopt;
		}

		const auto found = m_LatestCpuScopeMs.find(name);

		return found == m_LatestCpuScopeMs.end() ? nullopt : optional<f64_t>(found->second);
	};
	const auto gpuMs = [&](const char_t* name) -> optional<f64_t>
	{
		if (!m_bLiveValid || !m_Live.GpuValid || !m_Live.GpuScopesSupported || m_Live.DroppedGpuScopes)
		{
			return nullopt;
		}

		bool_t observed = false;
		f64_t milliseconds = 0.0;

		for (const auto& scope : m_Live.GpuScopes)
		{
			if (string_view(Scope_Name(scope.NameId)) == name)
			{
				observed = true;
				milliseconds += scope.DurationMs;
			}
		}

		return observed ? optional<f64_t>(milliseconds) : nullopt;
	};
	const auto timeCell = [](const optional<f64_t>& value)
	{
		ImGui::TableNextColumn();

		if (value)
		{
			ImGui::Text("%.3f", *value);
		}
		else
		{
			ImGui::TextDisabled("--");
		}
	};

	//측정기가 선택 필드를 소유하는 동안 UI가 중간 옵션을 덮어쓰지 않도록 보호한다.
	ImGui::BeginDisabled(benchmark.Is_ProfilerMeasurementOwned());
	bool_t changedVisibility = false;
	bool_t changedOptimization = false;

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##CullingTechniques", 7, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0.f, 255.f), 1050.f))
	{
		ImGui::TableSetupScrollFreeze(1, 1);
		ImGui::TableSetupColumn("사용 · 컬링 기술", ImGuiTableColumnFlags_WidthFixed, 230.f);
		ImGui::TableSetupColumn("적용 범위 · 관측", ImGuiTableColumnFlags_WidthStretch, 2.f);

		for (const char_t* label : {"CPU 비용 ms", "GPU 비용 ms", "제외 정점", "제외 인덱스", "제외 대상"})
		{
			ImGui::TableSetupColumn(label);
		}

		ImGui::TableHeadersRow();

		const auto beginRow = [&](const char_t* label, bool_t& enabled, const char_t* coverage)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();

			const bool_t changed = ImGui::Checkbox(label, &enabled);
			ImGui::TableNextColumn();
			ImGui::TextWrapped("%s", coverage);
			return changed;
		};
		const auto exclusions =
			[&](optional<unsigned long long> indices, optional<unsigned long long> objects, const char_t* unit)
		{
			ImGui::TableNextColumn();
			ImGui::TextDisabled("미계측");
			ImGui::TableNextColumn();

			if (indices)
			{
				ImGui::Text("%llu", *indices);
			}
			else
			{
				ImGui::TextDisabled("미계측");
			}

			ImGui::TableNextColumn();

			if (objects)
			{
				ImGui::Text("%llu %s", *objects, unit);
			}
			else
			{
				ImGui::TextDisabled("--");
			}
		};

		changedOptimization |=
			beginRow("프러스텀 컬링", optimization.FrustumEnabled, "최종 카메라 · 공간 트리 / 객체 / 맵 배치");
		timeCell(nullopt);
		timeCell(nullopt);
		exclusions(nullopt, nullopt, "");

		changedVisibility |= beginRow(
			"가림 컬링 허용",
			visibility.OcclusionEnabled,
			sceneAllowsOcclusion ? "CPU 가림 · HiZ 공통 허용 / 수치는 CPU 가림" : "현재 장면 정책 미적용");
		timeCell(cpuMs("Render.MapOcclusion"));
		timeCell(nullopt);
		exclusions(
			m_bLiveValid ? optional<unsigned long long>(count(Counter::MapOcclusionRejectedIndices)) : nullopt,
			m_bLiveValid ? optional<unsigned long long>(count(Counter::MapOcclusionRejectedBatches)) : nullopt,
			"배치");

		changedVisibility |= beginRow(
			"거리 · 화면 크기 컬링",
			visibility.DistanceEnabled,
			sceneAllowsOcclusion ? "CPU·GPU 공통 설정 / 제외량은 CPU 대상" : "현재 장면 거리 정책 미적용 (CPU·GPU)");
		timeCell(nullopt);
		timeCell(nullopt);
		exclusions(
			m_bLiveValid ? optional<unsigned long long>(count(Counter::MapDistanceRejectedIndices)) : nullopt,
			m_bLiveValid ? optional<unsigned long long>(count(Counter::MapDistanceRejectedInstances)) : nullopt,
			"인스턴스");

		changedVisibility |= beginRow(
			"GPU 가시성 · indirect",
			visibility.GpuVisibilityEnabled,
			"호환 정적 맵 cohort · 실행 조건별 선택");
		timeCell(cpuMs("Render.GpuScene.Dispatch"));
		timeCell(gpuMs("Render.GpuScene.Dispatch"));
		exclusions(nullopt, nullopt, "");

		changedVisibility |= beginRow(
			"GPU HiZ 가림 컬링",
			visibility.GpuHiZEnabled,
			sceneAllowsOcclusion && visibility.OcclusionEnabled && visibility.GpuVisibilityEnabled
				? "현재 장면 허용 · 깊이/대상 조건 충족 시 실행"
				: "장면 또는 선행 옵션 미적용");
		timeCell(cpuMs("Render.GpuScene.StaticDepthHiZ"));
		timeCell(gpuMs("Render.GpuScene.StaticDepthHiZ"));
		exclusions(nullopt, nullopt, "");
		ImGui::EndTable();
	}

	ImGui::TextWrapped(
		"실제 이득은 아래에서 같은 카메라의 OFF/ON을 측정합니다. 위 처리 비용과 제외량은 프레임 절감 ms가 아닙니다.");

	// 판단 2. ‘수치의 범위 · 미계측 항목’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("수치의 범위 · 미계측 항목"))
	{
		ImGui::TextWrapped(
			"프러스텀과 거리 검사는 공통 가시성 준비에 포함되어 개별 ms가 없습니다. 공간 트리에서 먼저 제외한 대상도 있어 후보-통과를 프러스텀 절감량으로 표시하지 않습니다.");
		ImGui::TextWrapped(
			"CPU 가림 인덱스는 현재 선택 LOD의 제외 제출 후보량, 거리 인덱스는 제외 인스턴스의 원본 메시량입니다. GPU 실제 실행 절감량과 다릅니다. 정점 제외량과 GPU 기술별 제외량은 현재 미계측입니다.");
		ImGui::TextWrapped(
			"GPU HiZ 비용은 깊이·피라미드 준비, GPU 가시성 비용은 dispatch 구간입니다. CPU/GPU와 부모·자식 비용을 합산하지 않습니다. --는 관측 없음·분리 계측 없음·불완전 결과입니다.");
	}

	if (ImGui::CollapsingHeader("거리 · 화면 크기 정책"))
	{
		changedVisibility |= ImGui::SliderFloat("표시 거리 배율", &visibility.DistanceScale, .25f, 4.f, "%.2f");
		changedVisibility |=
			ImGui::SliderFloat("기준 최대 지름 (px)", &visibility.DistanceMaxPixels, 4.f, 128.f, "%.0f");
		ImGui::Text(
			"실효 지름 %.1fpx / 처음 숨김 %.1fpx 이하",
			visibility.Get_DistancePixelLimit(),
			visibility.Get_DistancePixelLimit() * .9f);
	}

	if (changedOptimization)
	{
		(void)game.Apply_RenderOptimizationSettings(optimization);
	}

	if (changedVisibility)
	{
		(void)game.Apply_MapVisibilitySettings(visibility);
	}

	ImGui::EndDisabled();
	benchmark.Render_ProfilerCullingMeasurement(&profiler, profiles);

	if (ImGui::CollapsingHeader("공통 준비 비용 · 캐시"))
	{
		const auto& work = m_LatestFrame.CpuWork[static_cast<size_t>(Engine::EProfilerWork::MapBatchVisibility)];

		if (m_bLiveValid && work.Calls)
		{
			ImGui::Text(
				"메인 맵 가시성 준비 %.3f ms / %llu회 (공통 고정 계측)",
				work.CpuMs,
				static_cast<unsigned long long>(work.Calls));
		}

		for (const char_t* name :
			 {"Render.FinalCameraSubmission",
			  "Map.Visibility.Prepare",
			  "Map.Visibility.Dispatch",
			  "Map.Visibility.Join",
			  "Map.Batch.CullAndPack",
			  "Render.MapOcclusion.Rasterize",
			  "Render.MapOcclusion.Test",
			  "Render.GpuScene.Prepare"})
		{
			if (const auto milliseconds = cpuMs(name))
			{
				ImGui::Text("%s: %.3f ms", Scope_Description(name), *milliseconds);
			}
		}

		if (m_bLiveValid)
		{
			ImGui::Text(
				"가시성 재계산 %llu / 재사용 %llu · 가림 캐시 %llu",
				count(Counter::MapBatchVisibilityRebuilds),
				count(Counter::MapBatchVisibilityCacheHits),
				count(Counter::MapOcclusionCacheHits));
		}
	}
}

// 완료 시간이 임계치를 넘은 작업을 최신순으로 표시해 장시간 호출을 확인하게 한다.
void CProfilerTool::Render_LongOperations()
{
	ImGui::Text("완료 호출 ≥ %.0f ms · 최신순", Engine::CProfiler::LONG_OPERATION_THRESHOLD_MS);

	if (!ImGui::BeginTable("##LongOperations", 4, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0.f, 0.f), 680.f))
	{
		return;
	}

	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn("구간", ImGuiTableColumnFlags_WidthStretch, 3.f);

	for (const char* label : {"스레드", "소요 ms", "완료 프레임"})
	{
		ImGui::TableSetupColumn(label);
	}

	ImGui::TableHeadersRow();

	// 판단 1. 긴 작업 이력은 가장 최근에 끝난 항목부터 보여 준다. 역방향으로 순회하면서 현재 이름 필터를 적용한다.
	for (auto row = m_LongOperations.rbegin(); row != m_LongOperations.rend(); ++row)
	{
		if (!Contains_CaseInsensitive(Scope_Name(row->NameId), m_Filter.data()) &&
			!Contains_CaseInsensitive(Scope_Description(Scope_Name(row->NameId)), m_Filter.data()))
		{
			continue;
		}

		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		Scope_Label(Scope_Name(row->NameId));
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(Thread_Label(row->ThreadId).c_str());
		ImGui::TableNextColumn();
		ImGui::Text("%.3f", row->DurationMs);
		ImGui::TableNextColumn();
		ImGui::Text("%llu", static_cast<unsigned long long>(row->FrameNumber));
	}

	ImGui::EndTable();
}

void CProfilerTool::Render_Counters() const
{
	// 판단 1. 고정 CPU 작업은 상세 수집과 독립이다. 호출은 시도 횟수이고 미제출 모델은 화면 밖 확정이 아니다. 생산자 없는 예약 카운터는 미계측으로 유지한다.
	if (!m_bLiveValid)
	{
		ImGui::TextDisabled("수집된 프레임이 없습니다.");
		return;
	}

	if (!ImGui::BeginChild("##WorkloadScroll"))
	{
		ImGui::EndChild();
		return;
	}

	const auto& animation = m_Live.Animation;
	ImGui::Text("CPU 프레임 %llu", static_cast<unsigned long long>(m_Live.FrameNumber));

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##CpuWorkCategories", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
	{
		ImGui::TableSetupColumn("CPU 작업");
		ImGui::TableSetupColumn("최근 프레임 호출");
		ImGui::TableSetupColumn("전체 ms");
		ImGui::TableHeadersRow();

		for (size_t i = 0; i < m_Live.CpuWork.size(); ++i)
		{
			const auto& work = m_Live.CpuWork[i];
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			Scope_Label(Engine::CProfiler::Get_WorkName(static_cast<Engine::EProfilerWork>(i)));
			ImGui::TableNextColumn();
			ImGui::Text("%llu", static_cast<unsigned long long>(work.Calls));
			ImGui::TableNextColumn();
			ImGui::Text("%.3f", work.CpuMs);
		}

		ImGui::EndTable();
	}

	ImGui::Text(
		"애니메이션 평가 %.3f ms | 호출 %llu / 모델 %llu",
		animation.CpuMs,
		static_cast<unsigned long long>(animation.UpdateCalls),
		static_cast<unsigned long long>(animation.UpdatedModels));
	ImGui::Text(
		"갱신 후 미제출: 모델 %llu / %.3f ms",
		static_cast<unsigned long long>(animation.NotSubmittedUpdatedModels),
		animation.NotSubmittedCpuMs);

	if (animation.DroppedSamples)
	{
		ImGui::Text(
			"애니메이션 표본 상한: 이 프레임 %llu개 누락",
			static_cast<unsigned long long>(animation.DroppedSamples));
	}

	if (m_Live.GpuValid)
	{
		ImGui::Text(
			"GPU 프레임 %llu: IA 입력 정점 %llu | VS 호출 %llu | PS 호출 %llu | 입력 primitive %llu",
			static_cast<unsigned long long>(m_Live.GpuFrameNumber),
			static_cast<unsigned long long>(m_Live.Pipeline.IAVertices),
			static_cast<unsigned long long>(m_Live.Pipeline.VSInvocations),
			static_cast<unsigned long long>(m_Live.Pipeline.PSInvocations),
			static_cast<unsigned long long>(m_Live.Pipeline.IAPrimitives));
	}

	if (ImGui::BeginTable("##WorkCounters", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
	{
		ImGui::TableSetupColumn("작업 항목");
		ImGui::TableSetupColumn("최근 CPU 프레임");
		ImGui::TableHeadersRow();

		for (size_t i = 0; i < std::size(COUNTER_LABELS); ++i)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(COUNTER_LABELS[i]);
			ImGui::TableNextColumn();

			if (i == static_cast<size_t>(Engine::EProfilerCounter::TextureContentHits) ||
				i == static_cast<size_t>(Engine::EProfilerCounter::TextureEstimatedGpuBytes) ||
				i == static_cast<size_t>(Engine::EProfilerCounter::IndirectDrawCalls) ||
				i == static_cast<size_t>(Engine::EProfilerCounter::IndirectIndexUpperBound))
			{
				ImGui::TextDisabled("미계측");
			}
			else
			{
				ImGui::Text("%llu", static_cast<unsigned long long>(m_Live.Counters[i]));
			}
		}

		ImGui::EndTable();
	}

	ImGui::EndChild();
}

// true 값을 m_bCaptureFilesLoaded에 기록한다.
bool_t CProfilerTool::Refresh_CaptureFiles()
{
	// 판단 1. m_CaptureFiles의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
	m_bCaptureFilesLoaded = true;

	if (!CProfilerCaptureIO::List_JsonFiles(
			CProfilerCaptureIO::Get_CaptureDirectory(),
			m_CaptureFiles,
			&m_strCaptureFilesStatus))
	{
		return false;
	}

	if (std::none_of(
			m_CaptureFiles.begin(),
			m_CaptureFiles.end(),
			[&](const auto& file)
			{
				return file.StableId == m_strSelectedCaptureId;
			}))
	{
		m_strSelectedCaptureId.clear();
	}

	return true;
}

// 화면의 “목록 새로고침” 항목의 입력 분기에서 Refresh_CaptureFiles를 호출해 편집 명령을 적용한다.
void CProfilerTool::Render_CaptureFiles()
{
	// 판단 1. ‘목록 새로고침’에 선택 입력이 들어온 프레임에만 Refresh_CaptureFiles을 호출한다.
	if (ImGui::Button("목록 새로고침"))
	{
		Refresh_CaptureFiles();
	}

	Continue_ControlRow("선택 JSON 삭제");

	const auto selected = std::find_if(
		m_CaptureFiles.begin(),
		m_CaptureFiles.end(),
		[&](const auto& file)
		{
			return file.StableId == m_strSelectedCaptureId;
		});

	ImGui::BeginDisabled(selected == m_CaptureFiles.end() || m_Exporter.IsSaving());

	if (ImGui::Button("선택 JSON 삭제") && selected != m_CaptureFiles.end())
	{
		const FProfilerCaptureFile file = *selected;
		string error;

		if (CProfilerCaptureIO::Delete_JsonFile(CProfilerCaptureIO::Get_CaptureDirectory(), file, &error))
		{
			m_strSelectedCaptureId.clear();
			std::erase_if(
				m_CaptureFiles,
				[&](const auto& row)
				{
					return row.StableId == file.StableId;
				});

			const bool refreshed = Refresh_CaptureFiles();

			m_strCaptureFilesStatus =
				"Deleted " + file.DisplayName + (refreshed ? string{} : ". Refresh failed: " + m_strCaptureFilesStatus);
		}
		else
		{
			m_strCaptureFilesStatus = error;
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("파일 %zu개", m_CaptureFiles.size());

	if (!m_strCaptureFilesStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strCaptureFilesStatus.c_str());
	}

	if (!ImGui::BeginTable("##SavedCaptures", 3, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0.f, 0.f), 650.f))
	{
		return;
	}

	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn("파일", ImGuiTableColumnFlags_WidthStretch, 5.f);
	ImGui::TableSetupColumn("크기 (KiB)");
	ImGui::TableSetupColumn("수정 시각");
	ImGui::TableHeadersRow();
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(m_CaptureFiles.size()));

	while (clipper.Step())
	{
		for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
		{
			const auto& file = m_CaptureFiles[static_cast<size_t>(i)];
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::PushID(file.StableId.c_str());

			const ImVec2 labelPosition = ImGui::GetCursorScreenPos();

			if (ImGui::Selectable(
					"##CaptureFile",
					file.StableId == m_strSelectedCaptureId,
					ImGuiSelectableFlags_SpanAllColumns,
					ImVec2(0.f, ImGui::GetTextLineHeight())))
			{
				m_strSelectedCaptureId = file.StableId;
			}

			ImGui::GetWindowDrawList()->AddText(
				labelPosition,
				ImGui::GetColorU32(ImGuiCol_Text),
				file.DisplayName.c_str());
			ImGui::PopID();
			ImGui::TableNextColumn();
			ImGui::Text("%.1f", file.SizeBytes / 1024.0);
			ImGui::TableNextColumn();

			const FILETIME utc{static_cast<DWORD>(file.LastWriteTicks), static_cast<DWORD>(file.LastWriteTicks >> 32u)};
			FILETIME local{};
			SYSTEMTIME time{};

			if (FileTimeToLocalFileTime(&utc, &local) && FileTimeToSystemTime(&local, &time))
			{
				ImGui::Text(
					"%04u-%02u-%02u %02u:%02u:%02u",
					time.wYear,
					time.wMonth,
					time.wDay,
					time.wHour,
					time.wMinute,
					time.wSecond);
			}
			else
			{
				ImGui::TextDisabled("--");
			}
		}
	}

	ImGui::EndTable();
}

// 반환할 context의 Valid에 true를 기록한다. ShadowEnabled에는 shadow.bEnabled를 대응시킨다.
Client::FProfilerCaptureContext CProfilerTool::Sample_Context() const
{
	auto& game = Engine::CGameInstance::Get();

	auto context = m_CaptureContext;
	context.Valid = true;
	context.LevelId = game.Get_CurrentLevelID();
	context.LowGeometryPreparation.reset();

	// 판단 1. 베른에서만 얻을 수 있는 진단 문맥은 현재 레벨이 베른일 때 수집한다. 다른 레벨의 프레임에 베른 상태를 붙이지 않는다.
	if (context.LevelId == ETOUI(LEVEL::BERN))
	{
		if (auto* bern = CLevel_Bern::Get_Active())
		{
			context.LowGeometryPreparation =
				bern->Get_GeometryDiagnosticMapAssetManager().Get_ColorProxyPreparationDiagnostics();
		}
	}

	const HWND foregroundWindow = GetForegroundWindow();
	DWORD foregroundProcessId = 0;
	context.ClientWindowForeground = foregroundWindow == g_hWnd;
	context.ProcessForeground = nullptr != foregroundWindow &&
								0 != GetWindowThreadProcessId(foregroundWindow, &foregroundProcessId) &&
								GetCurrentProcessId() == foregroundProcessId;
	context.WindowMinimized = CClientWindowDisplay::Is_Minimized();

	const auto& userSettings = CUserSettings::Get();
	context.ForegroundFpsLimit = userSettings.Get_FrameLimit(true);
	context.BackgroundFpsLimit = userSettings.Get_FrameLimit(false);
	context.EffectiveFpsLimit = userSettings.Get_FrameLimit(context.ProcessForeground);

	const auto viewport = game.Get_ViewportSize();
	context.Viewport = {viewport.x, viewport.y};

	if (const auto* camera = game.Get_CamPosition())
	{
		context.CameraPosition = {camera->x, camera->y, camera->z, camera->w};
	}

	if (const auto* view = game.Get_Transform(Engine::D3DTS::VIEW))
	{
		std::memcpy(context.ViewMatrix.data(), view, sizeof(*view));
	}

	if (const auto* projection = game.Get_Transform(Engine::D3DTS::PROJ))
	{
		std::memcpy(context.ProjectionMatrix.data(), projection, sizeof(*projection));
	}

	const auto& shadow = game.Get_ShadowLightDesc().Settings;
	context.ShadowEnabled = shadow.bEnabled;
	context.ShadowWidth = shadow.fOrthographicWidth;
	context.ShadowHeight = shadow.fOrthographicHeight;
	context.ShadowStrength = shadow.fStrength;

	const auto quality = game.Get_RenderQualitySettings();
	context.SSAOEnabled = quality.bSSAOEnabled;
	context.BloomEnabled = quality.bBloomEnabled;
	context.FXAAEnabled = quality.bFXAAEnabled;
	auto& options = context.RenderingOptions;
	options.clear();
	context.RenderingAssets.clear();
	options["Texture.minimumMip"] = quality.iTextureMinMip;

	const auto visibility = game.Get_MapVisibilitySettings();
	options["MapVisibility.parallelPreparation"] = visibility.ParallelPreparationEnabled;
	options["MapVisibility.gpuVisibility"] = visibility.GpuVisibilityEnabled;
	options["MapVisibility.gpuHiZ"] = visibility.GpuHiZEnabled;
	options["MapVisibility.largeStructureMaxPixels"] = 2.f;
	options["MapVisibility.occlusion"] = visibility.OcclusionEnabled;
	options["Camera.bernEntranceAuthoredFovYDegrees"] = CLevel_Bern::Get_EntranceCinematicAuthoredFovYDegrees();
	options["Camera.bernEntranceFovYOverrideEnabled"] = CLevel_Bern::Get_EntranceCinematicFovYOverride().has_value();

	if (const auto fov = CLevel_Bern::Get_EntranceCinematicFovYOverride())
	{
		options["Camera.bernEntranceFovYOverrideDegrees"] = *fov;
	}

	options["MapVisibility.occlusionPolicyAllowed"] = visibility.OcclusionEnabled &&
													  game.Get_CurrentLevelID() == ETOUI(LEVEL::BERN) &&
													  !game.Is_SceneEnvironmentReplaced();
	options["Optimization.frustum"] = game.Get_RenderOptimizationSettings().FrustumEnabled;
	options["MapVisibility.distance"] = visibility.DistanceEnabled;
	options["MapVisibility.distanceScale"] = visibility.DistanceScale;
	options["MapVisibility.distanceMaxPixels"] = visibility.DistanceMaxPixels;
	options["MapVisibility.distanceEffectiveMaxPixels"] = visibility.Get_DistancePixelLimit();

	const auto vector3 = [&](const string& key, const auto& value)
	{
		options[key + ".x"] = value.x;
		options[key + ".y"] = value.y;
		options[key + ".z"] = value.z;
	};
	const auto vector4 = [&](const string& key, const auto& value)
	{
		vector3(key, value);
		options[key + ".w"] = value.w;
	};

	options["SSAO.radius"] = quality.fSSAORadius;
	options["SSAO.bias"] = quality.fSSAOBias;
	options["SSAO.intensity"] = quality.fSSAOIntensity;
	options["SSAO.power"] = quality.fSSAOPower;
	options["SSAO.distanceFade"] = quality.fSSAODistanceFade;
	options["SSAO.samples"] = quality.iSSAOSampleCount;
	options["SSGI.enabled"] = quality.bSSGIEnabled;
	options["SSGI.strength"] = quality.fSSGIStrength;
	options["SSGI.radius"] = quality.fSSGIRadius;
	options["SSGI.samples"] = quality.iSSGISampleCount;
	options["SSGI.halfResolution"] = quality.bSSGIHalfResolution;
	options["dof.enabled"] = quality.bDepthOfFieldEnabled;
	options["dof.focusDistance"] = quality.fDepthOfFieldFocusDistance;
	options["dof.focusRange"] = quality.fDepthOfFieldFocusRange;
	options["dof.maxBlurPixels"] = quality.fDepthOfFieldMaxBlurPixels;
	options["cameraMotionBlur.enabled"] = quality.bCameraMotionBlurEnabled;
	options["cameraMotionBlur.shutterFraction"] = quality.fCameraMotionBlurShutterFraction;
	options["cameraMotionBlur.maxPixels"] = quality.fCameraMotionBlurMaxPixels;
	options["SSR.enabled"] = quality.bSSREnabled;
	options["SSR.strength"] = quality.fSSRStrength;
	options["SSR.maxDistance"] = quality.fSSRMaxDistance;
	options["SSR.thickness"] = quality.fSSRThickness;
	options["SSR.steps"] = quality.iSSRStepCount;
	options["Bloom.threshold"] = quality.fBloomThreshold;
	options["Bloom.softKnee"] = quality.fBloomSoftKnee;
	options["Bloom.intensity"] = quality.fBloomIntensity;
	options["Bloom.scatter"] = quality.fBloomScatter;
	vector4("Bloom.tint", quality.vBloomTint);
	options["Tone.exposure"] = quality.fExposure;
	options["Tone.whitePoint"] = quality.fWhitePoint;
	options["Tone.gamma"] = quality.fGamma;
	options["Tone.sceneDesaturation"] = quality.fSceneDesaturation;
	options["ColorFilter.type"] = quality.iColorFilterType;
	options["ColorFilter.strength"] = quality.fColorFilterStrength;
	options["FXAA.subpixel"] = quality.fFXAASubpixel;
	options["FXAA.edgeThreshold"] = quality.fFXAAEdgeThreshold;
	options["FXAA.edgeThresholdMin"] = quality.fFXAAEdgeThresholdMin;
	options["Shadow.near"] = shadow.fNear;
	options["Shadow.far"] = shadow.fFar;
	options["Shadow.depthBias"] = shadow.fDepthBias;
	options["Shadow.normalBias"] = shadow.fNormalBias;
	options["Shadow.dynamicBakedStrength"] = shadow.fDynamicBakedStrength;
	options["Shadow.PCFRadius"] = shadow.iPCFFilterRadius;

	const auto& source = quality.SourcePostProcess;
	options["SourcePost.enabled"] = source.bEnabled;
	options["SourcePost.scale"] = source.fToneScale;
	options["SourcePost.range"] = source.fToneRange;
	options["SourcePost.toe"] = source.fToneToe;
	options["SourcePost.desaturation"] = source.fDesaturation;
	vector3("SourcePost.highlights", source.vHighlights);
	vector3("SourcePost.midtones", source.vMidtones);
	vector3("SourcePost.shadows", source.vShadows);
	vector3("SourcePost.colorize", source.vColorize);
	options["SourcePost.LUTCount"] = double(source.LutLayers.size());

	for (size_t i = 0; i < (std::min)(source.LutLayers.size(), size_t(32)); ++i)
	{
		const auto name = "LUT." + std::to_string(i);
		options[name + ".weight"] = source.LutLayers[i].fWeight;
		context.RenderingAssets[name] = source.LutLayers[i].pLut ? source.LutLayers[i].pLut->strAssetId : "neutral";
	}

	const auto material = game.Get_MaterialRenderSettings();
	options["Material.source"] = material.bUseSourceMaterials;
	options["Material.debugView"] = static_cast<uint32_t>(material.eDebugView);
	options["MapPBR.enabled"] = material.MapPBR.bEnabled;
	options["MapPBR.level"] = material.MapPBR.iLevel;
	vector4("MapPBR.contribution", material.MapPBR.vContributionScale);
	vector4("MapPBR.surface", material.MapPBR.vSurfaceParameters);
	options["Material.sourceNormalScale"] = material.MapPBR.fSourceNormalScale;
	vector4("MapPBR.lightingComparison", material.MapPBR.vLightingComparison);
	options["MapPBR.cubeDiffuseScale"] = material.MapPBR.fCubeDiffuseScale;

	const auto environment = game.Get_RenderEnvironment();

	vector4("Environment.color", environment.vColor);
	vector4("Environment.rotationIntensity", environment.vRotationIntensity);
	options["Environment.diffuseIntensity"] = environment.fDiffuseIntensity;
	options["Environment.sourcePBRIndirect"] = environment.bUseSourcePBRIndirect;
	context.RenderingAssets["Environment.cube"] = Capture_PathLabel(std::filesystem::path(environment.strCubePath));

	const auto fog = game.Get_HeightFogSettings();
	options["Fog.enabled"] = fog.bEnabled;
	options["Fog.sourceExponential"] = fog.bSourceExponential;
	vector4("Fog.color", fog.vColor);
	vector4("Fog.inscattering", fog.vInscatteringColor);
	vector4("Fog.lightDirection", fog.vFogLightDirection);
	options["Fog.density"] = fog.fDensity;
	options["Fog.heightFalloff"] = fog.fHeightFalloff;
	options["Fog.topHeight"] = fog.fTopHeight;
	options["Fog.startDistance"] = fog.fStartDistance;
	options["Fog.maximumOpacity"] = fog.fMaximumOpacity;
	options["Fog.driftSpeed"] = fog.fDriftSpeed;
	options["Fog.driftHeightAmplitude"] = fog.fDriftHeightAmplitude;
	options["Fog.driftDensityAmplitude"] = fog.fDriftDensityAmplitude;
	options["Fog.coveragePercent"] = fog.fCoveragePercent;
	options["Fog.windDirectionX"] = fog.fWindDirectionX;
	options["Fog.windDirectionZ"] = fog.fWindDirectionZ;
	options["Fog.windSpeed"] = fog.fWindSpeed;
	options["Fog.patchScale"] = fog.fPatchScale;
	options["Fog.patchSoftness"] = fog.fPatchSoftness;

	return context;
}

// 최신 프레임 추적 선택과 비교 대상 프레임을 반영하고 프레임별 차이를 비교 행으로 표시한다.
void CProfilerTool::Render_FrameChanges(Engine::CProfiler& profiler)
{
	// 판단 1. ‘최신 프레임’의 값이 실제로 바뀐 경우에만 m_bComparisonRefresh에 true 값을 저장한다.
	if (ImGui::Checkbox("최신 프레임", &m_bFollowComparisonFrames))
	{
		m_bComparisonRefresh = true;
	}

	Continue_ControlRow("새로고침");

	const bool refresh = ImGui::Button("새로고침");

	if (refresh || (m_bComparisonRefresh && m_bFollowComparisonFrames) || m_FrameComparisonSnapshot.Frames.empty())
	{
		// Engine::CProfilerScope scope(&profiler, "Profiler.Comparison.FrameSnapshot");
		m_FrameComparisonSnapshot = profiler.Snapshot(static_cast<size_t>((std::max)(2, m_iWindowFrameInput)));
		m_iComparisonFrame = static_cast<int>(m_FrameComparisonSnapshot.Frames.size()) - 1;
		m_iComparedFrame = -1;
		m_bComparisonRefresh = false;
	}

	if (m_FrameComparisonSnapshot.Frames.empty())
	{
		ImGui::TextUnformatted("수집된 완료 프레임이 없습니다.");
		return;
	}

	ImGui::TextUnformatted("프레임 선택");
	ImGui::SetNextItemWidth(-1.f);
	m_iComparisonFrame =
		(std::clamp)(m_iComparisonFrame, 0, static_cast<int>(m_FrameComparisonSnapshot.Frames.size()) - 1);

	if (ImGui::SliderInt(
			"##ComparisonFrame",
			&m_iComparisonFrame,
			0,
			static_cast<int>(m_FrameComparisonSnapshot.Frames.size()) - 1))
	{
		m_bFollowComparisonFrames = false;
	}

	if (m_iComparedFrame != m_iComparisonFrame)
	{
		// Engine::CProfilerScope scope(&profiler, "Profiler.Comparison.FramePair");
		FProfilerComparisonCapture staged =
			BuildComparisonFramePair(m_FrameComparisonSnapshot, static_cast<size_t>(m_iComparisonFrame));
		array<FComparisonMeans, 2> means;

		if (m_iComparisonFrame > 0)
		{
			means[0] = BuildSingleFrameMeans(staged.Frames.front());
		}

		means[1] = BuildSingleFrameMeans(staged.Frames.back());
		m_ComparisonFrames = std::move(staged);
		m_FrameComparisonMeans = std::move(means);
		m_FrameComparisonRows.Dirty = true;
		m_iComparedFrame = m_iComparisonFrame;
	}

	const auto& current = m_ComparisonFrames.Frames.back();
	ImGui::Text(
		"선택 B #%llu | %s | 상세 %s",
		static_cast<unsigned long long>(current.Number),
		ComparisonGpuStatus(current.GpuStatus),
		!current.DetailKnown ? "미계측"
		: current.Detailed   ? "ON"
							 : "OFF");

	if (m_iComparisonFrame == 0)
	{
		ImGui::TextUnformatted("이전 보관 프레임 없음: A와 차이는 미계측입니다.");
	}
	else
	{
		const auto& previous = m_ComparisonFrames.Frames.front();
		ImGui::Text(
			"이전 A #%llu | %s",
			static_cast<unsigned long long>(previous.Number),
			ComparisonGpuStatus(previous.GpuStatus));

		if (previous.Number + 1 != current.Number)
		{
			ImGui::TextColored(
				ImVec4(1.f, .65f, .3f, 1.f),
				"보관 프레임 번호 사이에 공백이 있습니다. 연속 실행 1프레임 차이가 아닙니다.");
		}
	}

	RenderComparisonTables(
		m_FrameComparisonMeans[0],
		m_FrameComparisonMeans[1],
		m_Filter.data(),
		m_iFrameMetric,
		m_FrameComparisonRows,
		profiler,
		&current);
}

void CProfilerTool::Render_Comparison(Engine::CProfiler& profiler)
{
	// A/B는 독립 스냅샷이다. 서로 다른 장면·카메라·수집 분모의 차이를 단일 옵션의 인과 효과로 해석하지 않는다.
	for (size_t side = 0; side < m_Baselines.size(); ++side)
	{
		ImGui::PushID(static_cast<int>(side));
		ImGui::SetNextItemWidth(-1.f);
		ImGui::InputTextWithHint(
			"##BaselineName",
			side ? "B 이름 / 현재 장면" : "A 이름 / 기준 장면",
			m_BaselineLabels[side].data(),
			m_BaselineLabels[side].size());

		if (ImGui::Button(side ? "현재 → B" : "현재 → A"))
		{
			// Engine::CProfilerScope scope(&profiler, "Profiler.Comparison.Snapshot");
			auto snapshot = profiler.Snapshot(static_cast<size_t>((std::max)(1, m_iWindowFrameInput)));

			if (snapshot.Frames.empty())
			{
				m_ComparisonStatus = "완료 프레임이 없어 이전 기준을 유지했습니다.";
			}
			else
			{
				auto label = string(m_BaselineLabels[side].data());

				if (label.empty())
				{
					label = side ? "B 현재 장면" : "A 기준 장면";
				}

				auto staged = CProfilerCaptureIO::Build_Comparison(snapshot, Sample_Context(), std::move(label));
				auto means = CProfilerCaptureIO::Compare_Means(staged);

				m_Baselines[side] = std::move(staged);
				m_BaselineMeans[side] = std::move(means);
				m_BaselineRows.Dirty = true;
				m_ComparisonStatus = "기준 보관 완료";
			}
		}

		Continue_ControlRow(side ? "JSON → B" : "JSON → A");

		const auto selected = std::find_if(
			m_CaptureFiles.begin(),
			m_CaptureFiles.end(),
			[&](const auto& file)
			{
				return file.StableId == m_strSelectedCaptureId;
			});

		ImGui::BeginDisabled(selected == m_CaptureFiles.end() || m_Exporter.IsSaving());

		if (ImGui::Button(side ? "JSON → B" : "JSON → A") && selected != m_CaptureFiles.end())
		{
			FProfilerComparisonCapture staged;
			string error;

			if (CProfilerCaptureIO::Load_Comparison(
					CProfilerCaptureIO::Get_CaptureDirectory(),
					*selected,
					staged,
					&error))
			{
				if (m_BaselineLabels[side][0])
				{
					staged.Label = m_BaselineLabels[side].data();
				}

				auto means = CProfilerCaptureIO::Compare_Means(staged);

				m_Baselines[side] = std::move(staged);
				m_BaselineMeans[side] = std::move(means);
				m_BaselineRows.Dirty = true;
				m_ComparisonStatus = "JSON 기준 불러오기 완료";
			}
			else
			{
				m_ComparisonStatus = "불러오기 실패: 이전 기준 유지. " + error;
			}
		}

		ImGui::EndDisabled();

		// 판단 1. selected가 m_CaptureFiles의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (selected != m_CaptureFiles.end())
		{
			ImGui::TextDisabled("선택 JSON: %s", selected->DisplayName.c_str());
		}

		ImGui::PopID();
	}

	if (!m_ComparisonStatus.empty())
	{
		ImGui::TextWrapped("%s", m_ComparisonStatus.c_str());
	}

	if (m_Baselines[0].Frames.empty() || m_Baselines[1].Frames.empty())
	{
		ImGui::TextUnformatted("A · B 기준 필요");
		return;
	}

	RenderComparisonConditions(m_Baselines[0], m_Baselines[1]);
	ImGui::Separator();
	RenderComparisonTables(
		m_BaselineMeans[0],
		m_BaselineMeans[1],
		m_Filter.data(),
		m_iBaselineMetric,
		m_BaselineRows,
		profiler);
}

void CProfilerTool::Render_Candidates(Engine::CProfiler& profiler)
{
	// 임계값은 후보 표시만 바꾸며 렌더 옵션을 변경하지 않는다. 관측값은 원인을 확정하지 않으므로 CPU/GPU/간격/작업량의 실제 표본을 각각 유지한다.
	Refresh_RecentFrames(profiler);

	const int selected = ProfilerLatestObservableFrame(m_RecentFrameSnapshot);

	if (selected < 0)
	{
		ImGui::TextUnformatted("완료 프레임이 없어 후보를 판단하지 않습니다.");
		return;
	}

	ImGui::SetNextItemWidth(120.f);
	ImGui::InputFloat("FPS 기준", &m_fCandidateTargetFps, 1.f, 10.f, "%.1f");
	Continue_ControlRow("draw 기준", 120.f);
	ImGui::SetNextItemWidth(120.f);
	ImGui::InputInt("draw 기준", &m_iCandidateDrawThreshold, 100, 1000);

	// 판단 1. m_fCandidateTargetFps가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(m_fCandidateTargetFps))
	{
		m_fCandidateTargetFps = 60.f;
	}

	m_fCandidateTargetFps = (std::clamp)(m_fCandidateTargetFps, 1.f, 1000.f);
	m_iCandidateDrawThreshold = (std::clamp)(m_iCandidateDrawThreshold, 1, 10000000);

	const auto& frame = m_RecentFrameSnapshot.Frames[static_cast<size_t>(selected)];
	const auto evidence = ProfilerAssessCandidates(
		frame,
		1000.0 / m_fCandidateTargetFps,
		static_cast<uint64_t>(m_iCandidateDrawThreshold));

	ImGui::TextWrapped(
		"프레임 #%llu | 검토 예산 %.3f ms | CPU %.3f ms | GPU %s",
		static_cast<unsigned long long>(frame.FrameNumber),
		evidence.TargetMs,
		frame.CpuFrameMs,
		ComparisonGpuStatus(frame.GpuStatus));
	ImGui::TextWrapped(
		"최근 CPU 완료 #%llu보다 %llu 프레임 지연 | %s",
		static_cast<unsigned long long>(m_RecentFrameSnapshot.Frames.back().FrameNumber),
		static_cast<unsigned long long>(m_RecentFrameSnapshot.Frames.back().FrameNumber - frame.FrameNumber),
		frame.GpuValid ? "CPU/GPU 동일 프레임" : "GPU 대기 · 미계측");

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##CandidateExperiments",
			3,
			TABLE_FLAGS | ImGuiTableFlags_ScrollX,
			ImVec2(0.f, 330.f),
			650.f))
	{
		ImGui::TableSetupColumn("항목", ImGuiTableColumnFlags_WidthFixed, 160.f);
		ImGui::TableSetupColumn("판정", ImGuiTableColumnFlags_WidthFixed, 110.f);
		ImGui::TableSetupColumn("관측값", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableHeadersRow();

		const auto row = [&](const char* name, bool candidate, const string& observed)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(name);
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(candidate ? "후보" : "미충족 · 보류");
			ImGui::TableNextColumn();
			ImGui::TextWrapped("%s", observed.c_str());
		};
		const auto ms = [](double value)
		{
			char text[40];
			std::snprintf(text, sizeof(text), "%.3f ms", value);
			return string(text);
		};

		row("CPU 경과", evidence.CpuOverBudget, "전체 " + ms(frame.CpuFrameMs) + " / 예산 " + ms(evidence.TargetMs));
		row("GPU 경과",
			evidence.GpuOverBudget,
			frame.GpuValid ? "원래 프레임 GPU " + ms(frame.GpuFrameMs) : ComparisonGpuStatus(frame.GpuStatus));
		row("프레임 사이 간격",
			evidence.GapLarge,
			"이전 CPU " + ms(frame.PreviousCpuFrameMs) + " + gap " + ms(frame.FrameGapMs));
		row("미제출 애니메이션",
			evidence.AnimationNotSubmitted,
			"모델 " + std::to_string(frame.Animation.NotSubmittedUpdatedModels) + " / CPU " +
				ms(frame.Animation.NotSubmittedCpuMs));
		row("많은 제출",
			evidence.ManySubmissions,
			"Engine + ImGui draw " + std::to_string(evidence.DrawCalls) + " / 검토 기준 " +
				std::to_string(m_iCandidateDrawThreshold));
		row("계측 범위",
			evidence.MissingCoverage,
			"CPU 누락 " + std::to_string(frame.DroppedCpuScopes) + " / GPU 누락 " +
				std::to_string(frame.DroppedGpuScopes) + " / 상세 " + (frame.DetailedCpuScopes ? "ON" : "OFF") +
				" / GPU 패스 " + (frame.GpuScopesSupported ? "지원" : "미지원"));
		ImGui::EndTable();
	}
}

// 호출 위치 · CProfilerTool::Scope_Label
const char* CProfilerTool::Scope_Description(string_view name)
{
	// CProfilerTool::Scope_Description의 labels 표에서 한 행을 구성한다. Name, Description를 같은 행에서 읽는다.
	// 판단 1. 프로파일러 구간 이름으로 화면 설명을 찾고 등록되지 않은 이름에는 공통 계측 설명을 제공한다.
	struct FLabel
	{
		string_view Name;
		const char* Description;
	};
	static constexpr FLabel labels[] = {
		{"Client.Update", "클라이언트 전체 갱신"},
		{"Client.Render", "클라이언트 렌더 제출"},
		{"Render.World", "월드 렌더 제출"},
		{"Render.Draw", "렌더 패스 전체"},
		{"Render.FinalCameraSubmission", "최종 카메라 가시성·제출"},
		{"Render.MapOcclusion", "맵 CPU 가림 처리 전체"},
		{"Render.MapOcclusion.Rasterize", "맵 CPU 가림 깊이 생성"},
		{"Render.MapOcclusion.Test", "맵 CPU 가림 검사·제외 집계"},
		{"Map.Visibility.Prepare", "맵 CPU 준비·분배 전체"},
		{"Map.Visibility.Dispatch", "맵 CPU 작업 실행·동기화"},
		{"Map.Visibility.Join", "맵 CPU worker 잔여 대기"},
		{"Map.Visibility.Worker", "맵 CPU 보조 스레드 계산"},
		{"Render.SubmitFrameProviders", "프레임 제공자 제출"},
		{"Render.NonBlend", "불투명 메시·G-buffer"},
		{"Render.Shadow", "그림자 전체"},
		{"Render.Shadow.CacheAdmission", "그림자 캐시 조건 확인"},
		{"Render.Shadow.CacheCopy", "그림자 캐시 복사"},
		{"Render.Shadow.StaticBuild", "정적 그림자 생성"},
		{"Render.Shadow.Dynamic", "동적 그림자 생성"},
		{"Render.SSAO", "화면 공간 주변 차폐"},
		{"Render.Lights", "월드 직접광 합산"},
		{"Render.SSGI", "실험 화면 공간 간접광"},
		{"Render.SSGI.GatherHalf", "GI 절반 해상도 계산"},
		{"Render.SSGI.ResolveHalf", "GI 경계 보존 합성"},
		{"Render.SSR", "실험 화면 공간 반사"},
		{"Render.ScreenSpaceLighting", "실험 화면 공간 조명 전체"},
		{"Render.ScreenSpaceLighting.Copy", "화면 공간 조명 입력 복사"},
		{"Render.Lights.WorldReceivers", "일반 수광체 직접광"},
		{"Render.Lights.CharacterReceivers", "캐릭터 수광체 직접광"},
		{"Render.Lights.StageAndSubmit", "광원 컬링·레코드 구성·제출"},
		{"Render.Lights.UploadAndDraw", "광원 상수 바인딩·draw 제출"},
		{"Render.SceneHDR", "HDR 장면 합성 전체"},
		{"Render.Combined", "직접광·베이크·환경광 합성"},
		{"Render.NonLight", "비조명 재질"},
		{"Render.Blend", "투명 메시·이펙트"},
		{"Render.ScreenPosts", "화면 후처리"},
		{"Render.Bloom", "빛 번짐"},
		{"Render.Final", "톤 매핑·색보정·최종 출력"},
		{"Render.DisplayOverlays", "출력 오버레이"},
		{"Render.UI", "제품 UI"},
		{"Render.UIText", "제품 글자"},
		{"Render.Debug", "디버그 도형"},
		{"Render.Picking", "선택 피킹"},
		{"Render.Priority", "우선 렌더"},
		{"Render.Present", "화면 제출·드라이버 대기"},
		{"Render.BeginFrame", "프레임 준비"},
		{"Render.Portraits", "캐릭터 초상 렌더"},
		{"Render.BossShowcase", "보스 연출"},
		{"Render.SceneColorSnapshot", "장면 색 스냅샷 준비"},
		{"Render.SceneColorCopy", "장면 색 GPU 복사"},
		{"MainApp.InputAndUI.Update", "입력·UI 갱신"},
		{"MainApp.Engine.Update", "엔진 갱신"},
		{"MainApp.Presentation.Prepare", "표현 리소스 준비"},
		{"MainApp.DebugTools.Update", "저작 도구 갱신"},
		{"MainApp.LevelAndEnvironment.Update", "레벨·환경 갱신"},
		{"Engine.Physics", "물리 시뮬레이션"},
		{"Engine.Sound.Update", "음향 갱신"},
		{"Engine.Camera.Update", "카메라 갱신"},
		{"Engine.Input.Update", "입력 갱신"},
		{"Map.Batch.Visibility", "맵 배치 가시성 검사"},
		{"Map.Batch.Material.Bind", "맵 재질 바인딩"},
		{"Map.Batch.Pass.Apply", "맵 셰이더 패스 적용"},
		{"Map.Batch.Mesh.Submit", "맵 메시 draw 제출"},
		{"Mesh.Instanced.Validate", "인스턴스 버퍼 검증"},
		{"Mesh.Instanced.LOD", "인스턴스 LOD 선택"},
		{"Mesh.Instanced.BindIA", "인스턴스 IA 바인딩"},
		{"Mesh.Instanced.Draw", "인스턴스 draw 호출"},
		{"Mesh.Instanced.Stats", "인스턴스 제출 통계"},
		{"Map.Batch.InstanceUpload", "맵 인스턴스 업로드"},
		{"Map.Batch.CullAndPack", "맵 컬링·인스턴스 구성"},
		{"Map.Batch.BindAndDraw", "맵 바인딩·draw 전체"},
		{"ImGui.BackendSubmit", "도구 GPU 제출 준비"},
		{"ImGui.BuildAndSubmit", "도구 UI 구성·제출"},
		{"ImGui.RenderDrawData", "도구 UI draw 제출"},
		{"ImGui.PlatformViewport.Present", "외부 창 제출·대기"},
		{"Profiler.Panel.Refresh", "프로파일러 표 집계"},
		{"Profiler.Timeline.Snapshot", "타임라인 프레임 복사"},
		{"Profiler.Memory.Sample", "OS 메모리 표본 조회"},
		{"Profiler.Capture.Snapshot", "캡처 스냅샷 복사"},
		{"Network.DrainAndDispatch", "수신 패킷 배분 (클라이언트)"},
	};

	for (const auto& label : labels)
	{
		if (label.Name == name)
		{
			return label.Description;
		}
	}

	if (name.starts_with("ClassMovie."))
	{
		return "캐릭터 선택 무비 갱신·표본";
	}

	if (name.starts_with("Animation."))
	{
		return "애니메이션·스키닝 CPU 준비";
	}

	if (name.starts_with("Effect."))
	{
		return "이펙트 갱신·제출";
	}

	if (name.starts_with("Map."))
	{
		return "맵 가시성·재질·제출";
	}

	if (name.starts_with("Npc."))
	{
		return "NPC 갱신·제출";
	}

	if (name.starts_with("Ambient."))
	{
		return "주변 이펙트";
	}

	if (name.starts_with("ImGui.") || name.starts_with("EffectTool.") || name.starts_with("EffectSequencer."))
	{
		return "저작 도구 UI";
	}

	if (name.starts_with("Navigation."))
	{
		return "클라이언트 경로 탐색";
	}

	if (name.starts_with("Network.") || name.starts_with("Replication."))
	{
		return "네트워크·복제 표현";
	}

	if (name.starts_with("UI."))
	{
		return "제품 UI 갱신";
	}

	if (name.starts_with("Loader.") || name.starts_with("Model.Load") || name.starts_with("Texture."))
	{
		return "리소스 로드·준비";
	}

	if (name.starts_with("Character"))
	{
		return "캐릭터 준비·교체";
	}

	if (name.starts_with("WorldSequence.") || name.starts_with("Kouku."))
	{
		return "장면·패턴 연출";
	}

	if (name.starts_with("Shader."))
	{
		return "셰이더 준비";
	}

	if (name.starts_with("Picking."))
	{
		return "선택·GPU 읽기";
	}

	if (name.starts_with("Engine.") || name.starts_with("Level."))
	{
		return "엔진·레벨 처리";
	}

	return "추가 계측 구간";
}

// 계측 구간 이름을 그린 뒤 마우스를 올려둔 경우 해당 구간의 설명을 툴팁으로 표시한다.
void CProfilerTool::Scope_Label(const char* name)
{
	ImGui::TextUnformatted(name);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s\n%s", Scope_Description(name), name);
	}
}

void CProfilerTool::Continue_ControlRow(const char* label, float controlWidth)
{
	// 판단 1. 직전 컨트롤 뒤에 공간이 있을 때만 붙인다. 좁은 도킹 창에서는 다음 줄로 자연스럽게 내려간다.
	const auto& style = ImGui::GetStyle();
	const float width = ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.f + controlWidth;
	const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;

	if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right)
	{
		ImGui::SameLine();
	}
}

bool CProfilerTool::Contains_CaseInsensitive(string_view text, const char* query)
{
	// 판단 1. 검색어를 대소문자와 무관하게 이름에서 찾으며 검색어가 비어 있으면 해당 행을 표시한다.
	if (!query || !query[0])
	{
		return true;
	}

	const string_view needle(query);

	return std::search(
			   text.begin(),
			   text.end(),
			   needle.begin(),
			   needle.end(),
			   [](char a, char b)
			   {
				   return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
			   }) != text.end();
}

// 프로파일러 UI에 표시할 캡처 경로를 UTF-8 문자열로 변환한다.
string CProfilerTool::Capture_PathLabel(const std::filesystem::path& path)
{
	const auto text = path.u8string();

	return string(text.begin(), text.end());
}

// 호출 위치 · CProfilerTool::Render_Capture_Summary
// 열거값을 Engine::EProfilerGpuFrameStatus::Unsupported → "미지원", Engine::EProfilerGpuFrameStatus::Pending → "결과 대기" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* CProfilerTool::Gpu_Status(Engine::EProfilerGpuFrameStatus status)
{
	// 판단 1. status의 각 값에 대응하는 문자열을 여기서 선택한다. Engine::EProfilerGpuFrameStatus::Valid에는 "유효"이 대응한다.
	switch (status)
	{
	case Engine::EProfilerGpuFrameStatus::Unsupported:
		return "미지원";
	case Engine::EProfilerGpuFrameStatus::Pending:
		return "결과 대기";
	case Engine::EProfilerGpuFrameStatus::Valid:
		return "유효";
	case Engine::EProfilerGpuFrameStatus::Disjoint:
		return "타임스탬프 무효";
	case Engine::EProfilerGpuFrameStatus::Dropped:
		return "누락";
	case Engine::EProfilerGpuFrameStatus::Error:
		return "쿼리 오류";
	}

	return "알 수 없음";
}

// 해당 지표가 관측되지 않은 경우 이름과 빈 상태를 표의 지정한 열 수에 맞춰 표시한다.
void CProfilerTool::Unobserved_Row(const char* name, int columns)
{
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	ImGui::TextDisabled("%s", name);

	for (int i = 1; i < columns; ++i)
	{
		ImGui::TableNextColumn();
		ImGui::TextDisabled(i == 1 ? "미관측" : "--");
	}
}

string CProfilerTool::ComparisonMetricLabel(const string& key)
{
	// 판단 1. CPU 실행 시간과 프레임 간격은 같은 단위여도 측정 대상이 다르다. 비교 화면은 저장 키에 대응하는 지표 이름으로 구별한다.
	if (key == "frame::cpu")
	{
		return "CPU 프레임 전체";
	}

	if (key == "frame::interval")
	{
		return "프레임 시작 간격 (이전 시작 → 현재 시작)";
	}

	if (key == "frame::gap")
	{
		return "이전 CPU 종료 → 현재 시작 대기·간격";
	}

	if (key == "frame::previousCpu")
	{
		return "간격을 구성한 이전 CPU 프레임";
	}

	if (key == "frame::gpu")
	{
		return "같은 프레임 번호의 GPU 전체";
	}

	const auto split = key.find("::");
	const auto name = split == string::npos ? key : key.substr(split + 2);

	if (key.starts_with("counter::"))
	{
		for (size_t i = 0; i < std::size(COUNTER_LABELS); ++i)
		{
			if (name == Client::CProfilerCaptureIO::Counter_Name(i))
			{
				return COUNTER_LABELS[i];
			}
		}
	}

	if (key.starts_with("animation."))
	{
		static const map<string, string> labels = {
			{"cpuMs", "애니메이션 평가 CPU 전체"},
			{"notSubmittedCpuMs", "갱신 후 미제출 애니메이션 CPU"},
			{"updateCalls", "애니메이션 평가 호출"},
			{"updatedModels", "애니메이션 갱신 모델"},
			{"submittedUpdatedModels", "갱신 후 제출 모델"},
			{"notSubmittedUpdatedModels", "갱신 후 미제출 모델"},
			{"droppedSamples", "애니메이션 계측 표본 누락"}};
		const auto found = labels.find(name);

		return found == labels.end() ? name : found->second;
	}

	if (key.starts_with("memory::"))
	{
		static const map<string, string> labels = {
			{"privateCommitBytes", "프로세스 전용 commit"},
			{"workingSetBytes", "프로세스 Working Set"},
			{"peakWorkingSetBytes", "프로세스 lifetime 최대 Working Set"},
			{"peakPrivateCommitBytes", "프로세스 lifetime 최대 전용 commit"},
			{"systemCommitBytes", "시스템 commit"},
			{"systemCommitLimitBytes", "시스템 commit 한도"},
			{"systemAvailableBytes", "시스템 가용 RAM"},
			{"localUsageBytes", "DXGI Local 프로세스 사용량"},
			{"localBudgetBytes", "DXGI Local 예산"},
			{"nonLocalUsageBytes", "DXGI Non-local 프로세스 사용량"},
			{"nonLocalBudgetBytes", "DXGI Non-local 예산"}};
		const auto found = labels.find(name);

		return (found == labels.end() ? name : found->second) + " (MiB / OS 표본)";
	}

	const char* prefix = "";

	if (key.starts_with("cpu.main.self::"))
	{
		prefix = "CPU 메인 자체 | ";
	}
	else if (key.starts_with("cpu.main.total::"))
	{
		prefix = "CPU 메인 전체 | ";
	}
	else if (key.starts_with("cpu.worker.self::"))
	{
		prefix = "CPU worker 합계 자체 | ";
	}
	else if (key.starts_with("cpu.worker.total::"))
	{
		prefix = "CPU worker 합계 전체 | ";
	}
	else if (key.starts_with("gpu.self::"))
	{
		prefix = "GPU 자체 | ";
	}
	else if (key.starts_with("gpu.total::"))
	{
		prefix = "GPU 전체 | ";
	}
	else if (key.starts_with("work.time::"))
	{
		prefix = "고정 CPU 작업 전체 | ";
	}
	else if (key.starts_with("work.calls::"))
	{
		prefix = "고정 CPU 작업 호출 | ";
	}
	else if (key.starts_with("pipeline::"))
	{
		if (name == "iaVertices")
		{
			return "GPU 프레임 IA 입력 정점";
		}

		if (name == "iaPrimitives")
		{
			return "GPU 프레임 IA 입력 primitive";
		}

		if (name == "psInvocations")
		{
			return "GPU 프레임 PS 호출";
		}

		if (name == "vsInvocations")
		{
			return "GPU 프레임 VS 호출";
		}

		return "GPU 프레임 " + name;
	}
	else
	{
		return key;
	}

	const auto description = Scope_Description(name);

	return string(prefix) + (description && *description ? string(description) + " | " : "") + name;
}

// key의 접두사를 "frame::"와 비교해 문자열을 분류한다.
bool CProfilerTool::ComparisonTimeKey(const string& key)
{
	return key.starts_with("frame::") || key.starts_with("cpu.") || key.starts_with("work.time::") ||
		   key.starts_with("animation.time::") || key.starts_with("gpu.self::") || key.starts_with("gpu.total::");
}

// 호출 위치 · CProfilerTool::ComparisonDelta
// means에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::FProfilerComparisonMean* CProfilerTool::ComparisonFind(const FComparisonMeans& means, const string& key)
{
	const auto it = means.find(key);

	return it == means.end() ? nullptr : &it->second;
}

void CProfilerTool::ComparisonValue(const Client::FProfilerComparisonMean* value, bool time, double divisor)
{
	if (!value || !value->Available)
	{
		ImGui::TextDisabled("미계측");
	}
	else if (time)
	{
		ImGui::Text("%.3f", value->Value);
	}
	else
	{
		ImGui::Text("%.2f", value->Value / divisor);
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (value && ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("유효 관측 %zu / 대상 관측 %zu", value->Samples, value->Expected);
	}
}

void CProfilerTool::ComparisonDelta(
	const FComparisonMeans& a, const FComparisonMeans& b, const string& key, bool time, double divisor)
{
	// 판단 1. 동일한 측정 키의 두 캡처 값을 찾아 비교 가능한 경우에만 변화량을 계산한다.
	const auto* left = ComparisonFind(a, key);
	const auto* right = ComparisonFind(b, key);

	if (!left || !right || !left->Available || !right->Available)
	{
		ImGui::TextDisabled("--");
		return;
	}

	const double delta = (right->Value - left->Value) / divisor;
	ImGui::TextColored(
		delta > 0.0 ? ImVec4(1.f, .65f, .3f, 1.f) : ImVec4(.55f, .85f, .65f, 1.f),
		time ? "%+.3f" : "%+.2f",
		delta);
}

// RenderComparisonRows의 입력 교체·검색·metric 변경 때만 결합과 정렬을 수행한다.
// 값 자체를 복사하므로 mean map 재할당/JSON 재로드 뒤 dangling pointer가 남지 않는다.
void CProfilerTool::RefreshComparisonRows(
	const FComparisonMeans& a,
	const FComparisonMeans& b,
	bool time,
	const char* filter,
	Client::FProfilerComparisonRows& cache,
	Engine::CProfiler* profiler)
{
	const string_view requestedFilter = filter ? filter : "";

	if (!cache.Dirty && cache.Time == time && cache.Filter == requestedFilter)
	{
		return;
	}

	// Engine::CProfilerScope scope(profiler, "Profiler.Comparison.RowsBuild");
	using FRow = Client::FProfilerComparisonRow;
	map<string, FRow> joined;
	const auto add = [&](const FComparisonMeans& values, bool right)
	{
		for (const auto& [key, value] : values)
		{
			if (ComparisonTimeKey(key) != time || key.starts_with("gpu.draw.") || key.starts_with("gpu.pipeline."))
			{
				continue;
			}

			const auto [entry, inserted] = joined.try_emplace(key);
			auto& row = entry->second;

			// 판단 1. A/B 공통 metric의 표시 이름은 최초 결합 때만 만든다.
			if (inserted)
			{
				row.Key = key;
				row.Label = ComparisonMetricLabel(key);
			}

			if (right)
			{
				row.B = value;
			}
			else
			{
				row.A = value;
			}
		}
	};

	add(a, false);
	add(b, true);
	vector<FRow> rows;

	for (auto& [key, row] : joined)
	{
		if (Contains_CaseInsensitive(row.Label, filter) || Contains_CaseInsensitive(key, filter))
		{
			rows.push_back(std::move(row));
		}
	}

	const auto comparable = [](const FRow& row)
	{
		return row.A && row.B && row.A->Available && row.B->Available;
	};
	const auto delta = [](const FRow& row)
	{
		return (row.B->Value - row.A->Value) / (row.Key.starts_with("memory::") ? 1024.0 * 1024.0 : 1.0);
	};

	std::stable_sort(
		rows.begin(),
		rows.end(),
		[&](const auto& x, const auto& y)
		{
			if (comparable(x) != comparable(y))
			{
				return comparable(x);
			}

			if (comparable(x) && delta(x) != delta(y))
			{
				return delta(x) > delta(y);
			}

			return x.Key < y.Key;
		});
	cache.Rows = std::move(rows);
	cache.Filter = requestedFilter;
	cache.Time = time;
	cache.Dirty = false;
}

// 입력 a와 b, time를 RefreshComparisonRows에 전달한다.
void CProfilerTool::RenderComparisonRows(
	const FComparisonMeans& a,
	const FComparisonMeans& b,
	bool time,
	const char* filter,
	Client::FProfilerComparisonRows& cache,
	Engine::CProfiler& profiler)
{
	RefreshComparisonRows(a, b, time, filter, cache, &profiler);

	const auto& rows = cache.Rows;
	const auto comparable = [](const Client::FProfilerComparisonRow& row)
	{
		return row.A && row.B && row.A->Available && row.B->Available;
	};

	if (!ImGui::BeginTable(
			time ? "##ComparisonTimes" : "##ComparisonWork",
			time ? 9 : 6,
			TABLE_FLAGS | ImGuiTableFlags_ScrollX,
			ImVec2(0.f, 0.f),
			time ? 1200.f : 900.f))
	{
		return;
	}

	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn("항목", ImGuiTableColumnFlags_WidthStretch, 3.5f);

	for (const char* label : {"A", "B", "증감 B−A", "증감 %", "분모 A / B"})
	{
		ImGui::TableSetupColumn(label);
	}

	// 판단 1. 시간 측정과 드로우 통계의 비교에서는 보여 줄 열이 다르다. 시간 차이와 호출·인덱스 수의 차이를 같은 값처럼 표시하지 않는다.
	if (time)
	{
		for (const char* label : {"Δ draw/호출", "Δ 포함 index", "Δ PS 호출"})
		{
			ImGui::TableSetupColumn(label);
		}
	}

	ImGui::TableHeadersRow();
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(rows.size()));

	while (clipper.Step())
	{
		for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
		{
			const auto& row = rows[static_cast<size_t>(i)];
			const double divisor = row.Key.starts_with("memory::") ? 1024.0 * 1024.0 : 1.0;
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(row.Label.c_str());
			ImGui::TableNextColumn();
			ComparisonValue(row.A ? &*row.A : nullptr, time, divisor);
			ImGui::TableNextColumn();
			ComparisonValue(row.B ? &*row.B : nullptr, time, divisor);
			ImGui::TableNextColumn();
			ComparisonDelta(a, b, row.Key, time, divisor);
			ImGui::TableNextColumn();

			if (comparable(row) && row.A->Value > 0.0)
			{
				ImGui::Text("%+.1f%%", (row.B->Value / row.A->Value - 1.0) * 100.0);
			}
			else
			{
				ImGui::TextDisabled("--");
			}

			ImGui::TableNextColumn();
			ImGui::Text(
				"%zu/%zu | %zu/%zu",
				row.A ? row.A->Samples : 0,
				row.A ? row.A->Expected : 0,
				row.B ? row.B->Samples : 0,
				row.B ? row.B->Expected : 0);

			if (time)
			{
				const bool pass = row.Key.starts_with("gpu.");
				const auto name = pass ? row.Key.substr(row.Key.find("::") + 2) : string{};

				for (const auto* metric : {"drawCalls", "indices", "psInvocations"})
				{
					ImGui::TableNextColumn();

					if (pass)
					{
						ComparisonDelta(
							a,
							b,
							string(metric == string_view("psInvocations") ? "gpu.pipeline." : "gpu.draw.") + metric +
								"::" + name,
							false);
					}
					else if (row.Key.starts_with("work.time::") && string_view(metric) == "drawCalls")
					{
						ComparisonDelta(a, b, "work.calls::" + row.Key.substr(row.Key.find("::") + 2), false);
					}
					else if (row.Key == "animation.time::cpuMs" && string_view(metric) == "drawCalls")
					{
						ComparisonDelta(a, b, "animation.count::updateCalls", false);
					}
					else if (row.Key == "frame::cpu" || row.Key == "frame::gpu")
					{
						ComparisonDelta(
							a,
							b,
							string(metric == string_view("psInvocations") ? "pipeline::" : "counter::") + metric,
							false);
					}
					else
					{
						ImGui::TextDisabled("--");
					}
				}
			}
		}
	}

	ImGui::EndTable();
}

// 현재 도구 창에 “상세 메시 draw 목록 미계측: 상세 수집을 켜고 새 프레임을 수집하세요. 과거 JSON의 필드 부재도 미계측입니다.” 항목을 구성해 표시한다.
void CProfilerTool::RenderMeshDraws(
	const Client::FProfilerComparisonFrame& frame, const FComparisonMeans& values, const char* filter)
{
	// 판단 1. 추적을 수집하지 않은 프레임과 드로우 수가 실제로 0인 프레임을 구별해야 빈 측정이 렌더 실패로 보이지 않는다.
	if (!frame.MeshDrawsKnown)
	{
		ImGui::TextUnformatted(
			"상세 메시 draw 목록 미계측: 상세 수집을 켜고 새 프레임을 수집하세요. 과거 JSON의 필드 부재도 미계측입니다.");
		return;
	}

	ImGui::Text(
		"보관 %zu / 누락 %llu (프레임당 상한 %zu)",
		frame.MeshDraws.size(),
		static_cast<unsigned long long>(frame.DroppedMeshDraws),
		Engine::CProfiler::MAX_MESH_DRAWS_PER_FRAME);

	if (!ImGui::BeginTable("##MeshDrawTrace", 9, TABLE_FLAGS | ImGuiTableFlags_ScrollX, ImVec2(0.f, 0.f), 1150.f))
	{
		return;
	}

	ImGui::TableSetupScrollFreeze(0, 1);

	for (const char* label :
		 {"순서", "패스", "메시 이름", "재질 slot", "정점", "index/draw", "instances", "제출 index", "패스 전체 ms"})
	{
		ImGui::TableSetupColumn(label);
	}

	ImGui::TableHeadersRow();

	for (size_t i = 0; i < frame.MeshDraws.size(); ++i)
	{
		const auto& draw = frame.MeshDraws[i];

		if (!Contains_CaseInsensitive(draw.Mesh, filter) && !Contains_CaseInsensitive(draw.Pass, filter) &&
			!Contains_CaseInsensitive(Scope_Description(draw.Pass), filter))
		{
			continue;
		}

		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::Text("%zu", i + 1);
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(draw.Pass.empty() ? "--" : draw.Pass.c_str());
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(draw.Mesh.empty() ? "이름 없음" : draw.Mesh.c_str());
		ImGui::TableNextColumn();
		ImGui::Text("%u", draw.MaterialSlot);
		ImGui::TableNextColumn();
		ImGui::Text("%u", draw.VertexCount);
		ImGui::TableNextColumn();
		ImGui::Text("%u", draw.IndexCount);
		ImGui::TableNextColumn();
		ImGui::Text("%u", draw.Instances);
		ImGui::TableNextColumn();
		ImGui::Text("%llu", static_cast<unsigned long long>(uint64_t(draw.IndexCount) * draw.Instances));
		ImGui::TableNextColumn();
		ComparisonValue(ComparisonFind(values, "gpu.total::" + draw.Pass), true);
	}

	ImGui::EndTable();
}

// 입력 b와 filter를 RenderMeshDraws에 전달한다.
void CProfilerTool::RenderComparisonTables(
	const FComparisonMeans& a,
	const FComparisonMeans& b,
	const char* filter,
	int32_t& metric,
	Client::FProfilerComparisonRows& cache,
	Engine::CProfiler& profiler,
	const Client::FProfilerComparisonFrame* frame)
{
	metric = (std::clamp)(metric, 0, frame ? 2 : 1);
	ImGui::SetNextItemWidth(-1.f);
	ImGui::Combo(
		"##ComparisonMetric",
		&metric,
		frame ? "CPU · GPU 시간\0Draw · 작업량\0선택 프레임 메시\0" : "CPU · GPU 시간\0Draw · 작업량\0");

	// 판단 1. metric == 2 && frame에 따라 실행 대상이 갈린다. 이 조건이면 RenderMeshDraws 호출로 진행하고 반대쪽은
	// RenderComparisonRows 호출을 수행한다.
	if (metric == 2 && frame)
	{
		RenderMeshDraws(*frame, b, filter);
	}
	else
	{
		RenderComparisonRows(a, b, metric == 0, filter, cache, profiler);
	}
}

// Build_Comparison은 각 raw 프레임과 이름/QPC 메타데이터만으로 결과를 만든다.
// 전체 보관 창을 변환하지 않고 선택한 쌍만 같은 변환기에 전달한다. 계측/저장 원본은 변경하지 않는다.
Client::FProfilerComparisonCapture CProfilerTool::BuildComparisonFramePair(
	const Engine::FProfilerCaptureSnapshot& source, size_t index)
{
	// 판단 1. index를 source.Frames의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (index >= source.Frames.size())
	{
		return {};
	}

	Engine::FProfilerCaptureSnapshot selected;
	selected.ScopeNames = source.ScopeNames;
	selected.MainThreadId = source.MainThreadId;
	selected.TicksPerSecond = source.TicksPerSecond;
	selected.Frames.reserve(index > 0 ? 2 : 1);

	if (index > 0)
	{
		selected.Frames.push_back(source.Frames[index - 1]);
	}

	selected.Frames.push_back(source.Frames[index]);

	return Client::CProfilerCaptureIO::Build_Comparison(selected, {}, "완료 프레임");
}

// Render_FrameChanges의 임시 비교 쌍만 이동해 큰 Values map의 재복사를 피한다.
// 평균 계산 뒤 frame을 되돌리며 실패해도 아직 교체하지 않은 화면 snapshot은 유지된다.
Client::CProfilerTool::FComparisonMeans CProfilerTool::BuildSingleFrameMeans(Client::FProfilerComparisonFrame& frame)
{
	Client::FProfilerComparisonCapture capture;
	capture.Frames.push_back(std::move(frame));
	FComparisonMeans means = Client::CProfilerCaptureIO::Compare_Means(capture);
	frame = std::move(capture.Frames.front());

	return means;
}

// 호출 위치 · CProfilerTool::Render_FrameChanges
// status의 Engine::EProfilerGpuFrameStatus::Valid 분기는 "유효"로 대응한다. 별도 분기가 없는 값은 "GPU 미지원·미계측"를 반환한다.
const char* CProfilerTool::ComparisonGpuStatus(Engine::EProfilerGpuFrameStatus status)
{
	// 판단 1. status의 각 값에 대응하는 문자열을 여기서 선택한다. Engine::EProfilerGpuFrameStatus::Valid에는 "유효"이 대응한다.
	switch (status)
	{
	case Engine::EProfilerGpuFrameStatus::Valid:
		return "유효";
	case Engine::EProfilerGpuFrameStatus::Pending:
		return "GPU 응답 대기";
	case Engine::EProfilerGpuFrameStatus::Disjoint:
		return "GPU clock 불연속";
	case Engine::EProfilerGpuFrameStatus::Dropped:
		return "GPU 수집 누락";
	case Engine::EProfilerGpuFrameStatus::Error:
		return "GPU query 오류";
	default:
		return "GPU 미지원·미계측";
	}
}

// found 값이 labels.end()와 같은 경우 key를 반환한다. 그 밖에는 found->second를 반환한다.
string CProfilerTool::ComparisonConditionLabel(const string& key)
{
	static const map<string, string> labels = {
		{"levelId", "장면 Level ID"},
		{"viewport", "렌더 viewport 해상도"},
		{"cameraPosition", "카메라 위치"},
		{"viewMatrix", "카메라 view 행렬"},
		{"projectionMatrix", "카메라 projection 행렬"},
		{"configuredForegroundFpsLimit", "전경 FPS 제한"},
		{"configuredBackgroundFpsLimit", "배경 FPS 제한"},
		{"effectiveFpsLimit", "적용 FPS 제한 (0=해제)"},
		{"foregroundWindowOwnedByProcess", "프로세스 전경"},
		{"clientWindowForeground", "메인 창 전경"},
		{"windowMinimized", "최소화"},
		{"shadowEnabled", "그림자"},
		{"shadowWidthHeightStrength", "그림자 폭·높이·강도"},
		{"ssaoEnabled", "SSAO"},
		{"bloomEnabled", "Bloom"},
		{"fxaaEnabled", "FXAA"},
		{"sampledAtExport", "보관 시점 context"},
		{"runtimeContextValid", "장면 context 유효"},
		{"buildConfiguration", "빌드 구성"},
		{"adapter", "GPU adapter"},
		{"deviceCreationFlags", "D3D 생성 옵션"},
		{"d3dDebugLayer", "D3D debug layer"},
		{"debuggerAttached", "디버거 연결"},
		{"logicalProcessors", "논리 CPU 수"}};
	const auto found = labels.find(key);

	return found == labels.end() ? key : found->second;
}

void CProfilerTool::RenderComparisonConditions(
	const Client::FProfilerComparisonCapture& a, const Client::FProfilerComparisonCapture& b)
{
	// 판단 1. 현재 도구 창에 “비교 조건 · 수집 범위” 항목을 구성해 표시한다.
	if (!ImGui::CollapsingHeader("비교 조건 · 수집 범위"))
	{
		return;
	}

	const auto summarize = [](const auto& capture)
	{
		size_t gpu = 0, passes = 0, detail = 0, unknown = 0, self = 0;

		for (const auto& frame : capture.Frames)
		{
			gpu += frame.GpuValid;
			passes += frame.GpuComplete;
			detail += frame.DetailKnown && frame.Detailed;
			unknown += !frame.DetailKnown;
			self += frame.CpuSelfKnown;
		}

		ImGui::TextWrapped(
			"%s | %zu 프레임 | GPU 전체 %zu / 패스 %zu | CPU self 완전 %zu | 상세 ON %zu, 상태 미계측 %zu",
			capture.Label.c_str(),
			capture.Frames.size(),
			gpu,
			passes,
			self,
			detail,
			unknown);
		ImGui::TextDisabled("출처: %s", capture.Source.c_str());
	};

	summarize(a);
	summarize(b);

	if (!ImGui::BeginTable(
			"##ComparisonConditions",
			4,
			ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
			ImVec2(0.f, 145.f)))
	{
		return;
	}

	ImGui::TableSetupScrollFreeze(0, 1);

	for (const char* label : {"조건", "A", "B", "판정"})
	{
		ImGui::TableSetupColumn(label);
	}

	ImGui::TableHeadersRow();
	map<string, bool> keys;

	for (const auto& [key, value] : a.Conditions)
	{
		keys[key] = true;
	}

	for (const auto& [key, value] : b.Conditions)
	{
		keys[key] = true;
	}

	// These must remain visible even for legacy captures with no metadata.
	for (const auto* key :
		 {"levelId",
		  "viewport",
		  "cameraPosition",
		  "viewMatrix",
		  "projectionMatrix",
		  "effectiveFpsLimit",
		  "shadowEnabled",
		  "ssaoEnabled",
		  "bloomEnabled",
		  "fxaaEnabled"})
	{
		keys[key] = true;
	}

	for (const auto& [key, ignored] : keys)
	{
		const auto left = a.Conditions.find(key), right = b.Conditions.find(key);
		const bool known = left != a.Conditions.end() && right != b.Conditions.end();
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(ComparisonConditionLabel(key).c_str());
		ImGui::TableNextColumn();
		ImGui::TextWrapped("%s", left == a.Conditions.end() ? "미계측" : left->second.c_str());
		ImGui::TableNextColumn();
		ImGui::TextWrapped("%s", right == b.Conditions.end() ? "미계측" : right->second.c_str());
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(!known ? "미계측" : left->second == right->second ? "같음" : "다름");
	}

	ImGui::EndTable();
}
NS_END
