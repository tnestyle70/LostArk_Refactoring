// Server 시계나 미리보기 시계에 맞춰 composition의 이펙트·음향·광원·카메라·자막·월드 연출을 재생하고 정리한다.

#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "Loading_BossValtanAnimationBinding.h"
#include "EffectFailureDiagnostic.h"
#include "imgui.h"
#include "Engine_RenderTypes.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuPresentationSampling.h"
#include "KoukuPresentationOccurrence.h"
#include <random>
#include "KoukuSaydonAnimationBlend.h"
#include "Loading_BossKoukuSaydon.h"
#include "Gameplay/KoukuTargetTracking.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include "EffectV2_Catalog.h"
#include "Effect_Presentation.h"
#include "Loading_EffectCatalog.h"
#include "EffectCompositionModelPreview.h"
#include "Effect_Playback.h"
#include "NetworkManager.h"
#include "EffectV2_Object.h"
#include "EffectV2_Runtime.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "CombatHUDViewModel.h"
#include "Level_KoukuSaydonArena.h"
#include "LightResourceCatalog.h"
#include "Loading_MapCatalog.h"
#include "Presentation_Manager.h"
#include "Model.h"
#include "KoukuSaydon.h"
#include "Monster.h"
#include "WorldSequencePlayer.h"
#include "WorldGameplayDocument.h"
#include "ProjectDataRoot.h"
#include "RenderingProfileService.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include "Transform.h"
#include "UILayoutRuntime.h"
#include <memory_resource>

using namespace LostArk::Shared;

using namespace Client::KoukuPresentation;

// V2 GPU 리소스 캐시와 같은 소유 스레드에서만 접근한다. 아레나 리소스를
// 다시 모으거나 저작 도구가 V2 캐시를 무효화하면 CPU 스냅샷도 비운다.
map<string, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>> RAID_EFFECT_CACHE::Snapshots;
uint64_t RAID_EFFECT_CACHE::Generation = 0u;

NS_BEGIN(Client)

// MainApp이 모은 이번 프레임의 서버 스냅샷과 프레임 간격(초)으로 Client 표현을 갱신한다.
void CKoukuSaydonPresentationPlayer::Update(
	float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	// Engine::CProfilerScope updateScope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.Update");
	// 미리보기가 이 호출 뒤에도 표적을 조회할 수 있도록 스냅샷과 약한 참조를 복사한다.
	m_LogicPreviewPlayers = players;

	if (!std::isfinite(dt) || dt < 0.f)
	{
		return;
	}

	Sync_PreviewSourceVisibility(bosses);
	Rebuild_LightTargets(bosses, players);

	// 판단 1. 최초 자동 로드는 한 번만 시도한다. 시도 여부와 실제 로드 성공 여부는 별도 상태다.
	if (!m_bProductAttempted)
	{
		string status;
		(void)Reload_Product(status);
	}

	Update_BossAfterimages(bosses);
	Update_TargetedCombatVisuals(dt, bosses);
	Update_ContactCombatEffects(dt);

	// 서버 실행 사본이 아직 준비되지 않았으면 이번 프레임의 카드와 미리보기 처리를 건너뛴다.
	if (!Update_ProductSessions(dt, bosses, players))
	{
		return;
	}

	Update_PlayerCards(players);
	{
		// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.EncounterVisuals");
		Update_DiceBindVisuals(dt, bosses, players);
		Update_MazeMarks(players);
		Update_MarioMarks(players);
		Update_BingoBombs(dt, players);
		Update_BingoMarks(dt);
		Update_FearPresentation(dt, players);
	}
	// 로컬 미리보기 시계를 처리한 뒤 각 세션의 카메라·장면·조명 요청을 한 화면에 반영한다.
	Update_PreviewClock(dt);
	Refresh_SharedPresentation();
}

// MainApp이 표현 플레이어를 생성할 때 장치와 컨텍스트를 보관하고 미리보기의 기준 변환을 단위 행렬로 시작한다.
CKoukuSaydonPresentationPlayer::CKoukuSaydonPresentationPlayer(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, CRenderingProfileService& profiles)
	: m_Device(std::move(device)), m_Context(std::move(context)), m_Profiles(profiles)
{
	XMStoreFloat4x4(&m_PreviewPivot, XMMatrixIdentity());
}

CKoukuSaydonPresentationPlayer::~CKoukuSaydonPresentationPlayer()
{
	Reset();
}

NS_END

// Collect_FrameLights가 이번 프레임의 조명 설명과 디버그 표시 여부를 모은다. Submit_Presentation에서 제출할 목록과 예산으로 제외된 수를 함께 유지한다.
struct Client::CKoukuSaydonPresentationPlayer::FRAME_LIGHT_PROVIDER final : Engine::IPresentationProvider
{
	// CKoukuSaydonPresentationPlayer::FRAME_LIGHT_PROVIDER가 lights의 원소로 보관한다. 한 원소에는 desc, debugRender 값이 함께 들어간다.
	struct FRAME_LIGHT final
	{
		LIGHT_DESC desc;
		bool debugRender = false;
	};
	// 가상 호출 경로 · CKoukuSaydonPresentationPlayer::FRAME_LIGHT_PROVIDER::Submit_Presentation(KoukuSaydonPresentationPlayer.cpp)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	HRESULT Submit_Presentation() override
	{
		auto& presentation = CPresentation_Manager::Get();

		const auto count = lights.size();
		skippedByBudget = 0u;
		// 이 공급자가 한 프레임에 제출할 조명의 수는 모든 입력을 검증한 뒤 등록한다.
		presentation.Register_ProviderSubmissionExpectation(lights.size(), count, 0u, 0u);

		// 판단 1. 이 프레임에 유효한 조명만 연출 서비스에 제출한다. 개별 조명 추가가 실패하면 그 프레임 전체가 성공했다고
		// 보고하지 않는다.
		for (size_t i = 0u; i < count; ++i)
		{
			if (FAILED(presentation.Add_TransientLight(lights[i].desc)))
			{
				return E_FAIL;
			}
		}

		return S_OK;
	}
	vector<FRAME_LIGHT> lights;
	size_t skippedByBudget = 0u;
};

NS_BEGIN(Client)

// 조명 공급자가 이번 예산으로 제외한 조명의 수를 반환한다. 공급자가 아직 없으면 0이다.
size_t CKoukuSaydonPresentationPlayer::Light_SkippedByBudget() const
{
	return m_LightProvider ? m_LightProvider->skippedByBudget : 0u;
}

void CKoukuSaydonPresentationPlayer::Collect_FrameLights()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.FrameLights");
	if (!m_LightProvider)
	{
		m_LightProvider = std::make_shared<FRAME_LIGHT_PROVIDER>();
	}

	m_LightProvider->lights.clear();

	// 판단 1. m_pLightResources의 멤버 Find_Resource에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pLightResources)
	{
		return;
	}

	const auto collect = [&](const SESSION& session, bool preview, uint32_t bossId = 0u)
	{
		for (const auto& [id, row] : session.rows)
		{
			if (row.kind != KIND::LIGHT || row.failed || row.waitingForAnchor || row.lightWeight <= 0.f)
			{
				continue;
			}

			if (!m_FearSession.rows.empty() && &session != &m_FearSession)
			{
				continue;
			}

			const auto* resource = preview ? m_pLightResources->Find_Resource(row.assetId)
										   : m_pLightResources->Find_RuntimeResource(row.assetId);

			// 판단 2. resource의 멤버 eType에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!resource)
			{
				m_strStatus = "Light resource unavailable: " + row.assetId + "; other rows preserved.";
				continue;
			}

			const auto append = [&](const float4x4_t& pivot, const float anchorHeight)
			{
				LIGHT_DESC desc{};
				string status;

				if (!CLightResourceCatalog::Try_BuildAnchoredLightDesc(
						*resource,
						row.lightBox.Anchor.strAnchorKind,
						pivot,
						anchorHeight,
						row.lightWeight,
						desc,
						status))
				{
					m_strStatus = "Light occurrence isolated: " + id + "; " + status;
					return;
				}

				m_LightProvider->lights.push_back({desc, row.debugRender});
			};

			if (row.lightBox.Anchor.strAnchorKind == "PLAYER")
			{
				// 판단 3. 현재 캐릭터가 없으면 이번 프레임에 조명을 붙일 대상이 없다. 다음 프레임에도 이 행을 다시 시도할 수 있다.
				for (const auto& root : m_LightPlayerPivots)
				{
					float4x4_t pivot;

					if (Make_Pivot(row.lightBox, root, nullptr, pivot))
					{
						append(pivot, root._42);
					}
				}
			}
			else
			{
				append(row.pivot, row.placementAnchor._42);

				// 판단 4. 서버가 만든 동일 외형 배우는 원래 보스를 따라가는
				// 스포트라이트를 공유한다. 응시 분신의 변환과 애니메이션은 각 분신이 유지한다.
				// 추적 조명의 시각·페이드·밝기는 원래 occurrence에서 읽는다.
				if (preview || resource->eType != LIGHT::SPOT || row.lightBox.Anchor.strAnchorKind != "BOSS" ||
					!row.lightBox.Anchor.bFollowBoss)
				{
					continue;
				}

				const auto followers = m_LightBossFollowers.find(bossId);

				// 판단 5. m_LightBossFollowers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (followers == m_LightBossFollowers.end())
				{
					continue;
				}

				for (const auto& follower : followers->second)
				{
					const auto own = m_BossSessions.find(follower.entityId);
					const bool hasOwnLight =
						own != m_BossSessions.end() &&
						std::any_of(
							own->second.rows.begin(),
							own->second.rows.end(),
							[&](const auto& entry)
							{
								const auto& candidate = entry.second;

								return candidate.kind == KIND::LIGHT && candidate.assetId == row.assetId &&
									   candidate.lightBox.Anchor.strAnchorKind == "BOSS" && !candidate.failed &&
									   !candidate.waitingForAnchor && candidate.lightWeight > 0.f;
							});

					if (hasOwnLight)
					{
						continue;
					}

					const auto npc = follower.npc.lock();
					float4x4_t pivot;

					if (npc && npc->Get_Transform() &&
						Make_Pivot(row.lightBox, *npc->Get_Transform()->Get_WorldMatrixPtr(), npc->Get_Model(), pivot))
					{
						append(pivot, npc->Get_Transform()->Get_WorldMatrixPtr()->_42);
					}
				}
			}
		}
	};

	for (const auto& tail : m_ProductTails)
	{
		collect(tail.playback, false, tail.playback.bossEntityId);
	}

	for (const auto& [id, session] : m_BossSessions)
	{
		collect(session, false, id);
	}

	for (const auto& [id, session] : m_ChildBossSessions)
	{
		collect(session, false, id);
	}

	for (const auto& [id, session] : m_MarioEntrySessions)
	{
		collect(session, false, id);
	}

	if (m_bPreviewPlaying)
	{
		collect(m_PreviewSession, true);
	}

	for (const auto& member : m_BundlePreviewMembers)
	{
		collect(member.session, true);
	}

	for (const auto& [id, stage] : m_ExternalStageEnvironments)
	{
		collect(stage.session, stage.preview);
	}

	collect(m_FearSession, false);

	if (!m_LightProvider->lights.empty())
	{
		if (FAILED(CPresentation_Manager::Get().Add_FrameProvider(m_LightProvider)))
		{
			m_strStatus = "Light frame provider registration failed.";
		}
	}
}

// 이펙트 방출에 필요한 원본 앵커의 월드 기준 변환들을 조회한다.
bool CKoukuSaydonPresentationPlayer::Resolve_SourceAnchorWorlds(
	const EFFECT_DOCUMENT_DESC& document,
	const EFFECT_V2_TARGET_VIEW& view,
	const float4x4_t& root,
	unordered_map<string, float4x4_t>& anchors,
	string& error)
{
	const auto attachments = Source_Attachments(document);
	SOURCE_BONES bones;

	for (const auto& attachment : attachments)
	{
		if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW ||
			bones.contains(attachment.strRuntimeBoneName))
		{
			continue;
		}

		// 판단 1. view.pModel의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!view.pModel || !view.pModel->Has_Bone(attachment.strRuntimeBoneName.c_str()))
		{
			error = "Selected Kouku model has no source bone: " + attachment.strRuntimeBoneName;
			return false;
		}

		float4x4_t value;

		XMStoreFloat4x4(&value, view.pModel->Get_BoneMatrix(attachment.strRuntimeBoneName.c_str()));
		bones.emplace(attachment.strRuntimeBoneName, value);
	}

	return Build_SourceAnchorWorlds(attachments, view, root, bones, anchors, error);
}

// 호출 위치 · CEffectAuthoringSequencer::Resolve_KoukuSourceAnchors(EffectAuthoringSequencer.cpp)
// 재생 시각에 맞춘 원본 앵커 자세를 샘플링해 이펙트가 부착 위치를 추적하도록 한다.
bool CKoukuSaydonPresentationPlayer::Sample_SourceAnchorWorlds(
	const EFFECT_DOCUMENT_DESC& document,
	const EFFECT_V2_TARGET_VIEW& view,
	const float4x4_t& root,
	const float seconds,
	SOURCE_BONES& anchors,
	string& error,
	const EFFECT_SOURCE_MODEL_PREVIEW* sourceOverride)
{
	const auto* sourceModel =
		sourceOverride ? sourceOverride : (document.SourceModelPreview ? &*document.SourceModelPreview : nullptr);

	// 판단 1. sourceModel의 멤버 Animations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sourceModel)
	{
		return Resolve_SourceAnchorWorlds(document, view, root, anchors, error);
	}

	// 판단 2. seconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(seconds) || seconds < 0.f)
	{
		error = "Source model animation time must be finite and nonnegative.";
		return false;
	}

	const auto attachments = Source_Attachments(document);
	vector<string> names;

	// 판단 3. names에 넣을 값은 attachments의 각 항목에서 가져온다.
	for (const auto& attachment : attachments)
	{
		if (attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
			std::find(names.begin(), names.end(), attachment.strRuntimeBoneName) == names.end())
		{
			names.push_back(attachment.strRuntimeBoneName);
		}
	}

	vector<ANCHOR_ANIMATION> animations;

	for (const auto& source : sourceModel->Animations)
	{
		ANCHOR_ANIMATION animation;
		animation.strRuntimeClip = source.strRuntimeClip;
		animation.iStartOffsetMs = source.iStartOffsetMs;
		animation.iSourceStartMs = source.iSourceStartMs;
		animation.iPoseStartMs = source.iStartOffsetMs;
		animation.iPlayMs = source.iPlayMs;
		animation.fPlayRate = source.fPlayRate;
		animation.strEndPolicy = source.strEndPolicy;
		animations.push_back(std::move(animation));
	}

	SOURCE_BONES bones;

	return Sample_SourceBones(view.pModel, animations, {}, seconds * 1000.f, names, bones, error) &&
		   Build_SourceAnchorWorlds(attachments, view, root, bones, anchors, error);
}

CKoukuSaydonPresentationPlayer::WORLD_EMISSION_ANCHOR CKoukuSaydonPresentationPlayer::
	Make_WorldEmissionAnchor(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world,
		const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& occurrence)
{
	// 판단 1. 계산된 월드 변환을 독립 방출 이펙트가 소비할 앵커 입력으로 만든다.
	if (!pattern.BossMotion || occurrence.Placement || world.strAnchorKind != "BOSS_SPAWN")
	{
		return {};
	}

	KOUKU_SAYDON_COMPOSITION_PATTERN sampled;
	sampled.BossMotion = pattern.BossMotion;

	return [sampled = std::move(sampled), world, startMs = occurrence.iStartMs](const f32_t birthMs, float4x4_t& out)
	{
		array<double, 3u> position{};
		double yaw = 0.0;

		if (!Sample_KoukuSaydonBossMotion(sampled, double(startMs) + birthMs, position, yaw))
		{
			return false;
		}

		for (size_t axis = 0; axis < position.size(); ++axis)
		{
			position[axis] += world.PositionOffset[axis] - world.AnchorPosition[axis];
		}

		XMStoreFloat4x4(
			&out,
			XMMatrixRotationY(XMConvertToRadians(float(yaw))) *
				XMMatrixTranslation(float(position[0]), float(position[1]), float(position[2])));
		return true;
	};
}

bool CKoukuSaydonPresentationPlayer::Resolve_ProductWorldEmissionAnchor(
	const uint32_t sourceRevision,
	const string_view patternId,
	const string_view occurrenceId,
	WORLD_EMISSION_ANCHOR& out) const
{
	if (sourceRevision != m_iProductSourceRevision)
	{
		return false;
	}

	// 판단 1. 레이드가 자동으로 다음 패턴에 들어가면 이전 멤버가 목록에서 빠질 수 있다. 신뢰성
	// 채널로 도착하는 큐에는 원래 occurrence와 실행 revision이 남아 있다.
	if (!patternId.empty() && !m_Product.contains(string(patternId)))
	{
		return false;
	}

	// 멤버가 다음 패턴으로 넘어간 뒤에 도착한 생성 큐도 고유
	// occurrence ID로 찾는다. 실행 시작 때 고정한
	// 제품 정의를 조회해야 원래 이동 샘플러를 다시 얻을 수 있다.
	const WORLD_EMISSION_ANCHOR* resolved = nullptr;

	for (const auto& [id, owner] : m_Product)
	{
		if (const auto anchor = owner.worldEmissionAnchors.find(string(occurrenceId));
			anchor != owner.worldEmissionAnchors.end())
		{
			if (resolved)
			{
				return false;
			}

			resolved = &anchor->second;
		}
	}

	out = resolved ? *resolved : WORLD_EMISSION_ANCHOR{};

	return true;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Read_TargetedCombatVisuals
// 서버 원형 ID가 특정 대상을 추적하는 전투 오브젝트의 시각 표현에 해당하는지 확인한다.
bool CKoukuSaydonPresentationPlayer::Is_TargetedCombatObjectArchetype(const string_view archetypeId) noexcept
{
	return archetypeId == "combatobject.kouku.showtime.fixed" ||
		   archetypeId == "combatobject.kouku.showtime.tracking" || archetypeId == "combatobject.kouku.pursuit";
}

CKoukuSaydonPresentationPlayer::TARGETED_COMBAT_VISUALS CKoukuSaydonPresentationPlayer::
	Read_TargetedCombatVisuals(const DATA_JSON_VALUE& root)
{
	TARGETED_COMBAT_VISUALS staged;
	const auto* definitions = root.Find("targetedCombatVisuals");

	// 판단 1. definitions의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!definitions)
	{
		return staged;
	}

	// 판단 2. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!definitions->Is_Array() || definitions->Get_Array().size() > 8192u)
	{
		throw runtime_error("Targeted combat visuals require a bounded array.");
	}

	const auto stableId = [](const string& id)
	{
		return !id.empty() && id.size() <= 128u && id != "." && id != ".." &&
			   std::all_of(
				   id.begin(),
				   id.end(),
				   [](const unsigned char c)
				   {
					   return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
							  c == '-' || c == '_';
				   });
	};

	// 판단 3. definitions->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : definitions->Get_Array())
	{
		auto definition = std::make_shared<TARGETED_COMBAT_VISUAL>();
		const auto id = Text(row, "clientVisualId");
		definition->archetypeId = Text(row, "combatObjectArchetypeId");

		const auto& loop = Field(row, "loop");

		// 판단 3-1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
		if (!stableId(id) || !Is_TargetedCombatObjectArchetype(definition->archetypeId) || !loop.Is_Boolean())
		{
			throw runtime_error("Invalid targeted combat visual identity or loop.");
		}

		definition->loop = loop.Get_Boolean();

		if (definition->loop != (definition->archetypeId != "combatobject.kouku.showtime.fixed"))
		{
			throw runtime_error("Targeted visual loop must match its fixed/tracking archetype.");
		}

		if (definition->archetypeId == "combatobject.kouku.pursuit")
		{
			definition->contactVisualId = Text(row, "contactVisualId");
			definition->contactEffectAssetId = Text(row, "contactEffectAssetId");

			if (!stableId(definition->contactVisualId) ||
				!CEffectV2Document::Is_ValidEffectId(definition->contactEffectAssetId))
			{
				throw runtime_error("Pursuit visual requires its exact contact Effect identity.");
			}
		}

		auto& presentation = definition->presentation;
		presentation.pattern.strPatternId = id;
		presentation.durationMs = UInt(row, "durationMs", 1u, MAX_TIMELINE_MS);

		if (row.Find("selectedFlightMs"))
		{
			if (definition->loop)
			{
				throw runtime_error("Selected flight requires a finite captured target.");
			}

			definition->selectedFlightMs = UInt(row, "selectedFlightMs", 1u, presentation.durationMs - 1u);
			definition->selectedFlightArcHeightM = Number(row, "selectedFlightArcHeightM", 0.0, 1000.0);

			const auto offset = Vector(row, "selectedFlightSourceOffset", -1000.0, 1000.0);
			definition->selectedFlightSourceOffset = {float(offset[0]), float(offset[1]), float(offset[2])};
		}

		auto& sourceBossPresentation = definition->sourceBossPresentation;
		sourceBossPresentation.pattern.strPatternId = id;
		sourceBossPresentation.durationMs = presentation.durationMs;

		const auto& resources = Field(row, "resources");
		const auto& occurrences = Field(row, "occurrences");

		// 판단 3-2. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!resources.Is_Array() || resources.Get_Array().empty() || resources.Get_Array().size() > 1024u ||
			!occurrences.Is_Array() || occurrences.Get_Array().empty() || occurrences.Get_Array().size() > 1024u)
		{
			throw runtime_error("Targeted visual resources/occurrences require bounded nonempty arrays.");
		}

		map<string, KIND> kinds;

		// 판단 3-3. resources.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const auto& value : resources.Get_Array())
		{
			auto resource = Read_Resource(value);

			// 판단 3-3-1. kinds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
			if ((resource.eKind != KIND::EFFECT && !(resource.eKind == KIND::SOUND && !definition->loop)) ||
				!stableId(resource.strResourceId) || !kinds.emplace(resource.strResourceId, resource.eKind).second)
			{
				throw runtime_error("Targeted visual requires unique Effect resources or finite Sound cues.");
			}

			presentation.document.PresentationResources.push_back(std::move(resource));
		}

		sourceBossPresentation.document = presentation.document;
		set<string> ids;

		for (const auto& value : occurrences.Get_Array())
		{
			const auto resource = kinds.find(Text(value, "resourceId"));

			// 판단 3-4. kinds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 예외로 전달한다.
			if (resource == kinds.end())
			{
				throw runtime_error("Targeted occurrence has no resource.");
			}

			auto box = Read_Occurrence(value, presentation.durationMs, resource->second);
			const bool sourceBoss = box.Anchor.strAnchorKind == "BOSS" && box.Anchor.bFollowBoss && !definition->loop;
			const bool map = box.Anchor.strAnchorKind == "MAP" && !box.Anchor.bFollowBoss;

			// 판단 3-5. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
			if (!stableId(box.strOccurrenceId) || !ids.insert(box.strOccurrenceId).second ||
				(resource->second == KIND::SOUND && !map) || (!map && !sourceBoss) || !box.Anchor.strBone.empty() ||
				box.Anchor.strBoneTarget != "BODY" || !box.Anchor.strWorldId.empty() ||
				!box.Anchor.strWorldOccurrenceId.empty() || !box.Anchor.strLogicOccurrenceId.empty() ||
				!box.Anchor.strAnchorPresentationOccurrenceId.empty() || box.Anchor.iWorldEmissionIndex != 0u)
			{
				throw runtime_error("Targeted occurrence requires a relative MAP or following source BOSS placement.");
			}

			if (sourceBoss)
			{
				sourceBossPresentation.pattern.PresentationOccurrences.push_back(std::move(box));
				continue;
			}

			// 이 실행 사본에서는 기존 루트 추적 샘플러에 서버 CombatObject의
			// 위치만 전달한다. 보스 모델과 yaw는 사용하지
			// 않으며 게시된 MAP 오프셋과 고정 MAP 배치는 그대로 둔다.
			box.Anchor.strAnchorKind = "BOSS";
			box.Anchor.bFollowBoss = definition->loop || definition->selectedFlightMs != 0u;
			presentation.pattern.PresentationOccurrences.push_back(std::move(box));
		}

		if (std::none_of(
				presentation.pattern.PresentationOccurrences.begin(),
				presentation.pattern.PresentationOccurrences.end(),
				[&](const auto& box)
				{
					return kinds.at(box.strResourceId) == KIND::EFFECT;
				}))
		{
			throw runtime_error("Targeted visual requires at least one MAP Effect occurrence.");
		}

		if (!staged.emplace(id, std::move(definition)).second)
		{
			throw runtime_error("Duplicate targeted combat visual identity.");
		}
	}

	return staged;
}

bool CKoukuSaydonPresentationPlayer::Start_TargetedCombatVisual(
	const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawn, string& status)
{
	// 판단 1. spawn.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_TargetedCombatObjectArchetype(spawn.strCombatObjectArchetypeId) || !spawn.iCombatObjectId ||
		!spawn.iSourceNetEntityId || !spawn.PinnedDefinitionRevision.Is_Valid() || !std::isfinite(spawn.fPositionX) ||
		!std::isfinite(spawn.fPositionY) || !std::isfinite(spawn.fPositionZ) || !std::isfinite(spawn.fYawDegrees) ||
		!std::isfinite(spawn.fUniformScale) || spawn.fUniformScale < .01f || spawn.fUniformScale > 10.f)
	{
		status = "Targeted combat visual spawn identity or position is invalid.";
		return false;
	}

	float age = 0.f;

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(spawn.iServerTick, spawn.iSpawnTick, 30.f, age))
	{
		status = "Targeted combat visual spawn clock is invalid.";
		return false;
	}

	if (m_TargetedCombatSessions.contains(spawn.iCombatObjectId))
	{
		status = "Targeted combat visual already has a live owner.";
		return false;
	}

	auto definition = m_TargetedCombatVisuals.find(spawn.strClientVisualId);

	if (definition == m_TargetedCombatVisuals.end())
	{
		try
		{
			// 내용으로 식별하는 새 표현이 제품 실행 변경보다 먼저
			// 도착할 수 있다. 이때 레지스트리만 갱신해 이미 실행
			// 중인 세션의 고정 정의와 자식 재생 시계를 보존한다.
			auto staged = Read_TargetedCombatVisuals(Read_ProductPresentationRoot());

			m_TargetedCombatVisuals = std::move(staged);
		}
		catch (const exception& error)
		{
			status = error.what();
			return false;
		}

		definition = m_TargetedCombatVisuals.find(spawn.strClientVisualId);
	}

	// 판단 2. m_TargetedCombatVisuals의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (definition == m_TargetedCombatVisuals.end() ||
		definition->second->archetypeId != spawn.strCombatObjectArchetypeId)
	{
		status = "Targeted combat visual has no exact published ID/archetype join.";
		return false;
	}

	TARGETED_COMBAT_SESSION candidate;
	candidate.definition = definition->second;
	candidate.sourceId = spawn.iSourceNetEntityId;
	candidate.pinnedRevision = spawn.PinnedDefinitionRevision;
	candidate.spawnTick = spawn.iSpawnTick;
	candidate.serverTick = spawn.iServerTick;
	candidate.elapsedMs = double(age) * 1000.0;
	candidate.uniformScale = spawn.fUniformScale;
	candidate.playback.key =
		"targeted:" + std::to_string(spawn.iCombatObjectId) + ":" + std::to_string(spawn.iSpawnTick);
	candidate.sourceBossPlayback.key = candidate.playback.key + ":source-boss";
	XMStoreFloat4x4(
		&candidate.root,
		XMMatrixScaling(spawn.fUniformScale, spawn.fUniformScale, spawn.fUniformScale) *
			XMMatrixRotationY(
				spawn.strCombatObjectArchetypeId == "combatobject.kouku.pursuit" ? XMConvertToRadians(spawn.fYawDegrees)
																				 : 0.f) *
			XMMatrixTranslation(spawn.fPositionX, spawn.fPositionY, spawn.fPositionZ));

	const auto [entry, inserted] = m_TargetedCombatSessions.emplace(spawn.iCombatObjectId, std::move(candidate));

	if (!inserted)
	{
		status = "Targeted combat visual identity collided.";
		return false;
	}

	if (!Sample_TargetedCombatVisual(entry->second))
	{
		status = entry->second.failure;
		Stop_TargetedCombatVisual(spawn.iCombatObjectId);
		return false;
	}

	status = "Started targeted combat visual from the Server clock.";

	return true;
}

// 직접 호출 · CClientReplication::Update_CombatObjectPresentation(ClientReplication.cpp)
bool CKoukuSaydonPresentationPlayer::Update_TargetedCombatVisual(
	const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& snapshot, const uint32_t serverTick, string& status)
{
	const auto found = m_TargetedCombatSessions.find(snapshot.iCombatObjectId);

	// 판단 1. m_TargetedCombatSessions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_TargetedCombatSessions.end())
	{
		status = "Targeted combat visual has no live session.";
		return false;
	}

	auto& session = found->second;
	float age = 0.f;

	// 판단 2. snapshot.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (session.sourceId != snapshot.iSourceNetEntityId ||
		session.pinnedRevision != snapshot.PinnedDefinitionRevision || !std::isfinite(snapshot.fPositionX) ||
		!std::isfinite(snapshot.fPositionY) || !std::isfinite(snapshot.fPositionZ) ||
		!std::isfinite(snapshot.fYawDegrees) ||
		!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(serverTick, session.spawnTick, 30.f, age))
	{
		status = "Targeted combat visual snapshot identity, pose or clock changed.";
		return false;
	}

	if (!session.failure.empty())
	{
		status = session.failure;
		return false;
	}

	session.serverTick = serverTick;
	session.elapsedMs = (std::max)(session.elapsedMs, double(age) * 1000.0);

	if (session.definition->loop)
	{
		XMStoreFloat4x4(
			&session.root,
			XMMatrixScaling(session.uniformScale, session.uniformScale, session.uniformScale) *
				XMMatrixRotationY(
					session.definition->archetypeId == "combatobject.kouku.pursuit"
						? XMConvertToRadians(snapshot.fYawDegrees)
						: 0.f) *
				XMMatrixTranslation(snapshot.fPositionX, snapshot.fPositionY, snapshot.fPositionZ));
	}

	// MainApp이 해당 프레임의 서버 스냅샷을 모두 적용한 후 자식 그룹을
	// 한 번에 샘플한다. 클라이언트에서 추적 속도를 추정하지 않는다.
	return true;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_TargetedCombatVisual
// 비행 경과 시간과 총 시간을 기준으로 발사 지점에서 목표 피벗까지의 위치를 보간한다.
float4x4_t CKoukuSaydonPresentationPlayer::Sample_SelectedFlightPivot(
	const float3_t& source,
	const float4x4_t& target,
	const double ageMs,
	const uint32_t flightMs,
	const double arcHeightM)
{
	const double t = flightMs ? (std::clamp)(ageMs / flightMs, 0.0, 1.0) : 1.0;
	auto pivot = target;
	pivot._41 = float(source.x + (target._41 - source.x) * t);
	pivot._42 = float(source.y + (target._42 - source.y) * t + 4.0 * arcHeightM * t * (1.0 - t));
	pivot._43 = float(source.z + (target._43 - source.z) * t);

	return pivot;
}

bool CKoukuSaydonPresentationPlayer::Sample_TargetedCombatVisual(
	TARGETED_COMBAT_SESSION& session, const KOUKU_BOSS_PRESENTATION_VIEW* sourceBoss)
{
	if (session.finished)
	{
		return true;
	}

	if (!session.failure.empty())
	{
		return false;
	}

	const auto& presentation = session.definition->presentation;

	if (!session.definition->loop && session.elapsedMs >= presentation.durationMs)
	{
		Stop_Session(session.playback);
		Stop_Session(session.sourceBossPlayback);
		session.finished = true;
		return true;
	}

	const auto cycle =
		session.definition->loop ? static_cast<uint64_t>(session.elapsedMs / presentation.durationMs) : 0u;

	if (cycle != session.cycle)
	{
		Stop_Session(session.playback);
		Stop_Session(session.sourceBossPlayback);
		session.cycle = cycle;
	}

	const float clock = static_cast<float>(
		session.definition->loop ? std::fmod(session.elapsedMs, double(presentation.durationMs)) : session.elapsedMs);

	if (session.definition->loop && !session.playback.rootHistory)
	{
		// 늦게 입장한 클라이언트에는 과거 궤적이 없다.
		// 입장 전 생성된 입자는 처음 수신한 서버 자세에
		// 붙이고 이후에 관찰한 움직임부터 기록한다.
		session.playback.rootHistory = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
		string historyStatus;

		if (!session.playback.rootHistory->Record(0.f, session.root, false, historyStatus))
		{
			session.failure = std::move(historyStatus);
			return false;
		}

		session.playback.rootRecordedSeconds = 0.f;
		session.playback.rootRecordedPivot = session.root;
	}

	float4x4_t presentationRoot = session.root;

	if (session.definition->selectedFlightMs)
	{
		if (!session.flightSourceCaptured)
		{
			// 판단 1. 착지점은 서버가 고정한다. 원본 배우의 복제 자세는
			// 투사체가 날아가기 시작하는 위치에만 사용한다.
			if (!sourceBoss || sourceBoss->Snapshot.iNetEntityId != session.sourceId)
			{
				return true;
			}

			const auto& boss = sourceBoss->Snapshot;
			const float radians = XMConvertToRadians(boss.fYawDegrees);
			const auto& offset = session.definition->selectedFlightSourceOffset;
			session.flightSource = {
				boss.fPositionX + std::cos(radians) * offset.x + std::sin(radians) * offset.z,
				boss.fPositionY + offset.y,
				boss.fPositionZ - std::sin(radians) * offset.x + std::cos(radians) * offset.z};
			session.flightSourceCaptured = true;
		}

		const auto source = session.flightSource;
		const auto target = session.root;
		const auto flightMs = session.definition->selectedFlightMs;
		const auto arc = session.definition->selectedFlightArcHeightM;
		session.playback.exactRootOverride =
			[source, target, flightMs, arc](float seconds, float4x4_t& out, string& error)
		{
			out = Sample_SelectedFlightPivot(source, target, seconds * 1000.0, flightMs, arc);
			error.clear();
			return true;
		};
		presentationRoot = Sample_SelectedFlightPivot(source, target, clock, flightMs, arc);
	}

	Sample(session.playback, presentation.document, presentation.pattern, clock, false, presentationRoot, nullptr);

	const auto& sourcePresentation = session.definition->sourceBossPresentation;
	bool sampledSourceBoss = false;

	if (!sourcePresentation.pattern.PresentationOccurrences.empty() && sourceBoss &&
		sourceBoss->Snapshot.iNetEntityId == session.sourceId)
	{
		// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto npc = sourceBoss->pNpc.lock(); npc && npc->Get_Transform())
		{
			const auto& pivot = *npc->Get_Transform()->Get_WorldMatrixPtr();

			if (!session.sourceBossPlayback.rootHistory)
			{
				// 배우 표현보다 생성 사건이 먼저 올 수 있다. 이때
				// 먼저 태어난 입자는 처음 관찰한 배우 자세에 붙인다.
				session.sourceBossPlayback.rootHistory = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
				string historyStatus;

				if (!session.sourceBossPlayback.rootHistory->Record(0.f, pivot, false, historyStatus))
				{
					session.failure = std::move(historyStatus);
					Stop_Session(session.playback);
					Stop_Session(session.sourceBossPlayback);
					return false;
				}

				session.sourceBossPlayback.rootRecordedSeconds = 0.f;
				session.sourceBossPlayback.rootRecordedPivot = pivot;
			}

			// 두 배치는 같은 서버 생성 시각으로 진행한다. 발사구는 원본
			// 배우를 따라가고 바닥에 놓는 자식만 무작위 루트를 쓴다.
			Sample(
				session.sourceBossPlayback,
				sourcePresentation.document,
				sourcePresentation.pattern,
				clock,
				false,
				pivot,
				npc->Get_Model());
			sampledSourceBoss = true;
		}
	}

	if (!sampledSourceBoss && (session.sourceBossPlayback.rootHistory || !session.sourceBossPlayback.rows.empty()))
	{
		Stop_Session(session.sourceBossPlayback);
	}

	for (const auto* playback : {&session.playback, &session.sourceBossPlayback})
	{
		for (const auto& [id, row] : playback->rows)
		{
			if (row.failed)
			{
				session.failure = "Targeted combat visual " + id + ": " +
								  (row.failureStatus.empty() ? m_strStatus : row.failureStatus);
				break;
			}
		}
	}

	if (session.failure.empty())
	{
		return true;
	}

	Stop_Session(session.playback);
	Stop_Session(session.sourceBossPlayback);

	return false;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Update
// 대상 추적형 전투 오브젝트의 현재 위치·수명에 맞춰 연결된 연출을 갱신한다.
void CKoukuSaydonPresentationPlayer::Update_TargetedCombatVisuals(
	const float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses)
{
	// 판단 1. 완료되거나 실패한 대상 연출의 시계는 더 진행하지 않는다. 살아 있는 세션만 프레임의 초를 ms로 환산해
	// 실제 발생을 샘플한다.
	for (auto& [id, session] : m_TargetedCombatSessions)
	{
		(void)id;

		if (!session.finished && session.failure.empty())
		{
			session.elapsedMs += double(dt) * 1000.0;
		}

		const auto source = std::find_if(
			bosses.begin(),
			bosses.end(),
			[&](const auto& boss)
			{
				return boss.Snapshot.iNetEntityId == session.sourceId;
			});

		if (!Sample_TargetedCombatVisual(session, source == bosses.end() ? nullptr : &*source))
		{
			m_strStatus = session.failure;
		}
	}
}

bool CKoukuSaydonPresentationPlayer::Play_TargetedCombatContact(
	const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event, string& status)
{
	const auto found = m_TargetedCombatSessions.find(event.iCombatObjectId);

	// 판단 1. m_TargetedCombatSessions의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (found == m_TargetedCombatSessions.end() || !event.iEventSequence || !event.iServerTick)
	{
		status = "Pursuit contact has no admitted visual occurrence.";
		return false;
	}

	auto& session = found->second;

	// 판단 2. event.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (session.definition->archetypeId != "combatobject.kouku.pursuit" ||
		event.strCombatObjectArchetypeId != session.definition->archetypeId ||
		event.iSourceNetEntityId != session.sourceId || event.PinnedDefinitionRevision != session.pinnedRevision ||
		event.eKind != LostArk::Shared::COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE || event.iRepeatIndex != 0u ||
		event.strHitId != session.definition->contactVisualId || !std::isfinite(event.fPositionX) ||
		!std::isfinite(event.fPositionY) || !std::isfinite(event.fPositionZ) || !std::isfinite(event.fYawDegrees))
	{
		status = "Pursuit contact does not match its pinned visual and Server pose.";
		return false;
	}

	if (session.contactReceived)
	{
		return true;
	}

	if (m_ContactCombatEffects.size() >= LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT)
	{
		status = "Pending contact Effect capacity reached.";
		return false;
	}

	CONTACT_COMBAT_EFFECT pending;
	pending.event = event;
	pending.definition = session.definition;
	m_ContactCombatEffects.emplace(event.iEventSequence, std::move(pending));
	session.contactReceived = true;

	// 같은 패킷 묶음에서 뒤이어 소멸 통지가 올 수 있다. 공용 준비
	// 큐를 기다리는 동안 접촉 연출은 자신의 고정 정의와 자세를 보관한다.
	return true;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Update
// 접촉 상태나 접촉 이벤트에 해당하는 전투 이펙트를 현재 프레임에 반영한다.
void CKoukuSaydonPresentationPlayer::Update_ContactCombatEffects(const float dt)
{
	// 판단 1. m_ContactCombatEffects에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_ContactCombatEffects.begin(); it != m_ContactCombatEffects.end();)
	{
		auto& contact = it->second;
		const vector<string> targets{contact.definition->contactEffectAssetId};

		if (!contact.queued)
		{
			vector<string> admitted;

			if (!CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, m_strStatus))
			{
				it = m_ContactCombatEffects.erase(it);
				continue;
			}

			contact.queued = true;
		}

		const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(targets);

		if (probe.iFailedCount || probe.iUnavailableCount)
		{
			m_strStatus = "Contact Effect preparation failed: " + targets.front() + "; " +
						  CEffectPresentationService::Get_ProductCuePreparationFailure(targets.front());
			it = m_ContactCombatEffects.erase(it);
			continue;
		}

		if (!probe.bCatalogRevisionCurrent || !probe.bSettled)
		{
			contact.ageSeconds += (std::max)(dt, 0.f);
			++it;
			continue;
		}

		const auto& event = contact.event;
		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC spawn;
		spawn.iLevelIndex = CGameInstance::Get().Get_CurrentLevelID();
		spawn.strPlacementId = "kouku.contact:" + std::to_string(event.iEventSequence);
		spawn.strEffectAssetId = targets.front();
		spawn.iSpawnTick = event.iServerTick;
		spawn.fInitialSampleTimeSeconds = contact.ageSeconds;
		XMStoreFloat4x4(
			&spawn.RootWorld,
			XMMatrixRotationY(XMConvertToRadians(event.fYawDegrees)) *
				XMMatrixTranslation(event.fPositionX, event.fPositionY, event.fPositionZ));
		EFFECT_WORLD_ROOT_HANDLE handle;

		if (!CEffectPresentationService::Spawn_LevelPlacement(spawn, handle, m_strStatus))
		{
			m_strStatus = "Contact Effect spawn failed: " + targets.front() + "; " + m_strStatus;
		}

		it = m_ContactCombatEffects.erase(it);
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Start_TargetedCombatVisual
// 추적을 종료한 전투 오브젝트에 연결된 연출 실행을 중지한다.
void CKoukuSaydonPresentationPlayer::Stop_TargetedCombatVisual(const LostArk::Shared::COMBAT_OBJECT_ID objectId)
{
	const auto found = m_TargetedCombatSessions.find(objectId);

	if (found == m_TargetedCombatSessions.end())
	{
		return;
	}

	Stop_Session(found->second.playback);
	Stop_Session(found->second.sourceBossPlayback);
	m_TargetedCombatSessions.erase(found);
}

CKoukuSaydonPresentationPlayer::PRODUCT_REPLACEMENT CKoukuSaydonPresentationPlayer::Parse_ProductRoot(
	const DATA_JSON_VALUE& root)
{
	string parseStatus;
	const auto& patterns = Field(root, "patterns");

	// 판단 1. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!patterns.Is_Array() || patterns.Get_Array().size() > 4096u)
	{
		throw runtime_error("Product patterns must be a bounded array.");
	}

	map<string, PRODUCT_PATTERN> staged;
	size_t isolatedLights = 0u;
	size_t isolatedSceneProfiles = 0u;
	string isolatedSceneStatus;

	// 판단 2. patterns.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& value : patterns.Get_Array())
	{
		PRODUCT_PATTERN item;
		item.pattern.strPatternId = Text(value, "patternId");

		if (value.Find("gateId"))
		{
			item.pattern.strGateId = Text(value, "gateId");
		}

		if (value.Find("targetBossPlacementId"))
		{
			item.pattern.strTargetBossPlacementId = Text(value, "targetBossPlacementId");
		}

		if (value.Find("actorProfileId"))
		{
			item.pattern.strActorProfileId = Text(value, "actorProfileId");
		}

		if (const auto* diceBind = value.Find("diceBindVisual"))
		{
			if (!diceBind->Is_Boolean())
			{
				throw runtime_error("Product diceBindVisual must be Boolean.");
			}

			item.diceBindVisual = diceBind->Get_Boolean();
		}

		item.durationMs = UInt(value, "durationMs", 1u, MAX_TIMELINE_MS);
		item.stageDurationMs =
			value.Find("stageDurationMs") ? UInt(value, "stageDurationMs", 1u, item.durationMs) : item.durationMs;

		if (const auto* windows = value.Find("animationBlendWindows"))
		{
			if (!CKoukuSaydonAnimationBlend::Read_ProductWindows(
					*windows,
					item.pattern.AnimationBlendWindows,
					parseStatus))
			{
				throw runtime_error(parseStatus);
			}
		}

		if (const auto* animations = value.Find("sourceAnchorAnimations"))
		{
			// 판단 2-1. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!animations->Is_Array() || animations->Get_Array().empty() || animations->Get_Array().size() > 4096u)
			{
				throw runtime_error("Product source anchor animations require a bounded nonempty array.");
			}

			KOUKU_SAYDON_COMPOSITION_STAGE stage;
			stage.iDurationMs = item.durationMs;

			// 판단 2-2. stage.AnimationOccurrences에 넣을 값은 animations->Get_Array()의 각 항목에서 가져온다.
			for (const auto& source : animations->Get_Array())
			{
				ANCHOR_ANIMATION animation;
				animation.strRuntimeClip = Text(source, "runtimeClip");
				animation.iStartOffsetMs = UInt(source, "startOffsetMs", 0u, item.durationMs - 1u);
				animation.iPoseStartMs = source.Find("stageStartMs")
											 ? UInt(source, "stageStartMs", 0u, animation.iStartOffsetMs)
											 : animation.iStartOffsetMs;
				animation.iSourceStartMs = UInt(source, "sourceStartMs", 0u, MAX_TIMELINE_MS);

				if (source.Find("sourceEndMs"))
				{
					animation.iSourceEndMs = UInt(source, "sourceEndMs", 0u, MAX_TIMELINE_MS);
				}

				animation.iPlayMs = UInt(source, "playMs", 1u, MAX_TIMELINE_MS);
				animation.iBlendInMs = UInt(source, "blendInMs", 0u, 1000u);
				animation.fPlayRate = float(Number(source, "playRate", 0.01, 100.0));
				animation.strEndPolicy = Text(source, "endPolicy");

				if (animation.strEndPolicy != "EXACT" && animation.strEndPolicy != "HOLD_LAST_POSE" &&
					animation.strEndPolicy != "LOOP_TO_WINDOW")
				{
					throw runtime_error("Unsupported source anchor animation end policy.");
				}

				if (!stage.AnimationOccurrences.empty() &&
					animation.iStartOffsetMs <= stage.AnimationOccurrences.back().iStartOffsetMs)
				{
					throw runtime_error("Source anchor animations must have distinct increasing pattern times.");
				}

				stage.AnimationOccurrences.push_back(std::move(animation));
			}

			item.pattern.Stages.push_back(std::move(stage));
		}

		if (value.Find("animationRootVerticalScale"))
		{
			item.pattern.fAnimationRootVerticalScale = Number(value, "animationRootVerticalScale", 0.0, 1.0);
		}

		if (value.Find("animationRootHorizontalScale"))
		{
			item.pattern.fAnimationRootHorizontalScale = Number(value, "animationRootHorizontalScale", 0.0, 1.0);
		}

		if (const auto* source = value.Find("bossMotion"))
		{
			KOUKU_SAYDON_BOSS_MOTION motion;
			motion.iStartMs = UInt(*source, "startMs", 0u, item.durationMs - 1u);
			motion.iEndMs = UInt(*source, "endMs", motion.iStartMs + 1u, item.durationMs);
			motion.StartPosition = Vector(*source, "startPosition", -100000.0, 100000.0);
			motion.EndPosition = Vector(*source, "endPosition", -100000.0, 100000.0);
			motion.fYawDegrees = Number(*source, "yawDegrees", -360.0, 360.0);

			if (const auto* keys = source->Find("keys"))
			{
				if (!keys->Is_Array() || keys->Get_Array().size() < 2u || keys->Get_Array().size() > 512u)
				{
					throw runtime_error("Product bossMotion keys require 2..512 samples.");
				}

				for (const auto& row : keys->Get_Array())
				{
					KOUKU_SAYDON_BOSS_MOTION_KEY key;

					if (!row.Is_Object() || row.Get_Object().size() != 2u)
					{
						throw runtime_error("Product bossMotion key requires timeMs and position.");
					}

					key.iTimeMs = UInt(row, "timeMs", motion.iStartMs, motion.iEndMs);
					key.Position = Vector(row, "position", -100000.0, 100000.0);

					// 판단 2-3. motion.Keys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
					if (!motion.Keys.empty() && key.iTimeMs <= motion.Keys.back().iTimeMs)
					{
						throw runtime_error("Product bossMotion key times must increase strictly.");
					}

					motion.Keys.push_back(key);
				}

				if (motion.Keys.front().iTimeMs != motion.iStartMs || motion.Keys.back().iTimeMs != motion.iEndMs ||
					motion.Keys.front().Position != motion.StartPosition ||
					motion.Keys.back().Position != motion.EndPosition)
				{
					throw runtime_error("Product bossMotion keys must match its interval and endpoints.");
				}
			}

			if (motion.Keys.empty() && std::abs(motion.StartPosition[1] - motion.EndPosition[1]) > 0.0001)
			{
				throw runtime_error("Product bossMotion must keep its ground height.");
			}

			item.pattern.BossMotion = motion;
		}

		if (const auto* anchors = value.Find("worldEmissionAnchors"))
		{
			if (!item.pattern.BossMotion || !anchors->Is_Array() || anchors->Get_Array().size() > 4096u)
			{
				throw runtime_error("Product WORLD emission anchors require a bounded bossMotion owner.");
			}

			// 판단 2-4. anchors->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const auto& anchor : anchors->Get_Array())
			{
				KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION world;
				world.strAnchorKind = "BOSS_SPAWN";
				world.PositionOffset = Vector(anchor, "positionOffset", -100000.0, 100000.0);
				world.AnchorPosition = Vector(anchor, "anchorPosition", -100000.0, 100000.0);
				KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE occurrence;
				occurrence.strOccurrenceId = Text(anchor, "occurrenceId");
				occurrence.iStartMs = UInt(anchor, "startMs", 0u, item.durationMs - 1u);

				if (!item.worldEmissionAnchors
						 .emplace(occurrence.strOccurrenceId, Make_WorldEmissionAnchor(item.pattern, world, occurrence))
						 .second)
				{
					throw runtime_error("Duplicate Product WORLD emission anchor.");
				}
			}
		}

		const auto& boxes = Field(value, "presentationOccurrences");

		if (!boxes.Is_Array() || boxes.Get_Array().size() > 4096u)
		{
			throw runtime_error("Product presentationOccurrences must be a bounded array.");
		}

		set<string> ids;

		for (const auto& box : boxes.Get_Array())
		{
			try
			{
				RESOURCE resource = Read_Resource(box);
				OCCURRENCE occurrence = Read_Occurrence(box, item.durationMs, resource.eKind);

				if (resource.Collider.fInnerRadiusM > 0.0 &&
					std::abs(occurrence.Transform.Scale[0] - occurrence.Transform.Scale[2]) > .0001)
				{
					throw runtime_error("Hollow Collider requires equal X/Z scale.");
				}

				// CAMERA와 SOUND는 월드 오브젝트 없이 고정 WORLD 좌표를
				// 쓸 수 있다. 이름 있는 월드 앵커는 게시된 시퀀스 ID를 확인한다.
				if (occurrence.Anchor.strAnchorKind == "WORLD" && !occurrence.Anchor.strWorldId.empty())
				{
					// 게임 재생은 제품에 고정된 시퀀스 ID를 조회한다.
					// 편집 중인 원본 문서를 다시 열지 않는다.
					const string sequenceId = Text(box, "worldSequenceInstanceId");
					const auto world = std::find_if(
						item.document.Worlds.begin(),
						item.document.Worlds.end(),
						[&occurrence](const auto& value)
						{
							return value.strWorldId == occurrence.Anchor.strWorldId;
						});

					// 판단 2-5. item.document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 definition.strWorldId에
					// occurrence.Anchor.strWorldId 값을 저장한다.
					if (world == item.document.Worlds.end())
					{
						KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION definition;
						definition.strWorldId = occurrence.Anchor.strWorldId;
						definition.strSequenceInstanceId = sequenceId;
						item.document.Worlds.push_back(std::move(definition));
					}
					else if (world->strSequenceInstanceId != sequenceId)
					{
						throw runtime_error("Conflicting WORLD presentation anchor identity.");
					}
				}

				// 판단 2-6. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
				if (!ids.insert(occurrence.strOccurrenceId).second)
				{
					throw runtime_error("Duplicate Product presentation occurrence.");
				}

				auto old = std::find_if(
					item.document.PresentationResources.begin(),
					item.document.PresentationResources.end(),
					[&resource](const auto& row)
					{
						return row.strResourceId == resource.strResourceId;
					});

				if (old == item.document.PresentationResources.end())
				{
					item.document.PresentationResources.push_back(std::move(resource));
				}
				else
				{
					// 장면의 resourceDurationMs는 개별 박스에 투영한 길이다. 같은 리소스의 다른 정의를 비교할 때는 이 길이를 맞춘다.
					resource.iDurationMs = old->iDurationMs;

					if (resource != *old)
					{
						throw runtime_error("Conflicting Product resource identity.");
					}
				}

				item.pattern.PresentationOccurrences.push_back(std::move(occurrence));
			}
			catch (const exception& error)
			{
				const auto* kind = box.Find("kind");

				// 판단 2-7. kind의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!kind || !kind->Is_String())
				{
					throw;
				}

				if (kind->Get_String() == "LIGHT")
				{
					++isolatedLights;
					OutputDebugStringA(
						(string("[KoukuSaydonPresentationPlayer] Isolated LIGHT row: ") + error.what() + "\n").c_str());
				}
				else if (kind->Get_String() == "SCENE_PROFILE")
				{
					++isolatedSceneProfiles;

					const auto* id = box.Find("occurrenceId");
					isolatedSceneStatus = item.pattern.strPatternId + "/" +
										  (id && id->Is_String() ? id->Get_String() : "<missing occurrenceId>") + ": " +
										  error.what();
					OutputDebugStringA((string("[KoukuSaydonPresentationPlayer] Isolated SCENE_PROFILE row: ") +
										isolatedSceneStatus + "\n")
										   .c_str());
				}
				else
				{
					throw;
				}
			}
		}

		for (const auto& occurrence : item.pattern.PresentationOccurrences)
		{
			if (occurrence.Anchor.strAnchorPresentationOccurrenceId.empty())
			{
				continue;
			}

			const auto source = std::find_if(
				item.pattern.PresentationOccurrences.begin(),
				item.pattern.PresentationOccurrences.end(),
				[&](const auto& other)
				{
					return other.strOccurrenceId == occurrence.Anchor.strAnchorPresentationOccurrenceId;
				});
			const auto resource = source == item.pattern.PresentationOccurrences.end()
									  ? item.document.PresentationResources.end()
									  : std::find_if(
											item.document.PresentationResources.begin(),
											item.document.PresentationResources.end(),
											[&](const auto& value)
											{
												return value.strResourceId == source->strResourceId;
											});

			// 판단 2-8. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
			if (source == item.pattern.PresentationOccurrences.end() ||
				resource == item.document.PresentationResources.end() || resource->eKind != KIND::EFFECT ||
				source->Anchor.strAnchorKind != "BOSS" || source->Anchor.bFollowBoss ||
				!source->Anchor.strBone.empty() || source->Anchor.strBoneTarget != "BODY" ||
				source->iStartMs > occurrence.iStartMs || source->strOccurrenceId == occurrence.strOccurrenceId ||
				!source->Anchor.strAnchorPresentationOccurrenceId.empty() ||
				occurrence.Anchor.strAnchorKind != "BOSS" || occurrence.Anchor.bFollowBoss ||
				!occurrence.Anchor.strBone.empty() || occurrence.Anchor.strBoneTarget != "BODY")
			{
				throw runtime_error("Product occurrence has an invalid fixed Effect birth anchor.");
			}
		}

		if (const auto* windows = value.Find("randomTargetWindows"))
		{
			if (!windows->Is_Array() || windows->Get_Array().size() > 64u)
			{
				throw runtime_error("Random target windows require a bounded array.");
			}

			set<string> windowIds;
			uint64_t previousEnd = 0u;

			for (const auto& row : windows->Get_Array())
			{
				KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE window;
				window.strOccurrenceId = window.strLogicId = Text(row, "occurrenceId");
				window.iStartMs = UInt(row, "startMs", 0u, item.durationMs - 1u);
				window.iDurationMs = UInt(row, "durationMs", 1u, item.durationMs - window.iStartMs);
				KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION logic;
				logic.strLogicId = window.strLogicId;
				logic.strLogicType = "DURATION";
				logic.strJudgementKind = "BOSS_RANDOM_TARGET";
				logic.Tracking.strTrackingPresentationOccurrenceId = Text(row, "trackingPresentationOccurrenceId");

				const auto effect = std::find_if(
					item.pattern.PresentationOccurrences.begin(),
					item.pattern.PresentationOccurrences.end(),
					[&](const auto& box)
					{
						return box.strOccurrenceId == logic.Tracking.strTrackingPresentationOccurrenceId;
					});
				const auto resource = effect == item.pattern.PresentationOccurrences.end()
										  ? item.document.PresentationResources.end()
										  : std::find_if(
												item.document.PresentationResources.begin(),
												item.document.PresentationResources.end(),
												[&](const auto& definition)
												{
													return definition.strResourceId == effect->strResourceId;
												});

				if (!windowIds.insert(window.strOccurrenceId).second || window.iStartMs < previousEnd ||
					resource == item.document.PresentationResources.end() || resource->eKind != KIND::EFFECT ||
					effect->Anchor.strAnchorKind != "BOSS" || !effect->Anchor.bFollowBoss ||
					!effect->Anchor.strBone.empty() || !effect->Anchor.strAnchorPresentationOccurrenceId.empty() ||
					effect->iStartMs > window.iStartMs ||
					uint64_t(effect->iStartMs) + effect->iDurationMs < uint64_t(window.iStartMs) + window.iDurationMs)
				{
					throw runtime_error("Random target windows overlap or reference an invalid Boss Effect.");
				}

				previousEnd = uint64_t(window.iStartMs) + window.iDurationMs;
				item.pattern.LogicOccurrences.push_back(std::move(window));
				item.document.Logics.push_back(std::move(logic));
			}
		}

		const string key = item.pattern.strPatternId;

		if (!staged.emplace(key, std::move(item)).second)
		{
			throw runtime_error("Duplicate Product pattern identity.");
		}
	}

	map<string, PRODUCT_BUNDLE> stagedBundles;

	if (const auto* bundles = root.Find("bundles"))
	{
		if (!bundles->Is_Array() || bundles->Get_Array().size() > 4096u)
		{
			throw runtime_error("Product bundles must be a bounded array.");
		}

		for (const auto& value : bundles->Get_Array())
		{
			PRODUCT_BUNDLE item;
			auto& common = item.common;
			common.pattern.strPatternId = Text(value, "bundleId");
			common.pattern.strGateId = Text(value, "gateId");
			common.durationMs = UInt(value, "durationMs", 1u, MAX_TIMELINE_MS);

			const auto& members = Field(value, "members");
			const auto& boxes = Field(value, "presentationOccurrences");

			if (!members.Is_Array() || members.Get_Array().empty() ||
				members.Get_Array().size() > LostArk::Shared::MAX_KOUKUSAYDON_BUNDLE_MEMBERS || !boxes.Is_Array() ||
				boxes.Get_Array().size() > 4096u)
			{
				throw runtime_error("Product bundle members/common rows are invalid.");
			}

			set<string> memberIds, targets, boxIds;
			vector<PRESENTATION_WINDOW> globalWindows;

			// 판단 3. common.document.PresentationResources에 넣을 값은 boxes.Get_Array()의 각 항목에서 가져온다.
			for (const auto& box : boxes.Get_Array())
			{
				auto resource = Read_Resource(box);

				if (resource.eKind != KIND::CAMERA && resource.eKind != KIND::SCENE_PROFILE)
				{
					throw runtime_error("Product bundle common lane has a non-global resource.");
				}

				auto occurrence = Read_Occurrence(box, common.durationMs, resource.eKind);

				// 판단 3-1. boxIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
				if (!boxIds.insert(occurrence.strOccurrenceId).second)
				{
					throw runtime_error("Product bundle has duplicate common occurrences.");
				}

				(void)Admit_PresentationWindow(
					globalWindows,
					resource.eKind,
					occurrence.iStartMs,
					double(occurrence.iStartMs) + occurrence.iDurationMs + Camera_ReturnMs(resource, false),
					"common");

				const auto previous = std::find_if(
					common.document.PresentationResources.begin(),
					common.document.PresentationResources.end(),
					[&](const auto& row)
					{
						return row.strResourceId == resource.strResourceId;
					});

				// 판단 3-2. common.document.PresentationResources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는
				// common.document.PresentationResources에 결과를 추가한다.
				if (previous == common.document.PresentationResources.end())
				{
					common.document.PresentationResources.push_back(std::move(resource));
				}
				else
				{
					resource.iDurationMs = previous->iDurationMs;

					if (resource != *previous)
					{
						throw runtime_error("Conflicting bundle resource identity.");
					}
				}

				common.pattern.PresentationOccurrences.push_back(std::move(occurrence));
			}

			for (const auto& member : members.Get_Array())
			{
				const auto memberId = Text(member, "memberId");
				const auto patternId = Text(member, "patternId");
				const auto targetId = Text(member, "targetBossPlacementId");
				const auto actorId = Text(member, "actorProfileId");
				const auto offsetMs = UInt(member, "startOffsetMs", 0u, MAX_TIMELINE_MS);
				const double offset = std::ceil(double(offsetMs) * 30.0 / 1000.0) * 1000.0 / 30.0;
				const auto child = staged.find(patternId);

				// 판단 4. memberIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
				if (!memberIds.insert(memberId).second || !targets.insert(targetId).second || child == staged.end() ||
					child->second.pattern.strGateId != common.pattern.strGateId ||
					child->second.pattern.strTargetBossPlacementId != targetId ||
					child->second.pattern.strActorProfileId != actorId)
				{
					throw runtime_error("Product bundle has duplicate or inconsistent child targets.");
				}

				for (const auto& row : child->second.pattern.PresentationOccurrences)
				{
					for (const auto& resource : child->second.document.PresentationResources)
					{
						if (resource.strResourceId == row.strResourceId &&
							(resource.eKind == KIND::CAMERA || resource.eKind == KIND::SCENE_PROFILE) &&
							!Admit_PresentationWindow(
								globalWindows,
								resource.eKind,
								offset + row.iStartMs,
								offset + row.iStartMs + row.iDurationMs + Camera_ReturnMs(resource, false),
								memberId))
						{
							throw runtime_error("Product bundle global presentation windows overlap.");
						}
					}
				}

				item.patternIds.push_back(patternId);
			}

			const auto key = common.pattern.strPatternId;

			if (!stagedBundles.emplace(key, std::move(item)).second)
			{
				throw runtime_error("Duplicate Product bundle identity.");
			}
		}
	}

	map<string, PRODUCT_PATTERN> stagedFear;

	if (const auto* presentations = root.Find("fearPresentations"))
	{
		if (!presentations->Is_Array() || presentations->Get_Array().size() > 4096u)
		{
			throw runtime_error("Fear presentations must be a bounded array.");
		}

		for (const auto& value : presentations->Get_Array())
		{
			PRODUCT_PATTERN item;
			item.pattern.strPatternId = Text(value, "presentationId");
			item.durationMs = UInt(value, "durationMs", 1u, MAX_TIMELINE_MS);

			const auto append = [&](RESOURCE resource, uint32_t startMs, const string& anchor)
			{
				OCCURRENCE box;
				box.strOccurrenceId = item.pattern.strPatternId + ":" + resource.strResourceId;
				box.strResourceId = resource.strResourceId;
				box.iStartMs = startMs;
				box.iDurationMs = item.durationMs - startMs;
				box.Anchor.strAnchorKind = anchor;
				box.bDebugRender = false;
				// 원본 ScreenPP는 한 번 재생되는 펄스다. 반복은 이번 FEAR
				// occurrence에만 적용하고 서버의 공포 상태가 끝날 때 멈춘다.
				box.Effect.bLoopEffectToDuration = resource.eKind == KIND::EFFECT &&
												   resource.strResourceKind == "V1_EFFECT" &&
												   resource.strAssetId == "effect.kouku.fear.screen.full.restore";
				item.document.PresentationResources.push_back(std::move(resource));
				item.pattern.PresentationOccurrences.push_back(std::move(box));
			};
			const auto sceneId = Text(value, "sceneProfileId", true);

			if (!sceneId.empty())
			{
				RESOURCE scene;
				scene.strResourceId = "fear.scene";
				scene.eKind = KIND::SCENE_PROFILE;
				scene.strResourceKind.clear();
				scene.strAssetId = sceneId;
				scene.iDurationMs = item.durationMs;
				append(std::move(scene), 0u, "BOSS");
			}

			const auto delayMs = UInt(value, "effectDelayMs", 0u, item.durationMs - 1u);

			if (const auto* effect = value.Find("effectResource"); effect && !effect->Is_Null())
			{
				auto resource = Read_Resource(*effect);

				if (resource.eKind != KIND::EFFECT)
				{
					throw runtime_error("Fear effectResource must be EFFECT.");
				}

				append(std::move(resource), delayMs, "BOSS");
			}
			else if (delayMs)
			{
				throw runtime_error("Fear delay requires an Effect resource.");
			}

			if (const auto* sound = value.Find("soundResource"); sound && !sound->Is_Null())
			{
				auto resource = Read_Resource(*sound);

				if (resource.eKind != KIND::SOUND)
				{
					throw runtime_error("Fear soundResource must be SOUND.");
				}

				// 기존 SOUND 행 하나를 얼굴 연출과 같은 시각에 시작하고 FEAR 상태가 풀릴 때 함께 정리한다.
				append(std::move(resource), delayMs, "PLAYER");
			}

			if (const auto* light = value.Find("lightResource"); light && !light->Is_Null())
			{
				auto resource = Read_Resource(*light);

				if (resource.eKind != KIND::LIGHT)
				{
					throw runtime_error("Fear lightResource must be LIGHT.");
				}

				append(std::move(resource), 0u, "PLAYER");
			}

			const auto key = item.pattern.strPatternId;

			if (!stagedFear.emplace(key, std::move(item)).second)
			{
				throw runtime_error("Duplicate Fear presentation identity.");
			}
		}
	}

	auto stagedTargeted = Read_TargetedCombatVisuals(root);

	return {
		std::move(staged),
		std::move(stagedFear),
		std::move(stagedBundles),
		std::move(stagedTargeted),
		isolatedLights,
		isolatedSceneProfiles,
		std::move(isolatedSceneStatus)};
}

// 호출 위치 · CLoading_BossKoukuSaydon::Prepare_DraftProduct(Loading_BossKoukuSaydon.cpp)
// text, sourceRevision, status, false를 Validate_ProductJson에 넘겨 그 결과를 반환한다.
bool CKoukuSaydonPresentationPlayer::Validate_DraftProductJson(
	const string& text, const uint32_t sourceRevision, string& status)
{
	return Validate_ProductJson(text, sourceRevision, status, false);
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Validate_DraftProductJson
// 제품 연출 JSON이 런타임 재생에 필요한 구조와 값을 갖췄는지 검사한다.
bool CKoukuSaydonPresentationPlayer::Validate_ProductJson(
	const string& text, const uint32_t sourceRevision, string& status, const bool allowIsolatedResources)
{
	try
	{
		const auto root = Read_ProductPresentationRoot(&text);

		// 판단 1. 제품 JSON이 요구한 원본 세대와 일치해야 그 내용으로 연출을 만든다. 격리 실행용 조명·장면 설정은 해당
		// 실행이 명시적으로 허용한 경우에만 받는다.
		if (!sourceRevision || UInt(root, "sourceRevision", 1u, UINT32_MAX) != sourceRevision)
		{
			throw runtime_error("Draft presentation source revision mismatch.");
		}

		const auto staged = Parse_ProductRoot(root);

		if (!allowIsolatedResources && (staged.isolatedLights || staged.isolatedSceneProfiles))
		{
			throw runtime_error("Draft presentation contains invalid isolated resource rows.");
		}

		status.clear();
		return true;
	}
	catch (const exception& error)
	{
		status = error.what();
		return false;
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Update
bool CKoukuSaydonPresentationPlayer::Reload_Product(string& status, const uint32_t expectedSourceRevision)
{
	// Engine::CProfilerScope reloadScope(CGameInstance::Get().Get_Profiler(), "Kouku.Product.Reload");
	const auto admittedDraft = CLoading_BossKoukuSaydon::Get_AdmittedDraftProduct();
	const auto draftRevision = admittedDraft ? admittedDraft->RowsRevision : LostArk::Shared::GameplayDataRevision{};

	// 판단 1. 원본 revision이 같은 미저장 초안도 실제 내용이 다르면 별도 연출 정의로 취급한다.
	if (expectedSourceRevision && m_bProductLoaded && expectedSourceRevision == m_iProductSourceRevision &&
		draftRevision == m_ProductDraftRowsRevision && !draftRevision.Is_Valid())
	{
		status = "KoukuSaydon presentation already matches the admitted source revision.";
		return true;
	}

	m_bProductAttempted = true;
	string soundStatus;
	CSoundCueCatalog::Load_ClassSnapshot("KoukuSaydon", m_SoundEventVariants, soundStatus);

	try
	{
		const auto root = Read_ProductPresentationRoot();
		string parseStatus;
		const auto sourceRevision = UInt(root, "sourceRevision", 1u, UINT32_MAX);

		if (expectedSourceRevision && sourceRevision != expectedSourceRevision)
		{
			throw runtime_error(
				"KoukuSaydon presentation source revision mismatch: requested " +
				std::to_string(expectedSourceRevision) + ", published " + std::to_string(sourceRevision) +
				". Previous presentation is preserved; publish the matching Product on this Client.");
		}

		auto replacement = Parse_ProductRoot(root);
		auto& staged = replacement.patterns;
		auto& stagedFear = replacement.fears;
		auto& stagedBundles = replacement.bundles;
		auto& stagedTargeted = replacement.targeted;
		const auto isolatedLights = replacement.isolatedLights;
		const auto isolatedSceneProfiles = replacement.isolatedSceneProfiles;
		const auto& isolatedSceneStatus = replacement.isolatedSceneStatus;

		// 판단 2. 새 표현 전체의 준비가 성공한 뒤에만 이전 실행을 중지하고 교체한다.
		for (auto& [id, session] : m_BossSessions)
		{
			Stop_Session(session);
		}

		for (auto& [id, session] : m_ChildBossSessions)
		{
			Stop_Session(session);
		}

		m_BossSessions.clear();
		Clear_ProductTails();
		m_ChildBossSessions.clear();

		for (auto& [id, session] : m_MarioEntrySessions)
		{
			Stop_Session(session);
		}

		m_MarioEntrySessions.clear();
		m_Product = std::move(staged);
		m_TargetedCombatVisuals = std::move(stagedTargeted);
		Stop_Session(m_FearSession);
		m_FearSession.key.clear();
		m_strCompletedFearKey.clear();
		m_FearPresentations = std::move(stagedFear);
		Stop_Session(m_ProductBundleSession);
		m_ProductBundles = std::move(stagedBundles);
		m_iProductSourceRevision = sourceRevision;
		m_ProductDraftRowsRevision = draftRevision;
		m_MissingProductPatterns.clear();
		m_bProductLoaded = true;
		Refresh_SharedPresentation();
		status = "Loaded KoukuSaydon presentation for " + std::to_string(m_Product.size()) + " Product patterns.";
		set<string> pursuitTargets;

		for (const auto& [id, visual] : m_TargetedCombatVisuals)
		{
			if (visual->archetypeId == "combatobject.kouku.pursuit")
			{
				pursuitTargets.insert(visual->contactEffectAssetId);

				for (const auto& resource : visual->presentation.document.PresentationResources)
				{
					pursuitTargets.insert(resource.strAssetId);
				}
			}
		}

		if (!pursuitTargets.empty())
		{
			const vector<string> targets(pursuitTargets.begin(), pursuitTargets.end());
			vector<string> admitted;
			string preparationStatus;

			if (!CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, preparationStatus))
			{
				status += " Pursuit Effect preparation: " + preparationStatus;
			}
		}

		if (isolatedLights)
		{
			status += " Isolated invalid LIGHT rows: " + std::to_string(isolatedLights);
		}

		if (isolatedSceneProfiles)
		{
			status += " Isolated invalid SCENE_PROFILE rows: " + std::to_string(isolatedSceneProfiles) + ". " +
					  isolatedSceneStatus;
		}

		m_strStatus = status;

		try
		{
			CNetworkManager::Get().Record_SessionEvent(
				"kouku.product.loaded",
				"revision=" + std::to_string(m_iProductSourceRevision) +
					" patterns=" + std::to_string(m_Product.size()));
		}
		catch (...)
		{
		}

		// 판단 3. 명시적으로 다시 불러오기에 성공하면 해당 실행의 준비 실패를 해제한다.
		// 다시 실패하면 중복 재시도 방지 상태와 마지막 정상 표현을 유지한다.
		if (!m_ProductRunPreparation.ready)
		{
			m_ProductRunPreparation = {};
		}

		return true;
	}
	catch (const exception& error)
	{
		status = error.what();
		m_strStatus = status;
		Write_EffectFailureDiagnostic("Kouku.product.load", status);
		OutputDebugStringA(("[KoukuSaydonPresentationPlayer] " + status + "\n").c_str());
		return false;
	}
}

bool CKoukuSaydonPresentationPlayer::Collect_ProductEffectTargets(
	vector<string>& v1Targets, vector<pair<string, string>>& v2Targets, string& status)
{
	const auto started = GetTickCount64();

	try
	{
		set<string> v1{
			"effect.kouku.card.match.bind.floor",
			"effect.kouku.card.match.bind.release",
			"effect.kouku.mario.marker.red",
			"effect.kouku.mario.marker.blue",
			"effect.kouku.mario.marker.yellow",
			"effect.kouku.mario.ball.pop.red",
			"effect.kouku.mario.ball.pop.blue",
			"effect.kouku.mario.ball.pop.yellow",
			"effect.kouku.mario.flyingball.hit"};
		set<pair<string, string>> v2;
		const auto add = [&](const string& kind, const string& id)
		{
			if (!CEffectV2Document::Is_ValidEffectId(id))
			{
				throw runtime_error("Invalid raid Effect identity: " + id);
			}

			if (kind == "V1_EFFECT" || kind == "V1_ELEMENT")
			{
				v1.insert(id);
			}
			else if (kind == "LEAF" || kind == "GROUP")
			{
				v2.emplace(kind, id);
			}
			else
			{
				throw runtime_error("Unsupported raid Effect resource kind: " + kind);
			}
		};
		const auto array = [](const DATA_JSON_VALUE& owner, const char* field) -> const auto&
		{
			const auto& value = Field(owner, field);

			if (!value.Is_Array() || value.Get_Array().size() > 16384u)
			{
				throw runtime_error(string("Raid dependency array is invalid: ") + field);
			}

			return value.Get_Array();
		};
		const auto collectResource = [&](const DATA_JSON_VALUE& row)
		{
			if (Text(row, "kind") == "EFFECT")
			{
				add(Text(row, "resourceKind"), Text(row, "assetId"));
			}
		};
		const auto product = Read_ProductPresentationRoot();

		for (const auto& pattern : array(product, "patterns"))
		{
			for (const auto& row : array(pattern, "presentationOccurrences"))
			{
				collectResource(row);
			}
		}

		if (product.Find("fearPresentations"))
		{
			for (const auto& fear : array(product, "fearPresentations"))
			{
				if (const auto* effect = fear.Find("effectResource"); effect && !effect->Is_Null())
				{
					collectResource(*effect);
				}
			}
		}

		if (product.Find("targetedCombatVisuals"))
		{
			for (const auto& visual : array(product, "targetedCombatVisuals"))
			{
				for (const auto& row : array(visual, "resources"))
				{
					collectResource(row);
				}

				if (const auto* contact = visual.Find("contactEffectAssetId"); contact && !contact->Is_Null())
				{
					add("V1_EFFECT", Text(visual, "contactEffectAssetId"));
				}
			}
		}

		const auto read = [](const std::filesystem::path& path, const char* schema)
		{
			error_code error;
			const auto size = std::filesystem::file_size(path, error);

			if (error || !size || size > 16u * 1024u * 1024u)
			{
				throw runtime_error("Raid dependency document is missing/oversized: " + path.string());
			}

			ifstream input(path, std::ios::binary);
			const string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
			DATA_JSON_VALUE root;
			string reason;

			if (!input || input.bad() || bytes.size() != size || !CDataJson::Parse(bytes, root, reason) ||
				!root.Is_Object() || Text(root, "schema") != schema)
			{
				throw runtime_error("Raid dependency document is invalid: " + path.string() + "; " + reason);
			}

			return root;
		};

		// 레이드 입장 연출도 저장된 Sequence 문서를 재생한다.
		// 저작 라이브러리 중 실제 참조한 리소스만 준비 목록에 넣는다.
		const auto sequence =
			read(CKoukuSaydonCompositionDocument::Resolve_SequencePath(), "lostark.kouku-saydon-composition");
		set<string> used;

		for (const auto& pattern : array(sequence, "patterns"))
		{
			for (const auto& row : array(pattern, "presentationOccurrences"))
			{
				used.insert(Text(row, "resourceId"));
			}
		}

		for (const auto& resource : array(sequence, "presentationResources"))
		{
			if (used.erase(Text(resource, "resourceId")))
			{
				collectResource(resource);
			}
		}

		if (!used.empty())
		{
			throw runtime_error("Missing raid Sequence resource: " + *used.begin());
		}

		const auto worldPath = CMapAssetCatalog::Get_MapDataRoot() / "LV_LUT_MIDNIGHTC_ED.worldsequences.json";
		DATA_JSON_VALUE world;

		// 판단 1. array도 world를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 호출자에게 예외를 전달한다.
		if (!CRuntimeDocument::Load_MapLayer(worldPath, world) || Text(world, "schema") != "lostark.world-sequences")
		{
			throw runtime_error(
				"Invalid raid world sequence binary: " + CRuntimeDocument::Get_MapLayerPath(worldPath).string());
		}

		set<string> templates;

		for (const auto& instance : array(world, "instances"))
		{
			const auto& enabled = Field(instance, "enabled");

			if (!enabled.Is_Boolean())
			{
				throw runtime_error("World enabled flag is invalid.");
			}

			if (enabled.Get_Boolean())
			{
				templates.insert(Text(instance, "templateId"));
			}
		}

		for (const auto& value : array(world, "templates"))
		{
			if (templates.erase(Text(value, "sequenceId")) && value.Find("effectTracks"))
			{
				for (const auto& effect : array(value, "effectTracks"))
				{
					add(Text(effect, "resourceKind"), Text(effect, "resourceId"));
				}
			}
		}

		if (!templates.empty())
		{
			throw runtime_error("Missing raid World template: " + *templates.begin());
		}

		// 판단 2. 카드미로 문양은 pattern occurrence 없이 Server 상태가 고른다. Release와
		// Complete Play도 최초 문양에서 DDS/shader를 준비하지 않도록 closure에 넣는다.
		for (const char* suit : {"heart", "spade", "club", "diamond"})
		{
			for (const char* kind : {"mark", "exit"})
			{
				add("GROUP", string("cardmaze.") + kind + "." + suit);
			}
		}

		// 패턴 occurrence를 거치지 않는 카드와 공의 표현은 서버가 보낸 상태로 정한다.
		for (const char* symbol : {"heart", "spade", "clober", "dia"})
		{
			for (const char* color : {"red", "black"})
			{
				add("GROUP", string("boss.kouku.card.") + symbol + "." + color);
			}
		}

		for (const char* color : {"red", "blue", "yellow"})
		{
			add("LEAF", string("boss.kouku.ball.smoke.") + color + "_1");
		}

		v1Targets.assign(v1.begin(), v1.end());
		v2Targets.assign(v2.begin(), v2.end());

		// 수집은 새 재생의 dependency 목록만 만든다. 같은 Effect epoch의 준비
		// snapshot을 버리면 카드미로 재입장도 파일 admission부터 다시 시작한다.
		const auto generation = CEffectV2Runtime::Cache_Generation();

		if (RAID_EFFECT_CACHE::Generation != generation)
		{
			RAID_EFFECT_CACHE::Snapshots.clear();
		}

		RAID_EFFECT_CACHE::Generation = generation;
		status = "Raid Effect dependencies: V1=" + std::to_string(v1Targets.size()) +
				 ", V2=" + std::to_string(v2Targets.size());
		OutputDebugStringA(("[KoukuPrewarm] " + status + "\n").c_str());
		Write_EffectFailureDiagnostic(
			"Kouku.Loading.Collect",
			"elapsed_ms=" + std::to_string(GetTickCount64() - started) +
				" v1_targets=" + std::to_string(v1Targets.size()) + " v2_targets=" + std::to_string(v2Targets.size()));
		return true;
	}
	catch (const exception& error)
	{
		status = error.what();
		return false;
	}
}

NS_END
NS_BEGIN(Client)

//이펙트 리소스 play preview 버튼 클릭시에 미리 준비?
bool CKoukuSaydonPresentationPlayer::Prewarm_ProductEffectResources(
	const ComPtr<ID3D11Device>& device,
	const ComPtr<ID3D11DeviceContext>& context,
	const vector<pair<string, string>>& targets,
	string& status)
{
	const auto started = GetTickCount64();

	try
	{
		map<string, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>> staged;

		for (const auto& [kind, id] : targets)
		{
			shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;

			if (!CEffectV2Catalog::Get().Load_ResourceSnapshot(
					kind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF,
					id,
					snapshot,
					status))
			{
				return false;
			}

			EFFECT_V2_GROUP group;

			if (kind == "GROUP")
			{
				const auto* found = snapshot ? snapshot->Find_Group(id) : nullptr;

				if (!found)
				{
					status = "Missing raid Effect group after load: " + id;
					return false;
				}

				group = *found;
			}
			else
			{
				group.strGroupId = id;
				EFFECT_V2_GROUP_CHILD child;
				child.strChildId = "raid.prewarm.leaf";
				child.strResourceId = child.strEffectId = id;
				group.Children.push_back(std::move(child));
			}

			if (!CEffectV2Runtime::Prewarm_Group(group, snapshot, device, context))
			{
				status = "Raid Effect prewarm failed: " + id + "; " + CEffectV2Runtime::Last_Error();
				return false;
			}

			staged.emplace(kind + ":" + id, std::move(snapshot));
		}

		// 선택한 Complete Play는 프레임마다 리소스 하나를 준비한다.
		// 판단 1. 같은 캐시 세대에서 다른 선택을 위해 준비한 불변 스냅샷도 재사용한다.
		const auto generation = CEffectV2Runtime::Cache_Generation();

		if (RAID_EFFECT_CACHE::Generation != generation)
		{
			RAID_EFFECT_CACHE::Snapshots.clear();
		}

		for (auto& [key, snapshot] : staged)
		{
			RAID_EFFECT_CACHE::Snapshots.insert_or_assign(key, std::move(snapshot));
		}

		RAID_EFFECT_CACHE::Generation = generation;
		status = "Raid V2 Effect resources prepared: " + std::to_string(targets.size());
		Write_EffectFailureDiagnostic(
			"Kouku.Loading.V2Prepared",
			"elapsed_ms=" + std::to_string(GetTickCount64() - started) + " targets=" + std::to_string(targets.size()));
		return true;
	}
	catch (const exception& error)
	{
		status = "Raid Effect prewarm failed: " + string(error.what());
		return false;
	}
}

// 지정 이펙트를 재생하기 전 엔진에서 필요한 리소스를 확보한다.
bool CKoukuSaydonPresentationPlayer::Ensure_EffectResource(
	const string& kind, const string& asset, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& snapshot)
{
	const auto generation = CEffectV2Runtime::Cache_Generation();

	// 판단 1. 같은 자산 ID도 게시 세대가 바뀌면 내용이 달라질 수 있다. 세대가 다른 스냅샷을 버린 뒤 현재 세대의
	// 준비 결과만 재사용한다.
	if (generation != m_iEffectCacheGeneration)
	{
		m_EffectResources.clear();
		m_EffectResourceFailures.clear();
		m_iEffectCacheGeneration = generation;
	}

	const string key = kind + ":" + asset;

	if (RAID_EFFECT_CACHE::Generation != generation)
	{
		RAID_EFFECT_CACHE::Snapshots.clear();
	}

	if (const auto prepared = RAID_EFFECT_CACHE::Snapshots.find(key); prepared != RAID_EFFECT_CACHE::Snapshots.end())
	{
		snapshot = prepared->second;
		return true;
	}

	if (const auto found = m_EffectResources.find(key); found != m_EffectResources.end())
	{
		snapshot = found->second;
		return true;
	}

	if (const auto failed = m_EffectResourceFailures.find(key); failed != m_EffectResourceFailures.end())
	{
		m_strStatus = failed->second;
		return false;
	}

	EFFECT_V2_RESOURCE_KIND resourceKind;

	if (kind == "GROUP")
	{
		resourceKind = EFFECT_V2_RESOURCE_KIND::GROUP;
	}
	else if (kind == "LEAF")
	{
		resourceKind = EFFECT_V2_RESOURCE_KIND::LEAF;
	}
	else
	{
		m_strStatus = "Unsupported Effect owner: " + kind;
		return false;
	}

	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> staged;

	if (!CEffectV2Catalog::Get().Load_ResourceSnapshot(resourceKind, asset, staged, m_strStatus))
	{
		m_strStatus = "Effect resource " + asset + ": " + m_strStatus;
		m_EffectResourceFailures.emplace(key, m_strStatus);
		return false;
	}

	m_EffectResources.emplace(key, staged);
	snapshot = std::move(staged);

	return true;
}

// 제품 재생이 남긴 각 연출 세션을 Stop_Session으로 종료한 뒤 꼬리 목록을 비운다.
void CKoukuSaydonPresentationPlayer::Clear_ProductTails()
{
	for (auto& tail : m_ProductTails)
	{
		Stop_Session(tail.playback);
	}

	m_ProductTails.clear();
}

void CKoukuSaydonPresentationPlayer::Retire_ProductSession(
	SESSION& session, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses)
{
	const auto definition = m_Product.find(session.productPatternId);
	const auto view = std::find_if(
		bosses.begin(),
		bosses.end(),
		[&](const auto& row)
		{
			return row.Snapshot.iNetEntityId == session.bossEntityId && row.Snapshot.iCurrentHp && !row.pNpc.expired();
		});
	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto* run = arena ? &arena->Get_KoukuBundleState() : nullptr;
	using STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;
	const bool cancelled =
		session.runEpoch && (!run || run->iRunEpoch != session.runEpoch || run->eState == STATE::ABORTED);

	if (cancelled && !session.key.empty())
	{
		auto& cancelledKeys =
			session.key.find(":child:") == string::npos ? m_CancelledBossSessionKeys : m_CancelledChildSessionKeys;

		cancelledKeys[session.bossEntityId] = session.key;
	}

	float seconds = 0.f;
	const bool hasClock = view != bosses.end() && CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
													  view->iServerTick,
													  session.patternStartTick,
													  30.f,
													  seconds);
	const bool completedRun = run && session.runEpoch == run->iRunEpoch && run->eState == STATE::COMPLETED;
	const bool nextPattern = view != bosses.end() && !view->Snapshot.strPatternId.empty() &&
							 (view->Snapshot.iPatternSequence != session.patternSequence ||
							  view->Snapshot.strPatternId != session.productPatternId);
	const bool completed =
		definition != m_Product.end() && hasClock &&
		(completedRun || nextPattern || seconds * 1000.f + 0.01f >= definition->second.stageDurationMs);

	if (!cancelled && completed && definition->second.durationMs > definition->second.stageDurationMs &&
		seconds * 1000.f < definition->second.durationMs && session.lastClockMs >= 0.f && m_ProductTails.size() < 1024u)
	{
		// 판단 1. 보스가 다음 패턴으로 넘어갈 때 기존 핸들과 관찰한 앵커 이력을 잔여
		// 연출에 옮긴다. 이미 재생 중인 소리와 입자를 다시 생성하지 않는다.
		PRODUCT_TAIL tail;
		tail.definition = definition->second;
		tail.owner = view->pNpc;
		tail.playback = std::move(session);
		session = {};
		m_ProductTails.push_back(std::move(tail));
		return;
	}

	Stop_Session(session);
	session = {};
}

// 본 재생이 끝난 번들 세션을 정리하고 남은 연출 꼬리의 처리 상태를 갱신한다.
void CKoukuSaydonPresentationPlayer::Retire_ProductBundleSession()
{
	auto& session = m_ProductBundleSession;
	const auto definition = m_ProductBundles.find(session.productPatternId);
	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto* run = arena ? &arena->Get_KoukuBundleState() : nullptr;
	using STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;
	float seconds = 0.f;

	if (run && session.runEpoch && run->iRunEpoch == session.runEpoch && run->eState != STATE::ABORTED &&
		definition != m_ProductBundles.end() && session.lastClockMs >= 0.f && m_ProductTails.size() < 1024u &&
		CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			(std::max)(run->iServerTick, arena->Get_PresentationServerTick()),
			session.patternStartTick,
			30.f,
			seconds) &&
		seconds * 1000.f < definition->second.common.durationMs)
	{
		PRODUCT_TAIL tail;
		tail.bundleCommon = true;
		tail.definition = definition->second.common;
		tail.playback = std::move(session);
		session = {};
		m_ProductTails.push_back(std::move(tail));
		return;
	}

	Stop_Session(session);
	session = {};
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Update_ProductSessions
// 본 재생 이후에도 유지할 제품 이펙트들을 경과 시간에 맞춰 갱신한다.
void CKoukuSaydonPresentationPlayer::Update_ProductTails(
	const float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses)
{
	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto* run = arena ? &arena->Get_KoukuBundleState() : nullptr;
	using STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;

	// 판단 1. m_ProductTails에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 tail에 이어 받는다.
	for (auto tail = m_ProductTails.begin(); tail != m_ProductTails.end();)
	{
		auto& session = tail->playback;
		const auto npc = tail->owner.lock();
		const auto view = std::find_if(
			bosses.begin(),
			bosses.end(),
			[&](const auto& row)
			{
				return row.Snapshot.iNetEntityId == session.bossEntityId && row.Snapshot.iCurrentHp &&
					   row.pNpc.lock() == npc;
			});
		float seconds = 0.f;
		const bool cancelled =
			(!tail->bundleCommon && (!npc || !npc->Get_Transform() || view == bosses.end())) ||
			(session.runEpoch && (!run || run->iRunEpoch != session.runEpoch || run->eState == STATE::ABORTED));
		const auto serverTick =
			tail->bundleCommon ? (arena && run ? (std::max)(run->iServerTick, arena->Get_PresentationServerTick()) : 0u)
							   : (view != bosses.end() ? view->iServerTick : 0u);
		const bool timed = !cancelled && CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
											 serverTick,
											 session.patternStartTick,
											 30.f,
											 seconds);
		const float clock = (std::max)(seconds * 1000.f, session.lastClockMs + dt * 1000.f);

		if (!timed || clock >= tail->definition.durationMs)
		{
			Stop_Session(session);
			tail = m_ProductTails.erase(tail);
			continue;
		}

		if (tail->bundleCommon)
		{
			float4x4_t pivot;

			XMStoreFloat4x4(&pivot, XMMatrixIdentity());
			Sample(session, tail->definition.document, tail->definition.pattern, clock, false, pivot, nullptr);
		}
		else
		{
			ANIMATION_MODEL_TARGET_VIEW weapon;
			const bool hasWeapon = npc->Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weapon);

			Sample(
				session,
				tail->definition.document,
				tail->definition.pattern,
				clock,
				false,
				*npc->Get_Transform()->Get_WorldMatrixPtr(),
				npc->Get_Model(),
				hasWeapon ? &weapon : nullptr);
		}

		++tail;
	}
}

// 실행 중인 해당 패턴의 경과 시간을 밀리초로 환산해 무작위 대상 선택 구간이 활성인지 판정한다.
// 직접 호출 위치 · CLevel_KoukuSaydonArena::Submit_JokerTargetMarker(Level_KoukuSaydonArena.cpp).
bool CKoukuSaydonPresentationPlayer::Is_RandomTargetActive(
	const string& patternId, const uint32_t serverTick, const uint32_t startTick) const
{
	const auto product = m_Product.find(patternId);
	float seconds = 0.f;

	return product != m_Product.end() &&
		   CActionPresentationTimeline::Try_ResolveActionAgeSeconds(serverTick, startTick, 30.f, seconds) &&
		   Random_TargetWindow(product->second.document, product->second.pattern, seconds * 1000.f);
}

void CKoukuSaydonPresentationPlayer::Stop_Session(SESSION& session)
{
	// 판단 1. 세션이 CUILayoutRuntime과 Layer_UI 등록을 함께 소유하므로 뷰를 놓으면 레이어의 UI도 정리한다.
	session.encoreClearView.reset();
	session.encoreClearAttempted = false;

	for (auto& [id, row] : session.rows)
	{
		if (row.effectHandle)
		{
			CEffectV2Runtime::Stop_Group(row.effectHandle);
		}

		if (row.v1EffectHandle)
		{
			CEffectPresentationService::Stop_WorldRoot({row.v1EffectHandle});
		}

		if (row.soundHandle)
		{
			CGameInstance::Get().Stop_SoundCue(row.soundHandle);
		}
	}

	session.rows.clear();
	session.rootHistory.reset();
	session.fixedPresentationAnchors.clear();
	session.effectAnchorHistories.clear();
	session.rootRecordedSeconds = -1.f;
	session.lastClockMs = -1.f;
	session.exactEffectSample = false;
}

void CKoukuSaydonPresentationPlayer::Update_MarioMarks(const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	static const char* assets[] =
		{"", "effect.kouku.mario.marker.red", "effect.kouku.mario.marker.blue", "effect.kouku.mario.marker.yellow"};
	set<uint32_t> live;

	// 판단 1. mark.document.PresentationResources에 넣을 값은 players의 각 항목에서 가져온다.
	for (const auto& view : players)
	{
		const auto character = view.pCharacter.lock();
		const auto colour = view.Snapshot.iMarioMarkerColor;

		// 판단 1-1. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!character || !character->Get_Transform() || !colour || colour > 3u)
		{
			continue;
		}

		const auto id = view.Snapshot.iNetEntityId;
		live.insert(id);
		auto& mark = m_MarioMarks[id];

		if (mark.colour != colour)
		{
			Stop_Session(mark.session);
			mark = {};
			mark.colour = colour;
			mark.session.key = "mario-marker:" + std::to_string(id) + ":" + std::to_string(colour);
			auto& resource = mark.document.PresentationResources.emplace_back();
			resource.strResourceId = "mario.marker";
			resource.strResourceKind = "V1_EFFECT";
			resource.strAssetId = assets[colour];
			resource.iDurationMs = 60000u;
			mark.pattern.strPatternId = "mario.marker";
			mark.pattern.iDurationMs = resource.iDurationMs;
			auto& occurrence = mark.pattern.PresentationOccurrences.emplace_back();
			occurrence.strOccurrenceId = "mario.marker";
			occurrence.strResourceId = resource.strResourceId;
			occurrence.iDurationMs = resource.iDurationMs;
			occurrence.Anchor.bFollowBoss = true;
		}

		const matrix_t world = XMLoadFloat4x4(character->Get_Transform()->Get_WorldMatrixPtr());

		// 표식은 배우의 이동만 따라간다. 머리나 루트 본을 쓰면 애니메이션의
		// 상하 흔들림이 섞이고 광대 파츠의 스케일 기준도 빠진다.
		const vector_t position = XMVectorSetY(world.r[3], XMVectorGetY(world.r[3]) + 2.45f);
		float4x4_t pivot;

		XMStoreFloat4x4(&pivot, XMMatrixTranslationFromVector(position));

		// 판단 1-2. 머리 표식은 1.5초의 정지 프레임을 표시하므로 순간 이동 전 위치 이력을 이어 쓰지 않는다.
		// 일반 Sample과 같은 50m 경계에서 이 표식의 핸들·실패 상태만 정리하고 새 위치로 재구성한다.
		if (mark.session.rootRecordedSeconds >= 0.f)
		{
			const float dx = pivot._41 - mark.session.rootRecordedPivot._41;
			const float dy = pivot._42 - mark.session.rootRecordedPivot._42;
			const float dz = pivot._43 - mark.session.rootRecordedPivot._43;

			if (dx * dx + dy * dy + dz * dz > 2500.f)
			{
				Stop_Session(mark.session);
			}
		}

		// 지속 표시는 원본 로컬 좌표 효과가 안정된 시점을 반복
		// 샘플한다. 마리오 밖에서도 서버 표식이 해제될 때까지 유지한다.
		Sample(mark.session, mark.document, mark.pattern, 1500.f, false, pivot, nullptr);
	}

	// 판단 2. m_MarioMarks에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_MarioMarks.begin(); it != m_MarioMarks.end();)
	{
		if (live.contains(it->first))
		{
			++it;
			continue;
		}

		Stop_Session(it->second.session);
		it = m_MarioMarks.erase(it);
	}
}

void CKoukuSaydonPresentationPlayer::Update_DiceBindVisuals(
	float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	if (!std::isfinite(dt) || dt < 0.f)
	{
		return;
	}

	const bool dicePatternActive = std::any_of(
		bosses.begin(),
		bosses.end(),
		[&](const auto& view)
		{
			const auto product = m_Product.find(view.Snapshot.strPatternId);

			return view.Snapshot.iCurrentHp && product != m_Product.end() && product->second.diceBindVisual;
		});
	set<uint32_t> live;

	// 판단 1. visual.document.PresentationResources에 넣을 값은 players의 각 항목에서 가져온다.
	for (const auto& view : players)
	{
		const auto character = view.pCharacter.lock();
		const auto& snapshot = view.Snapshot;

		// 판단 1-1. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!character || !character->Get_Transform() || !snapshot.iCurrentHp)
		{
			continue;
		}

		const auto id = snapshot.iNetEntityId;
		auto found = m_DiceBindVisuals.find(id);

		// 아이언 메이든도 같은 구속 비트를 쓰므로 게시된 주사위
		// 기믹만 연출을 시작한다. 일단 수락한 구속은 보스 패턴이 넘어가도
		// 해당 스냅샷의 마지막 시점과 카드 일치 해제까지 추적한다.
		const bool admittedDiceBind = found != m_DiceBindVisuals.end() && !found->second.releasing &&
									  found->second.endTick == snapshot.iPatternBindEndTick;

		if (snapshot.isPatternBound && !dicePatternActive && !admittedDiceBind)
		{
			continue;
		}

		// 판단 1-2. m_DiceBindVisuals의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (!snapshot.isPatternBound && found == m_DiceBindVisuals.end())
		{
			continue;
		}

		live.insert(id);
		bool restart = found == m_DiceBindVisuals.end();

		if (restart)
		{
			found = m_DiceBindVisuals.try_emplace(id).first;
		}

		auto& visual = found->second;
		restart |= snapshot.isPatternBound && (visual.releasing || visual.endTick != snapshot.iPatternBindEndTick);
		restart |= !snapshot.isPatternBound && !visual.releasing;

		if (restart)
		{
			Stop_Session(visual.session);
			visual.document = {};
			visual.pattern = {};
			visual.clockMs = 0.f;
			visual.releasing = !snapshot.isPatternBound;
			visual.endTick = snapshot.iPatternBindEndTick;
			visual.session.key = "dice-bind:" + std::to_string(id) + ":" + std::to_string(visual.endTick) +
								 (visual.releasing ? ":release" : ":hold");
			auto& resource = visual.document.PresentationResources.emplace_back();
			resource.strResourceId = "dice.bind.visual";
			resource.strResourceKind = "V1_EFFECT";
			resource.strAssetId =
				visual.releasing ? "effect.kouku.card.match.bind.release" : "effect.kouku.card.match.bind.floor";
			resource.iDurationMs = visual.releasing ? 6000u : 60000u;
			visual.pattern.strPatternId = "dice.bind.visual";
			visual.pattern.iDurationMs = resource.iDurationMs;
			auto& box = visual.pattern.PresentationOccurrences.emplace_back();
			box.strOccurrenceId = "dice.bind.visual";
			box.strResourceId = resource.strResourceId;
			box.iDurationMs = resource.iDurationMs;
			// 바닥 원은 배우 원점에 투영한다. 플레이어의
			// yaw와 스케일은 원형 투영에 적용하지 않는다.
			box.Anchor.bFollowBoss = true;
			box.Effect.bLoopEffectToDuration = !visual.releasing;
		}
		else
		{
			visual.clockMs += dt * 1000.f;
		}

		if (visual.releasing && visual.clockMs >= visual.pattern.iDurationMs)
		{
			Stop_Session(visual.session);
			m_DiceBindVisuals.erase(found);
			continue;
		}

		const auto& world = *character->Get_Transform()->Get_WorldMatrixPtr();
		float4x4_t pivot;

		XMStoreFloat4x4(&pivot, XMMatrixTranslation(world._41, world._42, world._43));
		// 카드 일치로 일찍 풀리는 경우까지 서버의 구속 비트가 연출 종료를 결정한다.
		// 로컬 예상 종료 시각으로 판정을 바꾸거나 연출을 재시작하지 않는다.
		Sample(visual.session, visual.document, visual.pattern, visual.clockMs, false, pivot, nullptr);
	}

	// 판단 2. m_DiceBindVisuals에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_DiceBindVisuals.begin(); it != m_DiceBindVisuals.end();)
	{
		if (live.contains(it->first))
		{
			++it;
			continue;
		}

		Stop_Session(it->second.session);
		it = m_DiceBindVisuals.erase(it);
	}
}

// 저장된 sampler는 member를 다시 찾고 세대를 확인한다. 편집 도중 교체된 배우의 포인터를 보관하지 않는다.
bool CKoukuSaydonPresentationPlayer::Sample_PreviewMemberRoot(
	const string& memberId, uint64_t generation, float seconds, float4x4_t& output, string& error)
{
	const auto member = std::find_if(
		m_BundlePreviewMembers.begin(),
		m_BundlePreviewMembers.end(),
		[&](const auto& candidate)
		{
			return candidate.memberId == memberId;
		});
	float3_t position;
	float yaw = 0.f;

	if (generation != m_iPreviewGeneration || member == m_BundlePreviewMembers.end() ||
		!Sample_BundlePreviewPose(*member, seconds * 1000.f, position, yaw, false))
	{
		error = "Spatial preview root has no recorded target input at this source clock.";
		return false;
	}

	const matrix_t root = XMLoadFloat4x4(member->actor->Get_Transform()->Get_WorldMatrixPtr());

	XMStoreFloat4x4(
		&output,
		XMMatrixScaling(
			XMVectorGetX(XMVector3Length(root.r[0])),
			XMVectorGetX(XMVector3Length(root.r[1])),
			XMVectorGetX(XMVector3Length(root.r[2]))) *
			XMMatrixRotationY(XMConvertToRadians(yaw)) * XMMatrixTranslation(position.x, position.y, position.z));
	error.clear();

	return true;
}

void CKoukuSaydonPresentationPlayer::Sample(
	SESSION& session,
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	float clockMs,
	bool paused,
	const float4x4_t& pivot,
	const shared_ptr<Engine::CModel>& model,
	const ANIMATION_MODEL_TARGET_VIEW* weaponView)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.Sample");
	if (!std::isfinite(clockMs) || clockMs < 0.f)
	{
		return;
	}

	const bool exactEffectSample = session.exactEffectSample;
	session.exactEffectSample = false;

	// 보조 조회 노드는 호출 종료에 일괄 해제한다. document/session의 문자열은
	// 이 호출 안에서만 차용하며 작은 패턴은 stack buffer만 사용한다.
	array<std::byte, 8192u> lookupBuffer;
	std::pmr::monotonic_buffer_resource lookupMemory(lookupBuffer.data(), lookupBuffer.size());
	PRESENTATION_RESOURCE_LOOKUP resourceLookup(document.PresentationResources, &lookupMemory);

	// 현재 패턴에서 사용하도록 켠 Logic 배치를 읽어 SELECT 이펙트 그룹 ID와 랜덤 표적의 재생 구간을 이번 Sample 동안만 보관한다.
	PRESENTATION_LOGIC_LOOKUP logicLookup(&lookupMemory);
	{
		// Engine::CProfilerScope resolveScope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.ResolveLogics");
		logicLookup.Resolve(document, pattern);
	}
	const bool previewSession = &session == &m_PreviewSession ||
								std::any_of(
									m_BundlePreviewMembers.begin(),
									m_BundlePreviewMembers.end(),
									[&](const auto& member)
									{
										return &session == &member.session;
									}) ||
								std::any_of(
									m_ExternalStageEnvironments.begin(),
									m_ExternalStageEnvironments.end(),
									[&](const auto& pair)
									{
										return pair.second.preview && &session == &pair.second.session;
									});
	CEffectV2Object::PIVOT_SAMPLER exactRoot = session.exactRootOverride;
	const auto previewMember = std::find_if(
		m_BundlePreviewMembers.begin(),
		m_BundlePreviewMembers.end(),
		[&](const auto& member)
		{
			return &session == &member.session && member.spatialLogicPreview;
		});

	// 판단 1. 프레임 이후에도 재생기가 호출할 수 있어 member ID와 generation만 값으로 보관한다.
	if (previewMember != m_BundlePreviewMembers.end())
	{
		exactRoot = [this,
					 memberId = previewMember->memberId,
					 generation = m_iPreviewGeneration](float seconds, float4x4_t& output, string& error)
		{
			return Sample_PreviewMemberRoot(memberId, generation, seconds, output, error);
		};
	}

	// 판단 2. 새 run·pattern은 호출자의 key/epoch 경계에서 정리한다. 같은 occurrence의 긴 전진은
	// Service가 기존 이력을 나누어 진행하며, 실제 되감기만 기존 세션 복구 경로를 사용한다.
	if (!previewSession && session.lastClockMs >= 0.f && clockMs < session.lastClockMs - 0.5f)
	{
		// 같은 occurrence의 탐색은 관찰한 배우 자세를 보관한다. 새
		// 서버 실행은 Stop_Session으로 이전 이력을 먼저 정리한다.
		auto history = session.rootHistory;
		auto anchorHistories = std::move(session.effectAnchorHistories);
		auto fixedAnchors = std::move(session.fixedPresentationAnchors);
		const auto recordedSeconds = session.rootRecordedSeconds;
		const auto recordedPivot = session.rootRecordedPivot;

		Stop_Session(session);
		session.rootHistory = std::move(history);
		session.effectAnchorHistories = std::move(anchorHistories);
		session.fixedPresentationAnchors = std::move(fixedAnchors);
		session.rootRecordedSeconds = recordedSeconds;
		session.rootRecordedPivot = recordedPivot;
	}

	if (!session.rootHistory)
	{
		session.rootHistory = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();

		// 판단 3. 첫 복제 프레임은 패턴 시작보다 늦을 수 있다. 그 전에 생성된 입자는
		// 첫 서버 자세에 붙이고 실제 이동 표본이 생길 때까지 그 자세를 쓴다.
		// 이전 패턴의 자세를 빌리거나 아직 관찰하지 않은 움직임을 추정하지 않는다.
		if (!previewSession && clockMs > 0.f)
		{
			string historyStatus;

			if (!session.rootHistory->Record(0.f, pivot, false, historyStatus))
			{
				m_strStatus = historyStatus;
			}
		}
	}

	const float rootSeconds = clockMs / 1000.f;

	if (rootSeconds >= session.rootRecordedSeconds)
	{
		const float dx = pivot._41 - session.rootRecordedPivot._41;
		const float dy = pivot._42 - session.rootRecordedPivot._42;
		const float dz = pivot._43 - session.rootRecordedPivot._43;
		const bool jump = session.rootRecordedSeconds >= 0.f && dx * dx + dy * dy + dz * dz > 2500.f;
		string historyStatus;

		if (session.rootHistory->Record(rootSeconds, pivot, jump, historyStatus))
		{
			session.rootRecordedSeconds = rootSeconds;
			session.rootRecordedPivot = pivot;
		}
		else
		{
			m_strStatus = std::move(historyStatus);
		}
	}

	// 공유 생성 시각은 서버와 같이 다음 30Hz 경계로 올림한다. 해당 프레임의
	// 자세를 얻을 때까지 첫 배치를 미루되 저작 시각부터 경과한 나이는 보존한다.
	std::pmr::unordered_map<string_view, const OCCURRENCE*> sharedBirthSources(&lookupMemory);
	bool unresolvedBirthSource = false;

	for (const auto& box : pattern.PresentationOccurrences)
	{
		if (!box.Anchor.strAnchorPresentationOccurrenceId.empty())
		{
			sharedBirthSources.try_emplace(box.Anchor.strAnchorPresentationOccurrenceId, nullptr);
			unresolvedBirthSource |=
				!session.fixedPresentationAnchors.contains(box.Anchor.strAnchorPresentationOccurrenceId);
		}
	}

	// 판단 4. 아직 캡처하지 않은 source가 있을 때만 한 번 연결한다. 같은 Effect를 참조하는
	// Collider마다 occurrence 전체를 다시 찾지 않으며 첫 ID 일치와 원래 검증 순서는 유지한다.
	if (unresolvedBirthSource)
	{
		for (const auto& box : pattern.PresentationOccurrences)
		{
			const auto found = sharedBirthSources.find(box.strOccurrenceId);

			if (found != sharedBirthSources.end() && nullptr == found->second)
			{
				found->second = &box;
			}
		}
	}

	// 판단 5. 뒤늦게 시작하는 Collider 행도 같은 생성 자세를 쓰므로 Effect가 끝나도 공유 프레임을 유지한다.
	for (const auto& box : pattern.PresentationOccurrences)
	{
		if (box.Anchor.strAnchorPresentationOccurrenceId.empty() ||
			session.fixedPresentationAnchors.contains(box.Anchor.strAnchorPresentationOccurrenceId))
		{
			continue;
		}

		const OCCURRENCE* source = sharedBirthSources.find(box.Anchor.strAnchorPresentationOccurrenceId)->second;
		const RESOURCE* resource = nullptr == source ? nullptr : resourceLookup.Find(source->strResourceId);

		if (nullptr == source || nullptr == resource || resource->eKind != KIND::EFFECT ||
			source->Anchor.strAnchorKind != "BOSS" || source->Anchor.bFollowBoss || !source->Anchor.strBone.empty() ||
			source->Anchor.strBoneTarget != "BODY" || box.Anchor.strAnchorKind != "BOSS" || box.Anchor.bFollowBoss ||
			!box.Anchor.strBone.empty() || source->iStartMs > box.iStartMs ||
			source->strOccurrenceId == box.strOccurrenceId || !source->Anchor.strAnchorPresentationOccurrenceId.empty())
		{
			m_strStatus = "Effect birth anchor is invalid: " + box.strOccurrenceId;
			return;
		}

		const auto captureTick = (uint64_t(source->iStartMs) * 30u + 999u) / 1000u;
		const float seconds = float(captureTick) / 30.f;

		if (clockMs + .001f < seconds * 1000.f)
		{
			continue;
		}

		float4x4_t birth;

		if (!(exactRoot ? exactRoot(seconds, birth, m_strStatus)
						: session.rootHistory->Sample(seconds, birth, m_strStatus)))
		{
			return;
		}

		session.fixedPresentationAnchors.emplace(source->strOccurrenceId, birth);
	}

	const float targetForwardYawOffset = pattern.strActorProfileId == "MN_RPCT_06" ? 90.f : 0.f;
	optional<float3_t> presentationTarget = session.presentationTarget;

	if (previewSession)
	{
		const auto* level = CLevel_KoukuSaydonArena::Get_Active();
		const auto player = level ? level->Get_LocalCharacter() : nullptr;

		if (player && player->Get_Transform())
		{
			const auto* world = player->Get_Transform()->Get_WorldMatrixPtr();
			presentationTarget = float3_t{world->_41, world->_42, world->_43};
		}
	}

	// 현재 재생 중인 큐와 앞으로 시작할 큐의 앵커를 함께 기록한다.
	// 한 렌더 프레임이 여러 고정 틱을 지났어도 박스 시작
	// 앞뒤의 실제 자세로 첫 방출 위치를 보간할 수 있다.
	for (const auto& box : pattern.PresentationOccurrences)
	{
		bool randomTarget = false;
		(void)logicLookup.Random_Window(clockMs, box.strOccurrenceId, &randomTarget);

		if (!box.Anchor.bFollowBoss ||
			(!randomTarget && box.Anchor.strAnchorKind != "WORLD" && box.Anchor.strBone.empty()) ||
			clockMs > double(box.iStartMs) + box.iDurationMs)
		{
			continue;
		}

		const RESOURCE* resource = resourceLookup.Find(box.strResourceId, KIND::EFFECT);

		if (nullptr == resource)
		{
			continue;
		}

		auto& history = session.effectAnchorHistories[box.strOccurrenceId];

		if (randomTarget && history.recordedSeconds >= 0.f &&
			logicLookup.Random_Window(clockMs, box.strOccurrenceId) !=
				logicLookup.Random_Window(history.recordedSeconds * 1000.f, box.strOccurrenceId))
		{
			history = {};
		}

		if (!history.samples)
		{
			history.samples = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
		}

		// 판단 6. 되감기는 관찰한 자세를 보존한다. 되감은 시각을 새 관측값으로 추가하지 않는다.
		if (rootSeconds < history.recordedSeconds)
		{
			continue;
		}

		auto sampledBox = box;
		float4x4_t anchor = pivot;

		if (randomTarget &&
			(!presentationTarget || !Random_TargetPivot(pivot, *presentationTarget, targetForwardYawOffset, anchor)))
		{
			history.missingSinceSample = true;
			continue;
		}

		auto anchorModel = model;
		float3_t anchorScale{1.f, 1.f, 1.f};

		if (box.Anchor.strAnchorKind == "WORLD")
		{
			// 판단 7. XMLoadFloat4x4도 anchor를 사용하므로 먼저 Resolve_OccurrenceWorldPivot의 결과를 확인한다. 이 항목은 건너뛴다.
			if (!Resolve_OccurrenceWorldPivot(session, document, box, anchor))
			{
				history.missingSinceSample = true;
				continue;
			}

			const matrix_t matrix = XMLoadFloat4x4(&anchor);
			anchorScale = {
				XMVectorGetX(XMVector3Length(matrix.r[0])),
				XMVectorGetX(XMVector3Length(matrix.r[1])),
				XMVectorGetX(XMVector3Length(matrix.r[2]))};
			sampledBox.Anchor.strBone.clear();
			anchorModel.reset();
		}

		float4x4_t unusedPivot, basis;

		if (!Make_Pivot(sampledBox, anchor, anchorModel, unusedPivot, weaponView, &basis))
		{
			history.missingSinceSample = true;
			continue;
		}

		float4x4_t recorded;

		XMStoreFloat4x4(
			&recorded,
			XMMatrixScaling(anchorScale.x, anchorScale.y, anchorScale.z) * XMLoadFloat4x4(&basis));

		const float dx = recorded._41 - history.recordedPivot._41;
		const float dy = recorded._42 - history.recordedPivot._42;
		const float dz = recorded._43 - history.recordedPivot._43;
		const bool discontinuity =
			history.recordedSeconds >= 0.f && (history.missingSinceSample || dx * dx + dy * dy + dz * dz > 2500.f);
		string historyStatus;

		// 판단 8. 이름 있는 월드는 리소스 준비 후에야 자세를 찾을 수
		// 있다. 최초 생성 구간만 처음 확인된 자세로 채우고
		// 이후 표본·공백·순간이동은 기존 이력 규칙을 따른다.
		if ((!previewSession || randomTarget) && history.recordedSeconds < 0.f)
		{
			history.samples->Record((std::min)(rootSeconds, box.iStartMs / 1000.f), recorded, false, historyStatus);
		}

		if (history.samples->Record(rootSeconds, recorded, discontinuity, historyStatus))
		{
			history.recordedSeconds = rootSeconds;
			history.recordedPivot = recorded;
			history.missingSinceSample = false;
		}
		else
		{
			m_strStatus = "Effect anchor history " + box.strOccurrenceId + ": " + historyStatus;
		}
	}

	std::pmr::unordered_set<string_view> active(&lookupMemory);
	const OCCURRENCE_SAMPLE_FRAME frame{
		session,
		document,
		pattern,
		pivot,
		model,
		weaponView,
		logicLookup,
		sharedBirthSources,
		active,
		exactRoot,
		presentationTarget,
		clockMs,
		targetForwardYawOffset,
		previewSession,
		exactEffectSample,
		paused};

	for (const auto& box : pattern.PresentationOccurrences)
	{
		// 판단 9. strSelectionGroupId는 이 배치가 속한 그룹의 ID다. 그룹이 있고 SELECT_PLAYER Logic이 그 그룹을 지정했을 때만 건너뛴다.
		// 이 경우 선택 당시의 지점에서 미리보기 또는 서버 전투 객체의 표현이 재생하므로, 여기서도 MAP 배치로 재생하면 같은 효과가 겹친다.
		if (!box.strSelectionGroupId.empty() && logicLookup.selectedAirborneGroups.contains(box.strSelectionGroupId))
		{
			continue;
		}

		bool controlled = false;

		const auto* window = logicLookup.Random_Window(clockMs, box.strOccurrenceId, &controlled);

		// 판단 10. controlled는 BOSS_RANDOM_TARGET Logic이 이 배치 ID를 참조한다는 뜻이다. 현재 시각이 그 Logic 구간 안에 있어야 window가 반환된다.
		// 연결됐지만 구간 밖이면 이번에는 건너뛴다. 연결이 없으면 아래에서 박스 자체의 시작 시각과 길이를 사용한다.
		if (controlled && !window)
		{
			continue;
		}

		const auto startMs = controlled ? window->iStartMs : box.iStartMs;
		const auto durationMs = controlled ? window->iDurationMs : box.iDurationMs;

		// 판단 11. RANDOM_TARGET의 실행 창을 먼저 반영한 뒤 비활성 row의 resource 검색·복사를 생략한다.
		// 미래 anchor 관찰은 위 루프에서 그대로 수행하므로 첫 emission 이력은 유지된다.
		if (clockMs < startMs || clockMs >= double(startMs) + durationMs)
		{
			continue;
		}

		const RESOURCE* resource = resourceLookup.Find(box.strResourceId);

		if (nullptr != resource)
		{
			if (controlled)
			{
				auto timed = box;
				timed.iStartMs = window->iStartMs;
				timed.iDurationMs = window->iDurationMs;
				timed.Effect.iFadeInMs = (std::min)(timed.Effect.iFadeInMs, timed.iDurationMs);
				timed.Effect.iFadeOutMs =
					(std::min)(timed.Effect.iFadeOutMs, timed.iDurationMs - timed.Effect.iFadeInMs);
				Sample_Occurrence(frame, *resource, timed);
			}
			else
			{
				Sample_Occurrence(frame, *resource, box);
			}
		}
	}

	for (const auto& sceneBox : pattern.SceneProfileOccurrences)
	{
		const auto profile = std::find_if(
			document.SceneProfiles.begin(),
			document.SceneProfiles.end(),
			[&sceneBox](const auto& row)
			{
				return row.strSceneProfileId == sceneBox.strSceneProfileId;
			});

		// 판단 12. document.SceneProfiles의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (profile == document.SceneProfiles.end())
		{
			continue;
		}

		RESOURCE resource;
		resource.eKind = KIND::SCENE_PROFILE;
		resource.strResourceId = profile->strSceneProfileId;
		resource.strAssetId = profile->strRenderingProfileId;
		OCCURRENCE box;
		box.strOccurrenceId = sceneBox.strOccurrenceId;
		box.strResourceId = sceneBox.strSceneProfileId;
		box.iStartMs = sceneBox.iStartMs;
		box.iDurationMs = sceneBox.iDurationMs;
		box.Effect.iFadeInMs = sceneBox.iBlendMs;
		Sample_Occurrence(frame, resource, box);
	}

	// 판단 13. session.rows에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 row에 이어 받는다.
	for (auto row = session.rows.begin(); row != session.rows.end();)
	{
		if (active.contains(row->first))
		{
			++row;
			continue;
		}

		if (row->second.effectHandle)
		{
			CEffectV2Runtime::Stop_Group(row->second.effectHandle);
		}

		if (row->second.v1EffectHandle)
		{
			CEffectPresentationService::Stop_WorldRoot({row->second.v1EffectHandle});
		}

		if (row->second.soundHandle)
		{
			CGameInstance::Get().Stop_SoundCue(row->second.soundHandle);
		}

		row = session.rows.erase(row);
	}

	// 가짜 클리어 화면은 연출 전용이다. Sequence와 Boss 재생에서
	// 같은 저작 카메라 occurrence에 묶고 실제 관문 보상·MVP는 서버에서 받는다.
	const auto encoreCamera = std::find_if(
		pattern.PresentationOccurrences.begin(),
		pattern.PresentationOccurrences.end(),
		[&](const auto& box)
		{
			if (clockMs < box.iStartMs || clockMs >= double(box.iStartMs) + box.iDurationMs)
			{
				return false;
			}

			return nullptr != resourceLookup.Find(box.strResourceId, KIND::CAMERA, "kouku.bingo.encore.camera.1");
		});

	if (encoreCamera != pattern.PresentationOccurrences.end() && !session.encoreClearAttempted)
	{
		session.encoreClearAttempted = true;

		try
		{
			ifstream input(CProjectDataRoot::Resolve(L"UI/RaidClear/RaidClear_Kouku_Layout.json"), std::ios::binary);
			const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
			DATA_JSON_VALUE root;
			string error;

			if (!CDataJson::Parse(text, root, error))
			{
				throw runtime_error(error);
			}

			const auto& timing = Field(root, "encorePresentation");
			const float sourceStart = static_cast<float>(Number(timing, "sourceStartMs", 0, 15000));
			const float hide = static_cast<float>(Number(timing, "sourceHideMs", sourceStart + 1, 23333));

			// 준비 실패·명시적 중지·세션 교체 시 모두 레이어의 스프라이트를 해제할 수 있도록 뷰가 소유한다.
			auto view = shared_ptr<CUILayoutRuntime>(
				new CUILayoutRuntime(
					m_Device,
					m_Context,
					CGameInstance::Get().Get_CurrentLevelID(),
					L"Layer_UI",
					L"UI/RaidClear/RaidClear_Kouku_Layout.json"),
				[](CUILayoutRuntime* value)
				{
					value->Release_Sprites();
					delete value;
				});

			view->Set_AllSlotsVisible(false);

			if (!view->Sample_KeyframeAnimation("RaidClear_Kouku_Frame", "intro", 0.f) ||
				!view->Set_SlotCaption(
					"RaidClear_Kouku_TitleTextBox",
					L"\xB358\xC804 \xD074\xB9AC\xC5B4",
					L"Font_YoonGasiIIM"))
			{
				throw runtime_error("Clear layout/frame/caption unavailable");
			}

			for (const auto& slot : view->Get_SlotIds())
			{
				view->Set_SlotCinematicOverlay(slot, true);
				view->Set_SlotScenePresentation(slot, true);
			}

			session.encoreSourceStartMs = sourceStart;
			session.encoreClearHideMs = hide;
			session.encoreClearView = std::move(view);
		}
		catch (const exception& error)
		{
			m_strStatus = string("Encore clear presentation unavailable: ") + error.what();
			OutputDebugStringA((m_strStatus + "\n").c_str());
		}
	}

	if (session.encoreClearView)
	{
		const float sourceMs = encoreCamera == pattern.PresentationOccurrences.end()
								   ? -1.f
								   : clockMs - encoreCamera->iStartMs + session.encoreSourceStartMs;
		const bool visible = sourceMs >= 0.f && sourceMs < session.encoreClearHideMs;
		session.encoreClearView->Set_SlotVisible("RaidClear_Kouku_Frame", visible);
		session.encoreClearView->Set_SlotVisible("RaidClear_Kouku_TitleTextBox", visible && sourceMs >= 3150.f);

		if (visible)
		{
			session.encoreClearView->Sample_KeyframeAnimation(
				"RaidClear_Kouku_Frame",
				"intro",
				(std::min)(sourceMs * .001f, 7.f));
		}
	}

	session.lastClockMs = clockMs;
	Sample_LogicPreview(session, document, pattern, clockMs, paused);
}

// 현재 재생 시각에 해당하는 자막 항목을 모아 표시 쪽에 넘긴다.
vector<KOUKU_SUBTITLE_VIEW> CKoukuSaydonPresentationPlayer::Collect_Subtitles() const
{
	vector<KOUKU_SUBTITLE_VIEW> result;
	const auto collect = [&](const SESSION& session)
	{
		for (const auto& [id, row] : session.rows)
		{
			if (row.kind != KIND::SUBTITLE || row.failed || row.subtitleText.empty())
			{
				continue;
			}

			if (std::none_of(
					result.begin(),
					result.end(),
					[&](const auto& value)
					{
						return value.strText == row.subtitleText && value.bUpper == row.subtitleUpper &&
							   value.vScreenOffset.x == row.subtitleScreenOffset.x &&
							   value.vScreenOffset.y == row.subtitleScreenOffset.y &&
							   value.fTextScale == row.subtitleTextScale;
					}))
			{
				result.push_back(
					{row.subtitleText, row.subtitleUpper, row.subtitleScreenOffset, row.subtitleTextScale});
			}
		}
	};

	// 판단 1. 실패한 자막이나 빈 문구는 화면에 올리지 않는다. 같은 글자라도 상하 위치·화면 오프셋·배율이 다르면 서로
	// 다른 표시로 유지한다.
	if (m_bPreviewPlaying)
	{
		collect(m_PreviewSession);

		for (const auto& member : m_BundlePreviewMembers)
		{
			collect(member.session);
		}
	}
	else
	{
		collect(m_ProductBundleSession);

		for (const auto& [id, session] : m_BossSessions)
		{
			collect(session);
		}

		for (const auto& [id, session] : m_ChildBossSessions)
		{
			collect(session);
		}

		for (const auto& [id, session] : m_MarioEntrySessions)
		{
			collect(session);
		}

		for (const auto& tail : m_ProductTails)
		{
			collect(tail.playback);
		}
	}

	return result;
}

void CKoukuSaydonPresentationPlayer::Restore_Scene()
{
	if (m_bSceneUsed && !m_strScenePrevious.empty() && m_Profiles.Get_ActiveProfileId() == m_strSceneApplied)
	{
		string status;

		if (!m_Profiles.Activate_Profile(m_strScenePrevious, status))
		{
			// 판단 1. 이전 프로필 복원에 성공하거나 외부 프로필이 자리를 넘겨받을 때까지
			// 소유 정보를 유지한다. 일시적인 복원 실패는 다음 프레임에 재시도한다.
			m_strStatus = status;
			return;
		}
	}

	m_bSceneUsed = false;
	m_strScenePrevious.clear();
	m_strSceneOwner.clear();
	m_strSceneApplied.clear();
}

void CKoukuSaydonPresentationPlayer::Refresh_SharedPresentation()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.SharedPresentation");
	Collect_FrameLights();

	const PLAYING_ROW* scene = nullptr;
	const PLAYING_ROW* camera = nullptr;
	string sceneOwner;
	string cameraOwner;
	bool cameraPreview = false;
	set<KIND> conflictingGlobals;
	map<KIND, string> globalOwners;
	const auto inspectGlobals = [&](const SESSION& session)
	{
		if (!m_ProductBundleSession.runEpoch || session.runEpoch != m_ProductBundleSession.runEpoch)
		{
			return;
		}

		for (const auto& [id, row] : session.rows)
		{
			if (!row.failed && (row.kind == KIND::CAMERA || row.kind == KIND::SCENE_PROFILE))
			{
				const auto [owner, inserted] = globalOwners.emplace(row.kind, session.key);

				if (!inserted && owner->second != session.key)
				{
					conflictingGlobals.insert(row.kind);
				}
			}
		}
	};

	inspectGlobals(m_ProductBundleSession);

	for (const auto& [id, session] : m_BossSessions)
	{
		inspectGlobals(session);
	}

	for (const auto& [id, session] : m_ChildBossSessions)
	{
		inspectGlobals(session);
	}

	if (!conflictingGlobals.empty())
	{
		m_strStatus = "Bundle global presentation owner conflict; overlapping Camera/Scene rows isolated.";
	}

	const auto choose = [&](const SESSION& session, bool product)
	{
		const PLAYING_ROW* localScene = nullptr;
		const PLAYING_ROW* localCamera = nullptr;
		string localOwner;
		string localCameraOwner;

		for (const auto& [id, row] : session.rows)
		{
			if (row.failed || (product && conflictingGlobals.contains(row.kind)))
			{
				continue;
			}

			if (row.kind == KIND::SCENE_PROFILE && (!localScene || row.startMs >= localScene->startMs))
			{
				localScene = &row;
				localOwner = session.key + ":" + id;
			}

			if (row.kind == KIND::CAMERA && (!localCamera || row.startMs >= localCamera->startMs))
			{
				localCamera = &row;
				localCameraOwner =
					session.key + ":" + id + ":" + std::to_string(product ? session.runEpoch : m_iPreviewGeneration);
			}
		}

		if (localScene)
		{
			scene = localScene;
			sceneOwner = std::move(localOwner);
		}

		if (localCamera)
		{
			camera = localCamera;
			cameraOwner = std::move(localCameraOwner);
			cameraPreview = !product;
		}
	};

	// 판단 1. 새 패턴의 카메라와 장면 선택이 이전 패턴에서 남은 연출보다 우선한다.
	for (const auto& tail : m_ProductTails)
	{
		choose(tail.playback, true);
	}

	// 연출이 겹치면 정해진 엔티티·ID 순서로 선택하고 미리보기의 선택을 마지막에 적용한다.
	for (const auto& [id, session] : m_BossSessions)
	{
		choose(session, true);
	}

	for (const auto& [id, session] : m_ChildBossSessions)
	{
		choose(session, true);
	}

	choose(m_ProductBundleSession, true);

	for (const auto& member : m_BundlePreviewMembers)
	{
		choose(member.session, false);
	}

	if (m_bPreviewPlaying)
	{
		choose(m_PreviewSession, false);
	}

	// 판단 2. 로컬 플레이어의 공포 연출은 서버가 종료를 복제할 때까지 장면을 점유한다.
	for (const auto& [id, stage] : m_ExternalStageEnvironments)
	{
		choose(stage.session, !stage.preview);
	}

	choose(m_FearSession, false);

	if (!scene)
	{
		Restore_Scene();
	}
	else if (m_strSceneOwner != sceneOwner || m_strSceneApplied != scene->assetId)
	{
		const string previous = m_Profiles.Get_ActiveProfileId();
		string status;

		if (m_Profiles.Activate_Profile(scene->assetId, status))
		{
			if (!m_bSceneUsed)
			{
				m_strScenePrevious = previous;
			}

			m_bSceneUsed = true;
			m_strSceneOwner = std::move(sceneOwner);
			m_strSceneApplied = scene->assetId;
		}
		else
		{
			m_strStatus = status;
		}
	}

	if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
	{
		const bool cameraEnabled = level->Is_CompositionCameraEnabled();

		if (camera && cameraEnabled)
		{
			if (level->Sample_CompositionCamera(
					camera->assetId,
					camera->lastAge,
					camera->cameraOffset,
					cameraOwner,
					camera->cameraDurationMs,
					cameraPreview))
			{
				m_bCameraUsed = true;
			}
			else
			{
				m_strStatus = "Camera shot unavailable or interrupted: " + camera->assetId;

				if (m_bCameraUsed)
				{
					level->Stop_CompositionCamera();
				}

				m_bCameraUsed = false;
			}
		}
		else if (m_bCameraUsed)
		{
			level->Stop_CompositionCamera(!cameraEnabled);
			m_bCameraUsed = false;
		}
	}
	else
	{
		m_bCameraUsed = false;
	}
}

void CKoukuSaydonPresentationPlayer::Update_FearPresentation(
	float dt, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	const auto stopFear = [this]()
	{
		Stop_Session(m_FearSession);
		m_FearSession.key.clear();
	};
	const auto localId = CNetworkManager::Get().Get_LocalEntityId();

	const auto player = std::find_if(
		players.begin(),
		players.end(),
		[&](const auto& view)
		{
			return view.Snapshot.iNetEntityId == localId;
		});
	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	if (!arena || !localId || player == players.end() || !player->Snapshot.iCurrentHp ||
		player->Snapshot.eAction != LostArk::Shared::PLAYER_ACTION_STATE::FEAR)
	{
		stopFear();
		m_strCompletedFearKey.clear();
		return;
	}

	const auto& snapshot = player->Snapshot;
	const auto key = "fear:" + snapshot.strFearPresentationId + ":" + std::to_string(snapshot.iActionStartTick);

	// 판단 1. 로컬 시계가 먼저 끝나면 종료 통지가 오는 동안 약간 이전
	// 시점의 서버 스냅샷으로 같은 공포를 재시작하지 않는다.
	if (m_strCompletedFearKey == key)
	{
		stopFear();
		return;
	}

	const auto rejectFear = [&](const string& reason)
	{
		stopFear();
		m_strCompletedFearKey = key;
		m_strStatus = reason;
	};
	const auto presentation = m_FearPresentations.find(snapshot.strFearPresentationId);

	// 판단 2. m_FearPresentations의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 rejectFear을 호출한다.
	if (presentation == m_FearPresentations.end())
	{
		rejectFear("Fear presentation unavailable: " + snapshot.strFearPresentationId);
		return;
	}

	float seconds = 0.f;

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			arena->Get_PresentationServerTick(),
			snapshot.iActionStartTick,
			30.f,
			seconds))
	{
		stopFear();
		return;
	}

	if (m_FearSession.key != key)
	{
		stopFear();
		m_FearSession.key = key;
	}

	const float clockMs = m_FearSession.lastClockMs < 0.f
							  ? seconds * 1000.f
							  : (std::max)(seconds * 1000.f, m_FearSession.lastClockMs + dt * 1000.f);
	const auto durationTicks = snapshot.iFearEndTick - snapshot.iActionStartTick;
	const float durationMs = (std::min)(float(presentation->second.durationMs), durationTicks * (1000.f / 30.f));

	if (clockMs >= durationMs)
	{
		stopFear();
		m_strCompletedFearKey = key;
		return;
	}

	// 판단 3. 선언된 캐릭터 조명을 쓸 수 있을 때 장면을 어둡게 한다. 표현
	// 준비 실패와 무관하게 FEAR의 실제 판정은 서버가 소유한다.
	for (const auto& resource : presentation->second.document.PresentationResources)
	{
		if (resource.eKind == KIND::SCENE_PROFILE && !m_Profiles.Has_Profile(resource.strAssetId))
		{
			rejectFear("Fear scene profile unavailable: " + resource.strAssetId);
			return;
		}

		if (resource.eKind != KIND::LIGHT)
		{
			continue;
		}

		const auto* light = m_pLightResources ? m_pLightResources->Find_RuntimeResource(resource.strAssetId) : nullptr;

		if (!light)
		{
			rejectFear("Fear character light unavailable: " + resource.strAssetId);
			return;
		}

		if (m_LightPlayerPivots.empty())
		{
			stopFear();
			return;
		}

		for (const auto& pivot : m_LightPlayerPivots)
		{
			LIGHT_DESC desc{};
			string reason;

			if (!CLightResourceCatalog::Try_BuildLightDesc(*light, pivot, 1.f, desc, reason))
			{
				rejectFear("Fear character light rejected: " + resource.strAssetId + "; " + reason);
				return;
			}
		}
	}

	float4x4_t pivot;

	XMStoreFloat4x4(&pivot, XMMatrixIdentity());
	Sample(m_FearSession, presentation->second.document, presentation->second.pattern, clockMs, false, pivot, nullptr);
}

bool CKoukuSaydonPresentationPlayer::Prepare_AdmittedRun(
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& run)
{
	// 판단 1. 실행 복제가 자산 사용 승인보다 먼저 도착할 수 있다. 승인 전에는
	// Product·Camera JSON을 읽거나 해당 실행의 준비 실패로 기록하지 않는다.
	if (!CLoading_BossKoukuSaydon::Matches_AdmittedRun(run.iPinnedSourceRevision, run.DraftRowsRevision, run.iRunEpoch))
	{
		m_strStatus = "Presentation draft hash/epoch is unavailable for the admitted run.";
		return false;
	}

	if (m_ProductRunPreparation.runEpoch && m_ProductRunPreparation.Matches(run))
	{
		if (!m_ProductRunPreparation.ready)
		{
			m_strStatus = m_ProductRunPreparation.failureStatus;
		}

		return m_ProductRunPreparation.ready;
	}

	// Engine::CProfilerScope prepareScope(CGameInstance::Get().Get_Profiler(), "Kouku.Product.RunPreparation");
	PRODUCT_RUN_PREPARATION requested;
	requested.runEpoch = run.iRunEpoch;
	requested.sourceRevision = run.iPinnedSourceRevision;
	requested.rowsRevision = run.DraftRowsRevision;
	m_ProductRunPreparation = requested;

	if (!m_bProductLoaded || run.DraftRowsRevision.Is_Valid() ||
		run.iPinnedSourceRevision != m_iProductSourceRevision || run.DraftRowsRevision != m_ProductDraftRowsRevision)
	{
		string status;

		if (!Reload_Product(status, run.iPinnedSourceRevision))
		{
			m_ProductRunPreparation.failureStatus = status;
			return false;
		}
	}

	// 판단 2. 제품 정의 읽기가 성공한 뒤 선택적인 카메라 재로딩을 한다. 실패한
	// 제품은 프레임마다 다시 파싱하지 않으며 기존 카메라를 보존한다.
	if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
	{
		string cameraStatus;

		if (!level->Reload_PublishedCameraShots(cameraStatus))
		{
			m_strStatus = cameraStatus;
		}
	}

	requested.ready = true;
	m_ProductRunPreparation = std::move(requested);

	return true;
}

// 이번 프레임에 조명이 따라갈 보스와 플레이어 모델의 기준 위치를 뷰에서 다시 수집한다.
void CKoukuSaydonPresentationPlayer::Rebuild_LightTargets(
	const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	m_LightPlayerPivots.clear();
	m_LightBossFollowers.clear();

	for (const auto& view : bosses)
	{
		if (!view.iOwnerBossNetEntityId || !view.Snapshot.iCurrentHp || view.pNpc.expired() ||
			view.strArchetypeId.empty())
		{
			continue;
		}

		const auto owner = std::find_if(
			bosses.begin(),
			bosses.end(),
			[&](const auto& candidate)
			{
				return candidate.Snapshot.iNetEntityId == view.iOwnerBossNetEntityId &&
					   !candidate.iOwnerBossNetEntityId && candidate.Snapshot.iCurrentHp && !candidate.pNpc.expired() &&
					   candidate.strArchetypeId == view.strArchetypeId;
			});

		if (owner != bosses.end())
		{
			m_LightBossFollowers[view.iOwnerBossNetEntityId].push_back({view.Snapshot.iNetEntityId, view.pNpc});
		}
	}

	// 판단 1. m_LightPlayerPivots에 넣을 값은 players의 각 항목에서 가져온다.
	for (const auto& view : players)
	{
		const auto character = view.pCharacter.lock();

		if (character && character->Get_Transform())
		{
			m_LightPlayerPivots.push_back(*character->Get_Transform()->Get_WorldMatrixPtr());
		}
	}
}

// 스냅샷에서 사라진 소유자의 카운터 잔상을 끄고, 현재 보스에 카운터 상태를 적용한다. 돌진 잔상은 이후 패턴 시각으로 결정한다.
void CKoukuSaydonPresentationPlayer::Update_BossAfterimages(const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses)
{
	// 판단 1. m_CounterAfterimageOwners에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 owner에 이어 받는다.
	for (auto owner = m_CounterAfterimageOwners.begin(); owner != m_CounterAfterimageOwners.end();)
	{
		const auto npc = owner->second.lock();
		const bool live = npc && std::any_of(
									 bosses.begin(),
									 bosses.end(),
									 [&](const auto& view)
									 {
										 return view.Snapshot.iNetEntityId == owner->first && view.pNpc.lock() == npc;
									 });

		if (live)
		{
			++owner;
			continue;
		}

		if (npc)
		{
			npc->Set_CounterAfterimageEnabled(false);
		}

		owner = m_CounterAfterimageOwners.erase(owner);
	}

	for (const auto& view : bosses)
	{
		// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto npc = view.pNpc.lock())
		{
			npc->Set_ChargeAfterimageEnabled(false);
			using FLAG = LostArk::Shared::BOSS_COMBAT_STATE_FLAG;
			const auto flags = view.Snapshot.BossCombat.iFlags;
			npc->Set_CounterAfterimageEnabled(
				view.Snapshot.iCurrentHp && view.Snapshot.hasBossCombatState &&
				LostArk::Shared::Has_BossCombatFlag(flags, FLAG::COUNTERABLE) &&
				!LostArk::Shared::Has_BossCombatFlag(flags, FLAG::GROGGY) &&
				!LostArk::Shared::Has_BossCombatFlag(flags, FLAG::GHOST_HIDDEN));
			m_CounterAfterimageOwners[view.Snapshot.iNetEntityId] = npc;
		}
	}
}

// 서버 실행의 revision을 먼저 확인한다. 실패하면 이후 카드와 미리보기 갱신도 건너뛰도록 Update에 false를 돌려준다.
bool CKoukuSaydonPresentationPlayer::Update_ProductSessions(
	float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto* run = arena ? &arena->Get_KoukuBundleState() : nullptr;
	using RUN_STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;
	const bool runLive = run && run->iRunEpoch &&
						 (run->eState == RUN_STATE::PENDING || run->eState == RUN_STATE::ACTIVE ||
						  run->eState == RUN_STATE::PATTERN_COMPLETED);
	const bool runPresentationLive = run && run->iRunEpoch && (runLive || run->eState == RUN_STATE::COMPLETED);

	if (runLive && !Prepare_AdmittedRun(*run))
	{
		return false;
	}

	// 판단 1. 서버가 승인한 원본 리비전·임시 행 리비전·실행 번호가 로더에 준비된 자료와 맞아야 재생한다.
	// 이전 실행의 자료를 현재 보스에 붙이는 일을 막는다.
	if (runPresentationLive && (!CLoading_BossKoukuSaydon::Matches_AdmittedRun(
									run->iPinnedSourceRevision,
									run->DraftRowsRevision,
									run->iRunEpoch) ||
								run->DraftRowsRevision != m_ProductDraftRowsRevision))
	{
		return false;
	}

	// 서버가 COMPLETED를 보낸 뒤에도 번들 공통 트랙은 자기 종료 시각까지 표시한다.
	if (runPresentationLive && !run->strBundleId.empty())
	{
		Update_ProductBundle(dt, *run, arena->Get_PresentationServerTick());
	}
	else
	{
		Retire_ProductBundleSession();
	}

	// Mario 입장이 점유한 보스는 부모 패턴에서 같은 표현을 중복 재생하지 않는다.
	const auto liveMarioEntries =
		Update_MarioEntrySessions(runLive ? run : nullptr, runLive ? arena->Get_PresentationServerTick() : 0u);

	Update_ParentBossSessions(dt, bosses, players, run, runLive, liveMarioEntries);
	Update_ChildBossSessions(dt, bosses, run, runLive);
	Update_ProductTails(dt, bosses);

	const auto ownerGone = [&](const auto& item)
	{
		return std::none_of(
			bosses.begin(),
			bosses.end(),
			[&](const auto& view)
			{
				return view.Snapshot.iNetEntityId == item.first;
			});
	};

	std::erase_if(m_CancelledBossSessionKeys, ownerGone);
	std::erase_if(m_CancelledChildSessionKeys, ownerGone);

	return true;
}

// 번들 공통 트랙은 공통 시작 tick으로 재생한다. 실행 키가 바뀌면 이전 번들의 잔여 효과를 넘기고 새 세션을 시작한다.
void CKoukuSaydonPresentationPlayer::Update_ProductBundle(
	float dt, const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& run, uint32_t presentationServerTick)
{
	const auto product = m_ProductBundles.find(run.strBundleId);
	float seconds = 0.f;

	if (product == m_ProductBundles.end() || run.iPinnedSourceRevision != m_iProductSourceRevision)
	{
		Stop_Session(m_ProductBundleSession);
		m_strStatus = "Replicated bundle Product/source revision is unavailable: " + run.strBundleId;
	}
	else if (
		CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			(std::max)(run.iServerTick, presentationServerTick),
			run.iCommonStartTick,
			30.f,
			seconds))
	{
		const auto key = "bundle-product:" + std::to_string(run.iRunEpoch) + ":" + run.strBundleId + ":" +
						 std::to_string(run.iCommonStartTick);

		// 판단 1. 같은 번들을 다시 시작해도 실행 번호나 시작 틱이 바뀌면 별도 재생이다.
		// 이전 세션을 정리한 뒤 새 시작 틱을 기준으로 공통 트랙을 샘플링한다.
		if (m_ProductBundleSession.key != key)
		{
			Retire_ProductBundleSession();
			m_ProductBundleSession.key = key;
			m_ProductBundleSession.runEpoch = run.iRunEpoch;
			m_ProductBundleSession.productPatternId = run.strBundleId;
			m_ProductBundleSession.patternStartTick = run.iCommonStartTick;
		}

		const float clock = m_ProductBundleSession.lastClockMs < 0.f
								? seconds * 1000.f
								: (std::max)(seconds * 1000.f, m_ProductBundleSession.lastClockMs + dt * 1000.f);
		float4x4_t pivot;

		XMStoreFloat4x4(&pivot, XMMatrixIdentity());

		if (clock < product->second.common.durationMs)
		{
			Sample(
				m_ProductBundleSession,
				product->second.common.document,
				product->second.common.pattern,
				clock,
				false,
				pivot,
				nullptr);
		}
		else
		{
			Stop_Session(m_ProductBundleSession);
			// 다음 서버 tick이 도착하기 전에 보간 시계가 끝날 수 있으므로 이 실행의 종료 시각을 유지한다.
			m_ProductBundleSession.lastClockMs = clock;
		}
	}
	else
	{
		Stop_Session(m_ProductBundleSession);
	}
}

// 서버가 유지하는 입장 장면을 샘플링하고 사라진 세션을 정리한다. 반환값은 현재 입장 표현이 점유한 보스 ID다.
set<uint32_t> CKoukuSaydonPresentationPlayer::Update_MarioEntrySessions(
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run, uint32_t presentationServerTick)
{
	set<uint32_t> liveMarioEntries;

	if (run && run->iPinnedSourceRevision == m_iProductSourceRevision)
	{
		for (const auto& member : run->Members)
		{
			// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
			if (member.strMarioEntryPatternId.empty())
			{
				continue;
			}

			const auto root = m_Product.find(member.strMarioEntryPatternId);

			// 판단 2. m_Product의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (root == m_Product.end())
			{
				continue;
			}

			float seconds = 0.f;

			if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
					(std::max)(run->iServerTick, presentationServerTick),
					member.iMarioEntryStartTick,
					30.f,
					seconds))
			{
				continue;
			}

			liveMarioEntries.insert(member.iBossNetEntityId);
			auto& session = m_MarioEntrySessions[member.iBossNetEntityId];
			const auto key = std::to_string(run->iRunEpoch) + ":" + member.strMemberId + ":" +
							 std::to_string(member.iMarioEntryStartTick);

			if (session.key != key)
			{
				Stop_Session(session);
				session.key = key;
			}

			session.runEpoch = run->iRunEpoch;
			session.memberId = member.strMemberId;

			const auto pivot = XMMatrixRotationY(XMConvertToRadians(member.fMarioEntryYawDegrees)) *
							   XMMatrixTranslation(member.fMarioEntryX, member.fMarioEntryY, member.fMarioEntryZ);
			float4x4_t storedPivot;

			XMStoreFloat4x4(&storedPivot, pivot);

			// 자식 애니메이션 동안 입장 장면은 마지막 시각에 머물고, 서버에서 입장 상태가 사라지면 해제한다.
			const float clock = (std::min)(seconds * 1000.f, float(member.iMarioEntryHoldMs));

			Sample(
				session,
				root->second.document,
				root->second.pattern,
				clock,
				seconds * 1000.f >= member.iMarioEntryHoldMs,
				storedPivot,
				nullptr);
		}
	}

	// 판단 3. m_MarioEntrySessions에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_MarioEntrySessions.begin(); it != m_MarioEntrySessions.end();)
	{
		if (liveMarioEntries.contains(it->first))
		{
			++it;
		}
		else
		{
			Stop_Session(it->second);
			it = m_MarioEntrySessions.erase(it);
		}
	}

	return liveMarioEntries;
}

// 부모 패턴은 현재 표적과 보스 몸체를 사용한다. 취소된 키는 살아 있는 보스로 기록한 뒤 샘플링만 건너뛴다.
void CKoukuSaydonPresentationPlayer::Update_ParentBossSessions(
	float dt,
	const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
	const vector<KOUKU_CARD_PRESENTATION_VIEW>& players,
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run,
	bool runLive,
	const set<uint32_t>& liveMarioEntries)
{
	using RUN_STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;
	set<uint32_t> liveBosses;

	// 판단 1. bosses에서 id에 대응하는 항목을 찾기 위해 view를 하나씩 대조한다.
	for (const auto& view : bosses)
	{
		if (run && run->iRunEpoch && run->eState == RUN_STATE::ABORTED)
		{
			continue;
		}

		// 판단 1-1. 이번 순회의 리비전 기준은 m_iProductSourceRevision이다. run->iPinnedSourceRevision 값이 다르면 이 항목을 건너뛴다.
		if (runLive && run->iPinnedSourceRevision != m_iProductSourceRevision)
		{
			continue;
		}

		const auto npc = view.pNpc.lock();
		const auto product = m_Product.find(view.Snapshot.strPatternId);

		if (m_bProductLoaded && !view.Snapshot.strPatternId.empty() && product == m_Product.end() &&
			m_MissingProductPatterns.insert(view.Snapshot.strPatternId).second)
		{
			m_strStatus = "Snapshot pattern has no Product presentation: " + view.Snapshot.strPatternId;
			OutputDebugStringA(("[KoukuSaydonPresentationPlayer] " + m_strStatus + "\n").c_str());
		}

		// 판단 1-2. npc의 멤버 Try_GetAnimationModelTarget에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!npc || !npc->Get_Transform() || product == m_Product.end() || !view.Snapshot.iCurrentHp)
		{
			continue;
		}

		float seconds = 0.f;

		if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				view.iServerTick,
				view.Snapshot.iPatternStartTick,
				30.f,
				seconds))
		{
			continue;
		}

		const auto id = view.Snapshot.iNetEntityId;

		// 판단 1-3. run->Members의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (liveMarioEntries.contains(id) && std::any_of(
												 run->Members.begin(),
												 run->Members.end(),
												 [&](const auto& member)
												 {
													 return member.iBossNetEntityId == id &&
															member.strMarioEntryPatternId == view.Snapshot.strPatternId;
												 }))
		{
			continue;
		}

		const LostArk::Shared::KOUKUSAYDON_BUNDLE_MEMBER_STATE* owner = nullptr;

		// 판단 1-4. std::to_string도 view를 사용하므로 먼저 Resolve_ProductMember의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Resolve_ProductMember(run, view, owner))
		{
			continue;
		}

		liveBosses.insert(id);
		SESSION& session = m_BossSessions[id];
		const string key = std::to_string(id) + ":" + view.Snapshot.strPatternId + ":" +
						   std::to_string(view.Snapshot.iPatternSequence) + ":" +
						   std::to_string(view.Snapshot.iPatternStartTick);

		if (session.runEpoch && (!run || session.runEpoch != run->iRunEpoch))
		{
			Retire_ProductSession(session, bosses);
		}

		// 판단 1-5. cancelled와 m_CancelledBossSessionKeys.end가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (const auto cancelled = m_CancelledBossSessionKeys.find(id);
			cancelled != m_CancelledBossSessionKeys.end() && cancelled->second == key)
		{
			continue;
		}

		if (session.key != key)
		{
			Retire_ProductSession(session, bosses);
			session.key = key;
			session.productPatternId = view.Snapshot.strPatternId;
			session.bossEntityId = id;
			session.patternSequence = view.Snapshot.iPatternSequence;
			session.patternStartTick = view.Snapshot.iPatternStartTick;

			if (owner)
			{
				session.runEpoch = run->iRunEpoch;
				session.memberId = owner->strMemberId;
			}
		}

		session.presentationTarget.reset();

		const auto target = std::find_if(
			players.begin(),
			players.end(),
			[&](const auto& player)
			{
				return player.Snapshot.iNetEntityId == view.Snapshot.iPatternTargetNetEntityId &&
					   player.Snapshot.iCurrentHp &&
					   player.Snapshot.eAction != LostArk::Shared::PLAYER_ACTION_STATE::DEAD;
			});

		// 판단 1-6. target가 players의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (target != players.end())
		{
			session.presentationTarget =
				float3_t{target->Snapshot.fPositionX, target->Snapshot.fPositionY, target->Snapshot.fPositionZ};
		}

		// 스냅샷 사이에도 시계를 앞으로 진행시켜 이미 시작한 효과를 다시 재생하지 않는다.
		const float clock = session.lastClockMs < 0.f ? seconds * 1000.f
													  : (std::max)(seconds * 1000.f, session.lastClockMs + dt * 1000.f);
		ANIMATION_MODEL_TARGET_VIEW weaponView;
		const bool hasWeapon = npc->Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weaponView);
		bool backstepAfterimage = false;
		CSkeletalAfterimage::SETTINGS afterimageSettings;
		const bool chargeAfterimage = Charge_AfterimageActive(
			product->second.pattern,
			clock,
			backstepAfterimage,
			afterimageSettings,
			session.lastClockMs,
			npc->Is_CounterAfterimageEnabled());

		npc->Set_ChargeAfterimageEnabled(chargeAfterimage, backstepAfterimage, -1.f, &afterimageSettings);
		Sample(
			session,
			product->second.document,
			product->second.pattern,
			(std::min)(clock, float(product->second.durationMs)),
			false,
			*npc->Get_Transform()->Get_WorldMatrixPtr(),
			npc->Get_Model(),
			hasWeapon ? &weaponView : nullptr);
	}

	// 판단 2. m_BossSessions에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 session에 이어 받는다.
	for (auto session = m_BossSessions.begin(); session != m_BossSessions.end();)
	{
		if (liveBosses.contains(session->first))
		{
			++session;
			continue;
		}

		Retire_ProductSession(session->second, bosses);
		session = m_BossSessions.erase(session);
	}
}

// 자식 패턴은 같은 몸체를 빌리되 별도 시작 tick과 세션을 사용한다. 부모가 켠 잔상을 자식이 끄지 않는다.
void CKoukuSaydonPresentationPlayer::Update_ChildBossSessions(
	float dt,
	const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run,
	bool runLive)
{
	using RUN_STATE = LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;
	set<uint32_t> liveChildren;

	for (const auto& view : bosses)
	{
		if (run && run->iRunEpoch && run->eState == RUN_STATE::ABORTED)
		{
			continue;
		}

		// 판단 1. 이번 순회의 리비전 기준은 m_iProductSourceRevision이다. run->iPinnedSourceRevision 값이 다르면 이 항목을 건너뛴다.
		if (runLive && run->iPinnedSourceRevision != m_iProductSourceRevision)
		{
			continue;
		}

		if (view.Snapshot.strPresentationPatternId.empty() || !view.Snapshot.iCurrentHp)
		{
			continue;
		}

		const auto npc = view.pNpc.lock();
		const auto child = m_Product.find(view.Snapshot.strPresentationPatternId);

		if (m_bProductLoaded && child == m_Product.end() &&
			m_MissingProductPatterns.insert(view.Snapshot.strPresentationPatternId).second)
		{
			m_strStatus =
				"Snapshot child pattern has no Product presentation: " + view.Snapshot.strPresentationPatternId;
			OutputDebugStringA(("[KoukuSaydonPresentationPlayer] " + m_strStatus + "\n").c_str());
		}

		// 판단 2. npc의 멤버 Try_GetAnimationModelTarget에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!npc || !npc->Get_Transform() || child == m_Product.end())
		{
			continue;
		}

		float seconds = 0.f;

		if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				view.iServerTick,
				view.Snapshot.iPresentationPatternStartTick,
				30.f,
				seconds))
		{
			continue;
		}

		const auto id = view.Snapshot.iNetEntityId;
		const LostArk::Shared::KOUKUSAYDON_BUNDLE_MEMBER_STATE* owner = nullptr;

		// 판단 3. std::to_string도 view를 사용하므로 먼저 Resolve_ProductMember의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Resolve_ProductMember(run, view, owner))
		{
			continue;
		}

		liveChildren.insert(id);
		SESSION& session = m_ChildBossSessions[id];
		const auto key = std::to_string(id) + ":child:" + view.Snapshot.strPresentationPatternId + ":" +
						 std::to_string(view.Snapshot.iPatternSequence) + ":" +
						 std::to_string(view.Snapshot.iPresentationPatternStartTick);

		if (session.runEpoch && (!run || session.runEpoch != run->iRunEpoch))
		{
			Retire_ProductSession(session, bosses);
		}

		// 판단 4. cancelled와 m_CancelledChildSessionKeys.end가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (const auto cancelled = m_CancelledChildSessionKeys.find(id);
			cancelled != m_CancelledChildSessionKeys.end() && cancelled->second == key)
		{
			continue;
		}

		if (session.key != key)
		{
			Retire_ProductSession(session, bosses);
			session.key = key;
			session.productPatternId = view.Snapshot.strPresentationPatternId;
			session.bossEntityId = id;
			session.patternSequence = view.Snapshot.iPatternSequence;
			session.patternStartTick = view.Snapshot.iPresentationPatternStartTick;

			if (owner)
			{
				session.runEpoch = run->iRunEpoch;
				session.memberId = owner->strMemberId;
			}
		}

		const float clock = session.lastClockMs < 0.f ? seconds * 1000.f
													  : (std::max)(seconds * 1000.f, session.lastClockMs + dt * 1000.f);
		ANIMATION_MODEL_TARGET_VIEW weaponView;
		const bool hasWeapon = npc->Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weaponView);
		bool backstepAfterimage = false;
		CSkeletalAfterimage::SETTINGS afterimageSettings;

		if (Charge_AfterimageActive(
				child->second.pattern,
				clock,
				backstepAfterimage,
				afterimageSettings,
				session.lastClockMs,
				npc->Is_CounterAfterimageEnabled()))
		{
			npc->Set_ChargeAfterimageEnabled(true, backstepAfterimage, -1.f, &afterimageSettings);
		}

		Sample(
			session,
			child->second.document,
			child->second.pattern,
			(std::min)(clock, float(child->second.durationMs)),
			false,
			*npc->Get_Transform()->Get_WorldMatrixPtr(),
			npc->Get_Model(),
			hasWeapon ? &weaponView : nullptr);
	}

	// 판단 5. m_ChildBossSessions에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 session에 이어 받는다.
	for (auto session = m_ChildBossSessions.begin(); session != m_ChildBossSessions.end();)
	{
		if (liveChildren.contains(session->first))
		{
			++session;
			continue;
		}

		Retire_ProductSession(session->second, bosses);
		session = m_ChildBossSessions.erase(session);
	}
}

// 플레이어 카드가 바뀌면 표시 효과를 교체하고 머리 위치를 따라간다. 더 이상 보이지 않는 카드의 핸들도 여기서 정리한다.
void CKoukuSaydonPresentationPlayer::Update_PlayerCards(const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	set<uint32_t> liveCards;

	for (const auto& view : players)
	{
		const auto character = view.pCharacter.lock();
		const string asset = Card_Asset(view.Snapshot);

		// 판단 1. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!character || !character->Get_Transform() || asset.empty())
		{
			continue;
		}

		const auto id = view.Snapshot.iNetEntityId;
		liveCards.insert(id);
		CARD& card = m_Cards[id];

		if (card.assetId != asset)
		{
			if (card.handle)
			{
				CEffectV2Runtime::Stop_Group(card.handle);
			}

			card = {};
			card.assetId = asset;
			shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> effects;

			if (Ensure_EffectResource("GROUP", asset, effects))
			{
				if (const auto* source = effects->Find_Group(asset))
				{
					EFFECT_V2_GROUP group = *source;
					group.iDurationMs = 0u;

					for (auto& child : group.Children)
					{
						child.vOffset.z = 0.f;
						child.LocalTransform.vTranslation.z = 0.f;
					}

					EFFECT_V2_GROUP_PLAYBACK_DESC playback;

					XMStoreFloat4x4(&playback.PivotWorld, XMMatrixIdentity());
					playback.fDurationSeconds = 0.f;
					playback.bProductOwned = true;
					card.handle = CEffectV2Runtime::Play_Group(group, effects, playback, m_Device, m_Context);
				}

				if (!card.handle)
				{
					m_strStatus = "Assigned card effect unavailable: " + asset;
				}
			}
		}

		if (card.handle)
		{
			const matrix_t world = XMLoadFloat4x4(character->Get_Transform()->Get_WorldMatrixPtr());
			vector_t position = world.r[3];
			const auto body = character->Get_BodyModel();

			if (body && body->Has_Bone("bip001-head"))
			{
				position = (body->Get_BoneMatrix("bip001-head") * world).r[3];
				position = XMVectorSetY(position, XMVectorGetY(position) + 0.65f - 2.f);
			}

			// 카드 효과의 두 leaf가 높이 2m를 더하므로 위치만 넘겨 빌보드를 수직으로 유지한다.
			float4x4_t pivot;

			XMStoreFloat4x4(&pivot, XMMatrixTranslationFromVector(position));
			CEffectV2Runtime::Set_GroupPivot(card.handle, pivot);
			string failure;

			if (CEffectV2Runtime::Consume_GroupFailure(card.handle, failure))
			{
				CEffectV2Runtime::Stop_Group(card.handle);
				card.handle = 0;
				m_strStatus = std::move(failure);
			}
		}
	}

	// 판단 2. m_Cards에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 card에 이어 받는다.
	for (auto card = m_Cards.begin(); card != m_Cards.end();)
	{
		if (liveCards.contains(card->first))
		{
			++card;
			continue;
		}

		if (card->second.handle)
		{
			CEffectV2Runtime::Stop_Group(card->second.handle);
		}

		card = m_Cards.erase(card);
	}
}

// 로컬 미리보기가 소유한 시계만 진행한다. 준비·일시 정지·외부 시계·종료 상태를 구분하고 Update가 마지막에 공유 표현을 갱신한다.
void CKoukuSaydonPresentationPlayer::Update_PreviewClock(float dt)
{
	if (!m_bPreviewPlaying || !m_bOwnPreviewClock || !m_bPreviewPivotReady)
	{
		return;
	}

	// 판단 1. Preview 시작 직후의 dt에는 WORLD 준비 시간이 섞인다. 준비 완료 뒤 첫 Update는 시계만 활성화한다.
	if (!Prepare_PreviewEffects())
	{
		m_bPreviewClockAwaitingFirstUpdate = true;
		return;
	}

	const bool advanceClock = !m_bPreviewClockAwaitingFirstUpdate;

	m_bPreviewClockAwaitingFirstUpdate = false;

	const bool localPlayback = !m_bServerSequenceClock && !m_bPreviewPaused && !m_bModelReferencePreview;

	if (advanceClock && localPlayback && !m_bPreviewCaptureClockHeld)
	{
		m_fPreviewClockMs += double(dt) * 1000.0;
	}

	if (localPlayback && m_fPreviewClockMs >= m_iPreviewDurationMs)
	{
		if (m_bColliderResourcePreview)
		{
			m_fPreviewClockMs = m_iPreviewDurationMs - 1u;
			Pause_Preview(true);
		}
		else
		{
			// MainApp이 같은 프레임의 Pause/Seek/Stop을 처리할 때까지 완료 시각과 빌린 배우를 유지한다.
			m_fPreviewClockMs = m_iPreviewDurationMs;
			m_strCompletedPreviewPatternId = Preview_IsBundle() ? m_PreviewBundleId : m_PreviewPattern.strPatternId;
		}
	}

	// 판단 2. 번들은 멤버별 WORLD를 효과보다 먼저 샘플링한다. 단일 패턴은 MainApp이 이 순서를 맡는다.
	if (Preview_IsBundle() && !m_bServerSequenceClock && m_strCompletedPreviewPatternId.empty())
	{
		Sample_BundlePreview();
	}
}

bool CKoukuSaydonPresentationPlayer::Begin_Preview(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	bool ownClock,
	uint32_t clockMs,
	bool paused,
	string& status)
{
	string soundStatus;
	CSoundCueCatalog::Load_ClassSnapshot("KoukuSaydon", m_SoundEventVariants, soundStatus);

	const auto duration = Pattern_Duration(pattern);

	if (!pattern.strLoadError.empty() || !duration)
	{
		status = "Presentation preview needs a valid finite pattern.";
		return false;
	}

	for (const auto& box : pattern.PresentationOccurrences)
	{
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&box](const auto& value)
			{
				return value.strResourceId == box.strResourceId;
			});

		// 판단 1. document.PresentationResources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (resource == document.PresentationResources.end())
		{
			status = "Preview names an unknown presentation resource: " + box.strResourceId;
			return false;
		}

		// 판단 2. std::find_if도 document를 사용하므로 먼저 Validate_EffectAnchor의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (resource->eKind == KIND::EFFECT && !Validate_EffectAnchor(document, pattern, box, status))
		{
			return false;
		}
	}

	if (pattern.strPatternId == "preview.kouku.resource" && pattern.WorldOccurrences.empty() &&
		pattern.PresentationOccurrences.size() == 1u)
	{
		const auto& box = pattern.PresentationOccurrences.front();
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&](const auto& value)
			{
				return value.strResourceId == box.strResourceId;
			});

		if (resource->eKind == KIND::EFFECT &&
			(resource->strResourceKind == "V1_EFFECT" || resource->strResourceKind == "V1_ELEMENT"))
		{
			// 리소스 자체의 애니메이션 원점을 쓰기 위해 저장된
			// 배우를 기존 단일 멤버 모델·표현 경로로 준비한다.
			const auto effect = CEffectCatalog::Find(resource->strAssetId);

			// 판단 3. effect의 멤버 SourceModelPreview에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!effect)
			{
				status = CEffectCatalog::Get_Status();
				return false;
			}

			if (effect->SourceModelPreview)
			{
				CEffectCompositionModelPreview source;

				if (!source.Select_SourceEffect(*effect))
				{
					status = source.Status();
					return false;
				}

				auto stagedDocument = document;
				auto sourcePattern = source.Get_Document().Patterns.front();
				sourcePattern.strPatternId = pattern.strPatternId + ".actor";
				sourcePattern.PresentationOccurrences = pattern.PresentationOccurrences;
				// Effect의 재생 창이 수명을 결정한다. 입자가 남는 동안 같은
				// CModel 샘플러로 원본 애니메이션의 마지막 자세를 유지한다.
				sourcePattern.iDurationMs = duration;
				sourcePattern.Stages.front().iDurationMs = duration;
				auto& animations = sourcePattern.Stages.front().AnimationOccurrences;
				std::erase_if(
					animations,
					[&](const auto& animation)
					{
						return animation.iStartOffsetMs >= duration;
					});

				for (auto& animation : animations)
				{
					animation.iPoseStartMs = animation.iStartOffsetMs;
					animation.iPlayMs = (std::min)(animation.iPlayMs, duration - animation.iStartOffsetMs);
				}

				const auto sourceId = sourcePattern.strPatternId;
				const auto gateId = sourcePattern.strGateId;
				stagedDocument.Patterns.push_back(std::move(sourcePattern));
				KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
				bundle.strBundleId = pattern.strPatternId;
				bundle.strGateId = gateId;
				bundle.Members.push_back({pattern.strPatternId + ".member", sourceId, 0u});
				stagedDocument.Bundles.push_back(std::move(bundle));

				if (!Begin_BundlePreview(stagedDocument, pattern.strPatternId, clockMs, paused, status))
				{
					return false;
				}

				status = m_strStatus = "Effect Resource source model and animation ready: " + resource->strAssetId;
				return true;
			}
		}

		const bool bossLight = resource->eKind == KIND::LIGHT && box.Anchor.strAnchorKind == "BOSS";

		if (bossLight && (pattern.strActorProfileId.empty() || pattern.strGateId.empty() ||
						  pattern.strTargetBossPlacementId.empty()))
		{
			status = "Boss Light Preview requires a selected Pattern with an exact Gate and boss target.";
			return false;
		}

		if ((resource->eKind == KIND::EFFECT || bossLight) && !pattern.strActorProfileId.empty() &&
			!pattern.strGateId.empty() && !pattern.strTargetBossPlacementId.empty())
		{
			// 원본 애니메이션 정보가 없는 리소스는 선택된 보스 배우와
			// 기존 대기 자세를 재사용한다. 별도 클립을 만들지 않는다.
			auto stagedDocument = document;
			auto sourcePattern = pattern;
			sourcePattern.strPatternId = pattern.strPatternId + ".actor";
			sourcePattern.iDurationMs = duration;

			const auto sourceId = sourcePattern.strPatternId;
			stagedDocument.Patterns.push_back(std::move(sourcePattern));
			KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
			bundle.strBundleId = pattern.strPatternId;
			bundle.strGateId = pattern.strGateId;
			bundle.Members.push_back({pattern.strPatternId + ".member", sourceId, 0u});
			stagedDocument.Bundles.push_back(std::move(bundle));

			if (!Begin_BundlePreview(stagedDocument, pattern.strPatternId, clockMs, paused, status))
			{
				return false;
			}

			status = m_strStatus = "Resource selected boss ready: " + resource->strAssetId + " | " + pattern.strGateId +
								   " | " + pattern.strTargetBossPlacementId;
			return true;
		}
	}

	// 요청 문서와 패턴을 사본에서 먼저 준비한다. 준비가 거절되면 현재 미리보기 세션은 계속 재생한다.
	auto stagedDocument = document;
	auto stagedPattern = pattern;

	Stop_Preview();
	m_PreviewDocument = std::move(stagedDocument);
	m_PreviewPattern = std::move(stagedPattern);
	m_PreviewSession.key = "preview:" + pattern.strPatternId;
	m_iPreviewDurationMs = duration;
	m_fPreviewClockMs = (std::min)(clockMs, duration);
	m_bOwnPreviewClock = ownClock;
	m_bPreviewClockAwaitingFirstUpdate = ownClock;
	m_bPreviewPlaying = true;
	m_bPreviewPaused = paused;
	m_bColliderResourcePreview =
		pattern.strPatternId == "preview.kouku.resource" && pattern.PresentationOccurrences.size() == 1u &&
		std::any_of(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&pattern](const auto& resource)
			{
				return resource.eKind == KIND::COLLIDER &&
					   resource.strResourceId == pattern.PresentationOccurrences.front().strResourceId;
			});
	m_EffectResources.clear();
	m_EffectResourceFailures.clear();
	status = "Presentation preview ready: " + pattern.strPatternId;
	m_strStatus = status;

	return true;
}

// 번들 멤버별로 원본 배우에 걸었던 미리보기 숨김을 해제하고 세션에 연결된 객체를 정리한다.
void CKoukuSaydonPresentationPlayer::Release_BundlePreviewMembers(vector<BUNDLE_PREVIEW_MEMBER>& members)
{
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	for (auto& member : members)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto source = member.suppressedSourceActor.lock())
		{
			source->Release_CompositionPreviewSuppression();
		}

		member.suppressedSourceActor.reset();

		if (member.actor)
		{
			member.actor->Set_CounterAfterimageEnabled(false);
			member.actor->Set_ChargeAfterimageEnabled(false);
			member.actor->Reset_AfterimageHistory();
		}

		if (member.rootMotion)
		{
			member.rootMotion.reset();

			if (member.actor)
			{
				(void)member.actor->Apply_NetworkState(member.initialPosition, member.initialYawDegrees);
			}
		}
		else if (member.actor && member.actor->Get_Model())
		{
			(void)member.actor->Get_Model()->Set_RootMotionVerticalScale(1.f);
		}

		Stop_Session(member.session);

		if (level)
		{
			const auto targets = level->Get_CompositionWorldTargets();

			for (auto& [id, player] : member.session.previewWorlds)
			{
				player->Stop_All(targets, true);
			}

			level->Release_CompositionPreviewActor(member.actor);
		}
		else if (member.actor)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				ETOUI(LEVEL::KOUKUSAYDON_ARENA),
				L"Layer_KoukuCompositionPreview",
				member.actor);
		}
	}

	members.clear();
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Prepare_CloneSplitPreview
// 미리보기 대상이 바뀌는 경로를 추적하기 위한 상태를 추가한다.
void CKoukuSaydonPresentationPlayer::Append_PreviewTargetTracking(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& source,
	BUNDLE_PREVIEW_MEMBER& member,
	const uint32_t offsetTicks,
	const string& prefix)
{
	// 판단 1. member.targetTracking에 넣을 값은 source.LogicOccurrences의 각 항목에서 가져온다.
	for (const auto& box : source.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		const auto definition = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& logic)
			{
				return logic.strLogicId == box.strLogicId;
			});

		// 판단 1-1. document.Logics의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (definition == document.Logics.end())
		{
			continue;
		}

		const bool nearest = definition->strLogicType == "TRIGGER" && definition->strTriggerKind == "BOSS_TRACK_TARGET";
		const bool track = definition->strJudgementKind == "BOSS_TRACK_TARGET";
		const bool showtime = definition->strJudgementKind == "SHOWTIME_PLAYER_TARGETS" &&
							  (definition->Tracking.strFixedSelectionGroupId.empty() ||
							   !definition->Tracking.strTrackingPresentationOccurrenceId.empty());

		if (!nearest && !track && !showtime)
		{
			continue;
		}

		auto& window = member.targetTracking.emplace_back();
		window.occurrenceId = prefix + box.strOccurrenceId;
		window.startMs = box.iStartMs;
		window.durationMs = nearest ? 34u : box.iDurationMs;
		window.clockOffsetTicks = offsetTicks;
		window.nearestOnce = nearest;
		window.immediate = nearest || showtime;

		if (track)
		{
			window.followSpeedScale = definition->Tracking.fFollowSpeedScale;
		}
	}
}

bool CKoukuSaydonPresentationPlayer::Prepare_CloneSplitPreview(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, vector<BUNDLE_PREVIEW_MEMBER>& members, string& status)
{
	auto* level = CLevel_KoukuSaydonArena::Get_Active();
	vector<BUNDLE_PREVIEW_MEMBER> clones;
	const auto fail = [&](const string& reason)
	{
		Release_BundlePreviewMembers(clones);
		status = reason;
		return false;
	};
	const auto flatten = [](const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
	{
		vector<KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE> rows;
		uint32_t start = 0u;

		// 판단 1. rows에 넣을 값은 pattern.Stages의 각 항목에서 가져온다.
		for (const auto& stage : pattern.Stages)
		{
			// 판단 1-1. rows에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
			for (auto row : stage.AnimationOccurrences)
			{
				const auto first = std::min_element(
					stage.AnimationOccurrences.begin(),
					stage.AnimationOccurrences.end(),
					[](const auto& a, const auto& b)
					{
						return a.iStartOffsetMs < b.iStartOffsetMs;
					});

				// 판단 1-1-1. local Parent의 clone 뒤 idle은 계산된 pose 경계를 보존해 앞 clone을 덮지 않는다.
				if (row.iPoseStartMs == UINT32_MAX)
				{
					row.iPoseStartMs =
						start + (row.strOccurrenceId == first->strOccurrenceId ? 0u : row.iStartOffsetMs);
				}

				row.iStartOffsetMs += start;
				rows.push_back(std::move(row));
			}

			start += stage.iDurationMs;
		}

		std::stable_sort(
			rows.begin(),
			rows.end(),
			[](const auto& a, const auto& b)
			{
				return a.iStartOffsetMs != b.iStartOffsetMs ? a.iStartOffsetMs < b.iStartOffsetMs
															: a.strOccurrenceId < b.strOccurrenceId;
			});
		return rows;
	};
	const auto findPattern = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_PATTERN*
	{
		const auto found = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& pattern)
			{
				return pattern.strPatternId == id;
			});

		return found == document.Patterns.end() ? nullptr : &*found;
	};
	const auto prepareClone = [&](const KOUKU_SAYDON_COMPOSITION_PATTERN& source,
								  const string& id,
								  uint32_t startTicks,
								  uint32_t duration,
								  const float3_t& position,
								  float yaw)
	{
		clones.emplace_back();
		auto& clone = clones.back();
		clone.memberId = id;
		clone.offsetTicks = startTicks;
		clone.durationMs = duration;
		clone.pattern = source;
		clone.facingStages = source.Stages;
		clone.finiteActorLifetime = true;
		clone.session.key = "summon-preview:" + id;
		clone.spatialLogicPreview = std::any_of(
			source.LogicOccurrences.begin(),
			source.LogicOccurrences.end(),
			[](const auto& box)
			{
				return box.bEnabled;
			});
		clone.animations = flatten(source);
		Append_PreviewTargetTracking(document, source, clone);

		if (!level || !duration || clone.animations.empty() ||
			!level->Create_CompositionPreviewActor(source, clone.actor, status))
		{
			return false;
		}

		clone.actor->Set_PresentationVisible(false);

		if (!clone.actor->Apply_NetworkState(position, yaw))
		{
			return false;
		}

		clone.initialPosition = position;
		clone.initialYawDegrees = yaw;
		clone.arenaCenterPosition = position;

		const auto model = clone.actor->Get_Model();
		clone.initialAnimation = model->Get_CurrentAnimIndex();
		float ignored = 0.f;
		model->Get_AnimationProgress(clone.initialAnimation, clone.initialTicks, ignored);
		clone.rootMotion = std::make_unique<CKoukuSaydonPreviewRootMotion>();
		return clone.rootMotion->Prepare(
				   model,
				   clone.animations,
				   float(source.fAnimationRootVerticalScale),
				   status,
				   float(source.fAnimationRootHorizontalScale)) &&
			   clone.rootMotion->Prepare_Airborne(document, source, status) && clone.rootMotion->Begin_Suppression();
	};

	for (auto& member : members)
	{
		const auto authoredPattern = member.pattern;
		vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW> splitBoxes;

		if (!CKoukuSaydonCompositionDocument::Try_ResolveCrossDirectionWindows(
				document,
				authoredPattern,
				splitBoxes,
				status))
		{
			return fail(status);
		}

		for (const auto& box : splitBoxes)
		{
			if (box.DirectionPatternIds.size() != 4u || !box.iDurationMs)
			{
				return fail("Cross-direction preview needs four Patterns and a finite duration.");
			}

			CWorldGameplayDocument world;

			if (!world.Load(
					CProjectDataRoot::Resolve(
						std::filesystem::path("Worlds") / document.strAreaId / "Gameplay.world.json"),
					document.strAreaId,
					status))
			{
				return fail(status);
			}

			const auto* spawn = world.Find(member.pattern.strTargetBossPlacementId);

			if (!spawn || !Sample_BundlePreviewFacing(member, box.iStartMs))
			{
				return fail("Cross-direction preview cannot resolve its boss spawn or starting transform.");
			}

			const auto root = *member.actor->Get_Transform()->Get_WorldMatrixPtr();
			const float3_t position{root._41, root._42, root._43};
			const float yaw = XMConvertToDegrees(std::atan2(root._31, root._33));
			array<const KOUKU_SAYDON_COMPOSITION_PATTERN*, 4u> candidates{};
			array<uint32_t, 4u> cutoffs{};
			size_t selected = 0u;
			double bestDistance = (numeric_limits<double>::max)();

			for (size_t i = 0u; i < candidates.size(); ++i)
			{
				const auto* candidate = findPattern(box.DirectionPatternIds[i]);

				if (!candidate || candidate->strTargetBossPlacementId != member.pattern.strTargetBossPlacementId)
				{
					return fail("Cross-direction preview names an unavailable boss Pattern.");
				}

				bool cutoffFound = false;

				for (const auto& stage : candidate->Stages)
				{
					cutoffs[i] += stage.iDurationMs;

					if (stage.strStageId == box.strCloneEndStageId)
					{
						cutoffFound = true;
						break;
					}
				}

				if (!cutoffFound || Pattern_Duration(*candidate) > box.iDurationMs)
				{
					return fail("Cross-direction preview has an invalid cutoff or child duration.");
				}

				const auto rows = flatten(*candidate);
				CKoukuSaydonPreviewRootMotion motion;
				float3_t endpoint;
				const vector<float> yaws(rows.size(), yaw);

				if (!motion.Prepare(
						member.actor->Get_Model(),
						rows,
						float(candidate->fAnimationRootVerticalScale),
						status,
						float(candidate->fAnimationRootHorizontalScale)) ||
					!motion.Sample_Displacement(cutoffs[i], yaws, endpoint))
				{
					return fail(status);
				}

				const double dx = position.x + endpoint.x - spawn->position.x;
				const double dz = position.z + endpoint.z - spawn->position.z;
				const double distance = dx * dx + dz * dz;

				if (distance < bestDistance - 0.00001)
				{
					selected = i;
					bestDistance = distance;
				}

				candidates[i] = candidate;
			}

			if (!box.strRealPatternId.empty())
			{
				const auto fixed =
					std::find(box.DirectionPatternIds.begin(), box.DirectionPatternIds.end(), box.strRealPatternId);

				if (fixed == box.DirectionPatternIds.end())
				{
					return fail("Cross-direction real Pattern is not a candidate.");
				}

				selected = static_cast<size_t>(fixed - box.DirectionPatternIds.begin());
			}

			const uint32_t startTicks = (uint64_t(box.iStartMs) * 30u + 999u) / 1000u;

			for (size_t i = 0u; i < candidates.size(); ++i)
			{
				if (i == selected)
				{
					continue;
				}

				auto fake = *candidates[i];
				fake.PresentationOccurrences.clear();

				if (!prepareClone(
						fake,
						member.memberId + ":" + box.strOccurrenceId + ":" + std::to_string(i),
						member.offsetTicks + startTicks,
						cutoffs[i],
						position,
						yaw))
				{
					return fail(status);
				}
			}

			const auto prefix = box.strOccurrenceId + ".selected.";

			Append_PreviewTargetTracking(document, *candidates[selected], member, startTicks, prefix);
			uint32_t childStageStart = box.iStartMs;

			for (auto stage : candidates[selected]->Stages)
			{
				stage.strStageId = prefix + stage.strStageId;
				member.selectedFacingStages.emplace_back(childStageStart, std::move(stage));
				childStageStart += member.selectedFacingStages.back().second.iDurationMs;
			}

			member.spatialLogicPreview |= !member.targetTracking.empty();
			member.spatialPoseSamples.clear();
			member.facingCheckpoints.clear();

			for (auto row : flatten(*candidates[selected]))
			{
				row.strOccurrenceId = prefix + row.strOccurrenceId;
				row.iStartOffsetMs += box.iStartMs;
				row.iPoseStartMs += box.iStartMs;
				member.cloneAnimationWindows.emplace(
					row.strOccurrenceId,
					pair{box.iStartMs, box.iStartMs + box.iDurationMs});
				member.animations.push_back(std::move(row));
			}

			for (auto effect : candidates[selected]->PresentationOccurrences)
			{
				effect.strOccurrenceId = prefix + effect.strOccurrenceId;
				effect.iStartMs += box.iStartMs;

				if (!effect.strSelectionGroupId.empty())
				{
					effect.strSelectionGroupId = prefix + effect.strSelectionGroupId;
				}

				if (!effect.Anchor.strLogicOccurrenceId.empty())
				{
					effect.Anchor.strLogicOccurrenceId = prefix + effect.Anchor.strLogicOccurrenceId;
				}

				member.pattern.PresentationOccurrences.push_back(std::move(effect));
			}

			std::stable_sort(
				member.animations.begin(),
				member.animations.end(),
				[](const auto& a, const auto& b)
				{
					return a.iStartOffsetMs != b.iStartOffsetMs ? a.iStartOffsetMs < b.iStartOffsetMs
																: a.strOccurrenceId < b.strOccurrenceId;
				});
			KOUKU_SAYDON_COMPOSITION_STAGE previewStage;
			previewStage.strStageId = "preview.clone-split";
			previewStage.iDurationMs = member.durationMs;
			previewStage.AnimationOccurrences = member.animations;
			member.pattern.Stages = {std::move(previewStage)};
			member.rootMotion.reset();
			member.rootMotion = std::make_unique<CKoukuSaydonPreviewRootMotion>();

			if (!member.rootMotion->Prepare(
					member.actor->Get_Model(),
					member.animations,
					float(member.pattern.fAnimationRootVerticalScale),
					status,
					float(member.pattern.fAnimationRootHorizontalScale)) ||
				// 선택 clone 애니메이션을 합쳐도 원래 stage별 추적·Albion·자식 reset 사건은 유지한다.
				!member.rootMotion->Prepare_Airborne(document, authoredPattern, status, &member.arenaCenterPosition) ||
				!member.rootMotion->Begin_Suppression())
			{
				return fail(status);
			}
		}

		for (const auto& summon : authoredPattern.SummonOccurrences)
		{
			if (summon.PatternSpawns.empty())
			{
				continue;
			}

			if (!Sample_BundlePreviewFacing(member, summon.iStartMs))
			{
				return fail("Summon preview cannot sample its owner.");
			}

			const auto root = *member.actor->Get_Transform()->Get_WorldMatrixPtr();
			const float yaw = XMConvertToDegrees(std::atan2(root._31, root._33));
			const auto rotation = XMMatrixRotationY(XMConvertToRadians(yaw));

			for (const auto& spawn : summon.PatternSpawns)
			{
				const auto* candidate = findPattern(spawn.strPatternId);

				if (!candidate)
				{
					return fail("Summon preview child Pattern is unavailable: " + spawn.strPatternId);
				}

				float3_t offset;

				XMStoreFloat3(
					&offset,
					XMVector3TransformNormal(
						XMVectorSet(
							float(spawn.PositionOffset[0]),
							float(spawn.PositionOffset[1]),
							float(spawn.PositionOffset[2]),
							0.f),
						rotation));

				const bool fixed = spawn.strAnchorKind == "MAP";
				const float3_t position =
					fixed
						? float3_t{float(spawn.PositionOffset[0]), float(spawn.PositionOffset[1]), float(spawn.PositionOffset[2])}
						: float3_t{root._41 + offset.x, root._42 + offset.y, root._43 + offset.z};
				const uint32_t startTicks = (uint64_t(summon.iStartMs) * 30u + 999u) / 1000u;

				if (!prepareClone(
						*candidate,
						member.memberId + ":" + summon.strOccurrenceId + ":" + spawn.strSpawnId,
						member.offsetTicks + startTicks,
						summon.iDurationMs,
						position,
						(fixed ? 0.f : yaw) + float(spawn.fYawOffsetDegrees)))
				{
					return fail(status);
				}
			}
		}

		(void)member.actor->Apply_NetworkState(member.initialPosition, member.initialYawDegrees);
	}

	for (auto& clone : clones)
	{
		members.push_back(std::move(clone));
	}

	return true;
}

NS_END
NS_BEGIN(Client)

// 호출 위치 · CKoukuSaydonPresentationPlayer::Begin_Preview
bool CKoukuSaydonPresentationPlayer::Begin_BundlePreview(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string& bundleId,
	uint32_t clockMs,
	bool paused,
	string& status,
	const CWorldSequenceDocument* sourceDocument,
	const bool automaticRootMotion,
	bool externalWorldPreview)
{
	string soundStatus;
	CSoundCueCatalog::Load_ClassSnapshot("KoukuSaydon", m_SoundEventVariants, soundStatus);

	const auto bundle = std::find_if(
		document.Bundles.begin(),
		document.Bundles.end(),
		[&](const auto& value)
		{
			return value.strBundleId == bundleId;
		});
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. level의 멤버 Get_CompositionWorldTargets에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!level || bundle == document.Bundles.end() || !bundle->strLoadError.empty() || bundle->Members.empty() ||
		bundle->Members.size() > LostArk::Shared::MAX_KOUKUSAYDON_BUNDLE_MEMBERS)
	{
		status = "Bundle preview requires an active arena and a valid nonempty bundle.";
		return false;
	}

	if (externalWorldPreview && (bundle->Members.size() != 1u || bundle->Members.front().iStartOffsetMs))
	{
		status = "Level WORLD preview requires one Pattern on the common clock.";
		return false;
	}

	CWorldGameplayDocument previewWorld;

	if (!previewWorld.Load(
			CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / document.strAreaId / "Gameplay.world.json"),
			document.strAreaId,
			status))
	{
		return false;
	}

	vector<BUNDLE_PREVIEW_MEMBER> staged;
	vector<CWorldSequencePlayer*> stagedWorldPlayers;
	KOUKU_SAYDON_COMPOSITION_PATTERN common;
	common.strPatternId = bundleId;
	common.PresentationOccurrences = bundle->PresentationOccurrences;
	common.SceneProfileOccurrences = bundle->SceneProfileOccurrences;
	uint64_t duration = Pattern_Duration(common);
	set<string> targetsUsed, memberIds, placementBindings;
	const auto targets = level->Get_CompositionWorldTargets();
	const auto& sequences = sourceDocument ? *sourceDocument : level->Get_WorldSequenceDocument();
	const auto fail = [&](const string& reason)
	{
		Release_BundlePreviewMembers(staged);
		status = reason;
		return false;
	};
	vector<PRESENTATION_WINDOW> globalWindows;

	for (const auto& row : common.SceneProfileOccurrences)
	{
		(void)Admit_PresentationWindow(
			globalWindows,
			KIND::SCENE_PROFILE,
			row.iStartMs,
			double(row.iStartMs) + row.iDurationMs,
			"common");
	}

	for (const auto& box : common.PresentationOccurrences)
	{
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&](const auto& value)
			{
				return value.strResourceId == box.strResourceId;
			});

		if (resource == document.PresentationResources.end() ||
			(resource->eKind != KIND::CAMERA && resource->eKind != KIND::SCENE_PROFILE))
		{
			return fail("Bundle common lane only accepts Camera or Scene Profile resources.");
		}

		(void)Admit_PresentationWindow(
			globalWindows,
			resource->eKind,
			box.iStartMs,
			double(box.iStartMs) + box.iDurationMs + Camera_ReturnMs(*resource, true),
			"common");
	}

	for (const auto& sourceMember : bundle->Members)
	{
		const auto source = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& value)
			{
				return value.strPatternId == sourceMember.strPatternId;
			});

		if (source == document.Patterns.end() || !source->strLoadError.empty() ||
			source->strGateId != bundle->strGateId || source->strTargetBossPlacementId.empty() ||
			!targetsUsed.insert(source->strTargetBossPlacementId).second ||
			!memberIds.insert(sourceMember.strMemberId).second || sourceMember.strMemberId.empty())
		{
			return fail("Bundle has an invalid, duplicate, or cross-Gate target/member.");
		}

		const double offset = std::ceil(double(sourceMember.iStartOffsetMs) * 30.0 / 1000.0) * 1000.0 / 30.0;

		for (const auto& row : source->SceneProfileOccurrences)
		{
			if (!Admit_PresentationWindow(
					globalWindows,
					KIND::SCENE_PROFILE,
					offset + row.iStartMs,
					offset + row.iStartMs + row.iDurationMs,
					sourceMember.strMemberId))
			{
				return fail("Bundle global Scene Profile windows overlap.");
			}
		}

		for (const auto& box : source->PresentationOccurrences)
		{
			const auto resource = std::find_if(
				document.PresentationResources.begin(),
				document.PresentationResources.end(),
				[&](const auto& value)
				{
					return value.strResourceId == box.strResourceId;
				});

			if (resource == document.PresentationResources.end())
			{
				return fail("Unknown child presentation resource.");
			}

			// 판단 2. Admit_PresentationWindow도 box를 사용하므로 먼저 Validate_EffectAnchor의 결과를 확인한다. 이 경우에는
			// fail(status)를 반환한다.
			if (resource->eKind == KIND::EFFECT && !Validate_EffectAnchor(document, *source, box, status))
			{
				return fail(status);
			}

			if ((resource->eKind == KIND::CAMERA || resource->eKind == KIND::SCENE_PROFILE) &&
				!Admit_PresentationWindow(
					globalWindows,
					resource->eKind,
					offset + box.iStartMs,
					offset + box.iStartMs + box.iDurationMs + Camera_ReturnMs(*resource, true),
					sourceMember.strMemberId))
			{
				return fail("Bundle global presentation windows overlap.");
			}
		}

		staged.emplace_back();
		auto& member = staged.back();
		member.memberId = sourceMember.strMemberId;
		member.offsetTicks = static_cast<uint32_t>((uint64_t(sourceMember.iStartOffsetMs) * 30u + 999u) / 1000u);
		member.pattern = *source;

		const auto* sourcePlacement = previewWorld.Find(source->strTargetBossPlacementId);

		if (!sourcePlacement || sourcePlacement->eKind != WORLD_PLACEMENT_KIND::BOSS)
		{
			return fail("Preview source boss placement is unavailable: " + source->strTargetBossPlacementId);
		}

		member.sourceArchetypeId = sourcePlacement->archetypeId;
		member.arenaCenterPosition = sourcePlacement->position;
		member.facingStages = source->Stages;

		if (!CKoukuSaydonCompositionDocument::Try_ResolveAnimationBlendWindows(
				document,
				*source,
				member.pattern.AnimationBlendWindows,
				status))
		{
			return fail(status);
		}

		member.durationMs = Pattern_Duration(*source);

		if (!member.durationMs)
		{
			return fail("Empty child pattern cannot be previewed.");
		}

		duration = (std::max)(duration, (uint64_t(member.offsetTicks) * 1000u + 29u) / 30u + member.durationMs);

		if (duration > MAX_TIMELINE_MS)
		{
			return fail("Bundle preview exceeds the timeline duration limit.");
		}

		if (!level->Create_CompositionPreviewActor(*source, member.actor, status))
		{
			return fail(status);
		}

		const auto model = member.actor->Get_Model();

		if (!CKoukuSaydonAnimationBlend::Validate_ModelWindows(*model, member.pattern.AnimationBlendWindows, status))
		{
			return fail(status);
		}

		member.initialAnimation = model->Get_CurrentAnimIndex();

		const auto& initialRoot = *member.actor->Get_Transform()->Get_WorldMatrixPtr();
		member.initialYawDegrees = XMConvertToDegrees(std::atan2(initialRoot._31, initialRoot._33));
		member.initialPosition = {initialRoot._41, initialRoot._42, initialRoot._43};
		float ignored = 0.f;
		model->Get_AnimationProgress(member.initialAnimation, member.initialTicks, ignored);
		uint32_t stageStart = 0u;

		// 판단 3. member.animations에 넣을 값은 source->Stages의 각 항목에서 가져온다.
		for (const auto& stage : source->Stages)
		{
			// 판단 3-1. member.animations에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
			for (auto box : stage.AnimationOccurrences)
			{
				bool found = false;

				for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
				{
					if (const auto* name = model->Get_AnimationName(i); name && box.strRuntimeClip == name)
					{
						found = true;
						break;
					}
				}

				if (!found || !box.iPlayMs || !std::isfinite(box.fPlayRate) || box.fPlayRate <= 0.f)
				{
					return fail("Bundle child animation is unavailable: " + box.strRuntimeClip);
				}

				// 판단 3-1-1. 문서 투영이 명시한 pose 경계는 유지하고 일반 저작 row만 stage 시작에서 유도한다.
				if (box.iPoseStartMs == UINT32_MAX)
				{
					box.iPoseStartMs =
						stageStart + (box.strOccurrenceId == std::min_element(
																 stage.AnimationOccurrences.begin(),
																 stage.AnimationOccurrences.end(),
																 [](const auto& a, const auto& b)
																 {
																	 return a.iStartOffsetMs != b.iStartOffsetMs
																				? a.iStartOffsetMs < b.iStartOffsetMs
																				: a.strOccurrenceId < b.strOccurrenceId;
																 })
																 ->strOccurrenceId
										  ? 0u
										  : box.iStartOffsetMs);
				}

				box.iStartOffsetMs += stageStart;
				member.animations.push_back(std::move(box));
			}

			stageStart += stage.iDurationMs;
		}

		std::sort(
			member.animations.begin(),
			member.animations.end(),
			[](const auto& a, const auto& b)
			{
				return a.iStartOffsetMs != b.iStartOffsetMs ? a.iStartOffsetMs < b.iStartOffsetMs
															: a.strOccurrenceId < b.strOccurrenceId;
			});

		// 판단 4. 월드만 사용하는 연출은 자체 배우를 표시한다. 이 보스는
		// 앵커만 제공하고 대기 자세의 몸체를 추가로 그리지 않는다.
		if (document.strCompositionId == "boss.composition.koukusaydon.sequencer" && member.animations.empty())
		{
			member.actor->Set_PresentationVisible(false);
		}

		bool airborne = false, spatialLogic = false;

		for (const auto& box : source->LogicOccurrences)
		{
			if (!box.bEnabled)
			{
				continue;
			}

			const auto definition = std::find_if(
				document.Logics.begin(),
				document.Logics.end(),
				[&](const auto& logic)
				{
					return logic.strLogicId == box.strLogicId;
				});

			// 판단 5. document.Logics의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (definition == document.Logics.end())
			{
				continue;
			}

			airborne |= definition->strTriggerKind == "ALBION_AIRBORNE";
			spatialLogic |=
				(definition->strTriggerKind == "BOSS_TELEPORT_XZ" ||
				 definition->strTriggerKind == "BOSS_TELEPORT_GROUNDED" ||
				 definition->strTriggerKind == "BOSS_TELEPORT_FACE_CENTER");
		}

		Append_PreviewTargetTracking(document, *source, member);
		spatialLogic |= !member.targetTracking.empty() || !source->PreviewChildResets.empty();
		member.spatialLogicPreview = airborne || spatialLogic;

		if ((airborne || spatialLogic) && !CKoukuSaydonPreviewRootMotion::Allows_AutomaticMotion(document, *source))
		{
			return fail("Spatial Logic preview requires no competing boss motion owner.");
		}

		if (airborne && member.animations.empty())
		{
			return fail("Albion airborne preview requires its original source animations.");
		}

		if (((automaticRootMotion && !member.animations.empty()) || airborne || spatialLogic) &&
			CKoukuSaydonPreviewRootMotion::Allows_AutomaticMotion(document, *source))
		{
			member.rootMotion = std::make_unique<CKoukuSaydonPreviewRootMotion>();

			if (!member.rootMotion->Prepare(
					model,
					member.animations,
					float(source->fAnimationRootVerticalScale),
					status,
					float(source->fAnimationRootHorizontalScale)) ||
				!member.rootMotion->Prepare_Airborne(document, *source, status, &member.arenaCenterPosition) ||
				!member.rootMotion->Begin_Suppression())
			{
				return fail("Bundle child root motion: " + status);
			}

			if (airborne)
			{
				member.airborneSelectionSeed = std::random_device{}();
			}
		}

		for (const auto& box : source->WorldOccurrences)
		{
			if (externalWorldPreview)
			{
				continue;
			}

			const auto world = std::find_if(
				document.Worlds.begin(),
				document.Worlds.end(),
				[&](const auto& value)
				{
					return value.strWorldId == box.strWorldId;
				});

			if (world == document.Worlds.end())
			{
				return fail("Bundle child WORLD resource is missing.");
			}

			const auto* instance = sequences.Find_Instance(world->strSequenceInstanceId);

			// 판단 6. instance의 멤버 bindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!instance)
			{
				return fail("Bundle WORLD sequence is missing: " + world->strSequenceInstanceId);
			}

			if (!level->Can_StartCompositionWorld(world->strSequenceInstanceId, status, &sequences))
			{
				return fail(status);
			}

			for (const auto& binding : instance->bindings)
			{
				if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE &&
					!placementBindings
						 .insert(std::to_string(static_cast<int>(binding.targetKind)) + ":" + binding.targetId)
						 .second)
				{
					return fail("Bundle WORLD members share a mutable map/deploy target.");
				}
			}

			auto player = std::make_shared<CWorldSequencePlayer>();
			const auto [entry, inserted] = member.session.previewWorlds.emplace(box.strOccurrenceId, player);

			if (!inserted)
			{
				return fail("Bundle WORLD occurrence is duplicated: " + box.strOccurrenceId);
			}

			stagedWorldPlayers.push_back(entry->second.get());
			float3_t offset(
				float(world->PositionOffset[0]),
				float(world->PositionOffset[1]),
				float(world->PositionOffset[2]));

			if (!box.Placement && world->strAnchorKind == "BOSS_SPAWN")
			{
				const auto& pivot = *member.actor->Get_Transform()->Get_WorldMatrixPtr();
				offset.x += pivot._41 - float(world->AnchorPosition[0]);
				offset.y += pivot._42 - float(world->AnchorPosition[1]);
				offset.z += pivot._43 - float(world->AnchorPosition[2]);
			}

			member.worldOffsets.emplace(box.strOccurrenceId, offset);
		}

		member.session.key = "bundle-preview:" + bundleId + ":" + member.memberId;
	}

	if (!stagedWorldPlayers.empty() &&
		!CWorldSequencePlayer::Set_DocumentBatch(sequences, targets, stagedWorldPlayers, status))
	{
		return fail(status);
	}

	for (auto& member : staged)
	{
		for (const auto& box : member.pattern.WorldOccurrences)
		{
			if (externalWorldPreview)
			{
				continue;
			}

			const auto world = std::find_if(
				document.Worlds.begin(),
				document.Worlds.end(),
				[&](const auto& value)
				{
					return value.strWorldId == box.strWorldId;
				});
			auto& player = *member.session.previewWorlds.at(box.strOccurrenceId);

			if (!player.Prepare_InstanceResources(world->strSequenceInstanceId, targets))
			{
				return fail("Bundle WORLD " + box.strOccurrenceId + ": " + player.Get_Status());
			}

			if (!player
					 .Validate_ObjectPlacement(world->strSequenceInstanceId, WorldPlacementFromOccurrence(box), status))
			{
				return fail(status);
			}

			const auto worldSpan =
				player.Get_InstanceElapsedSpanMs(world->strSequenceInstanceId, box.fPlaybackSpeed, box.iDurationMs);

			if (worldSpan <= 0.f)
			{
				return fail("Bundle WORLD has no finite presentation span.");
			}

			duration = (std::max)(duration,
								  (uint64_t(member.offsetTicks) * 1000u + 29u) / 30u + box.iStartMs +
									  static_cast<uint64_t>(std::ceil(worldSpan)));

			if (duration > MAX_TIMELINE_MS)
			{
				return fail("Bundle WORLD tail exceeds the timeline duration limit.");
			}
		}
	}

	if (!Prepare_CloneSplitPreview(document, staged, status))
	{
		return fail(status);
	}

	for (auto& member : staged)
	{
		if (member.offsetTicks || !member.rootMotion ||
			std::none_of(
				member.rootMotion->Airborne_Events().begin(),
				member.rootMotion->Airborne_Events().end(),
				[](const auto& event)
				{
					return event.clockMs == 0u && event.phase == "SELECT_PLAYER" &&
						   event.targetPositionPolicy == "SELECT";
				}))
		{
			continue;
		}

		// 비동기 Effect 준비가 시계를 멈추기 전에 재생 시작 시점의 지면을
		// 확정한다. 준비 실패 시 이전 미리보기의 위치 표본도 보존한다.
		float3_t position;
		float yaw = 0.f;

		if (!Sample_BundlePreviewPose(member, 0.0, position, yaw, true))
		{
			return fail("Play-zero selected ground is unavailable.");
		}
	}

	// 모델·클립·WORLD 입력을 모두 준비한 뒤 실행 중인 미리보기를 교체한다.
	auto stagedDocument = document;

	Stop_Preview();
	m_PreviewDocument = std::move(stagedDocument);
	m_PreviewPattern = std::move(common);
	m_PreviewBundleId = bundleId;
	m_bBundleWorldExternal = externalWorldPreview;
	m_BundlePreviewMembers = std::move(staged);
	m_PreviewSession.key = "bundle-preview:" + bundleId + ":common";
	m_iPreviewDurationMs = static_cast<uint32_t>(duration);
	m_fPreviewClockMs = (std::min)(clockMs, m_iPreviewDurationMs);
	m_bOwnPreviewClock = m_bPreviewPlaying = m_bPreviewPivotReady = true;
	m_bPreviewClockAwaitingFirstUpdate = true;
	m_bPreviewPaused = paused;
	XMStoreFloat4x4(&m_PreviewPivot, XMMatrixIdentity());
	Sync_PreviewSourceVisibility();

	if (!externalWorldPreview)
	{
		Sample_BundlePreview();
	}

	if (!m_bPreviewPlaying)
	{
		status = m_strStatus;
		return false;
	}

	Refresh_SharedPresentation();
	status = m_strStatus = "Bundle preview ready: " + bundleId;

	return true;
}

// 직접 호출 · CEffectCompositionModelPreview::Begin(EffectCompositionModelPreview.cpp)
bool CKoukuSaydonPresentationPlayer::Begin_ModelReferencePreview(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string& selectionId,
	const bool isBundle,
	const uint32_t clockMs,
	const bool paused,
	string& status,
	const CWorldSequenceDocument* propSequences)
{
	// 판단 1. 이펙트·캐릭터 편집기의 모델 참조는 제품 서버가 재생 중인 배우·월드 소품을 교체할 수 없다.
	if (Preview_IsServerClock())
	{
		status = "Stop the Server sequence before previewing a Kouku model reference.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT reference;
	reference.iRevision = document.iRevision;
	reference.strAreaId = document.strAreaId;

	// 판단 2. 모델 참조는 카운터 가능 상태의 외형만 읽는다. 카운터 판정과 그 결과는 실행하지 않는다.
	for (const auto& logic : document.Logics)
	{
		if (logic.strLogicType == "DURATION" && logic.strJudgementKind == "COUNTER_WINDOW")
		{
			reference.Logics.push_back(logic);
		}
	}

	KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;

	if (isBundle)
	{
		const auto source = std::find_if(
			document.Bundles.begin(),
			document.Bundles.end(),
			[&](const auto& value)
			{
				return value.strBundleId == selectionId;
			});

		// 판단 3. document.Bundles의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (source == document.Bundles.end() || !source->strLoadError.empty())
		{
			status = "Saved model-reference Bundle is missing or invalid.";
			return false;
		}

		bundle = *source;
	}
	else
	{
		const auto source = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& value)
			{
				return value.strPatternId == selectionId;
			});

		// 판단 4. document.Patterns의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (source == document.Patterns.end())
		{
			status = "Saved model-reference Pattern is missing.";
			return false;
		}

		// 패턴 하나도 준비된 배우 경로로 재생할 수 있도록 실행 중에만
		// 그룹을 묶는다. 이 그룹은 저작 문서에 저장하지 않는다.
		bundle.strBundleId = "effect.model.reference:" + selectionId;
		bundle.strGateId = source->strGateId;
		bundle.Members.push_back({selectionId, selectionId, 0u});
	}

	bundle.PresentationOccurrences.clear();
	bundle.SceneProfileOccurrences.clear();

	// 판단 5. reference.Patterns에 넣을 값은 bundle.Members의 각 항목에서 가져온다.
	for (const auto& member : bundle.Members)
	{
		const auto source = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& value)
			{
				return value.strPatternId == member.strPatternId;
			});

		// 판단 5-1. document.Patterns의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (source == document.Patterns.end() || !source->strLoadError.empty())
		{
			status = "Model-reference child is missing or invalid: " + member.strPatternId;

			// 판단 5-1-1. source가 document.Patterns의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (source != document.Patterns.end())
			{
				status += ". " + source->strLoadError;
			}

			return false;
		}

		auto& pattern = reference.Patterns.emplace_back(*source);
		pattern.BossMotion.reset();
		pattern.fAnimationRootVerticalScale = 1.0;
		pattern.fAnimationRootHorizontalScale = 1.0;

		for (auto& stage : pattern.Stages)
		{
			stage.bRetargetOnEnter = false;
			stage.RetargetTarget.reset();
		}

		std::erase_if(
			pattern.LogicOccurrences,
			[&](const auto& box)
			{
				return std::none_of(
					reference.Logics.begin(),
					reference.Logics.end(),
					[&](const auto& logic)
					{
						return logic.strLogicId == box.strLogicId;
					});
			});

		for (auto& box : pattern.LogicOccurrences)
		{
			box.OnSuccessLogicIds.clear();
			box.OnFailLogicIds.clear();
			box.OnTimeoutLogicIds.clear();
		}

		pattern.SummonOccurrences.clear();

		if (!propSequences)
		{
			pattern.WorldOccurrences.clear();
		}
		else
		{
			// 모델 참조에는 배우가 쓰는 소품만 포함한다. 맵·배치
			// 연출, 투사체 전환, 중첩 Effect는 시작하지 않는다.
			vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE> props;

			if (!CEffectCompositionModelPreview::Stage_ActorWorldProps(
					document,
					pattern,
					*propSequences,
					props,
					status))
			{
				return false;
			}

			// 판단 5-2. reference.Worlds에 넣을 값은 props의 각 항목에서 가져온다.
			for (const auto& box : props)
			{
				const auto world = std::find_if(
					document.Worlds.begin(),
					document.Worlds.end(),
					[&](const auto& value)
					{
						return value.strWorldId == box.strWorldId;
					});

				if (std::none_of(
						reference.Worlds.begin(),
						reference.Worlds.end(),
						[&](const auto& value)
						{
							return value.strWorldId == world->strWorldId;
						}))
				{
					reference.Worlds.push_back(*world);
				}
			}

			pattern.WorldOccurrences = std::move(props);
		}

		pattern.SceneProfileOccurrences.clear();
		pattern.PresentationOccurrences.clear();
	}

	const string bundleId = bundle.strBundleId;
	reference.Bundles.push_back(std::move(bundle));

	if (!Begin_BundlePreview(reference, bundleId, clockMs, paused, status, propSequences, false))
	{
		return false;
	}

	m_bModelReferencePreview = true;
	status = m_strStatus =
		"Model reference ready. Master cursor owns time; actors stay at authored spawn (no Server movement replay).";

	if (propSequences)
	{
		status = m_strStatus += " Saved actor-bound WORLD props are enabled.";
	}

	return true;
}

// 직접 호출 · CEffectCompositionModelPreview::Sample(EffectCompositionModelPreview.cpp)
// 모델 참조형 미리보기를 해당 시각의 원본 모델 자세로 샘플링한다.
void CKoukuSaydonPresentationPlayer::Sample_ModelReferencePreview(const uint32_t clockMs, const bool paused)
{
	if (!m_bModelReferencePreview || !m_bPreviewPlaying)
	{
		return;
	}

	m_fPreviewClockMs = (std::min)(clockMs, m_iPreviewDurationMs);
	m_bPreviewPaused = paused;
	Sample_BundlePreview();
}

bool CKoukuSaydonPresentationPlayer::Place_ModelReferenceRoot(const float4x4_t& root)
{
	if (!m_bModelReferencePreview || !m_bPreviewPlaying || m_BundlePreviewMembers.size() != 1u)
	{
		return false;
	}

	// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	for (const auto& row : root.m)
	{
		for (const float value : row)
		{
			if (!std::isfinite(value))
			{
				return false;
			}
		}
	}

	auto& member = m_BundlePreviewMembers.front();
	const float3_t position{root._41, root._42, root._43};
	const float yaw = XMConvertToDegrees(std::atan2(root._31, root._33));

	if (!member.actor || !member.actor->Apply_NetworkState(position, yaw))
	{
		return false;
	}

	// 모델 참조의 Stage는 대상을 다시 잡지 않는다. 소품을 다시 샘플해도
	// 스폰 yaw로 돌아가지 않도록 프리뷰 배치의 위치와 방향을 초기값으로 보관한다.
	member.initialPosition = position;
	member.initialYawDegrees = yaw;
	member.facingCheckpoints.clear();
	member.spatialPoseSamples.clear();

	if (!member.session.previewWorlds.empty())
	{
		Sample_BundlePreview();
	}

	return m_bPreviewPlaying;
}

// 참조 모델·부착 기준으로 미리보기 연출을 배치할 월드 피벗을 계산한다.
bool CKoukuSaydonPresentationPlayer::Resolve_ModelReferenceWorldPivot(
	const string& memberId, const string& occurrenceId, float4x4_t& out) const
{
	if (!m_bModelReferencePreview || !m_bPreviewPlaying || occurrenceId.empty())
	{
		return false;
	}

	const auto member = std::find_if(
		m_BundlePreviewMembers.begin(),
		m_BundlePreviewMembers.end(),
		[&](const auto& value)
		{
			return value.memberId == memberId;
		});

	// 판단 1. m_BundlePreviewMembers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (member == m_BundlePreviewMembers.end())
	{
		return false;
	}

	const auto box = std::find_if(
		member->pattern.WorldOccurrences.begin(),
		member->pattern.WorldOccurrences.end(),
		[&](const auto& value)
		{
			return value.strOccurrenceId == occurrenceId;
		});

	if (box == member->pattern.WorldOccurrences.end())
	{
		return false;
	}

	const auto world = std::find_if(
		m_PreviewDocument.Worlds.begin(),
		m_PreviewDocument.Worlds.end(),
		[&](const auto& value)
		{
			return value.strWorldId == box->strWorldId;
		});
	const auto player = member->session.previewWorlds.find(occurrenceId);

	return world != m_PreviewDocument.Worlds.end() && player != member->session.previewWorlds.end() &&
		   player->second->Try_GetSequencePivot(world->strSequenceInstanceId, out);
}

bool CKoukuSaydonPresentationPlayer::Resolve_ModelReferenceTarget(
	const string& memberId, EFFECT_V2_TARGET& target, EFFECT_V2_TARGET_VIEW& view) const
{
	if (!m_bModelReferencePreview || !m_bPreviewPlaying)
	{
		return false;
	}

	const BUNDLE_PREVIEW_MEMBER* selected = nullptr;

	if (memberId.empty() && m_BundlePreviewMembers.size() == 1u)
	{
		selected = &m_BundlePreviewMembers.front();
	}
	else
	{
		for (const auto& member : m_BundlePreviewMembers)
		{
			if (member.memberId == memberId)
			{
				selected = &member;
				break;
			}
		}
	}

	// 판단 1. selected의 멤버 actor에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!selected || !selected->actor)
	{
		return false;
	}

	auto stagedTarget = EFFECT_V2_TARGET::From_Actor(selected->actor);
	stagedTarget.strArchetypeId =
		string(CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(selected->pattern.strTargetBossPlacementId));
	EFFECT_V2_TARGET_VIEW stagedView;

	if (!CEffectV2Object::Resolve_TargetView(stagedTarget, stagedView))
	{
		return false;
	}

	target = std::move(stagedTarget);
	view = std::move(stagedView);

	return true;
}

bool CKoukuSaydonPresentationPlayer::Resolve_PatternModelTarget(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const ANIMATION_BONE_TARGET target,
	ANIMATION_MODEL_TARGET_VIEW& view) const
{
	// 판단 1. 미리보기가 독립된 CKoukuSaydon 배우를 소유한다. 전역 Animation Tool의 모델 대상에는 연결하지 않는다.
	if (m_bPreviewPlaying && !m_bModelReferencePreview)
	{
		for (const auto& member : m_BundlePreviewMembers)
		{
			if (!member.finiteActorLifetime && member.pattern.strPatternId == pattern.strPatternId &&
				member.pattern.strActorProfileId == pattern.strActorProfileId && member.actor &&
				member.actor->Try_GetAnimationModelTarget(target, view))
			{
				return true;
			}
		}
	}

	auto* level = CLevel_KoukuSaydonArena::Get_Active();
	const auto archetype = CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(pattern.strTargetBossPlacementId);

	// 판단 2. level의 멤버 Collect_KoukuPresentationViews에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!level || archetype.empty() ||
		CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(pattern.strTargetBossPlacementId) !=
			pattern.strActorProfileId)
	{
		return false;
	}

	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;
	level->Collect_KoukuPresentationViews(bosses, players);

	// 판단 3. bosses의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& boss : bosses)
	{
		if (boss.strArchetypeId == archetype && boss.iOwnerBossNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
		{
			if (const auto actor = boss.pNpc.lock(); actor && actor->Try_GetAnimationModelTarget(target, view))
			{
				return true;
			}
		}
	}

	return false;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Prepare_CloneSplitPreview
// 멤버의 localMs에서 위치와 수평각을 샘플링하고 둘 다 얻었을 때 배우에 적용한다. 샘플 또는 적용 실패는 false다.
bool CKoukuSaydonPresentationPlayer::Sample_BundlePreviewFacing(
	BUNDLE_PREVIEW_MEMBER& member, const double localMs)
{
	float3_t position;
	float yaw = 0.f;

	return Sample_BundlePreviewPose(member, localMs, position, yaw, true) &&
		   member.actor->Apply_NetworkState(position, yaw);
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_PreviewMemberRoot
bool CKoukuSaydonPresentationPlayer::Sample_BundlePreviewPose(
	BUNDLE_PREVIEW_MEMBER& member, const double localMs, float3_t& position, float& yaw, const bool recordTargets)
{
	// 판단 1. localMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(localMs))
	{
		return false;
	}

	const auto cached = member.spatialPoseSamples.find(localMs);

	// 판단 2. cached가 member.spatialPoseSamples의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (cached != member.spatialPoseSamples.end())
	{
		position = cached->second.first;
		yaw = cached->second.second;
		return true;
	}

	auto* level = CLevel_KoukuSaydonArena::Get_Active();
	const auto player = level ? level->Get_LocalCharacter() : nullptr;
	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	if (recordTargets && level &&
		(!member.targetTracking.empty() ||
		 std::any_of(
			 member.pattern.Stages.begin(),
			 member.pattern.Stages.end(),
			 [](const auto& stage)
			 {
				 return stage.bRetargetOnEnter && stage.RetargetTarget == "NEAREST_ALIVE";
			 }) ||
		 (member.rootMotion && !member.rootMotion->Airborne_Events().empty())))
	{
		level->Collect_KoukuPresentationViews(bosses, players);
	}

	players.erase(
		std::remove_if(
			players.begin(),
			players.end(),
			[](const auto& view)
			{
				const auto& s = view.Snapshot;
				using LostArk::Shared::PLAYER_ACTION_STATE;
				return !s.isCombatReady || !s.iCurrentHp || s.eAction == PLAYER_ACTION_STATE::DEAD ||
					   s.eAction == PLAYER_ACTION_STATE::FALLING || s.eAction == PLAYER_ACTION_STATE::GRABBED ||
					   !std::isfinite(s.fPositionX) || !std::isfinite(s.fPositionY) || !std::isfinite(s.fPositionZ);
			}),
		players.end());
	std::sort(
		players.begin(),
		players.end(),
		[](const auto& a, const auto& b)
		{
			return a.Snapshot.iNetEntityId < b.Snapshot.iNetEntityId;
		});
	vector<float3_t> selectionPositions;

	if (member.rootMotion && !member.rootMotion->Airborne_Events().empty())
	{
		const auto& events = member.rootMotion->Airborne_Events();
		selectionPositions.resize(events.size(), member.initialPosition);

		const auto pin = [&](const string& id, const bool captureGround)
		{
			if (!recordTargets || players.empty())
			{
				return false;
			}

			uint32_t seed = member.airborneSelectionSeed;

			for (const unsigned char c : id)
			{
				seed = (seed ^ c) * 16777619u;
			}

			std::mt19937 generator(seed);
			const auto& view = players[std::uniform_int_distribution<size_t>(0u, players.size() - 1u)(generator)];
			const auto& target = view.Snapshot;
			float3_t selected{target.fPositionX, target.fPositionY, target.fPositionZ};

			if (captureGround)
			{
				const auto character = view.pCharacter.lock();
				float3_t ground;

				if (!character || !character->Try_SampleTargetGround(selected.x, selected.z, ground) ||
					!std::isfinite(ground.x) || !std::isfinite(ground.y) || !std::isfinite(ground.z))
				{
					return false;
				}

				selected = ground;
			}

			member.airborneSelections[id] = {target.iNetEntityId, selected};
			return true;
		};
		size_t selection = SIZE_MAX;

		for (size_t i = 0u; i < events.size(); ++i)
		{
			const auto& event = events[i];

			if (event.clockMs > localMs)
			{
				break;
			}

			if (event.phase == "SELECT_PLAYER")
			{
				selection = i;

				if (!member.airborneSelections.contains(event.occurrenceId) &&
					!pin(event.occurrenceId, event.targetPositionPolicy == "SELECT"))
				{
					return false;
				}
			}
			else if (event.phase == "APPEAR_PLAYER")
			{
				// 서버와 같이 앞선 선택 사건이 없으면 등장 시점에 대상을
				// 선택한다. 되감은 뒤 다시 등장할 때도 같은 선택을 재사용한다.
				if (selection == SIZE_MAX)
				{
					selection = i;
				}

				if (member.airborneAppearancePositions.contains(event.occurrenceId))
				{
					continue;
				}

				if (!recordTargets)
				{
					return false;
				}

				const auto& id = events[selection].occurrenceId;

				if (!member.airborneSelections.contains(id) && !pin(id, false))
				{
					return false;
				}

				if (events[selection].phase == "SELECT_PLAYER" && events[selection].targetPositionPolicy == "SELECT")
				{
					// 플레이어가 움직이거나 퇴장해도 선택 시점에 확정한 지면 위치를 유지한다.
					member.airborneAppearancePositions[event.occurrenceId] = member.airborneSelections.at(id).second;
					continue;
				}

				auto chosen = member.airborneSelections.at(id).first;

				if (std::none_of(
						players.begin(),
						players.end(),
						[&](const auto& view)
						{
							return view.Snapshot.iNetEntityId == chosen;
						}))
				{
					if (!pin(id, false))
					{
						return false;
					}

					chosen = member.airborneSelections.at(id).first;
				}

				const auto target = std::find_if(
					players.begin(),
					players.end(),
					[&](const auto& view)
					{
						return view.Snapshot.iNetEntityId == chosen;
					});

				if (target == players.end())
				{
					return false;
				}

				const auto& s = target->Snapshot;
				member.airborneAppearancePositions[event.occurrenceId] = {s.fPositionX, s.fPositionY, s.fPositionZ};
			}
		}

		for (size_t i = 0u; i < events.size(); ++i)
		{
			if (const auto pin = member.airborneSelections.find(events[i].occurrenceId);
				pin != member.airborneSelections.end())
			{
				selectionPositions[i] = pin->second.second;
			}

			if (const auto pin = member.airborneAppearancePositions.find(events[i].occurrenceId);
				pin != member.airborneAppearancePositions.end())
			{
				selectionPositions[i] = pin->second;
			}
		}
	}

	yaw = member.initialYawDegrees;
	vector<float> rowYaws(member.animations.size(), yaw);

	/* 추적 보행은 서버가 계산한다. 원본 루트 모션을 저작
       시각에서 샘플한 뒤 별도로 누적한 XZ 이동량을 더한다. */
	float3_t followOffset{};
	double completedClock = -1.0;
	const auto upper = member.facingCheckpoints.upper_bound(localMs);

	if (upper != member.facingCheckpoints.begin())
	{
		const auto& [clock, checkpoint] = *std::prev(upper);
		completedClock = clock;
		yaw = checkpoint.yawDegrees;
		rowYaws = checkpoint.animationYaws;
		followOffset = checkpoint.followOffset;
	}

	const auto positionAt = [&](double clock, float3_t& position)
	{
		const auto carryFollow = [&](const bool sampled)
		{
			if (sampled)
			{
				position.x += followOffset.x;
				position.z += followOffset.z;
			}

			return sampled;
		};

		position = member.initialPosition;

		// 판단 3. member.rootMotion의 멤버 Sample_AirbornePosition에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!member.rootMotion)
		{
			return carryFollow(true);
		}

		if (!selectionPositions.empty())
		{
			return carryFollow(
				member.rootMotion
					->Sample_AirbornePosition(clock, rowYaws, member.initialPosition, selectionPositions, position));
		}

		float3_t displacement;

		if (!member.rootMotion->Sample_Displacement(clock, rowYaws, displacement))
		{
			return false;
		}

		position = {
			member.initialPosition.x + displacement.x,
			member.initialPosition.y + displacement.y,
			member.initialPosition.z + displacement.z};
		return carryFollow(true);
	};
	const auto targetYawAt = [&](const float3_t& origin, const float3_t& target, float& targetYaw)
	{
		const float dx = target.x - origin.x, dz = target.z - origin.z;

		if (!std::isfinite(dx) || !std::isfinite(dz) || dx * dx + dz * dz <= .000001f)
		{
			return false;
		}

		targetYaw = XMConvertToDegrees(std::atan2(dx, dz));

		if (CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(member.pattern.strTargetBossPlacementId) ==
			"BOSS_KOUKUSAYDON_G2_BIG_SAYDON")
		{
			targetYaw -= 90.f;
		}

		return true;
	};
	// CKoukuSaydonPresentationPlayer::Sample_BundlePreviewPose의 facingEvents에서 clock, stage를 함께 보관한다.
	struct FACING_EVENT final
	{
		double clock = 0.0;
		const KOUKU_SAYDON_COMPOSITION_STAGE* stage = nullptr;
		BUNDLE_PREVIEW_MEMBER::TARGET_TRACKING_WINDOW* tracking = nullptr;
		uint32_t tick = 0u, remainingTicks = 0u;
		const CKoukuSaydonPreviewRootMotion::AIRBORNE_EVENT* teleport = nullptr;
	};
	vector<FACING_EVENT> facingEvents;
	uint32_t stageStartMs = 0u;

	// 판단 4. facingEvents에 넣을 값은 member.facingStages의 각 항목에서 가져온다.
	for (const auto& stage : member.facingStages)
	{
		if (stageStartMs > completedClock && stageStartMs <= localMs)
		{
			facingEvents.push_back({double(stageStartMs), &stage});
		}

		stageStartMs += stage.iDurationMs;
	}

	for (const auto& [start, stage] : member.selectedFacingStages)
	{
		if (start > completedClock && start <= localMs)
		{
			facingEvents.push_back({double(start), &stage});
		}
	}

	if (member.rootMotion)
	{
		for (const auto& teleport : member.rootMotion->Airborne_Events())
		{
			if ((teleport.phase == "TELEPORT_FACE_CENTER" || teleport.previewChildReset) &&
				teleport.clockMs > completedClock && teleport.clockMs <= localMs)
			{
				facingEvents.push_back({double(teleport.clockMs), nullptr, nullptr, 0u, 0u, &teleport});
			}
		}
	}

	for (auto& window : member.targetTracking)
	{
		const auto begin = window.clockOffsetTicks + (uint64_t(window.startMs) * 30u + 999u) / 1000u;
		const auto end = window.nearestOnce ? begin + 1u
											: window.clockOffsetTicks +
												  ((uint64_t(window.startMs) + window.durationMs) * 30u + 999u) / 1000u;
		const auto first =
			(std::max)(begin,
					   completedClock < 0.0 ? uint64_t(0u)
											: static_cast<uint64_t>(std::floor(completedClock * 30.0 / 1000.0)));

		for (auto tick = first; tick < end && double(tick) * 1000.0 / 30.0 <= localMs; ++tick)
		{
			if (double(tick) * 1000.0 / 30.0 > completedClock)
			{
				facingEvents.push_back(
					{double(tick) * 1000.0 / 30.0, nullptr, &window, uint32_t(tick), uint32_t(end - tick)});
			}
		}
	}

	std::stable_sort(
		facingEvents.begin(),
		facingEvents.end(),
		[](const auto& a, const auto& b)
		{
			if (a.clock != b.clock)
			{
				return a.clock < b.clock;
			}

			// spawn/yaw 초기화 뒤 stage retarget이 새 위치에서 표적을 고른다. 같은 시각 순서는 checkpoint에도 보존된다.
			const bool resetA = a.teleport && a.teleport->previewChildReset;
			const bool resetB = b.teleport && b.teleport->previewChildReset;

			if (resetA != resetB)
			{
				return resetA;
			}

			if ((a.stage != nullptr) != (b.stage != nullptr))
			{
				return a.stage != nullptr;
			}

			return a.teleport != nullptr && b.teleport == nullptr;
		});
	double pendingClock = -1.0;
	const auto commitCheckpoint = [&]
	{
		if (pendingClock >= 0.0)
		{
			member.facingCheckpoints.insert_or_assign(
				pendingClock,
				BUNDLE_PREVIEW_MEMBER::FACING_CHECKPOINT{yaw, rowYaws, followOffset});
		}
	};

	for (const auto& event : facingEvents)
	{
		if (pendingClock != event.clock)
		{
			commitCheckpoint();
			pendingClock = event.clock;
		}

		// 판단 5. 절대 위치로 재배치하는 사건이 오면 그 이전에 누적한 추적 이동량을 비운다.
		if (event.teleport && (!event.teleport->previewChildReset || event.teleport->resetPosition))
		{
			followOffset = {};
		}

		float3_t origin;

		if (!positionAt(event.clock, origin))
		{
			return false;
		}

		if (event.teleport)
		{
			if (event.teleport->previewChildReset)
			{
				// 판단 6. 위치 reset은 root-motion sampler가 처리했다. yaw가 없으면 진입 직전 방향을 유지한다.
				// 이전 row의 방향은 바꾸지 않아 backward seek와 누적 displacement를 보존한다.
				if (event.teleport->resetYawDegrees)
				{
					yaw = *event.teleport->resetYawDegrees;
				}

				for (size_t i = 0u; i < member.animations.size(); ++i)
				{
					if (member.animations[i].iPoseStartMs >= event.clock)
					{
						rowYaws[i] = yaw;
					}
				}

				continue;
			}

			const float dx = member.arenaCenterPosition.x - event.teleport->destination.x;
			const float dz = member.arenaCenterPosition.z - event.teleport->destination.z;

			if (dx * dx + dz * dz > .000001f)
			{
				const auto& archetype = member.sourceArchetypeId;
				const bool saydon =
					archetype == "BOSS_KOUKUSAYDON_G1_SAYDON" || archetype == "BOSS_KOUKUSAYDON_G3_SAYDON" ||
					archetype == "BOSS_KOUKUSAYDON_BINGO_SAYDON" || archetype == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON";

				yaw = XMConvertToDegrees(std::atan2(dx, dz)) - (saydon ? 90.f : 0.f);
			}

			size_t activeRow = 0u;

			for (size_t i = 0u; i < member.animations.size(); ++i)
			{
				if (member.animations[i].iPoseStartMs <= event.clock)
				{
					activeRow = i;
				}
			}

			for (size_t i = activeRow; i < rowYaws.size(); ++i)
			{
				rowYaws[i] = yaw;
			}

			continue;
		}

		if (event.stage)
		{
			const auto& stage = *event.stage;

			if (stage.bRetargetOnEnter)
			{
				auto sample = member.stageFacingYawDegrees.find(stage.strStageId);
				const bool inserted = sample == member.stageFacingYawDegrees.end();

				if (inserted)
				{
					if (!recordTargets)
					{
						return false;
					}

					sample = member.stageFacingYawDegrees.emplace(stage.strStageId, yaw).first;
				}

				optional<float3_t> targetPosition;

				if (inserted && stage.RetargetTarget == "NEAREST_ALIVE")
				{
					// 서버와 같은 XZ 거리로 가장 가까운 대상을 찾고 거리가 같으면 복제 엔티티 ID로 순서를 정한다.
					const auto closest = std::min_element(
						players.begin(),
						players.end(),
						[&](const auto& left, const auto& right)
						{
							const auto distance = [&](const auto& view)
							{
								const auto& s = view.Snapshot;
								const float dx = s.fPositionX - origin.x, dz = s.fPositionZ - origin.z;

								return dx * dx + dz * dz;
							};
							const auto a = distance(left), b = distance(right);

							return a != b ? a < b : left.Snapshot.iNetEntityId < right.Snapshot.iNetEntityId;
						});

					if (closest != players.end())
					{
						const auto& s = closest->Snapshot;
						targetPosition = float3_t{s.fPositionX, s.fPositionY, s.fPositionZ};
					}
				}
				else if (inserted && player && player->Get_Transform())
				{
					const auto& target = *player->Get_Transform()->Get_WorldMatrixPtr();
					targetPosition = float3_t{target._41, target._42, target._43};
				}

				if (targetPosition)
				{
					if (targetYawAt(origin, *targetPosition, sample->second) &&
						CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(
							member.pattern.strTargetBossPlacementId) == "BOSS_KOUKUSAYDON_G2_KOUKU")
					{
						sample->second -=
							90.f; // 레이저 모델의 +X 전방 기준으로 서버가 Stage에서 다시 선택한 대상을 바라본다.
					}
				}

				yaw = sample->second;
			}

			for (size_t i = 0u; i < member.animations.size(); ++i)
			{
				if (member.animations[i].iPoseStartMs >= event.clock &&
					member.animations[i].iPoseStartMs < event.clock + stage.iDurationMs)
				{
					rowYaws[i] = yaw;
				}
			}

			continue;
		}

		auto& window = *event.tracking;
		auto sample = window.targetSamples.find(event.tick);
		const bool inserted = sample == window.targetSamples.end();

		if (inserted)
		{
			if (!recordTargets)
			{
				return false;
			}

			sample = window.targetSamples.emplace(event.tick, nullopt).first;
		}

		if (inserted && !players.empty())
		{
			auto target = std::find_if(
				players.begin(),
				players.end(),
				[&](const auto& view)
				{
					return view.Snapshot.iNetEntityId == window.targetEntityId;
				});

			if (window.nearestOnce)
			{
				target = std::min_element(
					players.begin(),
					players.end(),
					[&](const auto& left, const auto& right)
					{
						if (left.isRaidParticipant != right.isRaidParticipant)
						{
							return left.isRaidParticipant;
						}

						const auto distance = [&](const auto& view)
						{
							const float dx = view.Snapshot.fPositionX - origin.x,
										dz = view.Snapshot.fPositionZ - origin.z;

							return dx * dx + dz * dz;
						};
						const auto a = distance(left), b = distance(right);

						return a != b ? a < b : left.Snapshot.iNetEntityId < right.Snapshot.iNetEntityId;
					});

				if (!target->isRaidParticipant)
				{
					continue;
				}

				window.targetEntityId = target->Snapshot.iNetEntityId;
			}
			else if (target == players.end())
			{
				uint32_t seed = member.airborneSelectionSeed;

				for (const unsigned char c : window.occurrenceId)
				{
					seed = (seed ^ c) * 16777619u;
				}

				target = players.begin() + seed % players.size();
				window.targetEntityId = target->Snapshot.iNetEntityId;
			}

			const auto& s = target->Snapshot;
			sample->second = float3_t{s.fPositionX, s.fPositionY, s.fPositionZ};
			window.targetMoveSpeeds[event.tick] = std::isfinite(s.fMoveSpeed) ? s.fMoveSpeed : 0.f;
		}

		float targetYaw = yaw;

		if (!sample->second || !targetYawAt(origin, *sample->second, targetYaw))
		{
			continue;
		}

		const auto movingArchetype =
			CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(member.pattern.strTargetBossPlacementId);
		const bool saydon =
			movingArchetype == "BOSS_KOUKUSAYDON_G1_SAYDON" || movingArchetype == "BOSS_KOUKUSAYDON_G3_SAYDON" ||
			movingArchetype == "BOSS_KOUKUSAYDON_BINGO_SAYDON" || movingArchetype == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON";

		// 제자리 쇼타임과 이동 추적은 같은 모델 +X 전방을 쓴다.
		// BIG_SAYDON 보정은 targetYawAt에서 이미 적용했다.
		if (saydon && movingArchetype != "BOSS_KOUKUSAYDON_G2_BIG_SAYDON")
		{
			targetYaw = float(std::remainder(double(targetYaw) - 90.0, 360.0));
		}

		if (window.immediate)
		{
			yaw = targetYaw;
		}
		else
		{
			const double turn = std::remainder(double(targetYaw) - yaw, 360.0);

			// 추적 시간이 연장돼도 조향을 계속한다. 이동 중에는 서버와 같은 초당
			// 180도 한도로 회전하고 제자리 회전에는 공통 반응식을 사용한다.
			const double step =
				window.followSpeedScale > 0.0
					? (std::clamp)(turn, -6.0, 6.0)
					: turn * LostArk::Shared::KoukuTargetTracking::RotateOnlyFraction(1u, event.remainingTicks);

			yaw = float(std::remainder(double(yaw) + step, 360.0));
		}

		if (window.followSpeedScale > 0.0)
		{
			/* 서버와 같이 먼저 회전한 뒤 새 방향으로 고정 틱 한
               번을 걷는다. 프리뷰는 저작 높이를 유지하며 실제
               지형·내비게이션·몸체 충돌은 서버가 계산한다. */
			const auto pinned = window.targetMoveSpeeds.find(event.tick);
			const float step =
				pinned == window.targetMoveSpeeds.end() ? 0.f : pinned->second * float(window.followSpeedScale) / 30.f;

			if (std::isfinite(step) && step > 0.f)
			{
				const float radians = XMConvertToRadians(yaw + (saydon ? 90.f : 0.f));
				followOffset.x += std::sin(radians) * step;
				followOffset.z += std::cos(radians) * step;
			}
		}
	}

	if (!positionAt((std::clamp)(localMs, 0.0, double(member.durationMs)), position))
	{
		return false;
	}

	commitCheckpoint();

	// 편집 중에는 임의의 소수 시각을 탐색할 수 있다. 최종 자세 캐시의 개수를
	// 제한하고 비운 시각은 가까운 고정 사건의 체크포인트부터 다시 계산한다.
	if (member.spatialPoseSamples.size() >= 16384u)
	{
		member.spatialPoseSamples.erase(member.spatialPoseSamples.begin());
	}

	member.spatialPoseSamples.emplace(localMs, std::make_pair(position, yaw));

	return true;
}

bool CKoukuSaydonPresentationPlayer::Prepare_PreviewEffects()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.PreviewPreparation");
	if (!m_bPreviewPreparationQueued)
	{
		set<string> targets;
		const auto collect = [&](const auto& pattern)
		{
			for (const auto& box : pattern.PresentationOccurrences)
			{
				for (const auto& resource : m_PreviewDocument.PresentationResources)
				{
					if (resource.strResourceId == box.strResourceId && resource.eKind == KIND::EFFECT &&
						(resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT"))
					{
						targets.insert(resource.strAssetId);
					}
				}
			}

			return Collect_LogicPreviewEffects(m_PreviewDocument, pattern, targets);
		};

		if (!collect(m_PreviewPattern))
		{
			const auto status = m_strStatus;

			Fail_Preview(status);
			return false;
		}

		for (const auto& member : m_BundlePreviewMembers)
		{
			if (!collect(member.pattern))
			{
				const auto status = m_strStatus;

				Fail_Preview(status);
				return false;
			}
		}

		m_PreviewPreparationTargets.assign(targets.begin(), targets.end());

		if (!m_PreviewPreparationTargets.empty())
		{
			vector<string> admitted;
			string status;

			if (!CEffectPresentationService::Queue_ProductTargets_Priority(
					m_PreviewPreparationTargets,
					admitted,
					status))
			{
				Fail_Preview("Preview Effect preparation could not queue: " + status);
				return false;
			}
		}

		m_bPreviewPreparationQueued = true;
	}

	if (m_PreviewPreparationTargets.empty())
	{
		return true;
	}

	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(m_PreviewPreparationTargets);

	// 판단 1. 준비 실패는 해당 occurrence에 기록한다. 준비를 기다린 실제
	// 시간은 짧은 Effect의 저작 재생 시간에서 빼지 않는다.
	if (probe.bCatalogRevisionCurrent && probe.bSettled)
	{
		// 판단 1-1. 준비가 끝나면 대기 중 문구만 바꾼다. 다른 occurrence가
		// 남긴 실패 사유를 다음 샘플에서 덮어쓰지 않는다.
		if (m_strStatus.starts_with("Preparing preview Effects;"))
		{
			m_strStatus = "Preview Effects prepared: " + std::to_string(probe.iPreparedCount) + " ready, " +
						  std::to_string(probe.iFailedCount) + " failed, " + std::to_string(probe.iUnavailableCount) +
						  " unavailable.";
		}

		return true;
	}

	if (!probe.strBlockingFailure.empty())
	{
		Fail_Preview("Preview Effect preparation stopped: " + probe.strBlockingFailure);
		return false;
	}

	m_strStatus = "Preparing preview Effects; " + std::to_string(probe.iTargetCount - probe.iPendingCount) + "/" +
				  std::to_string(probe.iTargetCount) + " settled (" + std::to_string(probe.iFailedCount) + " failed, " +
				  std::to_string(probe.iUnavailableCount) + " unavailable); timeline is held at " +
				  std::to_string(Preview_ClockMs()) + " ms.";

	return false;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_BundlePreview
// 미리보기 요청에 맞는 모델 애니메이션과 샘플 시각을 결정한다.
const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* CKoukuSaydonPresentationPlayer::
	Resolve_PreviewAnimation(
		const BUNDLE_PREVIEW_MEMBER& member,
		const double localMs,
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE*& previous)
{
	const auto eligible = [&](const auto& row)
	{
		const auto window = member.cloneAnimationWindows.find(row.strOccurrenceId);

		return window == member.cloneAnimationWindows.end() ||
			   (localMs >= window->second.first && localMs < window->second.second);
	};
	const auto sampleMs = (std::clamp)(localMs, 0.0, double(member.durationMs));
	const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* selected = nullptr;
	previous = nullptr;

	// 판단 1. 샘플 시각에 도달했고 복제 배우의 활성 구간에도 들어오는 클립을 고른다. 조건에 맞는 자세가 없을 때만 후속
	// 대체 경로에서 찾는다.
	for (const auto& row : member.animations)
	{
		if (eligible(row) && sampleMs >= row.iPoseStartMs && localMs >= 0.0)
		{
			previous = selected;
			selected = &row;
		}
	}

	if (!selected)
	{
		for (const auto& row : member.animations)
		{
			if (eligible(row))
			{
				selected = &row;
				break;
			}
		}
	}

	return selected;
}

void CKoukuSaydonPresentationPlayer::Sync_PreviewSourceVisibility()
{
	// 판단 1. 미리보기 연출과 원본 객체가 동시에 잘못 표시되지 않도록 원본 가시 상태를 맞춘다.
	if (m_BundlePreviewMembers.empty())
	{
		return;
	}

	auto* level = CLevel_KoukuSaydonArena::Get_Active();
	vector<KOUKU_BOSS_PRESENTATION_VIEW> bosses;
	vector<KOUKU_CARD_PRESENTATION_VIEW> players;

	if (level)
	{
		level->Collect_KoukuPresentationViews(bosses, players);
	}

	Sync_PreviewSourceVisibility(bosses);
}

void CKoukuSaydonPresentationPlayer::Sync_PreviewSourceVisibility(
	const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses)
{
	for (auto& member : m_BundlePreviewMembers)
	{
		shared_ptr<CKoukuSaydon> replacement;

		// 판단 1. 분리·소환을 보여 주는 프리뷰 분신은 서버 권위 보스의 표현을 대체하지 않는다.
		if (m_bPreviewPlaying && !member.finiteActorLifetime && !member.sourceArchetypeId.empty())
		{
			for (const auto& boss : bosses)
			{
				if (!boss.iOwnerBossNetEntityId && boss.strArchetypeId == member.sourceArchetypeId)
				{
					replacement = boss.pNpc.lock();
					break;
				}
			}
		}

		const auto previous = member.suppressedSourceActor.lock();

		if (previous == replacement)
		{
			continue;
		}

		if (previous)
		{
			previous->Release_CompositionPreviewSuppression();
		}

		member.suppressedSourceActor = replacement;

		if (replacement)
		{
			replacement->Acquire_CompositionPreviewSuppression();
		}
	}
}

void CKoukuSaydonPresentationPlayer::Sample_BundlePreview()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Presentation.BundleSample");
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	Sync_PreviewSourceVisibility();

	if (!level || !m_bPreviewPlaying || !Prepare_PreviewEffects())
	{
		return;
	}

	uint32_t effectiveMs = Preview_ClockMs();

	if (!Resolve_PreviewCaptureClock(effectiveMs, effectiveMs))
	{
		const auto error = m_strStatus;

		Fail_Preview(error);
		return;
	}

	// 판단 1. 화면 커서는 정수 밀리초다. 캡처가 실제로 커서를 잡거나
	// 옮기는 경우만 내부 시계를 교체해 소수 밀리초를 보존한다.
	if (m_bPreviewCaptureClockHeld || effectiveMs != Preview_ClockMs())
	{
		m_fPreviewClockMs = effectiveMs;
	}

	string worldPreviewStatus;
	const auto targets = level->Get_CompositionWorldTargets();

	for (auto& member : m_BundlePreviewMembers)
	{
		const double localMs = m_fPreviewClockMs - double(member.offsetTicks) * 1000.0 / 30.0;

		if (member.finiteActorLifetime)
		{
			member.actor->Set_PresentationVisible(localMs >= 0.0 && localMs < member.durationMs);
		}

		const auto model = member.actor->Get_Model();
		(void)model->Set_RootMotionVerticalScale(
			member.rootMotion ? 0.f : float(member.pattern.fAnimationRootVerticalScale));

		const auto sampleMs = static_cast<float>((std::clamp)(localMs, 0.0, double(member.durationMs)));

		if (!Sample_BundlePreviewFacing(member, localMs))
		{
			Fail_Preview("Bundle root-motion sample or actor target is unavailable.");
			return;
		}

		array<double, 3u> bossPosition{};
		double bossYaw = 0.0;

		if (Sample_KoukuSaydonBossMotion(member.pattern, sampleMs, bossPosition, bossYaw))
		{
			(void)member.actor->Apply_NetworkState(
				{float(bossPosition[0]), float(bossPosition[1]), float(bossPosition[2])},
				float(bossYaw));
		}

		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* previousAnimation = nullptr;
		const auto* animation = Resolve_PreviewAnimation(member, localMs, previousAnimation);
		uint32_t animationIndex = member.initialAnimation;
		float ticks = member.initialTicks;

		if (animation)
		{
			for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
			{
				if (const auto* name = model->Get_AnimationName(i); name && animation->strRuntimeClip == name)
				{
					animationIndex = i;
					break;
				}
			}

			float oldTicks = 0.f, clipTicks = 0.f;
			model->Get_AnimationProgress(animationIndex, oldTicks, clipTicks);

			const float tps = model->Get_AnimationTickPerSecond(animationIndex);
			const float elapsed = (std::max)(0.f, sampleMs - animation->iStartOffsetMs);
			const float age = (std::min)(elapsed, float(animation->iPlayMs));
			double sourceMs = 0.0;

			if (!CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
					animation->iSourceStartMs,
					animation->iSourceEndMs,
					age,
					animation->fPlayRate,
					clipTicks * 1000.0 / tps,
					animation->strEndPolicy == "LOOP_TO_WINDOW",
					sourceMs))
			{
				Fail_Preview("Animation source range is outside the native clip.");
				return;
			}

			ticks = float(sourceMs * tps / 1000.0);
		}

		model->Set_Animation(animationIndex, false, 0.f);
		model->Set_AnimPaused(true);
		model->Set_AnimTrackPosition(animationIndex, ticks);
		model->Update_Animation(0.f);
		CModel::ANIMATION_TRANSITION_POSE logicPose;
		bool logicActive = false;
		string blendStatus;

		if (!CKoukuSaydonAnimationBlend::Sample_Pose(
				*model,
				member.pattern.AnimationBlendWindows,
				sampleMs,
				logicPose,
				logicActive,
				blendStatus) ||
			(logicActive && !model->Set_AnimationTransitionPose(logicPose)))
		{
			Fail_Preview("Logic animation blend failed: " + blendStatus);
			return;
		}

		if (!logicActive && animation && animation->iBlendInMs && previousAnimation)
		{
			CModel::ANIMATION_TRANSITION_POSE pose;
			pose.targetIndex = animationIndex;
			pose.targetTicks = ticks;
			pose.durationSeconds = animation->iBlendInMs * .001f;
			pose.elapsedSeconds = (sampleMs - animation->iStartOffsetMs) * .001f;
			pose.playRate = animation->fPlayRate;

			for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
			{
				if (previousAnimation->strRuntimeClip == model->Get_AnimationName(i))
				{
					pose.sourceIndex = i;
					break;
				}
			}

			float cursor = 0.f, sourceEnd = 0.f;

			if (pose.sourceIndex == UINT32_MAX || !model->Get_AnimationProgress(pose.sourceIndex, cursor, sourceEnd))
			{
				m_strStatus = "Animation blend source clip is unavailable.";
			}
			else
			{
				const float previousTps = model->Get_AnimationTickPerSecond(pose.sourceIndex);
				double previousMs = 0.0;

				if (!CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
						previousAnimation->iSourceStartMs,
						previousAnimation->iSourceEndMs,
						previousAnimation->iPlayMs,
						previousAnimation->fPlayRate,
						sourceEnd * 1000.0 / previousTps,
						previousAnimation->strEndPolicy == "LOOP_TO_WINDOW",
						previousMs))
				{
					Fail_Preview("Animation blend source range is outside the native clip.");
					return;
				}

				pose.sourceTicks = float(previousMs * previousTps / 1000.0);

				if (!model->Set_AnimationTransitionPose(pose))
				{
					m_strStatus = "Animation blend pose admission failed.";
				}
			}
		}

		for (const auto& box : member.pattern.WorldOccurrences)
		{
			if (m_bBundleWorldExternal && !member.finiteActorLifetime)
			{
				continue;
			}

			const auto world = std::find_if(
				m_PreviewDocument.Worlds.begin(),
				m_PreviewDocument.Worlds.end(),
				[&](const auto& value)
				{
					return value.strWorldId == box.strWorldId;
				});
			auto& player = member.session.previewWorlds.at(box.strOccurrenceId);
			auto worldTargets = targets;
			worldTargets.bossAnchor = [&member](
										  const string& archetype,
										  const string& bone,
										  CWorldSequencePlayer::PLAYER_ANCHOR& out,
										  string& status)
			{
				bool found = false;

				for (const auto& [id, world] : member.session.previewWorlds)
				{
					CWorldSequencePlayer::PLAYER_ANCHOR candidate;
					string failure;

					if (!world->Try_GetPresentationBossAnchor(archetype, bone, candidate, failure))
					{
						if (!failure.empty())
						{
							status = std::move(failure);
							return false;
						}

						continue;
					}

					if (found && candidate.bodyModel != out.bodyModel)
					{
						status = "Bundle cinematic World boss anchor is ambiguous: " + archetype;
						return false;
					}

					out = candidate;
					found = true;
				}

				if (found)
				{
					return true;
				}

				// 판단 2. member.actor의 멤버 Get_Model에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (archetype != CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(
									 member.pattern.strTargetBossPlacementId) ||
					!member.actor || !member.actor->Get_Transform())
				{
					status = "World Object Boss anchor does not match this preview actor: " + archetype;
					return false;
				}

				return CWorldSequencePlayer::Resolve_BossBoneAnchor(
					member.actor->Get_Model(),
					*member.actor->Get_Transform()->Get_WorldMatrixPtr(),
					bone,
					out,
					status);
			};
			worldTargets.objectEmissionAnchor = Make_WorldEmissionAnchor(member.pattern, *world, box);

			const auto span =
				player->Get_InstanceElapsedSpanMs(world->strSequenceInstanceId, box.fPlaybackSpeed, box.iDurationMs);

			if (localMs < box.iStartMs || localMs >= double(box.iStartMs) + span)
			{
				player->Stop_All(worldTargets, true);
				continue;
			}

			if (!player->Is_Playing(world->strSequenceInstanceId) && !player->Play(
																		 world->strSequenceInstanceId,
																		 worldTargets,
																		 box.fPlaybackSpeed,
																		 member.worldOffsets.at(box.strOccurrenceId),
																		 box.iDurationMs,
																		 WorldPlacementFromOccurrence(box)))
			{
				Fail_Preview("Bundle WORLD failed: " + box.strOccurrenceId + ": " + player->Get_Status());
				return;
			}

			if (!player->Seek_InstanceToMs(world->strSequenceInstanceId, float(localMs - box.iStartMs), worldTargets))
			{
				Fail_Preview("Bundle WORLD failed: " + box.strOccurrenceId + ": " + player->Get_Status());
				return;
			}
		}

		member.actor->Synchronize_WeaponPose();

		const float counterAge = localMs >= 0.0 && localMs < member.durationMs
									 ? Counter_AfterimageAgeSeconds(m_PreviewDocument, member.pattern, localMs)
									 : -1.f;

		member.actor->Set_CounterAfterimageEnabled(counterAge >= 0.f, counterAge);
		bool backstepAfterimage = false;
		CSkeletalAfterimage::SETTINGS afterimageSettings;
		const bool chargeAfterimage = localMs >= 0.0 && localMs < member.durationMs &&
									  Charge_AfterimageActive(
										  member.pattern,
										  float(localMs),
										  backstepAfterimage,
										  afterimageSettings,
										  m_bPreviewPaused ? -1.f : member.session.lastClockMs,
										  counterAge >= 0.f);

		member.actor->Set_ChargeAfterimageEnabled(
			chargeAfterimage,
			backstepAfterimage,
			float((std::max)(0.0, localMs) * .001),
			&afterimageSettings);

		if (m_bBundleWorldExternal && !member.finiteActorLifetime)
		{
			// 외부 WORLD는 오프셋이 0인 멤버 하나에만 허용한다.
			// 그 멤버의 몸체와 월드 소품·효과를 같은 시각으로 샘플한다.
			const auto actor = member.actor;
			const string actorArchetype(
				CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(member.pattern.strTargetBossPlacementId));
			const auto bossAnchor = [actor, actorArchetype](
										const string& archetype,
										const string& bone,
										CWorldSequencePlayer::PLAYER_ANCHOR& out,
										string& status)
			{
				if (archetype != actorArchetype || !actor || !actor->Get_Transform())
				{
					status = "World Object Boss anchor does not match this preview actor: " + archetype;
					return false;
				}

				return CWorldSequencePlayer::Resolve_BossBoneAnchor(
					actor->Get_Model(),
					*actor->Get_Transform()->Get_WorldMatrixPtr(),
					bone,
					out,
					status);
			};

			if (!level->Debug_SampleCompositionWorldPreview(
					m_PreviewBundleId,
					true,
					effectiveMs,
					worldPreviewStatus,
					bossAnchor))
			{
				Fail_Preview(worldPreviewStatus);
				return;
			}
		}

		ANIMATION_MODEL_TARGET_VIEW weaponView;
		const bool hasWeapon = member.actor->Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weaponView);

		if (localMs < 0.0 || localMs >= member.durationMs)
		{
			Stop_Session(member.session);
		}
		else
		{
			Sample(
				member.session,
				m_PreviewDocument,
				member.pattern,
				sampleMs,
				m_bPreviewPaused,
				*member.actor->Get_Transform()->Get_WorldMatrixPtr(),
				model,
				hasWeapon ? &weaponView : nullptr);
		}
	}

	Sample(
		m_PreviewSession,
		m_PreviewDocument,
		m_PreviewPattern,
		float(m_fPreviewClockMs),
		m_bPreviewPaused,
		m_PreviewPivot,
		nullptr);

	// 판단 3. Effect 준비 큐의 결과와 별개로, 다시 찾을 수 있는 WORLD 앵커의 대기 사유를 화면에 유지한다.
	if (!worldPreviewStatus.empty())
	{
		m_strStatus = std::move(worldPreviewStatus);
	}

	if (m_bPreviewCaptureClockHeld && Preview_ClockMs() == m_iPreviewCaptureBoundaryMs)
	{
		m_bPreviewCaptureBoundarySampled = true;
	}
}

// 외부에서 제공한 피벗 행렬과 기준 모델을 함께 저장하고 이후 미리보기가 이 기준을 사용할 수 있다고 표시한다.
void CKoukuSaydonPresentationPlayer::Set_PreviewPivot(
	const float4x4_t& pivot, const shared_ptr<Engine::CModel>& model)
{
	m_PreviewPivot = pivot;
	m_PreviewModel = model;
	m_bPreviewPivotReady = true;
}

bool CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock(uint32_t requestedMs, uint32_t& effectiveMs)
{
	effectiveMs = requestedMs;

	if (!m_bPreviewPlaying)
	{
		return true;
	}

	if (!Prepare_PreviewEffects())
	{
		effectiveMs = Preview_ClockMs();
		return m_bPreviewPlaying;
	}

	const bool wasHeld = m_bPreviewCaptureClockHeld;

	if (wasHeld)
	{
		requestedMs = m_iPreviewCaptureResumeMs;
	}

	if (!CPresentation_Manager::Get().Are_ScreenPostsEnabled())
	{
		m_bPreviewCaptureClockHeld = false;
		m_bPreviewCaptureBoundarySampled = false;
		m_bPreviewCaptureAllowed = true;
		m_iPreviewCaptureWaitFrames = 0u;
		effectiveMs = requestedMs;

		if (wasHeld)
		{
			m_PreviewSession.lastClockMs = -1.f;
		}

		return true;
	}

	optional<uint32_t> firstCaptureMs;
	// CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock의 owners에서 pattern, session를 함께 보관한다.
	struct CAPTURE_OWNER
	{
		const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern;
		SESSION* session;
		uint32_t offsetMs;
	};
	vector<CAPTURE_OWNER> owners{{&m_PreviewPattern, &m_PreviewSession, 0u}};

	// 판단 1. owners에 넣을 값은 m_BundlePreviewMembers의 각 항목에서 가져온다.
	for (auto& member : m_BundlePreviewMembers)
	{
		owners.push_back(
			{&member.pattern,
			 &member.session,
			 static_cast<uint32_t>((uint64_t(member.offsetTicks) * 1000u + 29u) / 30u)});
	}

	for (const auto& owner : owners)
	{
		for (const auto& box : owner.pattern->PresentationOccurrences)
		{
			const auto boxStartMs = owner.offsetMs + box.iStartMs;

			if (requestedMs < boxStartMs || double(requestedMs) >= double(boxStartMs) + box.iDurationMs)
			{
				continue;
			}

			const auto resource = std::find_if(
				m_PreviewDocument.PresentationResources.begin(),
				m_PreviewDocument.PresentationResources.end(),
				[&](const auto& value)
				{
					return value.strResourceId == box.strResourceId;
				});

			// 판단 2. m_PreviewDocument.PresentationResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (resource == m_PreviewDocument.PresentationResources.end() || resource->eKind != KIND::EFFECT ||
				(resource->strResourceKind != "V1_EFFECT" && resource->strResourceKind != "V1_ELEMENT"))
			{
				continue;
			}

			const auto document = CEffectCatalog::Find(resource->strAssetId);

			// 판단 3. document의 멤버 Elements에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!document)
			{
				continue; // 문서가 없는 경우의 실패 보고는 앞선 사용 승인 단계에서 처리한다.
			}

			for (const auto& element : document->Elements)
			{
				if (!element.bVisible || element.eKind != EFFECT_ELEMENT_KIND::SCREEN_POST ||
					!element.Detail.ScreenPost.bEnabled ||
					element.Detail.ScreenPost.eStatus != EFFECT_PRESENTATION_RUNTIME_STATUS::RECONSTRUCTED_PROFILE ||
					element.Detail.ScreenPost.eProfile != EFFECT_SCREEN_POST_PROFILE::SCENE_COLLAPSE_CAPTURE_V1 ||
					(!resource->strElementId.empty() && resource->strElementId != element.strElementId))
				{
					continue;
				}

				const double effectRate = Effect_SourceClockRate(*resource, box);
				const double sourceBeginMs = double(element.Detail.Timing.fStartDelaySeconds) * 1000.0;
				const double sourceFinishMs = sourceBeginMs + double(element.Detail.Timing.fLifeTimeSeconds) * 1000.0;
				const double sourceDelayMs = box.Effect.EffectSourceTimeKeys.empty()
												 ? (sourceBeginMs - box.Effect.iEffectSourceStartMs) / effectRate
												 : box.Effect_ElapsedTimeMs(sourceBeginMs);
				const double delayMs = (std::max)(0.0, sourceDelayMs);
				const double sourceEndMs = box.Effect.EffectSourceTimeKeys.empty()
											   ? (sourceFinishMs - box.Effect.iEffectSourceStartMs) / effectRate
											   : box.Effect_ElapsedTimeMs(sourceFinishMs);

				// 판단 4. sourceDelayMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (!std::isfinite(sourceDelayMs) || sourceEndMs <= 0.0 || delayMs >= box.iDurationMs)
				{
					continue;
				}

				// 초를 float로 표현하면 원래 정수 밀리초보다 마이크로초 미만만큼
				// 커질 수 있다. 올림 전에 이 오차를 빼 원래의 캡처 커서를 지킨다.
				const auto captureMs = static_cast<uint32_t>(boxStartMs + std::ceil(delayMs - 0.001));
				const double captureEndMs = double(boxStartMs) + sourceEndMs;

				if (captureMs > requestedMs || double(requestedMs) >= captureEndMs)
				{
					continue;
				}

				const auto row = owner.session->rows.find(box.strOccurrenceId);

				// 판단 5. row가 owner.session->rows의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (row != owner.session->rows.end())
				{
					if (row->second.failed)
					{
						m_strStatus = row->second.failureStatus;
						return false;
					}

					const HRESULT captureResult = CEffectPresentationService::Get_ScreenPostCaptureResult(
						{row->second.v1EffectHandle},
						element.strElementId);

					if (FAILED(captureResult))
					{
						m_strStatus = "Scene capture failed: " + box.strOccurrenceId + " / " + element.strElementId +
									  "; HRESULT=" + std::to_string(captureResult);
						return false;
					}

					if (CEffectPresentationService::Has_CapturedScreenPost(
							{row->second.v1EffectHandle},
							element.strElementId))
					{
						continue;
					}
				}

				if (!firstCaptureMs || captureMs < *firstCaptureMs)
				{
					firstCaptureMs = captureMs;
				}
			}
		}
	}

	m_bPreviewCaptureClockHeld = firstCaptureMs.has_value();

	if (firstCaptureMs)
	{
		if (!wasHeld)
		{
			m_iPreviewCaptureResumeMs = requestedMs;
		}

		const bool sameBoundary = wasHeld && m_iPreviewCaptureBoundaryMs == *firstCaptureMs;

		m_bPreviewCaptureAllowed = sameBoundary && m_bPreviewCaptureBoundarySampled;

		if (!sameBoundary)
		{
			m_bPreviewCaptureBoundarySampled = false;
			m_iPreviewCaptureWaitFrames = 0u;
		}

		m_iPreviewCaptureBoundaryMs = *firstCaptureMs;
		effectiveMs = *firstCaptureMs;

		if (++m_iPreviewCaptureWaitFrames > 120u)
		{
			m_strStatus = "Scene capture did not receive a renderable frame at " + std::to_string(effectiveMs) +
						  " ms within 120 preview updates. "
						  "Check the active WORLD and Screen Presentation Post, then restart Preview.";
			return false;
		}
	}
	else
	{
		effectiveMs = requestedMs;
		m_bPreviewCaptureBoundarySampled = false;
		m_bPreviewCaptureAllowed = true;
		m_iPreviewCaptureWaitFrames = 0u;
	}

	if (wasHeld || m_bPreviewCaptureClockHeld)
	{
		// 렌더 경계를 넘어 미뤄 둔 커서로 이동해도 같은
		// occurrence가 계속 재생된다. 캡처와 관찰한 앵커는 유지한다.
		m_PreviewSession.lastClockMs = -1.f;

		for (auto& member : m_BundlePreviewMembers)
		{
			member.session.lastClockMs = -1.f;
		}

		m_strCompletedPreviewPatternId.clear();
	}

	return true;
}

void CKoukuSaydonPresentationPlayer::Sample_Preview(
	uint32_t clockMs, bool playing, bool paused, const float4x4_t& pivot, const shared_ptr<Engine::CModel>& model)
{
	if (!playing)
	{
		Stop_Preview();
		return;
	}

	if (!m_bPreviewPlaying)
	{
		return;
	}

	Set_PreviewPivot(pivot, model);

	// 판단 1. MainApp은 매 프레임 화면의 정수 커서를 돌려준다. 실제 이동이
	// 없는 경우 누적 시계에 다시 쓰지 않아 밀리초 미만의 경과시간을 보존한다.
	if (!m_bOwnPreviewClock || m_bPreviewCaptureClockHeld || clockMs != Preview_ClockMs())
	{
		m_fPreviewClockMs = (std::min)(clockMs, m_iPreviewDurationMs);
	}

	m_bPreviewPaused = paused;
	ANIMATION_MODEL_TARGET_VIEW weaponView;
	const bool hasWeapon = CAnimationTargetService::Resolve_Model() == model &&
						   CAnimationTargetService::Resolve_ModelTarget(ANIMATION_BONE_TARGET::WEAPON, weaponView);

	Sample(
		m_PreviewSession,
		m_PreviewDocument,
		m_PreviewPattern,
		float(m_fPreviewClockMs),
		paused,
		pivot,
		model,
		hasWeapon ? &weaponView : nullptr);
	// Resolve_PreviewCaptureClock은 현재 캡처
	// occurrence만 검사한다. 다른 행의 실패는 해당 행에
	// 남겨 나중의 장면 캡처가 시퀀스 전체를 중단하지 않게 한다.
	Refresh_SharedPresentation();

	// 판단 2. 다음 Engine Update_Late에서 이 WORLD와 카메라의 가시성을 판정하고
	// 제출한다. 경계의 첫 렌더는 통과시키고 다음 렌더부터 캡처를 고정할 수 있다.
	if (m_bPreviewCaptureClockHeld && clockMs == m_iPreviewCaptureBoundaryMs)
	{
		m_bPreviewCaptureBoundarySampled = true;
	}
}

void CKoukuSaydonPresentationPlayer::Pause_Preview(bool paused)
{
	// 판단 1. 미리보기 진행 시계를 일시정지 상태로 전환한다.
	m_strCompletedPreviewPatternId.clear();
	m_bPreviewPaused = paused;

	if (!paused && m_bPreviewPlaying && m_iPreviewDurationMs && m_fPreviewClockMs >= m_iPreviewDurationMs)
	{
		Seek_Preview(0u);
	}

	for (const auto& member : m_BundlePreviewMembers)
	{
		for (const auto& [id, row] : member.session.rows)
		{
			if (row.effectHandle)
			{
				CEffectV2Runtime::Set_GroupPaused(row.effectHandle, paused);
			}

			if (row.soundHandle)
			{
				CGameInstance::Get().Pause_SoundCue(row.soundHandle, paused);
			}
		}
	}

	for (const auto& [id, row] : m_PreviewSession.rows)
	{
		if (row.effectHandle)
		{
			CEffectV2Runtime::Set_GroupPaused(row.effectHandle, paused);
		}

		if (row.soundHandle)
		{
			CGameInstance::Get().Pause_SoundCue(row.soundHandle, paused);
		}
	}
}

void CKoukuSaydonPresentationPlayer::Seek_Preview(uint32_t clockMs)
{
	m_bPreviewCaptureClockHeld = false;
	m_bPreviewCaptureBoundarySampled = false;
	m_bPreviewCaptureAllowed = true;
	m_iPreviewCaptureWaitFrames = 0u;

	for (const auto& [id, row] : m_PreviewSession.rows)
	{
		CEffectPresentationService::Set_ScreenPostCaptureAllowed({row.v1EffectHandle}, true);
	}

	m_strCompletedPreviewPatternId.clear();
	m_fPreviewClockMs = (std::min)(clockMs, m_iPreviewDurationMs);

	if (m_fPreviewClockMs >= m_iPreviewDurationMs)
	{
		Pause_Preview(true);
	}

	// 정지나 일시정지 중 커서를 움직여도 생성 이력과 고정 Effect의
	// 최초 앵커를 유지한다. 되감기는 V2 외부 시계가 처리한다.
	const auto prepare = [&](SESSION& session)
	{
		session.lastClockMs = -1.f;
		session.exactEffectSample = true;

		// 판단 1. session.rows에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 row에 이어 받는다.
		for (auto row = session.rows.begin(); row != session.rows.end();)
		{
			if (row->second.kind == KIND::EFFECT && !row->second.failed)
			{
				++row;
				continue;
			}

			if (row->second.effectHandle)
			{
				CEffectV2Runtime::Stop_Group(row->second.effectHandle);
			}

			if (row->second.v1EffectHandle)
			{
				CEffectPresentationService::Stop_WorldRoot({row->second.v1EffectHandle});
			}

			if (row->second.soundHandle)
			{
				CGameInstance::Get().Stop_SoundCue(row->second.soundHandle);
			}

			row = session.rows.erase(row);
		}
	};

	prepare(m_PreviewSession);

	for (auto& member : m_BundlePreviewMembers)
	{
		prepare(member.session);

		if (member.actor)
		{
			member.actor->Reset_AfterimageHistory();
		}
	}

	if (Preview_IsBundle())
	{
		Sample_BundlePreview();
	}

	// MainApp이 단일 패턴의 WORLD를 새 시각으로 먼저 샘플한 뒤 큐 핸들을 다시 만든다.
	Refresh_SharedPresentation();
}

// 미리보기 준비·샘플 실패를 기록하고 실패한 실행 상태를 정리한다.
void CKoukuSaydonPresentationPlayer::Fail_Preview(string status)
{
	const string patternId = Preview_IsBundle() ? m_PreviewBundleId : m_PreviewPattern.strPatternId;

	Stop_Preview();
	m_strFailedPreviewPatternId = patternId;
	m_strFailedPreviewStatus = std::move(status);
	m_strStatus = m_strFailedPreviewStatus;
}

bool CKoukuSaydonPresentationPlayer::Consume_FailedPreview(string& patternId, string& status)
{
	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_strFailedPreviewPatternId.empty())
	{
		return false;
	}

	patternId = std::move(m_strFailedPreviewPatternId);
	status = std::move(m_strFailedPreviewStatus);
	m_strFailedPreviewPatternId.clear();
	m_strFailedPreviewStatus.clear();

	return true;
}

bool CKoukuSaydonPresentationPlayer::Consume_CompletedPreview(string& patternId)
{
	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_strCompletedPreviewPatternId.empty())
	{
		return false;
	}

	patternId = std::move(m_strCompletedPreviewPatternId);
	Stop_Preview();

	return true;
}

// 미리보기에 속한 객체와 재생 상태를 정리하고 세션을 멈춘다.
void CKoukuSaydonPresentationPlayer::Stop_Preview()
{
	m_bServerSequenceClock = false;
	Clear_LogicPreview();

	// 판단 1. 묶음 재생이 레벨의 월드 미리보기를 빌렸으면 중지 때 그 재생기도 함께 멈춘다. 내부 시계만 초기화하면 무대
	// 객체가 다음 미리보기까지 움직일 수 있다.
	if (m_bBundleWorldExternal)
	{
		if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
		{
			level->Debug_StopCompositionWorldPreview();
		}
	}

	m_bBundleWorldExternal = false;
	m_strCompletedPreviewPatternId.clear();
	m_strFailedPreviewPatternId.clear();
	m_strFailedPreviewStatus.clear();
	++m_iPreviewGeneration;
	m_bModelReferencePreview = false;
	Release_BundlePreviewMembers(m_BundlePreviewMembers);
	m_PreviewBundleId.clear();
	Stop_Session(m_PreviewSession);
	m_bPreviewPlaying = false;
	m_bOwnPreviewClock = false;
	m_bPreviewClockAwaitingFirstUpdate = false;
	m_bPreviewPreparationQueued = false;
	m_PreviewPreparationTargets.clear();
	m_bPreviewCaptureClockHeld = false;
	m_bPreviewCaptureBoundarySampled = false;
	m_bPreviewCaptureAllowed = true;
	m_iPreviewCaptureResumeMs = m_iPreviewCaptureBoundaryMs = m_iPreviewCaptureWaitFrames = 0u;
	m_bPreviewPaused = false;
	m_bPreviewPivotReady = false;
	m_bColliderResourcePreview = false;
	m_PreviewModel.reset();
	Refresh_SharedPresentation();
}

void CKoukuSaydonPresentationPlayer::Sync_MazeMark(CARD& mark, const string& asset, const float4x4_t& pivot)
{
	if (!IsCardMazeMarkGroup(asset))
	{
		// 판단 1. 빙고와 일반 바닥 표식은 기존과 같이 생성 시도를 한 번만 한다.
		if (mark.assetId != asset)
		{
			if (mark.handle)
			{
				CEffectV2Runtime::Stop_Group(mark.handle);
			}

			mark = {};
			mark.assetId = asset;
			shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> effects;

			if (Ensure_EffectResource("GROUP", asset, effects))
			{
				if (const auto* group = effects->Find_Group(asset))
				{
					EFFECT_V2_GROUP_PLAYBACK_DESC playback;
					playback.PivotWorld = pivot;
					playback.fDurationSeconds = 0.f;
					playback.bProductOwned = true;
					mark.handle = CEffectV2Runtime::Play_Group(*group, effects, playback, m_Device, m_Context);
				}
			}

			if (!mark.handle)
			{
				m_strStatus = "Maze floor mark unavailable: " + asset;
			}
		}

		if (mark.handle)
		{
			CEffectV2Runtime::Set_GroupPivot(mark.handle, pivot);
			string failure;

			if (CEffectV2Runtime::Consume_GroupFailure(mark.handle, failure))
			{
				CEffectV2Runtime::Stop_Group(mark.handle);
				mark.handle = 0u;
				m_strStatus = "Maze floor mark failed: " + asset + ": " + failure;
			}
		}

		return;
	}

	if (mark.assetId != asset)
	{
		if (mark.handle)
		{
			CEffectV2Runtime::Stop_Group(mark.handle);
		}

		mark = {};
		mark.assetId = asset;
	}

	const auto generation = CEffectV2Runtime::Cache_Generation();
	const auto nowMs = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
			.count());

	mark.mazeRetry.ObserveGeneration(generation);

	if (mark.handle)
	{
		CEffectV2Runtime::Set_GroupPivot(mark.handle, pivot);
		string failure;

		if (!CEffectV2Runtime::Consume_GroupFailure(mark.handle, failure))
		{
			return;
		}

		CEffectV2Runtime::Stop_Group(mark.handle);
		mark.handle = 0u;
		mark.mazeRetry.Defer(nowMs);
		m_strStatus = "Maze floor mark failed: " + asset + ": " + failure;
		return;
	}

	if (!mark.mazeRetry.TryBegin(nowMs))
	{
		return;
	}

	const string resourceKey = "GROUP:" + asset;

	if (mark.mazeRetry.attempts > 1u)
	{
		// 같은 표식 occurrence와 세대에서 해당 리소스만 최대 두 번 다시 읽는다.
		m_EffectResourceFailures.erase(resourceKey);
		m_EffectResources.erase(resourceKey);
	}

	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> effects;

	if (!Ensure_EffectResource("GROUP", asset, effects))
	{
		const string reason = m_strStatus;

		m_strStatus = "Maze floor mark unavailable: " + asset + ": " + reason;
		return;
	}

	const auto* group = effects ? effects->Find_Group(asset) : nullptr;

	if (!group)
	{
		m_strStatus = "Maze floor mark group missing from snapshot: " + asset;
		return;
	}

	EFFECT_V2_GROUP_PLAYBACK_DESC playback;
	playback.PivotWorld = pivot;
	playback.fDurationSeconds = 0.f;
	playback.bProductOwned = true;
	mark.handle = CEffectV2Runtime::Play_Group(*group, effects, playback, m_Device, m_Context);

	// 판단 2. 생성한 핸들이 다음 프레임에 실패할 수도 있으므로 여기서 시도 횟수를 초기화하지 않는다.
	if (!mark.handle)
	{
		m_strStatus = "Maze floor mark spawn failed: " + asset + ": " + CEffectV2Runtime::Last_Error();
	}
}

void CKoukuSaydonPresentationPlayer::Update_MazeMarks(const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	const auto suitName = [](MECHANIC_CARD_SYMBOL suit) -> const char*
	{
		switch (suit)
		{
		case MECHANIC_CARD_SYMBOL::HEART:
			return "heart";
		case MECHANIC_CARD_SYMBOL::SPADE:
			return "spade";
		case MECHANIC_CARD_SYMBOL::CLUB:
			return "club";
		case MECHANIC_CARD_SYMBOL::DIAMOND:
			return "diamond";
		default:
			return nullptr;
		}
	};
	const auto groundPivot = [](const float4x4_t& world)
	{
		// 문양에는 위치만 적용한다. 캐릭터의 스케일과 yaw로 바닥 문양의 크기나 방향을 바꾸지 않는다.
		float4x4_t pivot;

		XMStoreFloat4x4(&pivot, XMMatrixTranslation(world._41, world._42 + .02f, world._43));
		return pivot;
	};
	set<uint32_t> livePlayers, liveTargets, liveExits;
	bool mazeActive = false;

	for (const auto& view : players)
	{
		const auto& s = view.Snapshot;

		if (!s.iCurrentHp || s.eCardMazeRole == CARD_MAZE_ROLE::NONE || (s.CardMaze.flags & 8u))
		{
			continue;
		}

		mazeActive = true;

		// 판단 1. 카드 미로의 망원경 담당자는 오래된 Debug 스냅샷에도 문양을 표시하지 않는다. 추적자만 문양 대상이다.
		if (s.eCardMazeRole != CARD_MAZE_ROLE::HUNTER)
		{
			continue;
		}

		const char* suit = suitName(s.eCardMazeSuit);

		if (!suit)
		{
			continue;
		}

		if (!(s.CardMaze.flags & 2u) && !s.CardMaze.transferStartTick)
		{
			// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto character = view.pCharacter.lock(); character && character->Get_Transform())
			{
				livePlayers.insert(s.iNetEntityId);
				Sync_MazeMark(
					m_MazePlayerMarks[s.iNetEntityId],
					string("cardmaze.mark.") + suit,
					groundPivot(*character->Get_Transform()->Get_WorldMatrixPtr()));
			}
		}

		if ((s.CardMaze.flags & 4u) && !s.CardMaze.transferStartTick)
		{
			liveExits.insert(s.iNetEntityId);
			float4x4_t pivot;

			XMStoreFloat4x4(&pivot, XMMatrixTranslation(s.CardMaze.exitX, s.CardMaze.exitY + .02f, s.CardMaze.exitZ));
			Sync_MazeMark(m_MazeExits[s.iNetEntityId], string("cardmaze.exit.") + suit, pivot);
		}
	}

	if (const auto* arena = CLevel_KoukuSaydonArena::Get_Active(); mazeActive && arena)
	{
		vector<KOUKU_MAZE_TARGET_VIEW> targets;
		arena->Collect_KoukuMazeTargets(targets);

		for (const auto& target : targets)
		{
			const char* suit = nullptr;

			if (target.archetypeId == "MONSTER_KOUKU_CARD_HEART")
			{
				suit = "heart";
			}
			else if (target.archetypeId == "MONSTER_KOUKU_CARD_SPADE")
			{
				suit = "spade";
			}
			else if (target.archetypeId == "MONSTER_KOUKU_CARD_CLUB")
			{
				suit = "club";
			}
			else if (target.archetypeId == "MONSTER_KOUKU_CARD_DIAMOND")
			{
				suit = "diamond";
			}

			const auto npc = target.npc.lock();

			if (!suit || !npc || !npc->Get_Transform())
			{
				continue;
			}

			liveTargets.insert(target.entityId);
			Sync_MazeMark(
				m_MazeTargetMarks[target.entityId],
				string("cardmaze.mark.") + suit,
				groundPivot(*npc->Get_Transform()->Get_WorldMatrixPtr()));
		}
	}

	const auto removeStale = [](auto& marks, const auto& live)
	{
		// 판단 3. marks에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 i에 이어 받는다.
		for (auto i = marks.begin(); i != marks.end();)
		{
			if (live.contains(i->first))
			{
				++i;
				continue;
			}

			if (i->second.handle)
			{
				CEffectV2Runtime::Stop_Group(i->second.handle);
			}

			i = marks.erase(i);
		}
	};

	/* 빙고 망치는 휩쓰는 네 방향별 World Sequence
       템플릿과 앵커별 인스턴스를 쓴다. 서버가 앵커를 뽑을 때
       인스턴스를 지정하므로 여기서 망치 자세를 만들지 않는다. */
	removeStale(m_MazePlayerMarks, livePlayers);
	removeStale(m_MazeTargetMarks, liveTargets);
	removeStale(m_MazeExits, liveExits);
}

// 빙고 보드 폭탄의 복제·재생 상태에 맞춰 폭탄 연출을 갱신한다.
void CKoukuSaydonPresentationPlayer::Update_BingoBombs(
	float dt, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players)
{
	constexpr const char* motionId = "world.sequence.instance.kouku.bingo.bomb.marked";
	const vector<string> effectTargets{"effect.kouku.gate3.showtime.bomb.fuse"};
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto& board = CCombatHUDViewModel::Get().Get_BingoBoard();

	if (!arena || !board.iBombCount)
	{
		m_BingoBombs.clear();
		return;
	}

	std::erase_if(
		m_BingoBombs,
		[&](const auto& row)
		{
			return row.first < 0 || row.first >= board.iBombCount ||
				   board.Bombs[row.first].ePhase != BINGO_BOMB_PHASE::MARKED ||
				   board.Bombs[row.first].iCarrierNetEntityId != row.second.carrierId;
		});
	bool marked = false;

	for (uint8_t index = 0; index < board.iBombCount; ++index)
	{
		marked |= board.Bombs[index].ePhase == BINGO_BOMB_PHASE::MARKED;
	}

	if (!marked)
	{
		return;
	}

	const auto& source = arena->Get_WorldSequenceDocument();
	auto targets = arena->Get_CompositionWorldTargets();

	if (!m_BingoBombWorldDocument || m_BingoBombWorldDocument->Get_Revision() != source.Get_Revision())
	{
		auto staged = std::make_shared<CWorldSequenceDocument>();
		string status;

		if (!source.Build_PlaybackSubset({motionId}, *staged, status))
		{
			m_strStatus = "Bingo bomb motion unavailable: " + status;
			return;
		}

		vector<string> queued;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(effectTargets, queued, status))
		{
			m_strStatus = "Bingo bomb fuse unavailable: " + status;
			return;
		}

		m_BingoBombWorldDocument = std::move(staged);
	}

	const auto ready = CEffectPresentationService::Get_ProductCuePreparationProbe(effectTargets);

	if (!Is_ProductPrewarmTargetActivationReady(ready))
	{
		return;
	}

	const auto generation =
		CEffectV2Runtime::Cache_Generation() ^ (static_cast<uint64_t>(source.Get_Revision()) << 32u);
	const auto nowMs = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
			.count());
	set<int32_t> live;

	for (uint8_t index = 0; index < board.iBombCount; ++index)
	{
		const auto& bomb = board.Bombs[index];

		if (bomb.ePhase != BINGO_BOMB_PHASE::MARKED)
		{
			continue;
		}

		shared_ptr<CCharacter> carrier;

		for (const auto& view : players)
		{
			if (view.Snapshot.iNetEntityId == bomb.iCarrierNetEntityId && view.Snapshot.iCurrentHp)
			{
				carrier = view.pCharacter.lock();
				break;
			}
		}

		// 판단 1. carrier의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!carrier || !carrier->Get_Transform())
		{
			continue;
		}

		live.insert(index);
		auto& mark = m_BingoBombs[index];

		if (mark.carrierId != bomb.iCarrierNetEntityId)
		{
			mark = {};
			mark.carrierId = bomb.iCarrierNetEntityId;
		}

		mark.retry.ObserveGeneration(generation);

		const auto& world = *carrier->Get_Transform()->Get_WorldMatrixPtr();
		CWorldSequencePlayer::OBJECT_PLACEMENT placement;
		placement.position = {world._41, world._42, world._43};

		if (mark.player)
		{
			if (mark.player->Set_ObjectPlacement(motionId, placement, targets))
			{
				mark.player->Update((std::max)(0.f, dt), targets);

				if (mark.player->Is_Playing(motionId))
				{
					continue;
				}
			}

			m_strStatus = "Bingo bomb playback failed: " + mark.player->Get_Status();
			mark.player.reset();
			mark.retry.Defer(nowMs);
		}

		if (!mark.retry.TryBegin(nowMs))
		{
			continue;
		}

		auto staged = std::make_unique<CWorldSequencePlayer>();
		string status;

		if (!staged->Set_Document(*m_BingoBombWorldDocument, targets, status) ||
			!staged->Play(motionId, targets, 1.f, {}, 0u, placement) ||
			!staged->Seek_InstanceToMs(motionId, 0.f, targets))
		{
			m_strStatus = "Bingo bomb start failed: " + (status.empty() ? staged->Get_Status() : status);
			mark.retry.Defer(nowMs);
			continue;
		}

		mark.player = std::move(staged);
		mark.retry = {};
	}

	std::erase_if(
		m_BingoBombs,
		[&](const auto& row)
		{
			return !live.contains(row.first);
		});
}

void CKoukuSaydonPresentationPlayer::Update_BingoMarks(float dt)
{
	const auto& board = CCombatHUDViewModel::Get().Get_BingoBoard();

	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	if (!arena || board.iWhiteMask == 0u)
	{
		m_BingoMarks.clear();
		return;
	}

	auto targets = arena->Get_CompositionWorldTargets();
	const auto& source = arena->Get_WorldSequenceDocument();
	static constexpr const char* objectId = "world.object.kouku.bingo_skull";
	static constexpr const char* flipId = "world.object.instance.kouku.bingo_skull.flip";
	static constexpr const char* whiteId = "world.object.instance.kouku.bingo_skull.white";
	static constexpr const char* redId = "world.object.instance.kouku.bingo_skull.red";
	static constexpr const char* redFlipId = "world.object.instance.kouku.bingo_skull.red_flip";

	if (!m_BingoWorldDocument || m_BingoWorldDocument->Get_Revision() != source.Get_Revision())
	{
		// 레벨이 준비한 CModel 풀을 공유하도록 원본 revision을 유지한다.
		// 25칸에 관계없는 연출을 복제하지 않도록 셀에 필요한 정의만 남긴다.
		auto staged = std::make_shared<CWorldSequenceDocument>(source);
		std::erase_if(
			staged->Get_ObjectResources(),
			[](const auto& row)
			{
				return row.objectId != objectId;
			});
		std::erase_if(
			staged->Get_Instances(),
			[](const auto& row)
			{
				return row.instanceId != flipId && row.instanceId != whiteId && row.instanceId != redId &&
					   row.instanceId != redFlipId;
			});
		set<string> templates;

		for (const auto& row : staged->Get_Instances())
		{
			templates.insert(row.templateId);
		}

		std::erase_if(
			staged->Get_Templates(),
			[&](const auto& row)
			{
				return !templates.contains(row.sequenceId);
			});
		WORLD_SEQUENCE_PLACEMENT_MAP placements;
		WORLD_SEQUENCE_DEPLOY_MAP deploy;
		string error;

		if (!staged->Find_ObjectResource(objectId) || !staged->Find_Instance(flipId) ||
			!staged->Find_Instance(whiteId) || !staged->Find_Instance(redId) || !staged->Find_Instance(redFlipId) ||
			!staged->Validate(placements, deploy, error))
		{
			m_strStatus = "Bingo skull Object motions unavailable: " + error;
			return;
		}

		m_BingoWorldDocument = std::move(staged);
	}

	const auto generation =
		CEffectV2Runtime::Cache_Generation() ^ (static_cast<uint64_t>(source.Get_Revision()) << 32u);
	const auto nowMs = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
			.count());

	for (int32_t cell = 0; cell < LostArk::Shared::KOUKU_BINGO_CELL_COUNT; ++cell)
	{
		const auto bit = 1u << cell;

		if (!(board.iWhiteMask & bit))
		{
			continue;
		}

		const bool red = (board.iRedMask & bit) != 0u;
		auto& mark = m_BingoMarks[cell];
		mark.retry.ObserveGeneration(generation);

		if (mark.player)
		{
			// 색 교체가 실패하면 다시 시도할 때까지 이전 셀 애니메이션을 계속 갱신한다.
			mark.player->Update((std::max)(0.f, dt), targets);

			if (!mark.player->Is_Playing(mark.instanceId))
			{
				m_strStatus = "Bingo skull Object playback failed: " + mark.player->Get_Status();
				mark.player.reset();
				mark.instanceId.clear();
				mark.retry.Defer(nowMs);
				continue;
			}

			if (mark.red == red)
			{
				continue;
			}
		}

		if (!mark.retry.TryBegin(nowMs))
		{
			continue;
		}

		// 빈 칸에서 빨강으로 바뀔 때도 새로 칠한 칸은 원래 타일
		// 회전을 재생한 뒤 저장된 NEXT 유지 동작으로 넘어간다.
		const string motion = red ? redFlipId : (mark.player ? whiteId : flipId);
		CWorldSequencePlayer::OBJECT_PLACEMENT placement;
		placement.position = {
			LostArk::Shared::Kouku_BingoCellCenterX(cell),
			.02f,
			LostArk::Shared::Kouku_BingoCellCenterZ(cell)};

		if (mark.player && mark.player->Get_Document().Get_Revision() == m_BingoWorldDocument->Get_Revision())
		{
			// 판단 1. 준비된 문서와 모델은 재사용하되 새 인스턴스의 첫
			// 샘플이 성공해야 이전 색을 놓는다. 같은 인스턴스에서
			// 모션만 바꾸면 이전 유지 효과가 300초 동안 남는다.
			if (!mark.player->Play(motion, targets, 1.f, {}, 0u, placement) ||
				!mark.player->Seek_InstanceToMs(motion, 0.f, targets))
			{
				m_strStatus = "Bingo skull Object change failed: " + mark.player->Get_Status();
				mark.player->Stop_Instance(motion, targets, true);
				mark.retry.Defer(nowMs);
				continue;
			}

			mark.player->Stop_Instance(mark.instanceId, targets, true);
			mark.instanceId = motion;
			mark.red = red;
			mark.retry = {};
			continue;
		}

		auto staged = std::make_unique<CWorldSequencePlayer>();
		string error;

		if (!staged->Set_Document(*m_BingoWorldDocument, targets, error) ||
			!staged->Play(motion, targets, 1.f, {}, 0u, placement) || !staged->Seek_InstanceToMs(motion, 0.f, targets))
		{
			m_strStatus = "Bingo skull Object start failed: " + (error.empty() ? staged->Get_Status() : error);
			mark.retry.Defer(nowMs);
			continue;
		}

		// 새 타일의 원본 효과가 실제로 시작한 뒤 셀의 색과 재생 인스턴스를 함께 교체한다.
		mark.player = std::move(staged);
		mark.instanceId = motion;
		mark.red = red;
		mark.retry = {};
	}

	// 판단 2. m_BingoMarks에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_BingoMarks.begin(); it != m_BingoMarks.end();)
	{
		if (board.iWhiteMask & (1u << it->first))
		{
			++it;
			continue;
		}

		it = m_BingoMarks.erase(it); // WorldSequence 플레이어를 놓으면 남은 효과와 복제 오브젝트도 소멸자에서 정리한다.
	}
}

// 기존 쿠크 연출·미리보기 세션의 상태를 초기화한다.
void CKoukuSaydonPresentationPlayer::Reset()
{
	for (auto& [id, stage] : m_ExternalStageEnvironments)
	{
		Stop_Session(stage.session);
	}

	m_ExternalStageEnvironments.clear();

	for (const auto& [id, owner] : m_CounterAfterimageOwners)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto npc = owner.lock())
		{
			npc->Set_CounterAfterimageEnabled(false);
		}
	}

	m_CounterAfterimageOwners.clear();
	m_LightPlayerPivots.clear();
	m_LightBossFollowers.clear();
	m_ProductRunPreparation = {};

	for (auto& [id, session] : m_TargetedCombatSessions)
	{
		Stop_Session(session.playback);
		Stop_Session(session.sourceBossPlayback);
	}

	m_TargetedCombatSessions.clear();
	m_ContactCombatEffects.clear();
	m_TargetedCombatVisuals.clear();
	Stop_Session(m_FearSession);
	m_FearSession.key.clear();
	m_strCompletedFearKey.clear();
	m_QueuedV1Effects.clear();

	for (auto& [id, session] : m_BossSessions)
	{
		Stop_Session(session);
	}

	for (auto& [id, session] : m_ChildBossSessions)
	{
		Stop_Session(session);
	}

	m_BossSessions.clear();
	Clear_ProductTails();
	m_CancelledBossSessionKeys.clear();
	m_CancelledChildSessionKeys.clear();
	m_ChildBossSessions.clear();

	for (auto& [id, session] : m_MarioEntrySessions)
	{
		Stop_Session(session);
	}

	m_MarioEntrySessions.clear();
	Stop_Session(m_ProductBundleSession);

	for (const auto& [id, card] : m_Cards)
	{
		if (card.handle)
		{
			CEffectV2Runtime::Stop_Group(card.handle);
		}
	}

	m_Cards.clear();

	for (auto& [id, visual] : m_DiceBindVisuals)
	{
		Stop_Session(visual.session);
	}

	m_DiceBindVisuals.clear();

	for (auto& [id, mark] : m_MarioMarks)
	{
		Stop_Session(mark.session);
	}

	m_MarioMarks.clear();
	m_BingoMarks.clear();
	m_BingoWorldDocument.reset();
	m_BingoBombs.clear();
	m_BingoBombWorldDocument.reset();

	for (const auto& [id, exit] : m_MazeExits)
	{
		if (exit.handle)
		{
			CEffectV2Runtime::Stop_Group(exit.handle);
		}
	}

	m_MazeExits.clear();

	for (auto* marks : {&m_MazePlayerMarks, &m_MazeTargetMarks})
	{
		for (const auto& [id, mark] : *marks)
		{
			if (mark.handle)
			{
				CEffectV2Runtime::Stop_Group(mark.handle);
			}
		}

		marks->clear();
	}

	m_ColliderDebugOverrides.clear();
	Stop_Preview();
	Restore_Scene();
}

// 직접 호출 · CDevTool_Manager::Update_PresentationResourceRequest(SequencerPreviewRequests.cpp)
// 재생 중인 미리보기에서 지정 occurrenceId의 월드 박스가 현재 시각에 활성인지 확인한다. 모델 참조 전용 미리보기는 제외한다.
bool CKoukuSaydonPresentationPlayer::Preview_HasActiveWorldBox(const string_view occurrenceId) const
{
	if (occurrenceId.empty() || !m_bPreviewPlaying || m_bModelReferencePreview)
	{
		return false;
	}

	const auto contains = [&](const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
							  const SESSION& session,
							  const double clockMs,
							  const bool bundle)
	{
		const auto box = std::find_if(
			pattern.WorldOccurrences.begin(),
			pattern.WorldOccurrences.end(),
			[&](const auto& value)
			{
				return value.strOccurrenceId == occurrenceId && clockMs >= value.iStartMs &&
					   clockMs < double(value.iStartMs) + value.iDurationMs;
			});

		// 판단 1. pattern.WorldOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (box == pattern.WorldOccurrences.end())
		{
			return false;
		}

		if (!bundle)
		{
			const auto* level = CLevel_KoukuSaydonArena::Get_Active();

			return level && level->Debug_HasVisibleCompositionWorldBox(occurrenceId);
		}

		const auto world = std::find_if(
			m_PreviewDocument.Worlds.begin(),
			m_PreviewDocument.Worlds.end(),
			[&](const auto& value)
			{
				return value.strWorldId == box->strWorldId;
			});
		const auto player = session.previewWorlds.find(box->strOccurrenceId);
		float4x4_t pivot;

		return world != m_PreviewDocument.Worlds.end() && player != session.previewWorlds.end() &&
			   player->second->Try_GetObjectPivot(world->strSequenceInstanceId, pivot);
	};

	if (contains(m_PreviewPattern, m_PreviewSession, m_fPreviewClockMs, false))
	{
		return true;
	}

	for (const auto& member : m_BundlePreviewMembers)
	{
		if (contains(
				member.pattern,
				member.session,
				m_fPreviewClockMs - double(member.offsetTicks) * 1000.0 / 30.0,
				true))
		{
			return true;
		}
	}

	return false;
}

void CKoukuSaydonPresentationPlayer::Refresh_WorldPlacementAuthoring(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	auto* level = CLevel_KoukuSaydonArena::Get_Active();

	if (!level || !m_bPreviewPlaying || m_bModelReferencePreview)
	{
		return;
	}

	const auto targets = level->Get_CompositionWorldTargets();
	const auto refresh = [&](KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, SESSION& session, const bool bundle)
	{
		const auto source = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& value)
			{
				return value.strPatternId == pattern.strPatternId;
			});
		const bool placementPreview = pattern.strPatternId == "preview.kouku.resource";

		// 판단 1. document.Patterns의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (!placementPreview && (source == document.Patterns.end() || !source->strLoadError.empty()))
		{
			return false;
		}

		bool changed = false;

		for (auto& box : pattern.WorldOccurrences)
		{
			// 미리보기용 임시 패턴도 저작본의 strOccurrenceId를 유지한다. 이 ID로 원본 패턴을 찾아 해당 배치의 편집값을 읽는다.
			const auto owner = placementPreview
								   ? std::find_if(
										 document.Patterns.begin(),
										 document.Patterns.end(),
										 [&](const auto& value)
										 {
											 return value.strLoadError.empty() &&
													std::any_of(
														value.WorldOccurrences.begin(),
														value.WorldOccurrences.end(),
														[&](const auto& row)
														{
															return row.strOccurrenceId == box.strOccurrenceId;
														});
										 })
								   : source;

			// 판단 2. document.Patterns의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (owner == document.Patterns.end())
			{
				continue;
			}

			const auto edited = std::find_if(
				owner->WorldOccurrences.begin(),
				owner->WorldOccurrences.end(),
				[&](const auto& value)
				{
					return value.strOccurrenceId == box.strOccurrenceId && value.strWorldId == box.strWorldId;
				});

			if (edited == owner->WorldOccurrences.end() || box.Placement == edited->Placement)
			{
				continue;
			}

			const auto placement = WorldPlacementFromOccurrence(*edited);
			string status;
			bool applied = false;

			if (bundle)
			{
				const auto world = std::find_if(
					m_PreviewDocument.Worlds.begin(),
					m_PreviewDocument.Worlds.end(),
					[&](const auto& value)
					{
						return value.strWorldId == box.strWorldId;
					});
				const auto player = session.previewWorlds.find(box.strOccurrenceId);

				if (world != m_PreviewDocument.Worlds.end() && player != session.previewWorlds.end())
				{
					applied = player->second->Validate_ObjectPlacement(world->strSequenceInstanceId, placement, status);

					if (applied && player->second->Is_Playing(world->strSequenceInstanceId))
					{
						applied = player->second->Set_ObjectPlacement(world->strSequenceInstanceId, placement, targets);

						if (!applied)
						{
							status = player->second->Get_Status();
						}
					}
				}
			}
			else
			{
				applied = level->Debug_SetCompositionWorldPlacement(box.strOccurrenceId, placement, status);
			}

			if (!applied)
			{
				m_strStatus = "WORLD placement preview kept its previous pose: " + box.strOccurrenceId + "; " + status;
				continue;
			}

			box.Placement = edited->Placement;
			changed = true;
		}

		return changed;
	};

	(void)refresh(m_PreviewPattern, m_PreviewSession, false);
	bool bundleChanged = false;

	for (auto& member : m_BundlePreviewMembers)
	{
		bundleChanged |= refresh(member.pattern, member.session, true);
	}

	if (bundleChanged)
	{
		Sample_BundlePreview();
	}
}

// 현재 선택과 재생 시각 기준으로 편집 중인 콜라이더 지오메트리를 다시 준비한다.
void CKoukuSaydonPresentationPlayer::Refresh_ColliderAuthoring(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, uint64_t generation)
{
	if (m_iColliderAuthoringGeneration == generation)
	{
		return;
	}

	m_iColliderAuthoringGeneration = generation;
	m_ColliderDebugOverrides.clear();

	for (const auto& pattern : document.Patterns)
	{
		for (const auto& box : pattern.PresentationOccurrences)
		{
			m_ColliderDebugOverrides.emplace(box.strOccurrenceId, box.bDebugRender);
		}
	}

	if (!m_bPreviewPlaying)
	{
		return;
	}

	Refresh_WorldPlacementAuthoring(document);
	bool changed = false;

	for (auto& box : m_PreviewPattern.PresentationOccurrences)
	{
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&box](const auto& value)
			{
				return value.strResourceId == box.strResourceId && value.eKind == KIND::COLLIDER;
			});

		// 판단 1. document.PresentationResources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (resource == document.PresentationResources.end())
		{
			continue;
		}

		const auto old = std::find_if(
			m_PreviewDocument.PresentationResources.begin(),
			m_PreviewDocument.PresentationResources.end(),
			[&box](const auto& value)
			{
				return value.strResourceId == box.strResourceId;
			});

		if (old != m_PreviewDocument.PresentationResources.end() && *old != *resource)
		{
			*old = *resource;
			changed = true;
		}

		for (const auto& pattern : document.Patterns)
		{
			const auto source = std::find_if(
				pattern.PresentationOccurrences.begin(),
				pattern.PresentationOccurrences.end(),
				[&box](const auto& value)
				{
					return value.strOccurrenceId == box.strOccurrenceId;
				});

			if (source == pattern.PresentationOccurrences.end())
			{
				continue;
			}

			auto staged = *source;

			if (m_bColliderResourcePreview)
			{
				staged.iStartMs = 0u;
			}

			if (box != staged)
			{
				box = std::move(staged);
				changed = true;
			}

			break;
		}
	}

	if (changed)
	{
		m_PreviewDocument.Worlds = document.Worlds;

		if (m_bColliderResourcePreview && !m_PreviewPattern.Stages.empty())
		{
			m_PreviewPattern.Stages.front().iDurationMs = m_PreviewPattern.PresentationOccurrences.front().iDurationMs;
		}

		m_iPreviewDurationMs = Pattern_Duration(m_PreviewPattern);
		m_fPreviewClockMs = (std::min)(m_fPreviewClockMs, double(m_iPreviewDurationMs - 1u));
		Stop_Session(m_PreviewSession);
	}
}

bool CKoukuSaydonPresentationPlayer::Preview_SummonPlacement(
	const string& patternId, const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& occurrence)
{
	if (!m_bPreviewPlaying || m_bModelReferencePreview || occurrence.PatternSpawns.empty())
	{
		return false;
	}

	// CKoukuSaydonPresentationPlayer::Preview_SummonPlacement의 staged에서 member, position를 함께 보관한다.
	struct PLACEMENT final
	{
		BUNDLE_PREVIEW_MEMBER* member = nullptr;
		float3_t position{};
		float yaw = 0.f;
	};
	vector<PLACEMENT> staged;
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE*> owners;

	for (auto& owner : m_BundlePreviewMembers)
	{
		// 판단 1. 이번 순회가 찾는 패턴 ID는 patternId다. owner.pattern.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (owner.finiteActorLifetime || owner.pattern.strPatternId != patternId)
		{
			continue;
		}

		const auto box = std::find_if(
			owner.pattern.SummonOccurrences.begin(),
			owner.pattern.SummonOccurrences.end(),
			[&](const auto& row)
			{
				return row.strOccurrenceId == occurrence.strOccurrenceId;
			});

		if (box == owner.pattern.SummonOccurrences.end() || box->iStartMs != occurrence.iStartMs ||
			box->iDurationMs != occurrence.iDurationMs || box->PatternSpawns.size() != occurrence.PatternSpawns.size())
		{
			return false;
		}

		float3_t ownerPosition{};
		float ownerYaw = 0.f;
		const bool needsOwner = std::any_of(
			occurrence.PatternSpawns.begin(),
			occurrence.PatternSpawns.end(),
			[](const auto& row)
			{
				return row.strAnchorKind == "BOSS";
			});

		if (needsOwner && !Sample_BundlePreviewPose(owner, occurrence.iStartMs, ownerPosition, ownerYaw, false))
		{
			return false;
		}

		for (const auto& spawn : occurrence.PatternSpawns)
		{
			const auto original = std::find_if(
				box->PatternSpawns.begin(),
				box->PatternSpawns.end(),
				[&](const auto& row)
				{
					return row.strSpawnId == spawn.strSpawnId && row.strPatternId == spawn.strPatternId;
				});

			// 판단 2. spawn.fYawOffsetDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (original == box->PatternSpawns.end() ||
				(spawn.strAnchorKind != "MAP" && spawn.strAnchorKind != "BOSS") ||
				!std::isfinite(spawn.fYawOffsetDegrees) || std::abs(spawn.fYawOffsetDegrees) > 360.0 ||
				!std::all_of(
					spawn.PositionOffset.begin(),
					spawn.PositionOffset.end(),
					[](const double value)
					{
						return std::isfinite(value) && std::abs(value) <= 100000.0;
					}))
			{
				return false;
			}

			if (original->strAnchorKind == spawn.strAnchorKind && original->PositionOffset == spawn.PositionOffset &&
				original->fYawOffsetDegrees == spawn.fYawOffsetDegrees)
			{
				continue;
			}

			const auto memberId = owner.memberId + ":" + occurrence.strOccurrenceId + ":" + spawn.strSpawnId;
			const auto clone = std::find_if(
				m_BundlePreviewMembers.begin(),
				m_BundlePreviewMembers.end(),
				[&](const auto& row)
				{
					return row.finiteActorLifetime && row.memberId == memberId && row.actor;
				});

			// 판단 3. m_BundlePreviewMembers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (clone == m_BundlePreviewMembers.end())
			{
				return false;
			}

			float3_t position{
				float(spawn.PositionOffset[0]),
				float(spawn.PositionOffset[1]),
				float(spawn.PositionOffset[2])};
			float yaw = float(spawn.fYawOffsetDegrees);

			if (spawn.strAnchorKind == "BOSS")
			{
				const auto rotated = DirectX::XMVector3TransformNormal(
					DirectX::XMLoadFloat3(&position),
					DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(ownerYaw)));

				DirectX::XMStoreFloat3(&position, rotated);
				position.x += ownerPosition.x;
				position.y += ownerPosition.y;
				position.z += ownerPosition.z;
				yaw += ownerYaw;
			}

			staged.push_back({&*clone, position, yaw});
		}

		owners.push_back(&*box);
	}

	// 판단 4. owners에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (owners.empty())
	{
		return false;
	}

	// 판단 5. 배치 편집은 먼저 모든 ID를 검증한다. 배우·모델·시계는 유지하고
	// 위치가 바뀐 배우의 피벗 이력과 캡처한 yaw만 무효화한다.
	for (auto& change : staged)
	{
		auto& member = *change.member;
		member.initialPosition = change.position;
		member.initialYawDegrees = change.yaw;
		member.stageFacingYawDegrees.clear();
		member.airborneSelections.clear();
		member.airborneAppearancePositions.clear();
		member.facingCheckpoints.clear();
		member.spatialPoseSamples.clear();
		Stop_Session(member.session);
	}

	for (auto* box : owners)
	{
		box->PatternSpawns = occurrence.PatternSpawns;
	}

	for (auto& pattern : m_PreviewDocument.Patterns)
	{
		if (pattern.strPatternId == patternId)
		{
			for (auto& box : pattern.SummonOccurrences)
			{
				if (box.strOccurrenceId == occurrence.strOccurrenceId)
				{
					box.PatternSpawns = occurrence.PatternSpawns;
				}
			}
		}
	}

	return true;
}

// 직접 호출 · CDevTool_Manager::Update_PresentationResourceRequest(SequencerPreviewRequests.cpp)
bool CKoukuSaydonPresentationPlayer::Preview_PresentationGeometry(
	const string& patternId, const OCCURRENCE& occurrence)
{
	if (!m_bPreviewPlaying || m_bModelReferencePreview)
	{
		return false;
	}

	if (m_bColliderResourcePreview)
	{
		const auto owner = std::find_if(
			m_PreviewDocument.Patterns.begin(),
			m_PreviewDocument.Patterns.end(),
			[&](const auto& value)
			{
				return value.strPatternId == patternId;
			});

		if (owner == m_PreviewDocument.Patterns.end() || std::none_of(
															 owner->PresentationOccurrences.begin(),
															 owner->PresentationOccurrences.end(),
															 [&](const auto& value)
															 {
																 return value.strOccurrenceId ==
																			occurrence.strOccurrenceId &&
																		value.strResourceId == occurrence.strResourceId;
															 }))
		{
			return false;
		}
	}

	const auto finite = [](const auto& values, const double minimum, const double maximum)
	{
		return std::all_of(
			values.begin(),
			values.end(),
			[=](const double value)
			{
				return std::isfinite(value) && value >= minimum && value <= maximum;
			});
	};

	if (!finite(occurrence.Transform.PositionOffset, -100000.0, 100000.0) ||
		!finite(occurrence.Transform.RotationDegrees, -36000.0, 36000.0) ||
		!finite(occurrence.Transform.Scale, 0.001, 10000.0))
	{
		return false;
	}

	const auto update = [&](KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, SESSION& session)
	{
		if (pattern.strPatternId != patternId && !m_bColliderResourcePreview)
		{
			return false;
		}

		const auto box = std::find_if(
			pattern.PresentationOccurrences.begin(),
			pattern.PresentationOccurrences.end(),
			[&](const auto& value)
			{
				return value.strOccurrenceId == occurrence.strOccurrenceId &&
					   value.strResourceId == occurrence.strResourceId;
			});

		// 판단 1. pattern.PresentationOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (box == pattern.PresentationOccurrences.end())
		{
			return false;
		}

		const auto resource = std::find_if(
			m_PreviewDocument.PresentationResources.begin(),
			m_PreviewDocument.PresentationResources.end(),
			[&](const auto& value)
			{
				return value.strResourceId == box->strResourceId &&
					   (value.eKind == KIND::COLLIDER || value.eKind == KIND::EFFECT || value.eKind == KIND::SUBTITLE);
			});

		if (resource == m_PreviewDocument.PresentationResources.end())
		{
			return false;
		}

		auto edited = *box;
		edited.Transform.PositionOffset = occurrence.Transform.PositionOffset;
		edited.Transform.RotationDegrees = occurrence.Transform.RotationDegrees;
		edited.Transform.Scale = occurrence.Transform.Scale;

		if (resource->eKind == KIND::COLLIDER)
		{
			edited.Anchor.strAnchorPresentationOccurrenceId = occurrence.Anchor.strAnchorPresentationOccurrenceId;
			edited.Anchor.strWorldEffectTrackId = occurrence.Anchor.strWorldEffectTrackId;
			edited.ColliderMotion.strColliderMotion = occurrence.ColliderMotion.strColliderMotion;
			edited.ColliderMotion.ColliderEndPositionOffset = occurrence.ColliderMotion.ColliderEndPositionOffset;
			edited.ColliderMotion.ColliderEndScale = occurrence.ColliderMotion.ColliderEndScale;
		}

		if (resource->eKind == KIND::SUBTITLE)
		{
			// 판단 2. 화면 배치를 바꿀 때 재생 중인 오디오·애니메이션과 자막 시계를 유지한다.
			if (const auto active = session.rows.find(box->strOccurrenceId); active != session.rows.end())
			{
				active->second.subtitleScreenOffset = {
					float(edited.Transform.PositionOffset[0]),
					float(edited.Transform.PositionOffset[1])};
				active->second.subtitleTextScale = float(edited.Transform.Scale[0]);
			}

			*box = std::move(edited);
			return true;
		}

		bool anchorChanged =
			edited.Anchor.strAnchorPresentationOccurrenceId != box->Anchor.strAnchorPresentationOccurrenceId ||
			edited.Anchor.strWorldEffectTrackId != box->Anchor.strWorldEffectTrackId ||
			Is_CenteredWorldCircle(*resource, edited) != Is_CenteredWorldCircle(*resource, *box);

		// 판단 3. 정지된 Collider도 Effect와 같은 anchor 변경을 소비한다. 예전에는 기하만
		// 복사해 UI의 mouth/BONE 선택이 현재 row와 Save overlay에서 떨어져 있었다.
		if (resource->eKind == KIND::EFFECT || resource->eKind == KIND::COLLIDER)
		{
			edited.Anchor.strAnchorKind = occurrence.Anchor.strAnchorKind;
			edited.Anchor.bFollowBoss = occurrence.Anchor.bFollowBoss;
			edited.Anchor.strBone = occurrence.Anchor.strBone;
			edited.Anchor.strBoneTarget = occurrence.Anchor.strBoneTarget;
			edited.Anchor.strBoneRotation = occurrence.Anchor.strBoneRotation;
			edited.Anchor.strWorldId = occurrence.Anchor.strWorldId;
			edited.Anchor.strWorldOccurrenceId = occurrence.Anchor.strWorldOccurrenceId;
			edited.Anchor.iWorldEmissionIndex = occurrence.Anchor.iWorldEmissionIndex;

			if (!Validate_EffectAnchor(
					m_PreviewDocument,
					pattern,
					edited,
					m_strStatus,
					resource->eKind == KIND::COLLIDER))
			{
				return false;
			}

			anchorChanged |= edited.Anchor.strAnchorKind != box->Anchor.strAnchorKind ||
							 edited.Anchor.bFollowBoss != box->Anchor.bFollowBoss ||
							 edited.Anchor.strBone != box->Anchor.strBone ||
							 edited.Anchor.strBoneTarget != box->Anchor.strBoneTarget ||
							 edited.Anchor.strBoneRotation != box->Anchor.strBoneRotation ||
							 edited.Anchor.strWorldId != box->Anchor.strWorldId ||
							 edited.Anchor.strWorldOccurrenceId != box->Anchor.strWorldOccurrenceId ||
							 edited.Anchor.iWorldEmissionIndex != box->Anchor.iWorldEmissionIndex;
		}

		const auto active = session.rows.find(box->strOccurrenceId);

		if (anchorChanged)
		{
			// 판단 4. 검증된 새 anchor는 이 row만 다시 만든다. 이전 실패/고정 basis도 함께
			// 해제하지만 다른 row, 보스의 관찰 history와 정지된 현재 시각은 유지한다.
			if (active != session.rows.end())
			{
				if (active->second.effectHandle)
				{
					CEffectV2Runtime::Stop_Group(active->second.effectHandle);
				}

				if (active->second.v1EffectHandle)
				{
					CEffectPresentationService::Stop_WorldRoot({active->second.v1EffectHandle});
				}

				session.rows.erase(active);
			}

			session.effectAnchorHistories.erase(box->strOccurrenceId);
			*box = std::move(edited);
			return true;
		}

		if (active != session.rows.end() && active->second.hasPlacementAnchor && !active->second.failed &&
			!active->second.waitingForAnchor)
		{
			// 고정 행은 최초 앵커를 보존한다. 추적 행은 현재 샘플
			// 앵커와 이전 입자가 생성된 시점의 변환을 함께 보존한다.
			auto placed =
				resource->eKind == KIND::COLLIDER ? Sample_ColliderGeometry(edited, session.lastClockMs) : edited;

			placed.Anchor.strBone.clear();

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				placed.Transform.PositionOffset[axis] *= active->second.placementAnchorScale[axis];
				placed.Transform.Scale[axis] *= active->second.placementAnchorScale[axis];
			}

			float4x4_t pivot{};

			if (!Make_Pivot(
					placed,
					active->second.placementAnchor,
					nullptr,
					pivot,
					nullptr,
					nullptr,
					resource->eKind == KIND::COLLIDER))
			{
				return false;
			}

			if (resource->eKind == KIND::EFFECT && active->second.effectHandle &&
				!CEffectV2Runtime::Rebuild_GroupPlacement(
					active->second.effectHandle,
					pivot,
					Effect_V2PivotSampler(edited, session.rootHistory, active->second.effectPivotHistory),
					m_Device,
					m_Context))
			{
				m_strStatus = "Effect geometry preview failed: " + CEffectV2Runtime::Last_Error();
				return false;
			}

			// 예외 1. 활성 V1 핸들이 있는 이펙트에서만 피벗과 원본 시계를 다시 샘플한다. 피벗 갱신에 실패하면 뒤의 탐색을 호출하지
			// 않는다.
			// 예외 2. 원본 시각 매핑이나 핸들 갱신이 실패하면 유실된 핸들을 진단한다. 같은 행을 임의의 새 이펙트로 이어 재생하지
			// 않는다.
			if (resource->eKind == KIND::EFFECT && active->second.v1EffectHandle &&
				(!CEffectPresentationService::Update_WorldRoot({active->second.v1EffectHandle}, pivot) ||
				 !CEffectPresentationService::Seek_WorldRoot(
					 {active->second.v1EffectHandle},
					 edited.Effect.EffectSourceTimeKeys.empty()
						 ? edited.Effect.iEffectSourceStartMs / 1000.f +
							   (std::max)(0.f, active->second.lastAge - active->second.v1CycleStartSeconds) *
								   Effect_SourceClockRate(*resource, edited)
						 : static_cast<float>(edited.Effect_SourceTimeMs(active->second.lastAge * 1000.) * .001),
					 Effect_V1TransformProvider(
						 edited,
						 pivot,
						 session.rootHistory,
						 active->second.effectPivotHistory,
						 active->second.sourceAnchorSampler,
						 Effect_SourceClockRate(*resource, edited),
						 {},
						 active->second.v1CycleStartSeconds),
					 true,
					 edited.Effect.EffectSourceTimeKeys.empty()
						 ? edited.Effect.iEffectSourceStartMs / 1000.f +
							   ((std::min)(edited.iDurationMs / 1000.f - active->second.v1CycleStartSeconds,
										   active->second.v1FiniteLoopSeconds > 0.f ? active->second.v1FiniteLoopSeconds
																					: edited.iDurationMs / 1000.f)) *
								   Effect_SourceClockRate(*resource, edited)
						 : static_cast<float>(edited.Effect.EffectSourceTimeKeys.back()[1] * .001))))
			{
				m_strStatus =
					"V1 Effect geometry preview lost its active handle: " + CEffectPresentationService::Get_Status();
				return false;
			}

			active->second.pivot = pivot;

			if (resource->eKind == KIND::COLLIDER)
			{
				active->second.wire = Collider_Wire(*resource, placed);
			}
		}
		else if (active != session.rows.end())
		{
			if (active->second.effectHandle)
			{
				CEffectV2Runtime::Stop_Group(active->second.effectHandle);
			}

			if (active->second.v1EffectHandle)
			{
				CEffectPresentationService::Stop_WorldRoot({active->second.v1EffectHandle});
			}

			session.rows.erase(active);
		}

		*box = std::move(edited);
		return true;
	};

	for (auto& member : m_BundlePreviewMembers)
	{
		if (!update(member.pattern, member.session))
		{
			continue;
		}

		const double localMs = m_fPreviewClockMs - double(member.offsetTicks) * 1000.0 / 30.0;

		if (member.actor && localMs >= 0.0 && localMs < member.durationMs)
		{
			ANIMATION_MODEL_TARGET_VIEW weaponView;
			const bool hasWeapon = member.actor->Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weaponView);

			Sample(
				member.session,
				m_PreviewDocument,
				member.pattern,
				float(localMs),
				m_bPreviewPaused,
				*member.actor->Get_Transform()->Get_WorldMatrixPtr(),
				member.actor->Get_Model(),
				hasWeapon ? &weaponView : nullptr);
		}

		return true;
	}

	if (!update(m_PreviewPattern, m_PreviewSession))
	{
		return false;
	}

	// 단일 패턴은 같은 프레임 뒤쪽에서 MainApp이 실제
	// 애니메이션 대상과 무기 뷰로 샘플한다. 화면 커서는 유지한다.
	return true;
}

NS_END

// MainApp이 호출하는 표시 전용 경계다. Release에서는 저작 debugRender 값과 관계없이 wire를 제출하지 않는다.
void Client::CKoukuSaydonPresentationPlayer::Render_Debug() const
{
#ifdef _DEBUG
	// 판단 1. 실제 light provider와 Server 판정은 별도 경로이므로 Debug 관측 도형만 구성별로 제외한다.
	if (m_LightProvider)
	{
		for (const auto& light : m_LightProvider->lights)
		{
			if (light.debugRender)
			{
				Draw_LightWire(light.desc);
			}
		}
	}
	const auto draw = [this](const SESSION& session, bool preview)
	{
		for (const auto& [id, row] : session.rows)
		{
			if (!row.failed && !row.waitingForAnchor && row.kind == KIND::COLLIDER)
			{
				const auto override = m_ColliderDebugOverrides.find(id);
				const bool visible =
					!preview && override != m_ColliderDebugOverrides.end() ? override->second : row.debugRender;

				if (visible)
				{
					CHitAreaWire::Draw(row.pivot, row.wire, 0xff40dfff);
				}
			}
		}
	};
	for (const auto& [id, session] : m_BossSessions)
	{
		draw(session, false);
	}
	for (const auto& [id, session] : m_ChildBossSessions)
	{
		draw(session, false);
	}
	for (const auto& [id, session] : m_MarioEntrySessions)
	{
		draw(session, false);
	}
	if (m_bPreviewPlaying)
	{
		draw(m_PreviewSession, true);
	}
	for (const auto& member : m_BundlePreviewMembers)
	{
		draw(member.session, true);
	}
#endif
}

NS_BEGIN(Client)

// 보스 단계별 환경 연출을 현재 활성 구간에 맞춰 적용하거나 정리한다.
void CKoukuSaydonPresentationPlayer::Update_BossStageEnvironments(
	const vector<BOSS_STAGE_ENVIRONMENT_SAMPLE>& samples)
{
	set<string> live;

	// 판단 1. external.document.SceneProfiles에 넣을 값은 samples의 각 항목에서 가져온다.
	for (const auto& sample : samples)
	{
		// 판단 1-1. sample.fClockMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (sample.strOwnerKey.empty() || sample.strActionId.empty() || !std::isfinite(sample.fClockMs) ||
			sample.fClockMs < 0.f)
		{
			continue;
		}

		live.insert(sample.strOwnerKey);
		auto& external = m_ExternalStageEnvironments[sample.strOwnerKey];
		const auto signature = Serialize_BossStageEnvironment(sample.SceneProfileOccurrences, sample.LightOccurrences);

		if (external.actionId != sample.strActionId || external.signature != signature ||
			external.preview != sample.bPreview || sample.fClockMs + .5f < external.session.lastClockMs)
		{
			Stop_Session(external.session);
			external.actionId = sample.strActionId;
			external.signature = signature;
			external.preview = sample.bPreview;
			external.document = {};
			external.pattern = {};
			external.pattern.strPatternId = sample.strActionId;
			external.session.key = "boss-stage:" + sample.strOwnerKey + ":" + sample.strActionId;

			// 판단 1-2. external.document.SceneProfiles에 넣을 값은 sample.SceneProfileOccurrences의 각 항목에서 가져온다.
			for (const auto& source : sample.SceneProfileOccurrences)
			{
				KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION definition;
				definition.strSceneProfileId = source.strProfileId;
				definition.strRenderingProfileId = source.strProfileId;
				external.document.SceneProfiles.push_back(std::move(definition));
				KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE box;
				box.strOccurrenceId = source.strOccurrenceId;
				box.strSceneProfileId = source.strProfileId;
				box.iStartMs = source.iStartMs;
				box.iDurationMs = source.iDurationMs;
				external.pattern.SceneProfileOccurrences.push_back(std::move(box));
			}

			for (const auto& source : sample.LightOccurrences)
			{
				RESOURCE definition;
				definition.eKind = KIND::LIGHT;
				definition.strResourceId = source.strOccurrenceId;
				definition.strAssetId = source.strLightResourceId;
				external.document.PresentationResources.push_back(std::move(definition));
				OCCURRENCE box;
				box.strOccurrenceId = source.strOccurrenceId;
				box.strResourceId = source.strOccurrenceId;
				box.iStartMs = source.iStartMs;
				box.iDurationMs = source.iDurationMs;
				box.Anchor.strAnchorKind = source.strAnchorKind;
				box.Anchor.bFollowBoss = source.bFollowBoss;
				box.bDebugRender = sample.bPreview;
				box.Effect.fBrightnessMultiplier = source.fBrightnessMultiplier;
				box.Effect.iFadeInMs = source.iFadeInMs;
				box.Effect.iFadeOutMs = source.iFadeOutMs;

				for (size_t axis = 0; axis < 3u; ++axis)
				{
					box.Transform.PositionOffset[axis] = source.Position[axis];
					box.Transform.RotationDegrees[axis] = source.RotationDegrees[axis];
				}

				external.pattern.PresentationOccurrences.push_back(std::move(box));
			}
		}

		Sample(
			external.session,
			external.document,
			external.pattern,
			sample.fClockMs,
			sample.bPreview,
			sample.Root,
			nullptr);
	}

	// 판단 2. m_ExternalStageEnvironments에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_ExternalStageEnvironments.begin(); it != m_ExternalStageEnvironments.end();)
	{
		if (live.contains(it->first))
		{
			++it;
			continue;
		}

		Stop_Session(it->second.session);
		it = m_ExternalStageEnvironments.erase(it);
	}

	Refresh_SharedPresentation();
}

// 직접 호출 · CKoukuRaidPlaybackSession::Update_Presentation(KoukuRaidPlaybackSession.cpp)
// 제품 서버 시퀀스를 현재 재생 시각으로 샘플링해 활성 연출을 결정한다.
void CKoukuSaydonPresentationPlayer::Sample_ServerSequence(const uint32_t clockMs)
{
	if (!m_bPreviewPlaying || !Preview_IsBundle())
	{
		return;
	}

	// 판단 1. 서버 시각을 따르는 번들 프리뷰는 전달받은 밀리초로 직접 샘플링한다.
	// 클립 길이를 상한으로 잡아 늦게 도착한 시각도 마지막 지점에서 표시한다.
	m_bServerSequenceClock = true;
	m_bPreviewPaused = false;
	m_fPreviewClockMs = (std::min)(clockMs, m_iPreviewDurationMs);
	m_strCompletedPreviewPatternId.clear();
	Sample_BundlePreview();
}

NS_END
