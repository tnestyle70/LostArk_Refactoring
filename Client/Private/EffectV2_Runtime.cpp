#include "EffectV2_Runtime.h"
#include "Shared_Macros.h"
#include "EffectFailureDiagnostic.h"
#include "ActorCatalog.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Document.h"
#include "EffectV2_Object.h"
#include "GameInstance.h"
#include "Model.h"
#include "ActorObject.h"
#include "Loading_Npc.h"
#include "Loading_Vehicle.h"

NS_BEGIN(EffectV2RuntimePrivate)
constexpr const wchar_t* EFFECT_LAYER_TAG = L"Layer_EffectV2";
constexpr const wchar_t* EFFECT_PROTOTYPE_TAG = L"Prototype_GameObject_EffectV2";
constexpr const char* VALTAN_ARCHETYPE_ID = "BOSS_VALTAN";

// EffectV2_Runtime.cpp의 Ensure_Bindings에서 Bindings·bFailed 필드에 값을 기록한다.
struct BINDING_SET final
{
	bool_t bLoaded = false;
	bool_t bFailed = false;
	uint64_t iCatalogRevision = 0u;
	vector<Client::EFFECT_V2_BINDING> Bindings;
};

// EffectV2_Runtime.cpp의 Ensure_Document에서 bFailed·bLoaded 필드에 값을 기록한다.
// EffectV2_Runtime.cpp의 Spawn에서 Document 값을 읽는다.
struct DOCUMENT_ENTRY final
{
	bool_t bLoaded = false;
	bool_t bFailed = false;
	Client::EFFECT_V2_DOCUMENT Document;
};

// EffectV2_Runtime.cpp의 Ensure_Group에서 bFailed·bLoaded 필드에 값을 기록한다.
struct GROUP_ENTRY final
{
	bool_t bLoaded = false;
	bool_t bFailed = false;
	Client::EFFECT_V2_GROUP Group;
};

/* One leaf document waiting on a lane clock. Group children arrive here
	   already expanded: Binding.strEffectId is the child document, Local the
	   child offset/yaw, fStopSeconds the lane time of its stop (< 0 = none). */
constexpr size_t NO_CHILD = static_cast<size_t>(-1);

// EffectV2_Runtime.cpp의 Retarget_Pending에서 eStop·fRelativeStopSeconds 필드에 값을 기록한다.
// EffectV2_Runtime.cpp의 Spawn에서 Binding·eStop 값을 읽는다.
struct PENDING_SPAWN final
{
	Client::EFFECT_V2_BINDING Binding;
	string strDiagnosticGroupId;
	/* Epoch 0 is the first occurrence. ONCE/free/legacy lanes advance this
		   to one after their single attempt; EACH_LOOP advances once per source
		   loop. Spawn failures are attempts too, so they cannot flood every tick. */
	uint64_t iNextLoopEpoch = 0u;
	uint32_t iClockStartMs = 0u;
	uint32_t iChildStartMs = 0u;
	float4x4_t Local;
	f32_t fStopSeconds = -1.f;
	/* Group child stop in the group's own playback clock, relative to the
		   binding occurrence. It is converted to Stage wall time per epoch. */
	f32_t fRelativeStopSeconds = -1.f;
	Client::EFFECT_V2_CHILD_STOP eStop = Client::EFFECT_V2_CHILD_STOP::KILL;
	size_t iChildIndex = NO_CHILD;
	float3_t vScale = {1.f, 1.f, 1.f};
};

// EffectV2_Runtime.cpp의 Spawn에서 bStageBound·bStopApplied 필드에 값을 기록한다.
// EffectV2_Runtime.cpp의 Prune_List에서 bStageBound·pObject 값을 읽는다.
struct SPAWNED_EFFECT final
{
	weak_ptr<Client::CEffectV2Object> pObject;
	bool_t bStopWithClip = false;
	bool_t bStageBound = false;
	f32_t fStopSeconds = -1.f;
	Client::EFFECT_V2_CHILD_STOP eStop = Client::EFFECT_V2_CHILD_STOP::KILL;
	bool_t bStopApplied = false;
	size_t iChildIndex = NO_CHILD;
	// Authoring Stage children retain their absolute birth/stop across Stage tails.
	f32_t fPreviewBirthSeconds = -1.f;
	f32_t fPreviewStopSeconds = -1.f;
};

// EffectV2_Runtime.cpp의 Sync_Stage_Impl에서 Target·fPreviewTimelineSeconds 필드에 값을 기록한다.
// EffectV2_Runtime.cpp의 Sync_Stage_Impl에서 Spawned·pAuthoringSnapshot 값을 읽는다.
struct TARGET_STATE final
{
	Client::EFFECT_V2_TARGET Target;
	string strArchetypeId;
	string strClip;
	f32_t fLastSeconds = -1.f;
	bool_t bLocalClipPreview = false;
	f32_t fLocalPreviewRate = 1.f;
	vector<PENDING_SPAWN> Pending;
	string strStage;
	f32_t fStageLastSeconds = -1.f;
	f32_t fPreviewTimelineSeconds = -1.f;
	vector<PENDING_SPAWN> StagePending;
	vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> StageClocks;
	vector<SPAWNED_EFFECT> Spawned;
	// Retired stage children own object-age clocks; a new stage starts at zero.
	vector<SPAWNED_EFFECT> StageTails;
	shared_ptr<const Client::EFFECT_V2_CATALOG_SNAPSHOT> pAuthoringSnapshot;
};

// EffectV2_Runtime.cpp의 CEffectV2Runtime::Play_Group에서 Pivot·Playback 필드에 값을 기록한다.
// EffectV2_Runtime.cpp의 CEffectV2Runtime::Rebuild_GroupPlacement에서 Pending·bPaused 값을 읽는다.
struct FREE_GROUP final
{
	float4x4_t Pivot;
	f32_t fSeconds = 0.f;
	f32_t fPlaybackRate = 1.f;
	bool_t bProductOwned = false;
	bool_t bPaused = false;
	Client::EFFECT_V2_GROUP_PLAYBACK_DESC Playback;
	vector<PENDING_SPAWN> Pending;
	vector<SPAWNED_EFFECT> Spawned;
	shared_ptr<const Client::EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot;
	string strFailure;
};

unordered_map<string, BINDING_SET> g_BindingSets;
unordered_map<string, DOCUMENT_ENTRY> g_Documents;
unordered_map<string, GROUP_ENTRY> g_Groups;
map<wstring, string> g_ModelTagToArchetype;
bool_t g_bModelTagMapBuilt = false;
map<const Engine::CGameObject*, TARGET_STATE> g_TargetStates;
set<const Engine::CGameObject*> g_IgnoredTargets;
map<uint32_t, FREE_GROUP> g_FreeGroups;
map<uint32_t, string> g_FreeGroupTerminalFailures;
uint32_t g_iNextFreeGroupHandle = 1u;
bool_t g_bPrototypeRegistered = false;
string g_strLastError;
uint64_t g_iCacheGeneration = 1u;

// 대표 호출 위치 · CEffectV2Runtime::Sample_Group (strMessage에 Lane.strFailure 전달)
// 입력 strMessage와 "V2.runtime"를 Client::Write_EffectFailureDiagnostic에 전달한다.
void Report(const string& strMessage)
{
	g_strLastError = strMessage;
	Client::Write_EffectFailureDiagnostic("V2.runtime", strMessage);
	OutputDebugStringA(("[EffectV2Runtime] " + strMessage + "\n").c_str());
}

// 대표 호출 위치 · CEffectV2Runtime::Tick (iMs에 Pending.Binding.iStartMs 전달)
// 정수 밀리초를 1000으로 나누어 초 단위 실수로 반환한다.
f32_t Ms_ToSeconds(const uint32_t iMs)
{
	return static_cast<f32_t>(iMs) / 1000.f;
}

// 대표 호출 위치 · CEffectV2Runtime::Notify_Clip (반환값을 pArchetypeId에 저장)
// strTag를 키로 g_ModelTagToArchetype에서 존재 여부를 확인한다. 찾지 못하면 nullptr다.
const string* Resolve_Archetype(const Client::EFFECT_V2_TARGET& Target)
{
	static const string ValtanArchetype = VALTAN_ARCHETYPE_ID;

	// 판단 1. 발탄 전용 타깃은 고정된 원형 ID로 해석된다. 다른 종류는 미리보기 몸체나 실제 객체의 모델 태그로 원형을 찾아 서로 다른 소유자의 바인딩을 공유하지 않게 한다.
	if (Client::EFFECT_V2_TARGET_KIND::VALTAN == Target.eKind)
	{
		return &ValtanArchetype;
	}

	if (Client::EFFECT_V2_TARGET_KIND::PREVIEW_BODY == Target.eKind)
	{
		return Target.strArchetypeId.empty() ? nullptr : &Target.strArchetypeId;
	}

	if (Client::EFFECT_V2_TARGET_KIND::ACTOR != Target.eKind)
	{
		return nullptr;
	}

	if (!Target.strArchetypeId.empty())
	{
		return &Target.strArchetypeId;
	}

	const shared_ptr<Engine::CGameObject> pOwner = Target.pOwner.lock();

	if (nullptr == pOwner)
	{
		return nullptr;
	}

	if (!g_bModelTagMapBuilt)
	{
		g_bModelTagMapBuilt = true;

		for (const Client::NPC_ACTOR_ENTRY& Entry : Client::CActorCatalog::Get_Npcs())
		{
			const wstring_t strTag = Client::CLoading_Npc::Get_ModelPrototypeTag(Entry.archetypeId);

			if (!strTag.empty() && !g_ModelTagToArchetype.contains(strTag))
			{
				g_ModelTagToArchetype.emplace(strTag, Entry.archetypeId);
			}
		}

		for (const Client::VEHICLE_ACTOR_ENTRY& Entry : Client::CActorCatalog::Get_Vehicles())
		{
			const wstring_t strTag = Client::CLoading_Vehicle::Get_ModelPrototypeTag(Entry.vehicleId);

			if (!g_ModelTagToArchetype.contains(strTag))
			{
				g_ModelTagToArchetype.emplace(strTag, Entry.archetypeId);
			}
		}
	}

	const auto Found =
		g_ModelTagToArchetype.find(std::static_pointer_cast<Client::CActorObject>(pOwner)->Get_ModelTag());

	return Found != g_ModelTagToArchetype.end() ? &Found->second : nullptr;
}

// 호출 위치 · Sync_Stage_Impl
// 대상 아키타입의 V2 이펙트 바인딩을 준비한다. 발탄은 게시 스냅샷과 리비전을 사용하고 다른 대상은 바인딩 파일을 읽어 성공·실패 상태를 기록한다.
const BINDING_SET& Ensure_Bindings(const string& strArchetypeId)
{
	if (strArchetypeId == VALTAN_ARCHETYPE_ID)
	{
		BINDING_SET& Set = g_BindingSets[strArchetypeId];
		Client::CEffectV2Catalog& Catalog = Client::CEffectV2Catalog::Get();

		shared_ptr<const Client::EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot = Catalog.Get_RuntimeSnapshot();

		if (nullptr == pSnapshot || !pSnapshot->Is_Ready())
		{
			/* A failed first read is cached until an explicit Load/Save invalidates
				   caches. Never rescan the authoring tree from every render tick. */
			if (Set.bLoaded)
			{
				return Set;
			}

			string strCatalogStatus;

			if (!Catalog.Reload_BossValtanRuntime(strCatalogStatus))
			{
				Set.bLoaded = true;
				Set.bFailed = true;
				Set.Bindings.clear();
				Report("bindings rejected for " + strArchetypeId + ": " + strCatalogStatus);
				return Set;
			}

			pSnapshot = Catalog.Get_RuntimeSnapshot();
		}

		if (nullptr != pSnapshot && pSnapshot->Is_Ready())
		{
			if (!Set.bLoaded || Set.iCatalogRevision != pSnapshot->Get_Revision())
			{
				Set.bLoaded = true;
				Set.bFailed = false;
				Set.iCatalogRevision = pSnapshot->Get_Revision();
				Set.Bindings = pSnapshot->Get_BossValtanBindings();
			}

			return Set;
		}
	}

	BINDING_SET& Set = g_BindingSets[strArchetypeId];

	if (Set.bLoaded)
	{
		return Set;
	}

	Set.bLoaded = true;
	error_code Error;
	const std::filesystem::path Path = Client::CEffectV2Document::Binding_Path(strArchetypeId);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (Path.empty() || !std::filesystem::is_regular_file(Path, Error))
	{
		return Set;
	}

	string strError;

	if (!Client::CEffectV2Document::Load_BindingsFile(strArchetypeId, Set.Bindings, strError))
	{
		Set.bFailed = true;
		Set.Bindings.clear();
		Report("bindings rejected for " + strArchetypeId + ": " + strError);
	}

	return Set;
}

// 호출 위치 · Spawn
// 반환할 Entry의 bLoaded에 true를 기록한다. bFailed에는 true를 대응시킨다.
const DOCUMENT_ENTRY& Ensure_Document(const string& strEffectId)
{
	DOCUMENT_ENTRY& Entry = g_Documents[strEffectId];

	if (Entry.bLoaded)
	{
		return Entry;
	}

	Entry.bLoaded = true;
	string strError;

	if (!Client::CEffectV2Document::Load_DocumentFile(strEffectId, Entry.Document, strError))
	{
		Entry.bFailed = true;
		Report("document rejected " + strEffectId + ": " + strError);
	}

	return Entry;
}

// 호출 위치 · Expand_Binding
// 반환할 Entry의 bLoaded에 true를 기록한다. bFailed에는 true를 대응시킨다.
const GROUP_ENTRY& Ensure_Group(const string& strGroupId)
{
	GROUP_ENTRY& Entry = g_Groups[strGroupId];

	if (Entry.bLoaded)
	{
		return Entry;
	}

	Entry.bLoaded = true;
	string strError;

	if (!Client::CEffectV2Document::Load_GroupFile(strGroupId, Entry.Group, strError))
	{
		Entry.bFailed = true;
		Report("group rejected " + strGroupId + ": " + strError);
	}

	return Entry;
}

// 대표 호출 위치 · Spawn
// g_bPrototypeRegistered 조건이 켜진 경우 true를 반환한다. true 값을 g_bPrototypeRegistered에 기록한다.
bool_t Ensure_Prototype(const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext)
{
	if (g_bPrototypeRegistered)
	{
		return true;
	}

	unique_ptr<Client::CEffectV2Object> pPrototype = Client::CEffectV2Object::Create(pDevice, pContext);

	if (nullptr == pPrototype)
	{
		Report("effect prototype creation failed.");
		return false;
	}

	(void)CGameInstance::Get().Add_Prototype(ETOUI(LEVEL::STATIC), EFFECT_PROTOTYPE_TAG, std::move(pPrototype));
	g_bPrototypeRegistered = true;

	return true;
}

// 대표 호출 위치 · Spawn (반환값을 ParentScale에 저장)
// 피벗 행렬의 세 축 벡터 길이를 각각 구해 발생별 배율을 얻는다.
float3_t Occurrence_PivotScale(const float4x4_t& Pivot)
{
	const matrix_t Matrix = XMLoadFloat4x4(&Pivot);

	return {
		XMVectorGetX(XMVector3Length(Matrix.r[0])),
		XMVectorGetX(XMVector3Length(Matrix.r[1])),
		XMVectorGetX(XMVector3Length(Matrix.r[2]))};
}

// 호출 위치 · CEffectV2Runtime::Rebuild_GroupPlacement
bool Valid_PlacementPivot(const float4x4_t& Pivot)
{
	// 판단 1. 피벗 행렬의 성분이 유한하고 마지막 동차 성분이 1에 가까운지 확인한다.
	for (size_t Row = 0u; Row < 4u; ++Row)
	{
		for (size_t Column = 0u; Column < 4u; ++Column)
		{
			if (!std::isfinite(Pivot.m[Row][Column]))
			{
				return false;
			}
		}
	}

	const float Determinant = XMVectorGetX(XMMatrixDeterminant(XMLoadFloat4x4(&Pivot)));

	return std::isfinite(Determinant) && Determinant != 0.f && std::fabs(Pivot._14) < .000001f &&
		   std::fabs(Pivot._24) < .000001f && std::fabs(Pivot._34) < .000001f && std::fabs(Pivot._44 - 1.f) < .000001f;
}

// 대표 호출 위치 · CEffectV2Runtime::Update_Group
// Child.fPitchDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
float4x4_t Child_Local(const Client::EFFECT_V2_GROUP_CHILD& Child)
{
	float4x4_t Local;

	XMStoreFloat4x4(
		&Local,
		XMMatrixScaling(Child.vScale.x, Child.vScale.y, Child.vScale.z) *
			XMMatrixRotationRollPitchYaw(
				XMConvertToRadians(Child.fPitchDegrees),
				XMConvertToRadians(Child.fYawDegrees),
				XMConvertToRadians(Child.fRollDegrees)) *
			XMMatrixTranslation(Child.vOffset.x, Child.vOffset.y, Child.vOffset.z));

	return Local;
}

// 대표 호출 위치 · Expand_Binding
// Local.vRotation.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
matrix_t Binding_Local(const Client::EFFECT_V2_BINDING& Binding)
{
	const Client::EFFECT_V2_LOCAL_TRANSFORM& Local = Binding.LocalTransform;

	return XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
		   XMMatrixRotationRollPitchYaw(
			   XMConvertToRadians(Local.vRotation.x),
			   XMConvertToRadians(Local.vRotation.y),
			   XMConvertToRadians(Local.vRotation.z)) *
		   XMMatrixTranslation(Local.vTranslation.x, Local.vTranslation.y, Local.vTranslation.z);
}

/* Lane time at which a child stops: its own duration, capped by the
	   group duration; < 0 when neither is set. */
// 대표 호출 위치 · Retarget_Pending
f32_t Child_StopSeconds(
	const Client::EFFECT_V2_GROUP& Group, const Client::EFFECT_V2_GROUP_CHILD& Child, const uint32_t iBindingStartMs)
{
	// 판단 1. iBindingStartMs + Group.iDurationMs를 밀리초에서 초로 변환해 시간 계산에 사용한다.
	const f32_t fGroupStop = Group.iDurationMs > 0u ? Ms_ToSeconds(iBindingStartMs + Group.iDurationMs) : -1.f;
	f32_t fStop = Child.iDurationMs > 0u ? Ms_ToSeconds(iBindingStartMs + Child.iStartMs + Child.iDurationMs) : -1.f;

	if (fGroupStop >= 0.f && (fStop < 0.f || fGroupStop < fStop))
	{
		fStop = fGroupStop;
	}

	return fStop;
}

// 대표 호출 위치 · CEffectV2Runtime::Play_Group
f32_t Occurrence_ChildStopSeconds(
	const Client::EFFECT_V2_GROUP& Group,
	const Client::EFFECT_V2_GROUP_CHILD& Child,
	const Client::EFFECT_V2_GROUP_PLAYBACK_DESC& Playback)
{
	if (Playback.fDurationSeconds < 0.f)
	{
		return Child_StopSeconds(Group, Child, 0u);
	}

	// 판단 1. Child.iStartMs + Child.iDurationMs를 밀리초에서 초로 변환해 시간 계산에 사용한다.
	f32_t fStop = Child.iDurationMs > 0u ? Ms_ToSeconds(Child.iStartMs + Child.iDurationMs) : -1.f;

	if (Playback.fDurationSeconds > 0.f)
	{
		const f32_t fOccurrenceStop = Playback.fDurationSeconds * Playback.fPlaybackRate;
		fStop = fStop < 0.f ? fOccurrenceStop : (std::min)(fStop, fOccurrenceStop);
	}

	return fStop;
}

// 호출 위치 · Retarget_Pending
f32_t Child_RelativeStopSeconds(const Client::EFFECT_V2_GROUP& Group, const Client::EFFECT_V2_GROUP_CHILD& Child)
{
	// 판단 1. Group.iDurationMs를 밀리초에서 초로 변환해 시간 계산에 사용한다.
	const f32_t fGroupStop = Group.iDurationMs > 0u ? Ms_ToSeconds(Group.iDurationMs) : -1.f;
	f32_t fStop = Child.iDurationMs > 0u ? Ms_ToSeconds(Child.iStartMs + Child.iDurationMs) : -1.f;

	if (fGroupStop >= 0.f && (fStop < 0.f || fGroupStop < fStop))
	{
		fStop = fGroupStop;
	}

	return fStop;
}

// 대표 호출 위치 · Expand_Group (iBindingStartMs에 Binding.iStartMs 전달)
// Pending.iClockStartMs에 iBindingStartMs 값을 기록한다. Child.iStartMs 값을 Pending.iChildStartMs에 대응시켜 기록한다.
void Retarget_Pending(
	PENDING_SPAWN& Pending,
	const Client::EFFECT_V2_GROUP& Group,
	const size_t iChildIndex,
	const uint32_t iBindingStartMs)
{
	const Client::EFFECT_V2_GROUP_CHILD& Child = Group.Children[iChildIndex];
	Pending.iClockStartMs = iBindingStartMs;
	Pending.iChildStartMs = Child.iStartMs;
	Pending.strDiagnosticGroupId = Group.strGroupId;
	Pending.Binding.strGroupId.clear();
	Pending.Binding.strEffectId = Child.strEffectId;
	Pending.Binding.iStartMs = iBindingStartMs + Child.iStartMs;

	const float4x4_t ChildLocal = Child_Local(Child);

	XMStoreFloat4x4(&Pending.Local, XMLoadFloat4x4(&ChildLocal) * Binding_Local(Pending.Binding));
	Pending.eStop = Child.eStop;
	Pending.fStopSeconds = Child_StopSeconds(Group, Child, iBindingStartMs);
	Pending.fRelativeStopSeconds = Child_RelativeStopSeconds(Group, Child);
	Pending.iChildIndex = iChildIndex;
	Pending.vScale = Child.vScale;
}

/* One pending row per child, in child order, so a row's iChildIndex
	   stays valid while the tool edits the same group in place. */
// 대표 호출 위치 · CEffectV2Runtime::Play_Group (Out에 Lane.Pending 전달)
// Pending 항목을 Out 끝에 추가해 수집한 순서를 보존한다.
void Expand_Group(
	const Client::EFFECT_V2_GROUP& Group, const Client::EFFECT_V2_BINDING& Binding, vector<PENDING_SPAWN>& Out)
{
	for (size_t iChild = 0u; iChild < Group.Children.size(); ++iChild)
	{
		PENDING_SPAWN Pending;
		Pending.Binding = Binding;
		Retarget_Pending(Pending, Group, iChild, Binding.iStartMs);
		Out.push_back(std::move(Pending));
	}
}

/* A document binding becomes one pending row; a group binding becomes
	   one row per child with the binding's own start added and the group
	   duration capping every child stop. A rejected group adds nothing. */
// 대표 호출 위치 · CEffectV2Runtime::Notify_Clip
// Pending 항목을 Out 끝에 추가해 수집한 순서를 보존한다.
void Expand_Binding(
	const Client::EFFECT_V2_BINDING& Binding,
	vector<PENDING_SPAWN>& Out,
	const Client::EFFECT_V2_CATALOG_SNAPSHOT* const pSnapshot = nullptr)
{
	if (Binding.strGroupId.empty())
	{
		PENDING_SPAWN Pending;
		Pending.Binding = Binding;
		Pending.iClockStartMs = Binding.iStartMs;
		XMStoreFloat4x4(&Pending.Local, Binding_Local(Binding));
		Out.push_back(std::move(Pending));
		return;
	}

	// 판단 1. pSnapshot의 참조를 얻은 경우에만 멤버 Find_Group에 접근한다.
	if (nullptr != pSnapshot)
	{
		const Client::EFFECT_V2_GROUP* const pGroup = pSnapshot->Find_Group(Binding.strGroupId);

		if (nullptr == pGroup)
		{
			Report("authoring group missing: " + Binding.strGroupId);
			return;
		}

		Expand_Group(*pGroup, Binding, Out);
		return;
	}

	const GROUP_ENTRY& Entry = Ensure_Group(Binding.strGroupId);

	if (!Entry.bFailed)
	{
		Expand_Group(Entry.Group, Binding, Out);
	}
}

/* Child scale rides on top of the document: the scale track is
	   multiplied per axis, particle sprite sizes by the X component. */
// 대표 호출 위치 · Spawn
// 그룹 자식에 적용할 배율을 원본 문서의 V2 객체 매개변수와 결합한다.
void Apply_ChildScale(
	Client::CEffectV2Object& Object, const Client::EFFECT_V2_DOCUMENT& Document, const float3_t& vScale)
{
	const Client::CEffectV2Object::PARAMS& Source = Document.Desc.Params;
	Client::CEffectV2Object::PARAMS& Params = Object.Params();
	Params.Scale.vStart = {
		Source.Scale.vStart.x * vScale.x,
		Source.Scale.vStart.y * vScale.y,
		Source.Scale.vStart.z * vScale.z};
	Params.Scale.vEnd = {
		Source.Scale.vEnd.x * vScale.x,
		Source.Scale.vEnd.y * vScale.y,
		Source.Scale.vEnd.z * vScale.z};
	Params.Particle.vSizeStart = {Source.Particle.vSizeStart.x * vScale.x, Source.Particle.vSizeStart.y * vScale.x};
	Params.Particle.vSizeEnd = {Source.Particle.vSizeEnd.x * vScale.x, Source.Particle.vSizeEnd.y * vScale.x};
}

// 대표 호출 위치 · Spawn
// 부모 재생에 피벗 샘플러가 있을 때만 자식용 표본화 함수를 만든다. 없으면 빈 콜백을 반환한다.
Client::CEffectV2Object::PIVOT_SAMPLER Child_PivotSampler(
	const PENDING_SPAWN& Pending, const Client::EFFECT_V2_GROUP_PLAYBACK_DESC& Playback)
{
	if (!Playback.PivotSampler && !Playback.PivotHistory)
	{
		return {};
	}

	return [Sampler = Playback.PivotSampler,
			History = Playback.PivotHistory,
			Local = Pending.Local,
			Start = Ms_ToSeconds(Pending.Binding.iStartMs),
			Rate = Playback.fPlaybackRate](const f32_t Elapsed, float4x4_t& OutPivot, string& Error)
	{
		float4x4_t Root;
		const f32_t fSeconds = Start + Elapsed * Rate;

		if (!(History ? History->Sample(fSeconds, Root, Error) : Sampler(fSeconds, Root, Error)))
		{
			return false;
		}

		XMStoreFloat4x4(&OutPivot, XMLoadFloat4x4(&Local) * XMLoadFloat4x4(&Root));
		return true;
	};
}

// 대표 호출 위치 · Spawn_OnTarget
// pPlayback의 bExternalClock·fDissolveOutEnd·fDissolveOutStart 값을 입력으로 사용한다.
void Spawn(
	PENDING_SPAWN& Pending,
	const float4x4_t& Pivot,
	const Client::EFFECT_V2_TARGET& FollowTarget,
	const bool_t bStageBound,
	vector<SPAWNED_EFFECT>& Spawned,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const Client::EFFECT_V2_CATALOG_SNAPSHOT* const pSnapshot = nullptr,
	string* const pOutFailure = nullptr,
	const f32_t fPlaybackRate = 1.f,
	const f32_t fInitialElapsedSeconds = 0.f,
	const Client::EFFECT_V2_GROUP_PLAYBACK_DESC* const pPlayback = nullptr)
{
	const Client::EFFECT_SLOW_SCOPE_DIAGNOSTIC slowDiagnostic{
		"V2.spawn.slow",
		Pending.Binding.strEffectId,
		Pending.strDiagnosticGroupId};
	const auto Reject = [pOutFailure](const string& strFailure)
	{
		Report(strFailure);

		if (nullptr != pOutFailure && pOutFailure->empty())
		{
			*pOutFailure = strFailure;
		}
	};
	const Client::EFFECT_V2_DOCUMENT* pDocument = nullptr;

	// 판단 1. pSnapshot의 참조를 얻은 경우에만 멤버 Find_Document에 접근한다.
	if (nullptr != pSnapshot)
	{
		pDocument = pSnapshot->Find_Document(Pending.Binding.strEffectId);

		if (nullptr == pDocument)
		{
			Reject("authoring document missing: " + Pending.Binding.strEffectId);
			return;
		}
	}
	else
	{
		const DOCUMENT_ENTRY& Entry = Ensure_Document(Pending.Binding.strEffectId);

		if (!Entry.bFailed)
		{
			pDocument = &Entry.Document;
		}
		else if (nullptr != pOutFailure)
		{
			*pOutFailure = "Product document unavailable: " + Pending.Binding.strEffectId;
		}
	}

	// 판단 2. pDocument의 멤버 Desc에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pDocument)
	{
		return;
	}

	if (!Ensure_Prototype(pDevice, pContext))
	{
		if (nullptr != pOutFailure)
		{
			*pOutFailure = g_strLastError.empty() ? "Effect V2 prototype creation failed." : g_strLastError;
		}

		return;
	}

	CGameInstance& GameInstance = CGameInstance::Get();

	Client::CEffectV2Object::DESC Desc = pDocument->Desc;
	Desc.strDiagnosticEffectId = Pending.Binding.strEffectId;
	Desc.strDiagnosticGroupId = Pending.strDiagnosticGroupId;
	XMStoreFloat4x4(&Desc.PivotWorld, XMLoadFloat4x4(&Pending.Local) * XMLoadFloat4x4(&Pivot));
	shared_ptr<CGameObject> pGameObject;

	if (FAILED(GameInstance.Add_GameObject_to_Layer(
			ETOUI(LEVEL::STATIC),
			EFFECT_PROTOTYPE_TAG,
			GameInstance.Get_CurrentLevelID(),
			EFFECT_LAYER_TAG,
			&Desc,
			&pGameObject)))
	{
		Reject("spawn failed for " + Pending.Binding.strEffectId + ": " + Client::CEffectV2Object::Last_Error());
		return;
	}

	const shared_ptr<Client::CEffectV2Object> pObject = std::dynamic_pointer_cast<Client::CEffectV2Object>(pGameObject);

	if (nullptr == pObject)
	{
		if (nullptr != pGameObject)
		{
			GameInstance.Remove_GameObject_from_Layer(GameInstance.Get_CurrentLevelID(), EFFECT_LAYER_TAG, pGameObject);
		}

		Reject("spawned object has the wrong Effect V2 type: " + Pending.Binding.strEffectId);
		return;
	}

	for (uint32_t iPart = 0u; iPart < pDocument->Parts.size() && iPart < pObject->Part_Count(); ++iPart)
	{
		pObject->Part_Visible(iPart) = pDocument->Parts[iPart].bVisible;

		if (!pDocument->Parts[iPart].strBaseAssetId.empty())
		{
			(void)pObject->Set_PartBase(iPart, pDocument->Parts[iPart].strBaseAssetId);
		}
	}

	if (!pDocument->strAnimationClip.empty())
	{
		for (uint32_t iClip = 0u; iClip < pObject->Animation_Count(); ++iClip)
		{
			const char_t* pName = pObject->Animation_Name(iClip);

			if (nullptr != pName && pDocument->strAnimationClip == pName)
			{
				pObject->Params().iAnimationIndex = iClip;
				break;
			}
		}
	}

	if (Pending.Binding.bFollowBone && FollowTarget.Is_Valid())
	{
		pObject->Set_FollowTarget(FollowTarget, Pending.Binding.strBone, Pending.Binding.eRotation);
		pObject->Set_FollowLocal(Pending.Local);
	}

	if (NO_CHILD != Pending.iChildIndex)
	{
		Apply_ChildScale(*pObject, *pDocument, Pending.vScale);
	}

	pObject->Params().fPlayRate *= fPlaybackRate;

	if (nullptr != pPlayback)
	{
		CEffectV2Object::PARAMS& Params = pObject->Params();

		if (pPlayback->fDurationSeconds > 0.f)
		{
			const f32_t fChildWallDuration =
				(Pending.fStopSeconds - Ms_ToSeconds(Pending.Binding.iStartMs)) / fPlaybackRate;

			Params.fLifetime = fChildWallDuration * Params.fPlayRate;
			Params.bLoop = false;
		}
		else if (0.f == pPlayback->fDurationSeconds)
		{
			Params.bLoop = true;
		}

		const f32_t fWallLifetime = pPlayback->fEnvelopeDurationSeconds > 0.f ? pPlayback->fEnvelopeDurationSeconds
																			  : Params.fLifetime / Params.fPlayRate;

		if (pPlayback->fEnvelopeDurationSeconds > 0.f)
		{
			pObject->Set_OccurrenceFadeClock(
				(pPlayback->fEnvelopeSourceStartSeconds - Ms_ToSeconds(Pending.Binding.iStartMs)) / fPlaybackRate,
				pPlayback->fEnvelopeDurationSeconds,
				pPlayback->fFadeInSeconds >= 0.f,
				pPlayback->fFadeOutSeconds >= 0.f);
		}

		if (fWallLifetime > 0.f)
		{
			if (pPlayback->fFadeInSeconds >= 0.f)
			{
				Params.fAlphaInEnd = (std::min)(1.f, pPlayback->fFadeInSeconds / fWallLifetime);
				Params.fDissolveInEnd = Params.fAlphaInEnd;
			}

			if (pPlayback->fFadeOutSeconds >= 0.f)
			{
				Params.fAlphaOutStart = (std::max)(0.f, 1.f - pPlayback->fFadeOutSeconds / fWallLifetime);
			}
		}

		if (pPlayback->fDissolveOutStart >= 0.f)
		{
			pObject->Set_DissolveOutRange(pPlayback->fDissolveOutStart, pPlayback->fDissolveOutEnd);
		}
	}

	float3_t OccurrenceScale = Pending.Binding.LocalTransform.vScale;

	if (pPlayback)
	{
		pObject->Set_PivotSampler(Child_PivotSampler(Pending, *pPlayback));

		const float3_t ParentScale = Occurrence_PivotScale(Pivot);
		OccurrenceScale.x *= ParentScale.x;
		OccurrenceScale.y *= ParentScale.y;
		OccurrenceScale.z *= ParentScale.z;
	}

	/* Billboard and particle drawing replace the pivot basis. Preserve the
		   binding size there too; child size remains owned by its existing Params. */
	pObject->Set_OccurrenceScale(OccurrenceScale);

	const f32_t StopAge = Pending.fStopSeconds >= 0.f
							  ? (Pending.fStopSeconds - Ms_ToSeconds(Pending.Binding.iStartMs)) / fPlaybackRate
							  : -1.f;
	const bool_t DrainAtStart = StopAge >= 0.f && fInitialElapsedSeconds >= StopAge &&
								Pending.eStop == Client::EFFECT_V2_CHILD_STOP::DEACTIVATE;

	/* Fresh automatic lanes retain the clone's spawn-frame guard. External
		   clocks are paused against layer Update and may prime birth zero now. */
	if (fInitialElapsedSeconds > 0.f || (pPlayback && pPlayback->bExternalClock))
	{
		pObject->Seek_ElapsedSeconds(DrainAtStart ? StopAge : fInitialElapsedSeconds);
	}

	if (DrainAtStart)
	{
		pObject->Stop_Emission();
		(void)pObject->Sample_ElapsedSeconds(fInitialElapsedSeconds);
	}

	if (pObject->Has_PivotSampleFailure())
	{
		Reject(Pending.Binding.strEffectId + ": " + pObject->Status());
		pObject->Finish();
	}

	if (pPlayback && pPlayback->bExternalClock)
	{
		pObject->Set_PlaybackPaused(true);
	}

	SPAWNED_EFFECT Effect;
	Effect.bStopApplied = DrainAtStart;
	Effect.pObject = pObject;
	Effect.bStopWithClip = Pending.Binding.bStopWithClip;
	Effect.bStageBound = bStageBound;
	Effect.fStopSeconds = Pending.fStopSeconds;
	Effect.eStop = Pending.eStop;
	Effect.iChildIndex = Pending.iChildIndex;
	Spawned.push_back(std::move(Effect));
}

// 대표 호출 위치 · CEffectV2Runtime::Tick
// 입력 Pending와 Pivot, State.Target를 Spawn에 전달한다.
void Spawn_OnTarget(
	TARGET_STATE& State,
	PENDING_SPAWN& Pending,
	const Client::EFFECT_V2_TARGET_VIEW& View,
	const bool_t bStageBound,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const f32_t fPlaybackRate = 1.f,
	const f32_t fInitialElapsedSeconds = 0.f)
{
	float4x4_t Pivot;

	if (!Client::CEffectV2Object::Resolve_TargetPivot(View, Pending.Binding.strBone, Pending.Binding.eRotation, Pivot))
	{
		Report("pivot bone not found: " + Pending.Binding.strBone + " for " + Pending.Binding.strEffectId);
		return;
	}

	Spawn(
		Pending,
		Pivot,
		State.Target,
		bStageBound,
		State.Spawned,
		pDevice,
		pContext,
		State.pAuthoringSnapshot.get(),
		nullptr,
		fPlaybackRate,
		fInitialElapsedSeconds);
}

/* Applies each child's stop once when the lane clock passes it. With
	   bFilterLane the clip lane only stops clip-bound effects and the stage
	   lane only stage-bound ones; free groups pass false. */
// 대표 호출 위치 · Advance_FreeGroupLanes (fLaneSeconds에 Group.fSeconds 전달)
// 지정한 레인의 자식 이펙트가 정지 시각에 도달하면 방출을 끄거나 재생을 종료한다. bStopApplied로 같은 정지를 두 번 적용하지 않는다.
void Apply_ChildStops(
	vector<SPAWNED_EFFECT>& Spawned, const f32_t fLaneSeconds, const bool_t bStageLane, const bool_t bFilterLane)
{
	for (SPAWNED_EFFECT& Effect : Spawned)
	{
		if (Effect.bStopApplied || Effect.fStopSeconds < 0.f || fLaneSeconds < Effect.fStopSeconds)
		{
			continue;
		}

		if (bFilterLane && Effect.bStageBound != bStageLane)
		{
			continue;
		}

		Effect.bStopApplied = true;

		const shared_ptr<Client::CEffectV2Object> pObject = Effect.pObject.lock();

		// 판단 1. pObject의 멤버 Stop_Emission에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pObject)
		{
			continue;
		}

		// 판단 2. Client::EFFECT_V2_CHILD_STOP::DEACTIVATE 상태에 들어온 경우의 동작은 Stop_Emission 호출로 처리한다.
		if (Client::EFFECT_V2_CHILD_STOP::DEACTIVATE == Effect.eStop)
		{
			pObject->Stop_Emission();
		}
		else
		{
			pObject->Finish();
		}
	}
}

/* bStopClipBound finishes stopWithClip effects of the clip lane,
	   bStopStageBound those of the stage lane; both lanes always drop what has
	   finished on its own. */
// 대표 호출 위치 · Sync_Stage_Impl (Spawned에 State.StageTails 전달)
// 생성 이펙트 목록을 순회해 수명이 끝난 객체는 해당 레이어에서 제거하고 만료된 약한 참조와 종료된 항목을 목록에서 지운다.
void Prune_List(vector<SPAWNED_EFFECT>& Spawned, const bool_t bStopClipBound, const bool_t bStopStageBound)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	// 판단 1. Spawned에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 Iterator에 이어 받는다.
	for (auto Iterator = Spawned.begin(); Iterator != Spawned.end();)
	{
		const shared_ptr<Client::CEffectV2Object> pObject = Iterator->pObject.lock();
		const bool_t bStopLane = Iterator->bStageBound ? bStopStageBound : bStopClipBound;

		if (nullptr != pObject && bStopLane && Iterator->bStopWithClip)
		{
			pObject->Finish();
		}

		if (nullptr == pObject || pObject->Is_Finished())
		{
			if (nullptr != pObject)
			{
				GameInstance.Remove_GameObject_from_Layer(GameInstance.Get_CurrentLevelID(), EFFECT_LAYER_TAG, pObject);
			}

			Iterator = Spawned.erase(Iterator);
			continue;
		}

		++Iterator;
	}
}

// 대표 호출 위치 · CEffectV2Runtime::Tick
// 생성한 이펙트 목록에서 클립·단계 종료에 묶인 항목을 전달된 중지 정책에 맞춰 정리한다.
void Prune_Spawned(TARGET_STATE& State, const bool_t bStopClipBound, const bool_t bStopStageBound = false)
{
	Prune_List(State.Spawned, bStopClipBound, bStopStageBound);
}

// 대표 호출 위치 · Reset_StageLane (Spawned에 State.StageTails 전달)
// 목록에 남은 이펙트 객체의 유효한 참조를 얻어 각각 정지시킨다.
void Kill_List(vector<SPAWNED_EFFECT>& Spawned)
{
	for (SPAWNED_EFFECT& Effect : Spawned)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<Client::CEffectV2Object> pObject = Effect.pObject.lock())
		{
			pObject->Finish();
		}
	}

	Prune_List(Spawned, false, false);
}

// 호출 위치 · Sync_Stage_Impl
// 단계에 묶인 이펙트를 정리하고 다음 단계까지 이어져야 하는 꼬리 표현을 구분한다.
void Retire_StageLane(TARGET_STATE& State)
{
	Prune_Spawned(State, false, true);

	// 판단 1. State.Spawned에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = State.Spawned.begin(); it != State.Spawned.end();)
	{
		if (!it->bStageBound)
		{
			++it;
			continue;
		}

		// 판단 1-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto object = it->pObject.lock();
			object && it->fPreviewBirthSeconds < 0.f && !it->bStopApplied && it->fStopSeconds >= 0.f)
		{
			const f32_t remaining = (std::max)(0.f, it->fStopSeconds - (std::max)(0.f, State.fStageLastSeconds));
			it->fStopSeconds = object->Elapsed_Seconds() + remaining;
		}

		State.StageTails.push_back(std::move(*it));
		it = State.Spawned.erase(it);
	}
}

// 호출 위치 · CEffectV2Runtime::Advance_ProductGroups
// 단계 종료 뒤 남은 자식 이펙트의 실제 경과 시간을 확인해 정지 동작을 적용한 다음 종료된 항목을 제거한다.
void Advance_StageTails(TARGET_STATE& State)
{
	for (auto& effect : State.StageTails)
	{
		const auto object = effect.pObject.lock();

		// 판단 1. object의 멤버 Stop_Emission에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!object || effect.fPreviewBirthSeconds >= 0.f || effect.bStopApplied || effect.fStopSeconds < 0.f ||
			object->Elapsed_Seconds() < effect.fStopSeconds)
		{
			continue;
		}

		effect.bStopApplied = true;

		// 판단 2. Client::EFFECT_V2_CHILD_STOP::DEACTIVATE 상태에 들어온 경우의 동작은 Stop_Emission 호출로 처리한다.
		if (effect.eStop == Client::EFFECT_V2_CHILD_STOP::DEACTIVATE)
		{
			object->Stop_Emission();
		}
		else
		{
			object->Finish();
		}
	}

	Prune_List(State.StageTails, false, false);
}

// 호출 위치 · Sync_Stage_Impl (Effects에 State.StageTails 전달)
// object->Set_PlaybackPaused에 true를 인자로 전달한다.
void Sample_PreviewStageEffects(vector<SPAWNED_EFFECT>& Effects, const f32_t fTimelineSeconds)
{
	for (auto& effect : Effects)
	{
		if (effect.fPreviewBirthSeconds < 0.f)
		{
			continue;
		}

		const auto object = effect.pObject.lock();

		// 판단 1. object의 멤버 Set_PlaybackPaused에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!object)
		{
			continue;
		}

		// Sampling alone temporarily unpauses internally. Layer Update must stay held.
		object->Set_PlaybackPaused(true);

		if (!effect.bStopApplied && effect.fPreviewStopSeconds >= 0.f && fTimelineSeconds >= effect.fPreviewStopSeconds)
		{
			// 판단 2. Client::EFFECT_V2_CHILD_STOP::DEACTIVATE 상태에 들어온 경우의 동작은 Sample_ElapsedSeconds 호출로 처리한다.
			if (effect.eStop == Client::EFFECT_V2_CHILD_STOP::DEACTIVATE)
			{
				(void)object->Sample_ElapsedSeconds(
					(std::max)(0.f, effect.fPreviewStopSeconds - effect.fPreviewBirthSeconds));
				object->Stop_Emission();
			}
			else
			{
				object->Finish();
			}

			effect.bStopApplied = true;
		}

		if (!object->Is_Finished() &&
			!object->Sample_ElapsedSeconds((std::max)(0.f, fTimelineSeconds - effect.fPreviewBirthSeconds)))
		{
			Report(object->Status());
			object->Finish();
		}
	}
}

// 대표 호출 위치 · CEffectV2Runtime::Tick (State에 Iterator->second 전달)
// 재생 중인 V2 이펙트를 중지하고 상태가 추적하던 생성 객체를 레이어에서 제거한 뒤 목록을 비운다.
void Remove_AllSpawned(TARGET_STATE& State)
{
	Kill_List(State.StageTails);
	CGameInstance& GameInstance = CGameInstance::Get();

	for (SPAWNED_EFFECT& Spawned : State.Spawned)
	{
		if (const shared_ptr<Client::CEffectV2Object> pObject = Spawned.pObject.lock())
		{
			GameInstance.Remove_GameObject_from_Layer(GameInstance.Get_CurrentLevelID(), EFFECT_LAYER_TAG, pObject);
		}
	}

	State.Spawned.clear();
}

// 호출 위치 · Sync_Stage_Impl
// 이전 단계 꼬리와 진행 중인 단계 이펙트를 정리해 다음 재생이 빈 단계 상태에서 시작하게 한다.
void Reset_StageLane(TARGET_STATE& State)
{
	Kill_List(State.StageTails);

	for (SPAWNED_EFFECT& Effect : State.Spawned)
	{
		if (!Effect.bStageBound)
		{
			continue;
		}

		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<Client::CEffectV2Object> pObject = Effect.pObject.lock())
		{
			pObject->Finish();
		}
	}

	Prune_List(State.Spawned, false, false);
}

// EffectV2_Runtime.cpp의 Resolve_StageSpawnClock에서 fPlaybackRate·fStartSeconds 필드에 값을 기록한다.
// EffectV2_Runtime.cpp의 Sync_Stage_Impl에서 fStartSeconds·fStopSeconds 값을 읽는다.
struct STAGE_SPAWN_CLOCK final
{
	f32_t fStartSeconds = 0.f;
	f32_t fStopSeconds = -1.f;
	f32_t fPlaybackRate = 1.f;
};

// 대표 호출 위치 · Resolve_StageSpawnClock
// 지정한 클립 발생에 대응하는 시계 항목을 찾아 반환한다. 일치하는 시계가 없으면 nullptr다.
const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK* Find_OccurrenceClock(
	const span<const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> Clocks, const string_view strClipOccurrenceId)
{
	const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK* pFound = nullptr;

	// 판단 1. 조건을 만족한 시점의 반환값은 nullptr이다. 끝까지 순회한 뒤의 반환값은 pFound이다.
	for (const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK& Clock : Clocks)
	{
		// 판단 1-1. 이번 순회가 찾는 배치 ID는 strClipOccurrenceId다. Clock.strClipOccurrenceId가 다른 항목에는 같은 처리를 적용하지
		// 않는다.
		if (Clock.strClipOccurrenceId != strClipOccurrenceId)
		{
			continue;
		}

		if (nullptr != pFound)
		{
			return nullptr;
		}

		pFound = &Clock;
	}

	return pFound;
}

// 대표 호출 위치 · Sync_Stage_Impl
// pClock가 null인 경우 false를 반환한다. 입력 Clocks와 Pending.Binding.strClipOccurrenceId를 Find_OccurrenceClock에 전달한다.
bool_t Resolve_StageSpawnClock(
	const PENDING_SPAWN& Pending,
	const span<const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> Clocks,
	const uint64_t iLoopEpoch,
	STAGE_SPAWN_CLOCK& Out,
	string& strOutError)
{
	Out = {};
	strOutError.clear();

	if (Client::EFFECT_V2_CLOCK_BASIS::STAGE == Pending.Binding.eClockBasis)
	{
		if (0u != iLoopEpoch)
		{
			strOutError = "a Stage-clock binding cannot repeat by clip epoch";
			return false;
		}

		const double fBindingStart = static_cast<double>(Pending.iClockStartMs) * 0.001;
		Out.fStartSeconds = static_cast<f32_t>(fBindingStart + static_cast<double>(Pending.iChildStartMs) * 0.001);

		if (Pending.fRelativeStopSeconds >= 0.f)
		{
			Out.fStopSeconds = static_cast<f32_t>(fBindingStart + static_cast<double>(Pending.fRelativeStopSeconds));
		}

		return std::isfinite(Out.fStartSeconds) && (Out.fStopSeconds < 0.f || std::isfinite(Out.fStopSeconds));
	}

	const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK* const pClock =
		Find_OccurrenceClock(Clocks, Pending.Binding.strClipOccurrenceId);

	// 판단 1. pClock의 멤버 fStageWallStartSeconds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pClock)
	{
		strOutError = "clipOccurrenceId does not resolve exactly once: " + Pending.Binding.strClipOccurrenceId;
		return false;
	}

	// 판단 2. pClock->fStageWallStartSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 2-1. 클립 발생 시계에는 스테이지 시작 시각과 원본 범위·한 루프의 실제 길이·재생률이 필요하다.
	// 잘못된 값은 해당 클립 발생 ID로 알려 큐 예약을 막는다.
	if (!std::isfinite(pClock->fStageWallStartSeconds) || pClock->fStageWallStartSeconds < 0.f ||
		!std::isfinite(pClock->fSourceStartSeconds) || pClock->fSourceStartSeconds < 0.f ||
		!std::isfinite(pClock->fSourceDurationSeconds) || pClock->fSourceDurationSeconds <= 0.f ||
		!std::isfinite(pClock->fLoopWallDurationSeconds) || pClock->fLoopWallDurationSeconds <= 0.f ||
		!std::isfinite(pClock->fPlaybackRate) || pClock->fPlaybackRate <= 0.f)
	{
		strOutError = "clip occurrence clock is invalid: " + Pending.Binding.strClipOccurrenceId;
		return false;
	}

	if (Client::EFFECT_V2_REPEAT_POLICY::EACH_LOOP == Pending.Binding.eRepeatPolicy && !pClock->bLoop)
	{
		strOutError = "EACH_LOOP requires a looping clip occurrence: " + Pending.Binding.strClipOccurrenceId;
		return false;
	}

	if (!pClock->bLoop && 0u != iLoopEpoch)
	{
		strOutError = "a non-looping clip occurrence has only epoch zero: " + Pending.Binding.strClipOccurrenceId;
		return false;
	}

	constexpr double EpsilonSeconds = 0.000001;
	const double fCueSourceSeconds = static_cast<double>(Pending.iClockStartMs) * 0.001;
	const double fSourceBegin = pClock->fSourceStartSeconds;
	const double fSourceEnd = fSourceBegin + pClock->fSourceDurationSeconds;

	if (fCueSourceSeconds + EpsilonSeconds < fSourceBegin || fCueSourceSeconds + EpsilonSeconds >= fSourceEnd)
	{
		strOutError = "binding startMs is outside its clip source window: " + Pending.Binding.strBindingId;
		return false;
	}

	const double fPlaybackRate = pClock->fPlaybackRate;
	const double fEpochWallStart =
		static_cast<double>(pClock->fStageWallStartSeconds) +
		static_cast<double>(iLoopEpoch) * static_cast<double>(pClock->fLoopWallDurationSeconds);
	const double fBindingWallStart = fEpochWallStart + (fCueSourceSeconds - fSourceBegin) / fPlaybackRate;
	const double fChildWallStart =
		fBindingWallStart + static_cast<double>(Pending.iChildStartMs) * 0.001 / fPlaybackRate;

	if (!std::isfinite(fChildWallStart) || fChildWallStart > static_cast<double>((numeric_limits<f32_t>::max)()))
	{
		strOutError = "binding occurrence wall clock overflowed: " + Pending.Binding.strBindingId;
		return false;
	}

	Out.fStartSeconds = static_cast<f32_t>(fChildWallStart);
	Out.fPlaybackRate = pClock->fPlaybackRate;

	if (Pending.fRelativeStopSeconds >= 0.f)
	{
		Out.fStopSeconds =
			static_cast<f32_t>(fBindingWallStart + static_cast<double>(Pending.fRelativeStopSeconds) / fPlaybackRate);
	}

	if (Client::EFFECT_V2_STOP_POLICY::CLIP_OCCURRENCE_END == Pending.Binding.eStopPolicy)
	{
		const f32_t fOccurrenceEnd = static_cast<f32_t>(fEpochWallStart + pClock->fLoopWallDurationSeconds);

		if (Out.fStopSeconds < 0.f || fOccurrenceEnd < Out.fStopSeconds)
		{
			Out.fStopSeconds = fOccurrenceEnd;
		}
	}

	return Out.fStopSeconds < 0.f || std::isfinite(Out.fStopSeconds);
}

// 호출 위치 · Sync_Stage_Impl
// Client::EFFECT_V2_REPEAT_POLICY::EACH_LOOP 값이 Pending.Binding.eRepeatPolicy와 다른 경우 true를 반환한다. 0u 값을 인자 iOutEpoch에 기록한다. 입력 Pending와 Clocks, 0u를 Resolve_StageSpawnClock에 전달한다.
bool_t Resolve_LastDueLoopEpoch(
	const PENDING_SPAWN& Pending,
	const span<const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> Clocks,
	const f32_t fAgeSeconds,
	uint64_t& iOutEpoch,
	string& strOutError)
{
	iOutEpoch = 0u;
	STAGE_SPAWN_CLOCK First;

	// 판단 1. Find_OccurrenceClock도 Clocks를 사용하므로 먼저 Resolve_StageSpawnClock의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Resolve_StageSpawnClock(Pending, Clocks, 0u, First, strOutError))
	{
		return false;
	}

	if (fAgeSeconds + 0.00001f < First.fStartSeconds)
	{
		return true;
	}

	if (Client::EFFECT_V2_REPEAT_POLICY::EACH_LOOP != Pending.Binding.eRepeatPolicy)
	{
		return true;
	}

	const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK* const pClock =
		Find_OccurrenceClock(Clocks, Pending.Binding.strClipOccurrenceId);

	// 판단 2. pClock의 멤버 fLoopWallDurationSeconds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pClock)
	{
		strOutError = "clipOccurrenceId does not resolve exactly once: " + Pending.Binding.strClipOccurrenceId;
		return false;
	}

	const double fEpoch = std::floor(
		(static_cast<double>(fAgeSeconds) + 0.00001 - static_cast<double>(First.fStartSeconds)) /
		static_cast<double>(pClock->fLoopWallDurationSeconds));

	// 판단 3. fEpoch가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fEpoch) || fEpoch < 0.0 || fEpoch >= static_cast<double>((numeric_limits<uint64_t>::max)()))
	{
		strOutError = "binding loop epoch overflowed: " + Pending.Binding.strBindingId;
		return false;
	}

	iOutEpoch = static_cast<uint64_t>(fEpoch);

	return true;
}

// 대표 호출 위치 · CEffectV2Runtime::Sync_Stage
// Found 값이 g_TargetStates.end()와 같은 경우 그리고 strActionId가 비어 있는 경우 이 단계에서 반환한다.
void Sync_Stage_Impl(
	const Client::EFFECT_V2_TARGET& Target,
	const char_t* const pActionId,
	const f32_t fAgeSeconds,
	const span<const Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> ClipOccurrences,
	shared_ptr<const Client::EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const f32_t fPreviewTimeSeconds = -1.f)
{
	if (!Target.Is_Valid() || g_IgnoredTargets.contains(Target.pKey))
	{
		return;
	}

	const string strActionId = nullptr != pActionId ? pActionId : "";
	const auto Found = g_TargetStates.find(Target.pKey);

	if (Found == g_TargetStates.end() && strActionId.empty())
	{
		return;
	}

	const string* const pArchetypeId = Resolve_Archetype(Target);

	if (nullptr == pArchetypeId)
	{
		return;
	}

	TARGET_STATE& State = Found != g_TargetStates.end() ? Found->second : g_TargetStates[Target.pKey];
	State.Target = Target;
	State.strArchetypeId = *pArchetypeId;

	const bool_t bPreviewClock = fPreviewTimeSeconds >= 0.f;

	if (bPreviewClock && State.fPreviewTimelineSeconds >= 0.f &&
		fPreviewTimeSeconds + 0.000001f < State.fPreviewTimelineSeconds)
	{
		Reset_StageLane(State);

		for (auto& pending : State.StagePending)
		{
			pending.iNextLoopEpoch = 0u;
		}

		State.fStageLastSeconds = -1.f;
	}

	State.fPreviewTimelineSeconds = fPreviewTimeSeconds;

	const bool_t bSnapshotChanged = State.pAuthoringSnapshot != pSnapshot;
	const bool_t bStageChanged = State.strStage != strActionId;
	const bool_t bClocksChanged =
		State.StageClocks.size() != ClipOccurrences.size() ||
		!std::equal(State.StageClocks.begin(), State.StageClocks.end(), ClipOccurrences.begin(), ClipOccurrences.end());

	if (bStageChanged || bSnapshotChanged || bClocksChanged)
	{
		if (!bStageChanged && (bSnapshotChanged || bClocksChanged))
		{
			Reset_StageLane(State);
		}
		else if (bStageChanged)
		{
			Retire_StageLane(State);
		}

		State.strStage = strActionId;
		State.fStageLastSeconds = -1.f;
		State.StagePending.clear();
		State.StageClocks.assign(ClipOccurrences.begin(), ClipOccurrences.end());
		State.pAuthoringSnapshot = std::move(pSnapshot);

		if (!strActionId.empty())
		{
			if (nullptr != State.pAuthoringSnapshot && State.pAuthoringSnapshot->Is_Ready())
			{
				for (const Client::EFFECT_V2_BINDING& Binding : State.pAuthoringSnapshot->Get_BossValtanBindings())
				{
					if (Binding.strStage == strActionId)
					{
						Expand_Binding(Binding, State.StagePending, State.pAuthoringSnapshot.get());
					}
				}
			}
			else if (nullptr == State.pAuthoringSnapshot)
			{
				const BINDING_SET& Set = Ensure_Bindings(*pArchetypeId);

				if (!Set.bFailed)
				{
					for (const Client::EFFECT_V2_BINDING& Binding : Set.Bindings)
					{
						if (Binding.strStage == strActionId)
						{
							Expand_Binding(Binding, State.StagePending);
						}
					}
				}
			}
		}
	}

	if (bPreviewClock)
	{
		Sample_PreviewStageEffects(State.StageTails, fPreviewTimeSeconds);
		Prune_List(State.StageTails, false, false);
	}

	// 판단 1. fAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (State.StagePending.empty() || !std::isfinite(fAgeSeconds) || fAgeSeconds < 0.f)
	{
		Prune_Spawned(State, false, false);
		return;
	}

	if (fAgeSeconds + 0.00001f < State.fStageLastSeconds)
	{
		Reset_StageLane(State);

		for (PENDING_SPAWN& Pending : State.StagePending)
		{
			Pending.iNextLoopEpoch = 0u;
		}
	}

	State.fStageLastSeconds = fAgeSeconds;
	Client::EFFECT_V2_TARGET_VIEW View;

	if (!Client::CEffectV2Object::Resolve_TargetView(State.Target, View))
	{
		return;
	}

	for (PENDING_SPAWN& Pending : State.StagePending)
	{
		if ((numeric_limits<uint64_t>::max)() == Pending.iNextLoopEpoch)
		{
			continue;
		}

		uint64_t iLastDueEpoch = 0u;
		string strClockError;

		// 판단 2. Resolve_StageSpawnClock도 ClipOccurrences를 사용하므로 먼저 Resolve_LastDueLoopEpoch의 결과를 확인한다. 이
		// 항목은 건너뛴다.
		if (!Resolve_LastDueLoopEpoch(Pending, ClipOccurrences, fAgeSeconds, iLastDueEpoch, strClockError))
		{
			Pending.iNextLoopEpoch = (numeric_limits<uint64_t>::max)();
			Report("binding clock rejected " + Pending.Binding.strBindingId + ": " + strClockError);
			continue;
		}

		if (iLastDueEpoch < Pending.iNextLoopEpoch)
		{
			continue;
		}

		constexpr uint64_t MAX_EPOCHS_PER_SYNC = 256u;

		if (iLastDueEpoch - Pending.iNextLoopEpoch >= MAX_EPOCHS_PER_SYNC)
		{
			Pending.iNextLoopEpoch = iLastDueEpoch - MAX_EPOCHS_PER_SYNC + 1u;
		}

		for (uint64_t iEpoch = Pending.iNextLoopEpoch; iEpoch <= iLastDueEpoch; ++iEpoch)
		{
			STAGE_SPAWN_CLOCK Clock;

			if (!Resolve_StageSpawnClock(Pending, ClipOccurrences, iEpoch, Clock, strClockError))
			{
				Pending.iNextLoopEpoch = (numeric_limits<uint64_t>::max)();
				Report("binding clock rejected " + Pending.Binding.strBindingId + ": " + strClockError);
				break;
			}

			if (fAgeSeconds + 0.00001f < Clock.fStartSeconds)
			{
				break;
			}

			Pending.iNextLoopEpoch =
				iEpoch == (numeric_limits<uint64_t>::max)() ? (numeric_limits<uint64_t>::max)() : iEpoch + 1u;

			/* A late snapshot after a finite clip/group stop must not flash a
				   just-created object for one frame. The epoch remains attempted. */
			if (Clock.fStopSeconds >= 0.f && fAgeSeconds + 0.00001f >= Clock.fStopSeconds &&
				(!bPreviewClock || Pending.eStop == Client::EFFECT_V2_CHILD_STOP::KILL))
			{
				continue;
			}

			Pending.fStopSeconds = Clock.fStopSeconds;

			const size_t iBeforeSpawn = State.Spawned.size();

			Spawn_OnTarget(
				State,
				Pending,
				View,
				true,
				pDevice,
				pContext,
				Clock.fPlaybackRate,
				bPreviewClock ? 0.f : (std::max)(0.f, fAgeSeconds - Clock.fStartSeconds));

			if (bPreviewClock && State.Spawned.size() > iBeforeSpawn)
			{
				auto& effect = State.Spawned.back();
				const f32_t fStageStart = (std::max)(0.f, fPreviewTimeSeconds - fAgeSeconds);
				effect.fPreviewBirthSeconds = fStageStart + Clock.fStartSeconds;
				effect.fPreviewStopSeconds = Clock.fStopSeconds < 0.f ? -1.f : fStageStart + Clock.fStopSeconds;
			}

			if (iEpoch == (numeric_limits<uint64_t>::max)())
			{
				break;
			}
		}
	}

	if (bPreviewClock)
	{
		Sample_PreviewStageEffects(State.Spawned, fPreviewTimeSeconds);
	}
	else
	{
		Apply_ChildStops(State.Spawned, fAgeSeconds, true, true);
	}

	Prune_Spawned(State, false, false);
}

// 대표 호출 위치 · CEffectV2Runtime::Play_Group
// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
void Advance_FreeGroupLanes(
	const bool_t bProductOwned,
	const f32_t fTimeDelta,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const uint32_t iOnlyHandle = 0u)
{
	if (!std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	for (auto Iterator = g_FreeGroups.begin(); Iterator != g_FreeGroups.end();)
	{
		FREE_GROUP& Group = Iterator->second;

		if (Group.bProductOwned != bProductOwned || (iOnlyHandle != 0u && Iterator->first != iOnlyHandle) ||
			(Group.Playback.bExternalClock && iOnlyHandle == 0u))
		{
			++Iterator;
			continue;
		}

		Group.fSeconds += Group.bPaused ? 0.f : fTimeDelta * Group.fPlaybackRate;

		for (PENDING_SPAWN& Pending : Group.Pending)
		{
			if (0u != Pending.iNextLoopEpoch)
			{
				continue;
			}

			if (Group.fSeconds >= Ms_ToSeconds(Pending.Binding.iStartMs))
			{
				Pending.iNextLoopEpoch = 1u;

				if (Pending.fStopSeconds >= 0.f && Group.fSeconds >= Pending.fStopSeconds &&
					Pending.eStop == Client::EFFECT_V2_CHILD_STOP::KILL)
				{
					continue; // Deactivate retains the authored particle/trail tail.
				}

				string SpawnFailure;

				Spawn(
					Pending,
					Group.Pivot,
					Client::EFFECT_V2_TARGET{},
					false,
					Group.Spawned,
					pDevice,
					pContext,
					Group.pSnapshot.get(),
					&SpawnFailure,
					Group.fPlaybackRate,
					(Group.fSeconds - Ms_ToSeconds(Pending.Binding.iStartMs)) / Group.fPlaybackRate,
					&Group.Playback);

				if (Group.bPaused)
				{
					for (const SPAWNED_EFFECT& Effect : Group.Spawned)
					{
						// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
						if (const auto pObject = Effect.pObject.lock())
						{
							pObject->Set_PlaybackPaused(true);
						}
					}
				}

				if (Group.strFailure.empty() && !SpawnFailure.empty())
				{
					Group.strFailure = std::move(SpawnFailure);
				}
			}
		}

		for (SPAWNED_EFFECT& Effect : Group.Spawned)
		{
			const auto Object = Effect.pObject.lock();

			// 판단 2. Object의 멤버 Sample_ElapsedSeconds에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!Object)
			{
				continue;
			}

			if (Group.Playback.bExternalClock)
			{
				const auto Pending = std::find_if(
					Group.Pending.begin(),
					Group.Pending.end(),
					[&Effect](const auto& Row)
					{
						return Row.iChildIndex == Effect.iChildIndex;
					});

				// 판단 3. Group.Pending의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (Pending == Group.Pending.end())
				{
					continue;
				}

				const f32_t Start = Ms_ToSeconds(Pending->Binding.iStartMs);

				if (!Effect.bStopApplied && Effect.fStopSeconds >= 0.f && Group.fSeconds >= Effect.fStopSeconds)
				{
					// 판단 4. Client::EFFECT_V2_CHILD_STOP::DEACTIVATE 상태에 들어온 경우의 동작은 Sample_ElapsedSeconds 호출로 처리한다.
					if (Effect.eStop == Client::EFFECT_V2_CHILD_STOP::DEACTIVATE)
					{
						(void)Object->Sample_ElapsedSeconds((Effect.fStopSeconds - Start) / Group.fPlaybackRate);
						Object->Stop_Emission();
					}
					else
					{
						Object->Finish();
					}

					Effect.bStopApplied = true;
				}

				(void)Object->Sample_ElapsedSeconds((std::max)(0.f, Group.fSeconds - Start) / Group.fPlaybackRate);
				Object->Set_PlaybackPaused(true);
			}

			if (Object->Has_PivotSampleFailure() && Group.strFailure.empty())
			{
				Group.strFailure = Object->Status();
				Report(Group.strFailure);
			}
		}

		Apply_ChildStops(Group.Spawned, Group.fSeconds, false, false);
		Prune_List(Group.Spawned, false, false);

		const bool_t bAllSpawned = std::all_of(
			Group.Pending.begin(),
			Group.Pending.end(),
			[](const PENDING_SPAWN& Pending)
			{
				return 0u != Pending.iNextLoopEpoch;
			});

		if (bAllSpawned && Group.Spawned.empty() && !Group.Playback.bExternalClock)
		{
			if (!Group.strFailure.empty())
			{
				g_FreeGroupTerminalFailures[Iterator->first] = std::move(Group.strFailure);
			}

			Iterator = g_FreeGroups.erase(Iterator);
			continue;
		}

		++Iterator;
	}
}
NS_END

using namespace EffectV2RuntimePrivate;

NS_BEGIN(Client)
// m_Samples에 남은 원소를 모두 제거한다. 이후 처리가 빈 목록에서 시작한다.
void EFFECT_V2_PIVOT_HISTORY::Reset()
{
	m_Samples.clear();
}

// 직접 호출 · CEffectAuthoringSequencer::Sample_Row(EffectAuthoringSequencer.cpp)
// m_Samples에 먼저 들어온 항목을 처리한 뒤 큐에서 제거한다.
bool_t EFFECT_V2_PIVOT_HISTORY::Record(
	const f32_t fGroupAgeSeconds, const float4x4_t& Pivot, const bool_t bDiscontinuity, string& strOutError)
{
	// 판단 1. fGroupAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fGroupAgeSeconds) || fGroupAgeSeconds < 0.f ||
		(!m_Samples.empty() && fGroupAgeSeconds < m_Samples.back().fSeconds))
	{
		strOutError = "Root history must be recorded in nondecreasing group time; reset for a new occurrence.";
		return false;
	}

	for (size_t Row = 0; Row < 4; ++Row)
	{
		for (size_t Column = 0; Column < 4; ++Column)
		{
			if (!std::isfinite(Pivot.m[Row][Column]))
			{
				strOutError = "Root history transform is not finite.";
				return false;
			}
		}
	}

	if (!m_Samples.empty() && fGroupAgeSeconds == m_Samples.back().fSeconds)
	{
		m_Samples.back().Pivot = Pivot;
		m_Samples.back().bDiscontinuity |= bDiscontinuity;
	}
	else
	{
		m_Samples.push_back({fGroupAgeSeconds, Pivot, bDiscontinuity});
	}

	/* More than ten minutes at 100 Hz. Eviction is explicit at Sample: an
	   unavailable old birth fails rather than being replayed at today's root. */
	if (m_Samples.size() > 65536u)
	{
		m_Samples.pop_front();
	}

	strOutError.clear();

	return true;
}

// 직접 호출 · CEffectAuthoringSequencer::Record_V1Anchors(EffectAuthoringSequencer.cpp)
// 배율 벡터로 스케일 행렬을 만든다. 계산 입력은 XMVectorLerp(LeftScale, RightScale, Ratio)이다.
bool_t EFFECT_V2_PIVOT_HISTORY::Sample(const f32_t fGroupAgeSeconds, float4x4_t& OutPivot, string& strOutError) const
{
	// Pattern milliseconds and occurrence seconds reach the same endpoint through
	// different float operations. At long clocks one ULP already exceeds 1us.
	// Admit rounding at the recorded endpoints, never a missing frame of history.
	const f32_t tolerance =
		(std::max)(0.000001f, 4.f * (numeric_limits<f32_t>::epsilon)() * (std::max)(1.f, std::fabs(fGroupAgeSeconds)));

	// 판단 1. fGroupAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fGroupAgeSeconds) || m_Samples.empty() ||
		fGroupAgeSeconds < m_Samples.front().fSeconds - tolerance ||
		fGroupAgeSeconds > m_Samples.back().fSeconds + tolerance)
	{
		strOutError = "Requested root time has not been recorded.";
		return false;
	}

	const auto Right = std::lower_bound(
		m_Samples.begin(),
		m_Samples.end(),
		fGroupAgeSeconds,
		[](const SAMPLE& Row, const f32_t Time)
		{
			return Row.fSeconds < Time;
		});

	// 판단 2. m_Samples의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 OutPivot에 m_Samples.back().Pivot 값을 저장한다.
	if (Right == m_Samples.end())
	{
		OutPivot = m_Samples.back().Pivot;
		strOutError.clear();
		return true;
	}

	if (Right == m_Samples.begin() || std::fabs(Right->fSeconds - fGroupAgeSeconds) <= tolerance)
	{
		OutPivot = Right->Pivot;
		strOutError.clear();
		return true;
	}

	if (Right->bDiscontinuity)
	{
		strOutError = "Requested particle birth crosses a root teleport/discontinuity.";
		return false;
	}

	const auto Left = std::prev(Right);
	vector_t LeftScale, LeftRotation, LeftPosition, RightScale, RightRotation, RightPosition;

	if (!XMMatrixDecompose(&LeftScale, &LeftRotation, &LeftPosition, XMLoadFloat4x4(&Left->Pivot)) ||
		!XMMatrixDecompose(&RightScale, &RightRotation, &RightPosition, XMLoadFloat4x4(&Right->Pivot)))
	{
		strOutError = "Recorded root cannot be decomposed into scale, rotation and translation.";
		return false;
	}

	const f32_t Ratio = (fGroupAgeSeconds - Left->fSeconds) / (Right->fSeconds - Left->fSeconds);

	XMStoreFloat4x4(
		&OutPivot,
		XMMatrixScalingFromVector(XMVectorLerp(LeftScale, RightScale, Ratio)) *
			XMMatrixRotationQuaternion(XMQuaternionSlerp(LeftRotation, RightRotation, Ratio)) *
			XMMatrixTranslationFromVector(XMVectorLerp(LeftPosition, RightPosition, Ratio)));
	strOutError.clear();

	return true;
}

// 입력 strArchetypeId를 Ensure_Bindings에 전달한다.
void CEffectV2Runtime::Prewarm_Archetype(
	const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext, const string& strArchetypeId)
{
	const BINDING_SET& Set = Ensure_Bindings(strArchetypeId);

	if (Set.bFailed)
	{
		return;
	}

	vector<PENDING_SPAWN> Expanded;

	for (const EFFECT_V2_BINDING& Binding : Set.Bindings)
	{
		Expand_Binding(Binding, Expanded);
	}

	// 판단 1. 원형의 바인딩을 실제 생성 대상으로 펼친 뒤 그 대상의 자료·장치 자원을 준비한다. 그룹 ID 하나만 검사하고 하위 이펙트의 준비 실패를 놓치지 않는다.
	for (const PENDING_SPAWN& Pending : Expanded)
	{
		const DOCUMENT_ENTRY& Entry = Ensure_Document(Pending.Binding.strEffectId);

		if (Entry.bFailed)
		{
			continue;
		}

		string strError;

		if (FAILED(CEffectV2Object::Prewarm(pDevice, pContext, Entry.Document.Desc, strError)))
		{
			Report("prewarm failed " + Pending.Binding.strEffectId + ": " + strError);
		}
	}

	Ensure_Prototype(pDevice, pContext);
}

// pSnapshot가 null인 경우 또는 pSnapshot가 준비되지 않은 경우 false를 반환한다. pDevice, pContext를 Ensure_Prototype에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectV2Runtime::Prewarm_Group(
	const EFFECT_V2_GROUP& Group,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	// 판단 1. pSnapshot의 멤버 Find_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pSnapshot || !pSnapshot->Is_Ready())
	{
		return false;
	}

	for (const EFFECT_V2_GROUP_CHILD& Child : Group.Children)
	{
		const EFFECT_V2_DOCUMENT* pDocument = pSnapshot->Find_Document(Child.strEffectId);
		string strError;

		if (nullptr == pDocument || FAILED(CEffectV2Object::Prewarm(pDevice, pContext, pDocument->Desc, strError)))
		{
			Report(
				nullptr == pDocument ? "group prewarm document missing: " + Child.strEffectId
									 : "group prewarm failed " + Child.strEffectId + ": " + strError);
			return false;
		}
	}

	return Ensure_Prototype(pDevice, pContext);
}

// 호출 위치 · CClientReplication::Prepare_ValtanGhostPresentationPool(ClientReplication.cpp)
// Target.pKey가 null인 경우 이 단계에서 반환한다. g_IgnoredTargets에 insert를 전달한다. 이 단계에 사용하는 인자는 Target.pKey이다.
void CEffectV2Runtime::Set_Ignored(const EFFECT_V2_TARGET& Target, const bool_t bIgnored)
{
	if (nullptr == Target.pKey)
	{
		return;
	}

	if (bIgnored)
	{
		g_IgnoredTargets.insert(Target.pKey);

		const auto Found = g_TargetStates.find(Target.pKey);

		// 판단 1. Found가 g_TargetStates의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Found != g_TargetStates.end())
		{
			Remove_AllSpawned(Found->second);
			g_TargetStates.erase(Found);
		}
	}
	else
	{
		g_IgnoredTargets.erase(Target.pKey);
	}
}

// 호출 위치 · CEffectV2Runtime::Release_Resources
// g_BindingSets, g_Documents, g_Groups에 보관한 항목을 비운다. g_bModelTagMapBuilt를 false로 되돌린다.
void CEffectV2Runtime::Invalidate_Caches()
{
	++g_iCacheGeneration;
	g_BindingSets.clear();
	g_Documents.clear();
	g_Groups.clear();
	g_ModelTagToArchetype.clear();
	g_bModelTagMapBuilt = false;

	for (auto& [pTarget, State] : g_TargetStates)
	{
		(void)pTarget;
		State.strClip.clear();
		State.fLastSeconds = -1.f;
		State.Pending.clear();
		State.strStage.clear();
		State.fStageLastSeconds = -1.f;
		State.StagePending.clear();
		State.StageClocks.clear();
		State.pAuthoringSnapshot.reset();
	}
}

// g_TargetStates, g_IgnoredTargets, g_FreeGroups에 보관한 항목을 비운다. g_bPrototypeRegistered를 false로 되돌린다.
void CEffectV2Runtime::Release_Resources()
{
	/* ObjectManager and tool owners have already released their effects. Drop
	   callbacks/snapshots before the pool, since they can retain resource owners. */
	g_TargetStates.clear();
	g_IgnoredTargets.clear();
	g_FreeGroups.clear();
	g_FreeGroupTerminalFailures.clear();
	Invalidate_Caches();
	g_iNextFreeGroupHandle = 1u;
	g_bPrototypeRegistered = false;
	g_strLastError.clear();
	CEffectV2Object::Clear_ResourceCache();
}

// g_iCacheGeneration에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
uint64_t CEffectV2Runtime::Cache_Generation()
{
	return g_iCacheGeneration;
}

// 호출 위치 · CClientReplication::Spawn_CombatObjectPresentation(ClientReplication.cpp)
// g_strLastError에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const string& CEffectV2Runtime::Last_Error()
{
	return g_strLastError;
}

// found 값이 g_TargetStates.end()와 같은 경우 false를 반환한다.
bool_t CEffectV2Runtime::Requires_CurrentPose(const Engine::CGameObject* target)
{
	const auto found = g_TargetStates.find(target);

	// 판단 1. g_TargetStates의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == g_TargetStates.end())
	{
		return false;
	}

	const auto& state = found->second;

	return !state.Pending.empty() || !state.StagePending.empty() || !state.Spawned.empty() || !state.StageTails.empty();
}

// EFFECT_V2_TARGET_KIND::VALTAN 값이 Target.eKind와 같은 경우 이 단계에서 반환한다. 입력 Target를 Resolve_Archetype에 전달한다.
void CEffectV2Runtime::Notify_Clip(const EFFECT_V2_TARGET& Target, const char_t* pClipName)
{
	if (!Target.Is_Valid() || nullptr == pClipName || g_IgnoredTargets.contains(Target.pKey))
	{
		return;
	}

	/* Valtan's format-v2 bindings are keyed by stable clip occurrence ID and
	   action ID, never by the reusable model clip name supplied here. Its typed
	   Stage path is Sync_Stage; retain this lane only for NPC/legacy bindings. */
	if (EFFECT_V2_TARGET_KIND::VALTAN == Target.eKind)
	{
		return;
	}

	const string* pArchetypeId = Resolve_Archetype(Target);

	if (nullptr == pArchetypeId)
	{
		return;
	}

	const BINDING_SET& Set = Ensure_Bindings(*pArchetypeId);
	TARGET_STATE& State = g_TargetStates[Target.pKey];
	State.Target = Target;
	State.strArchetypeId = *pArchetypeId;
	State.strClip = pClipName;
	State.fLastSeconds = -1.f;
	Prune_Spawned(State, true);
	State.Pending.clear();

	if (Set.bFailed)
	{
		return;
	}

	for (const EFFECT_V2_BINDING& Binding : Set.Bindings)
	{
		// 판단 1. 클립 알림에서는 단계가 비어 있고 현재 클립 이름이 맞는 바인딩만 대기 목록에 넣는다. 단계 전용 큐를 클립 시작과 동시에 중복 발생시키지 않는다.
		if (Binding.strStage.empty() && Binding.strClip == State.strClip)
		{
			Expand_Binding(Binding, State.Pending);
		}
	}
}

// pArchetype가 null인 경우 std::string()를 반환한다. 그 밖에는 *pArchetype를 반환한다.
string CEffectV2Runtime::Resolve_ArchetypeId(const Client::EFFECT_V2_TARGET& Target)
{
	const string* pArchetype = Resolve_Archetype(Target);

	return nullptr == pArchetype ? string() : *pArchetype;
}

// Target.pKey가 null인 경우 이 단계에서 반환한다. Pending.Binding.iStartMs를 밀리초에서 초로 변환해 시간 계산에 사용한다.
void CEffectV2Runtime::Tick(
	const EFFECT_V2_TARGET& Target, const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext)
{
	// 판단 1. g_TargetStates에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 Iterator에 이어 받는다.
	for (auto Iterator = g_TargetStates.begin(); Iterator != g_TargetStates.end();)
	{
		if (!Iterator->second.Target.Is_Valid())
		{
			Remove_AllSpawned(Iterator->second);
			Iterator = g_TargetStates.erase(Iterator);
			continue;
		}

		++Iterator;
	}

	if (nullptr == Target.pKey)
	{
		return;
	}

	const auto Found = g_TargetStates.find(Target.pKey);

	if (Found == g_TargetStates.end())
	{
		return;
	}

	TARGET_STATE& State = Found->second;
	EFFECT_V2_TARGET_VIEW View;

	if (!CEffectV2Object::Resolve_TargetView(State.Target, View))
	{
		return;
	}

	const shared_ptr<Engine::CModel>& pModel = View.pModel;
	const uint32_t iClip = pModel->Get_CurrentAnimIndex();
	const char_t* pCurrentClip = pModel->Get_AnimationName(iClip);

	if (nullptr == pCurrentClip || State.strClip != pCurrentClip)
	{
		Prune_Spawned(State, true);
		State.Pending.clear();
		return;
	}

	if (State.Pending.empty())
	{
		Prune_Spawned(State, false);
		return;
	}

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTickPerSecond = pModel->Get_AnimationTickPerSecond(iClip);

	if (fTickPerSecond <= 0.f || !pModel->Get_AnimationProgress(iClip, fPosition, fDuration))
	{
		return;
	}

	const f32_t fSeconds = fPosition / fTickPerSecond;

	if (fSeconds < State.fLastSeconds)
	{
		for (PENDING_SPAWN& Pending : State.Pending)
		{
			Pending.iNextLoopEpoch = 0u;
		}
	}

	State.fLastSeconds = fSeconds;

	for (PENDING_SPAWN& Pending : State.Pending)
	{
		if (0u != Pending.iNextLoopEpoch)
		{
			continue;
		}

		if (fSeconds >= Ms_ToSeconds(Pending.Binding.iStartMs))
		{
			Pending.iNextLoopEpoch = 1u;

			const f32_t rate = State.bLocalClipPreview ? State.fLocalPreviewRate : 1.f;
			const f32_t elapsed = State.bLocalClipPreview
									  ? (std::max)(0.f, fSeconds - Ms_ToSeconds(Pending.Binding.iStartMs)) / rate
									  : 0.f;

			Spawn_OnTarget(State, Pending, View, false, pDevice, pContext, rate, elapsed);
		}
	}

	Apply_ChildStops(State.Spawned, fSeconds, false, true);
	Prune_Spawned(State, false);
}

// 호출 위치 · CAnimation_Tool::Sample_KoukuCompositionEffects(Animation_Tool_KoukuPlayback.cpp)
// found 값이 g_TargetStates.end()와 같은 경우 이 단계에서 반환한다. 입력 Target와 pDevice, pContext를 Tick에 전달한다.
void CEffectV2Runtime::Sample_LocalClipPreview(
	const EFFECT_V2_TARGET& Target,
	const bool_t bPaused,
	const f32_t fPlaybackRate,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	if (EFFECT_V2_TARGET_KIND::PREVIEW_BODY != Target.eKind || !Target.Is_Valid() || !std::isfinite(fPlaybackRate) ||
		fPlaybackRate <= 0.f)
	{
		return;
	}

	const auto found = g_TargetStates.find(Target.pKey);

	if (found == g_TargetStates.end())
	{
		return;
	}

	found->second.bLocalClipPreview = true;
	found->second.fLocalPreviewRate = fPlaybackRate;
	Tick(Target, pDevice, pContext);

	for (SPAWNED_EFFECT& effect : found->second.Spawned)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto object = effect.pObject.lock())
		{
			object->Set_PlaybackPaused(bPaused);
		}
	}
}

// 행동 시각과 클립별 발생 시계를 제품 Sync_Stage_Impl에 전달한다. 별도 저작 스냅샷은 사용하지 않는다.
// 직접 호출 위치 · CValtan::Apply_LocalPatternPresentationSample(Valtan.cpp), CValtan::Apply_NetworkState(Valtan.cpp).
void CEffectV2Runtime::Sync_Stage(
	const EFFECT_V2_TARGET& Target,
	const char_t* pActionId,
	const f32_t fAgeSeconds,
	const span<const EFFECT_V2_CLIP_OCCURRENCE_CLOCK> ClipOccurrences,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	Sync_Stage_Impl(Target, pActionId, fAgeSeconds, ClipOccurrences, nullptr, pDevice, pContext);
}

// 클립별 발생 시계가 없는 호출은 빈 span을 사용해 동일한 Sync_Stage 구현으로 보낸다.
// 직접 호출 위치 · CValtan::Apply_NetworkState(Valtan.cpp), CValtan::Begin_NetworkDeathPresentation(Valtan.cpp).
void CEffectV2Runtime::Sync_Stage(
	const EFFECT_V2_TARGET& Target,
	const char_t* pActionId,
	const f32_t fAgeSeconds,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	Sync_Stage(Target, pActionId, fAgeSeconds, span<const EFFECT_V2_CLIP_OCCURRENCE_CLOCK>{}, pDevice, pContext);
}

// 미리보기 시간이 음수이면 행동 경과 시간(초)을 쓴다. 선택한 타임라인 시각과 저작 스냅샷으로 V2 단계를 동기화한다.
// 직접 호출 위치 · CValtan::Apply_LocalPatternPresentationSample(Valtan.cpp).
void CEffectV2Runtime::Sync_StageAuthoring(
	const EFFECT_V2_TARGET& Target,
	const char_t* pActionId,
	const f32_t fAgeSeconds,
	const span<const EFFECT_V2_CLIP_OCCURRENCE_CLOCK> ClipOccurrences,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const f32_t fPreviewTimeSeconds)
{
	const f32_t fTimeline = fPreviewTimeSeconds < 0.f ? fAgeSeconds : fPreviewTimeSeconds;

	// 판단 1. fPreviewTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fPreviewTimeSeconds) || !std::isfinite(fTimeline) || !std::isfinite(fAgeSeconds) ||
		fAgeSeconds < 0.f || fTimeline + 0.000001f < fAgeSeconds)
	{
		Report("Authoring Stage preview requires a finite absolute timeline at or after its Stage age.");
		return;
	}

	Sync_Stage_Impl(
		Target,
		pActionId,
		fAgeSeconds,
		ClipOccurrences,
		std::move(pSnapshot),
		pDevice,
		pContext,
		fTimeline);
}

// 클립 발생 목록을 생략한 저작 호출에서도 빈 span을 넘겨 같은 미리보기 시간·스냅샷 처리 경로를 사용한다.
// 직접 호출 위치 · CValtan::Apply_LocalPatternPresentationSample(Valtan.cpp).
void CEffectV2Runtime::Sync_StageAuthoring(
	const EFFECT_V2_TARGET& Target,
	const char_t* pActionId,
	const f32_t fAgeSeconds,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const f32_t fPreviewTimeSeconds)
{
	Sync_StageAuthoring(
		Target,
		pActionId,
		fAgeSeconds,
		span<const EFFECT_V2_CLIP_OCCURRENCE_CLOCK>{},
		std::move(pSnapshot),
		pDevice,
		pContext,
		fPreviewTimeSeconds);
}

// Target.pKey가 null인 경우 이 단계에서 반환한다. g_TargetStates에서 Found에 해당하는 항목을 제거한다.
void CEffectV2Runtime::Reset_LocalPreviewTarget(const EFFECT_V2_TARGET& Target)
{
	if (nullptr == Target.pKey)
	{
		return;
	}

	const auto Found = g_TargetStates.find(Target.pKey);

	if (Found == g_TargetStates.end())
	{
		return;
	}

	Remove_AllSpawned(Found->second);
	g_TargetStates.erase(Found);
}

// 전달한 월드 피벗으로 그룹 재생 설명을 만들고 스냅샷을 재생 설명을 받는 구현으로 이동한다.
uint32_t CEffectV2Runtime::Play_Group(
	const EFFECT_V2_GROUP& Group,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const float4x4_t& PivotWorld,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	EFFECT_V2_GROUP_PLAYBACK_DESC Playback;
	Playback.PivotWorld = PivotWorld;

	return Play_Group(Group, std::move(pSnapshot), Playback, pDevice, pContext);
}

// pSnapshot가 null인 경우 또는 pSnapshot가 준비되지 않은 경우 0을 반환한다. g_FreeGroupTerminalFailures에서 iHandle에 해당하는 항목을 제거한다. 입력 pDevice와 Playback.bProductOwned, 0.f를 Advance_FreeGroupLanes에 전달한다.
uint32_t CEffectV2Runtime::Play_Group(
	const EFFECT_V2_GROUP& Group,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const EFFECT_V2_GROUP_PLAYBACK_DESC& Playback,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC slowDiagnostic{"V2.group.slow", {}, Group.strGroupId};

	// 판단 1. Playback.fInitialAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 1-1. 그룹의 초기 나이·원본 envelope와 재생률, 전체 시간·fade·dissolve 구간이 유효해야 현재 상태를 계산할 수 있다.
	// 실패하면 그룹 ID를 알리고 재생 핸들 0을 돌려준다.
	if (!std::isfinite(Playback.fInitialAgeSeconds) || Playback.fInitialAgeSeconds < 0.f ||
		!std::isfinite(Playback.fEnvelopeSourceStartSeconds) || Playback.fEnvelopeSourceStartSeconds < 0.f ||
		!std::isfinite(Playback.fEnvelopeDurationSeconds) || Playback.fEnvelopeDurationSeconds < 0.f ||
		!std::isfinite(Playback.fPlaybackRate) || Playback.fPlaybackRate <= 0.f || Playback.fPlaybackRate > 16.f ||
		!std::isfinite(Playback.fDurationSeconds) ||
		(Playback.fDurationSeconds < 0.f && Playback.fDurationSeconds != -1.f) ||
		!std::isfinite(Playback.fFadeInSeconds) || (Playback.fFadeInSeconds < 0.f && Playback.fFadeInSeconds != -1.f) ||
		!std::isfinite(Playback.fFadeOutSeconds) ||
		(Playback.fFadeOutSeconds < 0.f && Playback.fFadeOutSeconds != -1.f) ||
		!std::isfinite(Playback.fDissolveOutStart) || !std::isfinite(Playback.fDissolveOutEnd) ||
		!((Playback.fDissolveOutStart == -1.f && Playback.fDissolveOutEnd == -1.f) ||
		  (Playback.fDissolveOutStart >= 0.f && Playback.fDissolveOutStart <= Playback.fDissolveOutEnd &&
		   Playback.fDissolveOutEnd <= 1.f)))
	{
		Report("group playback has an invalid age/rate/envelope: " + Group.strGroupId);
		return 0u;
	}

	// 판단 2. pSnapshot의 멤버 Find_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pSnapshot || !pSnapshot->Is_Ready())
	{
		Report("group preview requires one ready typed authoring snapshot: " + Group.strGroupId);
		return 0u;
	}

	for (const EFFECT_V2_GROUP_CHILD& Child : Group.Children)
	{
		if (nullptr == pSnapshot->Find_Document(Child.strEffectId))
		{
			Report(
				"group preview child is absent from the staged authoring snapshot: " + Group.strGroupId + " -> " +
				Child.strEffectId);
			return 0u;
		}
	}

	if (!Ensure_Prototype(pDevice, pContext))
	{
		return 0u;
	}

	EFFECT_V2_BINDING Binding;
	Binding.bFollowBone = false;
	FREE_GROUP Lane;
	Lane.Pivot = Playback.PivotWorld;
	Lane.fPlaybackRate = Playback.fPlaybackRate;
	Lane.fSeconds = Playback.fInitialAgeSeconds * Playback.fPlaybackRate;
	Lane.bProductOwned = Playback.bProductOwned;
	Lane.pSnapshot = std::move(pSnapshot);
	Lane.Playback = Playback;
	Expand_Group(Group, Binding, Lane.Pending);

	for (PENDING_SPAWN& Pending : Lane.Pending)
	{
		Pending.fStopSeconds = Occurrence_ChildStopSeconds(Group, Group.Children[Pending.iChildIndex], Playback);
		Pending.fRelativeStopSeconds = Pending.fStopSeconds;
	}

	if (Lane.Pending.empty())
	{
		Report("group has no children: " + Group.strGroupId);
		return 0u;
	}

	const uint32_t iHandle = g_iNextFreeGroupHandle++;

	if (0u == g_iNextFreeGroupHandle)
	{
		g_iNextFreeGroupHandle = 1u;
	}

	g_FreeGroupTerminalFailures.erase(iHandle);
	g_FreeGroups.emplace(iHandle, std::move(Lane));
	/* Prime zero-time and late-snapshot children immediately. This advances no
	   other lane clock and preserves one global frame advance in MainApp. */
	Advance_FreeGroupLanes(Playback.bProductOwned, 0.f, pDevice, pContext, iHandle);

	return iHandle;
}

// Group, Playback, pDevice를 Play_Group에 전달하고 이 단계의 결과를 호출자에게 반환한다.
uint32_t CEffectV2Runtime::Play_Leaf(
	const string& strEffectId,
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
	const EFFECT_V2_GROUP_PLAYBACK_DESC& Playback,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	EFFECT_V2_GROUP Group;
	Group.strGroupId = strEffectId;
	EFFECT_V2_GROUP_CHILD Child;
	Child.strChildId = "occurrence.leaf";
	Child.strResourceId = strEffectId;
	Child.strEffectId = strEffectId;
	Group.Children.push_back(std::move(Child));

	return Play_Group(Group, std::move(pSnapshot), Playback, pDevice, pContext);
}

// 호출 위치 · CEffect_Tool_V2::Update_Attach(Effect_Tool_V2.cpp)
// Found 값이 g_FreeGroups.end()와 같은 경우 이 단계에서 반환한다.
void CEffectV2Runtime::Update_Group(const uint32_t iHandle, const EFFECT_V2_GROUP& Group)
{
	const auto Found = g_FreeGroups.find(iHandle);

	if (Found == g_FreeGroups.end())
	{
		return;
	}

	FREE_GROUP& Lane = Found->second;
	const matrix_t Pivot = XMLoadFloat4x4(&Lane.Pivot);

	for (PENDING_SPAWN& Pending : Lane.Pending)
	{
		// 판단 1. Pending.iChildIndex를 Group.Children의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (Pending.iChildIndex >= Group.Children.size())
		{
			continue;
		}

		if (0u != Pending.iNextLoopEpoch)
		{
			Pending.Local = Child_Local(Group.Children[Pending.iChildIndex]);
			Pending.vScale = Group.Children[Pending.iChildIndex].vScale;
			continue;
		}

		Retarget_Pending(Pending, Group, Pending.iChildIndex, 0u);
		Pending.fStopSeconds = Occurrence_ChildStopSeconds(Group, Group.Children[Pending.iChildIndex], Lane.Playback);
		Pending.fRelativeStopSeconds = Pending.fStopSeconds;
	}

	for (size_t iChild = Lane.Pending.size(); iChild < Group.Children.size(); ++iChild)
	{
		PENDING_SPAWN Pending;
		Pending.Binding.bFollowBone = false;
		Retarget_Pending(Pending, Group, iChild, 0u);
		Pending.fStopSeconds = Occurrence_ChildStopSeconds(Group, Group.Children[iChild], Lane.Playback);
		Pending.fRelativeStopSeconds = Pending.fStopSeconds;
		Lane.Pending.push_back(std::move(Pending));
	}

	for (SPAWNED_EFFECT& Effect : Lane.Spawned)
	{
		if (Effect.iChildIndex >= Group.Children.size())
		{
			continue;
		}

		const shared_ptr<CEffectV2Object> pObject = Effect.pObject.lock();

		// 판단 2. pObject의 멤버 Set_PivotSampler에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pObject)
		{
			continue;
		}

		const EFFECT_V2_GROUP_CHILD& Child = Group.Children[Effect.iChildIndex];

		if (Effect.iChildIndex < Lane.Pending.size())
		{
			pObject->Set_PivotSampler(Child_PivotSampler(Lane.Pending[Effect.iChildIndex], Lane.Playback));
		}

		const float4x4_t Local = Child_Local(Child);

		XMStoreFloat4x4(&pObject->PivotWorld(), XMLoadFloat4x4(&Local) * Pivot);

		const EFFECT_V2_DOCUMENT* const pDocument =
			nullptr == Lane.pSnapshot ? nullptr : Lane.pSnapshot->Find_Document(Child.strEffectId);

		if (nullptr != pDocument)
		{
			Apply_ChildScale(*pObject, *pDocument, Child.vScale);
		}
		else if (Lane.strFailure.empty())
		{
			Lane.strFailure =
				"live Group edit references a child outside its staged authoring snapshot: " + Child.strEffectId;
			Report(Lane.strFailure);
		}

		if (!Effect.bStopApplied)
		{
			Effect.fStopSeconds = Occurrence_ChildStopSeconds(Group, Child, Lane.Playback);
			Effect.eStop = Child.eStop;
		}
	}
}

// 호출 위치 · CEffectV2Runtime::Seek_Group
// 입력 pDevice와 Lane.bProductOwned, 0.f를 Advance_FreeGroupLanes에 전달한다.
bool_t CEffectV2Runtime::Sample_Group(
	const uint32_t iHandle,
	const f32_t fGroupAgeSeconds,
	const bool_t bPaused,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	const auto Found = g_FreeGroups.find(iHandle);

	// 판단 1. fGroupAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (Found == g_FreeGroups.end() || !std::isfinite(fGroupAgeSeconds) || fGroupAgeSeconds < 0.f)
	{
		return false;
	}

	FREE_GROUP& Lane = Found->second;

	if (!Lane.Playback.bExternalClock)
	{
		Report("Absolute group sampling requires bExternalClock.");
		return false;
	}

	if (fGroupAgeSeconds + 0.000001f < Lane.fSeconds)
	{
		Kill_List(Lane.Spawned);
		Lane.Spawned.clear();

		for (auto& Pending : Lane.Pending)
		{
			Pending.iNextLoopEpoch = 0u;
		}

		Lane.strFailure.clear();
	}

	Lane.fSeconds = fGroupAgeSeconds;
	Lane.bPaused = bPaused;

	if (Lane.Playback.PivotHistory || Lane.Playback.PivotSampler)
	{
		float4x4_t Pivot;
		const bool_t bSampled = Lane.Playback.PivotHistory
									? Lane.Playback.PivotHistory->Sample(fGroupAgeSeconds, Pivot, Lane.strFailure)
									: Lane.Playback.PivotSampler(fGroupAgeSeconds, Pivot, Lane.strFailure);

		if (!bSampled)
		{
			Report(Lane.strFailure);
			return false;
		}

		Set_GroupPivot(iHandle, Pivot);
	}

	Advance_FreeGroupLanes(Lane.bProductOwned, 0.f, pDevice, pContext, iHandle);

	return Lane.strFailure.empty();
}

// iHandle로 독립 재생 그룹을 찾는다. 찾은 그룹의 일시정지 여부를 유지하며 지정한 경과 시간(초)으로 재생 위치를 맞춘다.
bool_t CEffectV2Runtime::Seek_Group(
	const uint32_t iHandle,
	const f32_t fGroupAgeSeconds,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	const auto Found = g_FreeGroups.find(iHandle);

	// 판단 1. g_FreeGroups의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Found == g_FreeGroups.end())
	{
		return false;
	}

	return Sample_Group(iHandle, fGroupAgeSeconds, Found->second.bPaused, pDevice, pContext);
}

// 호출 위치 · CEffectV2Runtime::Sample_Group
// Found 값이 g_FreeGroups.end()와 같은 경우 이 단계에서 반환한다.
void CEffectV2Runtime::Set_GroupPivot(const uint32_t iHandle, const float4x4_t& PivotWorld)
{
	const auto Found = g_FreeGroups.find(iHandle);

	if (Found == g_FreeGroups.end())
	{
		return;
	}

	FREE_GROUP& Lane = Found->second;
	Lane.Pivot = PivotWorld;

	for (const SPAWNED_EFFECT& Effect : Lane.Spawned)
	{
		const auto Pending = std::find_if(
			Lane.Pending.begin(),
			Lane.Pending.end(),
			[&Effect](const PENDING_SPAWN& Row)
			{
				return Row.iChildIndex == Effect.iChildIndex;
			});
		const shared_ptr<CEffectV2Object> pObject = Effect.pObject.lock();

		// 판단 1. 그룹 피벗이 바뀌면 이미 생성된 객체를 해당 자식의 대기 정보와 다시 연결한다. 살아 있는 객체와 배치 정보를 모두 찾은 경우에만 자식의 월드 피벗을 갱신한다.
		if (Pending != Lane.Pending.end() && nullptr != pObject)
		{
			float4x4_t ChildPivot;

			XMStoreFloat4x4(&ChildPivot, XMLoadFloat4x4(&Pending->Local) * XMLoadFloat4x4(&PivotWorld));
			pObject->Set_OccurrenceScale(Occurrence_PivotScale(PivotWorld));
			pObject->Set_PivotWorld(ChildPivot);
		}
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Preview_PresentationGeometry(KoukuSaydonPresentationPlayer.cpp)
// Lane.strFailure가 비어 있지 않은 경우 false를 반환한다. Pending->Binding.iStartMs를 밀리초에서 초로 변환해 시간 계산에 사용한다.
bool_t CEffectV2Runtime::Rebuild_GroupPlacement(
	const uint32_t iHandle,
	const float4x4_t& PivotWorld,
	CEffectV2Object::PIVOT_SAMPLER Sampler,
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext)
{
	const auto Found = g_FreeGroups.find(iHandle);

	// 판단 1. Found->second.fSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (Found == g_FreeGroups.end() || !Found->second.Playback.bExternalClock ||
		!std::isfinite(Found->second.fSeconds) || Found->second.fSeconds < 0.f || !Valid_PlacementPivot(PivotWorld))
	{
		Report("Live placement requires an external-clock group and a finite nonsingular affine pivot.");
		return false;
	}

	FREE_GROUP& Lane = Found->second;
	float4x4_t Sampled = PivotWorld;
	string Error;

	if ((Sampler && !Sampler(Lane.fSeconds, Sampled, Error)) || !Valid_PlacementPivot(Sampled))
	{
		Report(Error.empty() ? "Live placement current-age pivot sample is invalid." : Error);
		return false; // Keep the old handle, particles, sampler and clock on validation failure.
	}

	const float Age = Lane.fSeconds;
	const bool_t Paused = Lane.bPaused;
	Lane.Pivot = Sampled;
	Lane.Playback.PivotWorld = Sampled;
	Lane.Playback.PivotHistory.reset();
	Lane.Playback.PivotSampler = std::move(Sampler);
	Lane.strFailure.clear();
	Set_GroupPivot(iHandle, Sampled);

	// Keep the same objects: Update_Late may already have queued them for this
	// frame. Placement edits change neither child timing nor attempted epochs.
	for (auto& Effect : Lane.Spawned)
	{
		const auto Object = Effect.pObject.lock();

		// 판단 2. Object의 멤버 Set_PivotSampler에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!Object)
		{
			continue;
		}

		const auto Pending = std::find_if(
			Lane.Pending.begin(),
			Lane.Pending.end(),
			[&Effect](const auto& Row)
			{
				return Row.iChildIndex == Effect.iChildIndex;
			});

		// 판단 3. Lane.Pending의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Pending == Lane.Pending.end())
		{
			continue;
		}

		Object->Set_PivotSampler(Child_PivotSampler(*Pending, Lane.Playback));

		const float Start = Ms_ToSeconds(Pending->Binding.iStartMs);
		const float Elapsed = (std::max)(0.f, Age - Start) / Lane.fPlaybackRate;

		if (Effect.fStopSeconds >= 0.f && Age >= Effect.fStopSeconds)
		{
			// 판단 4. EFFECT_V2_CHILD_STOP::DEACTIVATE 상태에 들어온 경우의 동작은 Seek_ElapsedSeconds 호출로 처리한다.
			if (Effect.eStop == EFFECT_V2_CHILD_STOP::DEACTIVATE)
			{
				Object->Seek_ElapsedSeconds((Effect.fStopSeconds - Start) / Lane.fPlaybackRate);
				Object->Stop_Emission();
				(void)Object->Sample_ElapsedSeconds(Elapsed);
			}
			else
			{
				Object->Finish();
			}

			Effect.bStopApplied = true;
		}
		else
		{
			Object->Seek_ElapsedSeconds(Elapsed);
		}

		Object->Set_PlaybackPaused(true); // The occurrence remains externally clocked.
		if (Object->Has_PivotSampleFailure() && Lane.strFailure.empty())
		{
			Lane.strFailure = Object->Status();
		}
	}

	if (!Lane.strFailure.empty())
	{
		Report(Lane.strFailure);
		return false;
	}

	return Sample_Group(iHandle, Age, Paused, pDevice, pContext);
}

// 호출 위치 · CEffect_Tool_V2::Update_Attach(Effect_Tool_V2.cpp)
// Found 값이 g_FreeGroups.end()와 같은 경우 이 단계에서 반환한다.
void CEffectV2Runtime::Set_GroupPaused(const uint32_t iHandle, const bool_t bPaused)
{
	const auto Found = g_FreeGroups.find(iHandle);

	if (Found == g_FreeGroups.end())
	{
		return;
	}

	Found->second.bPaused = bPaused;

	for (const SPAWNED_EFFECT& Effect : Found->second.Spawned)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto pObject = Effect.pObject.lock())
		{
			pObject->Set_PlaybackPaused(bPaused || Found->second.Playback.bExternalClock);
		}
	}
}

// 호출 위치 · CClientReplication::Stop_CombatObjectPresentation(ClientReplication.cpp)
// Found 값이 g_FreeGroups.end()와 같은 경우 이 단계에서 반환한다. g_FreeGroupTerminalFailures에서 iHandle에 해당하는 항목을 제거한다.
void CEffectV2Runtime::Stop_Group(const uint32_t iHandle)
{
	g_FreeGroupTerminalFailures.erase(iHandle);

	const auto Found = g_FreeGroups.find(iHandle);

	if (Found == g_FreeGroups.end())
	{
		return;
	}

	Kill_List(Found->second.Spawned);
	g_FreeGroups.erase(Found);
}

// 호출 위치 · CClientReplication::Update_CombatObjectPresentation(ClientReplication.cpp)
// Found 값이 g_FreeGroups.end()와 다른 경우 Found->second.fSeconds를 반환한다. 그 밖에는 -1.f를 반환한다.
f32_t CEffectV2Runtime::Group_Seconds(const uint32_t iHandle)
{
	const auto Found = g_FreeGroups.find(iHandle);

	return Found != g_FreeGroups.end() ? Found->second.fSeconds : -1.f;
}

// 호출 위치 · CClientReplication::Update_CombatObjectPresentation(ClientReplication.cpp)
// Terminal 값이 g_FreeGroupTerminalFailures.end()와 같은 경우 false를 반환한다. g_FreeGroupTerminalFailures에서 Terminal에 해당하는 항목을 제거한다.
bool_t CEffectV2Runtime::Consume_GroupFailure(const uint32_t iHandle, string& strOutFailure)
{
	strOutFailure.clear();

	const auto Active = g_FreeGroups.find(iHandle);

	if (Active != g_FreeGroups.end() && !Active->second.strFailure.empty())
	{
		strOutFailure = std::move(Active->second.strFailure);
		Active->second.strFailure.clear();
		return true;
	}

	const auto Terminal = g_FreeGroupTerminalFailures.find(iHandle);

	// 판단 1. g_FreeGroupTerminalFailures의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Terminal == g_FreeGroupTerminalFailures.end())
	{
		return false;
	}

	strOutFailure = std::move(Terminal->second);
	g_FreeGroupTerminalFailures.erase(Terminal);

	return true;
}

// 호출 위치 · CEffect_Tool_V2::Update_Attach(Effect_Tool_V2.cpp)
// 입력 fTimeDelta와 false, pDevice를 Advance_FreeGroupLanes에 전달한다.
void CEffectV2Runtime::Advance_FreeGroups(
	const f32_t fTimeDelta, const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext)
{
	Advance_FreeGroupLanes(false, fTimeDelta, pDevice, pContext);
}

// 호출 위치 · CScenePresentation::Update_World(ClientWorldFrame.cpp)
// 입력 fTimeDelta와 true, pDevice를 Advance_FreeGroupLanes에 전달한다.
void CEffectV2Runtime::Advance_ProductGroups(
	const f32_t fTimeDelta, const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext)
{
	for (auto& [key, state] : g_TargetStates)
	{
		(void)key;
		Advance_StageTails(state);
	}

	Advance_FreeGroupLanes(true, fTimeDelta, pDevice, pContext);
}
NS_END
