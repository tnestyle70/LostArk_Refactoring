#include "../../Build/Tool_Defines.h"

// Transactional storage doubles around the unmodified production Delete function.
// Failures are injected after earlier owners mutate to verify full rollback.

using bool_t = bool;
NS_BEGIN(Client)
// 이 하네스가 사용하는 Clip의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct Clip
{
	string clipOccurrenceId;
	uint32_t playMs = 500;
	bool operator==(const Clip&) const = default;
};
// 이 하네스가 사용하는 VALTAN_PRODUCT_EFFECT_CUE_VIEW의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_PRODUCT_EFFECT_CUE_VIEW
{
	// 단계 안의 이펙트 목록을 비교할 때 cue 하나의 저장 필드를 차례로 대조한다.
	bool operator==(const VALTAN_PRODUCT_EFFECT_CUE_VIEW&) const = default;
	string strBindingId, strOccurrenceId, strEffectAssetId, strClipOccurrenceId;
	bool bUsesStageClock = false;
};
// 검사 코드의 Fixture에서 같은 값으로 묶이는 strStageId, durationMs, worldEvent를 이 형식으로 전달한다.
struct VALTAN_STAGE_VIEW
{
	// 패턴 사본의 단계 목록을 비교하면 클립 삭제 전후 각 단계의 저장 필드도 함께 검사한다.
	bool operator==(const VALTAN_STAGE_VIEW&) const = default;
	string strStageId = "IMPACT", strActionId = "valtan.mechanic.terrain-destruction-3.impact";
	uint32_t durationMs = 1000, hitOffsetMs = 67;
	string worldEvent = "worldeventset.valtan.terrain-destruction-3.floor84", motion = "retained";
	vector<Clip> clips;
	vector<VALTAN_PRODUCT_EFFECT_CUE_VIEW> ProductCues;
	string policy = "EXACT";
	uint32_t repeat = 1;
};
// 이 하네스가 사용하는 VALTAN_PATTERN_VIEW의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_PATTERN_VIEW
{
	// 롤백 검사가 f.balance.pattern과 보관한 패턴을 비교해 하위 단계까지 복원됐는지 판정한다.
	bool operator==(const VALTAN_PATTERN_VIEW&) const = default;
	string strPatternId = "VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK";
	vector<VALTAN_STAGE_VIEW> Stages;
};
// 이 하네스가 사용하는 ResourceRow의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct ResourceRow
{
	// 사운드·흔들림 등 보관해 둔 리소스 목록을 대조할 때 한 행의 식별자와 연결을 비교한다.
	bool operator==(const ResourceRow&) const = default;
	string pattern, stage, clip;
};
// 이 하네스가 사용하는 VALTAN_PATTERN_SOUND_CUE_DOCUMENT의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_PATTERN_SOUND_CUE_DOCUMENT
{
	vector<ResourceRow> rows;
	bool operator==(const VALTAN_PATTERN_SOUND_CUE_DOCUMENT&) const = default;
};
// 이 하네스가 사용하는 ShakeDocument의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct ShakeDocument
{
	vector<ResourceRow> rows;
	bool operator==(const ShakeDocument&) const = default;
};
// 이 하네스가 사용하는 CValtanPatternShakeCueDocument의 테스트 동작을 묶는다. Remove_ClipDraft에서 접근할 수 있다.
struct CValtanPatternShakeCueDocument
{
	// 편집 사본에서 지정한 패턴·스테이지·클립에 해당하는 행을 제거한다.
	static bool Remove_ClipDraft(
		ShakeDocument& draft, const string& pattern, const string& stage, const string& clip, string&)
	{
		std::erase_if(
			draft.rows,
			[&](const auto& row)
			{
				return row.pattern == pattern && row.stage == stage && row.clip == clip;
			});
		return true;
	}
};
enum class EFFECT_V2_CLOCK_BASIS
{
	STAGE,
	CLIP_OCCURRENCE
};
// 이 하네스가 사용하는 EFFECT_V2_BINDING의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct EFFECT_V2_BINDING
{
	// 삭제 실패 뒤 snapshot.rows와 보관한 bindings가 같은지 검사할 때 바인딩 필드를 대조한다.
	bool operator==(const EFFECT_V2_BINDING&) const = default;
	string strPatternId, strStageId, strActionId, strBindingId, strClipOccurrenceId;
	EFFECT_V2_CLOCK_BASIS eClockBasis = EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE;
};
// 검사 코드의 From_Binding에서 같은 값으로 묶이는 id를 이 형식으로 전달한다.
struct EFFECT_V2_STAGE_BINDING_KEY
{
	// 바인딩에서 안정 ID를 복사해 삭제·이동 시 비교할 키를 만든다.
	static auto From_Binding(const EFFECT_V2_BINDING& row)
	{
		return EFFECT_V2_STAGE_BINDING_KEY{row.strBindingId};
	}
	string id;
};
// 검사 코드의 Get_Snapshot에서 같은 값으로 묶이는 rows, complete를 이 형식으로 전달한다.
struct Snapshot
{
	// 이 격리용 대역은 호출 시 true를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다.
	bool Is_Ready() const
	{
		return true;
	}
	// 호출자에게 complete 값을 돌려준다.
	bool Can_MutateBossValtanBindings() const
	{
		return complete;
	}
	// 호출자에게 rows 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다.
	const auto& Get_BossValtanBindings() const
	{
		return rows;
	}
	vector<EFFECT_V2_BINDING> rows;
	bool complete = true;
};
// 검사 코드의 Get, Fixture에서 같은 값으로 묶이는 snapshot, dirty, revision를 이 형식으로 전달한다.
struct CEffectV2Catalog
{
	Snapshot snapshot;
	bool dirty = true, fail = false;
	uint64_t revision = 7;
	// 호출 위치 · Fixture, main. 호출자에게 돌려주는 결과는 value이다.
	static auto& Get()
	{
		static CEffectV2Catalog value;

		return value;
	}
	// 호출자에게 돌려주는 결과는 std::make_shared<Snapshot>(snapshot)이다.
	auto Get_Snapshot()
	{
		return std::make_shared<Snapshot>(snapshot);
	}
	// 호출자에게 revision 값을 돌려준다.
	auto Get_Revision()
	{
		return revision;
	}
	// 편집 전 테스트 상태의 사본을 만들어 두고 edit(status)를 실행한다. 실패하면 사본을 복구해 부분 변경을 지운다.
	bool Apply_BossValtanBindingDraftTransaction(const function<bool(string&)>& edit, string& status)
	{
		const auto saved = *this;

		if (edit(status))
		{
			return true;
		}

		*this = saved;

		return false;
	}
	// 요청한 안정 키별로 테스트 스냅샷의 바인딩을 제거하고 삭제 결과를 확인한다.
	bool Stage_RemoveBossValtanBindings(const vector<EFFECT_V2_STAGE_BINDING_KEY>& keys, string& status)
	{
		for (const auto& key : keys)
		{
			// 판단 1. 요청한 stable ID가 정확히 한 행을 지울 때만 해당 바인딩이 삭제된 것이다. 이미 없거나 중복된 표본을 올바른 삭제로 세지 않는다.
			if (std::erase_if(
					snapshot.rows,
					[&](const auto& row)
					{
						return row.strBindingId == key.id;
					}) != 1)
			{
				return false;
			}

			dirty = true;
			++revision;
		}

		if (fail)
		{
			status = "injected V2 failure after mutation";
			return false;
		}

		return true;
	}
};
// 이 하네스가 사용하는 CBalanceTool의 테스트 동작을 묶는다. Is_ValtanDraftDirty, Get_ValtanStageDraft에서 접근할 수 있다.
struct CBalanceTool
{
	using ANIMATION_SLOT_EDIT = Clip;
	// 이 테스트가 제품 타입 대신 구성하는 PATTERN_STAGE_EDIT 값이다. animationSlots, productCues, animationEndPolicy 필드가 시나리오의 입력 상태를 보관한다.
	struct PATTERN_STAGE_EDIT
	{
		vector<Clip> animationSlots;
		vector<VALTAN_PRODUCT_EFFECT_CUE_VIEW> productCues;
		string animationEndPolicy;
		uint32_t animationRepeatCount = 1, durationMs = 1000;
	};
	VALTAN_PATTERN_VIEW pattern;
	bool dirty = true, failEffect = false, failStage = false;
	uint64_t generation = 9;
	// 호출자에게 dirty 값을 돌려준다.
	bool Is_ValtanDraftDirty() const
	{
		return dirty;
	}
	// 스테이지 ID가 일치하는 충돌 편집 사본을 출력한다. 찾지 못하면 호출자에게 실패를 알린다.
	bool Get_ValtanStageDraft(const string&, const string& stageId, PATTERN_STAGE_EDIT& out, string&)
	{
		for (const auto& stage : pattern.Stages)
		{
			if (stage.strStageId == stageId)
			{
				out.animationSlots = stage.clips;
				out.productCues = stage.ProductCues;
				out.animationEndPolicy = stage.policy;
				out.animationRepeatCount = stage.repeat;
				out.durationMs = stage.durationMs;
				return true;
			}
		}

		return false;
	}
	// 격리된 작업대가 보관하는 패턴 사본을 출력 매개변수에 채워 후속 편집 단계에 전달한다.
	bool Get_ValtanPatternDraft(const string&, VALTAN_PATTERN_VIEW& out, string&)
	{
		out = pattern;
		return true;
	}
	// 편집 전 테스트 상태의 사본을 만들어 두고 edit(status)를 실행한다. 실패하면 사본을 복구해 부분 변경을 지운다.
	bool Apply_ValtanCompositionDraftTransaction(const function<bool(string&)>& edit, string& status)
	{
		const auto saved = *this;

		if (edit(status))
		{
			return true;
		}

		*this = saved;

		return false;
	}
	// 지정한 스테이지에서 해당 이펙트 큐만 제거하는 테스트 경로다.
	bool Remove_ValtanStageEffectCue(
		const string&,
		const string& stageId,
		const string&,
		const string&,
		const string& occurrenceId,
		const string&,
		const string&,
		string& status)
	{
		// 판단 1. 같은 발생 ID라도 지정한 단계가 맞아야 그 단계의 큐를 지운다. 다른 단계의 편집 상태까지 바뀌는지 구분한다.
		for (auto& stage : pattern.Stages)
		{
			if (stage.strStageId == stageId)
			{
				if (std::erase_if(
						stage.ProductCues,
						[&](const auto& cue)
						{
							return cue.strOccurrenceId == occurrenceId;
						}) != 1)
				{
					return false;
				}

				dirty = true;
				++generation;

				if (failEffect)
				{
					status = "injected V1 failure after mutation";
					return false;
				}

				return true;
			}
		}

		return false;
	}
};
// 이 하네스가 사용하는 CAnimation_Tool의 테스트 동작을 묶는다. Apply_ValtanCompositionPatternSoundDraftTransaction, Stage_ValtanCompositionPatternSoundCascadeForAnimationDelete에서 접근할 수 있다.
struct CAnimation_Tool
{
	VALTAN_PATTERN_SOUND_CUE_DOCUMENT sounds;
	bool dirty = true, fail = false;
	uint64_t generation = 11;
	// 편집 전 테스트 상태의 사본을 만들어 두고 edit(status)를 실행한다. 실패하면 사본을 복구해 부분 변경을 지운다.
	bool Apply_ValtanCompositionPatternSoundDraftTransaction(const function<bool(string&)>& edit, string& status)
	{
		const auto saved = *this;

		if (edit(status))
		{
			return true;
		}

		*this = saved;

		return false;
	}
	// 삭제할 애니메이션과 연결된 사운드 행을 제거하기 전에 원래 행과 dirty 상태를 보관한다.
	bool Stage_ValtanCompositionPatternSoundCascadeForAnimationDelete(
		const VALTAN_PATTERN_VIEW& pattern,
		const VALTAN_STAGE_VIEW& stage,
		const string& clip,
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& previous,
		bool& wasDirty,
		uint64_t& next,
		size_t& count,
		string& status)
	{
		previous = sounds;
		wasDirty = dirty;
		count = std::erase_if(
			sounds.rows,
			[&](const auto& row)
			{
				return row.pattern == pattern.strPatternId && row.stage == stage.strStageId && row.clip == clip;
			});
		dirty = true;
		next = ++generation;

		if (fail)
		{
			status = "injected Sound failure after mutation";
			return false;
		}

		return true;
	}
};
// 이 하네스가 사용하는 CValtanActionWorkbench의 테스트 동작을 묶는다. Invalidate_TimelineCache에서 접근할 수 있다.
struct CValtanActionWorkbench
{
	enum class DETAIL_OWNER
	{
		GAMEPLAY_STAGE,
		ANIMATION
	};
	CAnimation_Tool* m_pAnimationTool;
	CBalanceTool* m_pBalanceTool;
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 호출 횟수를 세어 편집 완료 경계를 검증한다.
	void Invalidate_TimelineCache()
	{
		++invalidations;
	}
	bool Remove_AnimationOccurrence(const VALTAN_PATTERN_VIEW&, const VALTAN_STAGE_VIEW&, const string&, string&);
	bool m_bPatternShakesReady = true, m_bAuthoringDraftDirty = true;
	ShakeDocument m_PatternShakes;
	string m_strShakeStatus, m_strSelectedStableId = "clip";
	DETAIL_OWNER m_eDetailOwner = DETAIL_OWNER::ANIMATION;
	uint64_t m_iEffectV2CatalogRevision = 7;
	int invalidations = 0;
};
NS_END
using namespace Client;
// 원본 클립의 시간과 재생률로 타임라인이 점유할 밀리초를 계산한다.
bool ComputeExactAnimationWallMs(const CBalanceTool::PATTERN_STAGE_EDIT& draft, uint32_t& result)
{
	result = 0;

	for (const auto& clip : draft.animationSlots)
	{
		result += clip.playMs;
	}

	return true;
}
// shake의 rows 값을 입력으로 사용한다.
// 스테이지 사본을 변경하는 동안 사운드 종속성의 승인 결과를 함께 확인한다.
bool SetValtanStageDraftWithSoundDependencyAdmission(
	CAnimation_Tool* sound,
	CBalanceTool* balance,
	const ShakeDocument* shake,
	const VALTAN_PATTERN_VIEW& pattern,
	const VALTAN_STAGE_VIEW& source,
	const CBalanceTool::PATTERN_STAGE_EDIT& draft,
	string& status)
{
	const auto retained = [&](const auto& id)
	{
		return std::any_of(
			draft.animationSlots.begin(),
			draft.animationSlots.end(),
			[&](const auto& clip)
			{
				return clip.clipOccurrenceId == id;
			});
	};

	// 판단 1. 클립을 시간 기준으로 쓰는 큐가 그 클립 삭제 후 남으면 고아 참조다. 자체 단계 시계를 쓰는 큐와 구분해 편집을 거절한다.
	for (const auto& cue : source.ProductCues)
	{
		if (!cue.bUsesStageClock && !retained(cue.strClipOccurrenceId))
		{
			status = "orphan V1 cue";
			return false;
		}
	}

	for (const auto& row : sound->sounds.rows)
	{
		if (row.pattern == pattern.strPatternId && row.stage == source.strStageId && !retained(row.clip))
		{
			status = "orphan Sound";
			return false;
		}
	}

	for (const auto& row : shake->rows)
	{
		if (row.pattern == pattern.strPatternId && row.stage == source.strStageId && !retained(row.clip))
		{
			status = "orphan Shake";
			return false;
		}
	}

	for (auto& stage : balance->pattern.Stages)
	{
		if (stage.strStageId == source.strStageId)
		{
			if (draft.productCues != stage.ProductCues)
			{
				status = "joined inventory is read-only";
				return false;
			}

			stage.clips = draft.animationSlots;
			stage.policy = draft.animationEndPolicy;
			stage.repeat = draft.animationRepeatCount;
			balance->dirty = true;
			++balance->generation;

			if (balance->failStage)
			{
				status = "injected final Stage failure after mutation";
				return false;
			}

			return true;
		}
	}

	return false;
}
// @PRODUCTION_ANIMATION_DELETE@
int checks = 0;
// 호출 위치 · main. 호출자가 준 조건을 검사하고 실패 결과를 하네스의 보고 경로에 남긴다.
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
	CValtanActionWorkbench tool{&sound, &balance};
	string status;
	// 테스트 작업대에서 현재 패턴의 첫 스테이지와 선택 ID를 전달해 애니메이션 삭제를 실행한다.
	bool run()
	{
		return tool.Remove_AnimationOccurrence(
			balance.pattern,
			balance.pattern.Stages.front(),
			tool.m_strSelectedStableId,
			status);
	}

public:
	// 이 단계에서 balance.pattern.Stages의 끝에 원소를 추가한다.
	Fixture()
	{
		CEffectV2Catalog::Get() = CEffectV2Catalog{};
		VALTAN_STAGE_VIEW stage;
		stage.clips = {{"clip", 500}, {"kept.clip", 500}};
		stage.ProductCues = {
			{"v1", "v1.1", "effect", "clip", false},
			{"stage.v1", "stage.v1.1", "independent", "", true},
			{"other.v1", "other.v1.1", "other", "kept.clip", false}};
		balance.pattern.Stages.push_back(stage);

		const auto& patternId = balance.pattern.strPatternId;
		sound.sounds.rows = {
			{patternId, stage.strStageId, "clip"},
			{patternId, stage.strStageId, "kept.clip"},
			{"other.pattern", stage.strStageId, "clip"}};
		tool.m_PatternShakes.rows = sound.sounds.rows;
		CEffectV2Catalog::Get().snapshot.rows = {
			{patternId,
			 stage.strStageId,
			 stage.strActionId,
			 "binding.valtan.project-tuned.terrain-destruction-3.impact",
			 "clip"},
			{patternId, stage.strStageId, stage.strActionId, "stage.v2", "", EFFECT_V2_CLOCK_BASIS::STAGE},
			{patternId, stage.strStageId, stage.strActionId, "other.v2", "kept.clip"}};
	}
};
// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int main()
{
	{
		Fixture f;
		const auto before = f.balance.pattern.Stages[0];

		check(f.run(), f.status.c_str());

		const auto& stage = f.balance.pattern.Stages[0];

		check(
			stage.clips.size() == 1 && stage.clips[0].clipOccurrenceId == "kept.clip",
			"remove only selected Animation");
		check(
			stage.ProductCues.size() == 2 && stage.ProductCues[0].bUsesStageClock,
			"cascade V1 but retain Stage and other clip cues");
		check(
			CEffectV2Catalog::Get().snapshot.rows.size() == 2 &&
				CEffectV2Catalog::Get().snapshot.rows[0].eClockBasis == EFFECT_V2_CLOCK_BASIS::STAGE,
			"cascade V2 but retain independent scope");
		check(
			f.sound.sounds.rows.size() == 2 && f.tool.m_PatternShakes.rows.size() == 2,
			"cascade exact Sound and Shake while retaining other Pattern");
		check(
			stage.durationMs == before.durationMs && stage.hitOffsetMs == before.hitOffsetMs &&
				stage.worldEvent == before.worldEvent && stage.motion == before.motion,
			"preserve Server Stage clock hit world motion");
		check(
			stage.policy == "HOLD_LAST_POSE" && f.tool.m_strSelectedStableId == "kept.clip" &&
				f.tool.invalidations == 1,
			"retained Animation timing and focus refresh");
	}

	for (int failure = 0; failure != 4; ++failure)
	{
		Fixture f;
		f.balance.failEffect = failure == 0;
		CEffectV2Catalog::Get().fail = failure == 1;
		f.sound.fail = failure == 2;
		f.balance.failStage = failure == 3;

		const auto pattern = f.balance.pattern;
		const auto sounds = f.sound.sounds;
		const auto shakes = f.tool.m_PatternShakes;
		const auto bindings = CEffectV2Catalog::Get().snapshot.rows;

		check(!f.run(), "late owner failure rejects whole Delete");
		check(
			f.balance.pattern == pattern && f.sound.sounds == sounds && f.tool.m_PatternShakes == shakes &&
				CEffectV2Catalog::Get().snapshot.rows == bindings,
			"restore all prior owner bytes");
		check(
			f.balance.generation == 9 && f.sound.generation == 11 && CEffectV2Catalog::Get().revision == 7 &&
				f.balance.dirty && f.sound.dirty && CEffectV2Catalog::Get().dirty,
			"preserve pre-existing dirty state and generations");
		check(
			f.tool.m_strSelectedStableId == "clip" && f.tool.invalidations == 0 &&
				f.tool.m_iEffectV2CatalogRevision == 7,
			"failure keeps selection and cache identity");
	}

	{
		Fixture f;
		auto& stage = f.balance.pattern.Stages[0];
		stage.clips.resize(1);
		stage.ProductCues.pop_back();
		f.sound.sounds.rows.erase(f.sound.sounds.rows.begin() + 1);
		f.tool.m_PatternShakes.rows.erase(f.tool.m_PatternShakes.rows.begin() + 1);
		CEffectV2Catalog::Get().snapshot.rows.pop_back();
		check(f.run(), f.status.c_str());
		check(
			stage.clips.empty() && stage.policy == "NONE" && stage.repeat == 0 && stage.durationMs == 1000,
			"last slot becomes NONE without removing gameplay Stage");
		check(
			f.tool.m_strSelectedStableId == stage.strStageId &&
				f.tool.m_eDetailOwner == CValtanActionWorkbench::DETAIL_OWNER::GAMEPLAY_STAGE,
			"last slot focuses retained Stage");
	}
	{
		Fixture f;
		CEffectV2Catalog::Get().snapshot.rows[0].strActionId = "stale.action";

		const auto prior = f.balance.pattern;

		check(
			!f.run() && f.balance.pattern == prior && f.sound.generation == 11,
			"stale V2 owner refuses before any cascade");
	}
	cout << "PASS " << checks << " Animation Delete transaction checks\n";
}
