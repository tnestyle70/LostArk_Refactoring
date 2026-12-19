// 쿠크 아레나를 준비하고 서버 복제·입력·카메라·UI·기믹 표현과 저작 미리보기의 프레임 흐름을 연결한다.

#include "Level_KoukuSaydonArena.h"
#include "Client_StdDefines.h"
#include "KoukuArenaPresentation.h"
#include "ClientPresentationResources.h"
#include "ILevelFrameTools.h"
#include "EffectRecoveryCamera.h"
#include "UITextOcclusion.h"
#include <DirectXColors.h>
#include "WorldSequenceObject.h"
#include "Effect_Presentation.h"
#include "EffectFailureDiagnostic.h"
#include "ActorCatalog.h"
#include "Loading_BossKoukuSaydon.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "KoukuSaydonCompositionDocument.h"
#include "EffectV2_Runtime.h"
#include "Loading_EffectCatalog.h"
#include "KoukuSaydon.h"
#include "Model.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "Camera_Free.h"
#include "CameraTool.h"
#include "MapTool.h"
#include "Character.h"
#include "CombatHUDViewModel.h"
#include "EstherActionSoundCueDocument.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include "GameInstance.h"
#include "RuntimeAssetRoot.h"
#include "Profiler.h"
#include "KoukuArenaHiddenPlacements.h"
#include "KoukuSaydonPatternTestService.h"
#include "KoukuMadnessGaugeView.h"
#include "MvpAwardCatalog.h"
#include "MvpResultView.h"
#include "LevelRegistry.h"
#include "LevelTransitionService.h"
#include "Loading_MapCatalog.h"
#include "MapAssetRenderUtils.h"
#include "ValtanCinematicCameraController.h"
#include "NetworkManager.h"
#include "NetworkPlayerCommandSink.h"
#include "NetworkWorldEntityCommandSink.h"
#include "ProjectDataRoot.h"
#include "UILayoutRuntime.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "ClientWindowDisplay.h"
#include "ClientUIManager.h"
#include "UISoundPlayer.h"
#include "HitAreaWire.h"
#include "Transform.h"
#include "Trigger_Box.h"
#include "WorldGameplayDocument.h"
#include "Gameplay/KoukuArenaReadyAreas.h"
#include <cstring>

using namespace Client::KoukuArenaPresentation;

using namespace LostArk::Shared;

NS_BEGIN(Client::KoukuArenaPresentation)
// 호출 위치 · CLevel_KoukuSaydonArena::Update_EncounterSequences (반환값을 newSnapshot에 저장)
static bool Advance_GimmickSnapshotClock(
	uint32_t serverTick, f32_t deltaSeconds, uint32_t& lastTick, f32_t& secondsSinceSnapshot)
{
	// 판단 1. 새 스냅샷은 고정 서버 틱에서 시작하고, 같은 틱 사이의 렌더 프레임은 최대 100ms만 보간한다.
	if (serverTick != lastTick)
	{
		lastTick = serverTick;
		secondsSinceSnapshot = 0.f;
		return true;
	}

	secondsSinceSnapshot = (std::min)(.1f, secondsSinceSnapshot + deltaSeconds);

	return false;
}

bool Collect_CardMazeCloneReservations(
	const CWorldSequenceDocument& document, vector<pair<string, uint32_t>>& out, string& status)
{
	// KoukuArenaPresentation::Collect_CardMazeCloneReservations의 rows에서 instance, edges를 함께 보관한다.
	struct ROW
	{
		string instance;
		vector<pair<double, int32_t>> edges;
	};
	map<string, ROW> rows;

	// 판단 1. row.edges에 넣을 값은 document.Get_Instances()의 각 항목에서 가져온다.
	for (const auto& instance : document.Get_Instances())
	{
		if (!instance.enabled || !instance.instanceId.starts_with("cardmiro.march.instance."))
		{
			continue;
		}

		const auto* sequence = document.Find_Template(instance.templateId);

		// 판단 1-1. sequence의 멤버 objectMotion에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!sequence || instance.anchorKind != "WORLD" || instance.bindings.size() != 1u ||
			instance.bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			!sequence->durationMs || !sequence->objectMotion.EmissionCount() ||
			sequence->objectMotion.EmissionCount() > 128u)
		{
			status = "Card maze march has an invalid clone reservation: " + instance.instanceId;
			return false;
		}

		auto& row = rows[instance.bindings.front().targetId];

		if (row.instance.empty())
		{
			row.instance = instance.instanceId;
		}

		const auto copies = static_cast<int32_t>(sequence->objectMotion.EmissionCount());
		row.edges.emplace_back(double(instance.startDelayMs), copies);
		row.edges.emplace_back(double(instance.startDelayMs) + sequence->durationMs, -copies);
	}

	out.clear();

	for (auto& [objectId, row] : rows)
	{
		// 같은 시각에는 반환(-)을 먼저 세므로 다음 방향과 겹치지 않는다.
		std::sort(row.edges.begin(), row.edges.end());
		int32_t current = 0, maximum = 0;

		for (const auto& [time, delta] : row.edges)
		{
			current += delta;
			maximum = (std::max)(maximum, current);
		}

		if (maximum <= 0 || maximum > 128)
		{
			status = "Card maze clone capacity exceeds 128: " + objectId;
			return false;
		}

		out.emplace_back(std::move(row.instance), static_cast<uint32_t>(maximum));
	}

	return true;
}

bool_t CinematicShotAllowsGameplay(const string_view shotId)
{
	// 2관문의 거대한 세이튼 등장 카메라는 전투 번들에 속하므로 레이드 관문 전환으로 처리하지 않는다.
	return shotId == "camera.kouku.pattern.1";
}

bool_t CinematicShotShowsPlayers(const string_view shotId)
{
	// 복제된 파티원이 나오는 저작 장면만 허용한다. 2관문 클리어와 3관문
	// 입장이 연결된 연출에서는 입장 숏 11~18에서만 플레이어를 드러낸다.
	return CinematicShotAllowsGameplay(shotId) || shotId == "1Stage.finale" || shotId == "2Stage.book" ||
		   shotId == "kouku.gate1.authored.finale" || shotId == "kouku.gate1.authored.portal" ||
		   shotId == "kouku.gate1.authored.book" || shotId.starts_with("kouku.gate1.full.camera.") ||
		   shotId.starts_with("kouku.gate2.maze.camera.") || shotId == "kouku.gate2.clear.camera.11" ||
		   shotId == "kouku.gate2.clear.camera.12" || shotId == "kouku.gate2.clear.camera.13" ||
		   shotId == "kouku.gate2.clear.camera.14" || shotId == "kouku.gate2.clear.camera.15" ||
		   shotId == "kouku.gate2.clear.camera.16" || shotId == "kouku.gate2.clear.camera.17" ||
		   shotId == "kouku.gate2.clear.camera.18" || shotId.starts_with("kouku.gate3.intro.camera.");
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_RaidBgm
const wchar_t* Resolve_KoukuRaidBgmAsset(
	const bool suppressed,
	const bool readyArea,
	const LostArk::Shared::KOUKUSAYDON_RAID_PHASE phase,
	const string_view gate,
	const uint8_t marioStage,
	const bool maze)
{
	using PHASE = LostArk::Shared::KOUKUSAYDON_RAID_PHASE;

	if (suppressed || phase == PHASE::COMPLETE || phase == PHASE::ABORTED)
	{
		return nullptr;
	}

	// 마리오·미로 여부는 이 플레이어에게 복제된 기믹 상태에서만 읽는다.
	static constexpr const wchar_t* mario[] = {
		L"Sound/KoukuSaton/Raid/mario1.wav",
		L"Sound/KoukuSaton/Raid/mario2.wav",
		L"Sound/KoukuSaton/Raid/mario3.wav",
		L"Sound/KoukuSaton/Raid/mario4.wav"};

	if (marioStage >= 1u && marioStage <= 4u)
	{
		return mario[marioStage - 1u];
	}

	if (maze)
	{
		return L"Sound/KoukuSaton/Raid/maze.wav";
	}

	// 판단 1. 이전 관문의 종료 처리가 남아 있어도 3관문 입장 테라스는 준비 구간으로 분류한다.
	if (readyArea)
	{
		return KOUKU_READY_TERRACE_BGM_ASSET_ID;
	}

	if (phase == PHASE::COMBAT || phase == PHASE::WAIT_MINIGAME || phase == PHASE::WAIT_GATE)
	{
		if (gate == "GATE1" || gate == "GATE2" || gate == "BINGO")
		{
			return L"Sound/KoukuSaton/S_BGM_COMMANDERRAID/midnightc_ed__398225682.wav";
		}

		if (gate == "GATE3")
		{
			return L"Sound/KoukuSaton/S_BGM_COMMANDERRAID/midnightc_ed__1053752270.wav";
		}

		return nullptr;
	}

	// 진입 경로는 첫 테라스 아래에서 G 키로 여러 번 뛰는 구간까지 이어진다. 준비
	// 음악은 최초 스폰 영역을 벗어나도 준비 단계가 끝날 때까지 유지한다.
	return KOUKU_READY_TERRACE_BGM_ASSET_ID;
}

// 서버 재생 큐가 위치를 가지고 있으면 월드 이동·회전·배율을 배치 설명에 옮긴다. 없으면 빈 배치를 반환한다.
optional<CWorldSequencePlayer::OBJECT_PLACEMENT> WorldPlacementFromCue(
	const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play)
{
	if (!play.bHasPlacement)
	{
		return {};
	}

	return CWorldSequencePlayer::OBJECT_PLACEMENT{
		{play.fWorldPositionX, play.fWorldPositionY, play.fWorldPositionZ},
		{play.fWorldRotationXDegrees, play.fWorldRotationYDegrees, play.fWorldRotationZDegrees},
		{play.fWorldScaleX, play.fWorldScaleY, play.fWorldScaleZ}};
}

vector<string> CompositionWorldMotions(const CWorldSequenceDocument& document, const string& id)
{
	const auto* group = document.Find_ObjectResource(id);

	// 판단 1. group의 멤버 motionInstanceIds에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!group || group->motionInstanceIds.empty())
	{
		return {id};
	}

	vector<string> result;

	// 판단 2. result에 넣을 값은 group->motionInstanceIds의 각 항목에서 가져온다.
	for (const auto& member : group->motionInstanceIds)
	{
		const auto* motion = document.Find_Instance(member);
		const auto* sequence = motion ? document.Find_Template(motion->templateId) : nullptr;
		const auto* model = motion && motion->bindings.size() == 1u
								? document.Find_ObjectResource(motion->bindings.front().targetId)
								: nullptr;

		// 판단 2-1. motion의 멤버 enabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!motion || !sequence || motion->anchorKind != "WORLD" || motion->walkableSurface || !model ||
			model->modelAssetId.empty() || model->combatBody || !model->motionInstanceIds.empty() ||
			motion->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			(motion->motionEnd != WORLD_SEQUENCE_MOTION_END::STOP &&
			 motion->motionEnd != WORLD_SEQUENCE_MOTION_END::LOOP))
		{
			return {}; // 표현 그룹에서 서버가 복제하지 않은 게임플레이 오브젝트를 생성할 수 없다.
		}

		// 판단 2-2. 콜라이더 트랙은 서버 패턴의 충돌 형상으로 변환된다. 클라이언트는 모델
		// 본을 검증하고 Debug 미리보기만 그린다. 따라서 표현 그룹의
		// 움직임에도 콜라이더 메타데이터가 들어갈 수 있다.
		if (motion->enabled)
		{
			result.push_back(member);
		}
	}

	return result;
}

void BindCompositionGroupOrigin(
	const CWorldSequenceDocument& document, const string& id, CWorldSequencePlayer::TARGET_SET& targets)
{
	const auto* group = document.Find_ObjectResource(id);

	if (!group || group->motionInstanceIds.empty() || !targets.objectEmissionAnchor)
	{
		return;
	}

	const auto source = targets.objectEmissionAnchor;
	const auto captured = std::make_shared<optional<float4x4_t>>();
	// 판단 1. 자식 오프셋은 부모의 끝점 기준이다. 모든 구성 요소가 생성 순간
	// 처음 성공한 샘플을 공유한다. 기준점이 준비 중이면 다음에 다시 시도한다.
	targets.objectEmissionAnchor = [source, captured](float, float4x4_t& world)
	{
		if (!*captured)
		{
			float4x4_t first;

			if (!source(0.f, first))
			{
				return false;
			}

			*captured = first;
		}

		world = **captured;
		return true;
	};
}

WORLD_EFFECT_PREPARATION PrepareCompositionWorldEffects(
	const CWorldSequenceDocument& document, const string& id, string& status)
{
	set<string> assets;

	for (const auto& member : CompositionWorldMotions(document, id))
	{
		const auto* motion = document.Find_Instance(member);

		for (uint32_t depth = 0; motion && depth <= 32u; ++depth)
		{
			const auto* sequence = document.Find_Template(motion->templateId);

			// 판단 1. sequence의 멤버 effectTracks에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!sequence)
			{
				break; // 잘못된 데이터의 진단은 기존 시퀀스 검증 경로가 맡는다.
			}

			for (const auto& effect : sequence->effectTracks)
			{
				if (effect.resourceKind == "V1_EFFECT")
				{
					assets.insert(effect.resourceId);
				}
			}

			if (motion->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
			{
				break;
			}

			motion = document.Find_Instance(motion->nextMotionId);
		}
	}

	if (assets.empty())
	{
		return WORLD_EFFECT_PREPARATION::READY;
	}

	const vector<string> requested(assets.begin(), assets.end());
	vector<string> queued;

	if (!CEffectPresentationService::Queue_ProductTargets_Priority(requested, queued, status))
	{
		return WORLD_EFFECT_PREPARATION::FAILED;
	}

	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(requested);

	if (probe.iFailedCount || probe.iUnavailableCount)
	{
		status = "World Object Effect preparation failed: " + id;

		for (const auto& asset : requested)
		{
			const auto failure = CEffectPresentationService::Get_ProductCuePreparationFailure(asset);

			if (!failure.empty())
			{
				status += "; " + asset + ": " + failure;
			}
		}

		return WORLD_EFFECT_PREPARATION::FAILED;
	}

	return probe.bCatalogRevisionCurrent && probe.bSettled ? WORLD_EFFECT_PREPARATION::READY
														   : WORLD_EFFECT_PREPARATION::PENDING;
}

// 입력 speed와 member, duration를 player.Get_InstanceElapsedSpanMs에 전달한다. player가 해당 처리를 맡는다.
f32_t CompositionWorldSpan(
	const CWorldSequencePlayer& player, const string& id, const f32_t speed, const uint32_t duration)
{
	f32_t span = 0.f;

	for (const auto& member : CompositionWorldMotions(player.Get_Document(), id))
	{
		span = (std::max)(span, player.Get_InstanceElapsedSpanMs(member, speed, duration));
	}

	return span;
}

// members가 비어 있는 경우 false를 반환한다. 입력 targets와 member를 player.Prepare_InstanceResources에 전달한다. player가 해당 처리를 맡는다.
bool_t PrepareCompositionWorld(
	CWorldSequencePlayer& player,
	const string& id,
	const CWorldSequencePlayer::TARGET_SET& targets,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement,
	string& status)
{
	const auto members = CompositionWorldMotions(player.Get_Document(), id);

	// 판단 1. members에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (members.empty())
	{
		status = "WORLD group has no enabled motions: " + id;
		return false;
	}

	for (const auto& member : members)
	{
		if (!player.Prepare_InstanceResources(member, targets) ||
			!player.Validate_ObjectPlacement(member, placement, status))
		{
			if (status.empty())
			{
				status = player.Get_Status();
			}

			return false;
		}
	}

	return true;
}

// members가 비어 있는 경우 false를 반환한다. 입력 targets와 member, speed를 player.Play에 전달한다. player가 해당 처리를 맡는다.
bool_t PlayCompositionWorld(
	CWorldSequencePlayer& player,
	const string& id,
	const CWorldSequencePlayer::TARGET_SET& targets,
	const f32_t speed,
	const float3_t& offset,
	const uint32_t duration,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement)
{
	const auto members = CompositionWorldMotions(player.Get_Document(), id);

	// 판단 1. members에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (members.empty())
	{
		return false;
	}

	for (const auto& member : members)
	{
		if (!player.Is_Playing(member) && !player.Play(member, targets, speed, offset, duration, placement))
		{
			player.Stop_All(targets, true);
			return false;
		}
	}

	return true;
}

bool_t CompositionWorldPivot(
	const CWorldSequencePlayer& player,
	const string& id,
	float4x4_t& out,
	const uint32_t emissionIndex,
	const string& bone,
	const bool_t boneRotation,
	const string& effectTrackId)
{
	const auto* group = player.Get_Document().Find_ObjectResource(id);

	if (!group || group->motionInstanceIds.empty())
	{
		return player.Try_GetSequencePivot(id, out, emissionIndex, bone, boneRotation, effectTrackId);
	}

	bool_t found = false;

	for (const auto& member : CompositionWorldMotions(player.Get_Document(), id))
	{
		float4x4_t visible;

		// 판단 1. player.Try_GetSequencePivot도 member를 사용하므로 먼저 Try_GetObjectPivot의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!player.Try_GetObjectPivot(member, visible))
		{
			continue;
		}

		float4x4_t pivot;

		if (!player.Try_GetSequencePivot(member, pivot, emissionIndex, bone, boneRotation, effectTrackId))
		{
			continue;
		}

		if (found)
		{
			return false; // 여러 움직임이 동시에 보이면 이펙트가 따라갈 단일 기준점을 확정할 수 없다.
		}

		out = pivot;
		found = true;
	}

	return found;
}

f32_t g_KoukuSaydonFreeCameraSpeed = CCamera_Free::DEFAULT_ARENA_MOVE_SPEED;

bool_t Is_LocalMarioLightingActive()
{
	// 판단 1. 마리오 조명은 선택된 카메라 피사체가 정한다. 다른 원격 오브젝트는 조명 선택에 쓰지 않는다.
	if (const auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		if (const auto* subject = arena->Get_CameraPlayerSnapshot())
		{
			return subject->iMarioStage >= 1u && subject->iMarioStage <= 4u;
		}
	}

	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	return player.isValid && !player.isPreview && player.iMarioStage >= 1u && player.iMarioStage <= 4u;
}

// 콜백 참조 위치 · CLevel_KoukuSaydonArena::Consume_OwnedWorldCue(Level_KoukuSaydonArena.cpp), CLevel_KoukuSaydonArena::Initialize(Level_KoukuSaydonArena.cpp)에서 호출할 함수의 참조를 인자로 전달한다.
bool Is_SequenceSoundAudience(const string& instanceId)
{
	// 판단 1. HUD에 복제된 청취자의 마리오 단계와 시퀀스 대상 범위를 대조해 현재 플레이어가 소리를 들어야 하는지
	// 판정한다.
	const auto& listener = CCombatHUDViewModel::Get().Get_Player();

	if (!listener.isValid || listener.isPreview)
	{
		return true;
	}

	constexpr array<string_view, 4> marioIntros = {
		"world.sequence.instance.mario_m1_intro",
		"world.sequence.instance.mario_m2_intro",
		"world.sequence.instance.mario_m3_intro",
		"world.sequence.instance.mario_m4_intro"};
	const auto intro = std::find(marioIntros.begin(), marioIntros.end(), instanceId);

	if (intro != marioIntros.end())
	{
		return listener.iMarioStage == static_cast<uint8_t>(intro - marioIntros.begin() + 1u);
	}

	return listener.iMarioStage == 0u;
}

bool_t Is_SequenceCameraAudience(const string_view instanceId, const uint8_t localMarioStage)
{
	// 공유 무대 소품은 방 전체에 재생하지만 마리오 입장 카메라는 서버가 진입을
	// 승인한 참가자만 소유한다. 원격 플레이어의 무대를 로컬 상태에 반영하지 않는다.
	constexpr array<string_view, 4> marioIntros = {
		"world.sequence.instance.mario_m1_intro",
		"world.sequence.instance.mario_m2_intro",
		"world.sequence.instance.mario_m3_intro",
		"world.sequence.instance.mario_m4_intro"};
	const auto intro = std::find(marioIntros.begin(), marioIntros.end(), instanceId);

	return intro == marioIntros.end() || localMarioStage == static_cast<uint8_t>(intro - marioIntros.begin() + 1u);
}

// motionEnd, targetKind 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Is_PopupBookHoldInstance(const WORLD_SEQUENCE_INSTANCE& instance)
{
	return instance.motionEnd == WORLD_SEQUENCE_MOTION_END::HOLD && instance.bindings.size() == 1u &&
		   instance.bindings.front().targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE &&
		   instance.bindings.front().targetId == "world.object.kouku.popup.book";
}

// 두 맵 조명 문서의 준비 상태·Area·버전·원본 정보와 각 조명 항목을 대조해 같은 저작 소스인지 판정한다.
bool_t Same_MapLightSource(const CMapLightDocument& a, const CMapLightDocument& b)
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (a.Is_Ready() != b.Is_Ready() || a.Get_AreaId() != b.Get_AreaId() ||
		a.Get_FormatVersion() != b.Get_FormatVersion() || a.Get_NextLightOrdinal() != b.Get_NextLightOrdinal() ||
		a.Get_Provenance() != b.Get_Provenance() || a.Get_Lights().size() != b.Get_Lights().size())
	{
		return false;
	}

	const auto same3 = [](const float3_t& x, const float3_t& y)
	{
		return x.x == y.x && x.y == y.y && x.z == y.z;
	};

	for (size_t i = 0; i < a.Get_Lights().size(); ++i)
	{
		const auto& x = a.Get_Lights()[i];
		const auto& y = b.Get_Lights()[i];

		if (x.lightId != y.lightId || x.sourceLevel != y.sourceLevel || x.sourceObjectId != y.sourceObjectId ||
			x.displayName != y.displayName || x.groupId != y.groupId || x.kind != y.kind || x.receiver != y.receiver ||
			x.staticShadowChannel != y.staticShadowChannel || x.enabled != y.enabled ||
			!same3(x.rotationDegrees, y.rotationDegrees) || !same3(x.position, y.position) ||
			x.innerConeDegrees != y.innerConeDegrees || x.outerConeDegrees != y.outerConeDegrees ||
			x.radiusMeters != y.radiusMeters || x.falloffExponent != y.falloffExponent ||
			x.brightness != y.brightness || x.color.x != y.color.x || x.color.y != y.color.y ||
			x.color.z != y.color.z || x.color.w != y.color.w)
		{
			return false;
		}
	}

	return true;
}

bool_t Prepare_PopupMapLights(
	const CMapLightDocument& source,
	shared_ptr<CMapLightPresentationRuntime>& result,
	string& status,
	const bool_t sourceOnly)
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!source.Is_Ready() || source.Get_FormatVersion() != 2u || source.Get_AreaId() != KOUKUSAYDON_AREA_ID)
	{
		status = "Popup lighting requires the authored Kouku Area light document.";
		return false;
	}

	auto lights = source.Get_Lights();

	if (lights.size() + 32u > CMapLightDocument::MAX_LIGHT_COUNT)
	{
		status = "Popup lighting exceeds the Area light limit.";
		return false;
	}

	unordered_map<string, size_t> indices;

	for (size_t i = 0; i < lights.size(); ++i)
	{
		// 판단 2. indices의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!indices.emplace(lights[i].lightId, i).second)
		{
			status = "Popup lighting source ID is duplicated: " + lights[i].lightId;
			return false;
		}
	}

	vector<string> copies;

	// 판단 3. 원본 조명 비교에서는 프로젝트에서 추가한 이 스포트라이트를 고정 ID로 제외한다.
	if (!sourceOnly)
	{
		copies.push_back("light.LV_LUT_MIDNIGHTC_ED.1");
	}

	for (unsigned i = 151u; i <= 179u; ++i)
	{
		copies.push_back("light.kouku.source.sl05." + std::to_string(i));
	}

	copies.push_back("light.kouku.source.sl05.227");
	copies.push_back("light.kouku.source.sl05.228");
	vector<string> excluded = {"light.kouku.source.ps.265", "light.kouku.source.ps.267", "light.kouku.source.ps.268"};

	for (unsigned i = 105u; i <= 110u; ++i)
	{
		excluded.push_back("light.kouku.source.sl04." + std::to_string(i));
	}

	for (unsigned i = 113u; i <= 117u; ++i)
	{
		excluded.push_back("light.kouku.source.sl04." + std::to_string(i));
	}

	for (const auto& id : excluded)
	{
		const auto found = indices.find(id);

		// 판단 4. indices의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (found == indices.end())
		{
			status = "Popup lighting exclusion is missing: " + id;
			return false;
		}

		lights[found->second].enabled = false;
	}

	// 판단 5. lights에 넣을 값은 copies의 각 항목에서 가져온다.
	for (const auto& id : copies)
	{
		const auto found = indices.find(id);

		// 판단 5-1. indices의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (found == indices.end())
		{
			status = "Popup lighting source is missing: " + id;
			return false;
		}

		auto copy = lights[found->second];
		copy.lightId = "popup." + id;

		// 판단 5-2. indices의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!indices.emplace(copy.lightId, lights.size()).second)
		{
			status = "Popup lighting copy ID already exists: " + copy.lightId;
			return false;
		}

		copy.position.z -= 204.8f;

		// 판단 5-3. copy.position.z가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(copy.position.z))
		{
			status = "Popup lighting offset is non-finite: " + id;
			return false;
		}

		lights.push_back(std::move(copy));
	}

	auto document = source;

	if (!document.Replace_Authored(lights, source.Get_NextLightOrdinal(), status))
	{
		return false;
	}

	auto staged = std::make_shared<CMapLightPresentationRuntime>();

	if (!staged->Replace_Document(document))
	{
		status = staged->Get_Status();
		return false;
	}

	result = std::move(staged);

	return true;
}

bool_t Prepare_GateMapLights(
	const CMapLightDocument& source,
	const size_t gateIndex,
	shared_ptr<CMapLightPresentationRuntime>& result,
	string& status,
	const bool_t sourceOnly)
{
	result.reset();

	if (gateIndex != 0u && gateIndex != 2u)
	{
		return true;
	}

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!source.Is_Ready() || source.Get_AreaId() != KOUKUSAYDON_AREA_ID)
	{
		status = "Gate lighting requires the current Kouku Area light document.";
		return false;
	}

	auto document = source;

	if (gateIndex == 0u)
	{
		shared_ptr<CMapLightPresentationRuntime> popup;

		if (!Prepare_PopupMapLights(source, popup, status, sourceOnly))
		{
			return false;
		}

		document = popup->Get_Document();
	}

	auto lights = document.Get_Lights();
	const string popupSpotlightId = "popup.light.LV_LUT_MIDNIGHTC_ED.1";
	bool foundPopupSpotlight = false;

	for (auto& light : lights)
	{
		if (gateIndex == 2u)
		{
			// 저작 조명을 덮어쓰지 않고 어두운 무대의 배경 마스크만 유지한다.
			const bool backgroundLight =
				light.groupId == "source_baked_character" || light.groupId == "source_direct" ||
				light.lightId == "light.LV_LUT_MIDNIGHTC_ED.1" || light.lightId == "light.LV_LUT_MIDNIGHTC_ED.2" ||
				light.lightId == "light.LV_LUT_MIDNIGHTC_ED.3" || light.lightId == "light.LV_LUT_MIDNIGHTC_ED.4" ||
				light.lightId == "light.LV_LUT_MIDNIGHTC_ED.5";

			if (backgroundLight)
			{
				light.enabled = false;
			}

			continue;
		}

		if (light.lightId == "light.LV_LUT_MIDNIGHTC_ED.1" || light.lightId == "light.LV_LUT_MIDNIGHTC_ED.6")
		{
			light.enabled = false;
		}

		if (light.lightId == popupSpotlightId)
		{
			light.enabled = true;
			foundPopupSpotlight = true;
		}
	}

	if (gateIndex == 0u && !sourceOnly && !foundPopupSpotlight)
	{
		status = "Gate spotlight is missing: " + popupSpotlightId;
		return false;
	}

	if (!document.Replace_Authored(lights, source.Get_NextLightOrdinal(), status))
	{
		return false;
	}

	auto staged = std::make_shared<CMapLightPresentationRuntime>();

	if (!staged->Replace_Document(document))
	{
		status = staged->Get_Status();
		return false;
	}

	result = std::move(staged);

	return true;
}

// 호출 위치 · KoukuArenaPresentation::Read_CameraTrack
// value가 유효한 경우 그리고 value->Get_Type() 값이 type와 같은 경우 value를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::DATA_JSON_VALUE* Required(
	const Client::DATA_JSON_VALUE& object, const char* name, const Client::DATA_JSON_TYPE type)
{
	const Client::DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// name로 지정한 JSON 값을 객체 형식으로 읽는다.
bool Has_ExactProperties(const Client::DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}

	// 판단 1. names의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const string_view name : names)
	{
		if (nullptr == object.Find(name))
		{
			return false;
		}
	}

	return true;
}

// object가 JSON 객체가 아닌 경우 false를 반환한다. name로 지정한 JSON 값을 객체 형식으로 읽는다.
bool Has_ShotProperties(
	const Client::DATA_JSON_VALUE& object,
	const initializer_list<string_view> required,
	const initializer_list<string_view> optional)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 object의 JSON 형식을 먼저 확인한다.
	if (!object.Is_Object())
	{
		return false;
	}

	size_t known = 0u;

	for (const string_view name : required)
	{
		if (nullptr == object.Find(name))
		{
			return false;
		}

		++known;
	}

	for (const string_view name : optional)
	{
		if (nullptr != object.Find(name))
		{
			++known;
		}
	}

	return object.Get_Object().size() == known;
}

// value의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
bool Is_StableId(const string_view value)
{
	if (value.empty() || value.size() > 128u || value == "." || value == "..")
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const unsigned char c)
		{
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
				   c == '.';
		});
}

// value의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
bool Is_DisplayText(const string_view value)
{
	return !value.empty() && value.size() <= 512u &&
		   std::none_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char c)
			   {
				   return c < 0x20u;
			   });
}

// Client::CMapAssetCatalog::Get_MapDataRoot의 처리 결과를 호출자가 받는 반환값으로 전달한다.
std::filesystem::path Find_CameraShotDocument()
{
	return Client::CMapAssetCatalog::Get_MapDataRoot() /
		   (std::filesystem::path(string(KOUKUSAYDON_AREA_ID)).wstring() + L".camerashots.json");
}

// JSON 항목에서 숫자 값을 읽어 parts[index]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool Read_Float3(const Client::DATA_JSON_VALUE* value, const f32_t limit, float3_t& out)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	f32_t parts[3]{};

	for (size_t index = 0; index < 3u; ++index)
	{
		const Client::DATA_JSON_VALUE& part = value->Get_Array()[index];

		if (!part.Is_Number() || !std::isfinite(part.Get_Number()) || std::abs(part.Get_Number()) > limit)
		{
			return false;
		}

		parts[index] = static_cast<f32_t>(part.Get_Number());
	}

	out = float3_t(parts[0], parts[1], parts[2]);

	return true;
}

// value가 null인 경우 또는 value가 JSON 숫자가 아닌 경우 false를 반환한다. 입력 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 out에 기록한다.
bool Read_Uint(const Client::DATA_JSON_VALUE* value, const uint32_t maximum, uint32_t& out)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > maximum || std::floor(number) != number)
	{
		return false;
	}

	out = static_cast<uint32_t>(number);

	return true;
}

bool Read_CameraTrack(
	const Client::DATA_JSON_VALUE& value,
	const string& shotId,
	Client::VALTAN_CINEMATIC_CAMERA_CUE& outCue,
	string& outStatus)
{
	if (!Has_ExactProperties(value, {"durationMs", "interpolation", "easing", "keyframes"}))
	{
		outStatus = "KoukuSaydon camera track shape is invalid: " + shotId;
		return false;
	}

	const Client::DATA_JSON_VALUE* interpolation = Required(value, "interpolation", Client::DATA_JSON_TYPE::STRING);
	const Client::DATA_JSON_VALUE* easing = Required(value, "easing", Client::DATA_JSON_TYPE::STRING);
	const Client::DATA_JSON_VALUE* keyframes = Required(value, "keyframes", Client::DATA_JSON_TYPE::ARRAY);
	uint32_t durationMs = 0u;

	// 판단 1. interpolation의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == interpolation || nullptr == easing || nullptr == keyframes ||
		!Read_Uint(value.Find("durationMs"), CAMERA_TRACK_MAX_DURATION_MS, durationMs) || 0u == durationMs ||
		keyframes->Get_Array().empty() || keyframes->Get_Array().size() > CAMERA_TRACK_MAX_KEYFRAMES)
	{
		outStatus = "KoukuSaydon camera track values are invalid: " + shotId;
		return false;
	}

	if ("LINEAR" == interpolation->Get_String())
	{
		outCue.eInterpolation = Client::VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR;
	}
	else if ("CATMULL_ROM" == interpolation->Get_String())
	{
		outCue.eInterpolation = Client::VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
	}
	else
	{
		outStatus = "KoukuSaydon camera track interpolation is unknown: " + shotId;
		return false;
	}

	if ("LINEAR" == easing->Get_String())
	{
		outCue.eEasing = Client::VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	}
	else if ("SMOOTHSTEP" == easing->Get_String())
	{
		outCue.eEasing = Client::VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
	}
	else if ("HOLD" == easing->Get_String())
	{
		outCue.eEasing = Client::VALTAN_CINEMATIC_CAMERA_EASING::HOLD;
	}
	else
	{
		outStatus = "KoukuSaydon camera track easing is unknown: " + shotId;
		return false;
	}

	outCue.strCueId = shotId;
	outCue.strPatternId.clear();
	outCue.strStageId.clear();
	outCue.strStageActionId.clear();
	outCue.iStageIndex = 0u;
	outCue.iDurationMs = durationMs;
	outCue.iTransitionInMs = 0u;
	outCue.iTransitionOutMs = 0u;
	/* 추적할 복제 배우가 없는 월드 공간 카메라 숏이다.
		   레벨에서 관리하는 보간으로 다음 카메라에 인계한다. */
	outCue.eTrackingMode = Client::VALTAN_CINEMATIC_TRACKING_MODE::WORLD;
	outCue.vTrackingOrigin = float3_t(0.f, 0.f, 0.f);
	outCue.fShakeAmplitude = 0.f;
	outCue.iShakeDurationMs = 0u;
	outCue.Keyframes.clear();
	outCue.Keyframes.reserve(keyframes->Get_Array().size());
	uint32_t previousTimeMs = 0u;
	unordered_set<string> sceneIds;

	// 판단 2. keyframes->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const Client::DATA_JSON_VALUE& entry : keyframes->Get_Array())
	{
		if (!Has_ShotProperties(entry, {"sceneId", "timeMs", "eye", "lookAt", "fovYDegrees"}, {"up"}))
		{
			outStatus = "KoukuSaydon camera keyframe shape is invalid: " + shotId;
			return false;
		}

		Client::VALTAN_CINEMATIC_CAMERA_KEYFRAME keyframe;
		const Client::DATA_JSON_VALUE* sceneId = Required(entry, "sceneId", Client::DATA_JSON_TYPE::STRING);
		const Client::DATA_JSON_VALUE* fov = Required(entry, "fovYDegrees", Client::DATA_JSON_TYPE::NUMBER);
		uint32_t timeMs = 0u;

		// 판단 2-1. sceneIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == sceneId || !Is_StableId(sceneId->Get_String()) ||
			!sceneIds.emplace(sceneId->Get_String()).second || !Read_Uint(entry.Find("timeMs"), durationMs, timeMs) ||
			!Read_Float3(entry.Find("eye"), CAMERA_SHOT_MAX_COORDINATE, keyframe.vEye) ||
			!Read_Float3(entry.Find("lookAt"), CAMERA_SHOT_MAX_COORDINATE, keyframe.vLookAt) || nullptr == fov ||
			!std::isfinite(fov->Get_Number()) || fov->Get_Number() <= 1.0 || fov->Get_Number() >= 179.0)
		{
			outStatus = "KoukuSaydon camera keyframe values are invalid: " + shotId;
			return false;
		}

		if (outCue.Keyframes.empty())
		{
			if (0u != timeMs)
			{
				outStatus = "KoukuSaydon camera track must start at 0ms: " + shotId;
				return false;
			}
		}
		else if (timeMs <= previousTimeMs)
		{
			outStatus = "KoukuSaydon camera keyframes must advance: " + shotId;
			return false;
		}

		const f32_t dx = keyframe.vLookAt.x - keyframe.vEye.x;
		const f32_t dy = keyframe.vLookAt.y - keyframe.vEye.y;
		const f32_t dz = keyframe.vLookAt.z - keyframe.vEye.z;

		if (CAMERA_TRACK_MIN_LOOK_DISTANCE > std::sqrt(dx * dx + dy * dy + dz * dz))
		{
			outStatus = "KoukuSaydon camera keyframe has no view direction: " + shotId;
			return false;
		}

		keyframe.strSceneId = sceneId->Get_String();

		if (const auto* up = entry.Find("up"))
		{
			if (!Read_Float3(up, 1.f, keyframe.vUp))
			{
				outStatus = "Camera up must be a finite direction: " + shotId;
				return false;
			}

			const auto forward = XMVector3Normalize(XMLoadFloat3(&keyframe.vLookAt) - XMLoadFloat3(&keyframe.vEye));

			// 판단 2-2. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
			if (XMVectorGetX(XMVector3LengthSq(XMVector3Cross(XMLoadFloat3(&keyframe.vUp), forward))) < 0.000001f)
			{
				outStatus = "Camera up must not be parallel to its view: " + shotId;
				return false;
			}

			keyframe.hasUp = true;
		}

		keyframe.iTimeMs = timeMs;
		keyframe.fFovYDegrees = static_cast<f32_t>(fov->Get_Number());
		previousTimeMs = timeMs;
		outCue.Keyframes.push_back(std::move(keyframe));
	}

	if (outCue.Keyframes.size() > 1u && outCue.Keyframes.back().iTimeMs != durationMs)
	{
		outStatus = "KoukuSaydon camera track must end at its duration: " + shotId;
		return false;
	}

	return true;
}

// shot.fYawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool Contains_CameraShot(
	const Client::CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT& shot, const float3_t& position, const f32_t margin)
{
	const f32_t deltaX = position.x - shot.vCenter.x;
	const f32_t deltaZ = position.z - shot.vCenter.z;
	const f32_t yaw = XMConvertToRadians(shot.fYawDegrees);
	const f32_t cosine = std::cos(yaw);
	const f32_t sine = std::sin(yaw);
	const f32_t localX = cosine * deltaX - sine * deltaZ;
	const f32_t localZ = sine * deltaX + cosine * deltaZ;

	return std::abs(localX) <= shot.vHalfExtents.x + margin &&
		   std::abs(position.y - shot.vCenter.y) <= shot.vHalfExtents.y + margin &&
		   std::abs(localZ) <= shot.vHalfExtents.z + margin;
}

// 시작·끝 위치의 각 축을 같은 계수 t로 선형 보간한다.
float3_t Lerp_Float3(const float3_t& from, const float3_t& to, const f32_t t)
{
	return float3_t(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, from.z + (to.z - from.z) * t);
}

// std::filesystem::is_regular_file(adjacent) 조건이 맞는 경우 adjacent를 반환한다.
std::filesystem::path Find_StageMarkerDocument()
{
	wchar_t modulePath[32768]{};
	const DWORD length = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));

	if (0u == length || length >= std::size(modulePath))
	{
		return {};
	}

	const std::filesystem::path moduleDirectory = std::filesystem::path(modulePath).parent_path();
	const std::filesystem::path fileName = L"KOUKUSAYDON_ARENA.stagemarkers.json";
	const std::filesystem::path adjacent = moduleDirectory / L"DataFiles" / L"World" / fileName;

	// 판단 1. 실행 파일 바로 옆의 문서를 먼저 찾고 상위 배치 경로도 확인한다. 실행 디렉터리가 달라도 같은 무대 마커
	// 파일을 찾기 위한 순서다.
	if (std::filesystem::is_regular_file(adjacent))
	{
		return adjacent;
	}

	const std::filesystem::path parent = moduleDirectory.parent_path() / L"DataFiles" / L"World" / fileName;

	return std::filesystem::is_regular_file(parent) ? parent : adjacent;
}
NS_END

Client::CLevel_KoukuSaydonArena* Client::CLevel_KoukuSaydonArena::s_pActiveInstance = nullptr;

NS_BEGIN(Client)
// 생성한 쿠크 아레나 레벨을 디버그·연출 서비스가 찾을 현재 활성 인스턴스로 등록한다.
CLevel_KoukuSaydonArena::CLevel_KoukuSaydonArena(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CLevel{pDevice, pContext}
{
	s_pActiveInstance = this;
}

CLevel_KoukuSaydonArena::~CLevel_KoukuSaydonArena()
{
	Stop_RaidBgm();
	Stop_CompositionCamera(true);
	Clear_EntranceTriggerMarkers();
	Clear_Gate3Auras();
	Clear_JokerTargetMarker();

	if (this == s_pActiveInstance)
	{
		s_pActiveInstance = nullptr;
	}

	Debug_StopWorldObjectPreview();
	Debug_StopCompositionWorldPreview();
	Debug_StopGateObjects();
	// 관문 포커스는 이 아레나의 세션 상태다. 다음 레벨은 기본 상태에서 시작한다.
	CCombatHUDViewModel::Get().Clear_BossFocus();

	for (const auto& player : m_NameplatePlayers)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto character = player.pCharacter.lock())
		{
			character->Set_CinematicPresentationSuppressed(false);
		}
	}

	m_PlayerController.Set_LocalCharacter(nullptr);
	m_PlayerController.Set_CommandSink(nullptr);
	m_Replication.Reset();
	m_pWorldEntityCommandSink.reset();
	m_pPlayerCommandSink.reset();
	m_pCameraTarget.reset();
	m_pCamera.reset();

	for (auto& [id, cue] : m_OwnedWorldCues)
	{
		cue.player->Stop_All(Make_WorldSequenceTargets(), true);
	}

	m_OwnedWorldCues.clear();

	if (m_pMarioBombPlayer)
	{
		m_pMarioBombPlayer->Stop_All(Make_WorldSequenceTargets(), true);
	}

	m_pMarioBombPlayer.reset();
	m_MarioBombEmitters.clear();
	m_SequencePlayer.Clear();
	m_pMapLightAuthoringOverride.reset();
	m_pMapLightPresentation.reset();
	m_DeployRuntime.Clear();
	m_MapAssetManager.Clear();
}

// Level_Manager.cpp의 CLevel_Manager::Update가 현재 레벨에 프레임 경과 시간(초)을 넘겨 가상 호출한다.
void CLevel_KoukuSaydonArena::Update(const f32_t fTimeDelta)
{
	__super::Update(fTimeDelta);

	if (SERVER_WORLD_TRANSFER_PUMP_RESULT::NONE !=
		CLevelTransitionService::Pump_ServerApprovedWorldTransfer(LEVEL::KOUKUSAYDON_ARENA))
	{
		return;
	}

	// 판단 1. 승인된 월드 이동이나 접속 종료로 로비 복귀가 예약된 프레임에는 이전 관문의 입력·표현을 더 진행하지 않는다.
	if (!Update_Replication(fTimeDelta))
	{
		return;
	}

	Update_FollowCamera(fTimeDelta);

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	Update_LocalCharacter(localCharacter);
	Update_RaidProgress(fTimeDelta);

	// 도구 입력이 없어도 보류된 배치 요청의 기한과 늦게 도착한 응답은 처리한다.
	if (m_iPendingDebugGate != NO_ACTIVE_DEBUG_GATE || m_bDebugStartPending ||
		CNetworkManager::Get().Has_WorldEntitySpawnResults())
	{
		Update_GateCommandResults(fTimeDelta);
	}

	// STOP과 역할 변경을 먼저 반영해야 종료한 무대·카메라의 권한으로 이번 입력을 가로채지 않는다.
	Update_EncounterSequences(fTimeDelta);
	Update_CameraAndAudio(fTimeDelta);
	Update_Controller();
	Update_MapPresentation(fTimeDelta);
	Update_MadnessGauges(fTimeDelta, localCharacter);
	Update_StatusEffectText(fTimeDelta);
	// 관전 버튼이 확정한 대상의 HUD를 sprite Update_Late 제출 전에 같은 프레임에 맞춘다.
	// 이 호출은 표시만 갱신하며 로컬 입력이나 개인 창의 요청을 다시 소비하지 않는다.
	CClientUIManager::Get().Refresh_RaidHudPresentation();
}

HRESULT CLevel_KoukuSaydonArena::Initialize()
{
	m_SequencePlayer.Set_SoundAudience(Is_SequenceSoundAudience);

	const auto arenaStarted = GetTickCount64();
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC arenaTiming{"Kouku.Arena.Initialize", {}, {}};
	CProfiler* const pProfiler = CGameInstance::Get().Get_Profiler();

	// CProfilerScope initializeScope(pProfiler, "Level.Kouku.Initialize");
	if (FAILED(__super::Initialize()))
	{
		return E_FAIL;
	}

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::KOUKUSAYDON_ARENA);
	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.MapPlacementCommit");
		// 판단 1. pEntry의 멤버 pMapAreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pEntry || nullptr == pEntry->pMapAreaId || KOUKUSAYDON_AREA_ID != pEntry->pMapAreaId ||
			!m_MapAssetManager.Load_Area(pEntry))
		{
			OutputDebugStringA(("[Level_KoukuSaydonArena] " + m_MapAssetManager.Get_Status() + "\n").c_str());
			return E_FAIL;
		}
	}
	/* 활성화 전에 로더가 이 Area의 Deploy 프로토타입을 준비한다.
	   여기서는 준비된 모델을 복제한다. 같은 승인을 반복하면
	   프레임이 지연되고 중복 태그로 거절된다. */
	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.DeployCommit");
		if (!m_DeployRuntime.Load_Area(ETOUI(LEVEL::KOUKUSAYDON_ARENA), pEntry->pMapAreaId))
		{
			OutputDebugStringA(("[Level_KoukuSaydonArena][DeployProp] " + m_DeployRuntime.Get_Status() + "\n").c_str());
			m_MapAssetManager.Clear();
			return E_FAIL;
		}
	}

	if (!Reload_MapLights())
	{
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		return E_FAIL;
	}

	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.InitialVisibility");
		/* 플레이어가 레버를 찾을 수 있게 INTACT로 표시한다.
		   각 종이 다리는 레버를 당긴 뒤에만 나타나므로 지금 숨겨
		   첫 시퀀스 프레임 전 완성 자세가 번쩍이지 않게 한다. */
		vector<pair<uint64_t, DEPLOY_PROP_STATE>> hiddenBridges;
		hiddenBridges.reserve(KOUKUSAYDON_PAPER_BRIDGE_PLACEMENT_IDS.size() + 3u);

		// 판단 2. hiddenBridges에 넣을 값은 KOUKUSAYDON_PAPER_BRIDGE_PLACEMENT_IDS의 각 항목에서 가져온다.
		for (const uint64_t placementId : KOUKUSAYDON_PAPER_BRIDGE_PLACEMENT_IDS)
		{
			hiddenBridges.emplace_back(placementId, DEPLOY_PROP_STATE::DESPAWNED);
		}

		// 이 연출용 복제본은 시퀀스가 소유한다. 대기 중인 사본을 아레나에 추가 배치하지 않는다.
		hiddenBridges.emplace_back(KOUKUSAYDON_CUTSCENE_BOSS_PLACEMENT_ID, DEPLOY_PROP_STATE::DESPAWNED);
		hiddenBridges.emplace_back(KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID, DEPLOY_PROP_STATE::DESPAWNED);

		// 판단 3. 광대 상자가 파괴된 뒤에만 망원경을 표시한다.
		if (m_DeployRuntime.Find(KOUKUSAYDON_CARD_MAZE_TELESCOPE_PLACEMENT_ID))
		{
			hiddenBridges.emplace_back(KOUKUSAYDON_CARD_MAZE_TELESCOPE_PLACEMENT_ID, DEPLOY_PROP_STATE::DESPAWNED);
		}

		if (!m_DeployRuntime.Set_States(hiddenBridges))
		{
			OutputDebugStringA(
				("[Level_KoukuSaydonArena][PaperBridge] " + m_DeployRuntime.Get_Status() + "\n").c_str());
			m_DeployRuntime.Clear();
			m_MapAssetManager.Clear();
			return E_FAIL;
		}

		// 초기 가시성을 적용할 때 배치 조회표를 한 번 구성한다. emplace는
		// Find_Placement와 같은 첫 일치 항목을 보존하며 벡터 전체를 483번 순회하지 않는다.
		unordered_map<uint64_t, MAP_RUNTIME_PLACED_ENTRY*> placementIndex;
		auto& placements = m_MapAssetManager.Get_MutablePlacements();
		placementIndex.reserve(placements.size());

		for (auto& entry : placements)
		{
			placementIndex.emplace(entry.record.placementId, &entry);
		}

		const auto FindInitialPlacement = [&placementIndex](const uint64_t placementId)
		{
			const auto found = placementIndex.find(placementId);

			return found != placementIndex.end() ? found->second : nullptr;
		};

		/* 피날레가 각 배치를 해당 키프레임에 표시하므로 시작할
		   때는 숨긴다. 런타임이 찾을 수 없는 배치는 오류를
		   기록해 원인 없이 화면에 남지 않게 한다. */
		for (const uint64_t placementId : KOUKUSAYDON_CIRCUS_FINALE_PLACEMENT_IDS)
		{
			MAP_RUNTIME_PLACED_ENTRY* const entry = FindInitialPlacement(placementId);

			if (nullptr == entry || !CMapAssetManager::Set_RuntimeVisible(*entry, false))
			{
				OutputDebugStringA(("[Level_KoukuSaydonArena][CircusFinale] placement not hidden: " +
									std::to_string(placementId) + "\n")
									   .c_str());
			}
		}

		/* 팝업북 컷신에서 천막 아레나가 올라오므로 레벨 진입 때 미리
		   서 있지 않게 한다. 생성된 목록은 룰렛 바닥 반경 80
		   m의 모든 배치다. 서커스 광장은 800 m 떨어져 겹치지
		   않는다. */
		for (const uint64_t placementId : KOUKU_ARENA_HIDDEN_PLACEMENT_IDS)
		{
			MAP_RUNTIME_PLACED_ENTRY* const entry = FindInitialPlacement(placementId);

			if (nullptr == entry || !CMapAssetManager::Set_RuntimeVisible(*entry, false))
			{
				OutputDebugStringA(
					("[Level_KoukuSaydonArena][Arena] placement not hidden: " + std::to_string(placementId) + "\n")
						.c_str());
			}
		}
	}
	Build_CinematicStageAreas();
	// Release는 플레이 전에 레이드 소품을 준비한다. Debug는 월드 시퀀스 요청이
	// 들어올 때 같은 Prepare_InstanceResources 경로를 사용한다.
	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.WorldSequence.Load");
		if (FAILED(
				CGameInstance::Get().Add_Prototype(
					ETOUI(LEVEL::KOUKUSAYDON_ARENA),
					CWorldSequenceObject::PROTOTYPE_TAG,
					CWorldSequenceObject::Create(m_pDevice, m_pContext))))
		{
			return E_FAIL;
		}

		auto sequenceTargets = Make_WorldSequenceTargets();

		if (!m_SequencePlayer.Load_PreparedArea(pEntry->pMapAreaId, sequenceTargets))
		{
			OutputDebugStringA(
				("[Level_KoukuSaydonArena][WorldSequence] " + m_SequencePlayer.Get_Status() + "\n").c_str());
			return E_FAIL;
		}
		else
		{
#ifdef _DEBUG
			// 판단 4. CProfilerScope prepareScope(pProfiler, "Level.Kouku.JokerCards.Prewarm");
			// 카드 여섯 장과 조커 한 장은 비동기 이펙트 의존성이 없다. 공용 큐
			// 플레이어는 m_SequencePlayer가 준비한 복제본을 그대로 빌린다.
			if (!m_SequencePlayer.Prewarm_ObjectInstances("world.object.instance.kouku.card", 6u, sequenceTargets) ||
				!m_SequencePlayer
					 .Prewarm_ObjectInstances("world.object.instance.kouku.joker_card", 1u, sequenceTargets))
			{
				OutputDebugStringA(
					("[Level_KoukuSaydonArena][JokerPrewarm] " + m_SequencePlayer.Get_Status() + "\n").c_str());
				return E_FAIL;
			}
#endif
		}
	}

	string stageStatus;

	if (!Load_StageMarkers(stageStatus))
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena] " + stageStatus + "\n").c_str());
		return E_FAIL;
	}

	/* 숏 문서가 없거나 검증에 실패하면 저작 카메라만 생략한다.
	   사유를 기록하고 추적 카메라로 아레나에 입장한다. */
	if (!Load_CameraShots(m_strCameraShotStatus))
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena][CameraShot] " + m_strCameraShotStatus + "\n").c_str());
	}

	// 판단 5. Ready_Layer_Camera의 성공을 전제로 scope이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_Layer_Camera(TEXT("Layer_Camera"))))
	{
		return E_FAIL;
	}

	CClientReplication::DESC replicationDesc{};
	/* 트리거 이동 중 JSON을 기다리지 않도록 미리 생성한다.
	   레벨 전환 프레임에는 첫 Update 전에 Render가
	   올 수 있으므로 생성 직후 숨긴다. */
	/* 이 무대의 흔들리는 카드와 회전하는 바닥은 대부분 matinee 대신
	   EFActorMotion을 사용한다. 해당 문서가 없는 무대도 정상이다. */
	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.SelfMotion.Load");
		if (!m_MapAssetManager.Load_SelfMotions())
		{
			OutputDebugStringA("[Level_KoukuSaydonArena] Self-motion document was rejected.\n");
		}
	}

	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.UI.Create");
		m_pTriggerMoveFadeView = std::make_unique<CUILayoutRuntime>(
			m_pDevice,
			m_pContext,
			ETOUI(LEVEL::KOUKUSAYDON_ARENA),
			TEXT("Layer_UI"),
			L"UI/KoukuFade/KoukuFadeUI.json");
		m_pTriggerMoveFadeView->Set_SlotVisible("KoukuFade_Screen", false);
		m_pTriggerMoveFadeView->Set_SlotCinematicOverlay("KoukuFade_Screen", true);
		m_pMadnessGaugeView =
			std::make_unique<CKoukuMadnessGaugeView>(m_pDevice, m_pContext, ETOUI(LEVEL::KOUKUSAYDON_ARENA));

		for (unique_ptr<CKoukuMadnessGaugeView>& pOther : m_OtherMadnessGaugeViews)
		{
			pOther = std::make_unique<CKoukuMadnessGaugeView>(m_pDevice, m_pContext, ETOUI(LEVEL::KOUKUSAYDON_ARENA));
		}

		m_pDeadSceneView = std::make_unique<CUILayoutRuntime>(
			m_pDevice,
			m_pContext,
			ETOUI(LEVEL::KOUKUSAYDON_ARENA),
			TEXT("Layer_UI"),
			L"UI/DeadScene/DeadSceneUI.json");
		m_pDeadSceneView->Set_AllSlotsVisible(false);
		CCombatHUDViewModel::Get().Set_DeadSceneTextRects({});
	}

	/* 처음에는 숨긴 채 생성한다. F1 Developer Tools에서 시상 미리보기로 사용할 수 있다. */
	m_pMvpResultView = std::make_unique<CMvpResultView>(m_pDevice, m_pContext, ETOUI(LEVEL::KOUKUSAYDON_ARENA));

	/* 쿠크는 epicGateCommanderClearSuccess_Set02의
	   위치·크기·알파 변화를 키프레임 문서로 재생한다.
	   흰 조명 레이어는 Set의 colorTransform에서
	   쿠크의 파랑을 0으로 만들어 금색이 된다. 원본
	   epicgatecommonclear.gfx의 MainTimeline은
	   1920×1080에서 translateX -6400 twips로 배치한다.
	   로컬 x에서 320을 뺀 뒤 2/3로 줄여 1280×720으로
	   옮기는 변환은 생성된 키에 들어 있다. */
	m_pRaidClearView = std::make_unique<CUILayoutRuntime>(
		m_pDevice,
		m_pContext,
		ETOUI(LEVEL::KOUKUSAYDON_ARENA),
		TEXT("Layer_UI"),
		L"UI/RaidClear/RaidClear_Kouku_Layout.json");
	m_pRaidClearView->Set_AllSlotsVisible(false);

	/* 좌측 상단 진행 패널에 이 아레나의 레이드 세 관문을 표시한다. */
	m_GateProgressView.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::KOUKUSAYDON_ARENA));
	/* GameMsg의 tip.name.scene_group_index_name_contents_commanderraid_37081_1은
	   군단장 이름이다. 시상 화면이 쓰는 지역 이름과 구분한다. */
	m_GateProgressView.Set_Raid(
		L"\xAD11\xAE30\xAD70\xB2E8\xC7A5 \xCFE0\xD06C\xC138\xC774\xD2BC",
		CMvpAwardCatalog::Get().Find_DifficultyText("normal"),
		KOUKU_GATE_COUNT);
	m_GateProgressView.Set_Progress(1u, 0u);
	m_InteractKeyPrompt.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::KOUKUSAYDON_ARENA), "LV_LUT_MIDNIGHTC_ED");

	replicationDesc.pDevice = m_pDevice;
	replicationDesc.pContext = m_pContext;
	replicationDesc.iPrototypeLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
	replicationDesc.iLayerLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
	replicationDesc.strMapAreaId = pEntry->pMapAreaId;
	replicationDesc.strPlayerLayerTag = TEXT("Layer_Player");
	replicationDesc.strWorldEntityLayerTag = TEXT("Layer_WorldEntity");
	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.Replication.Initialize");
		if (!m_Replication.Initialize(replicationDesc))
		{
			return E_FAIL;
		}
	}

	m_pPlayerCommandSink = make_shared<CNetworkPlayerCommandSink>();
	m_pWorldEntityCommandSink = make_shared<CNetworkWorldEntityCommandSink>();
	m_PlayerController.Set_CommandSink(m_pPlayerCommandSink);
	m_PlayerController.Set_MovementSurfaceResolver(
		[this](const float3_t& origin, const float3_t& direction, float3_t& surface)
		{
			const bool_t mapHit = m_MapAssetManager.Try_PickMovementSurface(origin, direction, surface);
			const f32_t limit = mapHit ? XMVectorGetX(XMVector3Length(XMLoadFloat3(&surface) - XMLoadFloat3(&origin)))
									   : (numeric_limits<f32_t>::max)();

			// 부서지는 바닥과 펼쳐지는 다리는 맵 배치가 아닌 Deploy가 상태를 소유한다.
			return m_DeployRuntime.Try_PickMovementSurface(origin, direction, limit, surface) || mapHit;
		});
	m_PlayerController.Set_ItemTargetResolver(
		[this](const float3_t& origin, const float3_t& direction)
		{
			return m_Replication.Find_ItemTargetPlayerFromRay(origin, direction);
		});
	m_ChatBubbleView.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::KOUKUSAYDON_ARENA));
#ifdef _DEBUG
	m_PlayerController.Set_DebugMarioJumpEnabled(true);
#endif
	{
		// CProfilerScope scope(pProfiler, "Level.Kouku.Controller.Prepare");
		if (!m_PlayerController.Initialize_TargetingPreview(ETOUI(LEVEL::KOUKUSAYDON_ARENA)) ||
			!m_PlayerController.Initialize_ClickMoveEffect(ETOUI(LEVEL::KOUKUSAYDON_ARENA)))
		{
			return E_FAIL;
		}
	}

	(void)Load_EntranceTriggerMarkers();

#ifdef _DEBUG
	/* 와이어를 만들 수 없으면 진단을 기록하고
	   아레나 입장은 계속한다. */
	if (!Ready_DebugStageEntryTriggers(pEntry->pMapAreaId))
	{
		OutputDebugStringA(
			"[Level_KoukuSaydonArena] Debug stage entry Trigger Box "
			"presentation failed.\n");
	}
#endif

#ifndef _DEBUG
	string raidPreparationStatus;
	if (!Prepare_EntryRaidResources(raidPreparationStatus))
	{
		Write_EffectFailureDiagnostic("Kouku.Loading.RaidPreparationFailed", raidPreparationStatus);
		OutputDebugStringA(("[Level_KoukuSaydonArena][RaidPrewarm] " + raidPreparationStatus + "\n").c_str());
		return E_FAIL;
	}
#endif

	Write_EffectFailureDiagnostic("Kouku.Arena.Ready", "elapsed_ms=" + std::to_string(GetTickCount64() - arenaStarted));

	return S_OK;
}

HRESULT CLevel_KoukuSaydonArena::Render()
{
	const HRESULT drawn = __super::Render();

	if (FAILED(drawn))
	{
		return drawn;
	}

	if (Is_CinematicPresentationActive())
	{
		return drawn;
	}

	/* 시상 화면은 전체 화면 모달이므로 열린 동안 월드 공간 글자를 모두 숨긴다. */
	if (nullptr == m_pMvpResultView || !m_pMvpResultView->Is_Visible())
	{
		auto worldUIPlayers = m_NameplatePlayers;
		std::erase_if(
			worldUIPlayers,
			[this](const auto& player)
			{
				return !m_Replication.Should_ShowKoukuPlayerWorldUI(player.iNetEntityId);
			});
		m_PlayerNameplateView.Render(worldUIPlayers, &m_Replication.Get_PartyRoster());
		m_ChatBubbleView.Render(m_Replication, worldUIPlayers);
	}
#ifdef _DEBUG
	CClientWindowDisplay::Update_DebugWindowTitle(TEXT("KoukuSaydon arena loading complete"));
#endif
	/* 장면 위에 보이도록 마지막에 그린다. 표시된 키를
	   누르면 서버가 제시한 상호작용 명령만 요청한다.
	   플레이어를 이동시킬지는 서버가 결정한다. */
	/* 상호작용 박스가 유효할 때 CInteractKeyPromptView가
	   플레이어 머리 위에 원본 키를 그린다. 마리오 구간은 위 방향키로도
	   같은 제안에 응답하므로 별도 글자로 안내한다. */
	m_InteractKeyPrompt.Render_Text();

	const float2_t viewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t promptScale = (std::min)(viewport.x / 1280.f, viewport.y / 720.f);
	const f32_t promptLineSpacing = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), L"0").y;

	const auto drawPrompt =
		[&](const wchar_t* text, const f32_t heightRatio, const f32_t sizeMultiplier, const vector_t tint)
	{
		UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			text,
			viewport.x * 0.5f,
			viewport.y * heightRatio,
			promptLineSpacing * promptScale * sizeMultiplier,
			tint);
	};

	if (m_bGate3AuraOccupied)
	{
		CRaidGateProgressView::Render_AssemblyCountdown(m_fGate3AuraSecondsLeft);
	}

	const string& offered = CCombatHUDViewModel::Get().Get_InteractPromptTriggerId();

	if (!offered.empty() && 0u != CCombatHUDViewModel::Get().Get_Player().iMarioStage)
	{
		/* 소스 문자 집합에 관계없이 런타임 문자열이 같도록
		   아래의 한글 리터럴에는 유니버설 문자 표기를 쓴다. */
		const tchar_t* const PROMPT = TEXT("[ Up ]");

		drawPrompt(PROMPT, 0.62f, 1.f, Colors::White);
	}

	/* 카드 미로에서는 해당 플레이어가 찾을 무늬와 개수, 또는 망원경 역할을
	   표시한다. 한글 리터럴에는 위 안내와 같은 문자 표기를 사용한다. */
	const HUD_KOUKU_GIMMICK_STATE& maze = CCombatHUDViewModel::Get().Get_KoukuGimmick();

	if (LostArk::Shared::CARD_MAZE_ROLE::NONE != maze.eCardMazeRole ||
		CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode == LostArk::Shared::KOUKU_HUD_MODE::MAZE)
	{
		wstring text;

		if (LostArk::Shared::CARD_MAZE_ROLE::NONE == maze.eCardMazeRole && m_bCardMazeClownBoxAlive)
		{
			text = L"[ Q ] Break the clown box at the maze center";
		}
		else if (LostArk::Shared::CARD_MAZE_ROLE::NONE == maze.eCardMazeRole && m_bCardMazeTelescopeShown)
		{
			text = L"[ Q ] Strike the telescope at the maze center (G is not used)";
		}

		if (maze.CardMaze.flags & 1u)
		{
			text = L"[ TELESCOPE ON ]";
		}
		else if (maze.CardMaze.flags & 2u)
		{
			text = L"[ ESCAPED / WAITING FOR THE OTHER HUNTERS ]";
		}

		/* Debug 1인 진행자는 망원경 역할과 조각 수집을
		   겸하므로 두 안내를 동시에 표시할 수 있다. 무늬 이름은
		   유니버설 문자로 표기하며 YoonGasiIIM 스프라이트
		   폰트가 필요한 한글 음절을 제공한다. */
		if (LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE != maze.eCardMazeSuit)
		{
			if (!text.empty())
			{
				text += L" ";
			}

			switch (maze.eCardMazeSuit)
			{
			/* hateu */
			case LostArk::Shared::MECHANIC_CARD_SYMBOL::HEART:
				text += L"\uD558\uD2B8";
				break;
			/* seupeideu */
			case LostArk::Shared::MECHANIC_CARD_SYMBOL::SPADE:
				text += L"\uC2A4\uD398\uC774\uB4DC";
				break;
			/* keullobeo */
			case LostArk::Shared::MECHANIC_CARD_SYMBOL::CLUB:
				text += L"\uD074\uB85C\uBC84";
				break;
			/* daia */
			case LostArk::Shared::MECHANIC_CARD_SYMBOL::DIAMOND:
				text += L"\uB2E4\uC774\uC544";
				break;
			/* munyang */
			default:
				text += L"\uBB38\uC591";
				break;
			}

			/* ‘<무늬> 조각 × N’ 형식으로 이 수집자가 모은 조각 수를 표시한다. */
			text += L" \uC870\uAC01 x " + std::to_wstring(maze.iCardMazeKills);
		}

		if (maze.CardMaze.flags & 4u)
		{
			text += L" EXIT (" + std::to_wstring(static_cast<int>(maze.CardMaze.exitX)) + L", " +
					std::to_wstring(static_cast<int>(maze.CardMaze.exitZ)) + L")";
		}

		drawPrompt(text.c_str(), 0.68f, 1.f, Colors::White);
	}

	/* 퇴장 검사에 쓰는 일치 개수는 서버가 진입 플레이어 기준으로 전달한다.
	   머리 위 표식은 마리오 밖의 다른 플레이어를 가리킬 수 있다. */
	const auto& mario = CCombatHUDViewModel::Get().Get_Player();

	if (m_fMarioProgressNoticeSeconds > 0.f && mario.isValid && mario.iMarioStage >= 1u && mario.iMarioStage <= 4u &&
		m_iMarioProgressColor >= 1u && m_iMarioProgressColor <= 3u)
	{
		static constexpr const wchar_t* BALL_NAMES[3] = {
			L"\uBE68\uAC04\uC0C9 \uACF5",
			L"\uD30C\uB780\uC0C9 \uACF5",
			L"\uB178\uB780\uC0C9 \uACF5"};
		const auto color = m_iMarioProgressColor;
		const wstring progress = L"[" + std::to_wstring(m_iMarioProgressCount) + L" / 3] " + BALL_NAMES[color - 1u];
		const vector_t tint = 1u == color ? Colors::Red : 2u == color ? Colors::DeepSkyBlue : Colors::Gold;
		const f32_t alpha = std::clamp(m_fMarioProgressNoticeSeconds / MARIO_PROGRESS_FADE_SECONDS, 0.f, 1.f);

		drawPrompt(progress.c_str(), 0.68f, 1.f, XMVectorSetW(XMVectorScale(tint, alpha), alpha));
	}

	/* 마리오에서는 한 색의 마지막 원본 공이 터질 때 그 색의 저주가
	   풀린다. 위와 같이 한글은 유니버설 문자로 표기한다. */
	if (m_iMarioCurseNoticeColor >= 0 && m_iMarioCurseNoticeColor < 3)
	{
		/* 해제된 인형의 색에 맞춰 ‘빨간·파란·노란 인형의 저주
		   해제’를 표시한다. */
		static constexpr const tchar_t* NOTICES[3] = {
			TEXT("\uBE68\uAC04 \uC778\uD615\uC758 \uC800\uC8FC \uD574\uC81C"),
			TEXT("\uD30C\uB780 \uC778\uD615\uC758 \uC800\uC8FC \uD574\uC81C"),
			TEXT("\uB178\uB780 \uC778\uD615\uC758 \uC800\uC8FC \uD574\uC81C")};
		const tchar_t* const notice = NOTICES[m_iMarioCurseNoticeColor];
		const vector_t tint = 0 == m_iMarioCurseNoticeColor   ? Colors::Red
							  : 1 == m_iMarioCurseNoticeColor ? Colors::DeepSkyBlue
															  : Colors::Gold;

		drawPrompt(notice, 0.5f, 2.f, tint);
	}

	/* 원본 피해 글자 레이어처럼 상태 글자를 마지막에 그려
	   장면과 앞의 두 상호작용 안내 위에 나타나게 한다. */
	m_StatusEffectTextView.Render(m_Replication.Get_KoukuWorldUISubjectId());
	/* 시상 라벨은 상태 글자를 포함한 레벨의 다른 표시 위에 그린다. 시상
	   이미지는 Layer_UI의 CUI_Sprite가 그리므로 여기서 추가
	   호출하지 않는다. */
	/* 관문 진행 패널과 안내 글자는 시상 라벨 아래에 표시한다. */
	m_GateProgressView.Render_Text();

	// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Render에 접근한다.
	if (nullptr != m_pMvpResultView)
	{
		CUITextLayerScope PageText(UI_TEXT_LAYER::PAGE);

		m_pMvpResultView->Render();
	}

	return drawn;
}

// 입력 screenOffset와 feetOffsetMeters를 m_pMadnessGaugeView->Get_Position에 전달한다.
bool_t CLevel_KoukuSaydonArena::Get_MadnessGaugePosition(float2_t& screenOffset, f32_t& feetOffsetMeters) const
{
	// 판단 1. m_pMadnessGaugeView의 멤버 Get_Position에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pMadnessGaugeView)
	{
		return false;
	}

	m_pMadnessGaugeView->Get_Position(screenOffset, feetOffsetMeters);

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Save_MadnessGaugePosition
bool_t CLevel_KoukuSaydonArena::Set_MadnessGaugePosition(const float2_t& screenOffset, const f32_t feetOffsetMeters)
{
	// 판단 1. 화면 오프셋과 발밑 높이를 로컬 광기 게이지에 적용하고 다른 플레이어의 게이지에도 전달한다. 로컬 게이지가
	// 없거나 좌표 적용이 실패하면 false다.
	if (!m_pMadnessGaugeView || !m_pMadnessGaugeView->Set_Position(screenOffset, feetOffsetMeters))
	{
		return false;
	}

	for (auto& view : m_OtherMadnessGaugeViews)
	{
		if (view)
		{
			view->Set_Position(screenOffset, feetOffsetMeters);
		}
	}

	return true;
}

// offset, head를 Set_MadnessGaugePosition에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CLevel_KoukuSaydonArena::Save_MadnessGaugePosition(string& status)
{
	// 판단 1. m_pMadnessGaugeView의 멤버 Save_Position에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pMadnessGaugeView)
	{
		status = "Madness view is unavailable.";
		return false;
	}

	if (!m_pMadnessGaugeView->Save_Position(status))
	{
		return false;
	}

	float2_t offset;
	f32_t head;

	m_pMadnessGaugeView->Get_Position(offset, head);

	return Set_MadnessGaugePosition(offset, head);
}

// offset, head를 Set_MadnessGaugePosition에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CLevel_KoukuSaydonArena::Reload_MadnessGaugePosition(string& status)
{
	// 판단 1. m_pMadnessGaugeView의 멤버 Reload_Position에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pMadnessGaugeView)
	{
		status = "Madness view is unavailable.";
		return false;
	}

	if (!m_pMadnessGaugeView->Reload_Position(status))
	{
		return false;
	}

	float2_t offset;
	f32_t head;

	m_pMadnessGaugeView->Get_Position(offset, head);

	return Set_MadnessGaugePosition(offset, head);
}

void CLevel_KoukuSaydonArena::Notify_SequencePlaybackStarted()
{
	m_bLocalSequencePlaybackActive = true;
	Update_RaidBgm();
}

// false 값을 m_bLocalSequencePlaybackActive에 기록한다.
void CLevel_KoukuSaydonArena::Notify_SequencePlaybackEnded()
{
	m_bLocalSequencePlaybackActive = false;
	Update_RaidBgm();
}

// Try_GetReplicatedLocalPlayerPosition(position) 검사를 통과한 경우 그리고 LostArk::Shared::Is_KoukuGate3EntryTerrace(position.x, position.y, position.z) 검사를 통과한 경우 true를 반환한다.
bool_t CLevel_KoukuSaydonArena::Is_AtGate3EntryTerrace() const
{
	float3_t position{};

	return Try_GetReplicatedLocalPlayerPosition(position) &&
		   LostArk::Shared::Is_KoukuGate3EntryTerrace(position.x, position.y, position.z);
}

// MainApp의 명시적 Preview가 빌드 구성과 관계없이 같은 staging/rollback 경계를 사용한다.
bool_t CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview(
	const string& patternId,
	vector<COMPOSITION_WORLD_PREVIEW_CUE> cues,
	string& status,
	const CWorldSequenceDocument* sourceDocument)
{
	// 판단 1. cues에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (cues.empty())
	{
		Debug_StopCompositionWorldPreview();

		if (!m_CompositionWorldPreviewDeployStates.empty() || !m_CompositionWorldPreviewArenaVisibility.empty())
		{
			status = "Previous WORLD preview state could not be restored.";
			return false;
		}

		return true;
	}

	auto targets = Make_WorldSequenceTargets();
	const auto& document = sourceDocument ? *sourceDocument : m_SequencePlayer.Get_Document();
	map<string, COMPOSITION_WORLD_PREVIEW_PLAYBACK> staged;
	set<pair<WORLD_SEQUENCE_TARGET_KIND, string>> placementBindings;
	bool previewsResourceBook = false;
	bool previewsPopupBook = false;

	for (const auto& cue : cues)
	{
		const auto members = CompositionWorldMotions(document, cue.instanceId);
		const char* rejection = nullptr;

		if (members.empty())
		{
			rejection = "group has no enabled motions";
		}
		else if (
			std::any_of(
				members.begin(),
				members.end(),
				[&](const auto& id)
				{
					const auto* motion = document.Find_Instance(id);

					return !motion || !motion->enabled;
				}))
		{
			rejection = "instance is missing or disabled";
		}
		else if (0u == cue.durationMs)
		{
			rejection = "duration is zero";
		}
		else if (!std::isfinite(cue.playbackSpeed) || cue.playbackSpeed <= 0.f)
		{
			rejection = "playback speed must be finite and positive";
		}
		else if (!Is_StableId(cue.occurrenceId))
		{
			rejection = "occurrence ID is invalid";
		}
		else if (staged.contains(cue.occurrenceId))
		{
			rejection = "occurrence ID is duplicated";
		}

		if (rejection)
		{
			status = "WORLD preview " + cue.occurrenceId + ": " + rejection + " [instance=" + cue.instanceId +
					 ", revision=" + std::to_string(document.Get_Revision()) +
					 ", document=" + (sourceDocument ? "supplied snapshot" : "runtime") + "]";
			return false;
		}

		if (!Can_StartCompositionWorld(cue.instanceId, status, &document))
		{
			return false;
		}

		for (const auto& member : members)
		{
			const auto* instance = document.Find_Instance(member);
			previewsPopupBook |= Is_PopupBookHoldInstance(*instance);

			for (const auto& binding : instance->bindings)
			{
				if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE &&
					binding.targetId == "world.object.kouku.popup.book")
				{
					previewsResourceBook = true;
				}

				// 판단 2. placementBindings의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE &&
					!placementBindings.emplace(binding.targetKind, binding.targetId).second)
				{
					status = "WORLD preview occurrences share a mutable map/deploy target: " + cue.occurrenceId;
					return false;
				}
			}
		}

		auto player = make_unique<CWorldSequencePlayer>();
		auto stagedCue = cue;
		auto groupTargets = targets;
		groupTargets.objectEmissionAnchor = cue.emissionAnchor;
		BindCompositionGroupOrigin(document, cue.instanceId, groupTargets);
		stagedCue.emissionAnchor = std::move(groupTargets.objectEmissionAnchor);
		staged.emplace(cue.occurrenceId, COMPOSITION_WORLD_PREVIEW_PLAYBACK{std::move(stagedCue), std::move(player)});
	}

	for (auto& [id, playback] : staged)
	{
		auto& player = *playback.player;
		const auto& cue = playback.cue;
		CWorldSequenceDocument selected;

		// 판단 3. 큐가 실제 참조하는 항목과 그 의존성만 보관한다. 시네마틱이 끝나면 WORLD
		// 레인마다 Area 전체를 유지하지 않고 작은 부분 문서를 해제한다.
		if (!document.Build_PlaybackSubset({cue.instanceId}, selected, status) ||
			!player.Set_Document(selected, targets, status))
		{
			return false;
		}

		if (!PrepareCompositionWorld(player, cue.instanceId, targets, cue.placement, status))
		{
			status = "WORLD preview " + cue.occurrenceId + ": " + player.Get_Status();
			return false;
		}
	}

	shared_ptr<CMapLightPresentationRuntime> stagedMapLights;
	optional<CMapLightDocument> stagedLightSource;

	if (previewsPopupBook)
	{
		const auto& source = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;

		// 판단 4. source의 멤버 Get_Document에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!source)
		{
			status = "Popup lighting has no active Area source.";
			return false;
		}

		stagedLightSource = source->Get_Document();

		if (!Prepare_PopupMapLights(*stagedLightSource, stagedMapLights, status))
		{
			return false;
		}
	}

	Debug_StopCompositionWorldPreview();

	if (!m_CompositionWorldPreviewDeployStates.empty() || !m_CompositionWorldPreviewArenaVisibility.empty())
	{
		status = "Previous WORLD preview state could not be restored.";
		return false;
	}

	vector<COMPOSITION_WORLD_PREVIEW_DEPLOY_STATE> previousDeployStates;
	vector<pair<uint64_t, DEPLOY_PROP_STATE>> visibleDeployStates;
	bool_t previewsCutsceneSet = false;

	for (const auto& [kind, target] : placementBindings)
	{
		WORLD_SEQUENCE_BINDING binding;
		binding.targetKind = kind;
		binding.targetId = target;
		uint64_t targetId = 0u;

		// 판단 5. m_DeployRuntime.Find도 targetId를 사용하므로 먼저 Try_ParseTargetId의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CWorldSequencePlayer::Try_ParseTargetId(binding, targetId))
		{
			status = "WORLD preview target identity is invalid.";
			return false;
		}

		if (kind == WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT)
		{
			const auto object = m_DeployRuntime.Find(targetId);

			// 판단 6. object의 멤버 Get_State에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!object || object->Is_AnimationAuthoringPreviewActive())
			{
				status = "WORLD preview Deploy target is missing or already owned.";
				return false;
			}

			previousDeployStates.push_back({targetId, object->Get_State(), DEPLOY_PROP_STATE::INTACT});
			visibleDeployStates.emplace_back(targetId, DEPLOY_PROP_STATE::INTACT);
		}
		else if (
			kind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT && KOUKUSAYDON_CUTSCENE_SET_FIRST_ID <= targetId &&
			targetId < KOUKUSAYDON_CUTSCENE_SET_END_ID)
		{
			previewsCutsceneSet = true;
		}
	}

	if (previewsResourceBook)
	{
		if (placementBindings.contains(
				{WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT, std::to_string(KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID)}))
		{
			status = "WORLD preview cannot own both the restored and legacy popup book.";
			return false;
		}

		const auto book = m_DeployRuntime.Find(KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID);

		if (book)
		{
			if (book->Is_AnimationAuthoringPreviewActive())
			{
				status = "WORLD preview legacy popup book is already owned.";
				return false;
			}

			previousDeployStates.push_back(
				{KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID, book->Get_State(), DEPLOY_PROP_STATE::DESPAWNED});
			visibleDeployStates.emplace_back(KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID, DEPLOY_PROP_STATE::DESPAWNED);
		}
	}

	vector<pair<uint64_t, bool_t>> previousArenaVisibility;

	if (previewsCutsceneSet)
	{
		// 판단 7. 레벨이 관리하는 펼쳐지는 아레나와 완성 아레나의 상호 배타적 표시를 재사용한다.
		// 월드 플레이어가 자신과 연결된 복제본을 표시하므로 완성된 쪽만 잠시 빌린다.
		for (auto& entry : m_MapAssetManager.Get_MutablePlacements())
		{
			if (placementBindings.contains(
					{WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT, std::to_string(entry.record.placementId)}) ||
				std::find(
					KOUKU_ARENA_HIDDEN_PLACEMENT_IDS.begin(),
					KOUKU_ARENA_HIDDEN_PLACEMENT_IDS.end(),
					entry.record.placementId) == KOUKU_ARENA_HIDDEN_PLACEMENT_IDS.end())
			{
				continue;
			}

			bool_t visible = false;

			// 판단 7-1. previousArenaVisibility.emplace_back도 visible를 사용하므로 먼저 Try_GetRuntimeVisible의 결과를 확인한다.
			// 이 경우에는 false를 반환한다.
			if (!CMapAssetManager::Try_GetRuntimeVisible(entry, visible))
			{
				status = "WORLD preview could not capture standing arena visibility.";
				return false;
			}

			previousArenaVisibility.emplace_back(entry.record.placementId, visible);
		}
	}

	m_CompositionWorldPreviewDeployStates = std::move(previousDeployStates);
	m_CompositionWorldPreviewArenaVisibility = std::move(previousArenaVisibility);
	m_bCompositionWorldPreviewStandingArenaVisible = false;
	m_bCompositionWorldPreviewBorrowsGateObjects =
		previewsResourceBook || previewsCutsceneSet ||
		placementBindings.contains(
			{WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT, std::to_string(KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID)});

	if (m_bCompositionWorldPreviewBorrowsGateObjects && !Debug_SetGateObjectsSuspended(true, status))
	{
		Debug_StopCompositionWorldPreview();
		return false;
	}

	if (!visibleDeployStates.empty() && !m_DeployRuntime.Set_States(visibleDeployStates))
	{
		status = "WORLD preview could not apply its Deploy states: " + m_DeployRuntime.Get_Status();
		Debug_StopCompositionWorldPreview();
		return false;
	}

	for (const auto& previous : m_CompositionWorldPreviewArenaVisibility)
	{
		auto* entry = CWorldSequencePlayer::Find_Placement(m_MapAssetManager.Get_MutablePlacements(), previous.first);

		if (!entry || !CMapAssetManager::Set_RuntimeVisible(*entry, false))
		{
			status = "WORLD preview could not hide the standing arena.";
			Debug_StopCompositionWorldPreview();
			return false;
		}
	}

	m_pCompositionMapLightPreview = std::move(stagedMapLights);
	m_CompositionMapLightSource = std::move(stagedLightSource);
	m_bCompositionMapLightPreviewActive = false;
	m_CompositionWorldPreviewCues = std::move(staged);
	m_strCompositionWorldPreviewPattern = patternId;
	m_bCompositionWorldPreviewClockBound = false;

	return true;
}

// 지정한 합성 월드 미리보기 큐에서 현재 표시 가능한 박스와 기준 피벗이 있는지 확인한다.
bool_t CLevel_KoukuSaydonArena::Debug_HasVisibleCompositionWorldBox(const string_view occurrenceId) const
{
	const auto found = m_CompositionWorldPreviewCues.find(string(occurrenceId));
	float4x4_t pivot;

	// 판단 1. m_CompositionWorldPreviewCues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_CompositionWorldPreviewCues.end())
	{
		return false;
	}

	for (const auto& member :
		 CompositionWorldMotions(found->second.player->Get_Document(), found->second.cue.instanceId))
	{
		if (found->second.player->Try_GetObjectPivot(member, pivot))
		{
			return true;
		}
	}

	return false;
}

// found 값이 m_CompositionWorldPreviewCues.end()와 같은 경우 false를 반환한다. 입력 placement와 member, targets를 playback.player->Set_ObjectPlacement에 전달한다.
bool_t CLevel_KoukuSaydonArena::Debug_SetCompositionWorldPlacement(
	const string& occurrenceId, const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement, string& status)
{
	const auto found = m_CompositionWorldPreviewCues.find(occurrenceId);

	// 판단 1. m_CompositionWorldPreviewCues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_CompositionWorldPreviewCues.end())
	{
		status = "WORLD preview occurrence is unavailable: " + occurrenceId;
		return false;
	}

	auto& playback = found->second;
	const auto members = CompositionWorldMotions(playback.player->Get_Document(), playback.cue.instanceId);

	for (const auto& member : members)
	{
		// 판단 2. playback.player->Set_ObjectPlacement도 placement를 사용하므로 먼저 Validate_ObjectPlacement의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!playback.player->Validate_ObjectPlacement(member, placement, status))
		{
			return false;
		}
	}

	const auto targets = Make_WorldSequenceTargets();
	vector<string> applied;

	// 판단 3. applied에 넣을 값은 members의 각 항목에서 가져온다.
	for (const auto& member : members)
	{
		if (playback.player->Is_Playing(member))
		{
			if (!playback.player->Set_ObjectPlacement(member, placement, targets))
			{
				status = playback.player->Get_Status();

				for (const auto& prior : applied)
				{
					(void)playback.player->Set_ObjectPlacement(prior, playback.cue.placement, targets);
				}

				return false;
			}

			applied.push_back(member);
		}
	}

	playback.cue.placement = placement;

	return true;
}

// 직접 호출 · CDevTool_Manager::Sample_SequencerPreview(SequencerPreviewSampling.cpp)
bool_t CLevel_KoukuSaydonArena::Debug_SampleCompositionWorldPreview(
	const string& patternId,
	const bool_t playing,
	const uint32_t clockMs,
	string& status,
	const decltype(CWorldSequencePlayer::TARGET_SET::bossAnchor)& bossAnchorOverride)
{
	status.clear();

	if (!m_strCompositionWorldPreviewFailure.empty())
	{
		const bool failedOwner = patternId == m_strCompositionWorldPreviewFailurePattern;

		if (failedOwner)
		{
			status = std::move(m_strCompositionWorldPreviewFailure);
		}

		m_strCompositionWorldPreviewFailure.clear();
		m_strCompositionWorldPreviewFailurePattern.clear();

		if (failedOwner)
		{
			return false;
		}
	}

	// 판단 1. m_CompositionWorldPreviewCues에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_CompositionWorldPreviewCues.empty())
	{
		return true;
	}

	if (!playing || patternId != m_strCompositionWorldPreviewPattern)
	{
		// 판단 2. Animation 대상 승인에는 한 프레임이 걸린다. 처음으로 일치한
		// 시각까지 기다리고, 바인딩 이후 소유자가 바뀌면 WORLD 제어를 반환한다.
		if (m_bCompositionWorldPreviewClockBound)
		{
			Debug_StopCompositionWorldPreview();
		}

		return true;
	}

	m_bCompositionWorldPreviewClockBound = true;

	auto targets = Make_WorldSequenceTargets();
	const auto replicatedBossAnchor = targets.bossAnchor;
	string pendingAnchorStatus;
	bool_t cutsceneMapPending = false;
	bool_t popupBookActive = false;
	bool_t gateBorrowPending = false;

	if (m_bCompositionWorldPreviewBorrowsGateObjects)
	{
		for (const auto& [id, playback] : m_CompositionWorldPreviewCues)
		{
			const auto& cue = playback.cue;
			const auto* instance = playback.player->Get_Document().Find_Instance(cue.instanceId);
			const auto span = CompositionWorldSpan(*playback.player, cue.instanceId, cue.playbackSpeed, cue.durationMs);

			// 판단 3. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!instance || (clockMs >= cue.startMs && clockMs - cue.startMs >= span))
			{
				continue;
			}

			for (const auto& binding : instance->bindings)
			{
				uint64_t targetId = 0u;
				gateBorrowPending |=
					(binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE &&
					 binding.targetId == "world.object.kouku.popup.book") ||
					(CWorldSequencePlayer::Try_ParseTargetId(binding, targetId) &&
					 ((binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT &&
					   KOUKUSAYDON_CUTSCENE_SET_FIRST_ID <= targetId && targetId < KOUKUSAYDON_CUTSCENE_SET_END_ID) ||
					  (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT &&
					   targetId == KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID)));
			}
		}

		if (gateBorrowPending && !Debug_SetGateObjectsSuspended(true, status))
		{
			Debug_StopCompositionWorldPreview();
			return false;
		}
	}

	for (auto& [id, playback] : m_CompositionWorldPreviewCues)
	{
		const auto& cue = playback.cue;
		auto& player = *playback.player;
		targets.objectEmissionAnchor = cue.emissionAnchor;
		// 큐마다 자신의 배우를 다시 고른다. 이전 Model View가 사용한 배우 탐색기를 다음 큐에 넘기지 않는다.
		targets.bossAnchor = bossAnchorOverride ? bossAnchorOverride : replicatedBossAnchor;

		if (!bossAnchorOverride && !cue.actorProfileId.empty())
		{
			targets.bossAnchor = [&cue](
									 const string& archetype,
									 const string& bone,
									 CWorldSequencePlayer::PLAYER_ANCHOR& out,
									 string& status)
			{
				ANIMATION_MODEL_TARGET_VIEW view;

				if (archetype != cue.bossArchetypeId ||
					CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(
						CAnimationTargetService::Resolve_AssetName()) != cue.actorProfileId ||
					!CAnimationTargetService::Resolve_ModelTarget(ANIMATION_BONE_TARGET::BODY, view))
				{
					status = "World Object Boss anchor is waiting for its matching Model View actor: " + archetype;
					return false;
				}

				return CWorldSequencePlayer::Resolve_BossBoneAnchor(view.Model, view.BoneRoot, bone, out, status);
			};
		}

		// 컷신 BODY는 월드 배우다. 현재 선택한 보스나 서버가 복제한 보스와 구분한다.
		const auto actorFallback = targets.bossAnchor;
		targets.bossAnchor = [this, actorFallback](
								 const string& archetype,
								 const string& bone,
								 CWorldSequencePlayer::PLAYER_ANCHOR& out,
								 string& status)
		{
			if (Try_GetCinematicWorldBossAnchor(archetype, bone, out, status))
			{
				return true;
			}

			if (!status.empty())
			{
				return false;
			}

			return actorFallback && actorFallback(archetype, bone, out, status);
		};
		bool_t bossAnchorPending = false;
		const auto resolveBossAnchor = targets.bossAnchor;
		targets.bossAnchor = [resolveBossAnchor, &bossAnchorPending](
								 const string& archetype,
								 const string& bone,
								 CWorldSequencePlayer::PLAYER_ANCHOR& out,
								 string& reason)
		{
			const bool_t resolved = resolveBossAnchor && resolveBossAnchor(archetype, bone, out, reason);
			bossAnchorPending |= !resolved;
			return resolved;
		};

		const auto span = CompositionWorldSpan(player, cue.instanceId, cue.playbackSpeed, cue.durationMs);
		const auto* instance = player.Get_Document().Find_Instance(cue.instanceId);

		if (instance && Is_PopupBookHoldInstance(*instance) && clockMs >= cue.startMs && clockMs - cue.startMs < span)
		{
			popupBookActive = true;
		}

		if (instance && (clockMs < cue.startMs || clockMs - cue.startMs < span))
		{
			for (const auto& binding : instance->bindings)
			{
				uint64_t targetId = 0u;

				if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT &&
					CWorldSequencePlayer::Try_ParseTargetId(binding, targetId) &&
					KOUKUSAYDON_CUTSCENE_SET_FIRST_ID <= targetId && targetId < KOUKUSAYDON_CUTSCENE_SET_END_ID)
				{
					cutsceneMapPending = true;
				}
			}
		}

		if (clockMs < cue.startMs || clockMs - cue.startMs >= span)
		{
			player.Stop_All(targets, true);
			continue;
		}

		if (!PlayCompositionWorld(
				player,
				cue.instanceId,
				targets,
				cue.playbackSpeed,
				cue.positionOffset,
				cue.durationMs,
				cue.placement))
		{
			status = "WORLD preview failed: " + cue.occurrenceId + ": " + player.Get_Status();
			OutputDebugStringA(("[KoukuWorldPreview] " + status + "\n").c_str());
			Debug_StopCompositionWorldPreview();
			return false;
		}

		if (!player.Seek_AllToMs(static_cast<f32_t>(clockMs - cue.startMs), targets))
		{
			status = "WORLD preview failed: " + cue.occurrenceId + ": " + player.Get_Status();
			OutputDebugStringA(("[KoukuWorldPreview] " + status + "\n").c_str());
			Debug_StopCompositionWorldPreview();
			return false;
		}

		if (bossAnchorPending)
		{
			if (!pendingAnchorStatus.empty())
			{
				pendingAnchorStatus += " | ";
			}

			pendingAnchorStatus +=
				"WORLD preview " + cue.occurrenceId + ": " + player.Get_ObjectSampleStatus(cue.instanceId);
		}
	}

	// 펼치기 구간이 끝나면 애니메이션 복제본을 먼저 반환하고, 배치 조명을 포함한
	// 실제 아레나를 표시한다. 타임라인을 뒤로 탐색하면 이 교체도 거꾸로 적용한다.
	const bool_t showStandingArena = !cutsceneMapPending;

	if (!m_CompositionWorldPreviewArenaVisibility.empty() &&
		showStandingArena != m_bCompositionWorldPreviewStandingArenaVisible)
	{
		vector<MAP_RUNTIME_PLACED_ENTRY*> changed;

		// 판단 4. changed에 넣을 값은 m_CompositionWorldPreviewArenaVisibility의 각 항목에서 가져온다.
		for (const auto& previous : m_CompositionWorldPreviewArenaVisibility)
		{
			auto* entry =
				CWorldSequencePlayer::Find_Placement(m_MapAssetManager.Get_MutablePlacements(), previous.first);

			if (!entry || !CMapAssetManager::Set_RuntimeVisible(*entry, showStandingArena))
			{
				for (auto* applied : changed)
				{
					(void)CMapAssetManager::Set_RuntimeVisible(
						*applied,
						m_bCompositionWorldPreviewStandingArenaVisible);
				}

				status = "WORLD preview could not switch the unfolded and standing arena.";
				Debug_StopCompositionWorldPreview();
				return false;
			}

			changed.push_back(entry);
		}

		m_bCompositionWorldPreviewStandingArenaVisible = showStandingArena;
	}

	m_bCompositionMapLightPreviewActive = popupBookActive && m_pCompositionMapLightPreview != nullptr;

	if (m_bCompositionWorldPreviewBorrowsGateObjects && !gateBorrowPending &&
		!Debug_SetGateObjectsSuspended(false, status))
	{
		Debug_StopCompositionWorldPreview();
		return false;
	}

	if (!pendingAnchorStatus.empty())
	{
		status = std::move(pendingAnchorStatus);
	}

	return true;
}

void CLevel_KoukuSaydonArena::Debug_StopCompositionWorldPreview()
{
	// 프레임 데이터를 제공하는 객체는 제출 측이 마지막 참조를 놓을 때까지 문서를 보관한다.
	m_pCompositionMapLightPreview.reset();
	m_CompositionMapLightSource.reset();
	m_bCompositionMapLightPreviewActive = false;
	m_strCompositionWorldPreviewFailurePattern.clear();
	m_strCompositionWorldPreviewFailure.clear();

	auto targets = Make_WorldSequenceTargets();

	for (auto& [id, playback] : m_CompositionWorldPreviewCues)
	{
		playback.player->Stop_All(targets, true);
	}

	m_CompositionWorldPreviewCues.clear();

	// 판단 1. 애니메이션 미리보기가 모델을 점유하면 Set_State가 변경을 거절하므로
	// 먼저 점유를 반환한다. 그 뒤 다른 소유자가 갱신한 상태를 확인해 복원한다.
	for (auto row = m_CompositionWorldPreviewDeployStates.begin(); row != m_CompositionWorldPreviewDeployStates.end();)
	{
		const auto object = m_DeployRuntime.Find(row->placementId);

		if (object && object->Get_State() == row->appliedState && object->Get_State() != row->previousState &&
			!m_DeployRuntime.Set_State(row->placementId, row->previousState))
		{
			OutputDebugStringA(
				("[KoukuWorldPreview] Deploy restore pending: " + m_DeployRuntime.Get_Status() + "\n").c_str());
			++row;
		}
		else
		{
			row = m_CompositionWorldPreviewDeployStates.erase(row);
		}
	}

	// 판단 2. m_CompositionWorldPreviewArenaVisibility에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 row에
	// 이어 받는다.
	for (auto row = m_CompositionWorldPreviewArenaVisibility.begin();
		 row != m_CompositionWorldPreviewArenaVisibility.end();)
	{
		auto* entry = CWorldSequencePlayer::Find_Placement(m_MapAssetManager.Get_MutablePlacements(), row->first);
		bool_t visible = false;

		if (entry && (!CMapAssetManager::Try_GetRuntimeVisible(*entry, visible) ||
					  (visible == m_bCompositionWorldPreviewStandingArenaVisible && visible != row->second &&
					   !CMapAssetManager::Set_RuntimeVisible(*entry, row->second))))
		{
			OutputDebugStringA("[KoukuWorldPreview] Standing arena visibility restore pending.\n");
			++row;
		}
		else
		{
			row = m_CompositionWorldPreviewArenaVisibility.erase(row);
		}
	}

	m_strCompositionWorldPreviewPattern.clear();
	m_bCompositionWorldPreviewClockBound = false;

	if (std::exchange(m_bCompositionWorldPreviewBorrowsGateObjects, false))
	{
		string restore;

		if (!Debug_SetGateObjectsSuspended(false, restore))
		{
			OutputDebugStringA(("[KoukuWorldPreview] Gate baseline restore failed: " + restore + "\n").c_str());
		}
	}
}

bool_t CLevel_KoukuSaydonArena::Create_CompositionPreviewActor(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, shared_ptr<CKoukuSaydon>& outActor, string& status)
{
	CWorldGameplayDocument world;

	if (!world.Load(
			CProjectDataRoot::Resolve(
				std::filesystem::path("Worlds") / string(KOUKUSAYDON_AREA_ID) / "Gameplay.world.json"),
			string(KOUKUSAYDON_AREA_ID),
			status))
	{
		return false;
	}

	const auto* placement = world.Find(pattern.strTargetBossPlacementId);

	// 판단 1. placement의 멤버 archetypeId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!placement || placement->eKind != WORLD_PLACEMENT_KIND::BOSS ||
		CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(placement->placementId) !=
			pattern.strActorProfileId)
	{
		status = "Bundle preview target/model is unavailable: " + pattern.strTargetBossPlacementId;
		return false;
	}

	const auto* actor = CActorCatalog::Find_Boss(placement->archetypeId);
	const auto level = ETOUI(LEVEL::KOUKUSAYDON_ARENA);

	if (!actor ||
		FAILED(CLoading_BossKoukuSaydon::Ensure_Prototypes(m_pDevice, m_pContext, level, placement->archetypeId)))
	{
		status = "Bundle preview boss model admission failed: " + placement->archetypeId;
		return false;
	}

	CActorObject::ACTOR_DESC desc{};
	desc.iPrototypeLevelIndex = level;
	desc.strModelTag = CLoading_BossKoukuSaydon::Get_ModelPrototypeTag(placement->archetypeId);
	desc.strShaderTag = L"Prototype_Component_Shader_VtxAnimMeshBinary";
	desc.pIdleClip = actor->presentationClips.idle.c_str();
	desc.vPosition = placement->position;
	desc.fYawDegree = placement->yawDegrees;

	// 서버는 위치만 초기화할 때 현재 방향을 보존한다.
	// 미리보기도 별도 스폰 yaw 대신 서버가 확정한 자세에서 시작한다.
	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	m_Replication.Collect_KoukuPresentationViews(bosses, players);

	for (const auto& live : bosses)
	{
		// 판단 2. 이번 순회의 ID 기준은 placement이다. live.strArchetypeId 값이 다르면 이 항목을 건너뛴다.
		if (live.strArchetypeId != placement->archetypeId || live.iOwnerBossNetEntityId || !live.Snapshot.iCurrentHp)
		{
			continue;
		}

		desc.fYawDegree = live.Snapshot.fYawDegrees;

		if (!pattern.bResetBossToSpawn)
		{
			desc.vPosition = {live.Snapshot.fPositionX, live.Snapshot.fPositionY, live.Snapshot.fPositionZ};
		}

		break;
	}

	if (pattern.ResetBossYawDegrees)
	{
		desc.fYawDegree = float(*pattern.ResetBossYawDegrees);
	}

	if (pattern.BossMotion)
	{
		const auto& motion = *pattern.BossMotion;
		desc.vPosition = {
			float(motion.StartPosition[0]),
			float(motion.StartPosition[1]),
			float(motion.StartPosition[2])};
		desc.fYawDegree = float(motion.fYawDegrees);
	}

	desc.bSuppressRootMotion = true;
	desc.strWeaponModelTag = CLoading_BossKoukuSaydon::Get_WeaponModelPrototypeTag(placement->archetypeId);

	if (!desc.strWeaponModelTag.empty())
	{
		desc.pWeaponSocketBone = CLoading_BossKoukuSaydon::Get_WeaponSocketBone();
	}

	shared_ptr<CGameObject> object;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				level,
				CLoading_BossKoukuSaydon::Get_GameObjectPrototypeTag(),
				level,
				L"Layer_KoukuCompositionPreview",
				&desc,
				&object)))
	{
		status = "Bundle preview actor clone failed: " + placement->placementId;
		return false;
	}

	const auto npc = std::dynamic_pointer_cast<CKoukuSaydon>(object);

	if (!npc || !npc->Get_Model() || !npc->Get_Transform())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(level, L"Layer_KoukuCompositionPreview", object);
		status = "Bundle preview actor has no model/transform: " + placement->placementId;
		return false;
	}

	npc->Get_Model()->Set_AnimPaused(true);
	outActor = npc;

	return true;
}

// 합성 미리보기 배우가 있으면 쿠크 아레나의 전용 미리보기 레이어에서 제거한다.
void CLevel_KoukuSaydonArena::Release_CompositionPreviewActor(const shared_ptr<CKoukuSaydon>& actor)
{
	if (actor)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			ETOUI(LEVEL::KOUKUSAYDON_ARENA),
			L"Layer_KoukuCompositionPreview",
			actor);
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Start_ServerRequestedSequence
bool_t CLevel_KoukuSaydonArena::Request_PaperBridgeUnfold(const uint64_t leverPlacementId, string& outStatus)
{
	const auto link = std::find_if(
		KOUKUSAYDON_PAPER_BRIDGE_LINKS.begin(),
		KOUKUSAYDON_PAPER_BRIDGE_LINKS.end(),
		[leverPlacementId](const PAPER_BRIDGE_LINK& value)
		{
			return value.leverPlacementId == leverPlacementId;
		});

	if (KOUKUSAYDON_PAPER_BRIDGE_LINKS.end() == link)
	{
		outStatus = "Unknown paper lever placement";
		return false;
	}

	// 판단 1. m_RaisedPaperBridges의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 true를 반환한다.
	if (!m_RaisedPaperBridges.insert(link->bridgePlacementId).second)
	{
		outStatus = "Paper bridge is already raised";
		return true;
	}

	auto targets = Make_WorldSequenceTargets();

	/* 첫 샘플 전에 다리를 드러내 펼치기 클립의 시작 프레임부터 표시한다.
	   드러내기 실패 시 계속 숨겨 두고 다시 시도할 수 있다. */
	if (!m_DeployRuntime.Set_State(link->bridgePlacementId, DEPLOY_PROP_STATE::INTACT))
	{
		m_RaisedPaperBridges.erase(link->bridgePlacementId);
		outStatus = m_DeployRuntime.Get_Status();
		return false;
	}

	if (!m_SequencePlayer.Play(string(link->bridgeSequenceInstanceId), targets))
	{
		m_DeployRuntime.Set_State(link->bridgePlacementId, DEPLOY_PROP_STATE::DESPAWNED);
		m_RaisedPaperBridges.erase(link->bridgePlacementId);
		outStatus = m_SequencePlayer.Get_Status();
		return false;
	}

	/* 레버 당기기 연출은 별도 장식이다. 연출이 실패해도
	   이미 시작된 다리 펼치기는 유지한다. */
	if (!m_SequencePlayer.Play(string(link->leverSequenceInstanceId), targets))
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena][PaperLever] " + m_SequencePlayer.Get_Status() + "\n").c_str());
	}

	outStatus = "Paper bridge unfold started";

	return true;
}

bool CLevel_KoukuSaydonArena::Update_Replication(f32_t fTimeDelta)
{
	if (!m_Replication.Update())
	{
		OutputDebugStringA("[Level_KoukuSaydonArena] Failed to apply replication event.\n");
	}

	CEstherActionSoundCueDocument::Update_SoundAudience();
	m_PartyTransferNotice.Update_TransferNotice(m_Replication);
	m_Replication.Collect_PlayerViews(m_NameplatePlayers);
	m_InteractKeyPrompt.Update(
		fTimeDelta,
		m_Replication.Get_LocalCharacter(),
		CCombatHUDViewModel::Get().Get_InteractPromptTriggerId(),
		nullptr == m_pMvpResultView || !m_pMvpResultView->Is_Visible());

	// 판단 1. 접속 끊김을 감지하면 로비 전환을 요청한다.
	// 전환까지 접수된 프레임에 false를 반환해 현재 아레나의 후속 처리를 멈춘다.
	if (m_Replication.Has_PendingConnectionLoss() &&
		CLevelTransitionService::Request_LobbyAfterConnectionLoss(
			m_Replication,
			"level-kouku-saydon.network-connection-lost",
			"KoukuSaydon replication observed a disconnected Server session."))
	{
		return false;
	}

	return true;
}

// 입력 fTimeDelta를 Update_SourceFollowCamera에 전달한다.
void CLevel_KoukuSaydonArena::Update_FollowCamera(f32_t fTimeDelta)
{
	if (!Bind_CameraToLocalCharacter())
	{
		OutputDebugStringA("[Level_KoukuSaydonArena] Failed to bind local character camera.\n");
	}

	Update_SourceFollowCamera(fTimeDelta);
}

void CLevel_KoukuSaydonArena::Update_LocalCharacter(const shared_ptr<CCharacter>& localCharacter)
{
	// 외형 교체 뒤에도 같은 서버 플레이어의 명령 순번을 이어간다.
	m_PlayerController.Rebind_LocalCharacter(localCharacter);
#ifdef _DEBUG
	// 판단 1. 시야 판정은 Server가 처리하며 여기의 부채꼴은 Debug 관측용 표시만 담당한다.
	if (m_bDebugGazeView && localCharacter && localCharacter->Get_Transform())
	{
		HIT_AREA_SHAPE cone{};
		cone.iAreaType = 3;
		// 저작 소수 각도와 m 거리를 정수로 자르지 않고 기존 실수 부채꼴 경로로 표시한다.
		cone.fSectorRadiusXM = cone.fSectorRadiusZM = m_fDebugGazeDistance;
		cone.fSectorAngleDegrees = m_fDebugGazeHalfAngle * 2.f;
		CHitAreaWire::Draw(
			*localCharacter->Get_Transform()->Get_WorldMatrixPtr(),
			cone,
			40u | (220u << 8u) | (255u << 16u) | (255u << 24u));
	}
#endif
}

void CLevel_KoukuSaydonArena::Update_RaidProgress(f32_t fTimeDelta)
{
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t isDead = player.isValid && player.eAction == LostArk::Shared::PLAYER_ACTION_STATE::DEAD;

	if (m_pDeadSceneView && (isDead || m_bDeadSceneWasActive))
	{
		Update_DeadScene(fTimeDelta, isDead);
	}

	m_bDeadSceneWasActive = isDead;

	if (m_pRaidClearView && m_fRaidClearElapsedSeconds >= 0.f)
	{
		Update_RaidClear(fTimeDelta);
	}

	if (m_pMvpResultView && m_pMvpResultView->Is_Visible())
	{
		// 판단 1. MVP 패널은 별도 배우를 생성하지 않고 수상자로 연결된 캐릭터를 자기 렌더 타깃에 그린다.
		for (size_t iStageSlot = 0; iStageSlot < 4u; ++iStageSlot)
		{
			m_pMvpResultView->Set_StageCharacter(iStageSlot, m_MvpStageCharacters[iStageSlot].lock());
		}

		m_pMvpResultView->Update(fTimeDelta);
	}

	Update_GateProgress(fTimeDelta);

	if (m_bCardMazeGatePreparationPending)
	{
		Update_CardMazeGatePreparation();
	}
}

void CLevel_KoukuSaydonArena::Update_GateCommandResults(f32_t fTimeDelta)
{
	// 배치별 스폰 회신은 도구에 처리 결과를 표시한다. 실제 보스 표시는 서버의 reliable 스폰 이벤트에서 시작한다.
	LostArk::Shared::S2C_WORLD_ENTITY_SPAWN_RESULT spawnResult{};
	uint64_t spawnRequestToken = 0u;

	// 판단 1. 생성 결과는 자신이 대기 중인 배치 요청과 대조한다. 요청과 맞지 않는 이전 결과로 현재 관문의 준비 상태를
	// 정리하지 않는다.
	while (CNetworkManager::Get().Try_Consume_WorldEntitySpawnResult(spawnResult, &spawnRequestToken))
	{
		const auto pending = m_DebugGatePendingPlacements.find(spawnResult.strPlacementId);

		if (pending == m_DebugGatePendingPlacements.end() || spawnRequestToken == 0u ||
			pending->second != spawnRequestToken)
		{
			continue;
		}

		m_DebugGatePendingPlacements.erase(pending);

		const char_t* pResult = "unsupported result";

		switch (spawnResult.eResult)
		{
		case LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::SPAWNED:
			pResult = "spawned";
			break;
		case LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::ALREADY_EXISTS:
			pResult = "already exists";
			break;
		case LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::ACTIVATED:
			pResult = "activated";
			break;
		case LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::REJECTED:
			pResult = "rejected by Server";
			break;
		default:
			break;
		}

		if (LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::SPAWNED != spawnResult.eResult &&
			LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::ALREADY_EXISTS != spawnResult.eResult &&
			LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::ACTIVATED != spawnResult.eResult)
		{
			m_bDebugGateFailed = true;
		}

		m_strDebugGateStatus += "\n" + spawnResult.strPlacementId + ": " + pResult;
	}

	if (m_iPendingDebugGate != NO_ACTIVE_DEBUG_GATE)
	{
		m_fDebugGatePendingSeconds += fTimeDelta;

		if (m_fDebugGatePendingSeconds >= 15.f)
		{
			Debug_RetireGateActivation(
				"Server Gate activation timed out before all spawn and movement approvals arrived.");
		}
	}

	if (m_iPendingDebugGate != NO_ACTIVE_DEBUG_GATE && m_DebugGatePendingPlacements.empty() &&
		!m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		if (!m_bDebugGateFailed &&
			(m_bDebugGatePreservesPlayerPosition || m_PlayerController.Did_DebugPlayerPlacementSucceed()) &&
			m_PendingDebugGateApproval.iWorldGeneration == CNetworkManager::Get().Get_WorldInboundGeneration() &&
			m_PendingDebugGateApproval.iRaidEpoch == Get_KoukuRaidState().iRunEpoch)
		{
			const KOUKU_DEBUG_GATE& gate = Get_DebugGates()[m_iPendingDebugGate];
			CCombatHUDViewModel::Get().Set_BossFocusArchetype(
				nullptr != gate.pHudFocusArchetypeId ? gate.pHudFocusArchetypeId : "");
			/* Each gate is its own combat-analysis total (retail counts per 관문). */
			CCombatHUDViewModel::Get().Reset_CombatAnalysis();
			CCombatHUDViewModel::Get().Set_BossHidden(m_bSequenceCombatPending || nullptr == gate.pHudFocusArchetypeId);
			CKoukuSaydonPatternTestService::Get().Set_TargetBoss(
				nullptr != gate.pTestPlacementId ? gate.pTestPlacementId : "",
				nullptr != gate.pHudFocusArchetypeId ? gate.pHudFocusArchetypeId : "");
			m_iActiveDebugGate = m_iPendingDebugGate;
			m_DebugGateApproval = m_PendingDebugGateApproval;
			string gatePresentationStatus;

			if (Debug_CommitGateObjects(m_iActiveDebugGate, gatePresentationStatus))
			{
				m_iGateLightingIndex = m_iActiveDebugGate;
				m_pGateMapLightPresentation = std::move(m_pPendingGateMapLights);
				m_GateMapLightSource = std::move(m_PendingGateMapLightSource);
				m_strGatePresentationProfileId = m_iActiveDebugGate == 0u   ? "scene.koukusaydon.g1.book-open.v1"
												 : m_iActiveDebugGate == 2u ? "scene.koukusaydon.g3.dark.v1"
																			: "";
			}
			else
			{
				m_strDebugGateStatus +=
					"\nServer approved the gate, but its presentation failed: " + gatePresentationStatus;
			}

			// 서버가 관문 이동을 승인한 뒤 해당 기믹 HUD 모드를 요청한다.
			using LostArk::Shared::KOUKU_HUD_MODE;
			(void)m_PlayerController.Request_DebugKoukuHudMode(
				(m_iActiveDebugGate >= 3u && m_iActiveDebugGate <= 6u)
					? KOUKU_HUD_MODE::MARIO
					: (m_iActiveDebugGate == 7u ? KOUKU_HUD_MODE::MAZE : KOUKU_HUD_MODE::NONE));
			m_strDebugGateStatus += "\nGate activation confirmed by Server.";
		}
		else
		{
			m_iActiveDebugGate = NO_ACTIVE_DEBUG_GATE;
			Debug_CancelGateObjects();
			m_pPendingGateMapLights.reset();
			m_PendingGateMapLightSource.reset();
			m_strDebugGateStatus += "\nGate activation failed; correct the reported cause and retry.";
		}

		m_iPendingDebugGate = NO_ACTIVE_DEBUG_GATE;
		m_PendingDebugGateApproval = {};
		m_bDebugGatePreservesPlayerPosition = false;
		CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(false);
	}

	if (m_bDebugStartPending && !m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		m_bDebugStartPending = false;

		if (m_PlayerController.Did_DebugPlayerPlacementSucceed())
		{
			m_iActiveDebugGate = NO_ACTIVE_DEBUG_GATE;
			Debug_StopGateObjects();
			m_iGateLightingIndex = NO_ACTIVE_DEBUG_GATE;
			m_strGatePresentationProfileId.clear();
			m_pGateMapLightPresentation.reset();
			m_pPendingGateMapLights.reset();
			m_GateMapLightSource.reset();
			m_PendingGateMapLightSource.reset();

			m_bSequenceCombatPending = false;
			m_bSequenceCombatFadeHeld = false;
			CCombatHUDViewModel::Get().Clear_BossFocus();
			CCombatHUDViewModel::Get().Set_BossHidden(true);
			CKoukuSaydonPatternTestService::Get().Set_TargetBoss("", "");
			Debug_StopCompositionWorldPreview();

			auto startTargets = Make_WorldSequenceTargets();

			m_SequencePlayer.Stop_All(startTargets, true);
			Stop_OwnedWorldCues(startTargets);
			Debug_StopWorldObjectPreview();
			m_bCutsceneBossVisible = true;
			Update_CutsceneBossRetire(startTargets);
			(void)Load_EntranceTriggerMarkers();
			Stop_CompositionCamera(true);
			m_fTriggerMoveFadeAlpha = 0.f;
			m_bTriggerMoveFadeArmed = false;
			m_bTriggerMoveFadeHasLastPosition = false;
			m_bDebugStartSucceeded = true;
			m_strDebugGateStatus = "Server reset arena bosses and entry triggers; returned to the authored start.";
		}
		else
		{
			m_strDebugGateStatus =
				"Arena start rejected; previous scene retained. " + m_PlayerController.Get_DebugPlayerPlacementStatus();
		}

		CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(false);
	}
}

void CLevel_KoukuSaydonArena::Update_EncounterSequences(f32_t fTimeDelta)
{
	auto targets = Make_WorldSequenceTargets();
	const auto& pendingRun = m_Replication.Get_KoukuBundleState();
	// 먼저 도착한 새 실행을 반영한 뒤, 같은 실행에서 보류했던 표현만 다시 시도한다.
	(void)Try_AdmitWorldCueEpoch(pendingRun.iRunEpoch, targets);

	// 첫 아레나 Update 이후 MainApp이 게시 표현 리소스를 준비한다.
	// 뒤늦게 준비되면 같은 revision의 reliable 큐를 재시도하고 재생 기한을 지난 큐는 버린다.
	auto pendingWorldCues = std::move(m_PendingOwnedWorldCues);

	m_PendingOwnedWorldCues.clear();

	for (const auto& play : pendingWorldCues)
	{
		Consume_OwnedWorldCue(play, targets);
	}

	// 서버가 재생을 결정하면 레벨은 stable instance ID로 준비한 연출을 찾아 시작한다.
	for (const auto& play : m_Replication.Consume_WorldSequencePlays())
	{
		// 판단 1. 마리오 접촉 정지는 epoch 0의 일반 STOP보다 먼저 해당 폭탄의 생성 틱과 짝짓는다.
		if (Queue_MarioBombContactStop(play))
		{
			continue;
		}

		if (play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::STOP_OWNER ||
			play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::FINISH_OWNER || play.iRunEpoch != 0u)
		{
			Consume_OwnedWorldCue(play, targets);
			continue;
		}

		const string& instanceId = play.strSequenceInstanceId;

		// 판단 2. 폐기된 컷신 ID를 먼저 거른다. 이전 명령이 실행 중인 프리뷰를 중단하거나
		// 전용 모션 경로로 들어가 현재 시퀀스를 바꾸는 일을 막는다.
		if ((play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::PLAY ||
			 play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::REPLAY) &&
			(instanceId == KOUKUSAYDON_CUTSCENE_SEQUENCE_ID ||
			 play.strTargetSequenceInstanceId == KOUKUSAYDON_CUTSCENE_SEQUENCE_ID))
		{
			OutputDebugStringA(
				"[Level_KoukuSaydonArena] Retired Saydon cutscene cue rejected; use the authored Sequence Pattern.\n");
			continue;
		}

		Debug_StopWorldObjectPreview();
		Debug_StopCompositionWorldPreview();
		string status;

		if (play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::PLAY &&
			!play.strTargetSequenceInstanceId.empty())
		{
			if (!m_SequencePlayer.Apply_ObjectMotion(play.strTargetSequenceInstanceId, instanceId, targets))
			{
				OutputDebugStringA(
					("[Level_KoukuSaydonArena][WorldMotion] " + m_SequencePlayer.Get_Status() + "\n").c_str());
			}

			continue;
		}

		if (play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::REPLAY ||
			play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::STOP)
		{
			m_SequencePlayer.Stop_Instance(instanceId, targets, true);

			for (const auto& link : KOUKUSAYDON_PAPER_BRIDGE_LINKS)
			{
				// 판단 3. 이번 순회의 ID 기준은 instanceId이다. link.bridgeSequenceInstanceId 값이 다르면 이 항목을 건너뛴다.
				if (link.bridgeSequenceInstanceId != instanceId)
				{
					continue;
				}

				m_SequencePlayer.Stop_Instance(string(link.leverSequenceInstanceId), targets, true);
				m_RaisedPaperBridges.erase(link.bridgePlacementId);
				m_DeployRuntime.Set_State(link.bridgePlacementId, DEPLOY_PROP_STATE::DESPAWNED);
			}

			if (instanceId == KOUKUSAYDON_CUTSCENE_SEQUENCE_ID)
			{
				for (const auto& instance : m_SequencePlayer.Get_Document().Get_Instances())
				{
					if (instance.instanceId.starts_with(KOUKUSAYDON_CUTSCENE_INSTANCE_PREFIX))
					{
						m_SequencePlayer.Stop_Instance(instance.instanceId, targets, true);
					}
				}

				m_bCutsceneBossVisible = false;
				Apply_CutsceneSetVisible(false);
				m_DeployRuntime.Set_State(KOUKUSAYDON_CUTSCENE_BOSS_PLACEMENT_ID, DEPLOY_PROP_STATE::DESPAWNED);
			}

			const auto activeShot = std::find_if(
				m_CameraShots.begin(),
				m_CameraShots.end(),
				[&](const KOUKU_CAMERA_SHOT& shot)
				{
					return shot.strShotId == m_strActiveCameraShotId && shot.strSequenceInstanceId == instanceId;
				});

			if (activeShot != m_CameraShots.end())
			{
				Release_CameraShot();
			}

			if (play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::STOP)
			{
				continue;
			}
		}

		if (play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::PLAY ||
			play.eOperation == LostArk::Shared::WORLD_SEQUENCE_OPERATION::REPLAY)
		{
			Retire_EntranceTriggerMarker(instanceId);
		}

		if (!Start_ServerRequestedSequence(
				instanceId,
				play.fPlaybackSpeed,
				float3_t(play.fPositionOffsetX, play.fPositionOffsetY, play.fPositionOffsetZ),
				targets,
				status,
				play.iDurationMs,
				WorldPlacementFromCue(play)))
		{
			OutputDebugStringA(
				("[Level_KoukuSaydonArena][WorldSequence] " + instanceId + ": " + status + "\n").c_str());
		}
	}

	Update_AbortedSequenceOwners(targets);
	m_SequencePlayer.Update(fTimeDelta, targets);

	// 관문의 월드 오브젝트·도구 프리뷰는 개인 기믹과 독립적으로 재생한다.
	if (m_pGateObjects)
	{
		Debug_UpdateGateObjects(fTimeDelta);
	}

	const auto& hud = CCombatHUDViewModel::Get();

	const auto& player = hud.Get_Player();
	const auto& gimmick = hud.Get_KoukuGimmick();
	const auto tick = m_Replication.Get_LastServerTick();
	const bool newSnapshot =
		Advance_GimmickSnapshotClock(tick, fTimeDelta, m_iCardMazeLastSnapshotTick, m_fCardMazeSnapshotSeconds);

	const bool localMaze = player.eKoukuHudMode == LostArk::Shared::KOUKU_HUD_MODE::MAZE;
	const bool hasMazeRole = gimmick.eCardMazeRole != LostArk::Shared::CARD_MAZE_ROLE::NONE;
	const bool marching = gimmick.CardMaze.marchStartTick && gimmick.CardMaze.marchCycleMs;

	if (localMaze || hasMazeRole || marching || m_bCardMazeMarchPlaying || m_bCardMazeClownBoxAlive ||
		m_bCardMazeClownBoxDefeated || m_bCardMazeTelescopeShown)
	{
		Update_CardMazePresentation(localMaze, hasMazeRole);
	}

	// 퇴장 프레임에는 배치의 숨긴 슬롯을 먼저 반환하고 마지막 피격·저주 알림을 처리한다.
	const bool marioStage = player.iMarioStage != 0u;
	const bool updateMario = marioStage || m_bMarioStageObserved;

	m_bMarioStageObserved = marioStage;

	if (updateMario)
	{
		Update_MarioBallBouncePresentation(fTimeDelta);
	}

	if (updateMario || m_iMarioCurseNoticeQueue || m_iMarioCurseNoticeColor >= 0 || m_fMarioProgressNoticeSeconds > 0.f)
	{
		Update_MarioBallPresentation(fTimeDelta);
	}
	else
	{
		// HUD는 여러 스냅샷의 피해를 보관한다. 일반 전투에서 받은 피격음을 다음 입장에 다시 재생하지 않는다.
		const auto& damageEvents = hud.Get_DamageEvents();

		if (newSnapshot || (!damageEvents.empty() && damageEvents.back().iServerTick > m_iMarioDamageTick))
		{
			for (const auto& retained : damageEvents)
			{
				m_iMarioDamageTick = (std::max)(m_iMarioDamageTick, retained.iServerTick);
			}
		}
	}

	if (std::isfinite(fTimeDelta) && fTimeDelta >= 0.f)
	{
		// reliable STOP이 입장 스냅샷보다 먼저 도착할 수 있다. 평상시에도 직전 관찰 틱을 보존한다.
		const auto previousObservedTick = m_iMarioBombSnapshotTick;

		Advance_GimmickSnapshotClock(tick, fTimeDelta, m_iMarioBombSnapshotTick, m_fMarioBombSnapshotSeconds);

		const double clockMs = double(tick) * (1000. / 30.) + double(m_fMarioBombSnapshotSeconds) * 1000.;
		const uint8_t bombStage =
			player.iCurrentHp && player.iMarioStage >= 2u && player.iMarioStage <= 4u ? player.iMarioStage : 0u;

		if (bombStage || m_iMarioBombStage || !m_PendingMarioBombContactStops.empty() ||
			clockMs < m_fMarioBombStageStartMs)
		{
			Update_MarioBombPresentation(bombStage, previousObservedTick, clockMs);
		}
	}

	if (m_bWorldObjectReloadPending && !m_SequencePlayer.Has_ActiveInstances())
	{
		string status;

		if (!Reload_WorldObjectRuntime(status))
		{
			OutputDebugStringA(("[WorldObjectReload] " + status + "\n").c_str());
		}
	}

	// 판단 4. m_OwnedWorldCues에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 cue에 이어 받는다.
	for (auto cue = m_OwnedWorldCues.begin(); cue != m_OwnedWorldCues.end();)
	{
		float seconds = 0.f;
		auto& value = cue->second;

		if (CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				m_Replication.Get_LastServerTick(),
				value.startTick,
				30.f,
				seconds))
		{
			value.clockMs = (std::max)(seconds * 1000.f, value.clockMs + fTimeDelta * 1000.f);
		}
		else
		{
			value.clockMs += fTimeDelta * 1000.f;
		}

		auto cueTargets = targets;
		cueTargets.objectEmissionAnchor = value.emissionAnchor;
		(void)value.player->Seek_AllToMs(value.clockMs, cueTargets, false);
		value.player->Update(0.f, cueTargets);

		if (!value.player->Has_ActiveInstances())
		{
			cue = m_OwnedWorldCues.erase(cue);
		}
		else
		{
			++cue;
		}
	}

	vector<CClientReplication::WORLD_COMBAT_TARGET> combatTargets;

	for (const auto& [key, cue] : m_OwnedWorldCues)
	{
		if (!cue.combatBodyNetEntityId)
		{
			continue;
		}

		vector<shared_ptr<CWorldSequenceObject>> objects;
		cue.player->Collect_VisibleObjects(objects);

		// 판단 5. combatTargets에 넣을 값은 objects의 각 항목에서 가져온다.
		for (auto& object : objects)
		{
			combatTargets.push_back({cue.combatBodyNetEntityId, std::move(object)});
		}
	}

	m_Replication.Set_WorldCombatTargets(combatTargets);
	Update_CutsceneBossRetire(targets);
}

// 복구 스냅숏의 중단도 명시적 STOP처럼 처리한다. 자연 완료한 월드 연출은 자신의 끝 시각까지 간다.
void CLevel_KoukuSaydonArena::Update_AbortedSequenceOwners(const CWorldSequencePlayer::TARGET_SET& targets)
{
	using RUN_STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;
	const auto& run = m_Replication.Get_KoukuBundleState();

	if (!run.iRunEpoch || run.eState == RUN_STATE::COMPLETED)
	{
		return;
	}

	// 판단 1. RUN_STATE::ABORTED 상태에 들어온 경우의 동작은 Stop_SequenceOwner 호출로 처리한다.
	if (run.eState == RUN_STATE::ABORTED)
	{
		Stop_SequenceOwner(run.iRunEpoch, {}, 0u, targets);
		return;
	}

	for (const auto& member : run.Members)
	{
		if (member.eState == RUN_STATE::ABORTED)
		{
			Stop_SequenceOwner(run.iRunEpoch, member.strMemberId, member.iPatternSequence, targets);
		}
	}
}

void CLevel_KoukuSaydonArena::Stop_SequenceOwner(
	uint32_t epoch, const string& memberId, uint32_t sequence, const CWorldSequencePlayer::TARGET_SET& targets)
{
	if (!Try_AdmitWorldCueEpoch(epoch, targets))
	{
		return;
	}

	const string owner = std::to_string(epoch) + ":" + memberId;
	const string stopKey = sequence ? owner + ":pattern:" + std::to_string(sequence) : owner;
	const bool firstStop = m_StoppedWorldOwners.insert(stopKey).second;

	// 판단 1. 이 키로 막힌 멤버·전체 실행에는 뒤늦은 PLAY가 들어올 수 없다. 멤버 없는 패턴 범위는 매번 다시 검사한다.
	if (!firstStop && (!memberId.empty() || !sequence))
	{
		return;
	}

	// 판단 2. m_OwnedWorldCues에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 cue에 이어 받는다.
	for (auto cue = m_OwnedWorldCues.begin(); cue != m_OwnedWorldCues.end();)
	{
		const auto& active = cue->second;

		if (active.runEpoch == epoch && (memberId.empty() || active.memberId == memberId) &&
			(!sequence || active.patternSequence == sequence))
		{
			active.player->Stop_All(targets, true);
			cue = m_OwnedWorldCues.erase(cue);
		}
		else
		{
			++cue;
		}
	}
}

bool CLevel_KoukuSaydonArena::Should_ShowMadnessGauge(
	const shared_ptr<CCharacter>& character,
	const vector<KOUKU_CARD_PRESENTATION_VIEW>& players,
	bool gateEntered,
	bool allowPlayerOnlyEntry) const
{
	// 판단 1. HUD에 복제된 캐릭터의 위치·관전 상태를 사용한다. 보스가 없는 단독 입장은 로컬 플레이어만 허용한다.
	if (!character)
	{
		return false;
	}

	for (const auto& view : players)
	{
		if (view.pCharacter.lock() != character)
		{
			continue;
		}

		const auto& player = view.Snapshot;

		if (!m_Replication.Should_ShowKoukuPlayerWorldUI(player.iNetEntityId))
		{
			return false;
		}

		if (!gateEntered && player.eKoukuHudMode != LostArk::Shared::KOUKU_HUD_MODE::MARIO && !allowPlayerOnlyEntry)
		{
			return false;
		}

		return !LostArk::Shared::Is_KoukuArenaStartArea(player.fPositionX, player.fPositionY, player.fPositionZ);
	}

	return false;
}

// 입력 fTimeDelta를 Update_CompositionCamera에 전달한다.
void CLevel_KoukuSaydonArena::Update_CameraAndAudio(f32_t fTimeDelta)
{
	Update_CompositionCamera(fTimeDelta);
	Update_CameraShots(fTimeDelta);
	Update_CinematicSurroundings();
	Sync_CinematicPlayerVisibility();
	Update_RaidBgm();
}

void CLevel_KoukuSaydonArena::Update_Controller()
{
	// 대형 세이튼 전투 카메라는 지면 조작을 허용한다. 이번에 적용한 실제 카메라 소유자와 shot을 확인한다.
	const bool_t cinematicInputBlocked = Is_CinematicInputBlocked();
	bool_t sequenceInputReady = !m_bSequenceCombatPending;
	// Release의 Workbench gate 준비 중에도 같은 입력 차단 경계를 유지한다.
	sequenceInputReady = sequenceInputReady && !Is_DebugGatePending();
	m_PlayerController.Update(
		{.gameplayCommands =
			 sequenceInputReady && nullptr != m_pCamera && m_pCamera->Is_FollowEnabled() && !cinematicInputBlocked,
		 .debugPlacement = sequenceInputReady && nullptr != m_pCamera && !m_pCamera->Is_FollowRequested() &&
						   !m_pCamera->Is_PresentationOverrideActive()});
}

// 입력 fTimeDelta를 Update_TriggerMoveFade에 전달한다.
void CLevel_KoukuSaydonArena::Update_MapPresentation(f32_t fTimeDelta)
{
	Update_TriggerMoveFade(fTimeDelta);
	Update_EntranceTriggerMarkerClocks(fTimeDelta);
#ifdef _DEBUG
	if (!m_bMapAuthoringActive)
#endif
		m_MapAssetManager.Update_SelfMotions(fTimeDelta);
}

void CLevel_KoukuSaydonArena::Update_MadnessGauges(f32_t fTimeDelta, const shared_ptr<CCharacter>& localCharacter)
{
	// 관문 진행은 방 전체가 공유하고 시작점 복귀 뒤에도 남는다. 처음 입장하거나
	// 시작점으로 돌아온 플레이어에게 대기 발판이 뜨지 않도록 각자의 서버 위치를 확인한다.
	vector<KOUKU_BOSS_PRESENTATION_VIEW> madnessBosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> madnessPlayers;

	m_Replication.Collect_KoukuPresentationViews(madnessBosses, madnessPlayers);

	const bool_t gateEntered = m_bGateProgressKnown && 0u != m_GateProgress.iCurrentGate;
	const auto& gates = Get_DebugGates();
	const bool_t playerOnlyEntry =
		m_iActiveDebugGate < gates.size() && nullptr == gates[m_iActiveDebugGate].BossPlacementIds[0];
	HUD_KOUKU_GIMMICK_STATE madnessState = CCombatHUDViewModel::Get().Get_KoukuGimmick();
	madnessState.isValid =
		madnessState.isValid && Should_ShowMadnessGauge(localCharacter, madnessPlayers, gateEntered, playerOnlyEntry);

	if (LostArk::Shared::KOUKU_HUD_MODE::MAZE == CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode)
	{
		madnessState.eHudMode = HUD_KOUKU_HUD_MODE::MAZE;
	}

	if (m_Replication.Get_KoukuWorldUISubjectId() != LostArk::Shared::INVALID_NET_ENTITY_ID)
	{
		madnessState.eHudMode = HUD_KOUKU_HUD_MODE::MARIO;
		madnessState.eCardMazeRole = LostArk::Shared::CARD_MAZE_ROLE::NONE;
	}

	// 판단 1. m_pMadnessGaugeView의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pMadnessGaugeView)
	{
		m_pMadnessGaugeView->Update(fTimeDelta, localCharacter, madnessState);
	}

	/* 팀원의 광기는 스냅샷에서 해당 플레이어 값을 읽어 로컬과 같은 방식으로 머리 위에 그린다. */
	{
		size_t iOther = 0u;

		for (const REPLICATED_PLAYER_VIEW& Player : m_NameplatePlayers)
		{
			// 판단 2. iOther를 m_OtherMadnessGaugeViews의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (Player.isLocal || iOther >= m_OtherMadnessGaugeViews.size())
			{
				continue;
			}

			const REPLICATED_PLAYER_HEALTH Health = m_Replication.Get_PlayerHealth().Find(Player.iNetEntityId);

			// 모든 월드 공간 게이지는 로컬 플레이어의 미로 표시 규칙을 따른다.
			HUD_KOUKU_GIMMICK_STATE State = madnessState;
			const auto character = Player.pCharacter.lock();
			State.isValid = Health.Has_Madness() && Should_ShowMadnessGauge(
														character,
														madnessPlayers,
														gateEntered,
														playerOnlyEntry && character == localCharacter);
			State.iMadnessGauge = Health.iCurrentMadness;
			State.iMadnessMaximum = Health.iMaximumMadness;

			if (nullptr != m_OtherMadnessGaugeViews[iOther])
			{
				m_OtherMadnessGaugeViews[iOther]->Update(fTimeDelta, character, State);
			}

			++iOther;
		}

		for (; iOther < m_OtherMadnessGaugeViews.size(); ++iOther)
		{
			if (nullptr != m_OtherMadnessGaugeViews[iOther])
			{
				m_OtherMadnessGaugeViews[iOther]->Hide();
			}
		}
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_EncounterSequences
void CLevel_KoukuSaydonArena::Apply_CutsceneSetVisible(const bool_t cutsceneVisible)
{
	// 판단 1. 컷신 세트의 표시 상태가 실제로 바뀔 때만 무대 배치를 갱신한다. 컷신용 세트와 가려야 할 아레나를 함께
	// 전환해 두 배경이 겹치지 않게 한다.
	if (m_bCutsceneSetVisible == cutsceneVisible)
	{
		return;
	}

	m_bCutsceneSetVisible = cutsceneVisible;

	/* 펼치기 애니메이션 복제본과 완성된 아레나는 같은
	   자리에 있으므로 한쪽만 표시한다. */
	for (MAP_RUNTIME_PLACED_ENTRY& entry : m_MapAssetManager.Get_MutablePlacements())
	{
		const uint64_t placementId = entry.record.placementId;
		const bool_t isCutsceneSet =
			KOUKUSAYDON_CUTSCENE_SET_FIRST_ID <= placementId && placementId < KOUKUSAYDON_CUTSCENE_SET_END_ID;

		if (isCutsceneSet)
		{
			(void)CMapAssetManager::Set_RuntimeVisible(entry, cutsceneVisible);
			continue;
		}

		const bool_t isHiddenArena =
			std::find(KOUKU_ARENA_HIDDEN_PLACEMENT_IDS.begin(), KOUKU_ARENA_HIDDEN_PLACEMENT_IDS.end(), placementId) !=
			KOUKU_ARENA_HIDDEN_PLACEMENT_IDS.end();

		if (isHiddenArena)
		{
			(void)CMapAssetManager::Set_RuntimeVisible(entry, !cutsceneVisible);
		}
	}
}

void CLevel_KoukuSaydonArena::Update_CutsceneBossRetire(const CWorldSequencePlayer::TARGET_SET& targets)
{
	if (!targets.Is_Complete())
	{
		return;
	}

	const bool_t playing = m_SequencePlayer.Is_Playing(KOUKUSAYDON_CUTSCENE_SEQUENCE_ID);

	// 판단 1. 컷신 동작이 아직 재생 중이면 보스를 철수시키지 않는다. 모든 재생이 끝나고 실제로 보이는 보스가 있을 때만
	// 배치 상태를 바꾼다.
	if (playing)
	{
		m_bCutsceneBossVisible = true;
		return;
	}

	if (!m_bCutsceneBossVisible)
	{
		return;
	}

	/* 컷신마다 한 번만 반환을 시도한다. 오브젝트가 이미 없어도
	   플래그를 내려 매 프레임 재시도하지 않는다. */
	m_bCutsceneBossVisible = false;
	/* 컷신이 끝나면 완성된 실제 아레나로 교체하고 펼치기
	   복제본과 연출용 보스를 함께 정리한다. */
	Apply_CutsceneSetVisible(false);

	if (!targets.pDeployRuntime->Set_State(KOUKUSAYDON_CUTSCENE_BOSS_PLACEMENT_ID, DEPLOY_PROP_STATE::DESPAWNED))
	{
		OutputDebugStringA(
			("[Level_KoukuSaydonArena][Cutscene] boss retire failed: " + targets.pDeployRuntime->Get_Status() + "\n")
				.c_str());
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_EncounterSequences
bool_t CLevel_KoukuSaydonArena::Start_ServerRequestedSequence(
	const string& instanceId,
	const f32_t playbackSpeed,
	const float3_t& positionOffset,
	const CWorldSequencePlayer::TARGET_SET& targets,
	string& outStatus,
	const uint32_t durationMs,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement)
{
	/* 종이 다리는 펼치기 시퀀스 전에 Deploy의 DESPAWNED를
	   해제해야 한다. 다리 전용 경로에서 드러내기와 애니메이션
	   시작을 한 번에 결정한다. */
	const auto link = std::find_if(
		KOUKUSAYDON_PAPER_BRIDGE_LINKS.begin(),
		KOUKUSAYDON_PAPER_BRIDGE_LINKS.end(),
		[&instanceId](const PAPER_BRIDGE_LINK& value)
		{
			return value.bridgeSequenceInstanceId == instanceId;
		});

	if (KOUKUSAYDON_PAPER_BRIDGE_LINKS.end() != link)
	{
		return Request_PaperBridgeUnfold(link->leverPlacementId, outStatus);
	}

	// 판단 1. 세이튼은 Composition Pattern이 소유한다. 과거 저장 트리거 메시지로
	// 별도의 Deploy 배우를 되살리거나 original_* 맵을 모두 시작하지 않는다.
	if (KOUKUSAYDON_CUTSCENE_SEQUENCE_ID == instanceId)
	{
		outStatus = "Legacy Saydon cutscene is retired; play the authored Sequence Pattern.";
		return false;
	}

	if (!m_SequencePlayer.Play(instanceId, targets, playbackSpeed, positionOffset, durationMs, placement))
	{
		outStatus = m_SequencePlayer.Get_Status();
		return false;
	}

	outStatus = "World sequence started";

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update
void CLevel_KoukuSaydonArena::Update_StatusEffectText(const f32_t fTimeDelta)
{
	/* ‘공포’ 글자는 EFTable_GameMsg의
	   tip.name.skillbuffdmgfont_<buffId>에서, 색은
	   EFTable_SkillBuff.FontColor에서 가져온다. 표시하는
	   공포 버프 66행 모두 색은 0x8041D9, 모션은 FontShow
	   1이다. 아래 카드 미로 무늬 이름처럼 유니버설 문자
	   표기로 이 파일의 문자 집합과 호환되는 ASCII 바이트를 유지한다. */
	static const wstring FEAR_WORD = L"\uACF5\uD3EC";
	constexpr uint32_t FEAR_COLOR_RGB = 0x8041D9u;
	static const wstring SAFE_ZONE_WORD = L"\uBB34\uC801";
	constexpr uint32_t SAFE_ZONE_COLOR_RGB = 0x3399FFu;

	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	Collect_KoukuPresentationViews(bosses, players);

	for (const KOUKU_CARD_PRESENTATION_VIEW& view : players)
	{
		if (view.Snapshot.iCurrentHp != 0u && view.Snapshot.iInvulnerabilityZonePulseTick != 0u)
		{
			CStatusEffectTextView::REQUEST safeZone{};
			safeZone.iOwnerEntityId = view.Snapshot.iNetEntityId;
			// 판단 1. 진입과 2초 뒤의 반복은 서버가 보내는 각각의 사건으로 처리한다. 클라이언트 타이머를 추가하지 않는다.
			safeZone.iOccurrenceKey = view.Snapshot.iInvulnerabilityZonePulseTick;
			safeZone.strWord = SAFE_ZONE_WORD;
			safeZone.iColorRgb = SAFE_ZONE_COLOR_RGB;
			safeZone.pAnchor = view.pCharacter;
			m_StatusEffectTextView.Submit(safeZone);
		}

		if (LostArk::Shared::PLAYER_ACTION_STATE::FEAR != view.Snapshot.eAction || 0u == view.Snapshot.iCurrentHp ||
			0u == view.Snapshot.iActionStartTick)
		{
			continue;
		}

		CStatusEffectTextView::REQUEST request{};
		request.iOwnerEntityId = view.Snapshot.iNetEntityId;
		/* 서버가 FEAR 구간을 소유하므로 시작 틱으로 사건을 식별한다. 같은 FEAR는
		   글자 하나만 띄우고 새 FEAR에는 새 글자를 띄운다. */
		request.iOccurrenceKey = view.Snapshot.iActionStartTick;
		request.strWord = FEAR_WORD;
		request.iColorRgb = FEAR_COLOR_RGB;
		request.pAnchor = view.pCharacter;
		m_StatusEffectTextView.Submit(request);
	}

#ifdef _DEBUG
	/* F1 미리보기는 서버 상태 변경 없이 로컬 캐릭터 위에 같은 글자를
	   표시한다. 버튼 입력 순번으로 구분해 반복 클릭할 때마다 다시 띄운다. */
	const uint32_t previewSerial = CCombatHUDViewModel::Get().Get_StatusEffectTextPreviewSerial();
	const auto previewAnchor = m_Replication.Get_CameraCharacter();
	/* 글자를 띄울 로컬 캐릭터가 생긴 뒤에만 입력 순번을 소비한다.
	   스폰 직전의 F1 클릭을 놓치지 않게 한다. */
	if (previewSerial != m_iStatusEffectTextPreviewSerial && nullptr != previewAnchor)
	{
		m_iStatusEffectTextPreviewSerial = previewSerial;
		CStatusEffectTextView::REQUEST request{};
		const auto* subject = m_Replication.Get_CameraPlayerSnapshot();
		request.iOwnerEntityId = subject ? subject->iNetEntityId : 0u;
		request.iOccurrenceKey = previewSerial;
		request.strWord = FEAR_WORD;
		request.iColorRgb = FEAR_COLOR_RGB;
		request.pAnchor = previewAnchor;
		m_StatusEffectTextView.Submit(request);
	}
#endif

	m_StatusEffectTextView.Update(fTimeDelta);
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_RaidProgress
void CLevel_KoukuSaydonArena::Update_DeadScene(const f32_t fTimeDelta, const bool_t isDead)
{
	m_pDeadSceneView->Update(fTimeDelta);

	/* 기존 Render_DeadScene에서 화면 전체에 그리던 AddRectFilled(IM_COL32(0,0,0,160))
	처리를 White1x1에 색을 입힌 실제 DeadScene_Dim 슬롯이 담당한다. */
	m_pDeadSceneView->Set_SlotVisible("DeadScene_Dim", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_PanelBg", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_WingedArch", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_Effect", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_ReviveButton", isDead);
	// 관전은 표현 대상을 바꾼다. 부활은 타입이 지정된 게임플레이 명령으로 제출한다.
	m_pDeadSceneView->Set_SlotVisible("DeadScene_SpectateButton", isDead);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_SpectateBorder", isDead);
	/* CRaidHUDPresenter::Render_DeathText의 글자 위치를 잡는 저작 도구용 표식이다.
	실제 플레이에서는 생존·사망 상태에 관계없이 숨긴다. */
	m_pDeadSceneView->Set_SlotVisible("DeadScene_TitleTextMarker", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_ReviveMessageMarker", false);

	if (!isDead)
	{
		CCombatHUDViewModel::Get().Set_DeadSceneTextRects({});
		return;
	}

	/* CRaidHUDPresenter::Render_DeathText() in the product text pass has no access to this Level's
	m_pDeadSceneView -- push the live, Tool-editable rects through the same Level -> ViewModel ->
	UI path the rest of the combat HUD uses instead of hand-copying these numbers into
	MainApp.cpp, which is exactly what went stale and made the title/button text drift off after
	the panel was repositioned in the Tool. The "부활"/"관전하기" labels are drawn ON their own
	buttons, so those two read the button slots' own rects directly -- DeadScene_ReviveMessageMarker
	is a separate free-standing box above the revive button, unrelated to that label. */
	{
		HUD_DEADSCENE_TEXT_RECTS textRects;
		textRects.isSpectating = m_Replication.Is_Spectating();
		textRects.isValid = m_pDeadSceneView->Get_SlotRect(
								"DeadScene_TitleTextMarker",
								textRects.fTitleX,
								textRects.fTitleY,
								textRects.fTitleWidth,
								textRects.fTitleHeight) &&
							m_pDeadSceneView->Get_SlotRect(
								"DeadScene_ReviveButton",
								textRects.fReviveTextX,
								textRects.fReviveTextY,
								textRects.fReviveTextWidth,
								textRects.fReviveTextHeight) &&
							m_pDeadSceneView->Get_SlotRect(
								"DeadScene_SpectateButton",
								textRects.fSpectateX,
								textRects.fSpectateY,
								textRects.fSpectateWidth,
								textRects.fSpectateHeight) &&
							m_pDeadSceneView->Get_SlotRect(
								"DeadScene_ReviveMessageMarker",
								textRects.fMessageX,
								textRects.fMessageY,
								textRects.fMessageWidth,
								textRects.fMessageHeight);
		CCombatHUDViewModel::Get().Set_DeadSceneTextRects(textRects);
	}

	f32_t spectateX = 0.f, spectateY = 0.f, spectateWidth = 0.f, spectateHeight = 0.f;

	if (m_pDeadSceneView->Get_SlotRect("DeadScene_SpectateButton", spectateX, spectateY, spectateWidth, spectateHeight))
	{
		auto& router = CUIInputRouter::Get();

		const auto width = m_pDeadSceneView->Get_ResolutionWidth();
		const auto height = m_pDeadSceneView->Get_ResolutionHeight();

		if (router.Is_Hovered(spectateX, spectateY, spectateWidth, spectateHeight, width, height))
		{
			router.Claim_Mouse_This_Frame();

			if (router.Is_Clicked(spectateX, spectateY, spectateWidth, spectateHeight, width, height) &&
				m_Replication.Cycle_SpectateTarget())
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				Bind_CameraToLocalCharacter();
			}
		}
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	if (!m_pDeadSceneView->Get_SlotRect("DeadScene_ReviveButton", fX, fY, fWidth, fHeight))
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fResolutionWidth = m_pDeadSceneView->Get_ResolutionWidth();
	const f32_t fResolutionHeight = m_pDeadSceneView->Get_ResolutionHeight();

	if (Router.Is_Hovered(fX, fY, fWidth, fHeight, fResolutionWidth, fResolutionHeight))
	{
		Router.Claim_Mouse_This_Frame();

		// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fResolutionWidth, fResolutionHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_PlayerController.Request_Revive();
		}
	}
}

// m_Replication.Collect_KoukuPresentationViews에 bosses, players를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Try_GetReplicatedLocalPlayerPosition(float3_t& outPosition) const
{
	const auto localCharacter = m_Replication.Get_LocalCharacter();

	// 판단 1. 복제 목록에서 로컬 캐릭터와 같은 객체의 위치만 사용한다. 연결 중 남은 다른 플레이어의 위치나 유한하지
	// 않은 좌표는 로컬 기준점이 될 수 없다.
	if (!localCharacter)
	{
		return false;
	}

	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	m_Replication.Collect_KoukuPresentationViews(bosses, players);

	for (const auto& view : players)
	{
		if (view.pCharacter.lock() != localCharacter)
		{
			continue;
		}

		outPosition = {view.Snapshot.fPositionX, view.Snapshot.fPositionY, view.Snapshot.fPositionZ};
		return std::isfinite(outPosition.x) && std::isfinite(outPosition.y) && std::isfinite(outPosition.z);
	}

	return false;
}

void CLevel_KoukuSaydonArena::Start_RaidBgm(const wchar_t* assetId)
{
	if (this != s_pActiveInstance)
	{
		return;
	}

	const std::filesystem::path path = CRuntimeAssetRoot::Resolve(assetId);

	if (!path.empty() && std::filesystem::is_regular_file(path) &&
		SUCCEEDED(CGameInstance::Get().Play_Music(path.wstring(), 1.f, true)))
	{
		m_bRaidBgmStarted = true;
		return;
	}

	// 판단 1. Play_Music이 새 음악을 준비한 뒤 교체한다. 이번 전환의 정확한 리소스를
	// 읽거나 시작할 수 없으면 기존 음악 소유자를 유지한다.
	OutputDebugStringA("[Level_KoukuSaydonArena] Raid BGM is unavailable; this playback edge was isolated.\n");
}

void CLevel_KoukuSaydonArena::Stop_RaidBgm()
{
	// 판단 1. 이전 레벨이 소멸하기 전에 새 아레나 초기화가 끝날 수 있다. 자신이
	// 시작한 Music 채널은 이 레벨이 아직 활성일 때만 반환한다.
	if (m_bRaidBgmStarted && this == s_pActiveInstance)
	{
		CGameInstance::Get().Stop_Music();
	}

	m_bRaidBgmStarted = false;
}

void CLevel_KoukuSaydonArena::Update_RaidBgm()
{
	using PHASE = LostArk::Shared::KOUKUSAYDON_RAID_PHASE;
	const auto& state = Get_KoukuRaidState();
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t localPlayer = player.isValid && !player.isPreview;
	const bool_t cameraPlaying =
		m_bCameraShotHeld && std::any_of(
								 m_CameraShots.begin(),
								 m_CameraShots.end(),
								 [this, &player](const KOUKU_CAMERA_SHOT& shot)
								 {
									 return shot.strShotId == m_strActiveCameraShotId && shot.hasCameraTrack &&
											!shot.followsPlayer && !shot.strSequenceInstanceId.empty() &&
											Is_SequenceCameraAudience(shot.strSequenceInstanceId, player.iMarioStage) &&
											m_SequencePlayer.Is_Playing(shot.strSequenceInstanceId);
								 });
	const bool_t compositionCameraPlaying = m_pCamera && m_CompositionCamera.cinematicTrack &&
											!m_CompositionCamera.ownerKey.empty() &&
											m_pCamera->Is_PresentationOverrideOwnedBy(0x4b4f554b55434f4dull);
	float3_t position{};
	const bool_t inReadyArea = Try_GetReplicatedLocalPlayerPosition(position) &&
							   (LostArk::Shared::Is_KoukuArenaStartArea(position.x, position.y, position.z) ||
								LostArk::Shared::Is_KoukuGate3EntryTerrace(position.x, position.y, position.z));
	auto musicPhase = state.ePhase;
	string_view musicGate = state.strGateId;

	if (musicPhase == PHASE::INACTIVE && m_iActiveDebugGate < Get_DebugGates().size())
	{
		// F1과 Release 입장 UI는 서버가 승인한 같은 관문 장면을
		// 적용한다. 레이드 실행 세대가 없는 방도 승인된 관문의 전투 음악을 사용한다.
		const auto* id = Get_DebugGates()[m_iActiveDebugGate].pTestPlacementId;
		const string_view placement = id ? id : "";
		musicGate = placement == "boss.koukusaydon.g1.saydon"      ? "GATE1"
					: placement == "boss.koukusaydon.g2.kouku"     ? "GATE2"
					: placement == "boss.koukusaydon.g3.saydon"    ? "GATE3"
					: placement == "boss.koukusaydon.bingo.saydon" ? "BINGO"
																   : "";

		if (!musicGate.empty())
		{
			musicPhase = PHASE::COMBAT;
		}
	}

	const wchar_t* assetId = Resolve_KoukuRaidBgmAsset(
		!localPlayer || m_bLocalSequencePlaybackActive || m_bSequenceCombatPending || cameraPlaying ||
			compositionCameraPlaying || state.ePhase == PHASE::CINEMATIC,
		inReadyArea,
		musicPhase,
		musicGate,
		localPlayer ? player.iMarioStage : 0u,
		localPlayer && player.eKoukuHudMode == LostArk::Shared::KOUKU_HUD_MODE::MAZE);
	const wstring wanted = assetId ? assetId : L"";
	const bool_t newWaitingRun =
		!wanted.empty() && state.iRunEpoch && state.ePhase == PHASE::WAIT_ENTRY &&
		(state.iRunEpoch != m_iReadyTerraceObservedRunEpoch || m_eReadyTerraceObservedPhase != PHASE::WAIT_ENTRY);
	const bool_t playbackEdge = !m_bRaidBgmInitialized || wanted != m_strRaidBgmWanted || newWaitingRun;

	m_bRaidBgmInitialized = true;
	m_strRaidBgmWanted = wanted;
	m_iReadyTerraceObservedRunEpoch = state.iRunEpoch;
	m_eReadyTerraceObservedPhase = state.ePhase;

	if (!playbackEdge)
	{
		return;
	}

	// 판단 1. Music 채널은 한 레벨이 소유하고 시네마틱 SOUND occurrence는 각각의 핸들을
	// 보관한다. 미디어 누락은 전환당 한 번 처리하고 스냅샷마다 재시도하지 않는다.
	if (assetId)
	{
		Start_RaidBgm(assetId);
	}
	else
	{
		Stop_RaidBgm();
	}
}
NS_END

NS_BEGIN(Client::KoukuArenaPresentation)
// 쿠크 레이드 그룹과 난이도·파티원 수로 MVP 카탈로그 미리보기 페이지를 생성한다.
Client::MVP_RESULT_DATA Build_MvpResultPreviewData(const int32_t iGate)
{
	return Client::CMvpAwardCatalog::Get()
		.Build_PreviewPage(KOUKU_RAID_GROUP_ID, iGate, KOUKU_DIFFICULTY_ID, MVP_PARTY_SIZE);
}
NS_END

NS_BEGIN(Client)
// 자유 카메라가 초당 미터 단위 이동 속도를 받아들인 경우에만 쿠크 아레나의 디버그 속도를 갱신한다.
bool_t CLevel_KoukuSaydonArena::Set_DebugCameraSpeed(const f32_t metersPerSecond)
{
	if (nullptr == m_pCamera || !m_pCamera->Set_FreeMoveSpeed(metersPerSecond))
	{
		return false;
	}

	g_KoukuSaydonFreeCameraSpeed = metersPerSecond;

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_CardMazeGatePreparation
bool_t CLevel_KoukuSaydonArena::Debug_ActivateGate(
	const size_t gateIndex, string& outStatus, const bool_t preservePlayerPosition)
{
	const auto& gates = Get_DebugGates();

	// 판단 1. gateIndex를 gates의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (gateIndex >= gates.size())
	{
		outStatus = m_strDebugGateStatus = "Unknown KoukuSaydon gate index.";
		return false;
	}

	const KOUKU_DEBUG_GATE& gate = gates[gateIndex];
	const string label = nullptr != gate.pLabel ? gate.pLabel : "gate";

	if (nullptr != gate.pDeferredReason)
	{
		outStatus = m_strDebugGateStatus = label + ": " + gate.pDeferredReason;
		return false;
	}

	// 판단 2. m_pWorldEntityCommandSink의 멤버 Request_DespawnAllWorldEntities에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pWorldEntityCommandSink || nullptr == m_Replication.Get_LocalCharacter())
	{
		outStatus = m_strDebugGateStatus = label + ": the replicated local player or command sink is unavailable.";
		return false;
	}

	/* 명령을 보내기 전에 앞선 플레이어 이동 응답 대기를 확인한다.
	   대기 중에 관문을 바꾸면 보스만 교체되고 플레이어는 이전 관문에
	   남을 수 있다. 여기서 거절해 이미 진행 중인 관문의
	   보스·HUD·플레이어를 유지한다. */
	if (Is_DebugGatePending() || m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		outStatus = m_strDebugGateStatus =
			label + ": the previous gate's player move is still awaiting the Server; wait for its reply.";
		return false;
	}

	if (0u == m_iNextDebugGateRequestSequence)
	{
		outStatus = m_strDebugGateStatus = label + ": gate request sequence is exhausted; restart the Client.";
		return false;
	}

	if (gateIndex == 7u)
	{
		bool_t ready = false;

		if (!Prepare_CardMazeResources(ready, outStatus))
		{
			m_strDebugGateStatus = label + ": " + outStatus;
			m_CardMazePreparation.reset();
			return false;
		}

		if (!ready)
		{
			m_bCardMazeGatePreparationPending = true;
			m_bCardMazeGatePreservePlayerPosition = preservePlayerPosition;
			m_iCardMazePreparationWorldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
			CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(true);
			m_strDebugGateStatus = outStatus;
			return true;
		}
	}

	if (!Debug_PrepareGateObjects(gateIndex, outStatus))
	{
		m_strDebugGateStatus = label + ": " + outStatus;
		return false;
	}

	const auto lightSource = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;

	m_pPendingGateMapLights.reset();
	m_PendingGateMapLightSource.reset();

	if ((gateIndex == 0u || gateIndex == 2u) &&
		(!lightSource ||
		 !Prepare_GateMapLights(lightSource->Get_Document(), gateIndex, m_pPendingGateMapLights, outStatus)))
	{
		Debug_CancelGateObjects();

		if (!lightSource)
		{
			outStatus = "Gate Area lighting is unavailable.";
		}

		m_strDebugGateStatus = label + ": " + outStatus;
		return false;
	}

	if (lightSource)
	{
		m_PendingGateMapLightSource = lightSource->Get_Document();
	}

	const uint32_t requestSequence = m_iNextDebugGateRequestSequence;

	if ((numeric_limits<uint32_t>::max)() == m_iNextDebugGateRequestSequence)
	{
		m_iNextDebugGateRequestSequence = 0u;
	}
	else
	{
		++m_iNextDebugGateRequestSequence;
	}

	/* 순서대로 제출한 명령마다 서버 결과는 별도로 온다. 성공 응답을
	   모두 확인해야 활성 관문과 HUD, 패턴 시험 대상을 확정한다. */
	if (!m_pWorldEntityCommandSink->Request_DespawnAllWorldEntities(requestSequence))
	{
		Debug_CancelGateObjects();
		m_pPendingGateMapLights.reset();
		m_PendingGateMapLightSource.reset();
		outStatus = m_strDebugGateStatus = label + ": despawn command was rejected.";
		return false;
	}

	CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(true);
	m_iActiveDebugGate = NO_ACTIVE_DEBUG_GATE;
	m_iPendingDebugGate = gateIndex;
	m_DebugGateApproval = {};
	m_PendingDebugGateApproval = {CNetworkManager::Get().Get_WorldInboundGeneration(), Get_KoukuRaidState().iRunEpoch};
	m_bDebugGatePreservesPlayerPosition = preservePlayerPosition;
	m_fDebugGatePendingSeconds = 0.f;
	m_bDebugGateFailed = false;
	m_DebugGatePendingPlacements.clear();
	size_t spawnRequests = 0u;

	for (const char_t* pPlacementId : gate.BossPlacementIds)
	{
		if (nullptr == pPlacementId)
		{
			continue;
		}

		uint64_t requestToken = 0u;

		if (!m_pWorldEntityCommandSink->Request_SpawnWorldEntity(pPlacementId, &requestToken))
		{
			m_bDebugGateFailed = true;
			outStatus = m_strDebugGateStatus = label + ": spawn command was rejected for " + pPlacementId;
			return false;
		}

		m_DebugGatePendingPlacements.emplace(pPlacementId, requestToken);
		++spawnRequests;
	}

	const bool_t teleportSubmitted = preservePlayerPosition || m_PlayerController.Request_DebugTeleportToPosition(
																   LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA,
																   gate.vPlayerPosition.x,
																   gate.vPlayerPosition.y,
																   gate.vPlayerPosition.z);

	m_bDebugGateFailed = !teleportSubmitted;
	char_t summary[256]{};

	sprintf_s(
		summary,
		": despawn + %zu spawn request(s) sent; player -> (%.2f, %.2f, %.2f) %s",
		spawnRequests,
		gate.vPlayerPosition.x,
		gate.vPlayerPosition.y,
		gate.vPlayerPosition.z,
		teleportSubmitted ? "submitted" : "not submitted");
	m_strDebugGateStatus =
		preservePlayerPosition
			? label + ": boss activation submitted; preserving Server-approved sequence arrival positions."
			: label + summary;

	if (!teleportSubmitted)
	{
		m_strDebugGateStatus += " (" + m_PlayerController.Get_DebugPlayerPlacementStatus() + ")";
	}

	outStatus = m_strDebugGateStatus;

	return teleportSubmitted;
}

// m_pWorldEntityCommandSink가 null인 경우 또는 0u 값이 m_iNextDebugGateRequestSequence와 같은 경우 false를 반환한다. m_pWorldEntityCommandSink->Request_DespawnAllWorldEntities에 requestSequence를 넘겨 요청을 제출한다.
bool_t CLevel_KoukuSaydonArena::Debug_DespawnArenaBosses(string& outStatus)
{
	if (Is_DebugGatePending() || m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		outStatus = m_strDebugGateStatus = "Wait for the pending gate request before despawning.";
		return false;
	}

	// 판단 1. m_pWorldEntityCommandSink의 멤버 Request_DespawnAllWorldEntities에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pWorldEntityCommandSink || 0u == m_iNextDebugGateRequestSequence)
	{
		outStatus = m_strDebugGateStatus = "Despawn requires the command sink and an available request sequence.";
		return false;
	}

	const uint32_t requestSequence = m_iNextDebugGateRequestSequence;

	if ((numeric_limits<uint32_t>::max)() == m_iNextDebugGateRequestSequence)
	{
		m_iNextDebugGateRequestSequence = 0u;
	}
	else
	{
		++m_iNextDebugGateRequestSequence;
	}

	if (!m_pWorldEntityCommandSink->Request_DespawnAllWorldEntities(requestSequence))
	{
		outStatus = m_strDebugGateStatus = "Despawn command was rejected.";
		return false;
	}

	CCombatHUDViewModel::Get().Clear_BossFocus();
	CKoukuSaydonPatternTestService::Get().Set_TargetBoss("", "");
	m_iActiveDebugGate = NO_ACTIVE_DEBUG_GATE;
	outStatus = m_strDebugGateStatus =
		"Despawn of Debug-activated arena bosses submitted; HUD focus and test target reset.";

	return true;
}

// true 값을 m_bDebugStartPending에 기록한다. 0.f 값을 m_fDebugGatePendingSeconds에 대응시켜 기록한다.
bool_t CLevel_KoukuSaydonArena::Debug_ReturnToStart(string& outStatus)
{
	// 판단 1. 이미 관문 전환이나 플레이어 배치가 진행 중이면 별도의 시작점 귀환을 요청하지 않는다. 같은 플레이어에 대한
	// 두 위치 명령이 겹치지 않게 한다.
	if (Is_DebugGatePending() || m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		outStatus = m_strDebugGateStatus = "Wait for the pending Server placement before returning to start.";
		return false;
	}

	if (!m_PlayerController.Request_DebugReturnToKoukuStart())
	{
		outStatus = m_strDebugGateStatus = m_PlayerController.Get_DebugPlayerPlacementStatus();
		return false;
	}

	m_bDebugStartPending = true;
	m_bDebugStartSucceeded = false;
	m_fDebugGatePendingSeconds = 0.f;
	CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(true);
	outStatus = m_strDebugGateStatus =
		"Waiting for Server reset of this arena's bosses and entry triggers; only your player returns to start.";

	return true;
}

void CLevel_KoukuSaydonArena::Debug_RetireGateActivation(const string& reason)
{
	// 시작 위치 요청은 서버가 응답할 때까지 Controller가 대기 상태로 보관한다.
	if (m_iPendingDebugGate == NO_ACTIVE_DEBUG_GATE)
	{
		return;
	}

	const string finalReason = reason;

	Debug_CancelGateObjects();
	m_pPendingGateMapLights.reset();
	m_PendingGateMapLightSource.reset();
	m_iPendingDebugGate = NO_ACTIVE_DEBUG_GATE;
	m_iActiveDebugGate = NO_ACTIVE_DEBUG_GATE;
	m_DebugGatePendingPlacements.clear();
	m_fDebugGatePendingSeconds = 0.f;
	m_bDebugGateFailed = true;
	m_bDebugGatePreservesPlayerPosition = false;
	m_strDebugGateStatus = finalReason;
	m_PlayerController.Retire_DebugPlayerPlacementRequest(finalReason);
	CCombatHUDViewModel::Get().Set_BossFocusArchetype("");
	CCombatHUDViewModel::Get().Set_BossHidden(true);
	CKoukuSaydonPatternTestService::Get().Set_TargetBoss("", "");
	CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(false);
}

// 호출 위치 · CLevel_KoukuSaydonArena::Try_Get_PatternWorldAppendPlacement
bool_t CLevel_KoukuSaydonArena::Is_DebugGateApprovedForServerPlay(const size_t gateIndex) const
{
	// 종료 뒤 남은 레이드 장면만으로 보스 스폰 승인을 확정할 수 없다. 새 레이드가 시작되면
	// 이전 보스의 최종 제거가 화면에 보이기 전이라도 기존 Debug 승인을 무효화한다.
	return gateIndex != NO_ACTIVE_DEBUG_GATE && m_iActiveDebugGate == gateIndex &&
		   m_DebugGateApproval.iWorldGeneration != 0u &&
		   m_DebugGateApproval.iWorldGeneration == CNetworkManager::Get().Get_WorldInboundGeneration() &&
		   m_DebugGateApproval.iRaidEpoch == Get_KoukuRaidState().iRunEpoch;
}

bool_t CLevel_KoukuSaydonArena::Try_Get_AuthoringPreviewPlacement(float3_t& outPosition, string& outStatus) const
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	// 판단 1. localCharacter의 멤버 Get_Transform에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == localCharacter)
	{
		outStatus = "Waiting for the replicated local player in the KoukuSaydon arena.";
		return false;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	if (nullptr == transform)
	{
		outStatus = "The replicated local player has no transform for preview placement.";
		return false;
	}

	const vector_t playerPosition = transform->Get_State(STATE::POSITION);
	float3_t position{};

	XMStoreFloat3(&position, playerPosition);

	// 판단 2. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		outStatus = "The replicated local player position is not finite.";
		return false;
	}

	vector_t screenRight = XMVectorSet(1.f, 0.f, 0.f, 0.f);

	// 판단 3. m_pCamera의 참조를 얻은 경우에만 멤버 Get_Component에 접근한다.
	if (nullptr != m_pCamera)
	{
		const shared_ptr<CTransform> cameraTransform =
			dynamic_pointer_cast<CTransform>(m_pCamera->Get_Component(g_strTransformComTag));

		// 판단 3-1. cameraTransform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
		if (nullptr != cameraTransform)
		{
			vector_t candidate = cameraTransform->Get_State(STATE::RIGHT);
			candidate = XMVectorSetW(XMVectorSetY(candidate, 0.f), 0.f);

			const f32_t lengthSquared = XMVectorGetX(XMVector3LengthSq(candidate));

			if (std::isfinite(lengthSquared) && lengthSquared > 0.000001f)
			{
				screenRight = XMVector3Normalize(candidate);
			}
		}
	}

	constexpr f32_t PREVIEW_OFFSET_METERS = 3.25f;

	for (const f32_t direction : array<f32_t, 2>{1.f, -1.f})
	{
		float3_t candidate{};

		XMStoreFloat3(&candidate, playerPosition + screenRight * (PREVIEW_OFFSET_METERS * direction));
		float3_t sampled{};

		if (localCharacter->Try_SampleTargetGround(candidate.x, candidate.z, sampled) && std::isfinite(sampled.x) &&
			std::isfinite(sampled.y) && std::isfinite(sampled.z))
		{
			outPosition = sampled;
			outStatus = direction > 0.f ? "replicated local player / camera-right / Navigation"
										: "replicated local player / camera-left / Navigation";
			return true;
		}
	}

	// 충돌을 끈 이 표시 경로에는 내비게이션이 선택 사항이다. 없으면 플레이어의 현재 높이를 유지한다.
	XMStoreFloat3(&outPosition, playerPosition + screenRight * PREVIEW_OFFSET_METERS);
	outStatus = "replicated local player / camera-right / unclamped";

	return true;
}

// candidate 값을 인자 outPosition에 기록한다. transform->Get_State에 STATE::POSITION를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Try_Get_AuthoringForwardPlacement(float3_t& outPosition, string& outStatus) const
{
	const auto character = m_Replication.Get_LocalCharacter();
	const auto transform = character ? character->Get_Transform() : nullptr;

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!transform)
	{
		outStatus = "WORLD placement requires the replicated local player.";
		return false;
	}

	const vector_t origin = transform->Get_State(STATE::POSITION);
	vector_t forward = XMVectorSetW(XMVectorSetY(transform->Get_State(STATE::LOOK), 0.f), 0.f);
	const float lengthSquared = XMVectorGetX(XMVector3LengthSq(forward));

	// 판단 2. lengthSquared가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(lengthSquared) || lengthSquared <= .000001f)
	{
		outStatus = "The local player has no finite horizontal facing for WORLD placement.";
		return false;
	}

	forward = XMVector3Normalize(forward);
	float3_t candidate;

	XMStoreFloat3(&candidate, origin + forward * 3.25f);

	if (!std::isfinite(candidate.x) || !std::isfinite(candidate.y) || !std::isfinite(candidate.z))
	{
		outStatus = "The local player's WORLD placement is not finite.";
		return false;
	}

	float3_t sampled;

	if (character->Try_SampleTargetGround(candidate.x, candidate.z, sampled) && std::isfinite(sampled.x) &&
		std::isfinite(sampled.y) && std::isfinite(sampled.z))
	{
		candidate = sampled;
	}

	outPosition = candidate;
	outStatus = "Placed ahead of the current player; the saved world position remains fixed.";

	return true;
}

// Workbench 신규 World Append가 호출한다. Play Pattern은 이후 대상 전장으로 이동하므로,
// 아직 그 전장에 없는 캐릭터 앞을 저장하면 독립 WORLD만 이전 위치에 남는다.
// 같은 승인 전장에서는 기존 저작 위치 정책을 보존하고, 그 외에는 해당 보스의 저작 spawn을 사용한다.
// 읽기 전용 위치 계산이며 명령/모델 생성 없이 끝난다. 검증 실패는 outPosition과 기존 draft를 보존한다.
// 직접 호출 · CActionWorkbenchSessions::Resolve_PatternPlacement(ActionWorkbenchSessions.cpp)
bool_t CLevel_KoukuSaydonArena::Try_Get_PatternWorldAppendPlacement(
	const string_view gateId, const string_view targetBossPlacementId, float3_t& outPosition, string& outStatus) const
{
	const auto actor = CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(targetBossPlacementId);
	const size_t gateIndex = gateId == "GATE1"   ? 0u
							 : gateId == "GATE2" ? 1u
							 : gateId == "GATE3" ? 2u
							 : gateId == "BINGO" ? 8u
												 : NO_ACTIVE_DEBUG_GATE;

	if (gateIndex == NO_ACTIVE_DEBUG_GATE || actor.empty() ||
		CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(gateId, actor) != targetBossPlacementId)
	{
		outStatus = "WORLD Append requires the selected Pattern's valid Gate and Boss target.";
		return false;
	}

	const auto& raid = Get_KoukuRaidState();
	const bool sameRaidGate = raid.iRunEpoch && m_iServerRaidGatePresentationEpoch == raid.iRunEpoch &&
							  m_iActiveDebugGate == gateIndex && raid.strGateId == gateId;
	const auto character = m_Replication.Get_LocalCharacter();
	const auto transform = character ? character->Get_Transform() : nullptr;
	float3_t playerPosition{};

	if (transform)
	{
		XMStoreFloat3(&playerPosition, transform->Get_State(STATE::POSITION));
	}

	// 승인 이력만으로 현재 위치를 판단하지 않는다. 시작 발판/3관문 대기 발판으로 돌아온 경우도 대상 전장에 새로 배치한다.
	const bool playerInReadyArea =
		!transform || !std::isfinite(playerPosition.x) || !std::isfinite(playerPosition.y) ||
		!std::isfinite(playerPosition.z) ||
		LostArk::Shared::Is_KoukuArenaStartArea(playerPosition.x, playerPosition.y, playerPosition.z) ||
		LostArk::Shared::Is_KoukuGate3EntryTerrace(playerPosition.x, playerPosition.y, playerPosition.z);

	if (!Is_DebugGatePending() && !playerInReadyArea && (Is_DebugGateApprovedForServerPlay(gateIndex) || sameRaidGate))
	{
		return Try_Get_AuthoringForwardPlacement(outPosition, outStatus);
	}

	CWorldGameplayDocument world;

	if (!world.Load(
			CProjectDataRoot::Resolve(
				std::filesystem::path("Worlds") / string(KOUKUSAYDON_AREA_ID) / "Gameplay.world.json"),
			string(KOUKUSAYDON_AREA_ID),
			outStatus))
	{
		return false;
	}

	const auto* placement = world.Find(string(targetBossPlacementId));

	// 판단 1. placement의 멤버 yawDegrees에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!placement || placement->eKind != WORLD_PLACEMENT_KIND::BOSS ||
		placement->archetypeId != CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(targetBossPlacementId))
	{
		outStatus = "WORLD Append target Boss has no matching authored spawn.";
		return false;
	}

	// 좌표는 m, yaw는 degree다. 기존 World Append와 같은 3.25m 간격을 보스의 수평 전방에 적용한다.
	const auto forward = XMVector3TransformNormal(
		XMVectorSet(0.f, 0.f, 3.25f, 0.f),
		XMMatrixRotationY(XMConvertToRadians(placement->yawDegrees)));
	float3_t candidate;

	XMStoreFloat3(&candidate, XMLoadFloat3(&placement->position) + forward);

	// 판단 2. candidate.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(candidate.x) || !std::isfinite(candidate.y) || !std::isfinite(candidate.z))
	{
		outStatus = "WORLD Append target Boss placement is not finite.";
		return false;
	}

	outPosition = candidate;
	outStatus = "Placed ahead of the selected Pattern's authored Boss spawn in " + string(gateId) + ".";

	return true;
}

// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_ServerState(RaidArenaControls.cpp)
// 0u 값이 requestSequence와 같은 경우 또는 placementId가 비어 있는 경우 false를 반환한다. 입력 requestSequence와 placementId를 m_pWorldEntityCommandSink->Request_StageTeleport에 전달한다.
bool_t CLevel_KoukuSaydonArena::Request_StageTeleport(
	const uint32_t requestSequence, const string_view placementId, string& outStatus)
{
	if (0u == requestSequence || placementId.empty())
	{
		outStatus = "KoukuSaydon stage teleport request identity is invalid.";
		return false;
	}

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_StageMarkerPlacementIds.empty())
	{
		outStatus = "KoukuSaydon StageMarkers are not authored; teleport is isolated.";
		return false;
	}

	if (!m_StageMarkerPlacementIds.contains(string(placementId)))
	{
		outStatus = "KoukuSaydon stage marker placement ID is not authored.";
		return false;
	}

	if (nullptr == m_pWorldEntityCommandSink ||
		!m_pWorldEntityCommandSink->Request_StageTeleport(requestSequence, placementId))
	{
		outStatus = "KoukuSaydon stage teleport command was rejected.";
		return false;
	}

	outStatus = "KoukuSaydon stage teleport command submitted.";

	return true;
}

// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "worldId", "areaId"도 각 필드 형식에 맞춰 읽는다.
bool_t CLevel_KoukuSaydonArena::Load_StageMarkers(string& outStatus)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Level.Kouku.StageMarkers.Load");
	const std::filesystem::path path = Find_StageMarkerDocument();
	error_code fileError;
	const std::uintmax_t fileBytes = std::filesystem::file_size(path, fileError);

	if (path.empty() || fileError || 0u == fileBytes || fileBytes > 256u * 1024u)
	{
		outStatus = "KoukuSaydon StageMarkers document is missing or exceeds 256 KiB.";
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = "KoukuSaydon StageMarkers document could not be opened.";
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	if (input.bad() || text.size() != fileBytes)
	{
		outStatus = "KoukuSaydon StageMarkers document could not be read completely.";
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 256u * 1024u;
	limits.iMaximumDepth = 12u;
	limits.iMaximumValues = 4096u;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError, limits) ||
		!Has_ExactProperties(
			root,
			{"schema", "formatVersion", "worldId", "areaId", "revision", "semanticStatus", "stages"}))
	{
		outStatus = "KoukuSaydon StageMarkers root is invalid: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* world = Required(root, "worldId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* area = Required(root, "areaId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* revision = Required(root, "revision", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* semanticStatus = Required(root, "semanticStatus", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* stages = Required(root, "stages", DATA_JSON_TYPE::ARRAY);

	// 예외 1. StageMarkers 스키마와 버전 1, 쿠크 아레나 월드·Area를 먼저 확인한다. 없거나 다른 값이면 뒤
	// 필드를 읽지 않는다.
	// 예외 2. 리비전은 1 이상의 유한한 정수, 의미 상태는 지정 값, 단계는 1~64개여야 한다. 맞지 않으면 마커 문서를
	// 열지 않는다.
	if (nullptr == schema || STAGE_MARKER_SCHEMA != schema->Get_String() || nullptr == version ||
		version->Get_Number() != 1.0 || nullptr == world || world->Get_String() != "KOUKUSAYDON_ARENA" ||
		nullptr == area || KOUKUSAYDON_AREA_ID != area->Get_String() || nullptr == revision ||
		!std::isfinite(revision->Get_Number()) || revision->Get_Number() < 1.0 ||
		std::floor(revision->Get_Number()) != revision->Get_Number() || nullptr == semanticStatus ||
		STAGE_SEMANTIC_STATUS != semanticStatus->Get_String() || nullptr == stages || stages->Get_Array().empty() ||
		stages->Get_Array().size() > 64u)
	{
		outStatus = "KoukuSaydon StageMarkers header is invalid.";
		return false;
	}

	vector<KOUKU_STAGE_MARKER> stagedMarkers;
	unordered_set<string> stagedIds;
	unordered_set<string> stagedPlacementIds;
	stagedMarkers.reserve(stages->Get_Array().size());

	// 판단 2. stagedMarkers에 넣을 값은 stages->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& value : stages->Get_Array())
	{
		if (!Has_ExactProperties(value, {"stageId", "placementId", "displayNameKo", "sourceLevelId"}))
		{
			outStatus = "KoukuSaydon StageMarkers stage has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* stageId = Required(value, "stageId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* placementId = Required(value, "placementId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* displayName = Required(value, "displayNameKo", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* sourceLevelId = Required(value, "sourceLevelId", DATA_JSON_TYPE::STRING);

		// 판단 2-1. stagedIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == stageId || nullptr == placementId || nullptr == displayName || nullptr == sourceLevelId ||
			!Is_StableId(stageId->Get_String()) || !stageId->Get_String().starts_with("stage.kouku.") ||
			stageId->Get_String() != placementId->Get_String() || !Is_DisplayText(displayName->Get_String()) ||
			!Is_StableId(sourceLevelId->Get_String()) || !stagedIds.emplace(stageId->Get_String()).second ||
			!stagedPlacementIds.emplace(placementId->Get_String()).second)
		{
			outStatus = "KoukuSaydon StageMarkers stage identity or evidence is invalid.";
			return false;
		}

		stagedMarkers.push_back(
			{stageId->Get_String(), placementId->Get_String(), displayName->Get_String(), sourceLevelId->Get_String()});
	}

	m_StageMarkers = std::move(stagedMarkers);
	m_StageMarkerPlacementIds = std::move(stagedPlacementIds);
	outStatus = "KoukuSaydon StageMarkers loaded.";

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_RaidProgress
void CLevel_KoukuSaydonArena::Update_RaidClear(const f32_t fTimeDelta)
{
	const f32_t fPrevious = m_fRaidClearElapsedSeconds;

	m_fRaidClearElapsedSeconds += fTimeDelta;

	const f32_t fFrame = m_fRaidClearElapsedSeconds * CLEAR_FPS;
	const f32_t endFrame = m_bRaidClearShowMvp ? CLEAR_END_FRAME : ENCORE_CLEAR_END_FRAME;
	const bool_t isShowing = fFrame < endFrame;

	if (0.f == fPrevious)
	{
		m_pRaidClearView->Set_SlotVisible("RaidClear_Kouku_Frame", true);
		m_pRaidClearView->Play_KeyframeAnimation("RaidClear_Kouku_Frame", "intro");
	}

	/* epicgatecommonclear.gfx에는 내장 오디오가 없어 호스트가
	화면 섬광 시점에 큐를 재생한다. 아래 문서 종료 처리와 같이 프레임이 해당
	시각을 지날 때 판정한다. */
	// 판단 1. 플래시와 MVP 전환은 이전 프레임과 현재 프레임 사이에서 기준 프레임을 통과할 때 한 번만 실행한다. 완료
	// 상태로 남아 있는 동안 소리가 반복되지 않는다.
	if (fPrevious * CLEAR_FPS < CLEAR_FLASH_IN_FRAME && fFrame >= CLEAR_FLASH_IN_FRAME)
	{
		const std::filesystem::path SoundPath = CRuntimeAssetRoot::Resolve(CLEAR_CUE);

		if (!SoundPath.empty())
		{
			CGameInstance::Get().Play_Sound(SoundPath.wstring(), 1.f);
		}
	}

	m_pRaidClearView->Set_SlotVisible("RaidClear_Kouku_Frame", isShowing);
	/* 실제 캡션은 텍스트 패스가 그리므로 이 슬롯은 저작용 위치 표식으로만 사용한다. */
	m_pRaidClearView->Set_SlotVisible("RaidClear_Kouku_TitleTextBox", false);
	m_pRaidClearView->Update(fTimeDelta);

	/* 빛이 먼저 나타나고 그 위에 문장이 자리잡은 뒤 캡션이 나타난다. */
	HUD_RAIDCLEAR_TEXT_RECTS TextRects;
	TextRects.isValid = isShowing && fFrame >= CLEAR_CAPTION_IN_FRAME &&
						m_pRaidClearView->Get_SlotRect(
							"RaidClear_Kouku_TitleTextBox",
							TextRects.fTitleX,
							TextRects.fTitleY,
							TextRects.fTitleWidth,
							TextRects.fTitleHeight);
	CCombatHUDViewModel::Get().Set_RaidClearTextRects(TextRects);

	/* callbackFrameActionEnd에서 문서는 마지막 프레임에 자신을 숨기고
	   다음 화면으로 제어를 넘긴다. */
	if (fPrevious * CLEAR_FPS < endFrame && fFrame >= endFrame)
	{
		m_pRaidClearView->Set_AllSlotsVisible(false);

		if (m_bRaidClearShowMvp)
		{
			Show_MvpResult(false);
		}
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_RaidClear
void CLevel_KoukuSaydonArena::Show_MvpResult(const bool_t bReplayLast)
{
	if (nullptr == m_pMvpResultView)
	{
		return;
	}

	// 판단 1. 이번 클리어와 일치하는 결과인지 확인한 뒤 새 MVP 결과 또는 사용자가 다시 보기로 고른 결과만 무대
	// 슬롯에 배치한다.
	for (weak_ptr<CCharacter>& pStaged : m_MvpStageCharacters)
	{
		pStaged.reset();
	}

	const bool_t matchesClear =
		!m_iPendingRaidMvpGate || (m_RaidMvpResult.eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA &&
								   m_RaidMvpResult.iGate == m_iPendingRaidMvpGate);

	if (m_bHasRaidMvpResult && matchesClear && (m_bRaidMvpResultFresh || bReplayLast))
	{
		vector<LostArk::Shared::PLAYER_ID> StagePlayerIds;
		const MVP_RESULT_DATA Data = CMvpAwardCatalog::Get().Build_ServerPage(
			KOUKU_RAID_GROUP_ID,
			KOUKU_DIFFICULTY_ID,
			MVP_PARTY_SIZE,
			m_RaidMvpResult,
			StagePlayerIds);

		vector<REPLICATED_PLAYER_VIEW> Players;

		m_Replication.Collect_PlayerViews(Players);

		for (size_t iSlot = 0; iSlot < StagePlayerIds.size() && iSlot < 4u; ++iSlot)
		{
			for (const REPLICATED_PLAYER_VIEW& Player : Players)
			{
				if (Player.iPlayerId == StagePlayerIds[iSlot])
				{
					m_MvpStageCharacters[iSlot] = Player.pCharacter;
					break;
				}
			}
		}

		m_bRaidMvpResultFresh = false;
		m_iPendingRaidMvpGate = 0u;
		m_pMvpResultView->Show(Data);
		return;
	}

	// 서버가 클리어를 알리면 같은 클리어의 시상 패킷을 기다린다. 늦게 도착한 결과도 처리한다.
	if (m_iPendingRaidMvpGate)
	{
		return;
	}
#ifdef _DEBUG
	m_MvpStageCharacters[0] = m_Replication.Get_LocalCharacter();
	m_pMvpResultView->Show(Build_MvpResultPreviewData(Current_GateNumber()));
#endif
}

void CLevel_KoukuSaydonArena::Update_Gate3EntryAura()
{
	const auto& raid = Get_KoukuRaidState();
	const auto epoch = Is_ServerRaidActive() ? raid.iRunEpoch : 0u;
	vector<REPLICATED_PLAYER_VIEW> players;

	m_Replication.Collect_PlayerViews(players);
	vector<NET_ENTITY_ID> participants;

	if (Is_ServerRaidActive())
	{
		auto playerIds = raid.ParticipantPlayerIds;
		const auto owner = std::find(playerIds.begin(), playerIds.end(), raid.iOwnerPlayerId);

		if (owner != playerIds.end())
		{
			std::rotate(playerIds.begin(), owner, owner + 1);

			// 판단 1. playerIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
			for (const auto id : playerIds)
			{
				const auto player = std::find_if(
					players.begin(),
					players.end(),
					[&](const auto& view)
					{
						return view.iPlayerId == id;
					});

				participants.push_back(player != players.end() ? player->iNetEntityId : INVALID_NET_ENTITY_ID);
			}
		}
	}
	else
	{
		// 판단 2. participants에 넣을 값은 m_Replication.Get_PartyRoster().Members의 각 항목에서 가져온다.
		for (const auto& member : m_Replication.Get_PartyRoster().Members)
		{
			participants.push_back(member.iNetEntityId);
		}

		if (participants.empty())
		{
			participants.push_back(CNetworkManager::Get().Get_LocalEntityId());
		}
	}

	if (epoch != m_iGate3AuraRunEpoch || participants != m_Gate3AuraParticipants)
	{
		m_iGate3AuraRunEpoch = epoch;
		m_Gate3AuraParticipants = participants;
		m_bGate3AuraOccupied = false;
	}

	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> snapshots;

	m_Replication.Collect_KoukuPresentationViews(bosses, snapshots);
	bool_t occupied = !participants.empty() && participants.size() <= 4u;

	for (size_t i = 0u; occupied && i < participants.size(); ++i)
	{
		const auto player = std::find_if(
			snapshots.begin(),
			snapshots.end(),
			[&](const auto& view)
			{
				return view.Snapshot.iNetEntityId == participants[i];
			});

		// 판단 3. snapshots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 occupied에 false 값을 저장한다.
		if (player == snapshots.end())
		{
			occupied = false;
			break;
		}

		const auto& state = player->Snapshot;
		occupied = state.eControlKind == PLAYER_CONTROL_KIND::HUMAN && state.iCurrentHp > 0u &&
				   state.eAction != PLAYER_ACTION_STATE::DEAD && state.eAction != PLAYER_ACTION_STATE::FALLING &&
				   state.eAction != PLAYER_ACTION_STATE::TRIGGER_MOVE;

		if (i == 0u)
		{
			occupied = occupied && Is_KoukuGate3EntryAura(state.fPositionX, state.fPositionY, state.fPositionZ);
		}
	}

	if (!occupied)
	{
		m_bGate3AuraOccupied = false;
		m_fGate3AuraSecondsLeft = 10.f;
		return;
	}

	const auto tick = m_Replication.Get_LastServerTick();

	if (!m_bGate3AuraOccupied)
	{
		m_iGate3AuraStartTick = tick;
	}

	m_bGate3AuraOccupied = true;

	// 300틱 대기와 투표 없는 입장 확정은 서버가 소유한다. 이곳에서는 진행 상황만 표시한다.
	const auto elapsed = tick - m_iGate3AuraStartTick;

	if (elapsed > 0x7fffffffu)
	{
		m_iGate3AuraStartTick = tick;
		m_fGate3AuraSecondsLeft = 10.f;
		return;
	}

	m_fGate3AuraSecondsLeft = (std::max)(0.f, 10.f - static_cast<float>(elapsed) / 30.f);
}

void CLevel_KoukuSaydonArena::Submit_Gate3Auras()
{
	if (!Is_AtGate3EntryTerrace() || Is_CinematicPresentationActive())
	{
		Clear_Gate3Auras();
		return;
	}

	const char* assets[] = {
		m_bGate3AuraOccupied ? "effect.world.entry_aura.active" : "effect.world.entry_aura",
		"effect.world.respawn_aura"};
	const float3_t positions[] = {{-22.20617676f, 25.59f, 954.59429688f}, {-11.9999292f, 25.59f, 964.54328125f}};
	const float rotations[] = {-67.5f, -22.5f};

	for (size_t i = 0; i < m_Gate3AuraHandles.size(); ++i)
	{
		if (m_Gate3AuraAttempted[i] == assets[i])
		{
			continue;
		}

		m_Gate3AuraAttempted[i] = assets[i];
		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
		desc.iLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
		desc.strPlacementId = i == 0 ? "kouku.gate3.entry_aura" : "kouku.gate3.respawn_aura";
		desc.strEffectAssetId = assets[i];
		desc.bOwnerSustainedSourceLoops = true;
		XMStoreFloat4x4(
			&desc.RootWorld,
			XMMatrixRotationY(XMConvertToRadians(rotations[i])) *
				XMMatrixTranslation(positions[i].x, positions[i].y, positions[i].z));
		EFFECT_WORLD_ROOT_HANDLE staged;
		string status;

		if (!CEffectPresentationService::Spawn_LevelPlacement(desc, staged, status))
		{
			m_strGate3AuraFailure = status;
			OutputDebugStringA(("[Gate3Aura] " + desc.strEffectAssetId + ": " + status + "\n").c_str());
			continue;
		}

		CEffectPresentationService::Commit_PendingWorldRootSpawns({staged});

		// 판단 1. 좌표 성분에서 이동 행렬을 만든다. 계산 입력은 positions[i].x, positions[i].y,
		// positions[i].z이다. CEffectPresentationService::Stop_WorldRoot에
		// staged를 전달해 월드 고정 이펙트를 중지한다.
		if (!CEffectPresentationService::Update_WorldRoot(staged, desc.RootWorld))
		{
			m_strGate3AuraFailure = CEffectPresentationService::Get_Status();
			CEffectPresentationService::Stop_WorldRoot(staged);
			OutputDebugStringA(
				("[Gate3Aura] Activation failed; previous aura preserved: " + m_strGate3AuraFailure + "\n").c_str());
			continue;
		}

		CEffectPresentationService::Stop_WorldRoot(m_Gate3AuraHandles[i]);
		m_Gate3AuraHandles[i] = staged;
	}
}

// m_strGate3AuraFailure에 보관한 항목을 비운다. m_Gate3AuraAttempted를 {}로 되돌린다.
void CLevel_KoukuSaydonArena::Clear_Gate3Auras()
{
	for (auto& handle : m_Gate3AuraHandles)
	{
		CEffectPresentationService::Stop_WorldRoot(handle);
		handle = {};
	}

	m_Gate3AuraAttempted = {};
	m_strGate3AuraFailure.clear();
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_RaidProgress
void CLevel_KoukuSaydonArena::Update_GateProgress(const f32_t fTimeDelta)
{
	S2C_GATE_PROGRESS_STATE State{};

	while (nullptr != m_pPlayerCommandSink && m_pPlayerCommandSink->Consume_GateProgressState(State))
	{
		Apply_GateProgressState(State);
	}

	S2C_RAID_MVP_RESULT MvpResult{};

	while (nullptr != m_pPlayerCommandSink && m_pPlayerCommandSink->Consume_RaidMvpResult(MvpResult))
	{
		m_RaidMvpResult = std::move(MvpResult);
		m_bHasRaidMvpResult = true;
		m_bRaidMvpResultFresh = true;
	}

	if (m_iPendingRaidMvpGate && m_bRaidClearShowMvp && m_fRaidClearElapsedSeconds * CLEAR_FPS >= CLEAR_END_FRAME)
	{
		Show_MvpResult(false);
	}

	// 연출·클리어 표시·MVP가 입력을 소유하면 투표를 미루고, 중간 합류자는 결과만 본다.
	const bool_t canInteract = Can_InteractGateProgress();

	if (!canInteract || (!Is_GateVotePromptOpen() && !Is_LocalRaidLeader()))
	{
		m_GateProgressView.Close_Prompt();
	}

	const bool_t bMvpVisible = nullptr != m_pMvpResultView && m_pMvpResultView->Is_Visible();
	const bool_t bVoteOpen = 0u != m_GateProgress.iProposalId && !m_GateProgress.bClosed &&
							 m_GateProgress.eKind != GATE_PROGRESS_KIND::ENTER_GATE3;

	if (canInteract && bVoteOpen && !m_bGateVoteAnswered &&
		CRaidGateProgressView::PROMPT::NONE == m_GateProgressView.Get_Prompt() &&
		m_GateProgress.iProposerNetEntityId != CNetworkManager::Get().Get_LocalEntityId())
	{
		m_GateProgressView.Open_Prompt(
			Gate_VotePrompt(m_GateProgress.eKind),
			Find_PlayerNickname(m_GateProgress.iProposerNetEntityId));
	}

	// 2관 MVP 창이 닫히는 경계에서 파티장이 관문 진행을 한 번 제안한다.
	// 다른 참가자의 동의는 서버 관문 투표 응답으로 받는다.
	if (m_bMvpWasVisible && !bMvpVisible && canInteract && !bVoteOpen && m_GateProgress.iCurrentGate == 2u &&
		(m_GateProgress.iClearedMask & 2u) && Is_LocalRaidLeader() && nullptr != m_pPlayerCommandSink)
	{
		(void)m_pPlayerCommandSink->Request_GateProgressPropose(
			m_iNextGateRequestSequence++,
			GATE_PROGRESS_KIND::ADVANCE);
	}

	m_bMvpWasVisible = bMvpVisible;

	// 전투 중 재시작·관문 진행은 파티장에게, 마지막 개인 퇴장은 각 참가자에게 표시한다. 투표·MVP 중에는 새 제안을 열지 않는다.
	// 판단 1. 아직 열린 관문이 없는 방에서 재시작을 누르면 서버의 RESTART 기준과 같이 1관부터 연다.
	const uint8_t iShownGate = (std::max<uint8_t>)(m_GateProgress.iCurrentGate, 1u);
	const uint8_t iShownCount = (std::max<uint8_t>)(m_GateProgress.iGateCount, KOUKU_GATE_COUNT);
	const bool_t bCleared = 0u != (m_GateProgress.iClearedMask & (1u << (iShownGate - 1u)));
	CRaidGateProgressView::BUTTON eButton = CRaidGateProgressView::BUTTON::RESTART;

	if (bCleared)
	{
		eButton =
			iShownGate < iShownCount ? CRaidGateProgressView::BUTTON::PROGRESS : CRaidGateProgressView::BUTTON::EXIT;
	}

	if (bCleared && iShownGate == 3u && iShownCount > 3u)
	{
		eButton = CRaidGateProgressView::BUTTON::NONE;
	}

	// 3관 대기 갑판에서는 퇴장 투표를 표시한다. 다음 전투 입장은 파티원이 입장 오라에 모여 요청한다.
	const bool_t bAtGate3Deck = eButton != CRaidGateProgressView::BUTTON::NONE &&
								(Get_KoukuRaidState().ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY ||
								 (!Is_ServerRaidActive() && Is_AtGate3EntryTerrace()));

	if (bAtGate3Deck)
	{
		eButton = CRaidGateProgressView::BUTTON::LEAVE;
	}

	const bool_t canPropose = canInteract && Is_LocalRaidLeader() && !bVoteOpen;

	// 마지막 퇴장은 베른으로 가는 개인 이동이므로 참가자마다 누를 수 있다.
	const bool_t canExit = canInteract && !bVoteOpen;

	if (bAtGate3Deck && canInteract)
	{
		Update_Gate3EntryAura();
	}
	else if (m_bGate3AuraOccupied)
	{
		m_bGate3AuraOccupied = false;
		m_fGate3AuraSecondsLeft = 10.f;
	}

	m_GateProgressView.Set_Button(eButton, CRaidGateProgressView::BUTTON::EXIT == eButton ? canExit : canPropose);
	// 빙고는 표시되는 관문 셋을 완료한 뒤의 앙코르다.
	m_GateProgressView.Set_Progress(
		iShownGate,
		iShownGate > 3u ? static_cast<uint8_t>(m_GateProgress.iClearedMask | 0x7u) : m_GateProgress.iClearedMask);

	const CRaidGateProgressView::INTENT eIntent = m_GateProgressView.Update(fTimeDelta);

	if (nullptr == m_pPlayerCommandSink || !canInteract)
	{
		return;
	}

	switch (eIntent)
	{
	case CRaidGateProgressView::INTENT::PROPOSE_ADVANCE:
		if (!canPropose)
		{
			break;
		}
		(void)m_pPlayerCommandSink->Request_GateProgressPropose(
			m_iNextGateRequestSequence++,
			GATE_PROGRESS_KIND::ADVANCE);
		break;
	case CRaidGateProgressView::INTENT::PROPOSE_RESTART:
		if (!canPropose)
		{
			break;
		}
		(void)m_pPlayerCommandSink->Request_GateProgressPropose(
			m_iNextGateRequestSequence++,
			GATE_PROGRESS_KIND::RESTART);
		break;
	case CRaidGateProgressView::INTENT::PROPOSE_EXIT:
		if (!canPropose)
		{
			break;
		}
		(void)m_pPlayerCommandSink->Request_GateProgressPropose(m_iNextGateRequestSequence++, GATE_PROGRESS_KIND::EXIT);
		break;
	case CRaidGateProgressView::INTENT::EXIT:
		if (!canExit)
		{
			break;
		}
		(void)m_pPlayerCommandSink->Request_ReturnToBern(m_iNextGateRequestSequence++);
		break;
	case CRaidGateProgressView::INTENT::ACCEPT:
	case CRaidGateProgressView::INTENT::DECLINE:
		if (!bVoteOpen || m_bGateVoteAnswered ||
			m_GateProgress.iProposerNetEntityId == CNetworkManager::Get().Get_LocalEntityId())
		{
			break;
		}
		m_bGateVoteAnswered = true;
		(void)m_pPlayerCommandSink->Request_GateProgressRespond(
			m_iNextGateRequestSequence++,
			m_GateProgress.iProposalId,
			CRaidGateProgressView::INTENT::ACCEPT == eIntent);
		break;
	default:
		break;
	}
}

void CLevel_KoukuSaydonArena::Apply_GateProgressState(const LostArk::Shared::S2C_GATE_PROGRESS_STATE& State)
{
	const S2C_GATE_PROGRESS_STATE Previous = m_GateProgress;
	const bool_t bHadState = m_bGateProgressKnown;

	m_GateProgress = State;
	m_bGateProgressKnown = true;

	if (Previous.iProposalId != State.iProposalId)
	{
		m_bGateVoteAnswered = false;
	}

	/* 서버가 실제 관문을 바꿨거나, 재시작 투표로 같은 관문을 다시 올렸으면 해당
	   관문의 표현을 적용한다. */
	const bool_t bRestarted =
		State.bClosed && GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED == State.eResult &&
		(GATE_PROGRESS_KIND::RESTART == State.eKind || GATE_PROGRESS_KIND::ENTER_GATE3 == State.eKind);

	if (0u != State.iCurrentGate && (!bHadState || Previous.iCurrentGate != State.iCurrentGate || bRestarted))
	{
		const bool_t bClearedNow = 0u != (State.iClearedMask & (1u << (State.iCurrentGate - 1u)));

		if (!bClearedNow)
		{
			m_GateProgressView.Close_Prompt();

			// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Hide에 접근한다.
			if (nullptr != m_pMvpResultView)
			{
				m_pMvpResultView->Hide();
			}

			m_fRaidClearElapsedSeconds = -1.f;
			m_iPendingRaidMvpGate = 0u;

			if (nullptr != m_pRaidClearView)
			{
				m_pRaidClearView->Set_AllSlotsVisible(false);
			}

			m_bGateVoteAnswered = false;
			Apply_ServerGate(static_cast<size_t>(State.iCurrentGate - 1u));
		}
	}

	/* 이 관문이 새로 클리어되면 Update_RaidClear가 클리어 표시 뒤에 시상 화면을 연다. */
	if (0u != State.iCurrentGate)
	{
		const uint8_t iBit = static_cast<uint8_t>(1u << (State.iCurrentGate - 1u));
		const bool_t bWasCleared =
			bHadState && Previous.iCurrentGate == State.iCurrentGate && 0u != (Previous.iClearedMask & iBit);

		if (0u != (State.iClearedMask & iBit) && !bWasCleared)
		{
			if (nullptr != m_pMvpResultView)
			{
				m_pMvpResultView->Hide();
			}

			m_bGateVoteAnswered = false;
			Trigger_RaidClear();
			m_bRaidClearShowMvp = !(State.iCurrentGate == 3u && State.iGateCount > 3u);
			m_iPendingRaidMvpGate = m_bRaidClearShowMvp ? State.iCurrentGate : 0u;
		}
	}

	/* 투표 제안자는 기다리고 다른 파티원에게는 수락·거절 안내를 한 번씩 표시한다. */
	if (0u != State.iProposalId && !State.bClosed)
	{
		const bool_t bMine = State.iProposerNetEntityId == CNetworkManager::Get().Get_LocalEntityId();

		if (GATE_PROGRESS_KIND::ENTER_GATE3 == State.eKind || bMine || !Can_InteractGateProgress())
		{
			if (Is_GateVotePromptOpen())
			{
				m_GateProgressView.Close_Prompt();
			}
		}
		else if (!m_bGateVoteAnswered && !Is_GateVotePromptOpen())
		{
			m_GateProgressView.Open_Prompt(
				Gate_VotePrompt(State.eKind),
				Find_PlayerNickname(State.iProposerNetEntityId));
		}
	}

	if (State.bClosed)
	{
		m_GateProgressView.Close_Prompt();
		m_bGateVoteAnswered = false;

		if (GATE_PROGRESS_KIND::ENTER_GATE3 == State.eKind && GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED != State.eResult)
		{
			m_GateProgressView.Show_Notice(
				L"\uC785\uC7A5\uD560 \uC218 \uC5C6\uC2B5\uB2C8\uB2E4. \uC9D1\uACB0 \uC9C0\uC810\uC5D0\uC11C \uB098\uAC14\uB2E4\uAC00 \uB2E4\uC2DC \uB4E4\uC5B4\uC640 \uC8FC\uC138\uC694.",
				4.f);
		}
		else if (GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED != State.eResult)
		{
			/* sys.commander.progress_vote_fail_dialog_desc */
			const wstring_t strOutcome =
				GATE_PROGRESS_KIND::EXIT == State.eKind
					? L"\xB098\xAC00\xAE30\xAC00 \xCDE8\xC18C\xB418\xC5C8\xC2B5\xB2C8\xB2E4."
					: L"\xB2E4\xC74C \xAD00\xBB38 \xC785\xC7A5\xC774 \xCDE8\xC18C\xB418\xC5C8\xC2B5\xB2C8\xB2E4.";

			m_GateProgressView.Show_Notice(
				wstring_t(
					L"\xD22C\xD45C\xC5D0 \xC751\xB2F5\xD558\xC9C0 \xC54A\xC558\xAC70\xB098 \xAC70\xC808\xD55C \xC778\xC6D0\xC774 \xC788\xC5B4 ") +
					strOutcome,
				4.f);
		}
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Apply_GateProgressState
void CLevel_KoukuSaydonArena::Apply_ServerGate(const size_t serverGateIndex)
{
	// 판단 1. 레이드 연출과 관문 진행 메시지는 같은 방을 사용한다. 시네마틱이
	// 끝난 뒤 레이드 시계만 다음 장면 적용 시점을 결정한다.
	if (serverGateIndex >= 4u || Is_ServerRaidActive())
	{
		return;
	}

	size_t gateIndex = serverGateIndex;

	if (serverGateIndex == 3u)
	{
		const auto& gates = Get_DebugGates();
		const auto bingo = std::find_if(
			gates.begin(),
			gates.end(),
			[](const auto& gate)
			{
				return gate.pTestPlacementId && string_view(gate.pTestPlacementId) == "boss.koukusaydon.bingo.saydon";
			});

		if (bingo == gates.end())
		{
			return;
		}

		gateIndex = static_cast<size_t>(std::distance(gates.begin(), bingo));
	}

	// 판단 2. 준비 중 받은 progress가 같은 gate의 staged presentation을 먼저 commit하지 않게 한다.
	if (m_iPendingDebugGate == gateIndex)
	{
		return;
	}

	string status;

	if (!Commit_GatePresentation(gateIndex, status))
	{
		m_strDebugGateStatus = "Server gate presentation failed: " + status;
		OutputDebugStringA((m_strDebugGateStatus + "\n").c_str());
		return;
	}

	m_iServerRaidGatePresentationEpoch = 0u;
}

// state.iRunEpoch, state.ePhase 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t CLevel_KoukuSaydonArena::Is_ServerRaidActive() const
{
	using LostArk::Shared::KOUKUSAYDON_RAID_PHASE;
	const auto& state = Get_KoukuRaidState();

	return state.iRunEpoch != 0u && state.ePhase != KOUKUSAYDON_RAID_PHASE::INACTIVE &&
		   state.ePhase != KOUKUSAYDON_RAID_PHASE::COMPLETE && state.ePhase != KOUKUSAYDON_RAID_PHASE::ABORTED &&
		   state.ePhase < KOUKUSAYDON_RAID_PHASE::END;
}

// Is_ServerRaidActive 검사를 통과하지 못한 경우 true를 반환한다.
bool_t CLevel_KoukuSaydonArena::Is_LocalGateParticipant() const
{
	if (!Is_ServerRaidActive())
	{
		return true;
	}

	const auto& participants = Get_KoukuRaidState().ParticipantPlayerIds;
	const auto localId = CNetworkManager::Get().Get_LocalPlayerId();

	return std::find(participants.begin(), participants.end(), localId) != participants.end();
}

bool_t CLevel_KoukuSaydonArena::Can_InteractGateProgress() const
{
	using LostArk::Shared::KOUKUSAYDON_RAID_PHASE;
	const auto phase = Get_KoukuRaidState().ePhase;

	if (m_bLocalSequencePlaybackActive)
	{
		return false;
	}

	// 3관문 클리어 뒤 앙코르 전환은 서버가 자동으로 진행한다.
	if (m_GateProgress.iCurrentGate == 3u && m_GateProgress.iGateCount > 3u && 0u != (m_GateProgress.iClearedMask & 4u))
	{
		return false;
	}

	if (!Is_LocalGateParticipant())
	{
		return false;
	}

	if (Is_ServerRaidActive())
	{
		switch (phase)
		{
		case KOUKUSAYDON_RAID_PHASE::PREPARING:
		case KOUKUSAYDON_RAID_PHASE::CINEMATIC:
			return false;
		case KOUKUSAYDON_RAID_PHASE::WAIT_GATE:
			if (Get_KoukuRaidState().strGateId == "GATE3" && Get_KoukuRaidState().iEndTick)
			{
				return false;
			}
			break;
		default:
			break;
		}
	}

	// 판단 1. 클리어 표시 뒤에 MVP 시상을 먼저 열고 그다음 관문 진행 투표를 제안한다.
	if (m_iPendingRaidMvpGate)
	{
		return false;
	}

	return !(m_fRaidClearElapsedSeconds >= 0.f && m_fRaidClearElapsedSeconds * CLEAR_FPS < CLEAR_END_FRAME) &&
		   (!m_pMvpResultView || !m_pMvpResultView->Is_Visible());
}

bool_t CLevel_KoukuSaydonArena::Is_LocalRaidLeader() const
{
	if (Is_ServerRaidActive())
	{
		return Is_LocalGateParticipant() &&
			   Get_KoukuRaidState().iOwnerPlayerId == CNetworkManager::Get().Get_LocalPlayerId();
	}

	/* 승인된 레이드 실행 밖에서는 기존 1인·파티장 규칙을 사용한다. */
	const auto& Roster = m_Replication.Get_PartyRoster();

	return Roster.Members.empty() || Roster.Members.front().iNetEntityId == CNetworkManager::Get().Get_LocalEntityId();
}

// 진행·재시작·퇴장·3관문 진입 투표 중 하나가 현재 프롬프트로 열려 있는지 확인한다.
bool_t CLevel_KoukuSaydonArena::Is_GateVotePromptOpen() const
{
	const CRaidGateProgressView::PROMPT ePrompt = m_GateProgressView.Get_Prompt();

	return CRaidGateProgressView::PROMPT::VOTE_ADVANCE == ePrompt ||
		   CRaidGateProgressView::PROMPT::VOTE_RESTART == ePrompt ||
		   CRaidGateProgressView::PROMPT::VOTE_EXIT == ePrompt ||
		   CRaidGateProgressView::PROMPT::VOTE_ENTER_GATE3 == ePrompt;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Apply_GateProgressState
// LostArk::Shared::GATE_PROGRESS_KIND::ENTER_GATE3 값이 eKind와 같은 경우 CRaidGateProgressView::PROMPT::VOTE_ENTER_GATE3를 반환한다.
Client::CRaidGateProgressView::PROMPT CLevel_KoukuSaydonArena::Gate_VotePrompt(
	const LostArk::Shared::GATE_PROGRESS_KIND eKind)
{
	// 판단 1. 3관문 진입 투표와 퇴장 투표는 화면 문구와 후속 동작이 다르다. 서버가 보낸 진행 종류에 맞는 질문을 보여
	// 준다.
	if (LostArk::Shared::GATE_PROGRESS_KIND::ENTER_GATE3 == eKind)
	{
		return CRaidGateProgressView::PROMPT::VOTE_ENTER_GATE3;
	}

	if (LostArk::Shared::GATE_PROGRESS_KIND::EXIT == eKind)
	{
		return CRaidGateProgressView::PROMPT::VOTE_EXIT;
	}

	return LostArk::Shared::GATE_PROGRESS_KIND::RESTART == eKind ? CRaidGateProgressView::PROMPT::VOTE_RESTART
																 : CRaidGateProgressView::PROMPT::VOTE_ADVANCE;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Apply_GateProgressState
// m_NameplatePlayers를 순회해 조건에 맞는 항목의 strWide를 반환한다.
wstring_t CLevel_KoukuSaydonArena::Find_PlayerNickname(const LostArk::Shared::NET_ENTITY_ID iNetEntityId) const
{
	// 판단 1. 조건을 만족한 시점의 반환값은 strWide이다. 끝까지 순회한 뒤의 반환값은 wstring_t()이다.
	for (const REPLICATED_PLAYER_VIEW& Player : m_NameplatePlayers)
	{
		// 판단 1-1. 이번 순회가 찾는 엔티티 ID는 iNetEntityId다. Player.iNetEntityId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Player.iNetEntityId != iNetEntityId)
		{
			continue;
		}

		wstring strWide;

		if (CWorldPlayerNameplateView::Try_ConvertUtf8(Player.strNickname, strWide))
		{
			return strWide;
		}
	}

	return wstring_t();
}

int32_t CLevel_KoukuSaydonArena::Current_GateNumber() const
{
	return (NO_ACTIVE_DEBUG_GATE == m_iActiveDebugGate) ? 1 : static_cast<int32_t>(m_iActiveDebugGate) + 1;
}

void CLevel_KoukuSaydonArena::Trigger_RaidClear()
{
	m_bRaidClearShowMvp = true;
	m_iPendingRaidMvpGate = 0u;
	m_fRaidClearElapsedSeconds = 0.f;
}

// m_pMvpResultView의 화면 표시를 숨긴다.
void CLevel_KoukuSaydonArena::Debug_Play_ClearThenMvp()
{
	// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Hide에 접근한다.
	if (nullptr != m_pMvpResultView)
	{
		m_pMvpResultView->Hide();
	}

	Trigger_RaidClear();
}

// Show_MvpResult에 true를 인자로 전달한다.
void CLevel_KoukuSaydonArena::Debug_Show_MvpResult()
{
	Show_MvpResult(true);
}

// MVP 결과와 레이드 클리어 표시를 숨기고 대기 관문과 경과 시간을 초기화해 이전 결과 연출을 종료한다.
void CLevel_KoukuSaydonArena::Debug_Hide_MvpResult()
{
	// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Hide에 접근한다.
	if (nullptr != m_pMvpResultView)
	{
		m_pMvpResultView->Hide();
	}

	m_fRaidClearElapsedSeconds = -1.f;
	m_iPendingRaidMvpGate = 0u;

	if (nullptr != m_pRaidClearView)
	{
		m_pRaidClearView->Set_AllSlotsVisible(false);
	}
}

// 쿠크 MVP 결과 뷰가 존재하고 화면에 표시 중인지 디버그 도구에 제공한다.
bool_t CLevel_KoukuSaydonArena::Debug_Is_MvpResultVisible() const
{
	return nullptr != m_pMvpResultView && m_pMvpResultView->Is_Visible();
}

void CLevel_KoukuSaydonArena::Render_MvpPortraits()
{
	if (m_pMvpResultView && m_pMvpResultView->Is_Visible())
	{
		m_pMvpResultView->Render_Portraits();
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_RaidBgm
const array<CLevel_KoukuSaydonArena::KOUKU_DEBUG_GATE, 9>& CLevel_KoukuSaydonArena::Get_DebugGates()
{
	/* 보스 위치는
	   Data/Worlds/LV_LUT_MIDNIGHTC_ED/Gameplay.world.json의 비활성 배치를 사용한다.
	   플레이어 위치, HUD 포커스와 시험 대상은 클라이언트 Debug
	   값이다. 라벨은 UTF-8 바이트 이스케이프로 저장해 소스 인코딩에 따른
	   변형을 피한다. */
	static const array<KOUKU_DEBUG_GATE, 9> gates = {{
		// 1관문 - 세이튼
		KOUKU_DEBUG_GATE{
			"1"
			"\xEA\xB4\x80\xEB\xAC\xB8"
			" - "
			"\xEC\x84\xB8\xEC\x9D\xB4\xED\x8A\xBC",
			{{"boss.koukusaydon.g1.saydon", nullptr}},
			float3_t(-2.45f, 1.32f, 740.37f),
			"BOSS_KOUKUSAYDON_G1_SAYDON",
			"boss.koukusaydon.g1.saydon",
			nullptr},
		// 2관문 - 대형 세이튼, 쿠크 (HUD and test follow Kouku)
		KOUKU_DEBUG_GATE{
			"2"
			"\xEA\xB4\x80\xEB\xAC\xB8"
			" - "
			"\xEB\x8C\x80\xED\x98\x95"
			" "
			"\xEC\x84\xB8\xEC\x9D\xB4\xED\x8A\xBC"
			", "
			"\xEC\xBF\xA0\xED\x81\xAC",
			{{"boss.koukusaydon.g2.big-saydon", "boss.koukusaydon.g2.kouku"}},
			float3_t(3.38f, 10.56f, 323.92f),
			"BOSS_KOUKUSAYDON_G2_KOUKU",
			"boss.koukusaydon.g2.kouku",
			nullptr},
		// 3관문 - 세이튼
		KOUKU_DEBUG_GATE{
			"3"
			"\xEA\xB4\x80\xEB\xAC\xB8"
			" - "
			"\xEC\x84\xB8\xEC\x9D\xB4\xED\x8A\xBC",
			{{"boss.koukusaydon.g3.saydon", nullptr}},
			float3_t(-2.45f, 1.32f, 945.17f),
			"BOSS_KOUKUSAYDON_G3_SAYDON",
			"boss.koukusaydon.g3.saydon",
			nullptr},
		// 1마리오 - player only
		KOUKU_DEBUG_GATE{
			"1"
			"\xEB\xA7\x88\xEB\xA6\xAC\xEC\x98\xA4"
			" ("
			"\xED\x94\x8C\xEB\xA0\x88\xEC\x9D\xB4\xEC\x96\xB4\xEB\xA7\x8C"
			")",
			{{nullptr, nullptr}},
			float3_t(-1150.f, -11.52f, -909.28f),
			nullptr,
			nullptr,
			nullptr},
		// Mario2/3/4_go의 도착 위치는 각각 게시된 정밀 내비게이션 격자를 사용한다.
		KOUKU_DEBUG_GATE{
			"2"
			"\xEB\xA7\x88\xEB\xA6\xAC\xEC\x98\xA4",
			{{nullptr, nullptr}},
			float3_t(-1434.48999f, -9.02000999f, -1175.96997f),
			nullptr,
			nullptr,
			nullptr},
		KOUKU_DEBUG_GATE{
			"3"
			"\xEB\xA7\x88\xEB\xA6\xAC\xEC\x98\xA4",
			{{nullptr, nullptr}},
			float3_t(-1889.68994f, -11.5299997f, -1646.20996f),
			nullptr,
			nullptr,
			nullptr},
		KOUKU_DEBUG_GATE{
			"4"
			"\xEB\xA7\x88\xEB\xA6\xAC\xEC\x98\xA4",
			{{nullptr, nullptr}},
			float3_t(-1632.57f, -20.49f, -1400.92f),
			nullptr,
			nullptr,
			nullptr},
		// 카드 미로의 서버 승인을 받은 Debug 진입 지점이다.
		KOUKU_DEBUG_GATE{
			"\xEC\xB9\xB4\xEB\x93\x9C\xEB\xAF\xB8\xEB\xA1\x9C",
			{{nullptr, nullptr}},
			float3_t(0.09f, -0.01f, 1351.48f),
			nullptr,
			nullptr,
			nullptr},
		// 빙고 - 앵콜을 외친 쿠크세이튼 (Saydon holding the hammer)
		KOUKU_DEBUG_GATE{
			"\xEB\xB9\x99\xEA\xB3\xA0"
			" - "
			"\xEC\x95\xB5\xEC\xBD\x9C\xEC\x9D\x84"
			" "
			"\xEC\x99\xB8\xEC\xB9\x9C"
			" "
			"\xEC\xBF\xA0\xED\x81\xAC\xEC\x84\xB8\xEC\x9D\xB4\xED\x8A\xBC",
			{{"boss.koukusaydon.bingo.saydon", nullptr}},
			float3_t(-3.4f, 0.f, 1147.44f),
			"BOSS_KOUKUSAYDON_BINGO_SAYDON",
			"boss.koukusaydon.bingo.saydon",
			nullptr},
	}};

	return gates;
}

void CLevel_KoukuSaydonArena::Debug_ReturnToPlayerCamera()
{
	// 복제 플레이어가 이미 사라졌더라도 이 레벨의 표현 소유권을 반환한다.
	Stop_CompositionCamera(true);
	Release_CameraShot();

	const auto character = m_Replication.Get_LocalCharacter();

	if (!m_pCamera || !character || !character->Get_Transform())
	{
		return;
	}

	m_pCamera->Set_FollowTarget(character->Get_Transform());
	m_pCamera->Set_FollowEnabled(true);
	Update_SourceFollowCamera(0.f, true);
	(void)m_pCamera->Set_FollowPose(
		m_EffectiveFollowCameraProfile.positionOffset,
		CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile),
		m_EffectiveFollowCameraProfile.rotationDegrees.z,
		m_EffectiveFollowCameraProfile.fovYDegrees,
		m_EffectiveFollowCameraProfile.followResponse);
}

// 직접 호출 · CKoukuRaidPlaybackSession::Cancel(KoukuRaidPlaybackSession.cpp)
void CLevel_KoukuSaydonArena::Debug_SetSequenceCombatPending(const bool_t pending)
{
	// 판단 1. 재시작은 승인된 레이드 실행 세대를 유지하되 다음 시네마틱에 새 장면 주기를 부여한다.
	if (pending && !m_bSequenceCombatPending)
	{
		m_iServerRaidGatePresentationEpoch = 0u;
	}

	m_bSequenceCombatPending = pending;

	if (!pending)
	{
		m_bSequenceCombatFadeHeld = false;
	}

	CCombatHUDViewModel::Get().Set_BossHidden(pending || m_iActiveDebugGate == NO_ACTIVE_DEBUG_GATE);

	if (!Is_DebugGatePending())
	{
		CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(pending);
	}
}

// index 값이 NO_ACTIVE_DEBUG_GATE와 같은 경우 false를 반환한다. 입력 status와 index를 Prepare_GatePresentation에 전달한다.
bool_t CLevel_KoukuSaydonArena::Prepare_ServerRaidGatePresentation(const string& gateId, string& status)
{
	const auto& gates = Get_DebugGates();
	const auto bingo = std::find_if(
		gates.begin(),
		gates.end(),
		[](const auto& gate)
		{
			return gate.pTestPlacementId && string_view(gate.pTestPlacementId) == "boss.koukusaydon.bingo.saydon";
		});
	const size_t index = gateId == "GATE1"   ? 0u
						 : gateId == "GATE2" ? 1u
						 : gateId == "GATE3" ? 2u
						 : gateId == "BINGO" && bingo != gates.end()
							 ? static_cast<size_t>(std::distance(gates.begin(), bingo))
							 : NO_ACTIVE_DEBUG_GATE;

	// 판단 1. 서버가 지정한 관문에 맞는 배치 ID를 찾은 경우에만 그 관문의 무대를 준비한다. 알 수 없는 관문을 임의의
	// 아레나 배경에 연결하지 않는다.
	if (index == NO_ACTIVE_DEBUG_GATE)
	{
		status = "Unknown Server raid gate.";
		return false;
	}

	if (!Prepare_GatePresentation(index, status))
	{
		return false;
	}

	m_pPendingGateObjects->serverRaidPrepared = true;

	return true;
}

// 직접 호출 · CKoukuRaidPlaybackSession::Update_Presentation(KoukuRaidPlaybackSession.cpp)
bool_t CLevel_KoukuSaydonArena::Apply_ServerRaidGatePresentation(
	const string& gateId, const uint32_t epoch, string& status)
{
	const auto& gates = Get_DebugGates();
	const auto bingo = std::find_if(
		gates.begin(),
		gates.end(),
		[](const auto& gate)
		{
			return gate.pTestPlacementId && string_view(gate.pTestPlacementId) == "boss.koukusaydon.bingo.saydon";
		});
	const size_t index = gateId == "GATE1"   ? 0u
						 : gateId == "GATE2" ? 1u
						 : gateId == "GATE3" ? 2u
						 : gateId == "BINGO" && bingo != gates.end()
							 ? static_cast<size_t>(std::distance(gates.begin(), bingo))
							 : NO_ACTIVE_DEBUG_GATE;

	if (!epoch || index == NO_ACTIVE_DEBUG_GATE)
	{
		status = "Unknown Server raid gate.";
		return false;
	}

	// 판단 1. 같은 관문을 다시 시작해도 새로 준비한 시네마틱의 인계를 적용한다.
	if (m_iActiveDebugGate == index && m_iServerRaidGatePresentationEpoch == epoch &&
		!(m_pPendingGateObjects && m_pPendingGateObjects->serverRaidPrepared))
	{
		return true;
	}

	if (!Commit_GatePresentation(index, status))
	{
		return false;
	}

	m_iServerRaidGatePresentationEpoch = epoch;

	return true;
}

bool_t CLevel_KoukuSaydonArena::Is_LocalMarioStageActive() const
{
	return Is_LocalMarioLightingActive();
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_GateSceneProfile
const string& CLevel_KoukuSaydonArena::Get_GatePresentationProfileId() const
{
	static const string marioProfile = "scene.koukusaydon.source-rendering.v1";

	// 스테이지 번호가 0이면 복귀·실패·초기화로 보고 기존 관문 프로필을 다시 드러낸다.
	return Is_LocalMarioLightingActive() ? marioProfile : m_strGatePresentationProfileId;
}

// 카메라 프로필을 검증한 뒤 쿠크 아레나의 추적 카메라 설정을 갱신하고 결과 상태를 보관한다.
bool_t CLevel_KoukuSaydonArena::Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus)
{
	// 판단 1. 추적 카메라 프로필 자체를 먼저 검증한다. 원본 카메라 영역을 쓰는 프로필은 플레이어 위치도 고려해 현재
	// 장면에 맞는 설정을 적용한다.
	if (!CArenaCameraProfile::Validate(profile, outStatus))
	{
		return false;
	}

	auto effective = profile;

	if (profile.useSourceCameraRegions)
	{
		float3_t position{};
		const auto character = Get_LocalCharacter();
		const bool_t positioned = character && character->Get_Transform();

		if (positioned)
		{
			XMStoreFloat3(&position, character->Get_Transform()->Get_State(STATE::POSITION));
		}

		effective = CArenaCameraProfile::KoukuSourceProfile(
			profile,
			positioned && CArenaCameraProfile::Contains_KoukuSourceEntrance(position));
	}

	if (nullptr == m_pCamera || !m_pCamera->Set_FollowPose(
									effective.positionOffset,
									CArenaCameraProfile::LookOffset(effective),
									effective.rotationDegrees.z,
									effective.fovYDegrees,
									effective.followResponse))
	{
		outStatus = "The active follow camera could not apply these settings.";
		return false;
	}

	m_FollowCameraProfile = profile;
	m_EffectiveFollowCameraProfile = effective;
	m_bSourceCameraInitialized = false;
	Update_SourceFollowCamera(0.f, true);

	if (const auto character = Get_LocalCharacter())
	{
		CCharacter::Set_MapPresentationSizeProfile(profile);
	}

	outStatus = "Applied to this map's follow camera. Save to keep these settings.";
	m_strFollowCameraProfileStatus = outStatus;

	return true;
}

// true 값을 m_bSequenceCombatFadeHeld에 기록한다. 1.f 값을 m_fTriggerMoveFadeAlpha에 대응시켜 기록한다.
void CLevel_KoukuSaydonArena::Debug_HoldSequenceCombatFade()
{
	m_bSequenceCombatFadeHeld = true;
	m_fTriggerMoveFadeAlpha = 1.f;

	if (m_pTriggerMoveFadeView)
	{
		m_pTriggerMoveFadeView->Set_SlotVisible("KoukuFade_Screen", true);
		m_pTriggerMoveFadeView->Set_SlotTint("KoukuFade_Screen", float4_t(0.f, 0.f, 0.f, 1.f));
	}
}

// m_pCamera가 null인 경우 E_FAIL로 실패한다. CArenaCameraProfile::Load에 ARENA_CAMERA_MAP::KOUKU_SAYDON, m_FollowCameraProfile, m_strFollowCameraProfileStatus를 인자로 전달한다.
HRESULT CLevel_KoukuSaydonArena::Ready_Layer_Camera(const wstring_t& strLayerTag)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Level.Kouku.Camera.Create");
	if (!CArenaCameraProfile::Load(
			ARENA_CAMERA_MAP::KOUKU_SAYDON,
			m_FollowCameraProfile,
			m_strFollowCameraProfileStatus))
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena][FollowCamera] " + m_strFollowCameraProfileStatus + "\n").c_str());
	}

	m_EffectiveFollowCameraProfile = m_FollowCameraProfile.useSourceCameraRegions
										 ? CArenaCameraProfile::KoukuSourceProfile(m_FollowCameraProfile, false)
										 : m_FollowCameraProfile;
	float3_t positionOffset = m_EffectiveFollowCameraProfile.positionOffset;
	float3_t lookOffset = CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile);
	float3_t minimum{};
	float3_t maximum{};
	float3_t focus(0.f, 0.f, 0.f);
	f32_t span = 80.f;

	// 판단 1. 준비된 맵 경계와 서버가 승인한 생성 위치를 카메라의 시작 기준에 반영한다. 플레이어가 아직 나타나지 않은
	// 프레임도 초기 구도를 잡을 수 있다.
	if (m_MapAssetManager.Try_Get_PlacementBounds(minimum, maximum))
	{
		focus =
			float3_t((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f, (minimum.z + maximum.z) * 0.5f);
		span = (std::clamp)((std::max)(maximum.x - minimum.x, maximum.z - minimum.z), 40.f, 5000.f);
	}

	const f32_t distance = (std::max)(40.f, span * 0.7f);
	float3_t initialEye(focus.x - distance, focus.y + distance * 0.65f, focus.z - distance);
	float3_t initialAt = focus;
	LostArk::Shared::S2C_PLAYER_SPAWNED approvedSpawn{};

	if (CNetworkManager::Get().Try_Get_LocalSpawn(approvedSpawn))
	{
		if (m_FollowCameraProfile.useSourceCameraRegions)
		{
			const float3_t position(approvedSpawn.fPositionX, approvedSpawn.fPositionY, approvedSpawn.fPositionZ);

			m_EffectiveFollowCameraProfile = CArenaCameraProfile::KoukuSourceProfile(
				m_FollowCameraProfile,
				CArenaCameraProfile::Contains_KoukuSourceEntrance(position));
			positionOffset = m_EffectiveFollowCameraProfile.positionOffset;
			lookOffset = CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile);
		}

		initialEye = float3_t(
			approvedSpawn.fPositionX + positionOffset.x,
			approvedSpawn.fPositionY + positionOffset.y,
			approvedSpawn.fPositionZ + positionOffset.z);
		initialAt = float3_t(
			approvedSpawn.fPositionX + lookOffset.x,
			approvedSpawn.fPositionY + lookOffset.y,
			approvedSpawn.fPositionZ + lookOffset.z);
	}

	CCamera_Free::CAMERA_FREE_DESC cameraDesc{};
	cameraDesc.vEye = initialEye;
	cameraDesc.vAt = initialAt;
	cameraDesc.fFovy = m_EffectiveFollowCameraProfile.fovYDegrees;
	cameraDesc.fNear = 0.1f;
	cameraDesc.fFar = (std::max)(2000.f, span * 8.f);
	cameraDesc.fSpeedPerSec = g_KoukuSaydonFreeCameraSpeed;
	cameraDesc.fRotationPerSec = 90.f;
	cameraDesc.fMouseSensor = 0.1f;
	cameraDesc.pFollowTarget = nullptr;
	cameraDesc.vPositionOffset = positionOffset;
	cameraDesc.vLookOffset = lookOffset;
	cameraDesc.fFollowResponse = m_EffectiveFollowCameraProfile.followResponse;
	cameraDesc.fFollowRollDegrees = m_EffectiveFollowCameraProfile.rotationDegrees.z;
	cameraDesc.isFollowEnabled = false;

	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::KOUKUSAYDON_ARENA),
				TEXT("Prototype_GameObject_Camera_Free"),
				ETOUI(LEVEL::KOUKUSAYDON_ARENA),
				strLayerTag,
				&cameraDesc,
				&gameObject)))
	{
		return E_FAIL;
	}

	m_pCamera = dynamic_pointer_cast<CCamera_Free>(gameObject);

	if (nullptr == m_pCamera)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::KOUKUSAYDON_ARENA), strLayerTag, gameObject);
		return E_FAIL;
	}

	return S_OK;
}

// m_pCamera가 null인 경우 false를 반환한다. m_pCamera->Set_SpectateFrozen에 m_Replication.Is_SpectateTargetDead()를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Bind_CameraToLocalCharacter()
{
	// 판단 1. m_pCamera의 멤버 Set_SpectateFrozen에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCamera)
	{
		return false;
	}

	m_pCamera->Set_SpectateFrozen(m_Replication.Is_SpectateTargetDead());

	const auto transform = m_Replication.Resolve_CameraTarget();
	const auto localCharacter = m_Replication.Get_CameraCharacter();

	if (nullptr == transform)
	{
		m_pCameraTarget.reset();
		m_bSourceCameraInitialized = false;
		m_pCamera->Set_FollowTarget(nullptr);
		m_pCamera->Set_FollowEnabled(false);
		return true;
	}

	CCharacter::Set_MapPresentationSizeProfile(m_FollowCameraProfile);

	if (m_pCamera->Get_FollowTarget() == transform)
	{
		return true;
	}

	m_pCameraTarget = localCharacter;
	m_pCamera->Set_FollowTarget(transform);
	Update_SourceFollowCamera(0.f, true);
	m_pCamera->Set_FollowEnabled(true);

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_FollowCamera
void CLevel_KoukuSaydonArena::Update_SourceFollowCamera(const f32_t timeDelta, bool_t immediate)
{
	if (!m_FollowCameraProfile.useSourceCameraRegions || !m_pCamera)
	{
		return;
	}

	const auto transform = m_Replication.Get_CameraTarget();

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!transform)
	{
		m_bSourceCameraInitialized = false;
		return;
	}

	float3_t position{};

	XMStoreFloat3(&position, transform->Get_State(STATE::POSITION));

	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		return;
	}

	const auto delta = XMLoadFloat3(&position) - XMLoadFloat3(&m_vSourceCameraPreviousPlayer);
	immediate = immediate || !m_bSourceCameraInitialized || XMVectorGetX(XMVector3LengthSq(delta)) > 144.f;

	const bool_t inside = CArenaCameraProfile::Contains_KoukuSourceEntrance(
		position,
		!immediate && m_bInsideSourceCameraEntrance ? .25f : 0.f);

	if (immediate || inside != m_bInsideSourceCameraEntrance)
	{
		m_fSourceCameraBlendFromDistance = m_EffectiveFollowCameraProfile.focusDistance;
		m_fSourceCameraBlendElapsed = immediate ? 3.f : 0.f;
	}

	m_bInsideSourceCameraEntrance = inside;
	m_bSourceCameraInitialized = true;
	m_vSourceCameraPreviousPlayer = position;

	const auto target = CArenaCameraProfile::KoukuSourceProfile(m_FollowCameraProfile, inside);

	m_fSourceCameraBlendElapsed =
		(std::min)(3.f, m_fSourceCameraBlendElapsed + (std::isfinite(timeDelta) ? (std::max)(0.f, timeDelta) : 0.f));

	// 원본 BlendParam은 3초다. Smoothstep과 출구 근처에서 전환이 반복되지 않도록 둔 여유 거리는 프로젝트의 전환 규칙이다.
	const f32_t t = m_fSourceCameraBlendElapsed / 3.f;
	const f32_t alpha = t * t * (3.f - 2.f * t);
	const f32_t distance = immediate ? target.focusDistance
									 : m_fSourceCameraBlendFromDistance +
										   (target.focusDistance - m_fSourceCameraBlendFromDistance) * alpha;

	m_EffectiveFollowCameraProfile = target;
	m_EffectiveFollowCameraProfile.focusDistance = distance;
	m_EffectiveFollowCameraProfile.positionOffset = {-distance * .5f, distance * std::sqrt(.5f) - .1f, distance * .5f};

	if (immediate)
	{
		(void)m_pCamera->Set_FollowPose(
			m_EffectiveFollowCameraProfile.positionOffset,
			CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile),
			target.rotationDegrees.z,
			target.fovYDegrees,
			target.followResponse);
	}
	else
	{
		// 기존 추적 감쇠와 시네마틱 소유권, 사용자가 F6로 선택한 모드를 보존한다.
		m_pCamera->Set_PositionOffset(m_EffectiveFollowCameraProfile.positionOffset);
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Prepare_ServerRaidGatePresentation
bool_t CLevel_KoukuSaydonArena::Prepare_GatePresentation(const size_t index, string& status)
{
	if (index >= Get_DebugGates().size())
	{
		status = "Unknown Server gate.";
		return false;
	}

	// 판단 1. 시네마틱은 전투로 넘길 때까지 준비된 소유자를 유지한다. 준비만으로
	// 오브젝트를 재생하거나 가시성·조명·현재 HUD를 변경하지 않는다.
	if (m_pPendingGateObjects && m_pPendingGateObjects->serverRaidPrepared &&
		m_pPendingGateObjects->gateIndex == index && ((index != 0u && index != 2u) || m_pPendingGateMapLights))
	{
		return true;
	}

	if (!Debug_PrepareGateObjects(index, status))
	{
		return false;
	}

	const auto lightSource = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;

	m_pPendingGateMapLights.reset();
	m_PendingGateMapLightSource.reset();

	// 판단 2. lightSource의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if ((index == 0u || index == 2u) &&
		(!lightSource || !Prepare_GateMapLights(lightSource->Get_Document(), index, m_pPendingGateMapLights, status)))
	{
		Debug_CancelGateObjects();

		if (!lightSource)
		{
			status = "Gate Area lighting is unavailable.";
		}

		return false;
	}

	if (lightSource)
	{
		m_PendingGateMapLightSource = lightSource->Get_Document();
	}

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Apply_ServerGate
// m_pPendingGateMapLights의 내용을 m_pGateMapLightPresentation로 이동해 보관한다. 입력 index와 status를 Prepare_GatePresentation에 전달한다.
bool_t CLevel_KoukuSaydonArena::Commit_GatePresentation(const size_t index, string& status)
{
	// 판단 1. Debug_CommitGateObjects도 index를 사용하므로 먼저 Prepare_GatePresentation의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Prepare_GatePresentation(index, status))
	{
		return false;
	}

	if (!Debug_CommitGateObjects(index, status))
	{
		Debug_CancelGateObjects();
		return false;
	}

	m_iActiveDebugGate = index;
	m_iGateLightingIndex = index;
	m_pGateMapLightPresentation = std::move(m_pPendingGateMapLights);
	m_GateMapLightSource = std::move(m_PendingGateMapLightSource);
	m_strGatePresentationProfileId = index == 0u   ? "scene.koukusaydon.g1.book-open.v1"
									 : index == 2u ? "scene.koukusaydon.g3.dark.v1"
												   : "";

	const auto& gate = Get_DebugGates()[index];
	CCombatHUDViewModel::Get().Set_BossFocusArchetype(gate.pHudFocusArchetypeId);
	CCombatHUDViewModel::Get().Reset_CombatAnalysis();
	CCombatHUDViewModel::Get().Set_BossHidden(m_bSequenceCombatPending || nullptr == gate.pHudFocusArchetypeId);
	CKoukuSaydonPatternTestService::Get().Set_TargetBoss(gate.pTestPlacementId, gate.pHudFocusArchetypeId);
	m_strDebugGateStatus =
		"Server gate committed: " + string(gate.pTestPlacementId ? gate.pTestPlacementId : "unknown");

	return true;
}
NS_END

NS_BEGIN(Client::KoukuArenaPresentation)
std::filesystem::path Camera_AuthoringPath()
{
	return CProjectDataRoot::Resolve(L"Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.camerashots.json");
}

// key로 지정한 JSON 값을 배열 형식으로 읽는다.
string Camera_JsonText(const DATA_JSON_VALUE& value, const unsigned depth)
{
	// 판단 1. value의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
	if (value.Is_String())
	{
		return "\"" + CDataJson::Escape(value.Get_String()) + "\"";
	}

	if (value.Is_Number())
	{
		ostringstream stream;
		stream << std::setprecision(17) << value.Get_Number();
		return stream.str();
	}

	if (value.Is_Boolean())
	{
		return value.Get_Boolean() ? "true" : "false";
	}

	if (value.Is_Null())
	{
		return "null";
	}

	const bool object = value.Is_Object();
	string text = object ? "{" : "[";
	bool first = true;
	const auto append = [&](const string& item)
	{
		text += first ? "\n" : ",\n";
		first = false;
		text += string((depth + 1u) * 2u, ' ') + item;
	};

	if (object)
	{
		set<string> written;

		for (const auto& key : value.Get_ObjectInsertionOrder())
		{
			if (const auto* child = value.Find(key); child && written.insert(key).second)
			{
				append("\"" + CDataJson::Escape(key) + "\": " + Camera_JsonText(*child, depth + 1u));
			}
		}

		for (const auto& [key, child] : value.Get_Object())
		{
			if (written.insert(key).second)
			{
				append("\"" + CDataJson::Escape(key) + "\": " + Camera_JsonText(child, depth + 1u));
			}
		}
	}
	else
	{
		for (const auto& child : value.Get_Array())
		{
			append(Camera_JsonText(child, depth + 1u));
		}
	}

	if (!first)
	{
		text += "\n" + string(depth * 2u, ' ');
	}

	return text + (object ? "}" : "]");
}

// 입력 JSON 값을 객체 형식으로 읽는다.
DATA_JSON_VALUE Camera_ShotJson(const CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT& shot, const DATA_JSON_VALUE* existing)
{
	using J = DATA_JSON_VALUE;
	const auto vec = [](const float3_t& v)
	{
		return J::Array({J::Number(v.x), J::Number(v.y), J::Number(v.z)});
	};
	J::OBJECT fields = existing ? existing->Get_Object() : J::OBJECT{};
	fields["shotId"] = J::String(shot.strShotId);
	fields["displayName"] = J::String(shot.strDisplayName);
	fields["sequenceInstanceId"] = J::String(shot.strSequenceInstanceId);
	fields["box"] = J::Object(
		{{"center", vec(shot.vCenter)},
		 {"halfExtents", vec(shot.vHalfExtents)},
		 {"yawDegrees", J::Number(shot.fYawDegrees)}});
	fields["eye"] = vec(shot.vEye);
	fields["lookAt"] = vec(shot.vLookAt);
	fields["fovYDegrees"] = J::Number(shot.fFovYDegrees);
	fields["blendInMs"] = J::Number(shot.iBlendInMs);
	fields["blendOutMs"] = J::Number(shot.iBlendOutMs);
	fields["defaultHoldMs"] = J::Number(shot.iDefaultHoldMs);
	fields["priority"] = J::Number(shot.iPriority);
	fields["activation"] = J::String(shot.bPatternOnly ? "PATTERN_ONLY" : "AUTO");
	fields["transitionEasing"] =
		J::String(shot.eTransitionEasing == VALTAN_CINEMATIC_CAMERA_EASING::LINEAR ? "LINEAR" : "SMOOTHSTEP");

	// 판단 1. 플레이어 추적과 카메라 트랙은 샷의 선택 기능이다. 켜진 항목만 저장해 정적인 샷이 기본값 때문에 움직이는
	// 샷으로 읽히지 않게 한다.
	if (shot.followsPlayer)
	{
		fields["follow"] =
			J::Object({{"eyeOffset", vec(shot.vFollowEyeOffset)}, {"lookAtOffset", vec(shot.vFollowLookAtOffset)}});
	}
	else
	{
		fields.erase("follow");
	}

	if (shot.hasCameraTrack)
	{
		fields["cameraTrack"] = Camera_TrackJson(shot.CameraTrack);
	}
	else
	{
		fields.erase("cameraTrack");
	}

	return J::Object(std::move(fields), existing ? existing->Get_ObjectInsertionOrder() : vector<string>{});
}

// 카메라 트랙의 벡터·보간 종류와 키프레임을 카메라 샷 문서의 JSON 형식으로 변환한다.
DATA_JSON_VALUE Camera_TrackJson(const VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	using J = DATA_JSON_VALUE;
	const auto vec = [](const float3_t& v)
	{
		return J::Array({J::Number(v.x), J::Number(v.y), J::Number(v.z)});
	};
	J::ARRAY keys;

	// 판단 1. keys에 넣을 값은 cue.Keyframes의 각 항목에서 가져온다.
	for (const auto& key : cue.Keyframes)
	{
		J::OBJECT fields{
			{"sceneId", J::String(key.strSceneId)},
			{"timeMs", J::Number(key.iTimeMs)},
			{"eye", vec(key.vEye)},
			{"lookAt", vec(key.vLookAt)},
			{"fovYDegrees", J::Number(key.fFovYDegrees)}};

		if (key.hasUp)
		{
			fields["up"] = vec(key.vUp);
		}

		keys.push_back(J::Object(std::move(fields)));
	}

	return J::Object(
		{{"durationMs", J::Number(cue.iDurationMs)},
		 {"interpolation",
		  J::String(
			  cue.eInterpolation == VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR        ? "LINEAR"
			  : cue.eInterpolation == VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM ? "CATMULL_ROM"
																						 : "INVALID")},
		 {"easing",
		  J::String(
			  cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::LINEAR       ? "LINEAR"
			  : cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP ? "SMOOTHSTEP"
			  : cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::HOLD       ? "HOLD"
																		  : "INVALID")},
		 {"keyframes", J::Array(std::move(keys))}});
}

// 지정 Area를 소유자로 하는 버전 1의 빈 카메라 샷 문서를 생성해 최초 편집 기준으로 쓴다.
string Camera_EmptyDocument()
{
	return "{\"schema\":\"lostark.camera-shots\",\"formatVersion\":1,\"areaId\":\"LV_LUT_MIDNIGHTC_ED\",\"revision\":1,\"shots\":[]}";
}
NS_END

NS_BEGIN(Client)
// lights의 내용을 m_pMapLightAuthoringOverride로 이동해 보관한다. lights가 관리하는 상태의 조회를 Get_Document에 맡긴다.
void CLevel_KoukuSaydonArena::Set_MapLightAuthoringOverride(shared_ptr<CMapLightPresentationRuntime> lights)
{
	if (m_pCompositionMapLightPreview &&
		(m_pMapLightAuthoringOverride != lights ||
		 (lights && (!m_CompositionMapLightSource ||
					 !Same_MapLightSource(lights->Get_Document(), *m_CompositionMapLightSource)))))
	{
		Debug_InvalidateCompositionMapLights();
	}

	m_pMapLightAuthoringOverride = std::move(lights);
}

void CLevel_KoukuSaydonArena::Submit_MapLightFrame()
{
	const bool_t marioLighting = Is_LocalMarioLightingActive();
	auto lights = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;

	if (lights && (m_iGateLightingIndex == 0u || m_iGateLightingIndex == 2u) &&
		(!m_GateMapLightSource || !Same_MapLightSource(lights->Get_Document(), *m_GateMapLightSource)))
	{
		shared_ptr<CMapLightPresentationRuntime> staged;
		string status;

		if (Prepare_GateMapLights(lights->Get_Document(), m_iGateLightingIndex, staged, status))
		{
			m_GateMapLightSource = lights->Get_Document();
			m_pGateMapLightPresentation = std::move(staged);
		}
		else if (m_strDebugGateStatus != status)
		{
			m_strDebugGateStatus = status;
			OutputDebugStringA(("[GateLighting] " + status + "\n").c_str());
		}
	}

	// 판단 1. 3관문 아레나에서는 Area 원본 조명을 숨기지만 마리오는 별도 무대다. 로컬 플레이어가
	// 서버상 퇴장하면 즉시 복구하도록 관문 조명 캐시는 준비 상태로 둔다.
	if (!marioLighting && m_pGateMapLightPresentation)
	{
		lights = m_pGateMapLightPresentation;
	}

	if (m_bCompositionMapLightPreviewActive && m_pCompositionMapLightPreview)
	{
		lights = m_pCompositionMapLightPreview;
	}

	if (m_eMapLightComparison == MAP_LIGHT_COMPARISON::SOURCE_IMPORT && m_pMapLightComparisonSource)
	{
		if (m_iMapLightComparisonGate != m_iGateLightingIndex)
		{
			shared_ptr<CMapLightPresentationRuntime> gate;
			string status;

			if (Prepare_GateMapLights(
					m_pMapLightComparisonSource->Get_Document(),
					m_iGateLightingIndex,
					gate,
					status,
					true))
			{
				m_pMapLightComparisonGate = std::move(gate);
				m_iMapLightComparisonGate = m_iGateLightingIndex;
			}
			else
			{
				OutputDebugStringA(("[LightComparison] " + status + "\n").c_str());
				Reset_MapLightComparison();
			}
		}

		if (m_pMapLightComparisonSource)
		{
			lights =
				!marioLighting && m_pMapLightComparisonGate ? m_pMapLightComparisonGate : m_pMapLightComparisonSource;
		}

		// Composition 팝업 조명은 활성 관문과 별도의 배치 정보를 사용한다.
		if (m_bCompositionMapLightPreviewActive && m_pMapLightComparisonPopup)
		{
			lights = m_pMapLightComparisonPopup;
		}
	}

	// 판단 2. 세션 조명 비교가 활성인 동안에도 현재 관문과 편집 초안의 입력을 계속 준비한다.
	if (m_eMapLightComparison != MAP_LIGHT_COMPARISON::DISABLED && lights && !lights->Submit_Frame())
	{
		OutputDebugStringA((lights->Get_Status() + "\n").c_str());
	}
}

// 직접 호출 · CRenderingBenchmark::Render_RestorationSection(RenderingBenchmark.cpp)
// mode 값이 MAP_LIGHT_COMPARISON::SOURCE_IMPORT와 다른 경우 false를 반환한다. popup의 내용을 m_pMapLightComparisonPopup로 이동해 보관한다. 입력 outStatus와 source->Get_Document(), m_iGateLightingIndex를 Prepare_GateMapLights에 전달한다.
bool_t CLevel_KoukuSaydonArena::Set_MapLightComparison(const MAP_LIGHT_COMPARISON mode, string& outStatus)
{
	// 판단 1. 현재 조명이나 사용 안 함은 별도 원본 읽기가 필요 없다. 원본 가져오기 모드에서만 입력을 읽고 준비가 끝난
	// 조명 세트를 비교 대상으로 적용한다.
	if (mode == MAP_LIGHT_COMPARISON::CURRENT || mode == MAP_LIGHT_COMPARISON::DISABLED)
	{
		Reset_MapLightComparison();
		m_eMapLightComparison = mode;
		outStatus = mode == MAP_LIGHT_COMPARISON::CURRENT ? "Current map lights restored."
														  : "Area map lights disabled for this comparison.";
		return true;
	}

	if (mode != MAP_LIGHT_COMPARISON::SOURCE_IMPORT)
	{
		outStatus = "Unknown map light comparison mode.";
		return false;
	}

	auto source = std::make_shared<CMapLightPresentationRuntime>();

	if (!source->Load(
			CProjectDataRoot::Resolve(L"Rendering/Reference/KoukuImportedSourceLights.maplights.json"),
			string(KOUKUSAYDON_AREA_ID)))
	{
		outStatus = source->Get_Status();
		return false;
	}

	shared_ptr<CMapLightPresentationRuntime> gate;

	if (!Prepare_GateMapLights(source->Get_Document(), m_iGateLightingIndex, gate, outStatus, true))
	{
		return false;
	}

	shared_ptr<CMapLightPresentationRuntime> popup;

	if (!Prepare_PopupMapLights(source->Get_Document(), popup, outStatus, true))
	{
		return false;
	}

	m_pMapLightComparisonPopup = std::move(popup);
	m_pMapLightComparisonSource = std::move(source);
	m_pMapLightComparisonGate = std::move(gate);
	m_iMapLightComparisonGate = m_iGateLightingIndex;
	m_eMapLightComparison = mode;
	outStatus = "Comparing the 115 imported local lights from 2026-09-11.";

	return true;
}

// m_pMapLightComparisonSource, m_pMapLightComparisonGate, m_pMapLightComparisonPopup의 참조를 해제한다.
void CLevel_KoukuSaydonArena::Reset_MapLightComparison()
{
	m_eMapLightComparison = MAP_LIGHT_COMPARISON::CURRENT;
	m_pMapLightComparisonSource.reset();
	m_pMapLightComparisonGate.reset();
	m_pMapLightComparisonPopup.reset();
}

uint64_t CLevel_KoukuSaydonArena::Get_MapLightComparisonFingerprint() const
{
	// 캡처 때 전체 JSON을 직렬화하거나 메모리에 복제하지 않고, 이름이 지정된 실제 입력값만 해시에 반영한다.
	uint64_t hash = 14695981039346656037ull;
	const auto add = [&hash](const auto& value)
	{
		hash ^= static_cast<uint64_t>(std::hash<std::decay_t<decltype(value)>>{}(value));
		hash *= 1099511628211ull;
	};
	const bool_t marioLighting = Is_LocalMarioLightingActive();

	add(static_cast<uint32_t>(m_eMapLightComparison));
	add(m_iGateLightingIndex);
	add(marioLighting);

	auto lights = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;

	if (!marioLighting && m_pGateMapLightPresentation)
	{
		lights = m_pGateMapLightPresentation;
	}

	add(m_bCompositionMapLightPreviewActive);

	if (m_bCompositionMapLightPreviewActive && m_pCompositionMapLightPreview)
	{
		lights = m_pCompositionMapLightPreview;
	}

	if (m_eMapLightComparison == MAP_LIGHT_COMPARISON::SOURCE_IMPORT)
	{
		lights = !marioLighting && m_pMapLightComparisonGate ? m_pMapLightComparisonGate : m_pMapLightComparisonSource;

		if (m_bCompositionMapLightPreviewActive && m_pMapLightComparisonPopup)
		{
			lights = m_pMapLightComparisonPopup;
		}
	}

	if (m_eMapLightComparison == MAP_LIGHT_COMPARISON::DISABLED)
	{
		lights.reset();
	}

	add(bool(lights));

	// 판단 1. lights의 멤버 Get_Document에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!lights)
	{
		return hash;
	}

	const auto& document = lights->Get_Document();

	add(document.Get_AreaId());
	add(document.Get_Lights().size());

	for (const auto& light : document.Get_Lights())
	{
		add(light.lightId);
		add(light.enabled);
		add(static_cast<uint32_t>(light.kind));
		add(static_cast<uint32_t>(light.receiver));
		add(light.staticShadowChannel);
		add(light.position.x);
		add(light.position.y);
		add(light.position.z);
		add(light.rotationDegrees.x);
		add(light.rotationDegrees.y);
		add(light.rotationDegrees.z);
		add(light.radiusMeters);
		add(light.falloffExponent);
		add(light.innerConeDegrees);
		add(light.outerConeDegrees);
		add(light.color.x);
		add(light.color.y);
		add(light.color.z);
		add(light.color.w);
		add(light.brightness);
	}

	return hash;
}

// staged의 내용을 m_pMapLightPresentation로 이동해 보관한다. staged가 관리하는 상태의 준비를 Load_Runtime에 맡긴다.
bool_t CLevel_KoukuSaydonArena::Reload_MapLights()
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Level.Kouku.MapLights.Load");
	auto staged = std::make_shared<CMapLightPresentationRuntime>();

	// 판단 1. 새 런타임 조명을 후보에 먼저 읽는다. 저작 미리보기가 조명을 점유하고 있으면 런타임 갱신으로 해당 표시를
	// 먼저 무효화하지 않는다.
	if (!staged->Load_Runtime(string(KOUKUSAYDON_AREA_ID)))
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena] " + staged->Get_Status() + "\n").c_str());
		return false;
	}

	OutputDebugStringA((staged->Get_Status() + "\n").c_str());

	if (!m_pMapLightAuthoringOverride)
	{
		Debug_InvalidateCompositionMapLights();
	}

	m_pMapLightPresentation = std::move(staged);

	return true;
}

void CLevel_KoukuSaydonArena::Submit_EntranceTriggerMarkers()
{
	// CProfilerScope profile(CGameInstance::Get().Get_Profiler(), "Level.Kouku.Markers.Prepare");
	if (CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return;
	}

	Submit_Gate3Auras();
	Submit_JokerTargetMarker();

	for (auto& marker : m_EntranceTriggerMarkers)
	{
		if (marker.retired)
		{
			continue;
		}

		// 판단 1. 고정 표식의 전체 범위를 기존 반경 8 m 구 안에 둔다.
		const float3_t center{marker.rootWorld._41, marker.rootWorld._42, marker.rootWorld._43};
		const bool_t visible = CEffectPresentationService::Is_WorldPresentationVisible(center, 8.f, marker.active);

		if (!visible)
		{
			if (marker.active && marker.handle.Is_Valid())
			{
				(void)CEffectPresentationService::Submit_LevelPlacementSample(marker.handle, false);
			}

			marker.active = false;
			continue;
		}

		const bool_t firstSample = !marker.started;

		if (firstSample)
		{
			// 오브젝트 순회가 끝났으므로 로더가 준비한 대상을 재사용해 이
			// 표식만 적용한다. 대기 중인 다른 게임플레이 큐는 그대로 둔다.
			EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
			desc.iLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
			desc.strPlacementId = "kouku.entrance.trigger." + marker.placementId;
			desc.strEffectAssetId = "effect.world.move_destination";
			desc.RootWorld = marker.rootWorld;
			desc.bExternallySampled = true;
			string status;

			if (!CEffectPresentationService::Spawn_LevelPlacement(desc, marker.handle, status))
			{
				marker.retired = true;
				OutputDebugStringA(("[KoukuEntranceMarker] " + marker.placementId + ": " + status + "\n").c_str());
				continue;
			}

			CEffectPresentationService::Commit_PendingWorldRootSpawns({marker.handle});
			marker.started = true;
		}

		const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER provider =
			[root = marker.rootWorld](f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& sample, string& status)
		{
			sample.RootWorld = root;
			sample.SourceAnchorWorlds.clear();
			status.clear();
			return true;
		};

		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Add_Counter(EProfilerCounter::EffectMarkerSamples);

			if (firstSample || !marker.active)
			{
				profiler->Add_Counter(EProfilerCounter::EffectMarkerHistoryRequests);
			}
		}

		const bool_t sampled = CEffectPresentationService::Seek_WorldRoot(
			marker.handle,
			marker.seconds,
			provider,
			firstSample || !marker.active);
		const HRESULT submitted =
			sampled ? CEffectPresentationService::Submit_LevelPlacementSample(marker.handle, true) : E_FAIL;

		if (S_OK != submitted)
		{
			CEffectPresentationService::Stop_WorldRoot(marker.handle);
			marker.handle = {};
			marker.retired = true;
			marker.active = false;
			OutputDebugStringA(("[KoukuEntranceMarker] Sample/submission failed: " + marker.placementId + ": " +
								CEffectPresentationService::Get_Status() + "\n")
								   .c_str());
			continue;
		}

		marker.active = true;
	}
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Refresh_SharedPresentation(KoukuSaydonPresentationPlayer.cpp)
bool_t CLevel_KoukuSaydonArena::Sample_CompositionCamera(
	const string_view shotId,
	const float seconds,
	const float3_t& offset,
	const string_view ownerKey,
	const uint32_t durationMs,
	const bool_t preview)
{
	constexpr uint64_t owner = 0x4b4f554b55434f4dull;

	// 판단 1. seconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pCamera || ownerKey.empty() || !std::isfinite(seconds) || seconds < 0.f || durationMs == 0u ||
		!std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(offset.z))
	{
		return false;
	}

	if (!Is_CompositionCameraEnabled())
	{
		return false;
	}

	const bool serverEncore = m_ServerEncoreView && shotId == "kouku.bingo.encore.camera.1";

	if (preview && !serverEncore)
	{
		string status;

		if (!Ensure_CameraShotAuthoring(status))
		{
			return false;
		}
	}

	const auto& shots = preview && !serverEncore ? m_AuthoringCameraShots : m_CameraShots;
	const auto found = std::find_if(
		shots.begin(),
		shots.end(),
		[shotId](const auto& shot)
		{
			return shot.strShotId == shotId;
		});

	if (found == shots.end() || durationMs < found->iBlendInMs)
	{
		return false;
	}

	if (!preview &&
		!Is_SequenceCameraAudience(
			found->strSequenceInstanceId,
			(m_Replication.Get_CameraPlayerSnapshot() ? m_Replication.Get_CameraPlayerSnapshot()->iMarioStage : 0u)))
	{
		return false;
	}

	auto& transition = m_CompositionCamera;

	if (transition.cancelledOwnerKey == ownerKey)
	{
		return false;
	}

	// 1관문 책 연출 행은 카메라가 끝난 뒤에도 월드 연출이 남는다. 다른
	// 숏은 숏 사이 자세 유지까지 포함한 각자의 저작 행 구간을 따른다.
	const bool cameraTrackFinished = shotId == "kouku.gate1.authored.book" && found->hasCameraTrack &&
									 !found->followsPlayer && found->CameraTrack.iDurationMs &&
									 seconds * 1000.f >= float(found->CameraTrack.iDurationMs);

	if (cameraTrackFinished && transition.finishedOwnerKey == ownerKey)
	{
		return true;
	}

	if (transition.ownerKey != ownerKey || transition.returning || seconds + 0.01f < transition.lastSeconds)
	{
		VALTAN_CINEMATIC_CAMERA_POSE current;

		if (serverEncore)
		{
			current = m_ServerEncoreView->heldPose;
		}
		else if (!CCameraTool::Capture_ViewPose(current))
		{
			return false;
		}

		if (!m_pCamera->Begin_PresentationOverride(owner, Engine::CCamera::PRESENTATION_PRIORITY::AUTHORING_PREVIEW))
		{
			return false;
		}

		// Area 숏에서 인계받을 때 현재 화면 자세는 유지하고 이전 소유 상태는 해제한다.
		Release_CameraShot();
		transition.ownerKey = string(ownerKey);
		transition.shotId = string(shotId);
		transition.cinematicTrack = found->hasCameraTrack && !found->followsPlayer;
		transition.cancelledOwnerKey.clear();
		transition.finishedOwnerKey.clear();
		transition.fromPose = current;
		transition.entryPose = current;
		transition.appliedPose = current;
		transition.blendOutMs = found->iBlendOutMs;
		transition.easing = found->eTransitionEasing;
		transition.returnSeconds = 0.f;
		transition.returning = false;
		transition.followAtStart = m_pCamera->Is_FollowEnabled();
	}

	if (cameraTrackFinished)
	{
		// 늦게 합류하거나 탐색한 경우 현재 표시 중인 Area·Composition 카메라 자세에서 시작한다.
		Stop_CompositionCamera();
		transition.finishedOwnerKey = string(ownerKey);
		return true;
	}

	if (!m_pCamera->Is_PresentationOverrideOwnedBy(owner) || m_pCamera->Is_FollowEnabled() != transition.followAtStart)
	{
		Stop_CompositionCamera(true);
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE target{found->vEye, found->vLookAt, found->fFovYDegrees};

	if (serverEncore)
	{
		target = m_ServerEncoreView->heldPose;
	}
	else if (found->hasCameraTrack)
	{
		if (!CValtanCinematicCameraController::Sample_Cue(found->CameraTrack, seconds, target))
		{
			Stop_CompositionCamera(true);
			return false;
		}
	}
	else if (found->followsPlayer)
	{
		const auto transform = m_Replication.Get_CameraTarget();

		// 판단 2. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!transform)
		{
			Stop_CompositionCamera(true);
			return false;
		}

		float3_t player;

		XMStoreFloat3(&player, transform->Get_State(STATE::POSITION));
		target.vEye = float3_t(
			player.x + found->vFollowEyeOffset.x,
			player.y + found->vFollowEyeOffset.y,
			player.z + found->vFollowEyeOffset.z);
		target.vLookAt = float3_t(
			player.x + found->vFollowLookAtOffset.x,
			player.y + found->vFollowLookAtOffset.y,
			player.z + found->vFollowLookAtOffset.z);
	}

	if (!serverEncore)
	{
		target.vEye.x += offset.x;
		target.vEye.y += offset.y;
		target.vEye.z += offset.z;
		target.vLookAt.x += offset.x;
		target.vLookAt.y += offset.y;
		target.vLookAt.z += offset.z;
	}

	VALTAN_CINEMATIC_CAMERA_POSE applied = target;

	if (found->iBlendInMs && !CValtanCinematicCameraController::Sample_BoundedTransition(
								 transition.fromPose,
								 target,
								 found->iBlendInMs,
								 seconds,
								 applied,
								 found->eTransitionEasing))
	{
		Stop_CompositionCamera(true);
		return false;
	}

	if (!(applied.hasUp
			  ? m_pCamera->Apply_PresentationPoseWithUp(
					owner,
					applied.vEye,
					applied.vLookAt,
					applied.vUp,
					applied.fFovYDegrees)
			  : m_pCamera->Apply_PresentationPose(owner, applied.vEye, applied.vLookAt, applied.fFovYDegrees)))
	{
		Stop_CompositionCamera(true);
		return false;
	}

	transition.appliedPose = applied;
	transition.lastSeconds = seconds;

	return true;
}

// 쿠크 합성 미리보기에서 사용할 카메라가 존재하고 추적 기능을 사용할 때만 카메라가 활성이라고 판단한다.
bool_t CLevel_KoukuSaydonArena::Is_CompositionCameraEnabled() const
{
	return m_pCamera && m_pCamera->Is_FollowEnabled();
}

bool_t CLevel_KoukuSaydonArena::Is_CinematicPresentationActive() const
{
	if (m_bSequenceCombatPending)
	{
		return true;
	}

	// 판단 1. m_pCamera의 멤버 Is_PresentationOverrideOwnedBy에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pCamera)
	{
		return false;
	}

	// 판단 2. 고정 또는 추적 전투 구도만으로는 컷신이 아니다. 소유자가 있고 재생 시간이 정해진 트랙만 컷신으로 분류한다.
	if (m_CompositionCamera.cinematicTrack && !m_CompositionCamera.ownerKey.empty() &&
		m_pCamera->Is_PresentationOverrideOwnedBy(0x4b4f554b55434f4dull))
	{
		return true;
	}

	if (!m_bCameraShotHeld || !m_pCamera->Is_PresentationOverrideOwnedBy(KOUKUSAYDON_CAMERA_SHOT_OWNER_ID))
	{
		return false;
	}

	const auto shot = std::find_if(
		m_CameraShots.begin(),
		m_CameraShots.end(),
		[this](const auto& value)
		{
			return value.strShotId == m_strActiveCameraShotId;
		});

	return shot != m_CameraShots.end() && shot->hasCameraTrack && !shot->followsPlayer &&
		   !shot->strSequenceInstanceId.empty() && m_SequencePlayer.Is_Playing(shot->strSequenceInstanceId);
}

// m_bSequenceCombatPending 조건이 켜진 경우 true를 반환한다.
bool_t CLevel_KoukuSaydonArena::Is_CinematicInputBlocked() const
{
	// 판단 1. 전투 전환 대기 중에는 입력을 막는다. 컷신 샷이 실제 카메라를 점유한 동안에는 그 샷의 게임 입력 허용
	// 정책으로 판단한다.
	if (m_bSequenceCombatPending)
	{
		return true;
	}

	if (!Is_CinematicPresentationActive())
	{
		return false;
	}

	if (m_pCamera && m_CompositionCamera.cinematicTrack && !m_CompositionCamera.ownerKey.empty() &&
		m_pCamera->Is_PresentationOverrideOwnedBy(0x4b4f554b55434f4dull))
	{
		return !CinematicShotAllowsGameplay(m_CompositionCamera.shotId);
	}

	if (m_pCamera && m_bCameraShotHeld && m_pCamera->Is_PresentationOverrideOwnedBy(KOUKUSAYDON_CAMERA_SHOT_OWNER_ID))
	{
		return !CinematicShotAllowsGameplay(m_strActiveCameraShotId);
	}

	return true;
}

bool_t CLevel_KoukuSaydonArena::Should_HideCinematicPlayers() const
{
	if (!Is_CinematicPresentationActive())
	{
		return false;
	}

	if (m_pCamera && m_CompositionCamera.cinematicTrack && !m_CompositionCamera.ownerKey.empty() &&
		m_pCamera->Is_PresentationOverrideOwnedBy(0x4b4f554b55434f4dull))
	{
		return !CinematicShotShowsPlayers(m_CompositionCamera.shotId);
	}

	if (m_pCamera && m_bCameraShotHeld && m_pCamera->Is_PresentationOverrideOwnedBy(KOUKUSAYDON_CAMERA_SHOT_OWNER_ID))
	{
		return !CinematicShotShowsPlayers(m_strActiveCameraShotId);
	}

	// 판단 1. 허용된 서버 시퀀스가 다음 카메라 행을 시작하는 사이에도 플레이어 표시를
	// 유지한다. P5에는 앞 관문 클리어도 들어 있으므로 공백에는
	// 숨기고 지정한 입장 숏에서만 드러낸다. 알 수 없는 장면도 숨긴다.
	const auto& raid = m_Replication.Get_KoukuRaidState();

	if (raid.ePhase == LostArk::Shared::KOUKUSAYDON_RAID_PHASE::CINEMATIC &&
		raid.strSequenceCompositionId == "boss.composition.koukusaydon.sequencer")
	{
		const string_view pattern = raid.strSequencePatternId;

		if (pattern == "KOUKUSAYDON_G1_PATTERN_4" || pattern == "KOUKUSAYDON_G1_PATTERN_6" ||
			pattern == "KOUKUSAYDON_G1_PATTERN_7")
		{
			return false;
		}
	}

	return true;
}

// 시네마틱 상태가 요구하는 플레이어 숨김 여부를 계산해 현재 유효한 각 캐릭터의 월드 표현 억제 상태를 맞춘다.
void CLevel_KoukuSaydonArena::Sync_CinematicPlayerVisibility()
{
	const bool_t suppressed = Should_HideCinematicPlayers();

	for (const auto& player : m_NameplatePlayers)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto character = player.pCharacter.lock())
		{
			character->Set_CinematicPresentationSuppressed(suppressed);
		}
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Submit_WorldPresentation
void CLevel_KoukuSaydonArena::Trace_CinematicPresentation(const string_view renderingProfile)
{
	const auto& raid = m_Replication.Get_KoukuRaidState();
	const string key = std::to_string(Is_CinematicPresentationActive()) + ":" +
					   std::to_string(m_iCinematicSuppressedCount) + ":" + std::to_string(raid.iRunEpoch) + ":" +
					   std::to_string(static_cast<int>(raid.ePhase)) + ":" + raid.strGateId + ":" +
					   raid.strSequencePatternId + ":" + m_CompositionCamera.ownerKey + ":" + m_strActiveCameraShotId +
					   ":" + string(renderingProfile) + ":" + m_strGatePresentationProfileId;

	// 판단 1. 같은 컷신 상태를 프레임마다 기록하지 않도록 진단 키가 바뀐 경우만 배치를 센다. 표시 여부를 읽을 수 없는
	// 배치는 숨김과 구분해 집계한다.
	if (key == m_strCinematicDiagnosticKey)
	{
		return;
	}

	m_strCinematicDiagnosticKey = key;
	size_t visible = 0u, unknown = 0u;

	for (const auto& entry : m_MapAssetManager.Get_Placements())
	{
		bool_t shown = false;

		if (!CMapAssetManager::Try_GetRuntimeVisible(entry, shown))
		{
			++unknown;
		}
		else if (shown)
		{
			++visible;
		}
	}

	ostringstream detail;
	detail << "cinematic=" << Is_CinematicPresentationActive() << " playersHidden=" << Should_HideCinematicPlayers()
		   << " pending=" << m_bSequenceCombatPending << " raidEpoch=" << raid.iRunEpoch
		   << " phase=" << static_cast<int>(raid.ePhase) << " gate=" << raid.strGateId
		   << " sequence=" << raid.strSequencePatternId << " scene=" << renderingProfile
		   << " gateScene=" << m_strGatePresentationProfileId << " mapVisible=" << visible
		   << " mapTotal=" << m_MapAssetManager.Get_Placements().size() << " mapUnknown=" << unknown << " lightsBase="
		   << (m_pMapLightPresentation ? m_pMapLightPresentation->Get_Document().Get_Lights().size() : 0u)
		   << " lightsGate="
		   << (m_pGateMapLightPresentation ? m_pGateMapLightPresentation->Get_Document().Get_Lights().size() : 0u)
		   << " lightGateIndex=" << m_iGateLightingIndex << " lightAuthoring=" << bool(m_pMapLightAuthoringOverride)
		   << " cameraOwner=" << m_CompositionCamera.ownerKey << " cameraShot=" << m_CompositionCamera.shotId
		   << " areaShot=" << m_strActiveCameraShotId << " cameraReturning=" << m_CompositionCamera.returning
		   << " fade=" << m_fTriggerMoveFadeAlpha << " fadeHeld=" << m_bSequenceCombatFadeHeld
		   << " stageAreas=" << m_CinematicStageAreas.size() << " stageSuppressed=" << m_iCinematicSuppressedCount
		   << " stageKept=";
	{
		// 유지한 각 구역의 중심 x,z를 기록해 컷신이 어떤 무대를 표시했는지 한 줄에서 확인한다.
		bool_t anyKept = false;

		for (size_t area = 0u; area < m_CinematicKeptAreas.size() && area < m_CinematicStageAreas.size(); ++area)
		{
			if (0u == m_CinematicKeptAreas[area])
			{
				continue;
			}

			const CINEMATIC_STAGE_AREA& bounds = m_CinematicStageAreas[area];
			detail << (anyKept ? "|" : "") << static_cast<int>(std::lround((bounds.fMinX + bounds.fMaxX) * 0.5f)) << ","
				   << static_cast<int>(std::lround((bounds.fMinZ + bounds.fMaxZ) * 0.5f));
			anyKept = true;
		}

		if (!anyKept)
		{
			detail << "none";
		}
	}
	detail << " lightComposition=" << m_bCompositionMapLightPreviewActive;
	CNetworkManager::Get().Record_SessionEvent("kouku.cinematic.transition", detail.str());
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_GateCommandResults
void CLevel_KoukuSaydonArena::Stop_CompositionCamera(const bool_t force)
{
	auto& transition = m_CompositionCamera;

	// 판단 1. 앙코르 소리의 잔향과 서버 관문 인계가 끝나기 전에 저작 카메라가 먼저 종료한다.
	// F6나 중단 명령은 카메라 점유를 즉시 해제할 수 있다.
	if (!force && m_ServerEncoreView && transition.shotId == "kouku.bingo.encore.camera.1")
	{
		return;
	}

	transition.finishedOwnerKey.clear();

	if (transition.ownerKey.empty())
	{
		return;
	}

	if (force)
	{
		// F6로 카메라 재생을 잠시 멈춘다. 추적으로 복귀하면 같은 행을 다시 이어갈 수 있다.
		transition.cancelledOwnerKey = m_pCamera && !m_pCamera->Is_FollowEnabled() ? string() : transition.ownerKey;

		if (m_pCamera)
		{
			auto pose = transition.appliedPose;

			if (m_pCamera->Is_FollowEnabled())
			{
				(void)Resolve_CompositionFollowPose(pose);
				(void)m_pCamera
					->End_PresentationOverrideToPose(0x4b4f554b55434f4dull, pose.vEye, pose.vLookAt, pose.fFovYDegrees);
			}
			else
			{
				(void)m_pCamera->End_PresentationOverrideAtCurrentPose(0x4b4f554b55434f4dull);
			}
		}

		transition.ownerKey.clear();
		transition.returning = false;
		return;
	}

	if (!transition.returning)
	{
		transition.fromPose = transition.appliedPose;
		transition.returning = true;
		transition.returnSeconds = 0.f;
	}
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Resolve_OccurrenceWorldPivot(KoukuSaydonPresentationPlayer_Occurrence.cpp)
// std::string(instanceId), out, emissionIndex를 m_SequencePlayer.Try_GetSequencePivot에 넘긴다.
bool_t CLevel_KoukuSaydonArena::Try_GetCompositionWorldPivot(
	const string_view instanceId,
	float4x4_t& out,
	const string_view occurrenceId,
	const uint32_t emissionIndex,
	const string& bone,
	const bool_t boneRotation,
	const string& effectTrackId) const
{
	if (!m_CompositionWorldPreviewCues.empty())
	{
		const CWorldSequencePlayer* selected = nullptr;

		// 판단 1. 같은 시퀀스를 여러 번 배치할 수 있어 인스턴스와 발생 ID를 함께 확인한다. 후보가 둘이면 어느 기준점인지
		// 결정할 수 없으므로 실패한다.
		for (const auto& [id, playback] : m_CompositionWorldPreviewCues)
		{
			if ((occurrenceId.empty() || id == occurrenceId) && playback.cue.instanceId == instanceId &&
				playback.player->Has_ActiveInstances())
			{
				if (selected)
				{
					return false;
				}

				selected = playback.player.get();
			}
		}

		return selected && CompositionWorldPivot(
							   *selected,
							   string(instanceId),
							   out,
							   emissionIndex,
							   bone,
							   boneRotation,
							   effectTrackId);
	}

	return m_SequencePlayer
		.Try_GetSequencePivot(string(instanceId), out, emissionIndex, bone, boneRotation, effectTrackId);
}

// 호출 위치 · CLevel_KoukuSaydonArena::Create_CameraShot
// m_bCameraAuthoringLoaded 조건이 켜진 경우 true를 반환한다. outStatus를 Reload_CameraShotAuthoring에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CLevel_KoukuSaydonArena::Ensure_CameraShotAuthoring(string& outStatus)
{
	// 판단 1. 한번 읽은 카메라 저작본은 재사용하고 이전 읽기 시도가 실패했으면 그 사유를 돌려준다. 프레임 조회에서
	// 실패한 파일을 매번 다시 열지 않는다.
	if (m_bCameraAuthoringLoaded)
	{
		return true;
	}

	if (m_bCameraAuthoringLoadAttempted)
	{
		outStatus = m_strCameraAuthoringLoadFailure;
		return false;
	}

	return Reload_CameraShotAuthoring(outStatus);
}

// 호출 위치 · CLevel_KoukuSaydonArena::Ensure_CameraShotAuthoring
// staged의 내용을 m_AuthoringCameraShots로 이동해 보관한다.
bool_t CLevel_KoukuSaydonArena::Reload_CameraShotAuthoring(string& outStatus)
{
	// 판단 1. 저장하지 않은 샷이 하나라도 남으면 다시 읽기를 거절한다. 디스크 원본을 확인하려는 동작으로 현재 카메라
	// 편집이 사라지지 않게 한다.
	if (!m_DirtyCameraShotIds.empty())
	{
		outStatus = "Save the Camera draft before Reload Cameras; unsaved shots were preserved.";
		return false;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.CameraAuthoring.Load");
	m_bCameraAuthoringLoadAttempted = true;

	const auto fail = [&](string reason)
	{
		m_strCameraAuthoringLoadFailure = std::move(reason);
		outStatus = m_strCameraAuthoringLoadFailure;
		return false;
	};
	const auto path = Camera_AuthoringPath();
	error_code error;
	string text;

	if (std::filesystem::exists(path, error))
	{
		const auto bytes = std::filesystem::file_size(path, error);

		if (error || bytes > 2u * 1024u * 1024u)
		{
			return fail("Camera authoring source exceeds 2 MiB or cannot be read.");
		}

		if (bytes == 0u)
		{
			return fail("Camera authoring source is empty or unreadable.");
		}

		ifstream input(path, std::ios::binary);

		if (!input)
		{
			return fail("Cannot open Camera authoring source.");
		}

		text.resize(static_cast<size_t>(bytes));
		input.read(text.data(), static_cast<std::streamsize>(text.size()));

		if (!input || input.peek() != std::char_traits<char>::eof())
		{
			return fail("Camera authoring source changed while reading or is unreadable.");
		}
	}
	else if (error)
	{
		return fail("Cannot inspect Camera authoring source.");
	}

	vector<KOUKU_CAMERA_SHOT> staged;

	if (!Parse_CameraShots(text.empty() ? Camera_EmptyDocument() : text, staged, outStatus))
	{
		return fail(outStatus);
	}

	m_AuthoringCameraShots = std::move(staged);
	m_strCameraAuthoringBaseline = std::move(text);
	m_bCameraAuthoringLoaded = true;
	m_strCameraAuthoringLoadFailure.clear();

	return true;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_CameraWindow(KoukuSaydonActionWorkbench_Camera.cpp)
// Camera_EmptyDocument()를 JSON 값 root으로 해석한다. 해석 오류는 ignored에 전달한다.
bool_t CLevel_KoukuSaydonArena::Create_CameraShot(const string_view name, string& outShotId, string& outStatus)
{
	if (!Ensure_CameraShotAuthoring(outStatus))
	{
		return false;
	}

	// 판단 1. 카메라 샷은 최대 128개다. 여유가 있으면 사용하지 않는 안정 ID를 찾아 발급하므로 샷을 삭제한 뒤에도
	// 기존 편집 대상을 덮지 않는다.
	if (m_AuthoringCameraShots.size() >= CAMERA_SHOT_MAX_COUNT)
	{
		outStatus = "Camera shot limit is 128.";
		return false;
	}

	KOUKU_CAMERA_SHOT shot;

	for (uint32_t ordinal = 1u; ordinal <= CAMERA_SHOT_MAX_COUNT + 1u; ++ordinal)
	{
		shot.strShotId = "camera.kouku.pattern." + std::to_string(ordinal);

		if (std::none_of(
				m_AuthoringCameraShots.begin(),
				m_AuthoringCameraShots.end(),
				[&](const auto& item)
				{
					return item.strShotId == shot.strShotId;
				}))
		{
			break;
		}
	}

	shot.strDisplayName = string(name);
	shot.bPatternOnly = true;
	shot.eTransitionEasing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	shot.iBlendInMs = 500u;
	shot.iBlendOutMs = 500u;
	shot.vHalfExtents = float3_t(1.f, 1.f, 1.f);
	VALTAN_CINEMATIC_CAMERA_POSE pose;

	if (!CCameraTool::Capture_ViewPose(pose))
	{
		outStatus = "Current Camera pose is unavailable.";
		return false;
	}

	shot.vEye = pose.vEye;
	shot.vLookAt = pose.vLookAt;
	shot.fFovYDegrees = pose.fFovYDegrees;
	shot.CameraTrack = CameraShot_ToCue(shot);
	shot.CameraTrack.Keyframes.front().vUp = pose.vUp;
	shot.CameraTrack.Keyframes.front().hasUp = true;
	shot.hasCameraTrack = true;
	DATA_JSON_VALUE root;
	string ignored;
	(void)CDataJson::Parse(Camera_EmptyDocument(), root, ignored);

	auto fields = root.Get_Object();
	fields["shots"] = DATA_JSON_VALUE::Array({Camera_ShotJson(shot, nullptr)});
	vector<KOUKU_CAMERA_SHOT> validated;

	if (!Parse_CameraShots(Camera_JsonText(DATA_JSON_VALUE::Object(std::move(fields))), validated, outStatus))
	{
		return false;
	}

	outShotId = shot.strShotId;
	m_DirtyCameraShotIds.insert(shot.strShotId);
	m_AuthoringCameraShots.push_back(std::move(shot));
	outStatus = "Camera created in the authoring draft. Set Camera Pos, then Save Camera.";

	return true;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_RecoveryCameraActions(KoukuSaydonActionWorkbench_Camera.cpp)
bool_t CLevel_KoukuSaydonArena::Import_RecoveryCameraShot(
	const string& effectId,
	const string& cameraId,
	const float4x4_t& root,
	const float aspect,
	string& outShotId,
	string& outStatus)
{
	if (!Ensure_CameraShotAuthoring(outStatus))
	{
		return false;
	}

	if (m_AuthoringCameraShots.size() >= CAMERA_SHOT_MAX_COUNT)
	{
		outStatus = "Camera shot limit is 128. Existing cameras were preserved.";
		return false;
	}

	EFFECT_CAMERA_ROW source;
	KOUKU_CAMERA_SHOT shot;

	// 판단 1. ALT V의 원본은 읽기 전용이다. 현재 Boss frame에서 변환한 WORLD 키를 새 Area shot
	// draft로 소유하며 source effect는 stable shot ID, cut은 displayName/원본 key
	// ID로 남긴다.
	if (!CEffectRecoveryCamera::Load_Resource(effectId, cameraId, source, outStatus) ||
		!CEffectRecoveryCamera::Build_WorldCue(source, root, aspect, shot.CameraTrack, outStatus))
	{
		return false;
	}

	if (std::any_of(
			shot.CameraTrack.Keyframes.begin(),
			shot.CameraTrack.Keyframes.end(),
			[](const auto& key)
			{
				return key.cutBefore;
			}))
	{
		outStatus = "This Camera has internal cuts unsupported by Area Camera. Source keys were preserved.";
		return false;
	}

	for (uint32_t ordinal = 1u; ordinal <= CAMERA_SHOT_MAX_COUNT + 1u; ++ordinal)
	{
		shot.strShotId = "camera.import." + effectId + "." + std::to_string(ordinal);

		if (std::none_of(
				m_AuthoringCameraShots.begin(),
				m_AuthoringCameraShots.end(),
				[&](const auto& item)
				{
					return item.strShotId == shot.strShotId;
				}))
		{
			break;
		}
	}

	shot.strDisplayName = cameraId;
	shot.CameraTrack.strCueId = shot.strShotId;
	shot.hasCameraTrack = true;
	shot.bPatternOnly = true;
	shot.iDefaultHoldMs = shot.CameraTrack.iDurationMs;
	shot.vHalfExtents = {1.f, 1.f, 1.f};

	const auto& first = shot.CameraTrack.Keyframes.front();
	shot.vEye = first.vEye;
	shot.vLookAt = first.vLookAt;
	shot.fFovYDegrees = first.fFovYDegrees;
	shot.vCenter = {root._41, root._42, root._43};
	DATA_JSON_VALUE document;
	string ignored;
	(void)CDataJson::Parse(Camera_EmptyDocument(), document, ignored);

	auto fields = document.Get_Object();
	fields["shots"] = DATA_JSON_VALUE::Array({Camera_ShotJson(shot, nullptr)});
	vector<KOUKU_CAMERA_SHOT> checked;

	if (!Parse_CameraShots(Camera_JsonText(DATA_JSON_VALUE::Object(std::move(fields))), checked, outStatus))
	{
		return false;
	}

	outShotId = shot.strShotId;
	m_DirtyCameraShotIds.insert(shot.strShotId);
	m_AuthoringCameraShots.push_back(std::move(shot));
	outStatus = "Imported exact Camera keys into a new Area draft. Save Camera, then save the composition.";

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Capture_CameraShot
bool_t CLevel_KoukuSaydonArena::Update_CameraShot(const KOUKU_CAMERA_SHOT& shot, string& outStatus)
{
	if (!Ensure_CameraShotAuthoring(outStatus))
	{
		return false;
	}

	const auto found = std::find_if(
		m_AuthoringCameraShots.begin(),
		m_AuthoringCameraShots.end(),
		[&](const auto& value)
		{
			return value.strShotId == shot.strShotId;
		});

	// 판단 1. m_AuthoringCameraShots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_AuthoringCameraShots.end())
	{
		outStatus = "Camera shot was not found.";
		return false;
	}

	// 실제 적용할 트랙의 키 시각과 방향까지 검증한다.
	DATA_JSON_VALUE root;
	string ignored;
	(void)CDataJson::Parse(Camera_EmptyDocument(), root, ignored);

	auto fields = root.Get_Object();
	fields["shots"] = DATA_JSON_VALUE::Array({Camera_ShotJson(shot, nullptr)});
	vector<KOUKU_CAMERA_SHOT> validated;

	if (!Parse_CameraShots(Camera_JsonText(DATA_JSON_VALUE::Object(std::move(fields))), validated, outStatus))
	{
		return false;
	}

	auto adjusted = shot;

	if (adjusted.followsPlayer && !found->followsPlayer)
	{
		const auto character = m_Replication.Get_LocalCharacter();

		// 판단 2. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!character || !character->Get_Transform())
		{
			outStatus = "PLAYER anchor requires the local replicated Character.";
			return false;
		}

		float3_t position;

		XMStoreFloat3(&position, character->Get_Transform()->Get_State(STATE::POSITION));
		adjusted.vFollowEyeOffset =
			float3_t(shot.vEye.x - position.x, shot.vEye.y - position.y, shot.vEye.z - position.z);
		adjusted.vFollowLookAtOffset =
			float3_t(shot.vLookAt.x - position.x, shot.vLookAt.y - position.y, shot.vLookAt.z - position.z);
	}

	*found = adjusted;
	m_DirtyCameraShotIds.insert(shot.strShotId);
	outStatus = "Camera draft changed. Save Camera writes the Area source.";

	return true;
}

// 카메라 샷 저작 상태를 먼저 준비하고 현재 카메라에서 잡은 값을 편집 중인 샷에 반영한다.
bool_t CLevel_KoukuSaydonArena::Capture_CameraShot(const string_view shotId, string& outStatus)
{
	if (!Ensure_CameraShotAuthoring(outStatus))
	{
		return false;
	}

	const auto found = std::find_if(
		m_AuthoringCameraShots.begin(),
		m_AuthoringCameraShots.end(),
		[&](const auto& value)
		{
			return value.strShotId == shotId;
		});

	// 판단 1. m_AuthoringCameraShots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_AuthoringCameraShots.end())
	{
		outStatus = "Camera shot was not found.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose;

	if (!CCameraTool::Capture_ViewPose(pose))
	{
		outStatus = "Current Camera pose is unavailable.";
		return false;
	}

	auto shot = *found;
	shot.vEye = pose.vEye;
	shot.vLookAt = pose.vLookAt;
	shot.fFovYDegrees = pose.fFovYDegrees;
	shot.hasCameraTrack = false;

	if (shot.followsPlayer)
	{
		const auto character = m_Replication.Get_LocalCharacter();

		// 판단 2. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!character || !character->Get_Transform())
		{
			outStatus = "PLAYER capture requires the local replicated Character.";
			return false;
		}

		float3_t position;

		XMStoreFloat3(&position, character->Get_Transform()->Get_State(STATE::POSITION));
		shot.vFollowEyeOffset = float3_t(pose.vEye.x - position.x, pose.vEye.y - position.y, pose.vEye.z - position.z);
		shot.vFollowLookAtOffset =
			float3_t(pose.vLookAt.x - position.x, pose.vLookAt.y - position.y, pose.vLookAt.z - position.z);
	}

	return Update_CameraShot(shot, outStatus);
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Make_DedicatedCameraShot(KoukuSaydonActionWorkbench_Camera.cpp)
bool_t CLevel_KoukuSaydonArena::Duplicate_CameraShot(
	const string_view sourceShotId, const string_view name, string& outShotId, string& outStatus)
{
	if (!Ensure_CameraShotAuthoring(outStatus))
	{
		return false;
	}

	const auto source = std::find_if(
		m_AuthoringCameraShots.begin(),
		m_AuthoringCameraShots.end(),
		[&](const auto& value)
		{
			return value.strShotId == sourceShotId;
		});

	// 판단 1. m_AuthoringCameraShots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (source == m_AuthoringCameraShots.end())
	{
		outStatus = "Camera shot was not found.";
		return false;
	}

	if (m_AuthoringCameraShots.size() >= CAMERA_SHOT_MAX_COUNT)
	{
		outStatus = "Camera shot limit is 128.";
		return false;
	}

	auto shot = *source;

	for (uint32_t ordinal = 1u; ordinal <= CAMERA_SHOT_MAX_COUNT + 1u; ++ordinal)
	{
		shot.strShotId = "camera.kouku.pattern." + std::to_string(ordinal);

		if (std::none_of(
				m_AuthoringCameraShots.begin(),
				m_AuthoringCameraShots.end(),
				[&](const auto& item)
				{
					return item.strShotId == shot.strShotId;
				}))
		{
			break;
		}
	}

	// 복사본은 Sequence 박스 하나에 속한다. Area 트리거는 기존 원본 숏을 계속 재생한다.
	shot.strDisplayName = string(name);
	shot.bPatternOnly = true;
	shot.strSequenceInstanceId.clear();

	if (shot.hasCameraTrack)
	{
		shot.CameraTrack.strCueId = shot.strShotId;
	}

	DATA_JSON_VALUE root;
	string ignored;
	(void)CDataJson::Parse(Camera_EmptyDocument(), root, ignored);

	auto fields = root.Get_Object();
	fields["shots"] = DATA_JSON_VALUE::Array({Camera_ShotJson(shot, nullptr)});
	vector<KOUKU_CAMERA_SHOT> validated;

	if (!Parse_CameraShots(Camera_JsonText(DATA_JSON_VALUE::Object(std::move(fields))), validated, outStatus))
	{
		return false;
	}

	outShotId = shot.strShotId;
	m_DirtyCameraShotIds.insert(shot.strShotId);
	m_AuthoringCameraShots.push_back(std::move(shot));
	outStatus = "Dedicated Camera shot created in the draft. Save Camera writes it to the Area source.";

	return true;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Make_DedicatedCameraShot(KoukuSaydonActionWorkbench_Camera.cpp)
bool_t CLevel_KoukuSaydonArena::Discard_UnsavedCameraShot(const string_view shotId, string& outStatus)
{
	vector<KOUKU_CAMERA_SHOT> saved;

	if (!Parse_CameraShots(
			m_strCameraAuthoringBaseline.empty() ? Camera_EmptyDocument() : m_strCameraAuthoringBaseline,
			saved,
			outStatus))
	{
		return false;
	}

	// 판단 1. m_AuthoringCameraShots에서 strShotId가 shotId와 일치하는 원소만 지운다.
	if (std::any_of(
			saved.begin(),
			saved.end(),
			[&](const auto& shot)
			{
				return shot.strShotId == shotId;
			}))
	{
		outStatus = "A saved Camera shot is never discarded here.";
		return false;
	}

	std::erase_if(
		m_AuthoringCameraShots,
		[&](const auto& shot)
		{
			return shot.strShotId == shotId;
		});
	m_DirtyCameraShotIds.erase(string(shotId));

	return true;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_CameraWindow(KoukuSaydonActionWorkbench_Camera.cpp)
// Ensure_CameraShotAuthoring(outStatus) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_AuthoringCameraShots로 이동해 보관한다. 입력 outStatus와 m_strCameraAuthoringBaseline, text를 CMapTool::Save_CameraShotDocumentAtomic에 전달한다.
bool_t CLevel_KoukuSaydonArena::Save_CameraShots(string& outStatus)
{
	if (!Ensure_CameraShotAuthoring(outStatus))
	{
		return false;
	}

	// 판단 1. m_DirtyCameraShotIds에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_DirtyCameraShotIds.empty())
	{
		outStatus = "Camera source is already saved.";
		return true;
	}

	DATA_JSON_VALUE root;

	if (!CDataJson::Parse(
			m_strCameraAuthoringBaseline.empty() ? Camera_EmptyDocument() : m_strCameraAuthoringBaseline,
			root,
			outStatus))
	{
		return false;
	}

	auto fields = root.Get_Object();
	auto rows = root.Find("shots")->Get_Array();

	// 판단 2. rows에 넣을 값은 m_AuthoringCameraShots의 각 항목에서 가져온다.
	for (const auto& shot : m_AuthoringCameraShots)
	{
		if (!m_DirtyCameraShotIds.contains(shot.strShotId))
		{
			continue;
		}

		auto found = std::find_if(
			rows.begin(),
			rows.end(),
			[&](const auto& row)
			{
				return row.Find("shotId")->Get_String() == shot.strShotId;
			});

		// 판단 2-1. rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 rows에 결과를 추가한다.
		if (found == rows.end())
		{
			rows.push_back(Camera_ShotJson(shot, nullptr));
		}
		else
		{
			*found = Camera_ShotJson(shot, &*found);
		}
	}

	const double revision = root.Find("revision")->Get_Number();

	if (revision >= 4294967295.0)
	{
		outStatus = "Camera revision is exhausted.";
		return false;
	}

	fields["shots"] = DATA_JSON_VALUE::Array(std::move(rows));
	fields["revision"] = DATA_JSON_VALUE::Number(revision + 1.0);

	const auto text =
		Camera_JsonText(DATA_JSON_VALUE::Object(std::move(fields), root.Get_ObjectInsertionOrder())) + "\n";
	vector<KOUKU_CAMERA_SHOT> staged;

	if (!Parse_CameraShots(text, staged, outStatus) ||
		!CMapTool::Save_CameraShotDocumentAtomic(Camera_AuthoringPath(), m_strCameraAuthoringBaseline, text, outStatus))
	{
		return false;
	}

	m_AuthoringCameraShots = std::move(staged);
	m_strCameraAuthoringBaseline = text;
	m_DirtyCameraShotIds.clear();
	outStatus = "Camera saved to the Area source; Preview is ready. Publish the Area before Complete Play.";

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Stage_PatternCameraTracks
// 저작 원문과 제품의 카메라 게시본은 같은 깊이와 숏 키 예산으로 검증한다.
static DATA_JSON_PARSE_LIMITS Get_CameraShotLimits()
{
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 2u * 1024u * 1024u;
	limits.iMaximumDepth = 12u;
	// Camera 하나는 원본 ALT V의 dense key를 최대4096개 보존한다. 문서 전체 byte/value 예산은 유지한다.
	// 바이트·깊이 및 숏별 키 개수 제한을 유지한다. 전체 값을 4096개로 막으면 유효한 트랙도 거절된다.
	limits.iMaximumValues = 128u * 1024u;

	return limits;
}

bool_t CLevel_KoukuSaydonArena::Parse_CameraShots(
	const string_view text, vector<KOUKU_CAMERA_SHOT>& outShots, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;

	if (!CDataJson::Parse(text, root, parseError, Get_CameraShotLimits()))
	{
		outStatus = "KoukuSaydon camera shot root is invalid: " + parseError;
		return false;
	}

	return Parse_CameraShotRows(root, outShots, outStatus);
}

bool_t CLevel_KoukuSaydonArena::Parse_CameraShotRows(
	const DATA_JSON_VALUE& root, vector<KOUKU_CAMERA_SHOT>& outShots, string& outStatus)
{
	if (!Has_ExactProperties(root, {"schema", "formatVersion", "areaId", "revision", "shots"}))
	{
		outStatus = "KoukuSaydon camera shot root is invalid";
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* area = Required(root, "areaId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* revision = Required(root, "revision", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* shots = Required(root, "shots", DATA_JSON_TYPE::ARRAY);

	if (nullptr == schema || CAMERA_SHOT_SCHEMA != schema->Get_String() || nullptr == version ||
		version->Get_Number() != 1.0 || nullptr == area || KOUKUSAYDON_AREA_ID != area->Get_String() ||
		nullptr == revision || !std::isfinite(revision->Get_Number()) || revision->Get_Number() < 1.0 ||
		std::floor(revision->Get_Number()) != revision->Get_Number() || nullptr == shots ||
		shots->Get_Array().size() > CAMERA_SHOT_MAX_COUNT)
	{
		outStatus = "KoukuSaydon camera shot header is invalid.";
		return false;
	}

	vector<KOUKU_CAMERA_SHOT> stagedShots;
	unordered_set<string> stagedIds;
	stagedShots.reserve(shots->Get_Array().size());

	// 판단 1. shots->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : shots->Get_Array())
	{
		if (!Has_ShotProperties(
				value,
				{"shotId",
				 "sequenceInstanceId",
				 "box",
				 "eye",
				 "lookAt",
				 "fovYDegrees",
				 "blendInMs",
				 "blendOutMs",
				 "priority"},
				{"cameraTrack", "follow", "displayName", "defaultHoldMs", "transitionEasing", "activation"}))
		{
			outStatus = "KoukuSaydon camera shot has unexpected properties.";
			return false;
		}

		KOUKU_CAMERA_SHOT shot;
		const DATA_JSON_VALUE* shotId = Required(value, "shotId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* box = Required(value, "box", DATA_JSON_TYPE::OBJECT);

		// 판단 1-1. stagedIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == shotId || !Is_StableId(shotId->Get_String()) ||
			!stagedIds.emplace(shotId->Get_String()).second || nullptr == box ||
			!Has_ExactProperties(*box, {"center", "halfExtents", "yawDegrees"}))
		{
			outStatus = "KoukuSaydon camera shot identity or box is invalid.";
			return false;
		}

		shot.strShotId = shotId->Get_String();

		const DATA_JSON_VALUE* sequenceId = Required(value, "sequenceInstanceId", DATA_JSON_TYPE::STRING);

		// 판단 1-2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (nullptr == sequenceId || (!sequenceId->Get_String().empty() && !Is_StableId(sequenceId->Get_String())))
		{
			outStatus = "KoukuSaydon camera shot sequence binding is invalid: " + shot.strShotId;
			return false;
		}

		shot.strSequenceInstanceId = sequenceId->Get_String();

		const DATA_JSON_VALUE* yaw = Required(*box, "yawDegrees", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* fov = Required(value, "fovYDegrees", DATA_JSON_TYPE::NUMBER);

		// 예외 1. 카메라 박스 중심과 양수 반크기, 시점·주시점·회전·시야각은 유한하고 허용 기하 범위여야 한다.
		// 예외 2. 전환 진입·이탈 ms와 우선순위도 허용된 정수여야 한다. 첫 실패에서 샷 ID를 포함해 보고한다.
		if (!Read_Float3(box->Find("center"), CAMERA_SHOT_MAX_COORDINATE, shot.vCenter) ||
			!Read_Float3(box->Find("halfExtents"), CAMERA_SHOT_MAX_HALF_EXTENT, shot.vHalfExtents) ||
			shot.vHalfExtents.x <= 0.f || shot.vHalfExtents.y <= 0.f || shot.vHalfExtents.z <= 0.f || nullptr == yaw ||
			!std::isfinite(yaw->Get_Number()) || std::abs(yaw->Get_Number()) > 360.0 ||
			!Read_Float3(value.Find("eye"), CAMERA_SHOT_MAX_COORDINATE, shot.vEye) ||
			!Read_Float3(value.Find("lookAt"), CAMERA_SHOT_MAX_COORDINATE, shot.vLookAt) || nullptr == fov ||
			!std::isfinite(fov->Get_Number()) || fov->Get_Number() <= 1.0 || fov->Get_Number() >= 179.0 ||
			!Read_Uint(value.Find("blendInMs"), CAMERA_SHOT_MAX_BLEND_MS, shot.iBlendInMs) ||
			!Read_Uint(value.Find("blendOutMs"), CAMERA_SHOT_MAX_BLEND_MS, shot.iBlendOutMs) ||
			!Read_Uint(value.Find("priority"), CAMERA_SHOT_MAX_PRIORITY, shot.iPriority))
		{
			outStatus = "KoukuSaydon camera shot values are out of range: " + shot.strShotId;
			return false;
		}

		shot.strDisplayName = shot.strShotId;

		if (const auto* name = value.Find("displayName"))
		{
			// 판단 1-4. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 name의 JSON 형식을 먼저 확인한다.
			if (!name->Is_String() || name->Get_String().empty() || name->Get_String().size() > 128u ||
				name->Get_String().find('\0') != string::npos ||
				MultiByteToWideChar(
					CP_UTF8,
					MB_ERR_INVALID_CHARS,
					name->Get_String().data(),
					static_cast<int>(name->Get_String().size()),
					nullptr,
					0) <= 0)
			{
				outStatus = "Camera displayName requires 1..128 UTF-8 bytes.";
				return false;
			}

			shot.strDisplayName = name->Get_String();
		}

		if (const auto* hold = value.Find("defaultHoldMs"))
		{
			if (!Read_Uint(hold, 600000u, shot.iDefaultHoldMs) || shot.iBlendInMs + shot.iDefaultHoldMs > 600000u ||
				shot.iBlendInMs + shot.iDefaultHoldMs == 0u)
			{
				outStatus = "Camera entry plus default hold must be 1..600000 ms.";
				return false;
			}
		}

		if (const auto* easing = value.Find("transitionEasing"))
		{
			if (!easing->Is_String() || (easing->Get_String() != "LINEAR" && easing->Get_String() != "SMOOTHSTEP"))
			{
				outStatus = "Camera transitionEasing must be LINEAR or SMOOTHSTEP.";
				return false;
			}

			shot.eTransitionEasing = easing->Get_String() == "LINEAR" ? VALTAN_CINEMATIC_CAMERA_EASING::LINEAR
																	  : VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
		}

		if (const auto* activation = value.Find("activation"))
		{
			if (!activation->Is_String() ||
				(activation->Get_String() != "AUTO" && activation->Get_String() != "PATTERN_ONLY"))
			{
				outStatus = "Camera activation must be AUTO or PATTERN_ONLY.";
				return false;
			}

			shot.bPatternOnly = activation->Get_String() == "PATTERN_ONLY";
		}

		shot.fYawDegrees = static_cast<f32_t>(yaw->Get_Number());
		shot.fFovYDegrees = static_cast<f32_t>(fov->Get_Number());

		const DATA_JSON_VALUE* cameraTrack = value.Find("cameraTrack");

		// 판단 1-5. cameraTrack의 참조를 얻은 경우에만 멤버 Get_Type에 접근한다.
		if (nullptr != cameraTrack)
		{
			if (DATA_JSON_TYPE::OBJECT != cameraTrack->Get_Type() ||
				!Read_CameraTrack(*cameraTrack, shot.strShotId, shot.CameraTrack, outStatus))
			{
				return false;
			}

			shot.hasCameraTrack = true;
		}

		const DATA_JSON_VALUE* follow = value.Find("follow");

		if (nullptr != follow)
		{
			if (DATA_JSON_TYPE::OBJECT != follow->Get_Type() ||
				!Has_ExactProperties(*follow, {"eyeOffset", "lookAtOffset"}) ||
				!Read_Float3(follow->Find("eyeOffset"), CAMERA_SHOT_MAX_COORDINATE, shot.vFollowEyeOffset) ||
				!Read_Float3(follow->Find("lookAtOffset"), CAMERA_SHOT_MAX_COORDINATE, shot.vFollowLookAtOffset))
			{
				outStatus = "KoukuSaydon camera shot follow offsets are invalid: " + shot.strShotId;
				return false;
			}

			const float3_t followForward(
				shot.vFollowLookAtOffset.x - shot.vFollowEyeOffset.x,
				shot.vFollowLookAtOffset.y - shot.vFollowEyeOffset.y,
				shot.vFollowLookAtOffset.z - shot.vFollowEyeOffset.z);

			if (followForward.x * followForward.x + followForward.y * followForward.y +
					followForward.z * followForward.z <=
				0.000001f)
			{
				outStatus = "KoukuSaydon camera shot follow offsets coincide: " + shot.strShotId;
				return false;
			}

			shot.followsPlayer = true;
		}

		/* eye와 주시점이 같으면 방향이 없어 엔진이 매
		   프레임 거절한다. 문서를 로드할 때 미리 거절한다. */
		const float3_t forward(
			shot.vLookAt.x - shot.vEye.x,
			shot.vLookAt.y - shot.vEye.y,
			shot.vLookAt.z - shot.vEye.z);

		if (forward.x * forward.x + forward.y * forward.y + forward.z * forward.z <= 0.000001f)
		{
			outStatus = "KoukuSaydon camera shot eye and lookAt coincide: " + shot.strShotId;
			return false;
		}

		stagedShots.push_back(std::move(shot));
	}

	outShots = std::move(stagedShots);
	outStatus = "KoukuSaydon camera shots loaded: " + std::to_string(outShots.size());

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Stage_PatternCameraTracks
// 반환할 cue의 strCueId에 shot.strShotId를 기록한다. iTransitionInMs에는 shot.iBlendInMs를 대응시킨다.
Client::VALTAN_CINEMATIC_CAMERA_CUE CLevel_KoukuSaydonArena::CameraShot_ToCue(const KOUKU_CAMERA_SHOT& shot)
{
	auto cue = shot.hasCameraTrack ? shot.CameraTrack : VALTAN_CINEMATIC_CAMERA_CUE{};
	cue.strCueId = shot.strShotId;
	cue.iTransitionInMs = shot.iBlendInMs;
	cue.iTransitionOutMs = shot.iBlendOutMs;

	if (!shot.hasCameraTrack)
	{
		cue.iDurationMs = (std::clamp)(shot.iBlendInMs + shot.iDefaultHoldMs, 1u, CAMERA_TRACK_MAX_DURATION_MS);
		cue.Keyframes = {{shot.strShotId + ".p1", 0u, shot.vEye, shot.vLookAt, shot.fFovYDegrees}};
	}

	return cue;
}

// 호출 위치 · CCameraTool::Validate_Draft(CameraTool.cpp)
// baseline에서 shots, revision 등의 값을 text에 준비한다. 검증에 성공했을 때 완성한 값을 outText로 옮긴다.
bool_t CLevel_KoukuSaydonArena::Stage_PatternCameraTracks(
	const string_view baseline,
	const vector<VALTAN_CINEMATIC_CAMERA_CUE>& cues,
	const map<string, string>& names,
	string& outText,
	string& outStatus)
{
	using J = DATA_JSON_VALUE;
	vector<KOUKU_CAMERA_SHOT> original;
	J root;

	// 판단 1. std::find_if도 original를 사용하므로 먼저 Parse_CameraShots의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse_CameraShots(baseline, original, outStatus) || !CDataJson::Parse(baseline, root, outStatus))
	{
		return false;
	}

	auto rows = root.Find("shots")->Get_Array();
	set<string> ids;
	bool changed = false;

	for (const auto& cue : cues)
	{
		const auto name = names.find(cue.strCueId);

		// 판단 2. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!ids.insert(cue.strCueId).second || name == names.end() ||
			cue.eTrackingMode != VALTAN_CINEMATIC_TRACKING_MODE::WORLD || cue.fShakeAmplitude != 0.f ||
			cue.iShakeDurationMs != 0u)
		{
			outStatus = "Pattern Camera requires a unique shot, display name and WORLD track.";
			return false;
		}

		const auto old = std::find_if(
			original.begin(),
			original.end(),
			[&](const auto& shot)
			{
				return shot.strShotId == cue.strCueId;
			});

		if (old != original.end() && !old->bPatternOnly)
		{
			outStatus = "Automatic Area cameras stay in their existing Map Tool owner.";
			return false;
		}

		const bool trackChanged = old == original.end() || Camera_JsonText(Camera_TrackJson(CameraShot_ToCue(*old))) !=
															   Camera_JsonText(Camera_TrackJson(cue));

		if (!trackChanged && old->strDisplayName == name->second && old->iBlendInMs == cue.iTransitionInMs &&
			old->iBlendOutMs == cue.iTransitionOutMs)
		{
			continue;
		}

		KOUKU_CAMERA_SHOT shot = old != original.end() ? *old : KOUKU_CAMERA_SHOT{};
		shot.strShotId = cue.strCueId;
		shot.strDisplayName = name->second;
		shot.bPatternOnly = true;
		shot.iBlendInMs = cue.iTransitionInMs;
		shot.iBlendOutMs = cue.iTransitionOutMs;

		if (trackChanged || old->iBlendInMs != cue.iTransitionInMs)
		{
			shot.iDefaultHoldMs = cue.iDurationMs > cue.iTransitionInMs ? cue.iDurationMs - cue.iTransitionInMs : 0u;
		}

		// 판단 3. original의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 shot.vHalfExtents에 {1.f, 1.f, 1.f} 값을 저장한다.
		if (old == original.end())
		{
			shot.vHalfExtents = {1.f, 1.f, 1.f};
			shot.iDefaultHoldMs = cue.iDurationMs > cue.iTransitionInMs ? cue.iDurationMs - cue.iTransitionInMs : 0u;
		}

		if (trackChanged && !cue.Keyframes.empty())
		{
			shot.vEye = cue.Keyframes.front().vEye;
			shot.vLookAt = cue.Keyframes.front().vLookAt;
			shot.fFovYDegrees = cue.Keyframes.front().fFovYDegrees;
		}

		const auto target = std::find_if(
			rows.begin(),
			rows.end(),
			[&](const auto& row)
			{
				return row.Find("shotId")->Get_String() == cue.strCueId;
			});
		auto json = Camera_ShotJson(shot, target == rows.end() ? nullptr : &*target);
		auto fields = json.Get_Object();

		if (trackChanged)
		{
			fields.erase("follow");
			fields["cameraTrack"] = Camera_TrackJson(cue);
		}

		json = J::Object(std::move(fields), json.Get_ObjectInsertionOrder());

		if (target == rows.end())
		{
			rows.push_back(std::move(json));
		}
		else
		{
			*target = std::move(json);
		}

		changed = true;
	}

	std::erase_if(
		rows,
		[&](const auto& row)
		{
			const auto id = row.Find("shotId")->Get_String();
			const auto old = std::find_if(
				original.begin(),
				original.end(),
				[&](const auto& shot)
				{
					return shot.strShotId == id;
				});
			const bool removed = old != original.end() && old->bPatternOnly && !ids.contains(id);
			changed |= removed;
			return removed;
		});

	if (!changed)
	{
		outText = string(baseline);
		return true;
	}

	const double revision = root.Find("revision")->Get_Number();

	if (revision >= 4294967295.0)
	{
		outStatus = "Camera revision is exhausted.";
		return false;
	}

	auto fields = root.Get_Object();
	fields["shots"] = J::Array(std::move(rows));
	fields["revision"] = J::Number(revision + 1.0);

	auto text = Camera_JsonText(J::Object(std::move(fields), root.Get_ObjectInsertionOrder())) + "\n";
	vector<KOUKU_CAMERA_SHOT> staged;

	if (!Parse_CameraShots(text, staged, outStatus))
	{
		return false;
	}

	outText = std::move(text);

	return true;
}

// 직접 호출 · CCameraTool::Save(CameraTool.cpp)
// m_DirtyCameraShotIds가 비어 있지 않은 경우 false를 반환한다. staged의 내용을 m_AuthoringCameraShots로 이동해 보관한다. 입력 text와 outStatus를 CMapTool::Save_CameraShotDocumentAtomic에 전달한다.
bool_t CLevel_KoukuSaydonArena::Save_CameraShotSource(
	const string_view expectedSource, const string& text, string& outStatus)
{
	// 판단 1. 시퀀서에 별도의 미저장 카메라 초안이 있으면 시네마틱 도구의 저장을 막는다. 두 편집기가 같은 샷 문서의
	// 다른 시점을 덮어쓰지 않게 한다.
	if (!m_DirtyCameraShotIds.empty())
	{
		outStatus = "Save the Sequencer Camera draft before saving from Cinematic Camera Tool.";
		return false;
	}

	vector<KOUKU_CAMERA_SHOT> staged;

	if (!Parse_CameraShots(text, staged, outStatus) ||
		!CMapTool::Save_CameraShotDocumentAtomic(Camera_AuthoringPath(), string(expectedSource), text, outStatus))
	{
		return false;
	}

	m_AuthoringCameraShots = std::move(staged);
	m_strCameraAuthoringBaseline = text;
	m_bCameraAuthoringLoaded = true;
	outStatus = "Saved Kouku Area Camera source. Preview is ready; publish before Complete Play.";

	return true;
}

bool_t CLevel_KoukuSaydonArena::Prepare_CardMazeResources(bool_t& ready, string& status)
{
	ready = false;

	const auto& document = m_SequencePlayer.Get_Document();
	const auto v1Revision = CEffectCatalog::Get_RuntimeRevision();
	const auto v2Generation = CEffectV2Runtime::Cache_Generation();

	if (m_CardMazePreparation &&
		(m_CardMazePreparation->v1Revision != v1Revision || m_CardMazePreparation->v2Generation != v2Generation ||
		 m_CardMazePreparation->worldRevision != document.Get_Revision()))
	{
		m_CardMazePreparation.reset();
	}

	if (!m_CardMazePreparation)
	{
		CARD_MAZE_PREPARATION staged;
		set<string> v1;
		set<pair<string, string>> v2;

		// 판단 1. staged.instances에 넣을 값은 document.Get_Instances()의 각 항목에서 가져온다.
		for (const auto& instance : document.Get_Instances())
		{
			if (!instance.enabled || !instance.instanceId.starts_with("cardmiro.march.instance."))
			{
				continue;
			}

			const auto* sequence = document.Find_Template(instance.templateId);

			// 판단 1-1. sequence의 멤버 effectTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!sequence)
			{
				status = "Card maze march template is missing: " + instance.instanceId;
				return false;
			}

			staged.instances.push_back(instance.instanceId);

			for (const auto& effect : sequence->effectTracks)
			{
				if (effect.resourceKind == "V1_EFFECT")
				{
					v1.insert(effect.resourceId);
				}
				else
				{
					v2.emplace(effect.resourceKind, effect.resourceId);
				}
			}
		}

		if (staged.instances.empty())
		{
			status = "Card maze march instances are unavailable.";
			return false;
		}

		if (!Collect_CardMazeCloneReservations(document, staged.clones, status))
		{
			return false;
		}

		for (const char* suit : {"heart", "spade", "club", "diamond"})
		{
			for (const char* kind : {"mark", "exit"})
			{
				v2.emplace("GROUP", string("cardmaze.") + kind + "." + suit);
			}
		}

		staged.v1.assign(v1.begin(), v1.end());
		staged.v2.assign(v2.begin(), v2.end());
		vector<string> queued;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(staged.v1, queued, status))
		{
			return false;
		}

		staged.v1Revision = CEffectCatalog::Get_RuntimeRevision();
		staged.v2Generation = v2Generation;
		staged.worldRevision = document.Get_Revision();
		m_CardMazePreparation = std::move(staged);
	}

	auto& preparation = *m_CardMazePreparation;

	if (preparation.ready)
	{
		ready = true;
		return true;
	}

	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(preparation.v1);

	if (probe.iFailedCount || probe.iUnavailableCount || !probe.strBlockingFailure.empty())
	{
		status = "Card maze Effect preparation failed: " + probe.strBlockingFailure;
		return false;
	}

	status = "Card maze preparing: Effect " + std::to_string(probe.iPreparedCount) + "/" +
			 std::to_string(preparation.v1.size()) + ", symbols " + std::to_string(preparation.v2Index) + "/" +
			 std::to_string(preparation.v2.size()) + ", march " + std::to_string(preparation.instanceIndex) + "/" +
			 std::to_string(preparation.instances.size());

	// 판단 2. V1 문서/renderer는 기존 worker가 준비한다. main thread는 한 번에 V2 하나나
	// WORLD 하나, 숨긴 clone 하나만 처리하고 준비 전에는 Server 이동을 보내지 않는다.
	if (preparation.v2Index < preparation.v2.size())
	{
		if (!CKoukuSaydonPresentationPlayer::Prewarm_ProductEffectResources(
				m_pDevice,
				m_pContext,
				{preparation.v2[preparation.v2Index]},
				status))
		{
			return false;
		}

		++preparation.v2Index;
		return true;
	}

	if (!preparation.v1.empty() &&
		(!probe.bCatalogRevisionCurrent || !probe.bSettled || probe.iPreparedCount != preparation.v1.size()))
	{
		return true;
	}

	const auto targets = Make_WorldSequenceTargets();

	// 판단 3. preparation.instanceIndex를 preparation.instances의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
	// 위치다.
	if (preparation.instanceIndex < preparation.instances.size())
	{
		if (!m_SequencePlayer.Prepare_InstanceResources(preparation.instances[preparation.instanceIndex], targets))
		{
			status = m_SequencePlayer.Get_Status();
			return false;
		}

		++preparation.instanceIndex;
		return true;
	}

	if (preparation.cloneIndex < preparation.clones.size())
	{
		const auto& [instance, copies] = preparation.clones[preparation.cloneIndex];
		bool_t poolReady = false;

		if (!m_SequencePlayer.Prewarm_ObjectInstancesStep(instance, copies, targets, poolReady))
		{
			status = m_SequencePlayer.Get_Status();
			return false;
		}

		status = m_SequencePlayer.Get_Status();

		if (poolReady)
		{
			++preparation.cloneIndex;
		}

		return true;
	}

	preparation.ready = ready = true;
	status = "Card maze resources prepared.";
	Write_EffectFailureDiagnostic(
		"Kouku.CardMaze.Prepared",
		"world_revision=" + std::to_string(preparation.worldRevision) +
			" march_instances=" + std::to_string(preparation.instances.size()));

	return true;
}

// ready 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bCardMazeGatePreparationPending에 기록한다. Prepare_CardMazeResources에 ready, status를 인자로 전달한다.
void CLevel_KoukuSaydonArena::Update_CardMazeGatePreparation()
{
	bool_t ready = false;
	string status;
	const bool_t valid = CNetworkManager::Get().Is_Connected() &&
						 m_iCardMazePreparationWorldGeneration == CNetworkManager::Get().Get_WorldInboundGeneration();

	if (!valid || !Prepare_CardMazeResources(ready, status))
	{
		m_bCardMazeGatePreparationPending = false;
		m_CardMazePreparation.reset();
		CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(false);
		m_strDebugGateStatus = valid ? "Card maze preparation failed: " + status
									 : "Card maze preparation cancelled: world session changed.";
		return;
	}

	m_strDebugGateStatus = std::move(status);

	// 판단 1. 카드 미로 준비 중 읽기에 실패한 경우와 자원이 아직 준비 중인 경우를 구분한다. 준비가 완료됐을 때만 관문
	// 진입을 이어 간다.
	if (!ready)
	{
		return;
	}

	m_bCardMazeGatePreparationPending = false;
	CKoukuSaydonPatternTestService::Get().Set_TargetTransitionPending(false);
	(void)Debug_ActivateGate(7u, status, m_bCardMazeGatePreservePlayerPosition);
}

// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t CLevel_KoukuSaydonArena::Load_CameraShots(string& outStatus)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Level.Kouku.CameraShots.Load");
	const std::filesystem::path path = Find_CameraShotDocument();
	const auto binaryPath = CRuntimeDocument::Get_MapLayerPath(path);
	error_code fileError;

	// 판단 1. 카메라 레이어 파일 자체가 없는 지역은 선택 레이어 없이 로드할 수 있다. 파일이 있는데 잘못됐거나 읽기
	// 오류가 있으면 빈 샷 목록으로 성공시키지 않는다.
	if (!std::filesystem::exists(binaryPath, fileError) && !fileError)
	{
		outStatus = "KoukuSaydon camera shot document is absent; follow view only.";
		return true;
	}

	DATA_JSON_VALUE root;

	if (fileError || !CRuntimeDocument::Load_MapLayer(path, root, Get_CameraShotLimits()))
	{
		outStatus = "Invalid KoukuSaydon camera shot binary: " + binaryPath.string();
		return false;
	}

	vector<KOUKU_CAMERA_SHOT> staged;

	if (!Parse_CameraShotRows(root, staged, outStatus))
	{
		return false;
	}

	Release_CameraShot();
	m_CameraShots = std::move(staged);

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_CameraAndAudio
void CLevel_KoukuSaydonArena::Update_CameraShots(const f32_t fTimeDelta)
{
	if (!m_CompositionCamera.ownerKey.empty() || !m_CompositionCamera.finishedOwnerKey.empty())
	{
		return;
	}

	if (nullptr == m_pCamera || m_CameraShots.empty())
	{
		return;
	}

	if (!m_pCamera->Is_FollowEnabled())
	{
		// 자유 카메라로 전환하면 저작 카메라 샷의 권한을 반환한다.
		Release_CameraShot();
		return;
	}

	const auto transform = m_Replication.Get_CameraTarget();
	float3_t position{};

	// 판단 1. transform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
	if (nullptr != transform)
	{
		XMStoreFloat3(&position, transform->Get_State(STATE::POSITION));
	}
	else if (!m_bCameraShotHeld)
	{
		// 로컬 캐릭터가 있어야 샷 종료 후 돌려줄 추적 자세를 계산할 수 있다.
		return;
	}

	// 샷이 끝나면 같은 추적 프로필의 위치·시선으로 복귀한다.
	const float3_t positionOffset = m_EffectiveFollowCameraProfile.positionOffset;
	const float3_t lookOffset = CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile);
	const float3_t followEye(
		position.x + positionOffset.x,
		position.y + positionOffset.y,
		position.z + positionOffset.z);
	const float3_t followLook(position.x + lookOffset.x, position.y + lookOffset.y, position.z + lookOffset.z);

	const KOUKU_CAMERA_SHOT* shot = Find_ActiveCameraShot(position);
	const string shotId = nullptr != shot ? shot->strShotId : string();

	if (shotId != m_strActiveCameraShotId)
	{
		uint32_t blendMs = 0u;

		if (nullptr != shot)
		{
			blendMs = shot->iBlendInMs;
		}
		else
		{
			const auto previous = std::find_if(
				m_CameraShots.begin(),
				m_CameraShots.end(),
				[this](const KOUKU_CAMERA_SHOT& value)
				{
					return value.strShotId == m_strActiveCameraShotId;
				});

			blendMs = m_CameraShots.end() != previous ? previous->iBlendOutMs : 0u;
		}

		// 샷이 바뀔 때 시작 자세를 한 번 고정해야 매 프레임 남은 블렌드 거리가 줄어드는 오류를 피한다.
		if (m_bCameraShotHeld)
		{
			m_vCameraEyeFrom = m_vCameraEyeApplied;
			m_vCameraLookFrom = m_vCameraLookApplied;
			m_fCameraFovFrom = m_fCameraFovApplied;
		}
		else
		{
			m_vCameraEyeFrom = followEye;
			m_vCameraLookFrom = followLook;
			m_fCameraFovFrom = m_EffectiveFollowCameraProfile.fovYDegrees;
		}

		m_strActiveCameraShotId = shotId;
		m_fCameraBlendSeconds = static_cast<f32_t>(blendMs) / 1000.f;
		m_fCameraBlendElapsed = 0.f;
	}

	if (nullptr != shot)
	{
		m_vCameraEyeTo = shot->vEye;
		m_vCameraLookTo = shot->vLookAt;
		m_fCameraFovTo = shot->fFovYDegrees;

		if (shot->followsPlayer && nullptr != transform)
		{
			// 횡스크롤 구간은 캐릭터 이동을 따라 프레이밍을 옮겨 배경이 주행선 뒤에 머물게 한다.
			m_vCameraEyeTo = float3_t(
				position.x + shot->vFollowEyeOffset.x,
				position.y + shot->vFollowEyeOffset.y,
				position.z + shot->vFollowEyeOffset.z);
			m_vCameraLookTo = float3_t(
				position.x + shot->vFollowLookAtOffset.x,
				position.y + shot->vFollowLookAtOffset.y,
				position.z + shot->vFollowLookAtOffset.z);
		}

		f32_t cueElapsedMs = 0.f;
		VALTAN_CINEMATIC_CAMERA_POSE cuePose{};

		if (shot->hasCameraTrack && !shot->strSequenceInstanceId.empty() &&
			m_SequencePlayer.Try_GetElapsedMs(shot->strSequenceInstanceId, cueElapsedMs) &&
			CValtanCinematicCameraController::Sample_Cue(shot->CameraTrack, cueElapsedMs / 1000.f, cuePose))
		{
			// 컷신 시계의 시점 샘플을 사용한다. 샘플 조회 실패 시 저작 기본 자세를 써서 이전 프레임이 남지 않게 한다.
			m_vCameraEyeTo = cuePose.vEye;
			m_vCameraLookTo = cuePose.vLookAt;
			m_fCameraFovTo = cuePose.fFovYDegrees;
		}
	}
	else
	{
		if (!m_bCameraShotHeld)
		{
			return;
		}

		if (nullptr == transform)
		{
			Release_CameraShot();
			return;
		}

		m_vCameraEyeTo = followEye;
		m_vCameraLookTo = followLook;
		m_fCameraFovTo = m_EffectiveFollowCameraProfile.fovYDegrees;
	}

	if (!m_bCameraShotHeld)
	{
		if (!m_pCamera->Begin_PresentationOverride(KOUKUSAYDON_CAMERA_SHOT_OWNER_ID))
		{
			// 시네마틱이 더 높은 우선순위를 가지므로 해당 소유자가 끝난 뒤 다시 요청한다.
			m_strActiveCameraShotId.clear();
			return;
		}

		m_bCameraShotHeld = true;
	}

	f32_t ratio = 1.f;

	if (m_fCameraBlendSeconds > 0.f)
	{
		m_fCameraBlendElapsed = (std::min)(m_fCameraBlendSeconds, m_fCameraBlendElapsed + (std::max)(0.f, fTimeDelta));

		const f32_t linear = m_fCameraBlendElapsed / m_fCameraBlendSeconds;
		ratio = linear * linear * (3.f - 2.f * linear);
	}

	const bool_t isBlendFinished = m_fCameraBlendSeconds <= 0.f || m_fCameraBlendElapsed >= m_fCameraBlendSeconds;
	const float3_t eye = Lerp_Float3(m_vCameraEyeFrom, m_vCameraEyeTo, ratio);
	const float3_t lookAt = Lerp_Float3(m_vCameraLookFrom, m_vCameraLookTo, ratio);
	const f32_t fov = m_fCameraFovFrom + (m_fCameraFovTo - m_fCameraFovFrom) * ratio;

	if (!m_pCamera->Apply_PresentationPose(KOUKUSAYDON_CAMERA_SHOT_OWNER_ID, eye, lookAt, fov))
	{
		// 소유권을 잃었거나 자세 적용이 실패하면 샷을 해제해 마지막 화면이 고정되지 않게 한다.
		m_bCameraShotHeld = false;
		Release_CameraShot();
		return;
	}

	m_vCameraEyeApplied = eye;
	m_vCameraLookApplied = lookAt;
	m_fCameraFovApplied = fov;

	// 복귀 블렌드의 마지막 자세를 적용한 뒤 추적 카메라에 반환한다.
	if (nullptr == shot && isBlendFinished)
	{
		Release_CameraShot();
	}
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_CameraAndAudio
void CLevel_KoukuSaydonArena::Update_CompositionCamera(const f32_t timeDelta)
{
	constexpr uint64_t owner = 0x4b4f554b55434f4dull;
	auto& transition = m_CompositionCamera;

	if (m_pCamera && !m_pCamera->Is_FollowEnabled())
	{
		Stop_CompositionCamera(true);
		transition.cancelledOwnerKey.clear();
		return;
	}

	if (m_ServerEncoreView && transition.ownerKey.empty() && m_pCamera && m_pCamera->Is_FollowEnabled())
	{
		// F6에서 돌아온 순간에는 저작된 카메라 구간이 이미 끝났을 수 있다.
		// 판단 1. 저장한 시점의 카메라로 서버 실행이 소유한 남은 소리까지 이어간다.
		string status;

		if (!Acquire_ServerEncoreView(status))
		{
			return;
		}
	}

	if (transition.ownerKey.empty())
	{
		return;
	}

	if (!m_pCamera || !m_pCamera->Is_PresentationOverrideOwnedBy(owner) ||
		m_pCamera->Is_FollowEnabled() != transition.followAtStart)
	{
		Stop_CompositionCamera(true);
		return;
	}

	if (!transition.returning || !std::isfinite(timeDelta) || timeDelta < 0.f)
	{
		return;
	}

	VALTAN_CINEMATIC_CAMERA_POSE target = transition.entryPose;

	if (transition.followAtStart && !Resolve_CompositionFollowPose(target))
	{
		Stop_CompositionCamera(true);
		return;
	}

	transition.returnSeconds += timeDelta;
	VALTAN_CINEMATIC_CAMERA_POSE applied = target;

	if (transition.blendOutMs && !CValtanCinematicCameraController::Sample_BoundedTransition(
									 transition.fromPose,
									 target,
									 transition.blendOutMs,
									 transition.returnSeconds,
									 applied,
									 transition.easing))
	{
		Stop_CompositionCamera(true);
		return;
	}

	if (!(applied.hasUp
			  ? m_pCamera->Apply_PresentationPoseWithUp(
					owner,
					applied.vEye,
					applied.vLookAt,
					applied.vUp,
					applied.fFovYDegrees)
			  : m_pCamera->Apply_PresentationPose(owner, applied.vEye, applied.vLookAt, applied.fFovYDegrees)))
	{
		Stop_CompositionCamera(true);
		return;
	}

	transition.appliedPose = applied;

	if (transition.returnSeconds * 1000.f >= float(transition.blendOutMs))
	{
		if (transition.followAtStart)
		{
			(void)m_pCamera->End_PresentationOverrideToPose(owner, target.vEye, target.vLookAt, target.fFovYDegrees);
		}
		else
		{
			(void)m_pCamera->End_PresentationOverride(owner);
		}

		if (transition.followAtStart)
		{
			(void)m_pCamera->Set_FollowPose(
				m_EffectiveFollowCameraProfile.positionOffset,
				CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile),
				m_EffectiveFollowCameraProfile.rotationDegrees.z,
				m_EffectiveFollowCameraProfile.fovYDegrees,
				m_EffectiveFollowCameraProfile.followResponse);
		}

		transition.ownerKey.clear();
		transition.returning = false;
	}
}

// rotation.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다. m_EffectiveFollowCameraProfile.fovYDegrees 값을 outPose.fFovYDegrees에 대응시켜 기록한다.
bool_t CLevel_KoukuSaydonArena::Resolve_CompositionFollowPose(VALTAN_CINEMATIC_CAMERA_POSE& outPose) const
{
	const auto transform = m_Replication.Get_CameraTarget();

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!transform)
	{
		return false;
	}

	float3_t position;

	XMStoreFloat3(&position, transform->Get_State(STATE::POSITION));

	const auto eyeOffset = m_EffectiveFollowCameraProfile.positionOffset;
	const auto lookOffset = CArenaCameraProfile::LookOffset(m_EffectiveFollowCameraProfile);
	outPose.vEye = float3_t(position.x + eyeOffset.x, position.y + eyeOffset.y, position.z + eyeOffset.z);
	outPose.vLookAt = float3_t(position.x + lookOffset.x, position.y + lookOffset.y, position.z + lookOffset.z);
	outPose.fFovYDegrees = m_EffectiveFollowCameraProfile.fovYDegrees;

	const auto rotation = m_EffectiveFollowCameraProfile.rotationDegrees;
	const auto basis = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(rotation.x),
		XMConvertToRadians(rotation.y),
		XMConvertToRadians(rotation.z));

	XMStoreFloat3(&outPose.vUp, basis.r[1]);
	outPose.hasUp = true;

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_MapPresentation
void CLevel_KoukuSaydonArena::Update_TriggerMoveFade(const f32_t fTimeDelta)
{
	// 판단 1. m_pTriggerMoveFadeView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pTriggerMoveFadeView)
	{
		return;
	}

	if (m_bSequenceCombatFadeHeld)
	{
		Debug_HoldSequenceCombatFade();
		return;
	}

	using LostArk::Shared::PLAYER_ACTION_STATE;
	const auto& maze = CCombatHUDViewModel::Get().Get_KoukuGimmick().CardMaze;

	if (maze.transferStartTick)
	{
		const float ticks =
			float(m_Replication.Get_LastServerTick() - maze.transferStartTick) + m_fCardMazeSnapshotSeconds * 30.f;

		m_fTriggerMoveFadeAlpha = ticks < 12.f   ? std::clamp(ticks / 12.f, 0.f, 1.f)
								  : ticks < 24.f ? 1.f
												 : std::clamp((36.f - ticks) / 12.f, 0.f, 1.f);
		m_pTriggerMoveFadeView->Set_SlotVisible("KoukuFade_Screen", m_fTriggerMoveFadeAlpha > 0.f);
		m_pTriggerMoveFadeView->Set_SlotTint("KoukuFade_Screen", float4_t(0.f, 0.f, 0.f, m_fTriggerMoveFadeAlpha));
		return;
	}

	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t isMoving = player.isValid && PLAYER_ACTION_STATE::TRIGGER_MOVE == player.eAction;

	/* movePlayer 트리거는 짧은 도약과 무대 전환 모두 TRIGGER_MOVE를
	   사용하므로 속도로 구분한다. 4~6 m 도약은 호를
	   따라도 15 m/s 미만이지만 1.2 km 전환은 초당 수백 미터다. */
	constexpr f32_t TRANSITION_SPEED_METRES_PER_SECOND = 40.f;
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();
	const shared_ptr<CTransform> transform = nullptr != localCharacter ? localCharacter->Get_Transform() : nullptr;

	if (nullptr == transform)
	{
		m_bTriggerMoveFadeHasLastPosition = false;
		m_bTriggerMoveFadeArmed = false;
	}
	else
	{
		float3_t position{};

		XMStoreFloat3(&position, transform->Get_State(STATE::POSITION));

		if (m_bTriggerMoveFadeHasLastPosition && isMoving && fTimeDelta > 0.f)
		{
			const f32_t dx = position.x - m_vTriggerMoveFadeLastPosition.x;
			const f32_t dy = position.y - m_vTriggerMoveFadeLastPosition.y;
			const f32_t dz = position.z - m_vTriggerMoveFadeLastPosition.z;
			const f32_t speed = std::sqrt(dx * dx + dy * dy + dz * dz) / fTimeDelta;

			if (speed > TRANSITION_SPEED_METRES_PER_SECOND)
			{
				m_bTriggerMoveFadeArmed = true;
			}
		}

		m_vTriggerMoveFadeLastPosition = position;
		m_bTriggerMoveFadeHasLastPosition = true;
	}

	if (!isMoving)
	{
		m_bTriggerMoveFadeArmed = false;
	}

	/* 이동 초기 프레임을 가리도록 화면은 거의 즉시
	   어두워지고 도착 후에는 천천히 밝아진다. */
	constexpr f32_t DARKEN_SECONDS = 0.08f;
	constexpr f32_t BRIGHTEN_SECONDS = 0.4f;
	const f32_t fStep = m_bTriggerMoveFadeArmed ? fTimeDelta / DARKEN_SECONDS : -fTimeDelta / BRIGHTEN_SECONDS;

	m_fTriggerMoveFadeAlpha = std::clamp(m_fTriggerMoveFadeAlpha + fStep, 0.f, 1.f);

	const bool_t bVisible = m_fTriggerMoveFadeAlpha > 0.f;

	m_pTriggerMoveFadeView->Set_SlotVisible("KoukuFade_Screen", bVisible);

	if (!bVisible)
	{
		return;
	}

	/* Set_SlotAlpha는 RGB를 흰색으로 다시 쓰므로 검은 화면을
	   유지하려면 알파를 포함한 색 전체를 지정한다. */
	m_pTriggerMoveFadeView->Set_SlotTint("KoukuFade_Screen", float4_t(0.f, 0.f, 0.f, m_fTriggerMoveFadeAlpha));
}

bool_t CLevel_KoukuSaydonArena::Load_EntranceTriggerMarkers()
{
	CWorldGameplayDocument document;
	string status;

	if (!document.Load(
			CProjectDataRoot::Resolve(
				std::filesystem::path("Worlds") / string(KOUKUSAYDON_AREA_ID) / "Gameplay.world.json"),
			string(KOUKUSAYDON_AREA_ID),
			status))
	{
		OutputDebugStringA(("[KoukuEntranceMarker] " + status + "\n").c_str());
		return false;
	}

	static constexpr array<string_view, 23> triggerIds = {
		"jump.1",
		"jump.2",
		"jump.3",
		"paper.1",
		"paper.2",
		"Mario1_Trigger_1",
		"Mario1_Trigger_3",
		"Mario1_Trigger_5",
		"Mario2_Trigger_2",
		"Mario2_Trigger_4",
		"Mario2_Trigger_7",
		"Mario3_Trigger_4",
		"Mario3_Trigger_5",
		"Mario3_Trigger_6",
		"Mario3_Trigger_8",
		"Mario3_Trigger_10",
		"Mario3_Trigger_12",
		"Mario4_Tigger_2",
		"Mario4_Tigger_3",
		"Mario4_Tigger_5",
		"Mario4_Tigger_6",
		"Mario4_Tigger_7",
		"Mario4_Tigger_13"};
	vector<ENTRANCE_TRIGGER_MARKER> staged;

	// 판단 1. staged에 넣을 값은 triggerIds의 각 항목에서 가져온다.
	for (const string_view id : triggerIds)
	{
		const auto* placement = document.Find(string(id));

		// 판단 1-1. placement의 멤버 isEnabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!placement || placement->eKind != WORLD_PLACEMENT_KIND::TRIGGER_BOX ||
			placement->triggerEvents.size() != 1u)
		{
			OutputDebugStringA(("[KoukuEntranceMarker] Invalid trigger: " + string(id) + "\n").c_str());
			return false;
		}

		if (!placement->isEnabled)
		{
			continue;
		}

		const auto& event = placement->triggerEvents.front();

		if (event.eKind != WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER &&
			event.eKind != WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE)
		{
			return false;
		}

		ENTRANCE_TRIGGER_MARKER marker;
		marker.placementId = placement->placementId;

		if (placement->isTriggerOnce && event.eKind == WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE)
		{
			marker.sequenceInstanceId = event.targetId;
		}

		// Trigger_Box::Rebuild_Bounds가 사용하는 placement.position이 박스의
		// 실제 중심이다. 복사한 저작 좌표나 추정 지면 높이, 콜라이더 로컬 오프셋은 사용하지 않는다.
		XMStoreFloat4x4(
			&marker.rootWorld,
			XMMatrixTranslation(placement->position.x, placement->position.y, placement->position.z));
		staged.push_back(std::move(marker));
	}

	Clear_EntranceTriggerMarkers();
	m_EntranceTriggerMarkers = std::move(staged);

	return true;
}

// m_EntranceTriggerMarkers에 보관한 항목을 비운다.
void CLevel_KoukuSaydonArena::Clear_EntranceTriggerMarkers()
{
	for (auto& marker : m_EntranceTriggerMarkers)
	{
		CEffectPresentationService::Stop_WorldRoot(marker.handle);
	}

	m_EntranceTriggerMarkers.clear();
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_MapPresentation
// deltaSeconds가 유한하지 않은 경우 또는 deltaSeconds 값이 0.f 미만인 경우 이 단계에서 반환한다.
void CLevel_KoukuSaydonArena::Update_EntranceTriggerMarkerClocks(const f32_t deltaSeconds)
{
	// 판단 1. 입구 마커의 시계에는 음수나 유한하지 않은 프레임 시간을 더하지 않는다. 이미 철수했거나 시작하지 않은
	// 마커가 표시 시간을 소모하지 않게 한다.
	if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.f)
	{
		return;
	}

	for (auto& marker : m_EntranceTriggerMarkers)
	{
		if (marker.retired)
		{
			continue;
		}

		if (marker.clockStarted)
		{
			marker.seconds = std::fmod(marker.seconds + deltaSeconds, 7.f);
		}

		marker.clockStarted = true;
	}
}

// CEffectPresentationService::Stop_WorldRoot에 marker.handle를 인자로 전달한다. CEffectPresentationService::Stop_WorldRoot에 marker.handle를 전달해 월드 고정 이펙트를 중지한다.
void CLevel_KoukuSaydonArena::Retire_EntranceTriggerMarker(const string& sequenceInstanceId)
{
	for (auto& marker : m_EntranceTriggerMarkers)
	{
		// 판단 1. 이번 순회의 ID 기준은 sequenceInstanceId이다. marker.sequenceInstanceId 값이 다르면 이 항목을 건너뛴다.
		if (marker.sequenceInstanceId.empty() || marker.sequenceInstanceId != sequenceInstanceId)
		{
			continue;
		}

		CEffectPresentationService::Stop_WorldRoot(marker.handle);
		marker.handle = {};
		marker.retired = true;
	}
}

void CLevel_KoukuSaydonArena::Update_CardMazePresentation(bool localMaze, bool hasMazeRole)
{
	/* 서버에서 광대 상자가 살아 있다가 사라지거나 미로 역할을 배정받으면
	   망원경을 표시한다. MAZE 모드를 떠나면 이 표시 기억을 지운다. */
	{
		bool boxAlive = false;

		if (localMaze || hasMazeRole)
		{
			m_Replication.Collect_KoukuMazeTargets(m_CardMazeTargetScratch);
			boxAlive = std::any_of(
				m_CardMazeTargetScratch.begin(),
				m_CardMazeTargetScratch.end(),
				[](const KOUKU_MAZE_TARGET_VIEW& target)
				{
					return target.archetypeId == CARD_MAZE_CLOWN_BOX_ARCHETYPE_ID;
				});
		}

		if (m_bCardMazeClownBoxAlive && !boxAlive)
		{
			m_bCardMazeClownBoxDefeated = true;
		}

		if (boxAlive || (!localMaze && !hasMazeRole))
		{
			m_bCardMazeClownBoxDefeated = false;
		}

		m_bCardMazeClownBoxAlive = boxAlive;

		const bool showTelescope = hasMazeRole || (localMaze && m_bCardMazeClownBoxDefeated);

		if (showTelescope != m_bCardMazeTelescopeShown)
		{
			// 변경마다 한 번만 적용을 시도한다. 행 누락이나 상태 거절은 기록하고 매 프레임 재시도하지 않는다.
			m_bCardMazeTelescopeShown = showTelescope;

			if (m_DeployRuntime.Find(KOUKUSAYDON_CARD_MAZE_TELESCOPE_PLACEMENT_ID) &&
				!m_DeployRuntime.Set_State(
					KOUKUSAYDON_CARD_MAZE_TELESCOPE_PLACEMENT_ID,
					showTelescope ? DEPLOY_PROP_STATE::INTACT : DEPLOY_PROP_STATE::DESPAWNED))
			{
				OutputDebugStringA(("[CardMaze][Telescope] " + m_DeployRuntime.Get_Status() + "\n").c_str());
			}
		}
	}
	const auto tick = m_iCardMazeLastSnapshotTick;
	const auto& state = CCombatHUDViewModel::Get().Get_KoukuGimmick().CardMaze;

	const bool playing = state.marchStartTick && state.marchCycleMs;

	if (!playing && !m_bCardMazeMarchPlaying)
	{
		return;
	}

	const auto targets = Make_WorldSequenceTargets();
	const float elapsed =
		playing ? std::fmod(
					  float(tick - state.marchStartTick) * (1000.f / 30.f) + m_fCardMazeSnapshotSeconds * 1000.f,
					  float(state.marchCycleMs))
				: 0.f;
	const auto isActive = [&](const WORLD_SEQUENCE_INSTANCE& instance)
	{
		const auto* sequence = m_SequencePlayer.Get_Document().Find_Template(instance.templateId);

		return playing && instance.enabled && sequence && elapsed >= float(instance.startDelayMs) &&
			   double(elapsed) < double(instance.startDelayMs) + sequence->durationMs;
	};

	// 판단 1. 문서의 방향 행 순서와 무관하게 이전 clone을 먼저 모두 반환한다. 다음 방향이
	// 먼저 Play되면 아직 빌린 9개 때문에 pool 밖 clone을 다시 만들게 된다.
	for (const auto& instance : m_SequencePlayer.Get_Document().Get_Instances())
	{
		if (instance.instanceId.starts_with("cardmiro.march.instance.") && !isActive(instance))
		{
			m_SequencePlayer.Stop_Instance(instance.instanceId, targets, true);
		}
	}

	for (const auto& instance : m_SequencePlayer.Get_Document().Get_Instances())
	{
		if (!instance.instanceId.starts_with("cardmiro.march.instance.") || !isActive(instance))
		{
			continue;
		}

		if (!m_SequencePlayer.Is_Playing(instance.instanceId) && !m_SequencePlayer.Play(instance.instanceId, targets))
		{
			continue;
		}

		(void)m_SequencePlayer.Seek_InstanceToMs(instance.instanceId, elapsed, targets, false);
	}

	m_bCardMazeMarchPlaying = playing;
}

void CLevel_KoukuSaydonArena::Submit_JokerTargetMarker()
{
	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	m_Replication.Collect_KoukuPresentationViews(bosses, players);

	// 판단 1. 모든 파티원이 서버가 지정한 같은 대상을 사용한다. 시선 방향·로컬
	// 플레이어 ID·입력 핑의 수명으로 대상을 추측하지 않는다.
	const auto boss = std::find_if(
		bosses.begin(),
		bosses.end(),
		[this](const auto& view)
		{
			const auto& state = view.Snapshot;

			return view.strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON" && m_pTargetedCombatPresentationPlayer &&
				   m_pTargetedCombatPresentationPlayer->Is_RandomTargetActive(
					   state.strPatternId,
					   view.iServerTick,
					   state.iPatternStartTick) &&
				   state.iCurrentHp && state.eAction != WORLD_ENTITY_ACTION::DEAD && state.iPatternSequence &&
				   state.iPatternTargetNetEntityId != INVALID_NET_ENTITY_ID;
		});
	const auto target = boss == bosses.end()
							? players.end()
							: std::find_if(
								  players.begin(),
								  players.end(),
								  [&](const auto& view)
								  {
									  return view.Snapshot.iNetEntityId == boss->Snapshot.iPatternTargetNetEntityId &&
											 view.Snapshot.iCurrentHp &&
											 view.Snapshot.eAction != PLAYER_ACTION_STATE::DEAD;
								  });
	const auto character = target == players.end() ? nullptr : target->pCharacter.lock();
	float3_t head{};

	if (m_Replication.Has_PendingConnectionLoss() || !character ||
		!CWorldPlayerNameplateView::Try_GetHeadAnchor(*character, head))
	{
		Clear_JokerTargetMarker();
		return;
	}

	head.y += 0.55f;

	const auto& state = boss->Snapshot;

	if (m_JokerTargetMarker.bossId != state.iNetEntityId ||
		m_JokerTargetMarker.targetId != state.iPatternTargetNetEntityId ||
		m_JokerTargetMarker.patternSequence != state.iPatternSequence)
	{
		// 새 대상을 준비하기 전에 이전 표식을 반환한다. 선택 이펙트가
		// 없더라도 이전 플레이어가 계속 대상으로 보이지 않게 한다.
		Clear_JokerTargetMarker();
		m_JokerTargetMarker.bossId = state.iNetEntityId;
		m_JokerTargetMarker.targetId = state.iPatternTargetNetEntityId;
		m_JokerTargetMarker.patternSequence = state.iPatternSequence;
	}

	if (m_JokerTargetMarker.failed)
	{
		return;
	}

	float4x4_t world{};

	XMStoreFloat4x4(&world, XMMatrixTranslation(head.x, head.y, head.z));

	if (!m_JokerTargetMarker.handle.Is_Valid())
	{
		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
		desc.iLevelIndex = ETOUI(LEVEL::KOUKUSAYDON_ARENA);
		desc.strPlacementId = "kouku.joker.target." + std::to_string(state.iNetEntityId);
		desc.strEffectAssetId = "effect.world.target_reticle";
		desc.RootWorld = world;
		desc.bOwnerSustainedSourceLoops = true;
		string status;

		if (!CEffectPresentationService::Spawn_LevelPlacement(desc, m_JokerTargetMarker.handle, status))
		{
			m_JokerTargetMarker.failed = true;
			OutputDebugStringA(("[KoukuJokerTarget] Optional target marker unavailable: " + status + "\n").c_str());
			return;
		}

		// 기존 오라와 마찬가지로 오브젝트 순회가 끝난 뒤 제출한다.
		CEffectPresentationService::Commit_PendingWorldRootSpawns({m_JokerTargetMarker.handle});
	}

	if (!CEffectPresentationService::Update_WorldRoot(m_JokerTargetMarker.handle, world))
	{
		CEffectPresentationService::Stop_WorldRoot(m_JokerTargetMarker.handle);
		m_JokerTargetMarker.handle = {};
		m_JokerTargetMarker.failed = true;
		OutputDebugStringA("[KoukuJokerTarget] Target marker update failed; stale marker retired.\n");
	}
}

// m_JokerTargetMarker를 {}로 되돌린다.
void CLevel_KoukuSaydonArena::Clear_JokerTargetMarker()
{
	CEffectPresentationService::Stop_WorldRoot(m_JokerTargetMarker.handle);
	m_JokerTargetMarker = {};
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_CameraShots
const Client::CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT* CLevel_KoukuSaydonArena::Find_ActiveCameraShot(
	const float3_t& vPosition) const
{
	// 같은 프레임의 모든 후보가 같은 관전 대상과 마리오 단계를 사용한다.
	const auto* subject = m_Replication.Get_CameraPlayerSnapshot();
	const uint8_t marioStage = subject ? subject->iMarioStage : 0u;
	const KOUKU_CAMERA_SHOT* best = nullptr;

	for (const KOUKU_CAMERA_SHOT& shot : m_CameraShots)
	{
		// 판단 1. 자동 카메라는 현재 시퀀스 관객에 해당하는 샷만 고려한다. 패턴 전용 샷이 근처에 있더라도 일반 진입으로 그
		// 카메라를 점유하지 않는다.
		if (shot.bPatternOnly || !Is_SequenceCameraAudience(shot.strSequenceInstanceId, marioStage))
		{
			continue;
		}

		const bool_t isHeldNow = shot.strShotId == m_strActiveCameraShotId;
		bool_t isActive = false;

		if (shot.strShotId == CARD_MAZE_TELESCOPE_SHOT_ID)
		{
			isActive = subject && (subject->CardMaze.flags & 1u) != 0u;
		}
		else if (!shot.strSequenceInstanceId.empty())
		{
			/* 파티가 박스에서 멀어도 시퀀스 트리거가 작동한 프레임에
			   숏을 시작한다. 시퀀스가 끝나면 다음 무대로
			   걸어갈 때까지 박스가 구도를 유지해 장면 도중 추적
			   카메라로 갑자기 돌아가지 않게 한다. */
			isActive = m_SequencePlayer.Is_Playing(shot.strSequenceInstanceId);

			if (!isActive && isHeldNow)
			{
				isActive = Contains_CameraShot(shot, vPosition, CAMERA_SHOT_EXIT_MARGIN);
			}
		}
		else
		{
			isActive = Contains_CameraShot(shot, vPosition, isHeldNow ? CAMERA_SHOT_EXIT_MARGIN : 0.f);
		}

		if (!isActive)
		{
			continue;
		}

		if (nullptr == best || shot.iPriority > best->iPriority)
		{
			best = &shot;
		}
	}

	return best;
}

// m_strActiveCameraShotId에 보관한 항목을 비운다. m_fCameraBlendElapsed를 0.f로 되돌린다.
void CLevel_KoukuSaydonArena::Release_CameraShot()
{
	if (m_bCameraShotHeld && nullptr != m_pCamera)
	{
		m_pCamera->End_PresentationOverride(KOUKUSAYDON_CAMERA_SHOT_OWNER_ID);
	}

	m_bCameraShotHeld = false;
	m_strActiveCameraShotId.clear();
	m_fCameraBlendSeconds = 0.f;
	m_fCameraBlendElapsed = 0.f;
}

void CLevel_KoukuSaydonArena::Build_CinematicStageAreas()
{
	m_CinematicStageAreas.clear();
	m_CinematicAreaOfPlacement.clear();
	m_CinematicKeptAreas.clear();
	m_CinematicKeptScratch.clear();
	m_bCinematicSurroundingsApplied = false;
	m_iCinematicSuppressedCount = 0u;
	m_iCinematicOwnedSignature = 0u;

	const auto& placements = m_MapAssetManager.Get_Placements();

	if (placements.empty())
	{
		return;
	}

	/* 하나의 큰 맵에 멀리 떨어진 무대가 있으므로 저작
	   배치 사이 거리가 기준보다 가까우면 같은 구역으로
	   연결한다. 배포된 맵에서는 60 m 기준이
	   아레나·광장·마리오 무대를 서로 연결하지 않고 나눈다. */
	constexpr f32_t LINK_METERS = 60.f;
	const size_t count = placements.size();
	vector<uint32_t> parent(count);

	for (size_t index = 0u; index < count; ++index)
	{
		parent[index] = static_cast<uint32_t>(index);
	}

	const auto findRoot = [&parent](uint32_t node)
	{
		while (parent[node] != node)
		{
			parent[node] = parent[parent[node]];
			node = parent[node];
		}

		return node;
	};
	const auto cellOf = [](const f32_t value)
	{
		return static_cast<int32_t>(std::floor(value / LINK_METERS));
	};
	const auto cellKey = [](const int32_t cellX, const int32_t cellZ)
	{
		return (static_cast<uint64_t>(static_cast<uint32_t>(cellX)) << 32) |
			   static_cast<uint64_t>(static_cast<uint32_t>(cellZ));
	};
	unordered_map<uint64_t, vector<uint32_t>> grid;
	grid.reserve(count);

	for (size_t index = 0u; index < count; ++index)
	{
		const float3_t& position = placements[index].record.position;

		// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(position.x) || !std::isfinite(position.z))
		{
			continue;
		}

		grid[cellKey(cellOf(position.x), cellOf(position.z))].push_back(static_cast<uint32_t>(index));
	}

	for (const auto& cell : grid)
	{
		const float3_t& origin = placements[cell.second.front()].record.position;
		const int32_t cellX = cellOf(origin.x);
		const int32_t cellZ = cellOf(origin.z);

		for (int32_t offsetX = -1; offsetX <= 1; ++offsetX)
		{
			for (int32_t offsetZ = -1; offsetZ <= 1; ++offsetZ)
			{
				const auto neighbour = grid.find(cellKey(cellX + offsetX, cellZ + offsetZ));

				// 판단 2. grid의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (neighbour == grid.end())
				{
					continue;
				}

				for (const uint32_t first : cell.second)
				{
					const float3_t& a = placements[first].record.position;

					for (const uint32_t second : neighbour->second)
					{
						if (second <= first)
						{
							continue;
						}

						const float3_t& b = placements[second].record.position;
						const f32_t deltaX = a.x - b.x;
						const f32_t deltaZ = a.z - b.z;

						if (deltaX * deltaX + deltaZ * deltaZ > LINK_METERS * LINK_METERS)
						{
							continue;
						}

						const uint32_t rootA = findRoot(first);
						const uint32_t rootB = findRoot(second);

						if (rootA != rootB)
						{
							parent[rootA] = rootB;
						}
					}
				}
			}
		}
	}

	unordered_map<uint32_t, uint32_t> areaOfRoot;

	m_CinematicAreaOfPlacement.reserve(count);

	// 판단 3. m_CinematicStageAreas에 넣을 값은 grid의 각 항목에서 가져온다.
	for (const auto& cell : grid)
	{
		// 판단 3-1. m_CinematicStageAreas에 넣을 값은 cell.second의 각 항목에서 가져온다.
		for (const uint32_t index : cell.second)
		{
			const float3_t& position = placements[index].record.position;
			const auto emplaced =
				areaOfRoot.try_emplace(findRoot(index), static_cast<uint32_t>(m_CinematicStageAreas.size()));

			if (emplaced.second)
			{
				m_CinematicStageAreas.push_back({position.x, position.x, position.z, position.z});
			}

			CINEMATIC_STAGE_AREA& area = m_CinematicStageAreas[emplaced.first->second];
			area.fMinX = (std::min)(area.fMinX, position.x);
			area.fMaxX = (std::max)(area.fMaxX, position.x);
			area.fMinZ = (std::min)(area.fMinZ, position.z);
			area.fMaxZ = (std::max)(area.fMaxZ, position.z);
			m_CinematicAreaOfPlacement[placements[index].record.placementId] = emplaced.first->second;
		}
	}
}

void CLevel_KoukuSaydonArena::Update_CinematicSurroundings()
{
	if (m_CinematicStageAreas.empty())
	{
		return;
	}
#ifdef _DEBUG
	// 판단 1. Map Tool은 모든 배치를 편집하고 미리 보므로 도구가 사용할 때는 무대 가리기를 해제한다.
	if (m_bMapAuthoringActive)
	{
		if (m_bCinematicSurroundingsApplied)
		{
			Restore_CinematicSurroundings();
		}

		return;
	}
#endif
	if (!Is_CinematicPresentationActive())
	{
		if (m_bCinematicSurroundingsApplied)
		{
			Restore_CinematicSurroundings();
		}

		return;
	}

	const float4x4_t* const cameraWorld = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

	// 판단 2. cameraWorld의 멤버 _41에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == cameraWorld)
	{
		return;
	}

	const float3_t eye(cameraWorld->_41, cameraWorld->_42, cameraWorld->_43);
	const float3_t look(cameraWorld->_31, cameraWorld->_32, cameraWorld->_33);
	const f32_t lookLength = std::sqrt(look.x * look.x + look.y * look.y + look.z * look.z);

	if (!std::isfinite(eye.x) || !std::isfinite(eye.z) || !std::isfinite(lookLength) || lookLength < 1e-4f)
	{
		return;
	}

	// 카메라 월드 행렬의 2번 행이 전방 방향이다. 행렬 배율과 관계없이
	// 이후 샘플 거리가 미터가 되도록 정규화한다.
	const float3_t forward(look.x / lookLength, look.y / lookLength, look.z / lookLength);

	/* 컷신 카메라 주변과 전방 샘플 주변의 무대를
	   표시한다. 원본 92트랙의 2,920키 중 100 m
	   안에 무대가 있는 2,741키를 측정했다. 전방 40
	   m·100 m 샘플과 여유 80 m는 해당 무대와
	   고정 숏 22개의 무대를 유지했지만 여유 60 m
	   이하에서는 일부가 사라졌다. 다른 무대에 서 있을
	   수 있는 로컬 플레이어는 기준점에서 제외한다. */
	constexpr f32_t AREA_MARGIN_METERS = 80.f;
	constexpr array<f32_t, 2> LOOK_SAMPLE_METERS = {40.f, 100.f};
	array<float3_t, 3> anchors{};
	size_t anchorCount = 0u;
	anchors[anchorCount++] = eye;

	for (const f32_t meters : LOOK_SAMPLE_METERS)
	{
		anchors[anchorCount++] =
			float3_t(eye.x + forward.x * meters, eye.y + forward.y * meters, eye.z + forward.z * meters);
	}

	vector<uint8_t>& kept = m_CinematicKeptScratch;
	kept.assign(m_CinematicStageAreas.size(), 0u);

	for (size_t area = 0u; area < m_CinematicStageAreas.size(); ++area)
	{
		const CINEMATIC_STAGE_AREA& bounds = m_CinematicStageAreas[area];

		for (size_t anchor = 0u; anchor < anchorCount; ++anchor)
		{
			const float3_t& point = anchors[anchor];

			if (point.x >= bounds.fMinX - AREA_MARGIN_METERS && point.x <= bounds.fMaxX + AREA_MARGIN_METERS &&
				point.z >= bounds.fMinZ - AREA_MARGIN_METERS && point.z <= bounds.fMaxZ + AREA_MARGIN_METERS)
			{
				kept[area] = 1u;
				break;
			}
		}
	}

	/* 표시할 구역이 없는 것도 정상이다. 2관문 입장 카메라는 모든 구역에서
	   약 300 m 떨어진 맵 아래에 있어 시퀀스가 소유한 항목만 그리고
	   일반 배치는 숨긴다. */
	// 시퀀스가 시작되거나 마지막 자세를 유지하거나 중지하면 소유하는 배치 집합이 바뀐다. 그때도 가시성을 다시 적용한다.
	const uint64_t ownedSignature = m_SequencePlayer.Collect_OwnedPlacements(nullptr);

	if (m_bCinematicSurroundingsApplied && kept == m_CinematicKeptAreas && ownedSignature == m_iCinematicOwnedSignature)
	{
		return;
	}

	Apply_CinematicSurroundings(kept);
}

void CLevel_KoukuSaydonArena::Apply_CinematicSurroundings(const vector<uint8_t>& keptAreas)
{
	/* 재생 중이거나 마지막 자세를 유지 중인 시퀀스가
	   제어하는 배치는 자체 시계로 움직이고 드러나므로
	   구역 가리기에서 제외한다. 멈춘 시퀀스의
	   배치는 일반 구역 규칙을 따른다. 여러 구역에
	   걸치는 대형 배경 배치도 계속 표시한다. */
	constexpr f32_t BACKDROP_SCALE = 100.f;
	unordered_set<uint64_t> sequenceOwned;

	m_iCinematicOwnedSignature = m_SequencePlayer.Collect_OwnedPlacements(&sequenceOwned);
	size_t suppressed = 0u;

	// 판단 1. 컷신에서 보존할 영역과 나머지 영역의 배치를 구별해 주변만 가린다. 컷신이 사용하는 무대까지 한꺼번에 숨기지
	// 않도록 한다.
	for (MAP_RUNTIME_PLACED_ENTRY& entry : m_MapAssetManager.Get_MutablePlacements())
	{
		bool_t suppress = false;
		const auto area = m_CinematicAreaOfPlacement.find(entry.record.placementId);

		if (area != m_CinematicAreaOfPlacement.end() && area->second < keptAreas.size() &&
			0u == keptAreas[area->second] && !sequenceOwned.contains(entry.record.placementId) &&
			(std::max)({ std::fabs(entry.record.signedScale.x), std::fabs(entry.record.signedScale.y),
				std::fabs(entry.record.signedScale.z) }) < BACKDROP_SCALE)
		{
			suppress = true;
		}

		(void)CMapAssetManager::Set_RuntimeSuppressed(entry, suppress);

		if (suppress)
		{
			++suppressed;
		}
	}

	m_CinematicKeptAreas = keptAreas;
	m_bCinematicSurroundingsApplied = true;
	m_iCinematicSuppressedCount = suppressed;
}

// false 값을 m_bCinematicSurroundingsApplied에 기록한다. CMapAssetManager::Set_RuntimeSuppressed에 entry, false를 인자로 전달한다.
void CLevel_KoukuSaydonArena::Restore_CinematicSurroundings()
{
	for (MAP_RUNTIME_PLACED_ENTRY& entry : m_MapAssetManager.Get_MutablePlacements())
	{
		(void)CMapAssetManager::Set_RuntimeSuppressed(entry, false);
	}

	m_CinematicKeptAreas.clear();
	m_bCinematicSurroundingsApplied = false;
	m_iCinematicSuppressedCount = 0u;
	m_iCinematicOwnedSignature = 0u;
}

void CLevel_KoukuSaydonArena::Debug_InvalidateCompositionMapLights()
{
	if (!m_pCompositionMapLightPreview)
	{
		return;
	}

	const auto owner = m_strCompositionWorldPreviewPattern;

	Debug_StopCompositionWorldPreview();
	// CMainApp은 이펙트를 샘플하거나 전투 인계를 시작하기 전에 이 실패를 소비한다.
	m_strCompositionWorldPreviewFailurePattern = owner;
	m_strCompositionWorldPreviewFailure =
		"Popup preview stopped because its Area light source changed. Play again to use the new source.";
}

// candidate의 내용을 m_ServerEncoreView로 이동해 보관한다. Stop_CompositionCamera에 true를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Begin_ServerEncoreView(string& status)
{
	const auto& raid = m_Replication.Get_KoukuRaidState();
	const bool encore = raid.ePhase == LostArk::Shared::KOUKUSAYDON_RAID_PHASE::CINEMATIC &&
						raid.strGateId == "BINGO" &&
						raid.strSequenceCompositionId == "boss.composition.koukusaydon.sequencer" &&
						raid.strSequencePatternId == "KOUKUSAYDON_G1_PATTERN_10";

	if (m_ServerEncoreView &&
		(!encore || m_ServerEncoreView->runEpoch != raid.iRunEpoch || m_ServerEncoreView->startTick != raid.iStartTick))
	{
		m_ServerEncoreView.reset();
		Stop_CompositionCamera(true);
	}

	if (!encore || m_ServerEncoreView)
	{
		return true;
	}

	if (!m_pPendingGateObjects || !m_pPendingGateObjects->serverRaidPrepared)
	{
		status = "Encore player view requires the prepared Server gate.";
		return false;
	}

	const auto shot = std::find_if(
		m_CameraShots.begin(),
		m_CameraShots.end(),
		[](const auto& row)
		{
			return row.strShotId == "kouku.bingo.encore.camera.1" && row.hasCameraTrack;
		});
	SERVER_ENCORE_VIEW candidate;
	candidate.runEpoch = raid.iRunEpoch;
	candidate.startTick = raid.iStartTick;

	// 판단 1. m_pCamera의 멤버 Is_FollowEnabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (shot == m_CameraShots.end() || !m_pCamera || !CCameraTool::Capture_ViewPose(candidate.heldPose))
	{
		status = "Encore published camera or current player view is unavailable.";
		return false;
	}

	candidate.authoredTrack = shot->CameraTrack;
	candidate.blendOutMs = shot->iBlendOutMs;
	candidate.easing = shot->eTransitionEasing;
	m_ServerEncoreView = std::move(candidate);

	if (m_pCamera->Is_FollowEnabled() && !Acquire_ServerEncoreView(status))
	{
		m_ServerEncoreView.reset();
		return false;
	}

	return true;
}

// m_pCamera->Apply_PresentationPoseWithUp에 owner, pose.vEye, pose.vLookAt를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Acquire_ServerEncoreView(string& status)
{
	constexpr uint64_t owner = 0x4b4f554b55434f4dull;

	if (!m_ServerEncoreView || !m_pCamera || !m_pCamera->Is_FollowEnabled())
	{
		return false;
	}

	const auto& view = *m_ServerEncoreView;

	// 판단 1. 앙코르가 플레이어 추적 카메라의 제어권을 획득해야 저장한 자세를 적용할 수 있다. 더 높은 우선순위 연출이
	// 점유한 카메라는 덮어쓰지 않는다.
	if (!m_pCamera->Begin_PresentationOverride(owner, Engine::CCamera::PRESENTATION_PRIORITY::AUTHORING_PREVIEW))
	{
		status = "Encore could not acquire the player camera.";
		return false;
	}

	Release_CameraShot();

	const auto& pose = view.heldPose;

	if (!m_pCamera->Apply_PresentationPoseWithUp(owner, pose.vEye, pose.vLookAt, pose.vUp, pose.fFovYDegrees))
	{
		(void)m_pCamera->End_PresentationOverride(owner);
		status = "Encore could not hold the captured player camera.";
		return false;
	}

	auto& transition = m_CompositionCamera;
	transition = {};
	transition.ownerKey = "server.encore." + std::to_string(view.runEpoch) + "." + std::to_string(view.startTick);
	transition.shotId = "kouku.bingo.encore.camera.1";
	transition.cinematicTrack = true;
	transition.fromPose = transition.entryPose = transition.appliedPose = pose;
	transition.blendOutMs = view.blendOutMs;
	transition.easing = view.easing;
	transition.followAtStart = true;

	return true;
}
NS_END

#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CLevel_KoukuSaydonArena::Ready_DebugStageEntryTriggers(const string& areaId)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Level.Kouku.DebugTriggers.Load");
	/* 아레나 쪽 입구만 표시한다. 각 마리오 무대의 별도
	   트리거 박스는 약 1 km 떨어져 있어 아레나에
	   선 플레이어의 입구 위치 안내에 쓰이지 않는다. */
	static constexpr string_view STAGE_ENTRY_SUFFIX = "_go";

	const std::filesystem::path documentPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (documentPath.empty() || !std::filesystem::is_regular_file(documentPath, pathError) || pathError)
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena] Debug gameplay document is "
							"unavailable: " +
							documentPath.string() + "\n")
							   .c_str());
		return false;
	}

	CWorldGameplayDocument document;
	string status;

	if (!document.Load(documentPath, areaId, status))
	{
		OutputDebugStringA(("[Level_KoukuSaydonArena] Debug gameplay document rejected: " + status + "\n").c_str());
		return false;
	}

	vector<shared_ptr<CTrigger_Box>> staged;
	const auto rollback = [&staged]()
	{
		for (const shared_ptr<CTrigger_Box>& triggerBox : staged)
		{
			// 판단 2. triggerBox의 멤버 Set_AuthoringVisible에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == triggerBox)
			{
				continue;
			}

			CGameInstance::Get().Remove_GameObject_from_Layer(
				ETOUI(LEVEL::KOUKUSAYDON_ARENA),
				TEXT("Layer_DebugWorldGameplay"),
				static_pointer_cast<CGameObject>(triggerBox));
		}

		staged.clear();
	};

	// 판단 3. staged에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		const bool_t isStageEntryTrigger =
			placement.isEnabled && WORLD_PLACEMENT_KIND::TRIGGER_BOX == placement.eKind &&
			1u == placement.triggerEvents.size() &&
			WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER == placement.triggerEvents.front().eKind &&
			placement.placementId.ends_with(STAGE_ENTRY_SUFFIX);

		if (!isStageEntryTrigger)
		{
			continue;
		}

		CTrigger_Box::TRIGGER_BOX_DESC desc{};
		desc.placementId = placement.placementId;
		desc.position = placement.position;
		desc.halfExtents = placement.halfExtents;
		desc.yawDegrees = placement.yawDegrees;
		desc.isEnabled = true;

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					ETOUI(LEVEL::KOUKUSAYDON_ARENA),
					TEXT("Prototype_GameObject_TriggerBox"),
					ETOUI(LEVEL::KOUKUSAYDON_ARENA),
					TEXT("Layer_DebugWorldGameplay"),
					&desc,
					&gameObject)))
		{
			rollback();
			OutputDebugStringA(
				("[Level_KoukuSaydonArena] Debug Trigger Box clone failed: " + placement.placementId + "\n").c_str());
			return false;
		}

		shared_ptr<CTrigger_Box> triggerBox = dynamic_pointer_cast<CTrigger_Box>(gameObject);

		// 판단 3-1. triggerBox의 멤버 Set_AuthoringVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == triggerBox)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				ETOUI(LEVEL::KOUKUSAYDON_ARENA),
				TEXT("Layer_DebugWorldGameplay"),
				gameObject);
			rollback();
			OutputDebugStringA(
				("[Level_KoukuSaydonArena] Debug Trigger Box type mismatch: " + placement.placementId + "\n").c_str());
			return false;
		}

		triggerBox->Set_AuthoringVisible(true);
		staged.push_back(std::move(triggerBox));
	}

	m_DebugStageEntryTriggers = std::move(staged);
	OutputDebugStringA(("[Level_KoukuSaydonArena] Debug stage entry Trigger Boxes ready: " +
						std::to_string(m_DebugStageEntryTriggers.size()) + "\n")
						   .c_str());

	return true;
}

NS_END
#endif

NS_BEGIN(Client)
void CLevel_KoukuSaydonArena::Submit_WorldPresentation(const string& profileId)
{
	Submit_MapLightFrame();
	Trace_CinematicPresentation(profileId);
	Submit_EntranceTriggerMarkers();
}

void CLevel_KoukuSaydonArena::Update_ScenePresentation(
	f32_t dt,
	const ComPtr<ID3D11Device>& device,
	const ComPtr<ID3D11DeviceContext>& context,
	CClientPresentationResources& resources,
	ILevelSceneTools& tools)
{
	auto& player = resources.Ensure_RaidPlayer(device, context);

	Set_TargetedCombatPresentationPlayer(&player);
	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	player.Set_LightResources(&resources.Lights);
	vector<KOUKU_CARD_PRESENTATION_VIEW> cards;

	Collect_KoukuPresentationViews(bosses, cards);
	// 아레나 안에서는 reset과 대상 수집 뒤에만 관문 재생을 진행한다.
	tools.Update_KoukuGatePlayback();
	player.Update(dt, bosses, cards);
	// Level에 저장하는 resolver는 앱 수명의 자원을 차용한다. 재생 대상이 교체될 수 있어 호출 시점에 다시 찾는다.
	Set_CompositionWorldEmissionResolver(
		[&resources](
			uint32_t sourceRevision,
			string_view patternId,
			string_view occurrenceId,
			CLevel_KoukuSaydonArena::WORLD_EMISSION_ANCHOR& anchor)
		{
			return resources.Find_RaidPlayer() && resources.Find_RaidPlayer()->Resolve_ProductWorldEmissionAnchor(
													  sourceRevision,
													  patternId,
													  occurrenceId,
													  anchor);
		});
	tools.Set_EffectAuthoringPlayer(resources.Find_RaidPlayer());
}

// 같은 관문 요청은 한 번만 적용한다. 현재 프로필이 아직 자신의 값일 때만 원래 값으로 복원한다.
void CLevel_KoukuSaydonArena::Update_GateSceneProfile(
	CRenderingProfileService& profiles, [[maybe_unused]] string& toolStatus)
{
	const string requested = Get_GatePresentationProfileId();

	if (requested == m_strKoukuGateProfileRequest)
	{
		return;
	}

	// 판단 1. 관문 요청 변경을 한 번 소비한다. 실패 요청도 기록해 다음 프레임의 다른 시퀀스 profile을 반복 덮어쓰지 않는다.
	// 뒤이어 profile을 소유한 시퀀스의 선택은 그대로 유지한다.
	m_strKoukuGateProfileRequest = requested;
	string status;
	bool changed = false;

	if (!requested.empty())
	{
		const string previous = profiles.Get_ActiveProfileId();
		changed = profiles.Activate_Profile(requested, status);

		if (changed)
		{
			if (m_strSceneProfileBeforeKoukuGate.empty())
			{
				m_strSceneProfileBeforeKoukuGate = previous;
			}

			m_strKoukuGateProfileApplied = requested;
		}
	}
	else
	{
		if (!m_strKoukuGateProfileApplied.empty() && profiles.Get_ActiveProfileId() == m_strKoukuGateProfileApplied &&
			!m_strSceneProfileBeforeKoukuGate.empty())
		{
			changed = profiles.Activate_Profile(m_strSceneProfileBeforeKoukuGate, status);
		}

		m_strKoukuGateProfileApplied.clear();
		m_strSceneProfileBeforeKoukuGate.clear();
	}

	if (!status.empty())
	{
#ifdef _DEBUG
		toolStatus = status;
#endif
		if (!changed)
		{
			OutputDebugStringA(("[MainApp][KoukuGateProfile] " + status + "\n").c_str());
		}
	}
}

// 서버가 승인한 쿠크 오디션의 리비전·방 세대를 읽고 현재 표현 리소스와 대조한다. 실행별 초안이 유효하면 그 실행의 연출 자료를 승인한다.
void CLevel_KoukuSaydonArena::Update_AdmittedPresentation()
{
	const auto& admitted = CKoukuSaydonPatternTestService::Get().Get_Snapshot();
	using STATE = KOUKU_SAYDON_PATTERN_TEST_STATE;

	// 판단 1. 서버 테스트가 승인한 문서는 현재 월드 수신 세대와 같은 실행에만 쓴다. 방 전환 전의 승인으로 새 관문의
	// 초안 연출을 활성화하지 않는다.
	if (CNetworkManager::Get().Is_Connected() &&
		admitted.iWorldInboundGeneration == CNetworkManager::Get().Get_WorldInboundGeneration() &&
		admitted.DraftRowsRevision.Is_Valid() && admitted.iRoomTestEpoch && admitted.iPinnedSourceRevision &&
		(admitted.eState == STATE::QUEUED || admitted.eState == STATE::ACTIVE || admitted.eState == STATE::COMPLETED) &&
		!CLoading_BossKoukuSaydon::Matches_AdmittedRun(
			admitted.iPinnedSourceRevision,
			admitted.DraftRowsRevision,
			admitted.iRoomTestEpoch))
	{
		string status;

		if (CLoading_BossKoukuSaydon::Authorize_DraftProduct(
				admitted.DraftRowsRevision,
				admitted.iRoomTestEpoch,
				status))
		{
			(void)CLoading_BossKoukuSaydon::Admit_RunProduct(
				ETOUI(LEVEL::KOUKUSAYDON_ARENA),
				admitted.iPinnedSourceRevision,
				admitted.DraftRowsRevision,
				admitted.iRoomTestEpoch,
				status);
		}
	}
}

// 디버그 시작점 복귀가 실제 성공했을 때만 아레나 도구의 재생 상태를 초기화한다.
void CLevel_KoukuSaydonArena::Consume_PlaybackReset(ILevelSceneTools& tools)
{
	if (Consume_DebugReturnToStartSucceeded())
	{
		tools.Reset_ArenaPlayback();
	}
}

// 직접 호출 · CKoukuRaidPlaybackSession::Advance_StartPreparation(KoukuRaidPlaybackSession.cpp)
// patternIds, bundleIds, sourceRevision를 Prepare_CompletePlayResources에 넘긴다.
bool CLevel_KoukuSaydonArena::Debug_PrepareCompletePlayResources(
	const vector<string>& patternIds,
	const vector<string>& bundleIds,
	const uint32_t sourceRevision,
	bool& ready,
	string& status,
	const bool wholeRaid,
	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft)
{
	return Prepare_CompletePlayResources(
		patternIds,
		bundleIds,
		sourceRevision,
		ready,
		status,
		wholeRaid,
		std::move(draft),
		true);
}

// members가 비어 있는 경우 false를 반환한다. document.Find_Instance에 member를 인자로 전달한다.
bool_t CLevel_KoukuSaydonArena::Can_StartCompositionWorld(
	const string& instanceId, string& status, const CWorldSequenceDocument* sourceDocument) const
{
	const auto& document = sourceDocument ? *sourceDocument : m_SequencePlayer.Get_Document();
	const auto members = CompositionWorldMotions(document, instanceId);

	// 판단 1. members에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (members.empty())
	{
		status = "WORLD group has no enabled motions: " + instanceId;
		return false;
	}

	set<pair<WORLD_SEQUENCE_TARGET_KIND, string>> sharedTargets;

	for (const auto& member : members)
	{
		const auto* source = document.Find_Instance(member);

		// 판단 2. source의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!source || !source->enabled)
		{
			status = "WORLD instance is unavailable: " + member;
			return false;
		}

		for (const auto& binding : source->bindings)
		{
			if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				sharedTargets.emplace(binding.targetKind, binding.targetId);
			}
		}
	}

	if (sharedTargets.empty())
	{
		return true;
	}

	const auto conflicts = [&](const CWorldSequencePlayer& player)
	{
		// 판단 3. player.Get_Document().Get_Instances()의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
		for (const auto& active : player.Get_Document().Get_Instances())
		{
			if (player.Is_Playing(active.instanceId))
			{
				// 판단 3-1. active.bindings의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
				for (const auto& binding : active.bindings)
				{
					if (sharedTargets.contains({binding.targetKind, binding.targetId}))
					{
						return true;
					}
				}
			}
		}

		return false;
	};

	if (conflicts(m_SequencePlayer))
	{
		status = "WORLD map/deploy target is already owned by an active level cue: " + instanceId;
		return false;
	}

	for (const auto& [id, cue] : m_OwnedWorldCues)
	{
		if (conflicts(*cue.player))
		{
			status = "WORLD map/deploy target is already owned by another run/member cue: " + instanceId;
			return false;
		}
	}

	return true;
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Resolve_OccurrenceWorldPivot(KoukuSaydonPresentationPlayer_Occurrence.cpp)
bool_t CLevel_KoukuSaydonArena::Try_GetOwnedCompositionWorldPivot(
	uint32_t runEpoch,
	const string& memberId,
	const string& sequenceId,
	const string& cueId,
	float4x4_t& out,
	const uint32_t emissionIndex,
	const uint32_t patternSequence,
	const string& bone,
	const bool_t boneRotation,
	const string& effectTrackId) const
{
	// 판단 1. 실행 세대·멤버·시퀀스와 선택한 패턴/큐 조건에 맞는 월드 큐 하나를 찾는다. 없거나 여러 개면 실패하고,
	// 유일한 경우 지정 방출·본의 기준점을 out에 계산한다.
	const OWNED_WORLD_CUE* found = nullptr;

	for (const auto& [id, cue] : m_OwnedWorldCues)
	{
		if (cue.runEpoch == runEpoch && cue.memberId == memberId && cue.sequenceId == sequenceId &&
			(!patternSequence || cue.patternSequence == patternSequence) &&
			(cueId.empty() || cue.occurrenceId == cueId))
		{
			if (found)
			{
				return false;
			}

			found = &cue;
		}
	}

	return found &&
		   CompositionWorldPivot(*found->player, sequenceId, out, emissionIndex, bone, boneRotation, effectTrackId);
}

// 호출 위치 · CLevel_KoukuSaydonArena::Initialize
bool CLevel_KoukuSaydonArena::Prepare_EntryRaidResources(string& status)
{
	const auto started = GetTickCount64();

	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Level.Kouku.RaidResources.Prewarm");
	CKoukuSaydonBossTool published;

	if (!published.Reload(status))
	{
		return false;
	}

	const auto& patterns = published.Get_PlayAllPatternIds();
	const auto sourceRevision = published.Get_SourceRevision();
	bool ready = false;

	// 판단 1. Loader already admitted this WORLD document. Preserve its models and pools;
	// 서버 PREPARING 응답에서도 바로 이 선택을 소비한다.
	if (!Prepare_CompletePlayResources(patterns, {}, sourceRevision, ready, status, true, {}, false))
	{
		return false;
	}

	const auto& resources = m_CompletePlayPreparation->resources;
	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(resources.V1EffectIds);

	if (!resources.V1EffectIds.empty() &&
		(!probe.bCatalogRevisionCurrent || !probe.bSettled || probe.iFailedCount || probe.iUnavailableCount ||
		 !probe.strBlockingFailure.empty() || probe.iPreparedCount != resources.V1EffectIds.size()))
	{
		status = "Release raid resources were not settled by the loading barrier: " + probe.strBlockingFailure;
		return false;
	}

	// 호출마다 배우·V2·WORLD 준비 항목 중 하나를 진행한 뒤 바인딩 원형을
	// 최대 하나 처리한다. 레벨 활성화가 스레드를 소유하는 동안 비동기 완료를 기다리지 않는다.
	const size_t maximumSteps = resources.BossArchetypeIds.size() + resources.V2Effects.size() +
								resources.WorldInstanceIds.size() + m_CompletePlayPreparation->worldCloneCount +
								m_CompletePlayPreparation->worldSubsetIds.size() + CActorCatalog::Get_Bosses().size() +
								2u;

	for (size_t step = 0u; step < maximumSteps && !ready; ++step)
	{
		// 판단 2. std::to_string도 sourceRevision를 사용하므로 먼저 Prepare_CompletePlayResources의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!Prepare_CompletePlayResources(patterns, {}, sourceRevision, ready, status, true, {}, false))
		{
			return false;
		}
	}

	if (!ready)
	{
		status = "Release raid preparation did not finish within its dependency bound: " + status;
		return false;
	}

	if (!Prepare_ServerRaidGatePresentation("GATE1", status))
	{
		return false;
	}

	Write_EffectFailureDiagnostic(
		"Kouku.Loading.RaidPrepared",
		"elapsed_ms=" + std::to_string(GetTickCount64() - started) + " source_revision=" +
			std::to_string(sourceRevision) + " world_instances=" + std::to_string(resources.WorldInstanceIds.size()));

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Prepare_EntryRaidResources
bool CLevel_KoukuSaydonArena::Prepare_CompletePlayResources(
	const vector<string>& patternIds,
	const vector<string>& bundleIds,
	const uint32_t sourceRevision,
	bool& ready,
	string& status,
	const bool wholeRaid,
	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft,
	const bool reloadWorld)
{
	ready = false;

	const auto& document = m_SequencePlayer.Get_Document();
	const auto v1Revision = CEffectCatalog::Get_RuntimeRevision();
	const auto v2Generation = CEffectV2Runtime::Cache_Generation();

	if (!m_CompletePlayPreparation || m_CompletePlayPreparation->selectedPatterns != patternIds ||
		m_CompletePlayPreparation->selectedBundles != bundleIds ||
		m_CompletePlayPreparation->sourceRevision != sourceRevision ||
		m_CompletePlayPreparation->wholeRaid != wholeRaid || m_CompletePlayPreparation->draft != draft)
	{
		// 판단 1. 아레나 입장 뒤 게시가 끝날 수 있으므로 새 요청마다 유휴 런타임 기준을
		// 한 번 갱신한다. 활성 큐와 편집 초안은 이미 갖고 있던 스냅샷을 유지한다.
		if (m_SequencePlayer.Has_ActiveInstances())
		{
			// 늦게 참가한 플레이어는 공통 PREPARING 직전에 입장 WORLD
			// 큐를 소비할 수 있다. 이때 사용 중은 준비 대기이며
			// PREPARE_FAILED가 아니다. 레벨의 일반 Update가 서버 소유 큐를
			// 계속 진행하고 재생 중 파일을 읽거나 문서·모델 풀을 교체하지 않는다.
			status = "Waiting for the current WORLD sequence to finish before preparing Complete Play";
			size_t shown = 0u;

			for (const auto& instance : document.Get_Instances())
			{
				if (!m_SequencePlayer.Is_Playing(instance.instanceId))
				{
					continue;
				}

				if (shown == 4u)
				{
					status += ", ...";
					break;
				}

				status += (shown++ == 0u ? ": " : ", ") + instance.instanceId;
			}

			status += ". Preparation will continue automatically.";
			return true;
		}

		if (reloadWorld && !Reload_WorldObjectRuntime(status))
		{
			return false;
		}

		COMPLETE_PLAY_PREPARATION staged;
		staged.selectedPatterns = patternIds;
		staged.selectedBundles = bundleIds;
		staged.sourceRevision = sourceRevision;

		if (!CLoading_BossKoukuSaydon::Collect_CompletePlayResources(
				patternIds,
				bundleIds,
				sourceRevision,
				staged.resources,
				status,
				draft))
		{
			return false;
		}

		staged.draft = draft;
		staged.wholeRaid = wholeRaid;

		if (wholeRaid)
		{
			// 판단 2. 레이드 전체 재생은 이후 관문까지 넘어간다. 원본 Sequence 레인과
			// 활성 WORLD를 포함한 Release 이펙트 의존성 집합을 재사용한다.
			if (!CKoukuSaydonPresentationPlayer::Collect_ProductEffectTargets(
					staged.resources.V1EffectIds,
					staged.resources.V2Effects,
					status))
			{
				return false;
			}

			// 판단 3. staged.resources.WorldInstanceIds에 넣을 값은 document.Get_Instances()의 각 항목에서 가져온다.
			for (const auto& instance : document.Get_Instances())
			{
				if (instance.enabled)
				{
					staged.resources.WorldInstanceIds.push_back(instance.instanceId);
				}
			}
		}

		// 단독/초안 패턴도 카드미로 trigger가 있으면 Server 진입 전에 같은 행진을
		// 준비한다. 특정 패턴 번호를 하드코딩하지 않아 자식/Bundle closure도 적용된다.
		if (staged.resources.bUsesCardMaze && !wholeRaid)
		{
			for (const auto& instance : document.Get_Instances())
			{
				if (instance.enabled && instance.instanceId.starts_with("cardmiro.march.instance."))
				{
					staged.resources.WorldInstanceIds.push_back(instance.instanceId);
				}
			}
		}

		set<string> v1(staged.resources.V1EffectIds.begin(), staged.resources.V1EffectIds.end());
		set<pair<string, string>> v2(staged.resources.V2Effects.begin(), staged.resources.V2Effects.end());
		set<string> motions, queued(staged.resources.WorldInstanceIds.begin(), staged.resources.WorldInstanceIds.end());

		// 그룹 자식과 NEXT 상태는 선택한 스테이지가 끝난 뒤에도 시작할 수
		// 있다. 그러므로 실행 초기 준비가 완료될 때 이 항목들도 포함해야 한다.
		while (!queued.empty())
		{
			const auto id = *queued.begin();
			queued.erase(queued.begin());

			if (motions.contains(id))
			{
				continue;
			}

			if (const auto* group = document.Find_ObjectResource(id); group && !group->motionInstanceIds.empty())
			{
				const auto members = CompositionWorldMotions(document, id);

				// 판단 4. members에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
				if (members.empty())
				{
					status = "Complete Play WORLD group has no admitted motions: " + id;
					return false;
				}

				queued.insert(members.begin(), members.end());
				continue;
			}

			const auto* instance = document.Find_Instance(id);
			const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

			// 판단 5. instance의 멤버 motionEnd에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!instance || !instance->enabled || !sequence)
			{
				status = "Complete Play WORLD is absent, disabled or has no template: " + id;
				return false;
			}

			if (motions.size() >= 16384u)
			{
				status = "Complete Play WORLD closure exceeds its bounded capacity.";
				return false;
			}

			motions.insert(id);

			// 판단 6. WORLD_SEQUENCE_MOTION_END::NEXT 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
			if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
			{
				queued.insert(instance->nextMotionId);
			}

			for (const auto& effect : sequence->effectTracks)
			{
				if (effect.resourceKind == "V1_EFFECT")
				{
					v1.insert(effect.resourceId);
				}
				else
				{
					v2.emplace(effect.resourceKind, effect.resourceId);
				}
			}
		}

		for (const auto& id : staged.resources.BossArchetypeIds)
		{
			const auto* actor = CActorCatalog::Find_Boss(id);

			// 판단 7. actor의 멤버 defaultParticles에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!actor)
			{
				status = "Complete Play boss catalog entry is unavailable: " + id;
				return false;
			}

			for (const auto& effect : actor->defaultParticles)
			{
				v1.insert(effect.effectAssetId);
			}

			for (const auto& effect : actor->combatObjectVisuals)
			{
				if (effect.activeEffectKind == BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1)
				{
					v1.insert(effect.effectAssetId);
				}
				else
				{
					v2.emplace("GROUP", effect.effectV2Group.groupId);
				}

				if (!effect.hitEffectAssetId.empty())
				{
					v1.insert(effect.hitEffectAssetId);
				}

				if (!effect.armedEffectAssetId.empty())
				{
					v1.insert(effect.armedEffectAssetId);
				}
			}
		}

		staged.resources.V1EffectIds.assign(v1.begin(), v1.end());
		staged.resources.V2Effects.assign(v2.begin(), v2.end());
		staged.resources.WorldInstanceIds.assign(motions.begin(), motions.end());

		const auto isPreparedMechanic = [](const string& objectId)
		{
			return objectId == "world.object.kouku.odd_doll.large" ||
				   objectId == "world.object.kouku.mario_circus_ball" ||
				   objectId == "world.object.kouku.cutting_blade" || objectId == "world.object.kouku.hook";
		};
		map<string, COMPLETE_PLAY_PREPARATION::WORLD_CLONE_RESERVATION> reservations;
		set<string> subsetRoots;

		for (const auto& group : staged.resources.WorldSpawnGroups)
		{
			map<string, uint32_t> groupCounts;

			for (const auto& root : group)
			{
				for (const auto& id : CompositionWorldMotions(document, root))
				{
					const auto* instance = document.Find_Instance(id);

					if (!instance || !instance->enabled || instance->bindings.size() != 1u ||
						instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
					{
						continue;
					}

					const auto& objectId = instance->bindings.front().targetId;

					if (!isPreparedMechanic(objectId))
					{
						continue;
					}

					const auto* sequence = document.Find_Template(instance->templateId);

					if (!sequence || instance->anchorKind != "WORLD")
					{
						status = "Complete Play WORLD clone reservation has an invalid spawn: " + id;
						return false;
					}

					const uint32_t copies = sequence->objectMotion.EmissionCount();
					auto& count = groupCounts[objectId];

					if (!copies || copies > 128u || count > 128u - copies)
					{
						status = "Complete Play WORLD clone reservation exceeds 128 for " + objectId;
						return false;
					}

					count += copies;
					auto& reservation = reservations[objectId];

					if (reservation.instanceId.empty())
					{
						reservation.instanceId = id;
					}

					reservation.copies = (std::max)(reservation.copies, count);
					subsetRoots.insert(root);
				}
			}
		}

		// 판단 8. 상태별 최소 수량을 유지하고 명시적 스폰 없이도 도달하는
		// 활성 기믹 리소스에 방출기 한 세트 이상을 확보한다.
		for (const auto& id : staged.resources.WorldInstanceIds)
		{
			const auto* instance = document.Find_Instance(id);

			// 판단 8-1. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!instance || instance->bindings.size() != 1u ||
				instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				continue;
			}

			const auto& objectId = instance->bindings.front().targetId;
			uint32_t copies = id == "world.object.instance.kouku.card"         ? 6u
							  : id == "world.object.instance.kouku.joker_card" ? 1u
							  : (objectId == "world.object.kouku.mario_circus_ball" ||
								 objectId == "world.object.kouku.odd_doll.large")
								  ? 4u
								  : 0u;

			if (isPreparedMechanic(objectId))
			{
				const auto* sequence = document.Find_Template(instance->templateId);

				if (!sequence || instance->anchorKind != "WORLD")
				{
					status = "Complete Play WORLD clone reservation has an invalid motion: " + id;
					return false;
				}

				copies = (std::max)(copies, sequence->objectMotion.EmissionCount());
			}

			if (!copies)
			{
				continue;
			}

			if (copies > 128u)
			{
				status = "Complete Play WORLD clone reservation exceeds 128 for " + objectId;
				return false;
			}

			auto& reservation = reservations[objectId];

			if (reservation.instanceId.empty())
			{
				reservation.instanceId = id;
			}

			reservation.copies = (std::max)(reservation.copies, copies);
		}

		// Server Complete Play/Release 진입도 상태 기반 카드미로 행진의 동시 clone을
		// 같은 Level pool에 준비한다. 패턴 WORLD 목록 밖의 replicated mechanic이다.
		if (wholeRaid || staged.resources.bUsesCardMaze)
		{
			vector<pair<string, uint32_t>> mazeClones;

			if (!Collect_CardMazeCloneReservations(document, mazeClones, status))
			{
				return false;
			}

			for (const auto& [id, copies] : mazeClones)
			{
				const auto* instance = document.Find_Instance(id);
				auto& reservation = reservations[instance->bindings.front().targetId];

				if (reservation.instanceId.empty())
				{
					reservation.instanceId = id;
				}

				reservation.copies = (std::max)(reservation.copies, copies);
			}
		}

		for (auto& [objectId, reservation] : reservations)
		{
			if (staged.worldCloneCount + reservation.copies > 1024u)
			{
				status = "Complete Play WORLD clone reservations exceed the Level capacity of 1024.";
				return false;
			}

			staged.worldCloneCount += reservation.copies;
			staged.worldCloneReservations.push_back(std::move(reservation));
		}

		staged.worldSubsetIds.assign(subsetRoots.begin(), subsetRoots.end());
		vector<string> registered;

		if (!staged.resources.V1EffectIds.empty() && !CEffectPresentationService::Queue_ProductTargets_Priority(
														 staged.resources.V1EffectIds,
														 registered,
														 status))
		{
			return false;
		}

		staged.v1Revision = CEffectCatalog::Get_RuntimeRevision();
		staged.v2Generation = v2Generation;
		staged.worldRevision = document.Get_Revision();
		m_CompletePlayPreparation = std::move(staged);
		status = "Complete Play is preparing the entire selected dependency closure; Server playback has not started.";
		return true;
	}

	auto& pending = *m_CompletePlayPreparation;

	if (pending.v1Revision != v1Revision || pending.v2Generation != v2Generation ||
		pending.worldRevision != document.Get_Revision())
	{
		status =
			"Complete Play resource catalog or WORLD revision changed during preparation. Start the updated selection explicitly.";
		return false;
	}

	const auto& resources = pending.resources;
	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(resources.V1EffectIds);

	if (!resources.V1EffectIds.empty() &&
		(!probe.strBlockingFailure.empty() || probe.iFailedCount || probe.iUnavailableCount))
	{
		status = "Complete Play Effect preparation failed. " + probe.strBlockingFailure;

		for (const auto& id : resources.V1EffectIds)
		{
			const auto reason = CEffectPresentationService::Get_ProductCuePreparationFailure(id);

			if (!reason.empty())
			{
				status += " " + id + ": " + reason;
			}
		}

		if (probe.iUnavailableCount)
		{
			status += " Unavailable targets=" + std::to_string(probe.iUnavailableCount);
		}

		return false;
	}

	status = "Preparing Complete Play: V1 " + std::to_string(probe.iPreparedCount) + "/" +
			 std::to_string(resources.V1EffectIds.size()) + ", V2 " + std::to_string(pending.v2Index) + "/" +
			 std::to_string(resources.V2Effects.size()) + ", actors " + std::to_string(pending.actorIndex) + "/" +
			 std::to_string(resources.BossArchetypeIds.size()) + ", WORLD " + std::to_string(pending.worldIndex) + "/" +
			 std::to_string(resources.WorldInstanceIds.size()) + ", clone pools " +
			 std::to_string(pending.worldCloneIndex) + "/" + std::to_string(pending.worldCloneReservations.size()) +
			 ", spawn documents " + std::to_string(pending.worldSubsetIndex) + "/" +
			 std::to_string(pending.worldSubsetIds.size()) + ". Server playback has not started.";

	// GPU·컨텍스트 작업은 기존 메인 스레드에서 처리한다. Update당
	// V2·모델·WORLD 항목을 최대 하나 준비하며 V1은 기존 작업 큐를 사용한다.
	// 판단 9. pending.actorIndex를 resources.BossArchetypeIds의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
	// 위치다.
	if (pending.actorIndex < resources.BossArchetypeIds.size())
	{
		const auto& id = resources.BossArchetypeIds[pending.actorIndex];

		if (FAILED(
				CLoading_BossKoukuSaydon::Ensure_Prototypes(
					m_pDevice,
					m_pContext,
					ETOUI(LEVEL::KOUKUSAYDON_ARENA),
					id)))
		{
			status = "Complete Play boss preparation failed: " + id + "; " + CLoading_BossKoukuSaydon::Get_Status();
			return false;
		}

		++pending.actorIndex;
		return true;
	}

	if (pending.v2Index < resources.V2Effects.size())
	{
		string reason;

		if (!CKoukuSaydonPresentationPlayer::Prewarm_ProductEffectResources(
				m_pDevice,
				m_pContext,
				{resources.V2Effects[pending.v2Index]},
				reason))
		{
			status = std::move(reason);
			return false;
		}

		++pending.v2Index;
		return true;
	}

	if (!resources.V1EffectIds.empty() &&
		(!probe.bCatalogRevisionCurrent || !probe.bSettled || probe.iPreparedCount != resources.V1EffectIds.size()))
	{
		return true;
	}

	if (pending.worldIndex < resources.WorldInstanceIds.size())
	{
		const auto& id = resources.WorldInstanceIds[pending.worldIndex];
		const auto targets = Make_WorldSequenceTargets();

		if (!m_SequencePlayer.Prepare_InstanceResources(id, targets))
		{
			status = "Complete Play WORLD preparation failed: " + id + "; " + m_SequencePlayer.Get_Status();
			return false;
		}

		++pending.worldIndex;
		return true;
	}

	if (pending.worldCloneIndex < pending.worldCloneReservations.size())
	{
		const auto& reservation = pending.worldCloneReservations[pending.worldCloneIndex];
		bool_t poolReady = false;

		if (!m_SequencePlayer.Prewarm_ObjectInstancesStep(
				reservation.instanceId,
				reservation.copies,
				Make_WorldSequenceTargets(),
				poolReady))
		{
			status = "Complete Play WORLD clone preparation failed: " + reservation.instanceId + "; " +
					 m_SequencePlayer.Get_Status();
			return false;
		}

		if (poolReady)
		{
			++pending.worldCloneIndex;
		}

		return true;
	}

	if (pending.worldSubsetIndex < pending.worldSubsetIds.size())
	{
		const auto& id = pending.worldSubsetIds[pending.worldSubsetIndex];

		if (!m_SequencePlayer.Prepare_PlaybackSubset(id, Make_WorldSequenceTargets(), status))
		{
			return false;
		}

		++pending.worldSubsetIndex;
		return true;
	}

	bool bindingsReady = false;

	if (!CLoading_BossKoukuSaydon::Prepare_ProductBindings(
			ETOUI(LEVEL::KOUKUSAYDON_ARENA),
			sourceRevision,
			bindingsReady,
			status,
			pending.draft))
	{
		return false;
	}

	if (!bindingsReady)
	{
		return true;
	}

	ready = true;
	status = "Complete Play dependencies are fully prepared.";

	return true;
}

// Bundle 상태와 개별 PLAY/STOP 중 먼저 도착한 쪽이 세대를 연다. 옛 세대는 현재 재생에 손대지 않는다.
bool CLevel_KoukuSaydonArena::Try_AdmitWorldCueEpoch(uint32_t epoch, const CWorldSequencePlayer::TARGET_SET& targets)
{
	if (epoch <= m_iLatestWorldRunEpoch)
	{
		return epoch == m_iLatestWorldRunEpoch;
	}

	Stop_OwnedWorldCues(targets);
	m_StoppedWorldOwners.clear();
	m_ConsumedWorldCueIds.clear();
	m_iLatestWorldRunEpoch = epoch;

	return true;
}

// 관문 재시작과 실행 세대 교체가 함께 쓰는 연출 해제다. 중복 방지 기록은 같은 세대의 재시작 동안 유지한다.
void CLevel_KoukuSaydonArena::Stop_OwnedWorldCues(const CWorldSequencePlayer::TARGET_SET& targets)
{
	for (auto& [id, cue] : m_OwnedWorldCues)
	{
		cue.player->Stop_All(targets, true);
	}

	m_OwnedWorldCues.clear();
	m_PendingOwnedWorldCues.clear();
}

void CLevel_KoukuSaydonArena::Consume_OwnedWorldCue(
	const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play, const CWorldSequencePlayer::TARGET_SET& targets)
{
	using LostArk::Shared::WORLD_SEQUENCE_OPERATION;

	// 판단 1. WORLD_SEQUENCE_OPERATION::STOP_OWNER 상태에 들어온 경우의 동작은 Stop_SequenceOwner 호출로 처리한다.
	if (play.eOperation == WORLD_SEQUENCE_OPERATION::STOP_OWNER)
	{
		Stop_SequenceOwner(play.iRunEpoch, play.strMemberId, play.iPatternSequence, targets);
		return;
	}

	if (!Try_AdmitWorldCueEpoch(play.iRunEpoch, targets))
	{
		return;
	}

	// 판단 2. 자연 완료는 보스의 패턴 진행만 풀어 준다. 독립 월드 행과 준비 대기 중인 PLAY는 각자의 종료 시각까지 유효하다.
	if (play.eOperation == WORLD_SEQUENCE_OPERATION::FINISH_OWNER)
	{
		return;
	}

	const auto owner = std::to_string(play.iRunEpoch) + ":" + play.strMemberId;
	const auto runOwner = std::to_string(play.iRunEpoch) + ":";

	// 마리오 부모와 2페이즈 후속 패턴은 같은 실행·멤버를 사용한다.
	// 패턴 순번이 있으면 그 패턴만, 0이면 해당 소유자 범위 전체를 중지한다.
	const auto patternOwner = owner + ":pattern:" + std::to_string(play.iPatternSequence);
	const string key = owner + ":" + play.strCueId;

	if (play.eOperation == WORLD_SEQUENCE_OPERATION::STOP_CUE)
	{
		// 개별 큐 중지를 먼저 기억해 늦게 도착한 같은 큐의 PLAY가 되살리지 못하게 한다.
		m_ConsumedWorldCueIds.insert(key);
		std::erase_if(
			m_PendingOwnedWorldCues,
			[&](const auto& cue)
			{
				return cue.iRunEpoch == play.iRunEpoch && cue.strMemberId == play.strMemberId &&
					   cue.strCueId == play.strCueId;
			});

		if (const auto cue = m_OwnedWorldCues.find(key); cue != m_OwnedWorldCues.end())
		{
			cue->second.player->Stop_All(targets, true);
			m_OwnedWorldCues.erase(cue);
		}

		return;
	}

	// 판단 3. 완료 통보 뒤에도 독립 행의 유효 시간이 남아 있으면 늦은 PLAY를 받을 수 있다.
	// 명시적 STOP은 해당 범위의 재시도를 닫고 FINISH는 행 자체의 시계를 유지한다.
	if (m_StoppedWorldOwners.contains(owner) || m_StoppedWorldOwners.contains(runOwner) ||
		m_StoppedWorldOwners.contains(patternOwner))
	{
		return;
	}

	if (m_ConsumedWorldCueIds.contains(key))
	{
		return; // 같은 실행·큐의 reliable 재송신은 한 번만 소비한다.
	}

	if (m_ConsumedWorldCueIds.size() >= 65536u)
	{
		OutputDebugStringA("[KoukuWORLD] Run cue capacity exceeded.\n");
		return;
	}

	const auto defer = [&]()
	{
		const bool pending = std::any_of(
			m_PendingOwnedWorldCues.begin(),
			m_PendingOwnedWorldCues.end(),
			[&](const auto& value)
			{
				return value.iRunEpoch == play.iRunEpoch && value.strMemberId == play.strMemberId &&
					   value.strCueId == play.strCueId;
			});

		if (!pending && m_PendingOwnedWorldCues.size() < 1024u)
		{
			m_PendingOwnedWorldCues.push_back(play);
		}
		else if (!pending)
		{
			OutputDebugStringA("[KoukuWORLD] Pending presentation cue capacity exceeded.\n");
		}
	};
	float seconds = 0.f;
	const auto tick = (std::max)(play.iServerTick, m_Replication.Get_LastServerTick());

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(tick, play.iStartTick, 30.f, seconds))
	{
		return;
	}

	const float ageMs = seconds * 1000.f;

	if (!play.strTargetSequenceInstanceId.empty() && play.iDurationMs && ageMs >= play.iDurationMs)
	{
		return;
	}

	if (!play.bUntilDestroyed && play.strTargetSequenceInstanceId.empty() &&
		ageMs >=
			CompositionWorldSpan(m_SequencePlayer, play.strSequenceInstanceId, play.fPlaybackSpeed, play.iDurationMs))
	{
		return;
	}

	string effectStatus;
	const auto preparation =
		PrepareCompositionWorldEffects(m_SequencePlayer.Get_Document(), play.strSequenceInstanceId, effectStatus);

	if (preparation == WORLD_EFFECT_PREPARATION::PENDING)
	{
		defer();
		return;
	}

	if (preparation == WORLD_EFFECT_PREPARATION::FAILED)
	{
		m_ConsumedWorldCueIds.insert(key);
		Write_EffectFailureDiagnostic("Kouku.world.prepare", key + ": " + effectStatus);
		OutputDebugStringA(("[KoukuWORLD] " + effectStatus + "\n").c_str());
		return;
	}

	if (!play.strTargetSequenceInstanceId.empty())
	{
		OWNED_WORLD_CUE* target = nullptr;

		for (auto& [id, cue] : m_OwnedWorldCues)
		{
			if (cue.runEpoch == play.iRunEpoch && cue.memberId == play.strMemberId &&
				cue.sequenceId == play.strTargetSequenceInstanceId &&
				(play.strTargetCueId.empty() || cue.cueId == play.strTargetCueId))
			{
				if (target)
				{
					OutputDebugStringA("[KoukuWORLD] Ambiguous owned motion target.\n");
					return;
				}

				target = &cue;
			}
		}

		// 판단 4. target의 멤버 startTick에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!target)
		{
			// 판단 4-1. 비동기 이펙트 준비 때문에 해당 큐의 reliable 시작 명령이 아직 보류 중일 수 있다.
			if (std::any_of(
					m_PendingOwnedWorldCues.begin(),
					m_PendingOwnedWorldCues.end(),
					[&](const auto& pending)
					{
						return pending.iRunEpoch == play.iRunEpoch && pending.strMemberId == play.strMemberId &&
							   pending.strSequenceInstanceId == play.strTargetSequenceInstanceId &&
							   (play.strTargetCueId.empty() || pending.strCueId == play.strTargetCueId);
					}))
			{
				defer();
			}
			else
			{
				OutputDebugStringA("[KoukuWORLD] Owned motion target is unavailable.\n");
			}

			return;
		}

		float motionSeconds = 0.f;

		if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				play.iStartTick,
				target->startTick,
				30.f,
				motionSeconds))
		{
			return;
		}

		const float present = (std::max)(target->clockMs, motionSeconds * 1000.f + ageMs);
		auto motionTargets = targets;
		motionTargets.objectEmissionAnchor = target->emissionAnchor;

		if (!target->player->Seek_InstanceToMs(target->sequenceId, motionSeconds * 1000.f, motionTargets) ||
			!target->player->Apply_ObjectMotion(target->sequenceId, play.strSequenceInstanceId, motionTargets))
		{
			OutputDebugStringA(("[KoukuWORLD] " + target->player->Get_Status() + "\n").c_str());
		}

		m_ConsumedWorldCueIds.insert(key);
		target->clockMs = present;
		(void)target->player->Seek_InstanceToMs(target->sequenceId, present, motionTargets);
		return;
	}

	// 판단 5. m_OwnedWorldCues에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 old에 이어 받는다.
	for (auto old = m_OwnedWorldCues.begin(); old != m_OwnedWorldCues.end();)
	{
		float elapsed = 0.f;

		if (old->second.durationMs &&
			CActionPresentationTimeline::Try_ResolveActionAgeSeconds(tick, old->second.startTick, 30.f, elapsed) &&
			elapsed * 1000.f >= old->second.player->Get_LongestElapsedSpanMs())
		{
			old->second.player->Stop_All(targets, true);
			old = m_OwnedWorldCues.erase(old);
		}
		else
		{
			++old;
		}
	}

	string status;

	if (!Can_StartCompositionWorld(play.strSequenceInstanceId, status))
	{
		OutputDebugStringA(("[KoukuWORLD] " + status + "\n").c_str());
		return;
	}

	auto cueTargets = targets;
	const auto& run = m_Replication.Get_KoukuBundleState();
	const auto member = std::find_if(
		run.Members.begin(),
		run.Members.end(),
		[&](const auto& value)
		{
			return value.strMemberId == play.strMemberId;
		});

	if (!play.bUntilDestroyed && (run.iRunEpoch != play.iRunEpoch || !m_WorldEmissionResolver ||
								  !m_WorldEmissionResolver(
									  run.iPinnedSourceRevision,
									  member == run.Members.end() ? string{} : member->strPatternId,
									  play.strOccurrenceId,
									  cueTargets.objectEmissionAnchor)))
	{
		defer();
		return;
	}

	BindCompositionGroupOrigin(m_SequencePlayer.Get_Document(), play.strSequenceInstanceId, cueTargets);

	auto player = std::make_shared<CWorldSequencePlayer>();
	player->Set_SoundAudience(Is_SequenceSoundAudience);

	const auto placement = WorldPlacementFromCue(play);

	if (!player->Set_PlaybackSubset(m_SequencePlayer, play.strSequenceInstanceId, targets, status) ||
		!PrepareCompositionWorld(*player, play.strSequenceInstanceId, targets, placement, status) ||
		!PlayCompositionWorld(
			*player,
			play.strSequenceInstanceId,
			cueTargets,
			play.fPlaybackSpeed,
			float3_t(play.fPositionOffsetX, play.fPositionOffsetY, play.fPositionOffsetZ),
			play.iDurationMs,
			placement) ||
		!player->Seek_AllToMs(ageMs, cueTargets))
	{
		const auto failure = status.empty() ? player->Get_Status() : status;
		player->Stop_All(targets, true);
		Write_EffectFailureDiagnostic("Kouku.world.play", key + ": " + play.strSequenceInstanceId + ": " + failure);
		OutputDebugStringA(("[KoukuWORLD] " + failure + "\n").c_str());
		return;
	}

	OWNED_WORLD_CUE cue;
	cue.runEpoch = play.iRunEpoch;
	cue.patternSequence = play.iPatternSequence;
	cue.startTick = play.iStartTick;
	cue.durationMs = play.iDurationMs;
	cue.untilDestroyed = play.bUntilDestroyed;
	cue.combatBodyNetEntityId = play.iCombatBodyNetEntityId;
	cue.memberId = play.strMemberId;
	cue.cueId = play.strCueId;
	cue.occurrenceId = play.strOccurrenceId;
	cue.sequenceId = play.strSequenceInstanceId;
	cue.emissionAnchor = std::move(cueTargets.objectEmissionAnchor);
	cue.clockMs = ageMs;
	cue.player = std::move(player);
	m_OwnedWorldCues.emplace(key, std::move(cue));
	m_ConsumedWorldCueIds.insert(key);
}

// 쿠크 레이드 레벨을 생성·초기화하고 성공한 경우에만 소유권을 반환한다.
unique_ptr<Client::CLevel_KoukuSaydonArena> CLevel_KoukuSaydonArena::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CLevel_KoukuSaydonArena>(new CLevel_KoukuSaydonArena(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize()))
	{
		return nullptr;
	}

	return instance;
}
NS_END
