#include "imgui.h"
#include "Client_StdDefines.h"
#include "MapTool_Internal.h"
#include "ActorCatalog.h"
#include "GameInstance.h"
#include "Model.h"
#include "ActorObject.h"
#include "Loading_Npc.h"
#include "Trigger_Box.h"
#include "Gameplay/WorldCollisionContract.h"
#include <cctype>
#include <cstring>
#include "MapTool_NavigationResources.h"

using namespace LostArk::Shared::WorldCollision;

NS_BEGIN(Client)
// placement가 null인 경우 또는 WORLD_PLACEMENT_KIND::NPC 값이 placement->eKind와 다른 경우 이 단계에서 반환한다. resources.pEffect->Apply에 m_pContext.Get()를 인자로 전달한다.
void CMapTool::Render_WorldNpcRouteOverlay()
{
	if (!m_WorldNpcBehaviorDraft.has_value() || WORLD_NPC_BEHAVIOR_MODE::PATROL != m_WorldNpcBehaviorDraft->eMode ||
		m_WorldNpcBehaviorDraft->waypoints.empty() || nullptr == m_pContext ||
		nullptr == m_pNavigationRenderResources || nullptr == m_pNavigationRenderResources->pBatch ||
		nullptr == m_pNavigationRenderResources->pEffect || nullptr == m_pNavigationRenderResources->pInputLayout)
	{
		return;
	}

	const WORLD_GAMEPLAY_PLACEMENT* placement = m_WorldGameplayDocument.Find(m_WorldNpcBehaviorDraftPlacementId);

	if (nullptr == placement || WORLD_PLACEMENT_KIND::NPC != placement->eKind)
	{
		return;
	}

	auto& resources = *m_pNavigationRenderResources;
	resources.pEffect->SetWorld(XMMatrixIdentity());
	resources.pEffect->SetView(XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW)));
	resources.pEffect->SetProjection(XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ)));
	m_pContext->IASetInputLayout(resources.pInputLayout.Get());
	resources.pEffect->Apply(m_pContext.Get());

	const float4_t routeColor(0.1f, 0.9f, 1.f, 1.f);
	const float4_t markerColor(1.f, 0.85f, 0.1f, 1.f);
	const auto lifted = [](const float3_t& value)
	{
		return float3_t(value.x, value.y + 0.15f, value.z);
	};

	resources.pBatch->Begin();
	float3_t previous = lifted(placement->position);

	// 판단 1. m_WorldNpcBehaviorDraft->waypoints에는 개별 적용 대상이 들어 있다. DrawLine 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const WORLD_NPC_WAYPOINT& waypoint : m_WorldNpcBehaviorDraft->waypoints)
	{
		const float3_t current = lifted(waypoint.position);
		resources.pBatch->DrawLine(VertexPositionColor(previous, routeColor), VertexPositionColor(current, routeColor));
		constexpr f32_t markerRadius = 0.25f;
		resources.pBatch->DrawLine(
			VertexPositionColor(float3_t(current.x - markerRadius, current.y, current.z), markerColor),
			VertexPositionColor(float3_t(current.x + markerRadius, current.y, current.z), markerColor));
		resources.pBatch->DrawLine(
			VertexPositionColor(float3_t(current.x, current.y, current.z - markerRadius), markerColor),
			VertexPositionColor(float3_t(current.x, current.y, current.z + markerRadius), markerColor));
		previous = current;
	}

	if (WORLD_NPC_ROUTE_MODE::LOOP == m_WorldNpcBehaviorDraft->eRouteMode &&
		m_WorldNpcBehaviorDraft->waypoints.size() > 1u)
	{
		resources.pBatch->DrawLine(
			VertexPositionColor(previous, routeColor),
			VertexPositionColor(lifted(m_WorldNpcBehaviorDraft->waypoints.front().position), routeColor));
	}

	resources.pBatch->End();
}

// NPC 일괄 배치 초안의 위치와 바라보는 방향을 월드 선분으로 그려 커밋 전 배치를 확인할 수 있게 한다.
void CMapTool::Render_WorldNpcBatchOverlay()
{
	if (m_WorldNpcBatchDraft.empty() || nullptr == m_pContext || nullptr == m_pNavigationRenderResources ||
		nullptr == m_pNavigationRenderResources->pBatch || nullptr == m_pNavigationRenderResources->pEffect ||
		nullptr == m_pNavigationRenderResources->pInputLayout)
	{
		return;
	}

	auto& resources = *m_pNavigationRenderResources;
	resources.pEffect->SetWorld(XMMatrixIdentity());
	resources.pEffect->SetView(XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW)));
	resources.pEffect->SetProjection(XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ)));
	m_pContext->IASetInputLayout(resources.pInputLayout.Get());
	resources.pEffect->Apply(m_pContext.Get());

	const float4_t ghostColor(1.f, 0.25f, 0.85f, 0.95f);
	const float4_t facingColor(0.25f, 1.f, 0.55f, 0.95f);
	constexpr f32_t markerRadius = 0.35f;
	constexpr f32_t facingLength = 0.75f;
	resources.pBatch->Begin();

	// 판단 1. m_WorldNpcBatchDraft에는 개별 적용 대상이 들어 있다. DrawLine 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : m_WorldNpcBatchDraft)
	{
		const float3_t center(placement.position.x, placement.position.y + 0.2f, placement.position.z);
		resources.pBatch->DrawLine(
			VertexPositionColor(float3_t(center.x - markerRadius, center.y, center.z), ghostColor),
			VertexPositionColor(float3_t(center.x + markerRadius, center.y, center.z), ghostColor));
		resources.pBatch->DrawLine(
			VertexPositionColor(float3_t(center.x, center.y, center.z - markerRadius), ghostColor),
			VertexPositionColor(float3_t(center.x, center.y, center.z + markerRadius), ghostColor));

		const f32_t yawRadians = DirectX::XMConvertToRadians(placement.yawDegrees);
		resources.pBatch->DrawLine(
			VertexPositionColor(center, facingColor),
			VertexPositionColor(
				float3_t(
					center.x + std::sin(yawRadians) * facingLength,
					center.y,
					center.z + std::cos(yawRadians) * facingLength),
				facingColor));
	}

	resources.pBatch->End();
}

// m_bWorldNpcBehaviorDraftDirty 조건이 켜진 경우 false를 반환한다. stagedDocument의 내용을 m_WorldGameplayDocument로 이동해 보관한다. Remove_WorldTriggerBoxes에 m_WorldTriggerBoxes를 인자로 전달한다.
bool_t CMapTool::Load_WorldGameplay()
{
	if (m_bWorldNpcBehaviorDraftDirty)
	{
		m_WorldGameplayStatus = "Apply or Revert the current NPC behavior draft before reloading";
		return false;
	}

	if (!m_WorldNpcBatchDraft.empty())
	{
		m_WorldGameplayStatus = "Confirm or Discard the staged NPC batch before reloading";
		return false;
	}

	const std::filesystem::path path = Get_WorldGameplayPath();

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		m_WorldGameplayStatus = "Gameplay load requires a ready map catalog";
		return false;
	}

	CWorldGameplayDocument stagedDocument;

	if (!stagedDocument.Load(path, m_Catalog.Get_AreaId(), m_WorldGameplayStatus))
	{
		return false;
	}

	if (m_DestructionDocument.Is_Ready())
	{
		string status;

		if (!Validate_DestructionExternalReferences(
				m_DestructionDocument,
				Authoring_Deploy(),
				m_RuntimeBlockerDocument,
				stagedDocument,
				m_EncounterReference,
				status))
		{
			m_WorldGameplayStatus = status;
			return false;
		}
	}

	vector<TRIGGER_BOX_ENTRY> stagedBoxes;

	if (!Stage_WorldTriggerBoxes(stagedDocument, stagedBoxes))
	{
		return false;
	}

	vector<NPC_PREVIEW_ENTRY> stagedPreviews;

	if (!Stage_WorldNpcPreviews(stagedDocument, stagedPreviews))
	{
		Remove_WorldTriggerBoxes(stagedBoxes);
		return false;
	}

	Remove_WorldTriggerBoxes(m_WorldTriggerBoxes);
	Remove_WorldNpcPreviews(m_WorldNpcPreviews);
	m_WorldGameplayDocument = std::move(stagedDocument);
	m_WorldTriggerBoxes = std::move(stagedBoxes);
	m_WorldNpcPreviews = std::move(stagedPreviews);
	m_SelectedWorldPlacementId.clear();
	m_bWorldGameplayPlacementArmed = false;
	m_bWorldNpcContinuousPlacement = false;
	m_WorldNpcBrushPreset.reset();
	m_bWorldTriggerTargetPickArmed = false;
	m_bWorldNpcWaypointPickArmed = false;
	m_bWorldNpcBatchCenterPickArmed = false;
	m_WorldNpcBehaviorDraftPlacementId.clear();
	m_WorldNpcBehaviorDraft.reset();
	m_bWorldNpcBehaviorDraftDirty = false;
	m_WorldNpcBatchDraft.clear();
	m_iWorldNpcBatchDraftBaseRevision = 0;
	m_bWorldGameplayDirty = false;

	return true;
}

// m_WorldNpcBatchDraft가 비어 있지 않은 경우 false를 반환한다. false 값을 m_bWorldGameplayDirty에 기록한다. m_WorldGameplayDocument에서 event.targetId에 대응하는 항목을 찾는다.
bool_t CMapTool::Save_WorldGameplay()
{
	if (!m_WorldNpcBatchDraft.empty())
	{
		m_WorldGameplayStatus = "Confirm or Discard the staged NPC batch before saving";
		return false;
	}

	const bool_t autoAppliedNpcBehavior = m_bWorldNpcBehaviorDraftDirty;

	if (autoAppliedNpcBehavior && !Apply_WorldNpcBehaviorDraft())
	{
		return false;
	}

	const std::filesystem::path path = Get_WorldGameplayPath();

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		m_WorldGameplayStatus = "Gameplay save requires a ready map catalog";
		return false;
	}

	if (m_DestructionDocument.Is_Ready())
	{
		string status;

		if (!Validate_CurrentDestructionReferences(status))
		{
			m_WorldGameplayStatus = status;
			m_DestructionStatus = status;
			return false;
		}
	}

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : m_WorldGameplayDocument.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind)
		{
			continue;
		}

		for (const WORLD_TRIGGER_EVENT& event : placement.triggerEvents)
		{
			if (WORLD_TRIGGER_EVENT_KIND::ACTIVATE_SPAWN_GROUP == event.eKind &&
				nullptr == m_SpawnGroupDocument.Find_Group(event.targetId))
			{
				m_WorldGameplayStatus = "Trigger references an unknown spawn group: " + event.targetId;
				return false;
			}

			if (WORLD_TRIGGER_EVENT_KIND::ACTIVATE_ENCOUNTER == event.eKind)
			{
				const WORLD_GAMEPLAY_PLACEMENT* target = m_WorldGameplayDocument.Find(event.targetId);

				if (nullptr == target || WORLD_PLACEMENT_KIND::BOSS != target->eKind || target->isEnabled)
				{
					m_WorldGameplayStatus = "Encounter target must be a disabled boss placement: " + event.targetId;
					return false;
				}
			}
		}
	}

	if (!m_WorldGameplayDocument.Save(path, m_Catalog.Get_AreaId(), m_WorldGameplayStatus))
	{
		return false;
	}

	m_bWorldGameplayDirty = false;

	if (autoAppliedNpcBehavior)
	{
		m_WorldGameplayStatus = "NPC behavior auto-applied; " + m_WorldGameplayStatus;
	}

	m_WorldGameplayStatus += " Run Publish-WorldGameplay and restart Server for runtime changes.";

	return true;
}

// Try_PickPlacementPosition(position) 검사를 통과하지 못한 경우 false를 반환한다. stagedBoxes의 내용을 m_WorldTriggerBoxes로 이동해 보관한다. m_WorldGameplayDocument에서 placementId에 대응하는 항목을 찾는다.
bool_t CMapTool::Try_PlaceWorldGameplay()
{
	float3_t position{};

	if (!Try_PickPlacementPosition(position))
	{
		m_WorldGameplayStatus = "Gameplay placement failed: map pick missed";
		return false;
	}

	const bool_t continuousNpcBrush = m_bWorldGameplayPlacementArmed && m_bWorldNpcContinuousPlacement &&
									  WORLD_PLACEMENT_KIND::NPC == m_eWorldPlacementKind;
	WORLD_GAMEPLAY_PLACEMENT placement;
	placement.eKind = m_eWorldPlacementKind;
	placement.position = position;
	placement.yawDegrees = 0.f;

	if (continuousNpcBrush)
	{
		placement.archetypeId =
			m_WorldNpcBrushPreset.has_value() ? m_WorldNpcBrushPreset->archetypeId : m_WorldArchetypeId;
		placement.placementId = Allocate_WorldNpcPlacementId(placement.archetypeId);

		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (placement.placementId.empty())
		{
			m_WorldGameplayStatus = "Quick NPC Brush failed: no automatic placement ID is available";
			return false;
		}

		size_t worldEntityCount = 0u;

		for (const WORLD_GAMEPLAY_PLACEMENT& existing : m_WorldGameplayDocument.Get_Placements())
		{
			if (existing.isEnabled &&
				(WORLD_PLACEMENT_KIND::NPC == existing.eKind || WORLD_PLACEMENT_KIND::BOSS == existing.eKind))
			{
				++worldEntityCount;
			}
		}

		if (worldEntityCount >= 256u)
		{
			m_WorldGameplayStatus = "Quick NPC Brush failed: world entity budget is already 256";
			return false;
		}

		placement.isEnabled = true;

		const uint32_t placementSeed = Editor_StableSeed(placement.placementId);

		if (m_bWorldNpcBrushRandomYaw)
		{
			placement.yawDegrees = static_cast<f32_t>(placementSeed % 36000u) * 0.01f;
		}

		if (m_WorldNpcBrushPreset.has_value())
		{
			const WORLD_GAMEPLAY_PLACEMENT& source = *m_WorldNpcBrushPreset;
			placement.npcIdleClip = source.npcIdleClip;
			placement.npcBehavior = source.npcBehavior;

			if (placement.npcBehavior.has_value())
			{
				WORLD_NPC_BEHAVIOR& behavior = *placement.npcBehavior;
				behavior.lookTargetPlacementId.clear();
				behavior.randomSeed = placementSeed;

				for (WORLD_NPC_WAYPOINT& waypoint : behavior.waypoints)
				{
					waypoint.position.x += placement.position.x - source.position.x;
					waypoint.position.z += placement.position.z - source.position.z;
					int32_t cellX = 0;
					int32_t cellZ = 0;

					if (!m_NavigationDocument.World_ToCell(XMLoadFloat3(&waypoint.position), cellX, cellZ))
					{
						m_WorldGameplayStatus =
							"Quick NPC Brush failed: translated patrol waypoint is outside navigation";
						return false;
					}

					const uint32_t cellIndex = m_NavigationDocument.To_Index(cellX, cellZ);

					if (!m_NavigationDocument.Has_ResolvedHeight(cellIndex) ||
						NAVGRID_AUTHORING_CELL_STATE::WALKABLE != m_NavigationDocument.Get_CellState(cellIndex))
					{
						m_WorldGameplayStatus = "Quick NPC Brush failed: translated patrol waypoint is not walkable";
						return false;
					}

					waypoint.position.y = m_NavigationDocument.Get_CellHeight(cellIndex);
				}
			}
		}

		if (!CWorldGameplayDocument::Is_Valid(placement))
		{
			m_WorldGameplayStatus = "Quick NPC Brush failed: preset validation rejected the placement";
			return false;
		}

		if (!Validate_WorldNpcBehaviorNavigation(
				placement,
				m_NavigationDocument,
				m_RuntimeBlockerDocument,
				m_WorldGameplayStatus))
		{
			return false;
		}
	}
	else
	{
		string placementId = m_WorldPlacementId;

		if (!placementId.empty() && nullptr != m_WorldGameplayDocument.Find(placementId))
		{
			string candidate;

			for (uint32_t suffix = 2u; suffix < 1000u; ++suffix)
			{
				candidate = placementId + "." + std::to_string(suffix);

				if (nullptr == m_WorldGameplayDocument.Find(candidate))
				{
					break;
				}

				candidate.clear();
			}

			if (candidate.empty())
			{
				m_WorldGameplayStatus = "Gameplay placement failed: no free placement ID";
				return false;
			}

			placementId = std::move(candidate);
		}

		placement.placementId = placementId;

		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX == placement.eKind)
		{
			placement.isEnabled = false;
			placement.halfExtents = m_WorldTriggerHalfExtents;
			placement.isTriggerOnce = m_bWorldTriggerOnce;
		}
		else if (WORLD_PLACEMENT_KIND::COLLISION_BOX == placement.eKind)
		{
			placement.isEnabled = true;
			placement.halfExtents = m_WorldTriggerHalfExtents;
		}
		else
		{
			placement.archetypeId = m_WorldArchetypeId;
			placement.encounterId = m_WorldEncounterId;
			placement.isEnabled = true;
		}
	}

	CWorldGameplayDocument previous = m_WorldGameplayDocument;

	if (!m_WorldGameplayDocument.Add(placement, m_WorldGameplayStatus))
	{
		return false;
	}

	vector<TRIGGER_BOX_ENTRY> stagedBoxes;
	vector<NPC_PREVIEW_ENTRY> stagedPreviews;

	if (!Stage_WorldTriggerBoxes(m_WorldGameplayDocument, stagedBoxes) ||
		!Stage_WorldNpcPreviews(m_WorldGameplayDocument, stagedPreviews))
	{
		Remove_WorldTriggerBoxes(stagedBoxes);
		Remove_WorldNpcPreviews(stagedPreviews);
		m_WorldGameplayDocument = std::move(previous);
		return false;
	}

	Remove_WorldTriggerBoxes(m_WorldTriggerBoxes);
	Remove_WorldNpcPreviews(m_WorldNpcPreviews);
	m_WorldTriggerBoxes = std::move(stagedBoxes);
	m_WorldNpcPreviews = std::move(stagedPreviews);
	m_SelectedWorldPlacementId = placement.placementId;
	m_bWorldGameplayPlacementArmed = continuousNpcBrush;
	m_bWorldGameplayDirty = true;

	if (continuousNpcBrush)
	{
		m_WorldGameplayStatus =
			"Quick NPC Brush placed: " + placement.placementId + "; click again or press Esc to stop";
	}

	return true;
}

// archetypeId에 “npc.” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
string CMapTool::Allocate_WorldNpcPlacementId(const string& archetypeId) const
{
	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();
	const string areaId = nullptr != active ? active->areaId : m_Catalog.Get_AreaId();
	const string prefix = "npc." + Editor_AreaShortName(areaId) + "." + Editor_NpcArchetypeToken(archetypeId);

	// 판단 1. Area와 NPC 종류를 묶은 접두어에 일련번호를 붙여 현재 문서에서 쓰지 않는 첫 ID를 발급한다.
	// 999999까지 찾지 못하면 빈 ID를 반환하므로 기존 배치를 덮어쓰지 않는다.
	for (uint32_t ordinal = 1u; ordinal <= 999999u; ++ordinal)
	{
		ostringstream candidate;
		candidate << prefix << '.' << std::setw(3) << std::setfill('0') << ordinal;

		if (nullptr == m_WorldGameplayDocument.Find(candidate.str()))
		{
			return candidate.str();
		}
	}

	return {};
}

// placement가 null인 경우 또는 WORLD_PLACEMENT_KIND::TRIGGER_BOX 값이 placement->eKind와 다른 경우 false를 반환한다. true 값을 m_bWorldGameplayDirty에 기록한다.
bool_t CMapTool::Try_PickWorldTriggerTarget()
{
	WORLD_GAMEPLAY_PLACEMENT* placement = m_WorldGameplayDocument.Find(m_SelectedWorldPlacementId);

	if (nullptr == placement || WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement->eKind)
	{
		m_bWorldTriggerTargetPickArmed = false;
		m_WorldGameplayStatus = "Move target pick requires a selected Trigger Box";
		return false;
	}

	float3_t target{};

	if (!Try_PickPlacementPosition(target))
	{
		m_WorldGameplayStatus = "Move target pick failed: map surface was not hit";
		return false;
	}

	WORLD_GAMEPLAY_PLACEMENT staged = *placement;

	if (1u != staged.triggerEvents.size() ||
		WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER != staged.triggerEvents.front().eKind)
	{
		WORLD_TRIGGER_EVENT action{};
		action.eKind = WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER;
		action.durationSeconds = 0.8f;
		staged.triggerEvents.assign(1u, action);
	}

	staged.triggerEvents.front().targetPosition = target;

	// 판단 1. m_bWorldGameplayDirty 갱신에 필요한 staged의 조건을 먼저 확인한다.
	// !CWorldGameplayDocument::Is_Valid(staged)인 경우에는 false를 반환한다.
	if (!CWorldGameplayDocument::Is_Valid(staged))
	{
		m_WorldGameplayStatus = "Move target pick produced an invalid trigger action";
		return false;
	}

	*placement = std::move(staged);
	m_WorldGameplayDocument.Mark_Edited();
	m_bWorldGameplayDirty = true;
	m_bWorldTriggerTargetPickArmed = false;
	m_WorldGameplayStatus = "Move target stored. Enable the Trigger Box and save gameplay.";

	return true;
}

// m_WorldNpcBehaviorDraft->waypoints.size() 값이 64u 이상인 경우 false를 반환한다. true 값을 m_bWorldNpcBehaviorDraftDirty에 기록한다. waypoint 항목을 m_WorldNpcBehaviorDraft->waypoints 끝에 추가해 수집한 순서를 보존한다.
bool_t CMapTool::Try_PickWorldNpcWaypoint()
{
	WORLD_GAMEPLAY_PLACEMENT* placement = m_WorldGameplayDocument.Find(m_WorldNpcBehaviorDraftPlacementId);

	if (nullptr == placement || WORLD_PLACEMENT_KIND::NPC != placement->eKind || !m_WorldNpcBehaviorDraft.has_value() ||
		WORLD_NPC_BEHAVIOR_MODE::PATROL != m_WorldNpcBehaviorDraft->eMode)
	{
		m_bWorldNpcWaypointPickArmed = false;
		m_WorldGameplayStatus = "Waypoint pick requires a Patrol behavior draft";
		return false;
	}

	if (m_WorldNpcBehaviorDraft->waypoints.size() >= 64u)
	{
		m_bWorldNpcWaypointPickArmed = false;
		m_WorldGameplayStatus = "NPC waypoint limit is 64";
		return false;
	}

	float3_t picked{};

	// 판단 1. XMLoadFloat3도 picked를 사용하므로 먼저 Try_PickPlacementPosition의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_PickPlacementPosition(picked))
	{
		m_WorldGameplayStatus = "Waypoint pick missed the map surface";
		return false;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_NavigationDocument.Is_Ready())
	{
		m_WorldGameplayStatus = "Waypoint pick requires loaded navigation";
		return false;
	}

	int32_t cellX = 0;
	int32_t cellZ = 0;

	if (!m_NavigationDocument.World_ToCell(XMLoadFloat3(&picked), cellX, cellZ))
	{
		m_WorldGameplayStatus = "Waypoint is outside navigation bounds";
		return false;
	}

	const uint32_t cellIndex = m_NavigationDocument.To_Index(cellX, cellZ);

	if (!m_NavigationDocument.Has_ResolvedHeight(cellIndex) ||
		NAVGRID_AUTHORING_CELL_STATE::WALKABLE != m_NavigationDocument.Get_CellState(cellIndex))
	{
		m_WorldGameplayStatus = "Waypoint must be on a walkable navigation cell";
		return false;
	}

	picked.y = m_NavigationDocument.Get_CellHeight(cellIndex);

	WORLD_NPC_WAYPOINT waypoint;

	for (uint32_t suffix = 1; suffix <= 64u; ++suffix)
	{
		ostringstream id;
		id << "wp." << std::setw(2) << std::setfill('0') << suffix;

		const bool_t duplicate = std::any_of(
			m_WorldNpcBehaviorDraft->waypoints.begin(),
			m_WorldNpcBehaviorDraft->waypoints.end(),
			[&id](const WORLD_NPC_WAYPOINT& existing)
			{
				return existing.waypointId == id.str();
			});

		if (!duplicate)
		{
			waypoint.waypointId = id.str();
			break;
		}
	}

	// 판단 3. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (waypoint.waypointId.empty())
	{
		m_WorldGameplayStatus = "No stable waypoint ID is available";
		return false;
	}

	waypoint.position = picked;
	waypoint.waitMs = 1000;
	m_WorldNpcBehaviorDraft->waypoints.push_back(std::move(waypoint));
	m_bWorldNpcBehaviorDraftDirty = true;
	m_bWorldNpcWaypointPickArmed = false;
	m_WorldGameplayStatus = "Waypoint added to the NPC behavior draft";

	return true;
}

// Try_PickPlacementPosition(picked) 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_bWorldNpcBatchCenterValid에 기록한다. m_NavigationDocument.Get_CellHeight에 cellIndex를 인자로 전달한다.
bool_t CMapTool::Try_PickWorldNpcBatchCenter()
{
	float3_t picked{};

	// 판단 1. XMLoadFloat3도 picked를 사용하므로 먼저 Try_PickPlacementPosition의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_PickPlacementPosition(picked))
	{
		m_WorldGameplayStatus = "NPC batch center pick missed the map surface";
		return false;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_NavigationDocument.Is_Ready())
	{
		m_WorldGameplayStatus = "NPC batch placement requires loaded navigation";
		return false;
	}

	int32_t cellX = 0;
	int32_t cellZ = 0;

	if (!m_NavigationDocument.World_ToCell(XMLoadFloat3(&picked), cellX, cellZ))
	{
		m_WorldGameplayStatus = "NPC batch center is outside navigation bounds";
		return false;
	}

	const uint32_t cellIndex = m_NavigationDocument.To_Index(cellX, cellZ);

	if (!m_NavigationDocument.Has_ResolvedHeight(cellIndex) ||
		NAVGRID_AUTHORING_CELL_STATE::WALKABLE != m_NavigationDocument.Get_CellState(cellIndex))
	{
		m_WorldGameplayStatus = "NPC batch center must be on walkable navigation";
		return false;
	}

	picked.y = m_NavigationDocument.Get_CellHeight(cellIndex);
	m_WorldNpcBatchCenter = picked;
	m_bWorldNpcBatchCenterValid = true;
	m_bWorldNpcBatchCenterPickArmed = false;
	m_WorldNpcBatchDraft.clear();
	m_iWorldNpcBatchDraftBaseRevision = 0;
	m_WorldGameplayStatus = "NPC batch center stored";

	return true;
}

// stagedBatch의 내용을 m_WorldNpcBatchDraft로 이동해 보관한다. m_WorldGameplayDocument에서 m_SelectedWorldPlacementId에 대응하는 항목을 찾는다.
bool_t CMapTool::Place_WorldNpcBatch()
{
	vector<string> archetypePool(m_WorldNpcBatchArchetypePool.begin(), m_WorldNpcBatchArchetypePool.end());
	std::sort(archetypePool.begin(), archetypePool.end());

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	// 실패 조건 1. 일괄 배치에 사용할 실제 NPC 원형 목록과 선택 항목이 있어야 한다.
	// 실패 조건 2. 영역·수량·최소 간격 등 배치 매개변수가 유효한 경우에만 여러 NPC 위치를 계산한다.
	if (archetypePool.empty() ||
		!std::all_of(
			archetypePool.begin(),
			archetypePool.end(),
			[](const string& archetypeId)
			{
				return nullptr != CActorCatalog::Find_Npc(archetypeId);
			}) ||
		!m_bWorldNpcBatchCenterValid || !m_NavigationDocument.Is_Ready() || 0u == m_iWorldNpcBatchCount ||
		m_iWorldNpcBatchCount > 128u || m_iWorldNpcBatchSeed == 0u || m_fWorldNpcBatchRadius < 0.5f ||
		m_fWorldNpcBatchRadius > 100.f || m_fWorldNpcBatchMinimumSpacing < 0.25f ||
		m_fWorldNpcBatchMinimumSpacing > 20.f)
	{
		m_WorldGameplayStatus = "NPC batch settings or selected archetype are invalid";
		return false;
	}

	size_t worldEntityCount = 0;

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : m_WorldGameplayDocument.Get_Placements())
	{
		if (placement.isEnabled &&
			(WORLD_PLACEMENT_KIND::NPC == placement.eKind || WORLD_PLACEMENT_KIND::BOSS == placement.eKind))
		{
			++worldEntityCount;
		}
	}

	if (worldEntityCount + m_iWorldNpcBatchCount > 256u)
	{
		m_WorldGameplayStatus = "NPC batch exceeds the 256 world entity budget";
		return false;
	}

	const WORLD_GAMEPLAY_PLACEMENT* behaviorSource = nullptr;

	if (m_bWorldNpcBatchCopySelectedBehavior)
	{
		if (m_bWorldNpcBehaviorDraftDirty)
		{
			m_WorldGameplayStatus = "Apply or Revert the selected NPC behavior before staging a batch";
			return false;
		}

		behaviorSource = m_WorldGameplayDocument.Find(m_SelectedWorldPlacementId);

		// 판단 2. behaviorSource의 멤버 npcBehavior에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == behaviorSource || WORLD_PLACEMENT_KIND::NPC != behaviorSource->eKind ||
			!behaviorSource->npcBehavior.has_value())
		{
			m_WorldGameplayStatus = "Batch behavior copy requires a selected NPC with applied behavior";
			return false;
		}
	}

	vector<float3_t> accepted;
	accepted.reserve(m_iWorldNpcBatchCount);
	uint32_t rngState = m_iWorldNpcBatchSeed;
	auto nextRandom = [&rngState]()
	{
		rngState ^= rngState << 13;
		rngState ^= rngState >> 17;
		rngState ^= rngState << 5;
		return static_cast<f32_t>((rngState >> 8) * (1.0 / 16777216.0));
	};
	const f32_t minimumNpcCenterSpacing = (std::max)(m_fWorldNpcBatchMinimumSpacing, PLAYER_HALF_EXTENT_X * 2.f);
	const f32_t minimumNpcCenterSpacingSquared = minimumNpcCenterSpacing * minimumNpcCenterSpacing;
	const f32_t collisionClearance = (std::max)(m_fWorldNpcBatchMinimumSpacing, PLAYER_HALF_EXTENT_X);
	const uint32_t maximumAttempts = m_iWorldNpcBatchCount * 256u;

	for (uint32_t attempt = 0; attempt < maximumAttempts && accepted.size() < m_iWorldNpcBatchCount; ++attempt)
	{
		const f32_t radius = std::sqrt(nextRandom()) * m_fWorldNpcBatchRadius;
		const f32_t angle = nextRandom() * DirectX::XM_2PI;
		float3_t candidate(
			m_WorldNpcBatchCenter.x + std::cos(angle) * radius,
			m_WorldNpcBatchCenter.y,
			m_WorldNpcBatchCenter.z + std::sin(angle) * radius);
		int32_t cellX = 0;
		int32_t cellZ = 0;

		if (!m_NavigationDocument.World_ToCell(XMLoadFloat3(&candidate), cellX, cellZ))
		{
			continue;
		}

		const uint32_t cellIndex = m_NavigationDocument.To_Index(cellX, cellZ);

		if (!m_NavigationDocument.Has_ResolvedHeight(cellIndex) ||
			NAVGRID_AUTHORING_CELL_STATE::WALKABLE != m_NavigationDocument.Get_CellState(cellIndex))
		{
			continue;
		}

		candidate.y = m_NavigationDocument.Get_CellHeight(cellIndex);

		bool_t overlaps = false;

		for (const WORLD_GAMEPLAY_PLACEMENT& placement : m_WorldGameplayDocument.Get_Placements())
		{
			if (WORLD_PLACEMENT_KIND::NPC == placement.eKind && placement.isEnabled &&
				NpcBatchBodiesOverlapVertically(candidate.y, placement.position.y))
			{
				const f32_t dx = candidate.x - placement.position.x;
				const f32_t dz = candidate.z - placement.position.z;

				if (dx * dx + dz * dz < minimumNpcCenterSpacingSquared)
				{
					overlaps = true;
					break;
				}
			}
			else if (
				WORLD_PLACEMENT_KIND::COLLISION_BOX == placement.eKind && placement.isEnabled &&
				NpcBatchBodyOverlapsCollisionHeight(candidate.y, placement))
			{
				const f32_t radians = -DirectX::XMConvertToRadians(placement.yawDegrees);
				const f32_t dx = candidate.x - placement.position.x;
				const f32_t dz = candidate.z - placement.position.z;
				const f32_t localX = dx * std::cos(radians) - dz * std::sin(radians);
				const f32_t localZ = dx * std::sin(radians) + dz * std::cos(radians);

				if (std::abs(localX) <= placement.halfExtents.x + collisionClearance &&
					std::abs(localZ) <= placement.halfExtents.z + collisionClearance)
				{
					overlaps = true;
					break;
				}
			}
		}

		if (!overlaps)
		{
			for (const float3_t& existing : accepted)
			{
				if (!NpcBatchBodiesOverlapVertically(candidate.y, existing.y))
				{
					continue;
				}

				const f32_t dx = candidate.x - existing.x;
				const f32_t dz = candidate.z - existing.z;

				if (dx * dx + dz * dz < minimumNpcCenterSpacingSquared)
				{
					overlaps = true;
					break;
				}
			}
		}

		if (!overlaps)
		{
			accepted.push_back(candidate);
		}
	}

	if (accepted.size() != m_iWorldNpcBatchCount)
	{
		m_WorldGameplayStatus = "NPC batch could not satisfy navigation and minimum spacing; nothing changed";
		return false;
	}

	CWorldGameplayDocument stagedDocument = m_WorldGameplayDocument;
	vector<WORLD_GAMEPLAY_PLACEMENT> stagedBatch;
	stagedBatch.reserve(accepted.size());

	for (size_t index = 0; index < accepted.size(); ++index)
	{
		ostringstream id;
		id << m_WorldNpcBatchIdPrefix << '.' << std::setw(3) << std::setfill('0') << index + 1u;
		WORLD_GAMEPLAY_PLACEMENT placement;
		placement.placementId = id.str();
		placement.eKind = WORLD_PLACEMENT_KIND::NPC;

		const size_t archetypeIndex =
			(std::min)(archetypePool.size() - 1u, static_cast<size_t>(nextRandom() * archetypePool.size()));

		placement.archetypeId = archetypePool[archetypeIndex];
		placement.position = accepted[index];
		placement.yawDegrees = m_bWorldNpcBatchRandomYaw ? nextRandom() * 360.f : 0.f;
		placement.isEnabled = true;

		// 판단 3. behaviorSource의 참조를 얻은 경우에만 멤버 npcBehavior에 접근한다.
		if (nullptr != behaviorSource)
		{
			placement.npcBehavior = behaviorSource->npcBehavior;
			WORLD_NPC_BEHAVIOR& behavior = *placement.npcBehavior;
			behavior.lookTargetPlacementId.clear();
			behavior.randomSeed = m_iWorldNpcBatchSeed + static_cast<uint32_t>(index + 1u);

			if (0u == behavior.randomSeed)
			{
				behavior.randomSeed = 1u;
			}

			for (WORLD_NPC_WAYPOINT& waypoint : behavior.waypoints)
			{
				waypoint.position.x += placement.position.x - behaviorSource->position.x;
				waypoint.position.z += placement.position.z - behaviorSource->position.z;
				int32_t waypointCellX = 0;
				int32_t waypointCellZ = 0;

				if (!m_NavigationDocument.World_ToCell(XMLoadFloat3(&waypoint.position), waypointCellX, waypointCellZ))
				{
					m_WorldGameplayStatus = "Translated batch patrol waypoint is outside navigation";
					return false;
				}

				const uint32_t waypointCellIndex = m_NavigationDocument.To_Index(waypointCellX, waypointCellZ);

				if (!m_NavigationDocument.Has_ResolvedHeight(waypointCellIndex) ||
					NAVGRID_AUTHORING_CELL_STATE::WALKABLE != m_NavigationDocument.Get_CellState(waypointCellIndex))
				{
					m_WorldGameplayStatus = "Translated batch patrol waypoint is not walkable";
					return false;
				}

				waypoint.position.y = m_NavigationDocument.Get_CellHeight(waypointCellIndex);
			}
		}

		if (!stagedDocument.Add(placement, m_WorldGameplayStatus))
		{
			m_WorldGameplayStatus += "; batch transaction rolled back";
			return false;
		}

		stagedBatch.push_back(std::move(placement));
	}

	vector<NPC_PREVIEW_ENTRY> admittedPreviews;

	if (!Stage_WorldNpcPreviews(stagedDocument, admittedPreviews))
	{
		Remove_WorldNpcPreviews(admittedPreviews);
		m_WorldGameplayStatus += "; batch behavior is incompatible with at least one target animation set";
		return false;
	}

	Remove_WorldNpcPreviews(admittedPreviews);
	m_WorldNpcBatchDraft = std::move(stagedBatch);
	m_iWorldNpcBatchDraftBaseRevision = m_WorldGameplayDocument.Get_Revision();
	m_WorldGameplayStatus =
		"Staged NPC batch ghost: " + std::to_string(m_WorldNpcBatchDraft.size()) + " placement(s); confirm or discard";

	return true;
}

// stagedDocument의 내용을 m_WorldGameplayDocument로 이동해 보관한다. Remove_WorldTriggerBoxes에 m_WorldTriggerBoxes를 인자로 전달한다.
bool_t CMapTool::Commit_WorldNpcBatch()
{
	if (m_WorldNpcBatchDraft.empty() || m_iWorldNpcBatchDraftBaseRevision != m_WorldGameplayDocument.Get_Revision())
	{
		m_WorldGameplayStatus = "NPC batch ghost is stale; discard it and stage again";
		return false;
	}

	CWorldGameplayDocument stagedDocument = m_WorldGameplayDocument;

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : m_WorldNpcBatchDraft)
	{
		if (!stagedDocument.Add(placement, m_WorldGameplayStatus))
		{
			m_WorldGameplayStatus += "; batch transaction rolled back";
			return false;
		}
	}

	vector<TRIGGER_BOX_ENTRY> stagedBoxes;
	vector<NPC_PREVIEW_ENTRY> stagedPreviews;

	if (!Stage_WorldTriggerBoxes(stagedDocument, stagedBoxes) ||
		!Stage_WorldNpcPreviews(stagedDocument, stagedPreviews))
	{
		Remove_WorldTriggerBoxes(stagedBoxes);
		Remove_WorldNpcPreviews(stagedPreviews);
		m_WorldGameplayStatus = "NPC batch presentation failed; transaction rolled back";
		return false;
	}

	const size_t expectedNpcCount = static_cast<size_t>(std::count_if(
		stagedDocument.Get_Placements().begin(),
		stagedDocument.Get_Placements().end(),
		[](const WORLD_GAMEPLAY_PLACEMENT& placement)
		{
			return WORLD_PLACEMENT_KIND::NPC == placement.eKind;
		}));

	// 판단 1. 후보 문서에 있는 NPC 수와 생성한 미리보기 수가 같아야 화면과 문서를 함께 교체할 수 있다. 개수가 다르면
	// 이번에 만든 박스와 미리보기만 치우고 기존 문서·배치를 유지한다.
	if (stagedPreviews.size() != expectedNpcCount)
	{
		Remove_WorldTriggerBoxes(stagedBoxes);
		Remove_WorldNpcPreviews(stagedPreviews);
		m_WorldGameplayStatus = "NPC batch preview admission failed; transaction rolled back";
		return false;
	}

	Remove_WorldTriggerBoxes(m_WorldTriggerBoxes);
	Remove_WorldNpcPreviews(m_WorldNpcPreviews);
	m_WorldGameplayDocument = std::move(stagedDocument);
	m_WorldTriggerBoxes = std::move(stagedBoxes);
	m_WorldNpcPreviews = std::move(stagedPreviews);
	m_bWorldGameplayDirty = true;

	const size_t committedCount = m_WorldNpcBatchDraft.size();

	m_WorldNpcBatchDraft.clear();
	m_iWorldNpcBatchDraftBaseRevision = 0;
	m_WorldGameplayStatus = "Committed NPC batch: " + std::to_string(committedCount) + " placement(s)";

	return true;
}

// m_WorldNpcBehaviorDraftPlacementId 값이 placement.placementId와 같은 경우 이 단계에서 반환한다. false 값을 m_bWorldNpcBehaviorDraftDirty에 기록한다. placement.placementId 값을 m_WorldNpcBehaviorDraftPlacementId에 대응시켜 기록한다.
void CMapTool::Sync_WorldNpcBehaviorDraft(const WORLD_GAMEPLAY_PLACEMENT& placement)
{
	// 판단 1. m_WorldNpcBehaviorDraftPlacementId 갱신에 필요한 m_WorldNpcBehaviorDraftPlacementId의 조건을 먼저 확인한다.
	// m_WorldNpcBehaviorDraftPlacementId == placement.placementId인 경우에는 이 호출을 끝낸다.
	if (m_WorldNpcBehaviorDraftPlacementId == placement.placementId)
	{
		return;
	}

	m_WorldNpcBehaviorDraftPlacementId = placement.placementId;
	m_WorldNpcBehaviorDraft = placement.npcBehavior;
	m_bWorldNpcBehaviorDraftDirty = false;
	m_bWorldNpcWaypointPickArmed = false;
}

// placement가 null인 경우 또는 WORLD_PLACEMENT_KIND::NPC 값이 placement->eKind와 다른 경우 false를 반환한다. stagedPreviews의 내용을 m_WorldNpcPreviews로 이동해 보관한다. Remove_WorldNpcPreviews에 m_WorldNpcPreviews를 인자로 전달한다.
bool_t CMapTool::Apply_WorldNpcBehaviorDraft()
{
	WORLD_GAMEPLAY_PLACEMENT* placement = m_WorldGameplayDocument.Find(m_WorldNpcBehaviorDraftPlacementId);

	if (nullptr == placement || WORLD_PLACEMENT_KIND::NPC != placement->eKind)
	{
		m_WorldGameplayStatus = "NPC behavior apply requires the selected NPC";
		return false;
	}

	WORLD_GAMEPLAY_PLACEMENT stagedPlacement = *placement;
	stagedPlacement.npcBehavior = m_WorldNpcBehaviorDraft;

	if (!CWorldGameplayDocument::Is_Valid(stagedPlacement))
	{
		m_WorldGameplayStatus = "NPC behavior draft failed contract validation";
		return false;
	}

	if (stagedPlacement.npcBehavior.has_value() && !stagedPlacement.npcBehavior->lookTargetPlacementId.empty())
	{
		const WORLD_GAMEPLAY_PLACEMENT* target =
			m_WorldGameplayDocument.Find(stagedPlacement.npcBehavior->lookTargetPlacementId);

		if (nullptr == target || WORLD_PLACEMENT_KIND::NPC != target->eKind || !target->isEnabled ||
			target->placementId == stagedPlacement.placementId)
		{
			m_WorldGameplayStatus = "NPC look target must reference another enabled NPC";
			return false;
		}
	}

	if (!Validate_WorldNpcBehaviorNavigation(
			stagedPlacement,
			m_NavigationDocument,
			m_RuntimeBlockerDocument,
			m_WorldGameplayStatus))
	{
		return false;
	}

	if (stagedPlacement.npcBehavior.has_value())
	{
		const auto preview = std::find_if(
			m_WorldNpcPreviews.begin(),
			m_WorldNpcPreviews.end(),
			[&](const NPC_PREVIEW_ENTRY& entry)
			{
				return entry.placementId == stagedPlacement.placementId;
			});
		const shared_ptr<CModel> model =
			m_WorldNpcPreviews.end() != preview && nullptr != preview->object ? preview->object->Get_Model() : nullptr;

		// 판단 1. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == model)
		{
			m_WorldGameplayStatus = "NPC behavior apply requires an admitted preview model";
			return false;
		}

		const auto hasClip = [&model](const string& clipName)
		{
			// 판단 2. clipName에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
			if (clipName.empty())
			{
				return true;
			}

			for (uint32_t index = 0; index < model->Get_NumAnimations(); ++index)
			{
				const char_t* candidate = model->Get_AnimationName(index);

				if (nullptr != candidate && clipName == candidate)
				{
					return true;
				}
			}

			return false;
		};

		if (!hasClip(stagedPlacement.npcBehavior->walkClip) || !std::all_of(
																   stagedPlacement.npcBehavior->actions.begin(),
																   stagedPlacement.npcBehavior->actions.end(),
																   [&hasClip](const WORLD_NPC_ACTION& action)
																   {
																	   return hasClip(action.clipName);
																   }))
		{
			m_WorldGameplayStatus = "NPC behavior contains a clip missing from this animation set";
			return false;
		}
	}

	CWorldGameplayDocument previous = m_WorldGameplayDocument;
	*placement = std::move(stagedPlacement);
	m_WorldGameplayDocument.Mark_Edited();
	vector<NPC_PREVIEW_ENTRY> stagedPreviews;

	if (!Stage_WorldNpcPreviews(m_WorldGameplayDocument, stagedPreviews))
	{
		m_WorldGameplayDocument = std::move(previous);
		return false;
	}

	Remove_WorldNpcPreviews(m_WorldNpcPreviews);
	m_WorldNpcPreviews = std::move(stagedPreviews);
	m_bWorldGameplayDirty = true;
	m_bWorldNpcBehaviorDraftDirty = false;
	m_bWorldNpcWaypointPickArmed = false;
	m_WorldGameplayStatus = "NPC behavior applied; save Gameplay to publish it";

	return true;
}

// Try_PickPlacementPosition(position) 검사를 통과하지 못한 경우 false를 반환한다. stagedBoxes의 내용을 m_SpawnAnchorBoxes로 이동해 보관한다. anchor.anchorId 값을 m_SelectedSpawnAnchorId에 대응시켜 기록한다.
bool_t CMapTool::Try_PlaceSpawnAnchor()
{
	float3_t position{};

	// 판단 1. anchor.anchorId 갱신은 Try_PickPlacementPosition 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Try_PickPlacementPosition(position))
	{
		m_WorldGameplayStatus = "Spawn anchor placement failed: map pick missed";
		return false;
	}

	SPAWN_ANCHOR_RECORD anchor;
	anchor.anchorId = m_SpawnAnchorId;
	anchor.position = position;

	// 판단 2. Remove_WorldTriggerBoxes 호출에 필요한 m_SpawnGroupDocument의 조건을 먼저 확인한다.
	// !m_SpawnGroupDocument.Add_Anchor(anchor, m_WorldGameplayStatus)인 경우에는 false를 반환한다.
	if (!m_SpawnGroupDocument.Add_Anchor(anchor, m_WorldGameplayStatus))
	{
		return false;
	}

	vector<TRIGGER_BOX_ENTRY> stagedBoxes;

	if (!Stage_SpawnAnchorBoxes(m_SpawnGroupDocument, stagedBoxes))
	{
		string removeStatus;

		m_SpawnGroupDocument.Remove_Anchor(anchor.anchorId, removeStatus);
		return false;
	}

	Remove_WorldTriggerBoxes(m_SpawnAnchorBoxes);
	m_SpawnAnchorBoxes = std::move(stagedBoxes);
	m_SelectedSpawnAnchorId = anchor.anchorId;
	m_bSpawnAnchorPlacementArmed = false;
	m_bSpawnGroupsDirty = true;

	return true;
}

// path가 비어 있는 경우 false를 반환한다. stagedDocument의 내용을 m_SpawnGroupDocument로 이동해 보관한다. Remove_WorldTriggerBoxes에 m_SpawnAnchorBoxes를 인자로 전달한다.
bool_t CMapTool::Load_SpawnGroups()
{
	const std::filesystem::path path = Get_SpawnGroupsPath();

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		m_WorldGameplayStatus = "Spawn group load requires a gameplay Area";
		return false;
	}

	CSpawnGroupDocument stagedDocument;

	if (!stagedDocument.Load(path, m_Catalog.Get_AreaId(), m_WorldGameplayStatus))
	{
		return false;
	}

	vector<TRIGGER_BOX_ENTRY> stagedBoxes;

	if (!Stage_SpawnAnchorBoxes(stagedDocument, stagedBoxes))
	{
		return false;
	}

	Remove_WorldTriggerBoxes(m_SpawnAnchorBoxes);
	m_SpawnGroupDocument = std::move(stagedDocument);
	m_SpawnAnchorBoxes = std::move(stagedBoxes);
	m_SelectedSpawnAnchorId.clear();
	m_SelectedSpawnGroupId.clear();
	m_SelectedSpawnWaveId.clear();
	m_bSpawnAnchorPlacementArmed = false;
	m_bSpawnGroupsDirty = false;

	return true;
}

// path가 비어 있는 경우 false를 반환한다. false 값을 m_bSpawnGroupsDirty에 기록한다. m_SpawnGroupDocument.Save에 path, m_Catalog.Get_AreaId(), m_WorldGameplayStatus를 인자로 전달한다.
bool_t CMapTool::Save_SpawnGroups()
{
	const std::filesystem::path path = Get_SpawnGroupsPath();

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		m_WorldGameplayStatus = "Spawn group save requires a gameplay Area";
		return false;
	}

	if (!m_SpawnGroupDocument.Save(path, m_Catalog.Get_AreaId(), m_WorldGameplayStatus))
	{
		return false;
	}

	m_bSpawnGroupsDirty = false;

	return true;
}

bool_t CMapTool::Stage_SpawnAnchorBoxes(const CSpawnGroupDocument& document, vector<TRIGGER_BOX_ENTRY>& outEntries)
{
	outEntries.clear();

	// 판단 1. outEntries에 넣을 값은 document.Get_Anchors()의 각 항목에서 가져온다.
	for (const SPAWN_ANCHOR_RECORD& anchor : document.Get_Anchors())
	{
		CTrigger_Box::TRIGGER_BOX_DESC desc{};
		desc.placementId = anchor.anchorId;
		desc.position = anchor.position;
		desc.halfExtents = float3_t(0.35f, 0.35f, 0.35f);
		desc.yawDegrees = anchor.yawDegrees;
		desc.isEnabled = true;
		desc.isCollisionBox = false;
		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_iAuthoringLevelIndex,
					TEXT("Prototype_GameObject_TriggerBox"),
					m_iAuthoringLevelIndex,
					TEXT("Layer_SpawnAnchors"),
					&desc,
					&gameObject)))
		{
			for (const TRIGGER_BOX_ENTRY& entry : outEntries)
			{
				if (nullptr != entry.object)
				{
					CGameInstance::Get().Remove_GameObject_from_Layer(
						m_iAuthoringLevelIndex,
						TEXT("Layer_SpawnAnchors"),
						static_pointer_cast<CGameObject>(entry.object));
				}
			}

			outEntries.clear();
			m_WorldGameplayStatus = "Spawn anchor presentation failed: " + anchor.anchorId +
									" could not clone Prototype_GameObject_TriggerBox on Level " +
									std::to_string(m_iAuthoringLevelIndex);
			return false;
		}

		shared_ptr<CTrigger_Box> triggerBox = dynamic_pointer_cast<CTrigger_Box>(gameObject);

		// 판단 1-1. triggerBox의 멤버 Set_Selected에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == triggerBox)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_SpawnAnchors"),
				gameObject);
			Remove_WorldTriggerBoxes(outEntries);
			m_WorldGameplayStatus = "Spawn anchor clone type mismatch: " + anchor.anchorId;
			return false;
		}

		triggerBox->Set_Selected(anchor.anchorId == m_SelectedSpawnAnchorId);
		triggerBox->Set_AuthoringVisible(m_bOpen && TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode);
		outEntries.push_back({anchor.anchorId, std::move(triggerBox)});
	}

	return true;
}

bool_t CMapTool::Stage_WorldTriggerBoxes(const CWorldGameplayDocument& document, vector<TRIGGER_BOX_ENTRY>& outEntries)
{
	outEntries.clear();

	// 판단 1. outEntries에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind &&
			WORLD_PLACEMENT_KIND::COLLISION_BOX != placement.eKind)
		{
			continue;
		}

		CTrigger_Box::TRIGGER_BOX_DESC desc{};
		desc.placementId = placement.placementId;
		desc.position = placement.position;
		desc.halfExtents = placement.halfExtents;
		desc.yawDegrees = placement.yawDegrees;
		desc.isEnabled = placement.isEnabled;
		desc.isCollisionBox = WORLD_PLACEMENT_KIND::COLLISION_BOX == placement.eKind;
		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_iAuthoringLevelIndex,
					TEXT("Prototype_GameObject_TriggerBox"),
					m_iAuthoringLevelIndex,
					TEXT("Layer_TriggerBoxes"),
					&desc,
					&gameObject)))
		{
			Remove_WorldTriggerBoxes(outEntries);
			m_WorldGameplayStatus = "Trigger Box presentation stage failed: " + placement.placementId;
			return false;
		}

		shared_ptr<CTrigger_Box> triggerBox = dynamic_pointer_cast<CTrigger_Box>(gameObject);

		// 판단 1-1. triggerBox의 멤버 Set_Selected에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == triggerBox)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_TriggerBoxes"),
				gameObject);
			Remove_WorldTriggerBoxes(outEntries);
			m_WorldGameplayStatus = "Trigger Box clone type mismatch: " + placement.placementId;
			return false;
		}

		triggerBox->Set_Selected(m_SelectedWorldPlacementId == placement.placementId);
		triggerBox->Set_AuthoringVisible(m_bOpen && TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode);
		outEntries.push_back({placement.placementId, std::move(triggerBox)});
	}

	return true;
}

// 맵 저작 레벨의 전용 레이어에서 트리거 박스 표시 객체를 제거하고 추적 목록을 비운다.
void CMapTool::Remove_WorldTriggerBoxes(vector<TRIGGER_BOX_ENTRY>& entries)
{
	// 판단 1. 같은 목록에 트리거 박스와 스폰 기준점이 들어올 수 있다. 유효한 저작 레벨의 두 레이어에서 해당 객체를
	// 빼고, 레벨을 이미 떠났더라도 도구 쪽 참조는 비운다.
	for (const TRIGGER_BOX_ENTRY& entry : entries)
	{
		if (nullptr != entry.object && m_iAuthoringLevelIndex < ETOUI(LEVEL::END))
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_TriggerBoxes"),
				static_pointer_cast<CGameObject>(entry.object));
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_SpawnAnchors"),
				static_pointer_cast<CGameObject>(entry.object));
		}
	}

	entries.clear();
}

// 0 값이 skippedCount 미만인 경우 false를 반환한다. placement.npcBehavior->actions의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t CMapTool::Stage_WorldNpcPreviews(
	const CWorldGameplayDocument& document,
	vector<NPC_PREVIEW_ENTRY>& outEntries,
	const CNavGridPaintDocument* pNavigation,
	const CNavRuntimeBlockerDocument* pBlockers)
{
	outEntries.clear();

	if (m_iAuthoringLevelIndex >= ETOUI(LEVEL::END) || nullptr == m_pDevice || nullptr == m_pContext)
	{
		return false;
	}

	size_t skippedCount = 0;

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::NPC != placement.eKind)
		{
			continue;
		}

		string navigationStatus;

		// 판단 1. CActorCatalog::Find_Npc도 placement를 사용하므로 먼저 Validate_WorldNpcBehaviorNavigation의 결과를 확인한다.
		// 이 경우에는 false를 반환한다.
		if (!Validate_WorldNpcBehaviorNavigation(
				placement,
				nullptr != pNavigation ? *pNavigation : m_NavigationDocument,
				nullptr != pBlockers ? *pBlockers : m_RuntimeBlockerDocument,
				navigationStatus))
		{
			m_WorldGameplayStatus = std::move(navigationStatus);
			Remove_WorldNpcPreviews(outEntries);
			return false;
		}

		const NPC_ACTOR_ENTRY* actor = CActorCatalog::Find_Npc(placement.archetypeId);
		const wstring_t modelTag = CLoading_Npc::Get_ModelPrototypeTag(placement.archetypeId);

		// 판단 2. actor의 멤버 idleClip에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == actor || modelTag.empty() ||
			FAILED(
				CLoading_Npc::Ensure_Prototypes(m_pDevice, m_pContext, m_iAuthoringLevelIndex, placement.archetypeId)))
		{
			++skippedCount;
			continue;
		}

		CActorObject::ACTOR_DESC desc{};
		desc.iPrototypeLevelIndex = m_iAuthoringLevelIndex;
		desc.strModelTag = modelTag;
		desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		desc.pIdleClip = placement.npcIdleClip.empty() ? actor->idleClip.c_str() : placement.npcIdleClip.c_str();
		desc.bSuppressRootMotion = true;
		desc.vPosition = placement.position;
		desc.fYawDegree = placement.yawDegrees;
		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_iAuthoringLevelIndex,
					CLoading_Npc::Get_ObjectPrototypeTag(placement.archetypeId),
					m_iAuthoringLevelIndex,
					TEXT("Layer_NpcPreviews"),
					&desc,
					&gameObject)))
		{
			++skippedCount;
			continue;
		}

		shared_ptr<CActorObject> npc = dynamic_pointer_cast<CActorObject>(gameObject);

		// 판단 3. npc의 멤버 Get_Model에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == npc)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_NpcPreviews"),
				gameObject);
			++skippedCount;
			continue;
		}

		const shared_ptr<CModel> model = npc->Get_Model();
		const auto hasClip = [&model](const string& clipName)
		{
			// 판단 4. clipName에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
			if (clipName.empty())
			{
				return true;
			}

			if (nullptr == model)
			{
				return false;
			}

			for (uint32_t index = 0; index < model->Get_NumAnimations(); ++index)
			{
				const char_t* candidate = model->Get_AnimationName(index);

				if (nullptr != candidate && clipName == candidate)
				{
					return true;
				}
			}

			return false;
		};
		const bool_t clipsValid = hasClip(placement.npcIdleClip) &&
								  (!placement.npcBehavior.has_value() || (hasClip(placement.npcBehavior->walkClip) &&
																		  std::all_of(
																			  placement.npcBehavior->actions.begin(),
																			  placement.npcBehavior->actions.end(),
																			  [&hasClip](const WORLD_NPC_ACTION& action)
																			  {
																				  return hasClip(action.clipName);
																			  })));

		if (!clipsValid)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_NpcPreviews"),
				gameObject);
			++skippedCount;
			continue;
		}

		outEntries.push_back({placement.placementId, placement.archetypeId, std::move(npc)});
	}

	if (0 < skippedCount)
	{
		m_WorldGameplayStatus = "NPC preview stage failed for " + std::to_string(skippedCount) +
								" placement(s): archetype, asset, or authored clip admission failed";
		Remove_WorldNpcPreviews(outEntries);
		return false;
	}

	return true;
}

// 저작 레벨의 NPC 미리보기 객체들을 전용 레이어에서 제거하고 목록을 비워 초안 표시를 정리한다.
void CMapTool::Remove_WorldNpcPreviews(vector<NPC_PREVIEW_ENTRY>& entries)
{
	// 판단 1. NPC 미리보기는 저작 레벨의 Layer_NpcPreviews에 속한다. 유효한 레벨에서만 레이어 제거를
	// 요청하고, 레벨이 사라진 경우에도 초안이 붙들고 있던 객체 참조는 내려놓는다.
	for (const NPC_PREVIEW_ENTRY& entry : entries)
	{
		if (nullptr != entry.object && m_iAuthoringLevelIndex < ETOUI(LEVEL::END))
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_iAuthoringLevelIndex,
				TEXT("Layer_NpcPreviews"),
				static_pointer_cast<CGameObject>(entry.object));
		}
	}

	entries.clear();
}

// 직접 호출 · CMapTool::Update_WorldInteraction(MapTool.cpp)
// 입력 isVisible를 entry.object->Set_AuthoringVisible에 전달한다.
void CMapTool::Update_WorldTriggerBoxPresentation(const bool_t isVisible)
{
	for (TRIGGER_BOX_ENTRY& entry : m_WorldTriggerBoxes)
	{
		// 판단 1. entry.object의 멤버 Set_AuthoringVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == entry.object)
		{
			continue;
		}

		entry.object->Set_AuthoringVisible(isVisible);
		entry.object->Set_Selected(entry.placementId == m_SelectedWorldPlacementId);
	}

	for (TRIGGER_BOX_ENTRY& entry : m_SpawnAnchorBoxes)
	{
		if (nullptr == entry.object)
		{
			continue;
		}

		entry.object->Set_AuthoringVisible(isVisible);
		entry.object->Set_Selected(entry.placementId == m_SelectedSpawnAnchorId);
	}

	/* Destruction outlines follow their own mode instead of the gameplay
	   visibility flag the two loops above share. */
	const string pickedId = std::to_string(m_iSelectedDeployPlacementId);

	for (TRIGGER_BOX_ENTRY& entry : m_DestructionHighlightBoxes)
	{
		if (nullptr == entry.object)
		{
			continue;
		}

		entry.object->Set_AuthoringVisible(m_bOpen && TOOL_MODE::WORLD_DESTRUCTION == m_eToolMode);
		entry.object->Set_Selected(entry.placementId == pickedId);
	}
}

// 현재 Area가 gameplay 문서를 요구하는지 확인하고 그 정책에 맞는 월드 gameplay 경로를 반환한다.
std::filesystem::path CMapTool::Get_WorldGameplayPath() const
{
	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();

	return nullptr != active && EDITOR_GAMEPLAY_POLICY::REQUIRED == active->gameplayPolicy ? active->gameplayDocument
																						   : std::filesystem::path{};
}

// gameplayPath.empty() ? std::filesystem::path{} : gameplayPath.parent_path() / L"SpawnGroups.world.json" 경로를 조합해 호출 측이 사용할 파일 위치를 반환한다.
std::filesystem::path CMapTool::Get_SpawnGroupsPath() const
{
	const std::filesystem::path gameplayPath = Get_WorldGameplayPath();

	return gameplayPath.empty() ? std::filesystem::path{} : gameplayPath.parent_path() / L"SpawnGroups.world.json";
}

// descriptor가 null인 경우 또는 descriptor->encounterReference가 비어 있는 경우 false를 반환한다. staged의 내용을 m_EncounterReference로 이동해 보관한다. staged.Load에 status를 인자로 전달한다.
bool_t CMapTool::Load_EncounterReference()
{
	const EDITOR_AREA_DESCRIPTOR* descriptor = Get_ActiveEditorArea();

	// 판단 1. descriptor의 멤버 encounterReference에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == descriptor || descriptor->encounterReference.empty())
	{
		m_EncounterReferenceStatus = "Active Area declares no encounter reference";
		return false;
	}

	CEncounterPatternReference staged;
	string status;

	if (!staged.Load(descriptor->encounterReference, status))
	{
		m_EncounterReferenceStatus = status;
		return false;
	}

	if (m_DestructionDocument.Is_Ready() && !Validate_DestructionExternalReferences(
												m_DestructionDocument,
												Authoring_Deploy(),
												m_RuntimeBlockerDocument,
												m_WorldGameplayDocument,
												staged,
												status))
	{
		m_EncounterReferenceStatus = status;
		return false;
	}

	m_EncounterReference = std::move(staged);
	m_EncounterReferenceStatus = status;

	if (nullptr == m_EncounterReference.Find_Pattern(m_SelectedDestructionPatternId))
	{
		m_SelectedDestructionPatternId.clear();
	}

	return true;
}
NS_END
