#include "../../Build/Tool_Defines.h"

// Storage-only owner doubles around the actual extracted Workbench group function.
// This verifies orchestration and rollback; runtime/source setter validation has separate tests.

using bool_t = bool;
NS_BEGIN(Client)
// 검사 코드의 Transfer_AnimationOccurrence에서 같은 값으로 묶이는 strClipOccurrenceId, iSourceStartMs, fPlayRate를 이 형식으로 전달한다.
struct VALTAN_CLIP_OCCURRENCE_VIEW
{
	string strClipOccurrenceId;
	uint32_t iSourceStartMs = 0, iAuthoringWallMs = 0;
	float fPlayRate = 1;
};
// 검사 코드의 Fixture에서 같은 값으로 묶이는 strPatternId, bUsesStageClock, iSourceStartMs를 이 형식으로 전달한다.
struct VALTAN_PRODUCT_EFFECT_CUE_VIEW
{
	string strPatternId, strStageId, strActionId, strBindingId, strOccurrenceId, strEffectAssetId, strClipOccurrenceId;
	bool bUsesStageClock = false, bHasSourceEnd = false, bHasPlaybackOffset = false;
	uint32_t iSourceStartMs = 0, iSourceEndMs = 0, iStageOffsetMs = 0, iStageDurationMs = 0, iPlaybackOffsetMs = 0;
};
// 검사 코드의 Add_ValtanCompositionPatternSound, Fixture에서 같은 값으로 묶이는 strPatternId, iStartMs, eRepeatPolicy를 이 형식으로 전달한다.
struct VALTAN_PATTERN_SOUND_CUE
{
	string strPatternId, strStageId, strActionId, strBindingId, strOccurrenceId, strClipOccurrenceId, strSoundEvent;
	uint32_t iStartMs = 0, iPlaybackOffsetMs = 0, iPlaybackDurationMs = 0;
	int eRepeatPolicy = 0;
	bool bHasPlaybackOffset = false, bHasPlaybackDuration = false;
};
// 이 테스트가 제품 타입 대신 구성하는 VALTAN_PATTERN_SOUND_CUE_ROW_ID 값이다. strBindingId 필드가 시나리오의 입력 상태를 보관한다.
struct VALTAN_PATTERN_SOUND_CUE_ROW_ID
{
	string strBindingId, strOccurrenceId;
};
// 검사 코드의 Fixture에서 같은 값으로 묶이는 strStageId, iDurationMs, ClipOccurrences를 이 형식으로 전달한다.
struct VALTAN_STAGE_VIEW
{
	string strStageId, strActionId;
	uint32_t iDurationMs = 1000;
	vector<VALTAN_CLIP_OCCURRENCE_VIEW> ClipOccurrences;
	vector<VALTAN_PRODUCT_EFFECT_CUE_VIEW> ProductCues;
};
// 이 테스트가 제품 타입 대신 구성하는 VALTAN_PATTERN_VIEW 값이다. strPatternId, Stages 필드가 시나리오의 입력 상태를 보관한다.
struct VALTAN_PATTERN_VIEW
{
	string strPatternId = "fixture";
	vector<VALTAN_STAGE_VIEW> Stages;
};
enum class EFFECT_V2_CLOCK_BASIS
{
	STAGE,
	CLIP_OCCURRENCE
};
// 검사 코드의 Fixture에서 같은 값으로 묶이는 strPatternId, eClockBasis, iStartMs를 이 형식으로 전달한다.
struct EFFECT_V2_BINDING
{
	string strPatternId, strStageId, strActionId, strBindingId, strClipOccurrenceId;
	EFFECT_V2_CLOCK_BASIS eClockBasis = EFFECT_V2_CLOCK_BASIS::STAGE;
	uint32_t iStartMs = 0;
};
// 검사 코드의 From_Binding에서 같은 값으로 묶이는 id를 이 형식으로 전달한다.
struct EFFECT_V2_STAGE_BINDING_KEY
{
	string id; /* From_Binding · 바인딩에서 안정 ID를 복사해 삭제·이동 시 비교할 키를 만든다. */
	static auto From_Binding(const EFFECT_V2_BINDING& x)
	{
		return EFFECT_V2_STAGE_BINDING_KEY{x.strBindingId};
	}
};
// 이 하네스가 사용하는 EffectSnapshot의 테스트 동작을 묶는다. Can_MutateBossValtanBindings, Get_BossValtanBindings에서 접근할 수 있다.
struct EffectSnapshot
{
	vector<EFFECT_V2_BINDING>
		bindings; /* Can_MutateBossValtanBindings · 이 격리용 대역은 호출 시 true를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다. */
	bool Can_MutateBossValtanBindings() const
	{
		return true;
	} /* Get_BossValtanBindings · 호출자에게 bindings 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다. */
	const auto& Get_BossValtanBindings() const
	{
		return bindings;
	}
};
// 검사 코드의 Get, Fixture에서 같은 값으로 묶이는 snapshot, failAppend, revision를 이 형식으로 전달한다.
struct CEffectV2Catalog
{
	shared_ptr<EffectSnapshot> snapshot = std::make_shared<EffectSnapshot>();
	bool failAppend = false, failMove = false;
	unsigned revision = 1;
	// 호출 위치 · Fixture, main. 호출자에게 돌려주는 결과는 value이다.
	static auto& Get()
	{
		static CEffectV2Catalog value;

		return value;
	} /* Get_Snapshot · 호출자에게 snapshot 값을 돌려준다. */
	auto Get_Snapshot()
	{
		return snapshot;
	} /* Get_Revision · 호출자에게 revision 값을 돌려준다. */
	unsigned Get_Revision()
	{
		return revision;
	}
	// 테스트 사본의 이전 상태를 보관한 뒤 전달받은 편집을 실행한다. 편집이 거절되면 보관했던 값을 복원한다.
	bool Apply_BossValtanBindingDraftTransaction(const function<bool(string&)>& operation, string& status)
	{
		auto old = *snapshot;
		auto rev = revision;

		if (operation(status))
		{
			return true;
		}

		*snapshot = old;
		revision = rev;

		return false;
	}
	// 호출자에게 돌려주는 결과는 count==1이다.
	bool Stage_RemoveBossValtanStageBinding(const EFFECT_V2_STAGE_BINDING_KEY& key, string&)
	{
		auto count = std::erase_if(
			snapshot->bindings,
			[&](auto& x)
			{
				return x.strBindingId == key.id;
			});

		revision += count;

		return count == 1;
	}
	// 이 단계에서 ids의 끝에 원소를 추가한다.
	bool Stage_AppendBossValtanBindings(const vector<EFFECT_V2_BINDING>& rows, vector<string>& ids, string& status)
	{
		if (failAppend)
		{
			status = "injected V2 append failure";
			return false;
		}

		for (auto row : rows)
		{
			row.strBindingId = "new.v2." + to_string(++revision);
			ids.push_back(row.strBindingId);
			snapshot->bindings.push_back(row);
		}

		return true;
	}
	// 실패 주입 여부와 저장된 바인딩 식별자를 검사한 뒤 테스트 사본의 배치를 옮긴다.
	bool Stage_MoveBossValtanBinding(
		const EFFECT_V2_STAGE_BINDING_KEY& key,
		const string& stage,
		const string& action,
		const string& clip,
		uint32_t start,
		string& status)
	{ /* 판단 1. 바인딩 이동에 의도적으로 실패를 넣어 여러 소유자의 단계 이동이 도중에 끊긴 상황을 만든다. 그 결과로 호출자의 복구를 확인한다. */
		if (failMove)
		{
			status = "injected V2 move failure";
			return false;
		}

		for (auto& x : snapshot->bindings)
		{
			if (x.strBindingId == key.id)
			{
				x.strStageId = stage;
				x.strActionId = action;
				x.strClipOccurrenceId = clip;
				x.iStartMs = start;
				++revision;
				return true;
			}
		}

		return false;
	}
};
// 이 하네스가 사용하는 CBalanceTool의 테스트 동작을 묶는다. Is_ValtanSaveJobBlockingAuthoring, Is_ServerRuntimeSetPublishRunning에서 접근할 수 있다.
struct CBalanceTool
{
	// 검사 코드의 Fixture에서 같은 값으로 묶이는 stageId, durationMs, attackContacts를 이 형식으로 전달한다.
	struct PATTERN_STAGE_EDIT
	{
		string stageId, hitShape = "CIRCLE", playerResponse = "DAMAGE";
		uint32_t durationMs = 2000;
		vector<int> attackContacts;
		vector<uint32_t> pulses{100, 200};
		bool colliderRemoveAdmitted = true, hasHitActivation = false;
	};
	VALTAN_PATTERN_VIEW pattern;
	vector<PATTERN_STAGE_EDIT> colliders;
	bool failAnimationDelete = false;
	int failAnimationDeleteAt = 0, animationDeleteCalls = 0;
	bool dirty = false;
	// 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다.
	bool Is_ValtanSaveJobBlockingAuthoring()
	{
		return false;
	} /* Is_ServerRuntimeSetPublishRunning · 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다. */
	bool Is_ServerRuntimeSetPublishRunning()
	{
		return false;
	} /* Is_ValtanDraftDirty · 호출자에게 dirty 값을 돌려준다. */
	bool Is_ValtanDraftDirty()
	{
		return dirty;
	}
	// 격리된 작업대가 보관하는 패턴 사본을 출력 매개변수에 채워 후속 편집 단계에 전달한다.
	bool Get_ValtanPatternDraft(const string&, VALTAN_PATTERN_VIEW& out, string&)
	{
		out = pattern;
		return true;
	}
	// 스테이지 ID가 일치하는 충돌 편집 사본을 출력한다. 찾지 못하면 호출자에게 실패를 알린다.
	bool Get_ValtanStageDraft(const string&, const string& id, PATTERN_STAGE_EDIT& out, string&)
	{
		for (auto& x : colliders)
		{
			if (x.stageId == id)
			{
				out = x;
				return true;
			}
		}

		return false;
	}
	// 일치하는 스테이지의 충돌 편집 자료를 입력으로 교체하고 변경 여부를 기록한다.
	bool Set_ValtanStageDraft(const string&, const string& id, const PATTERN_STAGE_EDIT& in, string&)
	{
		for (auto& x : colliders)
		{
			if (x.stageId == id)
			{
				x = in;
				dirty = true;
				return true;
			}
		}

		return false;
	}
	// 지정한 스테이지에서 해당 이펙트 큐만 제거하는 테스트 경로다.
	bool Remove_ValtanStageEffectCue(
		const string&,
		const string& stage,
		const string&,
		const string&,
		const string& occurrence,
		const string&,
		const string&,
		string&)
	{
		for (auto& s : pattern.Stages)
		{
			if (s.strStageId == stage)
			{
				auto n = std::erase_if(
					s.ProductCues,
					[&](auto& x)
					{
						return x.strOccurrenceId == occurrence;
					});

				dirty |= n != 0;
				return n == 1;
			}
		}

		return false;
	}
	// 이 단계에서 s.ProductCues의 끝에 원소를 추가한다.
	bool Add_ValtanStageEffectCue(
		const string&, const string& stage, const string&, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& value, string&)
	{
		for (auto& s : pattern.Stages)
		{
			if (s.strStageId == stage)
			{
				s.ProductCues.push_back(value);
				dirty = true;
				return true;
			}
		}

		return false;
	}
	// 테스트 사본의 이전 상태를 보관한 뒤 전달받은 편집을 실행한다. 편집이 거절되면 보관했던 값을 복원한다.
	bool Apply_ValtanCompositionDraftTransaction(const function<bool(string&)>& operation, string& status)
	{
		auto old = pattern;
		auto coll = colliders;
		auto d = dirty;

		if (operation(status))
		{
			return true;
		}

		pattern = old;
		colliders = coll;
		dirty = d;

		return false;
	}
};
// 이 하네스가 사용하는 CAnimation_Tool의 테스트 동작을 묶는다. Is_ValtanCompositionPatternTransactionActive, Get_ValtanCompositionPatternSoundDraft에서 접근할 수 있다.
struct CAnimation_Tool
{
	// 이 테스트가 제품 타입 대신 구성하는 SoundDocument 값이다. Cues 필드가 시나리오의 입력 상태를 보관한다.
	struct SoundDocument
	{
		vector<VALTAN_PATTERN_SOUND_CUE> Cues;
	} sounds;
	bool dirty = false;
	unsigned next = 0;
	// 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다.
	bool Is_ValtanCompositionPatternTransactionActive()
	{
		return false;
	}
	// 호출자에게 돌려주는 결과는 &sounds이다.
	const auto* Get_ValtanCompositionPatternSoundDraft(bool& d, string&)
	{
		d = dirty;
		return &sounds;
	}
	// 호출자에게 돌려주는 결과는 n==1이다.
	bool Remove_ValtanCompositionPatternSound(
		const VALTAN_PATTERN_VIEW&, const VALTAN_STAGE_VIEW&, const VALTAN_PATTERN_SOUND_CUE_ROW_ID& id, string&)
	{
		auto n = std::erase_if(
			sounds.Cues,
			[&](auto& x)
			{
				return x.strOccurrenceId == id.strOccurrenceId;
			});

		dirty |= n != 0;

		return n == 1;
	}
	// 이 단계에서 sounds.Cues의 끝에 원소를 추가한다.
	bool Add_ValtanCompositionPatternSound(
		const VALTAN_PATTERN_VIEW& p,
		const VALTAN_STAGE_VIEW& stage,
		const string& clip,
		const string& event,
		uint32_t at,
		int repeat,
		VALTAN_PATTERN_SOUND_CUE_ROW_ID& id,
		string&,
		optional<uint32_t> offset,
		optional<uint32_t> duration)
	{
		VALTAN_PATTERN_SOUND_CUE v;
		v.strPatternId = p.strPatternId;
		v.strStageId = stage.strStageId;
		v.strActionId = stage.strActionId;
		v.strClipOccurrenceId = clip;
		v.strSoundEvent = event;
		v.iStartMs = at;
		v.eRepeatPolicy = repeat;
		v.bHasPlaybackOffset = offset.has_value();
		v.iPlaybackOffsetMs = offset.value_or(0);
		v.bHasPlaybackDuration = duration.has_value();
		v.iPlaybackDurationMs = duration.value_or(0);
		v.strOccurrenceId = "new.sound." + to_string(++next);
		id.strOccurrenceId = v.strOccurrenceId;
		sounds.Cues.push_back(v);
		dirty = true;

		return true;
	}
	// 테스트 사본의 이전 상태를 보관한 뒤 전달받은 편집을 실행한다. 편집이 거절되면 보관했던 값을 복원한다.
	bool Apply_ValtanCompositionPatternSoundDraftTransaction(const function<bool(string&)>& operation, string& status)
	{
		auto old = sounds;
		auto d = dirty;
		auto n = next;

		if (operation(status))
		{
			return true;
		}

		sounds = old;
		dirty = d;
		next = n;

		return false;
	}
};
enum class COMPOSITION_EDIT_COMMAND
{
	DUPLICATE_SELECTION
};
// 이 하네스가 사용하는 CValtanActionWorkbench의 테스트 동작을 묶는다. Timeline_SelectionKey, Invalidate_TimelineCache에서 접근할 수 있다.
struct CValtanActionWorkbench
{
	enum class DETAIL_OWNER
	{
		GAMEPLAY_STAGE,
		ANIMATION,
		EFFECT,
		SOUND
	};
	enum class TIMELINE_LANE
	{
		STAGE,
		ANIMATION,
		EFFECT,
		SOUND,
		COLLIDER
	};
	enum class TIMELINE_GROUP_EDIT
	{
		MOVE_BOXES,
		DELETE_BOXES,
		DUPLICATE_BOXES
	};
	// 이 하네스가 사용하는 TIMELINE_SELECTION의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
	struct TIMELINE_SELECTION
	{
		string strPatternId, strStageId, strStableId;
		DETAIL_OWNER eOwner{};
		bool operator==(const TIMELINE_SELECTION&) const = default;
	};
	// 검사 코드의 Fixture에서 같은 값으로 묶이는 strPatternId, eOwner, eLane를 이 형식으로 전달한다.
	struct TIMELINE_ITEM
	{
		string strPatternId, strStageId, strStableId;
		DETAIL_OWNER eOwner{};
		TIMELINE_LANE eLane{};
		uint32_t iStartMs = 0, iEndMs = 0;
		bool bEditable = true, bEffectV2Binding = false, bLoopsToStageEnd = false;
		string strEffectV2ClipOccurrenceId;
	};
	CBalanceTool* m_pBalanceTool;
	CAnimation_Tool* m_pAnimationTool;
	int m_eAdmission = 1;
	vector<TIMELINE_ITEM> m_TimelineItems;
	vector<TIMELINE_SELECTION> m_TimelineSelection;
	string m_strSelectedStageId = "S", m_strSelectedStableId = "A", m_strEffectEditIdentity, m_strEffectV2BindingEditId;
	DETAIL_OWNER m_eDetailOwner = DETAIL_OWNER::ANIMATION;
	unsigned m_iEffectV2CatalogRevision = 1;
	int m_PatternShakes = 11;
	bool m_bAuthoringDraftDirty = false;
	// 패턴·스테이지·안정 ID·소유 종류를 한 키로 묶어 서로 다른 타임라인 행을 구분한다.
	static TIMELINE_SELECTION Timeline_SelectionKey(const TIMELINE_ITEM& x)
	{
		return {x.strPatternId, x.strStageId, x.strStableId, x.eOwner};
	}
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 캐시 생성이나 화면 갱신은 수행하지 않는다.
	void Invalidate_TimelineCache()
	{
	} /* Invalidate_EffectivePatternCache · 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 캐시 생성이나 화면 갱신은 수행하지 않는다. */
	void Invalidate_EffectivePatternCache()
	{
	} /* Refresh_PatternLocalPreviewAfterMutation · 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 캐시 생성이나 화면 갱신은 수행하지 않는다. */
	void Refresh_PatternLocalPreviewAfterMutation(const VALTAN_PATTERN_VIEW*, string&)
	{
	}
	// 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다.
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND, string&)
	{
		return false;
	} /* Delete_SelectedStages · 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다. */
	bool Delete_SelectedStages(const VALTAN_PATTERN_VIEW&, string&)
	{
		return false;
	} /* Move_SelectedStages · 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다. */
	bool Move_SelectedStages(const VALTAN_PATTERN_VIEW&, int64_t, string&)
	{
		return false;
	}
	// 이 격리용 대역은 호출 시 true를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다.
	bool Validate_EffectV2BindingClock(const VALTAN_STAGE_VIEW&, const EFFECT_V2_BINDING&, string&)
	{
		return true;
	}
	// p의 Stages·strPatternId 값을 입력으로 사용한다.
	// 이 단계에서 m_TimelineItems의 기존 원소를 비운다.
	void Ensure_TimelineCache(const VALTAN_PATTERN_VIEW* p)
	{
		m_TimelineItems.clear();
		uint32_t stageStart = 0;

		for (auto& stage : p->Stages)
		{
			m_TimelineItems.push_back(
				{p->strPatternId,
				 stage.strStageId,
				 stage.strStageId,
				 DETAIL_OWNER::GAMEPLAY_STAGE,
				 TIMELINE_LANE::STAGE,
				 stageStart,
				 stageStart + stage.iDurationMs});
			uint32_t cursor = stageStart;

			for (auto& clip : stage.ClipOccurrences)
			{
				m_TimelineItems.push_back(
					{p->strPatternId,
					 stage.strStageId,
					 clip.strClipOccurrenceId,
					 DETAIL_OWNER::ANIMATION,
					 TIMELINE_LANE::ANIMATION,
					 cursor,
					 cursor + clip.iAuthoringWallMs});
				cursor += clip.iAuthoringWallMs;
			}

			stageStart += stage.iDurationMs;
		}
	}
	// 스테이지와 occurrence ID로 삭제할 애니메이션을 식별한다. 하네스의 실패 주입 조건도 함께 검사한다.
	bool Remove_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW&, const VALTAN_STAGE_VIEW& stage, const string& id, string& status)
	{ /* 판단 1. 지정 횟수의 애니메이션 삭제에서만 실패를 주입할 수 있게 해 한 개를 지운 뒤 다음 소유자가 실패하는 편집 거래를 재현한다. */
		if (m_pBalanceTool->failAnimationDelete ||
			++m_pBalanceTool->animationDeleteCalls == m_pBalanceTool->failAnimationDeleteAt)
		{
			status = "injected Animation delete failure";
			return false;
		}

		--m_PatternShakes;

		for (auto& s : m_pBalanceTool->pattern.Stages)
		{
			if (s.strStageId == stage.strStageId)
			{
				std::erase_if(
					s.ClipOccurrences,
					[&](auto& x)
					{
						return x.strClipOccurrenceId == id;
					});
				return true;
			}
		}

		return false;
	}
	// 이 단계에서 s.ClipOccurrences에서 대상 원소를 제거한다.
	bool Transfer_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW&,
		const VALTAN_STAGE_VIEW& source,
		const VALTAN_STAGE_VIEW& target,
		const string& id,
		size_t index,
		string&)
	{
		auto& stages = m_pBalanceTool->pattern.Stages;
		optional<VALTAN_CLIP_OCCURRENCE_VIEW>
			slot; /* 판단 1. 원본 단계의 stable ID에 맞는 곳에서 클립 occurrence를 찾아 빼내야 한다. 다른 단계의 동명 클립을 목표 단계로 옮기지 않는다. */
		for (auto& s : stages)
		{
			if (s.strStageId == source.strStageId)
			{
				auto i = std::find_if(
					s.ClipOccurrences.begin(),
					s.ClipOccurrences.end(),
					[&](auto& x)
					{
						return x.strClipOccurrenceId == id;
					});

				if (i == s.ClipOccurrences.end())
				{
					return false;
				}

				slot = *i;
				s.ClipOccurrences.erase(i);
			}
		}

		for (auto& s : stages)
		{
			if (s.strStageId == target.strStageId)
			{
				s.ClipOccurrences.insert(
					s.ClipOccurrences.begin() + (std::min)(index, s.ClipOccurrences.size()),
					*slot);
				return true;
			}
		}

		return false;
	}
	// 사운드 occurrence ID가 일치하면 사본의 시작 시각을 at으로 변경한다.
	bool Apply_SoundTimelinePlacement(
		const VALTAN_PATTERN_VIEW&,
		const VALTAN_STAGE_VIEW&,
		const VALTAN_PATTERN_SOUND_CUE& old,
		uint32_t at,
		uint32_t,
		optional<uint32_t>,
		string&,
		bool)
	{
		for (auto& x : m_pAnimationTool->sounds.Cues)
		{
			if (x.strOccurrenceId == old.strOccurrenceId)
			{
				x.iStartMs = at;
				return true;
			}
		}

		return false;
	}
	struct TIMELINE_GROUP_EDIT_ROW;
	bool Clear_EditableCollider(const VALTAN_PATTERN_VIEW&, const string&, string&);
	bool Stage_TimelineGroupEdit(
		const VALTAN_PATTERN_VIEW&,
		TIMELINE_GROUP_EDIT,
		vector<TIMELINE_GROUP_EDIT_ROW>&,
		const set<string>&,
		int64_t&,
		vector<TIMELINE_SELECTION>&,
		string&);
	bool Apply_TimelineGroupEdit(const VALTAN_PATTERN_VIEW&, TIMELINE_GROUP_EDIT, int64_t, string&);
};
NS_END
using namespace Client;
// 호출자에게 돌려주는 결과는 x!=0이다.
bool Can_MutateValtanView(int x)
{
	return x != 0;
}
// 테스트 스냅샷에서 요청한 V2 ID를 찾아 해당 원소 주소를 반환한다. 일치하지 않으면 nullptr다.
const EFFECT_V2_BINDING* ResolveEffectV2Binding(const EffectSnapshot& view, const string& id, const string&)
{
	for (auto& x : view.bindings)
	{
		if ("v2/" + x.strBindingId == id)
		{
			return &x;
		}
	}

	return nullptr;
}
// 바인딩의 원래 ID에 V2 접두사를 붙여 타임라인에서 사용하는 안정 ID를 만든다.
string BuildEffectV2BindingStableId(const EFFECT_V2_BINDING& x, const string&)
{
	return "v2/" + x.strBindingId;
}
// 호출자에게 x.iPlaybackOffsetMs 값을 돌려준다.
uint32_t ResolveEffectPlaybackOffsetMs(const VALTAN_PRODUCT_EFFECT_CUE_VIEW& x)
{
	return x.iPlaybackOffsetMs;
}
// 현재 제품 큐 개수를 사용해 이 하네스에서 새 항목에 부여할 ID를 만든다.
string BuildNextCompositionEffectCueId(const VALTAN_PATTERN_VIEW&, const VALTAN_STAGE_VIEW& x)
{
	return "new.effect." + to_string(x.ProductCues.size());
}
// 이 격리용 대역은 호출 시 true를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다.
bool ValidateValtanEffectInvocationClock(
	CAnimation_Tool*, const VALTAN_STAGE_VIEW&, const VALTAN_PRODUCT_EFFECT_CUE_VIEW&, string&)
{
	return true;
}
// 테스트 사본의 충돌 형태와 펄스 정보를 대상 스테이지로 옮긴다.
void CopyValtanColliderFields(const CBalanceTool::PATTERN_STAGE_EDIT& source, CBalanceTool::PATTERN_STAGE_EDIT& target)
{
	target.hitShape = source.hitShape;
	target.pulses = source.hitShape == "NONE" ? vector<uint32_t>{} : source.pulses;
}
// 충돌 펄스가 있으면 첫 시각과 마지막 시각을 출력한다. 비어 있으면 false다.
bool ResolveValtanColliderScheduleEndpoints(
	const CBalanceTool::PATTERN_STAGE_EDIT& x, uint32_t& first, uint32_t& last, string&)
{
	if (x.pulses.empty())
	{
		return false;
	}

	first = x.pulses.front();
	last = x.pulses.back();

	return true;
}
// 각 펄스 시각에 delta를 더해 전체 충돌 일정을 함께 이동한다.
bool TranslateValtanColliderSchedule(CBalanceTool::PATTERN_STAGE_EDIT& x, int64_t delta, string&)
{
	for (auto& at : x.pulses)
	{
		at = uint32_t(at + delta);
	}

	return true;
}
// 이 단계에서 target.pulses의 끝에 원소를 추가한다.
bool BuildValtanColliderPasteDraft(
	const CBalanceTool::PATTERN_STAGE_EDIT& source, uint32_t at, CBalanceTool::PATTERN_STAGE_EDIT& target, string&)
{
	target.hitShape = source.hitShape;

	for (auto pulse : source.pulses)
	{
		target.pulses.push_back(at + pulse - source.pulses.front());
	}

	return true;
}
// 패턴 안에서 해당 occurrence를 찾아 이펙트의 재생 위치를 조정한다.
bool MoveValtanEffectInvocation(
	CAnimation_Tool*,
	CBalanceTool* balance,
	const VALTAN_PATTERN_VIEW&,
	const VALTAN_STAGE_VIEW& source,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& current,
	const vector<CValtanActionWorkbench::TIMELINE_ITEM>&,
	uint32_t at,
	string& stageId,
	string& occurrence,
	string&,
	optional<uint32_t> end)
{ /* 판단 1. 단계마다 큐를 훑되 현재 occurrence ID가 일치하는 한 개의 이펙트 호출을 옮긴다. 소스 이펙트가 같다는 이유만으로 모두 바꾸지 않는다. */
	for (auto& s : balance->pattern.Stages)
	{
		for (auto& cue : s.ProductCues)
		{
			if (cue.strOccurrenceId == current.strOccurrenceId)
			{
				cue.iSourceStartMs = at;
				cue.iStageOffsetMs = at;

				if (end)
				{
					cue.iSourceEndMs = *end;
				}

				stageId = source.strStageId;
				occurrence = cue.strOccurrenceId;
				return true;
			}
		}
	}

	return false;
}
// @PRODUCTION_GROUP_EDIT@
using WB = CValtanActionWorkbench;
using O = WB::DETAIL_OWNER;
using L = WB::TIMELINE_LANE;
using E = WB::TIMELINE_GROUP_EDIT;
int checks = 0; /* check · 호출 위치 · main. 호출자가 준 조건을 검사하고 실패 결과를 하네스의 보고 경로에 남긴다. */
void check(bool value, const char* label)
{
	++checks;

	if (!value)
	{
		cerr << "FAIL " << label << '\n';
		std::exit(1);
	}
}
// 검사 코드의 main에서 같은 값으로 묶이는 balance, sound, tool를 이 형식으로 전달한다.
struct Fixture
{
	CBalanceTool balance;
	CAnimation_Tool sound;
	WB tool{&balance, &sound};
	string status;
	// 호출자에게 돌려주는 결과는 tool.Apply_TimelineGroupEdit(pattern,edit,delta,status)이다.
	bool run(E edit, int64_t delta)
	{
		const auto pattern = balance.pattern;

		return tool.Apply_TimelineGroupEdit(pattern, edit, delta, status);
	}

public:
	// 이 단계에서 stage.ProductCues의 끝에 원소를 추가한다.
	Fixture()
	{
		auto& v2 = CEffectV2Catalog::Get();
		v2 = CEffectV2Catalog{};
		VALTAN_STAGE_VIEW stage;
		stage.strStageId = "S";
		stage.strActionId = "action.s";
		stage.iDurationMs = 2000;
		stage.ClipOccurrences = {{"A", 0, 500, 1}, {"B", 0, 500, 1}};
		VALTAN_PRODUCT_EFFECT_CUE_VIEW fx;
		fx.strPatternId = "fixture";
		fx.strStageId = "S";
		fx.strActionId = "action.s";
		fx.strBindingId = "fx";
		fx.strOccurrenceId = "fx.1";
		fx.strEffectAssetId = "effect";
		fx.strClipOccurrenceId = "A";
		fx.iSourceStartMs = 100;
		stage.ProductCues.push_back(fx);
		balance.pattern.Stages.push_back(stage);
		CBalanceTool::PATTERN_STAGE_EDIT hit;
		hit.stageId = "S";
		balance.colliders.push_back(hit);
		VALTAN_PATTERN_SOUND_CUE cue;
		cue.strPatternId = "fixture";
		cue.strStageId = "S";
		cue.strActionId = "action.s";
		cue.strBindingId = "sound";
		cue.strOccurrenceId = "sound.1";
		cue.strClipOccurrenceId = "A";
		cue.iStartMs = 150;
		sound.sounds.Cues.push_back(cue);
		EFFECT_V2_BINDING binding;
		binding.strPatternId = "fixture";
		binding.strStageId = "S";
		binding.strActionId = "action.s";
		binding.strBindingId = "v2";
		binding.strClipOccurrenceId = "A";
		binding.eClockBasis = EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE;
		binding.iStartMs = 200;
		v2.snapshot->bindings.push_back(binding);
		tool.Ensure_TimelineCache(&balance.pattern);
		tool.m_TimelineItems.push_back({"fixture", "S", "fx.1", O::EFFECT, L::EFFECT, 100, 350});
		tool.m_TimelineItems.push_back({"fixture", "S", "sound.1", O::SOUND, L::SOUND, 150, 350});
		WB::TIMELINE_ITEM box{"fixture", "S", "v2/v2", O::EFFECT, L::EFFECT, 200, 350};
		box.bEffectV2Binding = true;
		box.strEffectV2ClipOccurrenceId = "A";
		tool.m_TimelineItems.push_back(box);
		tool.m_TimelineItems.push_back({"fixture", "S", "S/collider", O::GAMEPLAY_STAGE, L::COLLIDER, 100, 200});

		for (auto& item : tool.m_TimelineItems)
		{
			if (item.eLane != L::STAGE && item.strStableId != "B")
			{
				tool.m_TimelineSelection.push_back(WB::Timeline_SelectionKey(item));
			}
		}
	}
};
// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int main()
{
	{
		Fixture f;

		check(f.run(E::DELETE_BOXES, 0), f.status.c_str());
		check(f.balance.pattern.Stages[0].ClipOccurrences.size() == 1, "delete selected Animation after its cues");
		check(
			f.balance.pattern.Stages[0].ProductCues.empty() && f.sound.sounds.Cues.empty() &&
				CEffectV2Catalog::Get().snapshot->bindings.empty(),
			"delete mixed V1 Sound V2");
		check(
			f.balance.colliders[0].hitShape == "NONE" && f.tool.m_TimelineSelection.empty(),
			"delete Collider and clear selection");
	}
	{
		Fixture f;
		f.balance.failAnimationDelete = true;

		auto selection = f.tool.m_TimelineSelection;

		check(!f.run(E::DELETE_BOXES, 0), "late Animation rejection rejects whole mixed delete");
		check(
			f.balance.pattern.Stages[0].ProductCues.size() == 1 && f.sound.sounds.Cues.size() == 1 &&
				CEffectV2Catalog::Get().snapshot->bindings.size() == 1 && f.balance.colliders[0].hitShape == "CIRCLE",
			"late failure restores V1 Sound V2 Collider");
		check(
			f.balance.pattern.Stages[0].ClipOccurrences.size() == 2 && f.tool.m_TimelineSelection == selection &&
				!f.balance.dirty && !f.sound.dirty && CEffectV2Catalog::Get().revision == 1,
			"rollback preserves clips selection dirty and V2 revision");
	}
	{
		Fixture f;

		check(f.run(E::MOVE_BOXES, 500), f.status.c_str());
		auto& s = f.balance.pattern.Stages[0];

		check(
			s.ClipOccurrences[0].strClipOccurrenceId == "B" && s.ClipOccurrences[1].strClipOccurrenceId == "A",
			"Animation group snaps to next slot");
		check(
			s.ProductCues.size() == 1 && s.ProductCues[0].strClipOccurrenceId == "A" &&
				s.ProductCues[0].iSourceStartMs == 100,
			"moved V1 follows exact selected clip");
		check(
			f.sound.sounds.Cues[0].strClipOccurrenceId == "A" && f.sound.sounds.Cues[0].iStartMs == 150,
			"moved Sound source timing preserved");
		check(
			CEffectV2Catalog::Get().snapshot->bindings[0].strClipOccurrenceId == "A" &&
				CEffectV2Catalog::Get().snapshot->bindings[0].iStartMs == 200,
			"moved V2 source timing preserved");
		check(
			f.balance.colliders[0].pulses == vector<uint32_t>({600, 700}) && f.tool.m_TimelineSelection.size() == 5,
			"Collider and selection use same snapped delta");
	}
	{
		Fixture f;
		CEffectV2Catalog::Get().failAppend = true;

		auto selection = f.tool.m_TimelineSelection;

		check(!f.run(E::MOVE_BOXES, 500), "late V2 rejection rejects whole mixed move");
		check(
			f.balance.pattern.Stages[0].ClipOccurrences[0].strClipOccurrenceId == "A" &&
				f.balance.pattern.Stages[0].ProductCues[0].strOccurrenceId == "fx.1" &&
				f.sound.sounds.Cues[0].strOccurrenceId == "sound.1" &&
				CEffectV2Catalog::Get().snapshot->bindings[0].strBindingId == "v2" &&
				f.tool.m_TimelineSelection == selection,
			"late V2 failure restores original IDs and Animation order");
	}
	{
		Fixture f;
		f.balance.colliders[0].colliderRemoveAdmitted = false;
		check(!f.run(E::DELETE_BOXES, 0), "required Collider rejection is atomic");
		check(
			f.balance.pattern.Stages[0].ProductCues.size() == 1 && f.sound.sounds.Cues.size() == 1 &&
				CEffectV2Catalog::Get().snapshot->bindings.size() == 1,
			"required Collider restores earlier removed cues");
	}
	{
		Fixture f;
		std::erase_if(
			f.tool.m_TimelineSelection,
			[](const auto& x)
			{
				return x.strStableId != "S/collider";
			});
		check(f.run(E::DELETE_BOXES, 0), "single Collider Delete uses same typed path");
		check(
			f.balance.colliders[0].hitShape == "NONE" && f.balance.pattern.Stages[0].ClipOccurrences.size() == 2,
			"single Collider Delete preserves animations");
	}
	{
		Fixture f;
		f.balance.failAnimationDeleteAt = 2;
		f.tool.m_strEffectEditIdentity = "effect.detail";
		f.tool.m_strEffectV2BindingEditId = "v2.detail";
		f.tool.m_TimelineSelection.push_back({"fixture", "S", "B", O::ANIMATION});

		auto selection = f.tool.m_TimelineSelection;

		check(!f.run(E::DELETE_BOXES, 0), "second Animation failure rolls back first delete");
		check(
			f.tool.m_PatternShakes == 11 && f.balance.pattern.Stages[0].ClipOccurrences.size() == 2 &&
				f.tool.m_TimelineSelection == selection,
			"rollback restores cascaded Shake draft and complete selection");
		check(
			f.tool.m_strEffectEditIdentity == "effect.detail" && f.tool.m_strEffectV2BindingEditId == "v2.detail" &&
				!f.tool.m_bAuthoringDraftDirty && f.tool.m_iEffectV2CatalogRevision == 1,
			"rollback preserves detail identity and draft indicators");
	}
	cout << "PASS " << checks << " group move/delete transaction checks\n";
}
