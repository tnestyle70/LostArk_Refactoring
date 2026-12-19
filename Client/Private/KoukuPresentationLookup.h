#pragma once

#include "KoukuPresentationProductData.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonDataFormat.h"
#include <memory_resource>

// 현재 Sample이 차용하는 문서에서 리소스와 Logic을 찾는다. 저작 중 문서가 교체되면 다음 프레임에 새 조회 객체를 만든다.
NS_BEGIN(Client::KoukuPresentation)
// Sample 한 번의 문서만 차용한다. 반복 검색이 실제로 많을 때에만 색인을 만들고,
// 작은 목록·앞쪽 동일 ID 반복은 선형 경로를 유지한다. 다음 호출은 편집된 최신 값을 읽는다.
class PRESENTATION_RESOURCE_LOOKUP final
{
public:
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
	const RESOURCE* Find(
		const string_view id, const optional<KIND> kind = {}, const string_view assetId = {})
	{
		const auto matches = [&](const RESOURCE& resource)
		{
			return resource.strResourceId == id && (!kind || resource.eKind == *kind) &&
				   (assetId.empty() || resource.strAssetId == assetId);
		};
		if (!m_bIndexed && m_Resources.size() >= 32u && m_iComparisons / 16u >= m_Resources.size())
		{
			m_ById.reserve(m_Resources.size());
			for (const RESOURCE& resource : m_Resources)
			{
				const auto [found, inserted] = m_ById.try_emplace(resource.strResourceId, ENTRY{&resource, false});
				if (!inserted)
				{
					found->second.bDuplicate = true;
				}
			}
			m_bIndexed = true;
		}
		if (m_bIndexed)
		{
			const auto found = m_ById.find(id);
			// 판단 1. m_ById의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 nullptr를 반환한다.
			if (found == m_ById.end())
			{
				return nullptr;
			}
			if (matches(*found->second.pResource))
			{
				return found->second.pResource;
			}
			// 판단 2. 잘못된 중복 ID 입력도 기존 find_if의 첫 kind/asset 일치를 보존한다.
			if (!found->second.bDuplicate)
			{
				return nullptr;
			}
		}
		// 판단 3. m_Resources의 항목이 조건을 만족하면 &resource을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const RESOURCE& resource : m_Resources)
		{
			++m_iComparisons;
			if (matches(resource))
			{
				return &resource;
			}
		}
		return nullptr;
	}

private:
	// KoukuPresentationLookup.h의 KoukuPresentation::PRESENTATION_RESOURCE_LOOKUP::Find에서 bDuplicate 필드에 값을 기록한다.
	// KoukuPresentationLookup.h의 KoukuPresentation::PRESENTATION_RESOURCE_LOOKUP::Find에서 pResource 값을 읽는다.
	struct ENTRY final
	{
		const RESOURCE* pResource = nullptr;
		bool bDuplicate = false;
	};
	const vector<RESOURCE>& m_Resources;
	std::pmr::unordered_map<string_view, ENTRY> m_ById;
	size_t m_iComparisons = 0u;
	bool m_bIndexed = false;

public:
	// 생성 인자 resources로 m_Resources를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
	PRESENTATION_RESOURCE_LOOKUP(const vector<RESOURCE>& resources, std::pmr::memory_resource* memory)
		: m_Resources(resources), m_ById(memory)
	{
	}
};

// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample에서 지역 선언에 쓰는 형식이다.
struct PRESENTATION_LOGIC_LOOKUP final
{
	using LOGIC_OCCURRENCE = KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE;

	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
	// 현재 패턴 문서의 로직·이펙트 식별자를 한 번의 샘플 구간에서 참조하도록 연결한다.
	void Resolve(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
	{
		// Borrow immutable IDs only for this Sample call. The next call resolves
		// the current document again, including unsaved authoring changes.
		if (pattern.LogicOccurrences.empty())
		{
			return;
		}
		std::pmr::unordered_map<string_view, const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION*> definitions(
			m_pMemory);
		definitions.reserve(document.Logics.size());
		for (const auto& logic : document.Logics)
		{
			definitions.try_emplace(logic.strLogicId, &logic);
		}
		// 판단 1. randomWindows에 넣을 값은 pattern.LogicOccurrences의 각 항목에서 가져온다.
		for (const auto& box : pattern.LogicOccurrences)
		{
			if (!box.bEnabled)
			{
				continue;
			}
			const auto found = definitions.find(box.strLogicId);
			// 판단 1-1. definitions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (found == definitions.end())
			{
				continue;
			}
			const auto& logic = *found->second;
			if (logic.strJudgementKind == "BOSS_RANDOM_TARGET")
			{
				randomWindows.push_back(&box);
				randomWindowsByEffect[logic.Tracking.strTrackingPresentationOccurrenceId].push_back(&box);
			}
			if (logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "ALBION_AIRBORNE" &&
				logic.Airborne.strAirbornePhase == "SELECT_PLAYER" &&
				logic.Airborne.strAirborneTargetPositionPolicy == "SELECT" &&
				!logic.SelectedFlight.strSelectedEffectGroupId.empty())
			{
				selectedAirborneGroups.insert(logic.SelectedFlight.strSelectedEffectGroupId);
			}
		}
	}

	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample (effectId에 box.strOccurrenceId 전달)
	// 이펙트 전용 무작위 재생 구간이 있으면 우선하고, 해당 시각을 포함하는 창을 조회한다.
	const LOGIC_OCCURRENCE* Random_Window(
		const float clockMs, const string_view effectId, bool* controlled = nullptr) const
	{
		if (controlled)
		{
			*controlled = false;
		}
		const auto* windows = &randomWindows;
		if (!effectId.empty())
		{
			const auto found = randomWindowsByEffect.find(effectId);
			// 판단 1. randomWindowsByEffect의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 nullptr를 반환한다.
			if (found == randomWindowsByEffect.end())
			{
				return nullptr;
			}
			windows = &found->second;
		}
		if (controlled)
		{
			*controlled = !windows->empty();
		}
		const LOGIC_OCCURRENCE* active = nullptr;
		// Preserve authored order: the last overlapping window owns the row.
		for (const auto* box : *windows)
		{
			if (clockMs >= box->iStartMs && clockMs < double(box->iStartMs) + box->iDurationMs)
			{
				active = box;
			}
		}
		return active;
	}

	std::pmr::vector<const LOGIC_OCCURRENCE*> randomWindows;
	std::pmr::unordered_map<string_view, std::pmr::vector<const LOGIC_OCCURRENCE*>> randomWindowsByEffect;
	std::pmr::unordered_set<string_view> selectedAirborneGroups;
	std::pmr::memory_resource* m_pMemory = nullptr;

public:
	// 무작위 대상 구간과 공중 그룹 조회 표가 같은 memory_resource에서 메모리를 할당하도록 구성한다.
	explicit PRESENTATION_LOGIC_LOOKUP(std::pmr::memory_resource* memory)
		: randomWindows(memory), randomWindowsByEffect(memory), selectedAirborneGroups(memory), m_pMemory(memory)
	{
	}
};
NS_END
