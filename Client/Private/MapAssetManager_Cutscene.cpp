#include "MapAssetManager.h"
#include "MapAssetObject.h"
#include "MapGpuScene.h"
#include "MapAssetRenderUtils.h"
#include "GameInstance.h"
#include "Model.h"
#include "MeshLod.h"
#include <cstring>

// 컷신이 지정한 배치의 표시와 거리 컬링을 관리하고 종료 시 기존 표시 상태를 복원한다.
NS_BEGIN(Client)

// 이전 bool 진입점도 typed geometry 전파를 먼저 거친다.
void CMapAssetManager::Set_CutsceneGeometryEnabled(bool enabled)
{
	// 기존 bool 호출자가 대상 lease의 AUTO/HIDDEN 선택을 atlas ON으로 덮어쓰지 않게 한다.
	// 판단 1. atlas 상태는 별도로 소유한다.
	if (m_CutsceneTargetedStats.active)
	{
		Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE::AUTO);
		return;
	}

	Set_CutsceneGeometryPreviewMode(
		enabled ? Engine::MESH_LOD_PREVIEW_MODE::LEGACY_EIGHTH : Engine::MESH_LOD_PREVIEW_MODE::AUTO);
	Set_CutsceneColorProxyEnabled(enabled);
}

// Level Update가 frame 정책을 먼저 확정하고 standalone/batch/GPU resident를 함께 갱신한다.
// 명시 비교는 atlas를 사용하지 않는다. native HLOD 허용만 바뀌어도 이전 claim을 무효화한다.
// 적격성·누락 후보의 원본 복귀는 기존 모델 경계가 책임지며 잘못된 mode는 상태를 보존한다.
// 대표 호출 위치 · CMapAssetManager::Clear
void CMapAssetManager::Set_CutsceneGeometryPreviewMode(
	const Engine::MESH_LOD_PREVIEW_MODE mode, const bool allowHlodWithLowPoly)
{
	if (!m_StaticBatchFrame || mode >= Engine::MESH_LOD_PREVIEW_MODE::END)
	{
		return;
	}

	// 판단 1. 대상 최적화는 전체 맵 preview와 분리한다. 나머지 맵은 AUTO/HLOD로 유지하고
	// Level이 매 frame AUTO를 다시 보내더라도 선택된 성 proxy lease를 끄지 않는다.
	if (m_CutsceneTargetedStats.active && !Validate_CutsceneTargetedGeometry())
	{
		End_CutsceneTargetedGeometry();
	}

	const auto effectiveMode = m_CutsceneTargetedStats.active ? Engine::MESH_LOD_PREVIEW_MODE::AUTO : mode;
	const bool effectiveHlod = m_CutsceneTargetedStats.active ? false : allowHlodWithLowPoly;
	const bool targetProxy =
		m_CutsceneTargetedStats.active && m_CutsceneTargetedStats.mode == CUTSCENE_TARGETED_GEOMETRY_MODE::PROXY;

	Set_CutsceneColorProxyEnabled(targetProxy);

	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Set_Counter(
			Engine::EProfilerCounter::MapLowGeometryLeaseActive,
			(targetProxy || effectiveMode >= Engine::MESH_LOD_PREVIEW_MODE::HALF) ? 1u : 0u);
	}

	if (m_StaticBatchFrame->meshLodPreviewMode == effectiveMode &&
		m_StaticBatchFrame->meshLodPreviewHlodEnabled == effectiveHlod)
	{
		return;
	}

	m_StaticBatchFrame->meshLodPreviewMode = effectiveMode;
	m_StaticBatchFrame->meshLodPreviewHlodEnabled = effectiveHlod;

	for (const auto& entry : m_Placements)
	{
		if (entry.object)
		{
			entry.object->Set_CutsceneGeometryPreviewMode(effectiveMode);
		}
	}

	for (const auto& entry : m_StaticBatches)
	{
		if (entry.object)
		{
			entry.object->Set_CutsceneGeometryPreviewMode(effectiveMode);
		}
	}

	if (m_GpuScene)
	{
		m_GpuScene->Invalidate();
	}
}

// 대상 identity를 모두 검증한 뒤 lease를 교체한다. package 미설치/준비 거절은 실패가
// 아니라 원본 fallback이며, 원본 geometry를 숨기는 commit은 proxy의 기존 preflight가 맡는다.
bool_t CMapAssetManager::Begin_CutsceneTargetedGeometry(
	const span<const CUTSCENE_TARGETED_GEOMETRY_TARGET> targets, const CUTSCENE_TARGETED_GEOMETRY_MODE mode)
{
	// 판단 1. m_StaticBatchFrame의 멤버 cutsceneTargetFilterEnabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_StaticBatchFrame || !m_bCutsceneProxiesAllowed || targets.empty() || targets.size() > m_Placements.size() ||
		targets.size() > UINT32_MAX || mode > CUTSCENE_TARGETED_GEOMETRY_MODE::HIDDEN)
	{
		return false;
	}

	bool_t committed = false;

	try
	{
		unordered_map<uint64_t, const CUTSCENE_TARGETED_GEOMETRY_TARGET*> requested;
		requested.reserve(targets.size());

		for (const auto& target : targets)
		{
			// 판단 2. requested의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!target.placementId || target.assetId.empty() || !requested.emplace(target.placementId, &target).second)
			{
				return false;
			}
		}

		vector<CUTSCENE_TARGETED_TARGET_STATE> staged;
		vector<CUTSCENE_TARGETED_BATCH_STATE> batches;
		unordered_map<CMapStaticBatchObject*, size_t> batchLookup;
		staged.reserve(targets.size());
		batches.reserve(targets.size());

		for (size_t index = 0u; index < m_Placements.size(); ++index)
		{
			const auto& entry = m_Placements[index];
			const auto found = requested.find(entry.record.placementId);

			// 판단 3. requested의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (found == requested.end())
			{
				continue;
			}

			// 판단 4. entry.record.rotationQuaternion.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!found->second || found->second->assetId != entry.record.assetId ||
				bool_t(entry.object) == bool_t(entry.batch) || !Is_FiniteVector(entry.record.position) ||
				!Is_FiniteVector(entry.record.signedScale) || !std::isfinite(entry.record.rotationQuaternion.x) ||
				!std::isfinite(entry.record.rotationQuaternion.y) ||
				!std::isfinite(entry.record.rotationQuaternion.z) ||
				!std::isfinite(entry.record.rotationQuaternion.w) ||
				(entry.object && entry.object->Get_AssetId() != entry.record.assetId) ||
				(entry.batch && entry.batch->Get_AssetId() != entry.record.assetId))
			{
				return false;
			}

			// 같은 stable ID가 runtime에 중복되면 두 번째 행에서 전체를 거부한다.
			found->second = nullptr;
			CUTSCENE_TARGETED_TARGET_STATE state;
			state.placementId = entry.record.placementId;
			state.placementIndex = index;
			state.assetId = entry.record.assetId;
			state.object = entry.object;
			state.batch = entry.batch;
			state.position = entry.record.position;
			state.signedScale = entry.record.signedScale;
			state.rotationQuaternion = entry.record.rotationQuaternion;

			if (entry.batch)
			{
				const auto slot = entry.batch->m_PlacementLookup.find(state.placementId);

				// 판단 5. slot->second를 entry.batch->m_Instances의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (slot == entry.batch->m_PlacementLookup.end() || slot->second >= entry.batch->m_Instances.size() ||
					entry.batch->m_Instances[slot->second].PlacementId != state.placementId)
				{
					return false;
				}

				state.instanceSlot = slot->second;
				state.instanceWorld = entry.batch->m_Instances[slot->second].World;

				const auto [group, inserted] = batchLookup.emplace(entry.batch.get(), batches.size());

				if (inserted)
				{
					CUTSCENE_TARGETED_BATCH_STATE batch;
					batch.owner = entry.batch;
					batches.push_back(std::move(batch));
				}

				batches[group->second].slots.push_back(state.instanceSlot);
			}

			staged.push_back(std::move(state));
		}

		if (staged.size() != targets.size())
		{
			return false;
		}

		for (auto& batch : batches)
		{
			std::sort(batch.slots.begin(), batch.slots.end());
		}

		// 이후에는 준비한 컨테이너 swap과 자기 overlay 값만 commit한다.
		End_CutsceneTargetedGeometry();
		committed = true;
		m_CutsceneTargetedTargets.swap(staged);
		m_CutsceneTargetedBatches.swap(batches);
		m_CutsceneTargetedStats.active = true;
		m_CutsceneTargetedStats.mode = mode;
		m_CutsceneTargetedStats.targetCount = static_cast<uint32_t>(targets.size());
		m_CutsceneTargetedStats.resolvedCount = static_cast<uint32_t>(targets.size());
		m_StaticBatchFrame->cutsceneTargetFilterEnabled = true;

		const bool_t hidden = mode == CUTSCENE_TARGETED_GEOMETRY_MODE::HIDDEN;

		for (const auto& target : m_CutsceneTargetedTargets)
		{
			// 판단 6. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto object = target.object.lock())
			{
				object->Set_CutsceneTargetSuppressed(hidden);
			}
		}

		for (const auto& group : m_CutsceneTargetedBatches)
		{
			if (auto batch = group.owner.lock())
			{
				batch->Apply_CutsceneTargetedGeometry(group.slots, hidden);
			}
		}

		++m_CutsceneTargetedStats.revision;
		Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE::AUTO);
		return m_CutsceneTargetedStats.active;
	}
	catch (...)
	{
		// 판단 7. 준비 중 예외는 이전 lease를 보존한다. commit 이후의 예외는 자기 overlay를 회수해
		// 일부 성만 숨은 채 남기지 않으며 기존 원본 렌더 경로로 복귀한다.
		if (committed)
		{
			End_CutsceneTargetedGeometry();
		}

		return false;
	}
}

bool_t CMapAssetManager::Set_CutsceneTargetedGeometryMode(const CUTSCENE_TARGETED_GEOMETRY_MODE mode)
{
	if (mode > CUTSCENE_TARGETED_GEOMETRY_MODE::HIDDEN || !m_CutsceneTargetedStats.active)
	{
		return false;
	}

	if (!Validate_CutsceneTargetedGeometry())
	{
		End_CutsceneTargetedGeometry();
		return false;
	}

	if (m_CutsceneTargetedStats.mode == mode)
	{
		return true;
	}

	// proxy 선택을 먼저 해제하고 다음 main-thread final-camera에서 새 선택을 확정한다.
	Set_CutsceneColorProxyEnabled(false);

	const bool_t hidden = mode == CUTSCENE_TARGETED_GEOMETRY_MODE::HIDDEN;

	for (const auto& target : m_CutsceneTargetedTargets)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (auto object = target.object.lock())
		{
			object->Set_CutsceneTargetSuppressed(hidden);
		}
	}

	for (const auto& group : m_CutsceneTargetedBatches)
	{
		if (auto batch = group.owner.lock())
		{
			batch->Apply_CutsceneTargetedGeometry(group.slots, hidden);
		}
	}

	m_CutsceneTargetedStats.mode = mode;
	++m_CutsceneTargetedStats.revision;
	Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE::AUTO);

	return true;
}

// 대표 호출 위치 · CMapAssetManager::Clear
// m_CutsceneTargetedTargets에 보관한 항목을 비운다. m_CutsceneTargetedTargets를 비워 등록된 항목을 정리한다.
void CMapAssetManager::End_CutsceneTargetedGeometry()
{
	if (!m_CutsceneTargetedStats.active)
	{
		return;
	}

	Set_CutsceneColorProxyEnabled(false);

	for (const auto& target : m_CutsceneTargetedTargets)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (auto object = target.object.lock())
		{
			object->Set_CutsceneTargetSuppressed(false);
		}
	}

	for (const auto& group : m_CutsceneTargetedBatches)
	{
		if (auto batch = group.owner.lock())
		{
			batch->Apply_CutsceneTargetedGeometry({}, false);
		}
	}

	if (m_StaticBatchFrame)
	{
		m_StaticBatchFrame->cutsceneTargetFilterEnabled = false;
	}

	m_CutsceneTargetedTargets.clear();
	m_CutsceneTargetedBatches.clear();

	const uint64_t revision = m_CutsceneTargetedStats.revision + 1u;

	m_CutsceneTargetedStats = {};
	m_CutsceneTargetedStats.revision = revision;
}

// UI의 읽기 전용 조회다. 실제 선택은 기존 final-camera가 맡으며 여기서 다시 평가하지 않는다.
CMapAssetManager::CUTSCENE_TARGETED_GEOMETRY_STATS CMapAssetManager::Get_CutsceneTargetedGeometryStats() const
{
	auto result = m_CutsceneTargetedStats;

	if (!result.active)
	{
		return result;
	}

	result.selectionFrame = m_StaticBatchFrame ? m_StaticBatchFrame->frameNumber : 0u;

	for (const auto& group : m_CutsceneTargetedBatches)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (auto batch = group.owner.lock())
		{
			if (batch->Has_PreparedColorProxy())
			{
				result.preparedProxyCount += static_cast<uint32_t>(group.slots.size());
			}

			result.selectedProxyCount += batch->Count_CutsceneTargetedProxySelections(result.selectionFrame);
		}
	}

	result.unavailableProxyCount = result.targetCount - result.preparedProxyCount;
	result.hiddenCount = result.mode == CUTSCENE_TARGETED_GEOMETRY_MODE::HIDDEN ? result.resolvedCount : 0u;

	return result;
}

// Level이 고른 성 묶음은 하나의 합집합 경계로 판정한다. 전체 맵 진입점과 같은 lease를
// 사용하므로 범위 전환 때 이전 owner를 먼저 복원하고 두 거리 writer가 겹치지 않게 한다.
// Prepare_CutsceneDistanceCull에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CMapAssetManager::Begin_CutsceneDistanceCull(span<const uint64_t> placementIds)
{
	return Prepare_CutsceneDistanceCull(placementIds, false);
}

// F1 전체 맵 선택은 현재 로드된 배치만 대상으로 한다. 미로드 맵을 추가하거나 저작 Visible,
// 전역 renderer 옵션을 바꾸지 않고 고정 placement의 rest/model world AABB를 준비한다.
// shader wind/native 변형도 이 기준으로 자른다. 변형된 모든 픽셀의 보수적 bounds라는 뜻은 아니다.
// Prepare_CutsceneDistanceCull에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CMapAssetManager::Begin_CutsceneMapDistanceCull()
{
	return Prepare_CutsceneDistanceCull({}, true);
}

// 성공한 컷신 pose만 Level Update에서 받는다. 성 묶음은 union AABB, 전체 맵은 개별 AABB까지의
// 최근접 거리(m)를 쓴다. 전부 판정한 뒤 변경된 batch마다 한 번만 기존 렌더 캐시를 무효화한다.
void CMapAssetManager::Update_CutsceneDistanceCull(
	const float3_t& camera, const f32_t hideDistance, const f32_t revealDistance)
{
	if (!m_CutsceneDistanceCullStats.active)
	{
		return;
	}

	for (const auto& target : m_CutsceneDistanceCullTargets)
	{
		MAP_RUNTIME_PLACED_ENTRY* entry = nullptr;

		if (!Resolve_CutsceneDistanceCullTarget(target, entry))
		{
			End_CutsceneDistanceCull();
			return;
		}
	}

	const bool_t validInput = Is_FiniteVector(camera) && std::isfinite(hideDistance) && std::isfinite(revealDistance) &&
							  revealDistance >= 0.f && hideDistance > revealDistance;
	bool_t allBoundsValid = true;
	uint32_t hiddenCount = 0u;
	f32_t nearestDistance = (numeric_limits<f32_t>::max)();
	bool_t changed = false;

	for (auto& target : m_CutsceneDistanceCullTargets)
	{
		const auto& lo = m_CutsceneDistanceCullStats.perPlacement ? target.minimum : m_CutsceneDistanceCullMinimum;
		const auto& hi = m_CutsceneDistanceCullStats.perPlacement ? target.maximum : m_CutsceneDistanceCullMaximum;
		const bool_t validBounds =
			Is_FiniteVector(lo) && Is_FiniteVector(hi) && lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z;

		allBoundsValid &= validBounds;
		target.pendingHidden = false;

		if (validInput && validBounds)
		{
			const f64_t dx = (std::max)({f64_t(lo.x) - camera.x, 0., f64_t(camera.x) - hi.x});
			const f64_t dy = (std::max)({f64_t(lo.y) - camera.y, 0., f64_t(camera.y) - hi.y});
			const f64_t dz = (std::max)({f64_t(lo.z) - camera.z, 0., f64_t(camera.z) - hi.z});
			const f64_t distance = std::sqrt(dx * dx + dy * dy + dz * dz);
			nearestDistance =
				(std::min)(nearestDistance,
						   static_cast<f32_t>((std::min)(distance, f64_t((numeric_limits<f32_t>::max)()))));
			// 최초 중간 band는 표시한다. 숨긴 대상만 더 가까운 복귀 문턱까지 기다린다.
			target.pendingHidden = target.hidden ? distance > revealDistance : distance > hideDistance;
		}
	}

	if (!allBoundsValid)
	{
		End_CutsceneDistanceCull();
		return;
	}

	for (auto& target : m_CutsceneDistanceCullTargets)
	{
		hiddenCount += target.pendingHidden ? 1u : 0u;
		changed |= target.pendingHidden != target.hidden;

		const bool_t apply = target.pendingHidden && !target.originallySuppressed;

		if (apply != target.applied)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto object = target.object.lock())
			{
				object->Set_StageSuppressed(target.originallySuppressed || target.pendingHidden);
				target.applied = apply;
			}
		}
	}

	// 판단 2. group.changes에 넣을 값은 m_CutsceneDistanceCullBatches의 각 항목에서 가져온다.
	for (auto& group : m_CutsceneDistanceCullBatches)
	{
		group.changes.clear();

		// 판단 2-1. group.changes에 넣을 값은 group.targetIndices의 각 항목에서 가져온다.
		for (const size_t index : group.targetIndices)
		{
			const auto& target = m_CutsceneDistanceCullTargets[index];
			const bool_t apply = target.pendingHidden && !target.originallySuppressed;

			if (apply != target.applied)
			{
				group.changes.emplace_back(target.placementId, target.originallySuppressed || target.pendingHidden);
			}
		}

		if (group.changes.empty())
		{
			continue;
		}

		const auto batch = group.owner.lock();

		if (!batch || !SUCCEEDED(batch->Set_InstancesSuppressed(group.changes)))
		{
			// bulk 실패는 그 batch를 바꾸지 않는다. 이전 batch/object에 적용한 자기 변경만 복구한다.
			End_CutsceneDistanceCull();
			return;
		}

		for (const size_t index : group.targetIndices)
		{
			auto& target = m_CutsceneDistanceCullTargets[index];
			target.applied = target.pendingHidden && !target.originallySuppressed;
		}
	}

	for (auto& target : m_CutsceneDistanceCullTargets)
	{
		target.hidden = target.pendingHidden;
	}

	m_CutsceneDistanceCullStats.hidden = hiddenCount != 0u;
	m_CutsceneDistanceCullStats.hiddenCount = hiddenCount;
	m_CutsceneDistanceCullStats.nearestDistance = validInput ? nearestDistance : 0.f;
	m_CutsceneDistanceCullStats.appliedHideDistance = validInput ? hideDistance : 0.f;
	m_CutsceneDistanceCullStats.appliedRevealDistance = validInput ? revealDistance : 0.f;

	if (changed)
	{
		++m_CutsceneDistanceCullStats.visibilityRevision;
	}
	// GPU resident geometry는 그대로 두고 기존 매 프레임 ActiveUpload가 Suppressed를 소비한다.
}

// 종료/범위 전환/소유권 상실/Clear는 자기 lease가 바꾼 원래 owner만 복원한다. 저작 Visible과
// 카메라 도구 overlay는 만지지 않고, 교체된 owner 또는 외부 writer가 되돌린 값도 덮지 않는다.
// 대표 호출 위치 · CMapAssetManager::Clear
void CMapAssetManager::End_CutsceneDistanceCull()
{
	for (const auto& target : m_CutsceneDistanceCullTargets)
	{
		if (target.applied)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto object = target.object.lock(); object && object->Is_StageSuppressed())
			{
				object->Set_StageSuppressed(target.originallySuppressed);
			}
		}
	}

	// 판단 2. group.changes에 넣을 값은 m_CutsceneDistanceCullBatches의 각 항목에서 가져온다.
	for (auto& group : m_CutsceneDistanceCullBatches)
	{
		const auto batch = group.owner.lock();

		// 판단 2-1. batch의 멤버 m_PlacementLookup에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!batch)
		{
			continue;
		}

		group.changes.clear();

		// 판단 2-2. group.changes에 넣을 값은 group.targetIndices의 각 항목에서 가져온다.
		for (const size_t index : group.targetIndices)
		{
			const auto& target = m_CutsceneDistanceCullTargets[index];

			if (!target.applied)
			{
				continue;
			}

			const auto slot = batch->m_PlacementLookup.find(target.placementId);

			if (slot != batch->m_PlacementLookup.end() && slot->second < batch->m_Instances.size() &&
				batch->m_Instances[slot->second].PlacementId == target.placementId &&
				batch->m_Instances[slot->second].Suppressed)
			{
				group.changes.emplace_back(target.placementId, target.originallySuppressed);
			}
		}

		if (!group.changes.empty())
		{
			(void)batch->Set_InstancesSuppressed(group.changes);
		}
	}

	m_CutsceneDistanceCullTargets.clear();
	m_CutsceneDistanceCullBatches.clear();
	m_CutsceneDistanceCullStats = {};
	m_CutsceneDistanceCullMinimum = {};
	m_CutsceneDistanceCullMaximum = {};
}

// 표본 render만 계측한다. 선택/가림 cache에는 손대지 않고 진단 포인터만 공개한다.
void CMapAssetManager::Begin_GeometryDiagnosticFrame() noexcept
{
	// 판단 1. m_StaticBatchFrame의 멤버 geometryDiagnostics에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_StaticBatchFrame)
	{
		return;
	}

	m_StaticBatchFrame->geometryDiagnostics.reset();

	try
	{
		m_StaticBatchFrame->geometryDiagnostics = std::make_shared<MAP_GEOMETRY_DIAGNOSTIC_FRAME>();
	}
	catch (...)
	{
	}
}

// 프레임의 지오메트리 진단 수집을 마무리한다. 현재 직접 호출 지점은 확인되지 않았다. 거리 필터는 model sphere 중심(m)의
// camera 거리이며 source 목록만 제한한다. draw 목록은 실제 전체 static-map 명령이다.
// source의 CPU LOD/가시성은 기존 commit 상태 진단이며 GPU 실제 생존을 추정하지 않는다.
MAP_GEOMETRY_DIAGNOSTIC_SNAPSHOT CMapAssetManager::End_GeometryDiagnosticFrame(float minDistance, float maxDistance)
{
	MAP_GEOMETRY_DIAGNOSTIC_SNAPSHOT snapshot;

	// 판단 1. m_StaticBatchFrame의 멤버 geometryDiagnostics에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_StaticBatchFrame || !m_StaticBatchFrame->geometryDiagnostics)
	{
		return snapshot;
	}

	auto diagnostics = std::move(m_StaticBatchFrame->geometryDiagnostics);
	snapshot.captured = true;
	snapshot.draws = std::move(diagnostics->draws);
	snapshot.droppedDraws = diagnostics->droppedDraws;

	try
	{
		snapshot.frameNumber = m_StaticBatchFrame->frameNumber;
		snapshot.levelId = m_iLevelIndex;
		snapshot.areaId = m_Catalog.Get_AreaId();
		snapshot.minDistance = minDistance;
		snapshot.maxDistance = maxDistance;
		snapshot.distanceRangeValid = std::isfinite(minDistance) && std::isfinite(maxDistance) && minDistance >= 0.f &&
									  maxDistance >= minDistance;

		for (const auto& entry : m_Placements)
		{
			snapshot.fallbackPlacementCount += entry.object != nullptr;
		}

		auto& game = CGameInstance::Get();

		const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();
		const auto* position = game.Get_CamPosition();
		const auto viewport = game.Get_ViewportSize();
		snapshot.viewport = {viewport.x, viewport.y};
		snapshot.cameraValid = camera && position && std::isfinite(position->x) && std::isfinite(position->y) &&
							   std::isfinite(position->z);

		if (!snapshot.cameraValid || !snapshot.distanceRangeValid)
		{
			return snapshot;
		}

		snapshot.cameraRevision = camera->revision;
		snapshot.cameraPosition = {position->x, position->y, position->z};
		std::copy_n(&camera->view._11, 16u, snapshot.view.begin());
		std::copy_n(&camera->projection._11, 16u, snapshot.projection.begin());
		// End 결과가 여러 표본 동안 보관되므로 상한 전체 capacity를 매번 예약하지 않는다.
		snapshot.sources.reserve(256u);

		for (const auto& entry : m_StaticBatches)
		{
			const auto& batch = entry.object;

			if (!batch || !batch->m_pModelCom)
			{
				continue;
			}

			++snapshot.staticBatchCount;
			snapshot.staticPlacementCount += batch->m_Instances.size();

			const bool prepared = batch->Is_FinalCameraPrepared() && batch->m_bVisibleInstancesUsedCamera &&
								  batch->m_iVisibleCameraRevision == camera->revision;
			const bool indexedVisibility =
				prepared && batch->m_VisibleInstanceIndices.size() == batch->m_VisibleInstances.size();
			vector<uint8_t> visible;

			if (indexedVisibility)
			{
				visible.assign(batch->m_Instances.size(), 0u);

				for (const uint32_t index : batch->m_VisibleInstanceIndices)
				{
					// 판단 2. index를 visible의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
					if (index < visible.size())
					{
						visible[index] = 1u;
					}
				}
			}

			const bool gpuSubmitted = batch->m_iGpuSubmittedFrame == m_StaticBatchFrame->frameNumber;
			const bool gpuReady = batch->Is_GpuVisibilityReady();
			Engine::MESH_SCREEN_LOD_DESC lod{};
			const bool hasLod =
				prepared && batch->m_RenderProfile.opacity >= 1.f && batch->Build_ScreenLodView(*camera, lod);

			for (uint32_t mesh = 0u; mesh < batch->m_pModelCom->Get_NumMeshes(); ++mesh)
			{
				bool claimed = false;

				if (mesh < batch->m_ChunkClaims.size() && mesh < batch->m_ChunkClaimMemberIndices.size())
				{
					const auto& claim = batch->m_ChunkClaims[mesh];
					const uint32_t member = batch->m_ChunkClaimMemberIndices[mesh];
					// Is_Active는 lazy selection을 실행하므로 관측에서는 직접 commit 상태만 읽는다.
					claimed = claim && claim->valid && claim->frameActive && member < claim->activeMembers.size() &&
							  claim->activeMembers[member] != 0u;
				}

				const auto* view = batch->Uses_MeshScreenLod(mesh, hasLod) ? &lod : nullptr;
				const uint32_t diagnosticLod = prepared ? batch->m_pModelCom->Get_StaticMeshLodLevel(mesh, view) : 0u;
				const uint32_t diagnosticIndices =
					prepared ? batch->m_pModelCom->Get_StaticMeshSelectedIndexCount(mesh, view) : 0u;

				for (size_t i = 0u; i < batch->m_Instances.size(); ++i)
				{
					++snapshot.consideredSources;

					const auto& instance = batch->m_Instances[i];
					const auto& center = instance.WorldBoundsCenter;
					const double dx = double(center.x) - position->x, dy = double(center.y) - position->y,
								 dz = double(center.z) - position->z;
					const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);

					// 판단 3. distance가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
					if (!std::isfinite(distance) || !std::isfinite(instance.WorldBoundsRadius) ||
						instance.WorldBoundsRadius < 0.f)
					{
						++snapshot.invalidBoundsSources;
						continue;
					}

					if (distance < minDistance || distance > maxDistance)
					{
						++snapshot.distanceFilteredSources;
						continue;
					}

					if (snapshot.sources.size() >= MAP_GEOMETRY_DIAGNOSTIC_FRAME::MaximumSources)
					{
						++snapshot.droppedSources;
						continue;
					}

					MAP_GEOMETRY_DIAGNOSTIC_SOURCE source;
					source.placementId = instance.PlacementId;
					source.assetId = batch->m_AssetId;
					source.meshIndex = mesh;
					source.gpuCohortId = batch->m_iGpuCohort;
					source.boundsCenter = {center.x, center.y, center.z};
					source.radius = instance.WorldBoundsRadius;
					source.centerDistance = distance;
					source.nearDistance = (std::max)(0., distance - source.radius);
					source.authoredVisible = instance.Visible;
					source.suppressed = instance.Suppressed;
					source.cameraPreviewSuppressed = instance.CameraPreviewSuppressed;
					source.cpuVisibilityPrepared = prepared;
					source.cpuVisibleKnown = indexedVisibility;
					source.cpuVisible = indexedVisibility && visible[i] != 0u;
					source.gpuSubmitted = gpuSubmitted;
					source.hlodClaimed = claimed;
					source.route = instance.ColorProxySuppressed ? "low_geometry_replaced_source"
								   : claimed                     ? "native_hlod_source"
								   : gpuReady && gpuSubmitted    ? "gpu_indirect_candidate"
								   : prepared                    ? "cpu_prepared_source"
																 : "static_unobserved_source";
					source.lodDiagnosticKnown = prepared;
					source.lodDiagnostic = diagnosticLod;
					source.diagnosticIndexCount = diagnosticIndices;
					source.baseIndexCount = batch->m_pModelCom->Get_MeshIndexCount(mesh);
					source.vertexBufferCount = batch->m_pModelCom->Get_MeshVertexCount(mesh);
					snapshot.sources.push_back(std::move(source));
				}
			}
		}

		snapshot.complete = true;
	}
	catch (...)
	{
		snapshot.complete = false;
	}

	return snapshot;
}

// 호출 위치 · CMapAssetManager::Clear
void CMapAssetManager::Cancel_GeometryDiagnosticFrame() noexcept
{
	// 판단 1. m_StaticBatchFrame->geometryDiagnostics를 초기화해 이 객체가 보유한 값을 해제한다.
	if (m_StaticBatchFrame)
	{
		m_StaticBatchFrame->geometryDiagnostics.reset();
	}
}
// 대표 호출 위치 · CMapAssetManager::Set_CutsceneGeometryEnabled
void CMapAssetManager::Set_CutsceneColorProxyEnabled(bool enabled)
{
	// 판단 1. m_StaticBatchFrame의 멤버 colorProxyEnabled에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_StaticBatchFrame)
	{
		return;
	}

	// Update 도중 시작/종료한 lease도 같은 프레임의 마지막 값으로 남긴다.
	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Set_Counter(Engine::EProfilerCounter::MapLowGeometryLeaseActive, enabled ? 1u : 0u);
	}

	if (m_StaticBatchFrame->colorProxyEnabled == enabled)
	{
		return;
	}

	m_StaticBatchFrame->colorProxyEnabled = enabled;

	// 판단 2. 정책 전환을 CPU fallback과 GPU resident bin에 같은 프레임으로 전달한다.
	// HLOD도 새 원본 LOD 비용으로 다시 선택해 더 비싼 청크가 남지 않게 한다.
	for (const auto& entry : m_StaticBatches)
	{
		if (entry.object)
		{
			entry.object->Invalidate_ChunkSelection();
		}
	}

	if (m_GpuScene)
	{
		m_GpuScene->Invalidate();
	}

	if (!enabled)
	{
		for (const auto& weak : m_ColorProxyBatches)
		{
			// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto batch = weak.lock())
			{
				batch->Reset_ColorProxySelection();
			}
		}

		m_StaticBatchFrame->colorProxySelectionCounters.fill(0u);
		++m_StaticBatchFrame->colorProxyDiagnosticEpoch;

		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			for (size_t i = 0u; i < MAP_STATIC_BATCH_FRAME_STATE::ColorProxySelectionCount; ++i)
			{
				profiler->Set_Counter(
					static_cast<Engine::EProfilerCounter>(MAP_STATIC_BATCH_FRAME_STATE::ColorProxySelectionFirst + i),
					0u);
			}
		}
	}
}

// 최종 camera 제출 전에만 검사한다. 임의 owner/TRS 교체를 새 대체 대상으로 이어 붙이지 않는다.
// 대표 호출 위치 · CMapAssetManager::Set_CutsceneGeometryPreviewMode
bool_t CMapAssetManager::Validate_CutsceneTargetedGeometry() const
{
	for (const auto& target : m_CutsceneTargetedTargets)
	{
		// 판단 1. target.placementIndex를 m_Placements의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (target.placementIndex >= m_Placements.size())
		{
			return false;
		}

		const auto& entry = m_Placements[target.placementIndex];
		const auto& record = entry.record;

		if (record.placementId != target.placementId || record.assetId != target.assetId ||
			record.position.x != target.position.x || record.position.y != target.position.y ||
			record.position.z != target.position.z || record.signedScale.x != target.signedScale.x ||
			record.signedScale.y != target.signedScale.y || record.signedScale.z != target.signedScale.z ||
			record.rotationQuaternion.x != target.rotationQuaternion.x ||
			record.rotationQuaternion.y != target.rotationQuaternion.y ||
			record.rotationQuaternion.z != target.rotationQuaternion.z ||
			record.rotationQuaternion.w != target.rotationQuaternion.w)
		{
			return false;
		}

		const auto object = target.object.lock();
		const auto batch = target.batch.lock();

		if ((!object && !batch) || entry.object != object || entry.batch != batch ||
			(object && object->Get_AssetId() != target.assetId) || (batch && batch->Get_AssetId() != target.assetId))
		{
			return false;
		}

		if (batch)
		{
			if (target.instanceSlot >= batch->m_Instances.size())
			{
				return false;
			}

			const auto& instance = batch->m_Instances[target.instanceSlot];

			if (instance.PlacementId != target.placementId ||
				std::memcmp(&instance.World, &target.instanceWorld, sizeof(float4x4_t)) != 0)
			{
				return false;
			}
		}
	}

	return true;
}

// 대표 호출 위치 · CMapAssetManager::Begin_CutsceneDistanceCull
bool_t CMapAssetManager::Prepare_CutsceneDistanceCull(span<const uint64_t> placementIds, const bool_t perPlacement)
{
	End_CutsceneDistanceCull();

	if (m_Placements.empty() || m_Placements.size() > (numeric_limits<uint32_t>::max)() ||
		(!perPlacement && (placementIds.empty() || placementIds.size() > m_Placements.size())))
	{
		return false;
	}

	try
	{
		unordered_set<uint64_t> requested;
		requested.reserve(placementIds.size());

		for (const uint64_t id : placementIds)
		{
			// 판단 1. requested의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!id || !requested.insert(id).second)
			{
				return false;
			}
		}

		unordered_set<uint64_t> movingPlacements;

		if (perPlacement)
		{
			movingPlacements.reserve(m_SelfMotions.size());

			for (const auto& motion : m_SelfMotions)
			{
				movingPlacements.insert(motion.motion.placementId);
			}
		}

		const size_t capacity = perPlacement ? m_Placements.size() : requested.size();
		vector<CUTSCENE_DISTANCE_CULL_TARGET> staged;
		staged.reserve(capacity);

		const f32_t maximum = (numeric_limits<f32_t>::max)();
		float3_t groupMin{maximum, maximum, maximum};
		float3_t groupMax{-maximum, -maximum, -maximum};
		unordered_set<uint64_t> found;
		found.reserve(capacity);
		uint32_t skipped = 0u;

		// 판단 2. 모든 owner와 bounds를 검증한 뒤 commit한다. 전체 맵의 미지원/무효 bounds는
		// 보이는 쪽으로 제외하지만 중복 ID나 깨진 batch slot은 저장 계약 오류로 전체를 거부한다.
		for (size_t index = 0u; index < m_Placements.size(); ++index)
		{
			const auto& entry = m_Placements[index];
			const auto& record = entry.record;

			if (!perPlacement && !requested.contains(record.placementId))
			{
				continue;
			}

			// 판단 2-1. found의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!record.placementId || !found.insert(record.placementId).second)
			{
				return false;
			}

			const auto* asset = m_Catalog.Find(record.assetId);

			// 판단 2-2. asset의 멤버 renderProfile에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!asset || bool_t(entry.object) == bool_t(entry.batch))
			{
				if (!perPlacement)
				{
					return false;
				}

				++skipped;
				continue;
			}

			if (perPlacement && (movingPlacements.contains(record.placementId) ||
								 asset->renderProfile.renderMode == MAP_ASSET_RENDER_MODE::BACKGROUND))
			{
				++skipped;
				continue;
			}

			CUTSCENE_DISTANCE_CULL_TARGET target;
			target.placementId = record.placementId;
			target.placementIndex = index;
			target.object = entry.object;
			target.batch = entry.batch;
			target.assetId = record.assetId;
			target.position = record.position;
			target.signedScale = record.signedScale;
			target.rotationQuaternion = record.rotationQuaternion;
			shared_ptr<Engine::CModel> model;

			if (entry.object)
			{
				target.originallySuppressed = entry.object->Is_StageSuppressed();
				// 실제 owner의 Component를 준비 중에만 빌린다. 재질 변형을 가진 standalone도
				// 원형 clone으로 되돌려 분류하지 않으며 매 프레임 모델 생성/디스크 I/O가 없다.
				model = std::dynamic_pointer_cast<Engine::CModel>(entry.object->Get_Component(TEXT("Com_Model")));
			}
			else
			{
				const auto slot = entry.batch->m_PlacementLookup.find(record.placementId);

				// 판단 2-3. slot->second를 entry.batch->m_Instances의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (slot == entry.batch->m_PlacementLookup.end() || slot->second >= entry.batch->m_Instances.size())
				{
					return false;
				}

				const auto& instance = entry.batch->m_Instances[slot->second];

				if (instance.PlacementId != record.placementId)
				{
					return false;
				}

				target.originallySuppressed = instance.Suppressed;
				model = entry.batch->m_pModelCom;
			}

			bool_t staticBounds = model && !model->Is_Skinned() && !model->Has_Animations();

			if (perPlacement && staticBounds)
			{
				for (uint32_t mesh = 0u; mesh < model->Get_NumMeshes(); ++mesh)
				{
					const auto* surface = model->Get_MaterialSurface(mesh);

					if (model->Has_MorphBaseVertices(mesh) ||
						(surface && surface->renderMode == Engine::MODEL_SURFACE_RENDER_MODE::BACKGROUND))
					{
						staticBounds = false;
						break;
					}
				}
			}

			if (perPlacement && !staticBounds)
			{
				++skipped;
				continue;
			}

			float3_t lo{};
			float3_t hi{};

			if (!model || !Try_Get_PlacementWorldBounds(*asset, model, record, lo, hi) || !Is_FiniteVector(lo) ||
				!Is_FiniteVector(hi) || lo.x > hi.x || lo.y > hi.y || lo.z > hi.z)
			{
				if (!perPlacement)
				{
					return false;
				}

				++skipped;
				continue;
			}

			target.minimum = lo;
			target.maximum = hi;
			groupMin.x = (std::min)(groupMin.x, lo.x);
			groupMax.x = (std::max)(groupMax.x, hi.x);
			groupMin.y = (std::min)(groupMin.y, lo.y);
			groupMax.y = (std::max)(groupMax.y, hi.y);
			groupMin.z = (std::min)(groupMin.z, lo.z);
			groupMax.z = (std::max)(groupMax.z, hi.z);
			staged.push_back(std::move(target));
		}

		if (staged.empty() || (!perPlacement && staged.size() != requested.size()))
		{
			return false;
		}

		// bulk setter의 엄격 오름차순 입력과 무할당 Update/End를 Begin에서 보장한다.
		ranges::sort(staged, {}, &CUTSCENE_DISTANCE_CULL_TARGET::placementId);
		vector<CUTSCENE_DISTANCE_CULL_BATCH> batches;
		unordered_map<CMapStaticBatchObject*, size_t> batchLookup;

		for (size_t index = 0u; index < staged.size(); ++index)
		{
			// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto batch = staged[index].batch.lock())
			{
				const auto [foundBatch, inserted] = batchLookup.emplace(batch.get(), batches.size());

				if (inserted)
				{
					CUTSCENE_DISTANCE_CULL_BATCH group;
					group.owner = batch;
					batches.push_back(std::move(group));
				}

				batches[foundBatch->second].targetIndices.push_back(index);
			}
		}

		for (auto& batch : batches)
		{
			batch.changes.reserve(batch.targetIndices.size());
		}

		m_CutsceneDistanceCullTargets.swap(staged);
		m_CutsceneDistanceCullBatches.swap(batches);
		m_CutsceneDistanceCullMinimum = groupMin;
		m_CutsceneDistanceCullMaximum = groupMax;
		m_CutsceneDistanceCullStats.active = true;
		m_CutsceneDistanceCullStats.targetCount = static_cast<uint32_t>(m_CutsceneDistanceCullTargets.size());
		m_CutsceneDistanceCullStats.perPlacement = perPlacement;
		m_CutsceneDistanceCullStats.skippedCount = skipped;
		return true;
	}
	catch (...)
	{
		return false;
	}
}

// index는 탐색 최적화일 뿐 identity가 아니다. stable ID·원래 owner·정적 TRS를 모두 확인한다.
// 교체/편집을 발견하면 호출자가 이전 owner만 복구하고 새 객체에는 suppression을 쓰지 않는다.
// 호출 위치 · CMapAssetManager::Update_CutsceneDistanceCull
bool_t CMapAssetManager::Resolve_CutsceneDistanceCullTarget(
	const CUTSCENE_DISTANCE_CULL_TARGET& target, MAP_RUNTIME_PLACED_ENTRY*& entry)
{
	entry = nullptr;

	// 판단 1. target.placementIndex를 m_Placements의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (target.placementIndex >= m_Placements.size())
	{
		return false;
	}

	auto& current = m_Placements[target.placementIndex];
	const auto& record = current.record;

	if (record.placementId != target.placementId || record.assetId != target.assetId ||
		record.position.x != target.position.x || record.position.y != target.position.y ||
		record.position.z != target.position.z || record.signedScale.x != target.signedScale.x ||
		record.signedScale.y != target.signedScale.y || record.signedScale.z != target.signedScale.z ||
		record.rotationQuaternion.x != target.rotationQuaternion.x ||
		record.rotationQuaternion.y != target.rotationQuaternion.y ||
		record.rotationQuaternion.z != target.rotationQuaternion.z ||
		record.rotationQuaternion.w != target.rotationQuaternion.w)
	{
		return false;
	}

	const auto object = target.object.lock();
	const auto batch = target.batch.lock();

	// 판단 2. object의 멤버 Is_StageSuppressed에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if ((!object && !batch) || current.object != object || current.batch != batch)
	{
		return false;
	}

	bool_t suppressed = false;

	if (object)
	{
		suppressed = object->Is_StageSuppressed();
	}
	else
	{
		const auto slot = batch->m_PlacementLookup.find(target.placementId);

		if (slot == batch->m_PlacementLookup.end() || slot->second >= batch->m_Instances.size() ||
			batch->m_Instances[slot->second].PlacementId != target.placementId)
		{
			return false;
		}

		suppressed = batch->m_Instances[slot->second].Suppressed;
	}

	// 다른 stage writer가 값을 바꿨으면 싸우지 않는다. 현재 Bern의 단일 owner 계약을 방어한다.
	if (suppressed != (target.originallySuppressed || target.applied))
	{
		return false;
	}

	entry = &current;

	return true;
}

NS_END
