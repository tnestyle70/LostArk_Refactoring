#pragma once

#include "Client_Defines.h"
#include "EffectResourceCatalog.h"
#include "EffectV2_Document.h"
#include "EffectV2_Object.h"
#include "Engine_Defines.h"
#include "PhysicalResourceCatalog.h"
#include "KoukuSaydonCompositionDocument.h"
#include "ValtanDataFormat.h"
#include "Loading_BossValtanView.h"

NS_BEGIN(Engine)

class CCamera;
class CModel;
class CShader;

NS_END

NS_BEGIN(Client)

class CCharacterPreviewPanel;
class CKoukuSaydonPresentationPlayer;
class CEffectAuthoringV2Pane;
class CEffectAuthoringResourceTree;
class CEffectAuthoringSequencer;
class EFFECT_V2_CATALOG_SNAPSHOT;
struct COMPOSITION_ANIMATION_RESOURCE;
class CActorObject;
class CValtan;

class CEffect_Tool_V2 final
{
public:
	CEffect_Tool_V2(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CEffect_Tool_V2();

public:
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV2
	void Update_AuthoringWorkspace(float dt, bool active);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_EffectV2
	void Render();

public:
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	bool Consume_WorldMotionRequest(COMPOSITION_ANIMATION_RESOURCE& resource);
	using EFFECT_TYPE = EFFECT_V2_TYPE;

	enum class RESOURCE_SLOT : int32_t
	{
		MESH,
		BASE,
		NOISE,
		MASK,
		EMISSIVE,
		DISSOLVE,
		END
	};

	enum class RESOURCE_KIND : int32_t
	{
		TEXTURE,
		MODEL,
		END
	};

private:
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Load_TextureUsage에서 지역 선언에 쓰는 형식이다.
	struct TEXTURE_USAGE final
	{
		array<uint32_t, static_cast<size_t>(RESOURCE_SLOT::END)> Counts{};
		vector<string> Params;
	};

	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Advance_ResourceScan에서 eKind·pUsage 필드에 값을 기록한다.
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Advance_ResourceScan에서 pUsage 값을 읽는다.
	struct RESOURCE_ENTRY final
	{
		string strAssetId;
		string strDomain;
		string strFileName;
		// inventory 교체 때 준비하며 가시 행과 검색은 같은 문자열을 재사용한다.
		string strLowerFileName, strTileLabel, strUsageBadge;
		RESOURCE_KIND eKind = RESOURCE_KIND::TEXTURE;
		const TEXTURE_USAGE* pUsage = nullptr;
	};

	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Request_Preview에서 iHeight·iWidth 필드에 값을 기록한다.
	struct PREVIEW_ENTRY final
	{
		ComPtr<ID3D11ShaderResourceView> pTextureView;
		string strError;
		string strInfo;
		uint32_t iWidth = 0u;
		uint32_t iHeight = 0u;
	};

	using SLOT_BINDINGS = array<string, static_cast<size_t>(RESOURCE_SLOT::END)>;

	using PART_OVERRIDE = EFFECT_V2_PART_OVERRIDE;
	using PIVOT_ROTATION = CEffectV2Object::PIVOT_ROTATION;
	using EFFECT_BINDING = EFFECT_V2_BINDING;

	enum class PIVOT_MODE : int32_t
	{
		WORLD,
		TARGET_BONE,
		TARGET_BONE_FIXED,
		END
	};

	/* 도구의 패턴 타임라인에 놓인 서버 단계 하나다. iStartMs는 전체
	   타임라인에서의 시작이며 각 바인딩의 오프셋은 이 단계 안의 시각이다. */
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Build_ValtanTimeline에서 iDurationMs·iStartMs 필드에 값을 기록한다.
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow에서 strActionId 값을 읽는다.
	struct VALTAN_TIMELINE_STAGE final
	{
		string strActionId;
		string strStageId;
		string strStageKind;
		uint32_t iStartMs = 0u;
		uint32_t iDurationMs = 0u;
	};

	/* 쿠크 저작 애니메이션을 패턴 시간축에 배치한 항목 하나다. 이때
	   Occurrence.iStartOffsetMs는 패턴 시작 기준의 시각이다. */
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Build_KoukuTimeline에서 Occurrence·strStageId 필드에 값을 기록한다.
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Build_KoukuTimeline에서 Occurrence 값을 읽는다.
	struct KOUKU_TIMELINE_ROW final
	{
		string strStageId;
		string strStageKind;
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE Occurrence;
	};

public:
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Open_EffectV2
	void Configure_AuthoringWorkspace(shared_ptr<CCharacterPreviewPanel> panel, CKoukuSaydonPresentationPlayer* player);
	// 대표 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Deactivate_Authoring
	void Set_AuthoringPlayer(CKoukuSaydonPresentationPlayer* player);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV2
	void Set_AuthoringCamera(const shared_ptr<Engine::CCamera>& camera);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	bool Is_AuthoringPreviewActive() const;
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	bool Update_AuthoringPlacementInput(bool active);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_EffectV2
	bool Consume_AuthoringInteraction();
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Open_EffectV2
	// true 값을 m_bNativeRestorePending에 기록한다.
	void Activate();

	/* 창을 비활성화하면 생성한 미리보기 배우와 재생을 정리하고
	   편집 중인 슬롯·문서 초안은 보존한다. 레벨도
	   바뀌면 다음 Render 전에 이전 레벨에서 빌린 대상의
	   약한 참조를 무효화한다. */
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::On_LevelChanged
	void Deactivate();
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Release_PreviousLevelBindings
	void On_LevelChanged();
	/* 버전을 함께 표시하는 브라우저에서 V2 소유 키만 받는다.
	   개별 리소스와 그룹 파일의 형식은 V2 내부 로더가 해석한다. */
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	bool_t Open_Resource(const EFFECT_RESOURCE_KEY& Key);
	// 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Render_ToolContents
	bool_t Open_Attach(const EFFECT_RESOURCE_KEY& Key);
	// 소유 객체의 m_strDocumentStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringV2Pane::Render_ToolContents(EffectAuthoringV2Pane.cpp)
	const string& Document_Status() const
	{
		return m_strDocumentStatus;
	}

public:
	// 구성 패널에서도 같은 초안을 편집한다. 생성된 미리보기 객체가 없어도 CPU 쪽 값은
	// 바꿀 수 있으며 Render에서 보스 패턴 트리의 실행 권한을 다시 검사하지 않는다.
	// 독립 창과 Composition pane가 같은 프레임을 공유하므로 탐색·썸네일 예산을 한 번만 준비한다.
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Begin_CompositionFrame();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Resources
	void Render_CompositionResources(EFFECT_V2_DOCUMENT& document);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_TuningPanel
	void Render_DraftDetail(EFFECT_V2_DOCUMENT& document, const shared_ptr<CEffectV2Object>& preview = {});

private:
	// 리소스 키와 미리보기 선택
	static string Make_ParentKey(const EFFECT_RESOURCE_KEY& key);
	static bool Has_Texture(const EFFECT_V2_DOCUMENT& document, CEffectV2Object::TEXTURE_INPUT input);
	int32_t Find_ValtanPatternIndex(const string& patternId) const;
	static bool Compare_StartTime(const KOUKU_TIMELINE_ROW& left, const KOUKU_TIMELINE_ROW& right);

	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Scan_Resources();
	// UI thread에서 점진 탐색을 이어가며 성공한 후보만 기존 inventory와 교체한다.
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Begin_CompositionFrame
	void Advance_ResourceScan();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Advance_ResourceScan
	void Invalidate_ResourceFilters();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Advance_ResourceScan
	void Load_TextureUsage();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_ResourceBrowser
	void Rebuild_VisibleResources();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_SlotCards (반환값을 pPreview에 저장)
	const PREVIEW_ENTRY* Request_Preview(const string& strAssetId, RESOURCE_KIND eKind);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Request_Preview (OutTextureView에 Staged.pTextureView 전달)
	// ColorSRV의 값을 출력 참조 OutTextureView로 옮긴다.
	bool_t Create_ModelThumbnail(
		const std::filesystem::path& Path,
		ComPtr<ID3D11ShaderResourceView>& OutTextureView,
		string& strOutError,
		string& strOutInfo);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Create_ModelThumbnail
	static bool Include_Position(const float3_t& position, float3_t& minimum, float3_t& maximum);
	static bool_t Compute_SkinnedBounds(
		const std::filesystem::path& Path,
		const Engine::CModel& Model,
		float3_t& OutMinimum,
		float3_t& OutMaximum,
		string& strOutInfo);

	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Claim_AuthoringInteraction();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_AuthoringWorkspace();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_Attach
	bool_t Open_PreviewResource(const EFFECT_RESOURCE_KEY& Key);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	bool Capture_PreviewDocument(EFFECT_V2_DOCUMENT& document) const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	bool Restore_NativeDraft();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_TypeSelector();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_SlotCards();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_ResourceBrowser();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_PreviewPanel();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_CreatePanel();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_DocumentPanel();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_TuningPanel();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_CreatePanel
	bool_t Try_CreatePreview();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Load_Document
	bool_t Spawn_Preview(
		const CEffectV2Object::DESC& Desc, const vector<PART_OVERRIDE>& Parts, const string& strAnimationClip);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_GroupWindow
	void Scan_Documents();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Document
	static bool_t Read_DocumentSource(
		const std::filesystem::path& Path, string& strOutBytes, bool_t& bOutExists, string& strOutError);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DocumentPanel
	bool_t Save_Document();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_PreviewResource (strEffectId에 Key.strStableId 전달)
	bool_t Load_Document(const string& strEffectId);

	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_AttachWindow();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	bool_t Spawn_Target(const string& strArchetypeId);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	bool_t Spawn_NpcTarget(const string& strArchetypeId, const float3_t& vPosition);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	bool_t Spawn_VehicleTarget(const string& strArchetypeId, const float3_t& vPosition);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	bool_t Spawn_ValtanTarget(const float3_t& vPosition);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	bool_t Attach_ArenaBossTarget(const string& strArchetypeId, float3_t& OutPosition);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target (strAssetName에 pKouku->pAssetName 전달)
	bool_t Spawn_PreviewBodyTarget(
		const string& strAssetName, const string& strBindingArchetypeId, const float3_t& vPosition);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	bool_t Resolve_TargetView(EFFECT_V2_TARGET_VIEW& OutView) const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_NpcTarget
	void Play_TargetClip(const char_t* pClipName, bool_t bLoop);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	void Render_ValtanPatternSection();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Try_LocateValtanStage
	bool_t Ensure_ValtanTree();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	bool_t Reload_ValtanTree(bool_t bResetAutomaticRetryBudget);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Reload_ValtanTree
	bool_t Schedule_ValtanTreeReloadRetry();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Try_LocateValtanStage
	bool_t Build_ValtanTimeline(const VALTAN_PATTERN_VIEW& Pattern, VALTAN_PATTERN_PREVIEW_PATH ePath);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	bool_t Try_ResolveValtanTimelineStage(uint32_t iTimelineMs, size_t& iOutStage, uint32_t& iOutStageOffsetMs) const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_ValtanTimeline
	bool_t Apply_ValtanTimeline(f32_t fSeconds, bool_t bForceEdge);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ValtanTimeline(f32_t fTimeDelta);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	void Stop_ValtanTimeline();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow (strActionId에 Binding.strStage 전달)
	bool_t Try_LocateValtanStage(const string& strActionId, uint32_t iOffsetMs);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_ValtanPatternSection
	bool_t Try_PlayValtanServerPattern();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Update_ValtanServerPatternStatus();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	void Render_KoukuPatternSection();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_KoukuPatternSection
	bool_t Ensure_KoukuComposition(bool_t bForceReload);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_KoukuPatternSection
	bool_t Build_KoukuTimeline(const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Apply_KoukuTimeline
	bool_t Try_ResolveKoukuTimelineRow(uint32_t iTimelineMs, size_t& iOutRow, uint32_t& iOutClipMs) const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_KoukuTimeline
	void Apply_KoukuTimeline(f32_t fSeconds);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_KoukuTimeline(f32_t fTimeDelta);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	void Stop_KoukuTimeline();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	void Despawn_Target();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	void Move_Target(const float3_t& vPosition, f32_t fYawDegrees);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_Attach(f32_t fTimeDelta);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	void Snap_PivotToTarget();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	bool_t Save_Bindings();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	bool_t Load_Bindings(const string& strArchetypeId);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	void Render_GroupWindow();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_GroupWindow
	void Scan_Groups();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_PreviewResource (strGroupId에 Key.strStableId 전달)
	bool_t Load_Group(const string& strGroupId);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Group
	string Make_GroupChildId() const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_GroupWindow
	bool_t Save_Group();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	bool_t Play_GroupPreview();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	void Stop_GroupPreview();
	/* 타임라인에 표시하고 재생 커서의 이동을 제한할 저작 구간 전체의 길이다. */
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	uint32_t Group_TimelineEndMs() const;
	/* 자식 하나의 종료 시각을 구한다. 지속시간이 0이면 리소스 고유 수명을 쓴다. 반복·무한
	   리소스는 자연 종료가 없어 전체 구간 계산에는 시작 시각만 반영한다. */
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Group_TimelineEndMs
	uint32_t Group_ChildEndMs(const EFFECT_V2_GROUP_CHILD& Child) const;
	/* 일시정지 중의 편집 결과가 바로 보이도록 커서를 옮기고 재생 중인 트랙을 한
	   번 샘플한다. 미리보기 핸들이 없으면 처리할 대상도 없다. */
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_GroupTimeline
	void Seek_GroupPreview(f64_t fClockMs);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_GroupWindow
	void Render_GroupTimeline(uint32_t iEndMs);

	// 같은 프레임의 그리기와 마우스 입력은 동일한 원점과 너비를 쓴다.
	struct TIMELINE_SCALE final
	{
		int32_t To_Milliseconds(f32_t x) const;
		f32_t To_Pixel(uint32_t timeMs) const;
		f32_t originX;
		f32_t width;
		f32_t durationMs;
	};
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	bool_t Resolve_GroupPreviewBasePivot(float4x4_t& OutPivot);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	float4x4_t Composed_GroupPreviewPivot(const float4x4_t& BasePivot) const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_NpcTarget (strModelAssetId에 pDefinition->modelAssetId 전달)
	// 출력 OutNames의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	static bool_t Collect_BoneNames(const string& strModelAssetId, vector<string>& OutNames);

	SLOT_BINDINGS& Current_Bindings();
	string& Current_SlotAssetId();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render
	bool_t Slot_VisibleForType(RESOURCE_SLOT eSlot) const;

	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_SlotCards
	static RESOURCE_KIND Slot_Kind(RESOURCE_SLOT eSlot);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Advance_ResourceScan (반환값을 domain에 저장)
	static string Domain_FromRelativePath(const std::filesystem::path& EffectRelative);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_SlotCards
	static const char* Type_Label(EFFECT_TYPE eType);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_SlotCards
	static const char* Slot_Label(RESOURCE_SLOT eSlot);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_SlotCards
	static const char* Slot_Description(RESOURCE_SLOT eSlot);

private:
	shared_ptr<CCharacterPreviewPanel> m_pAuthoringPanel;
	unique_ptr<CEffectAuthoringV2Pane> m_pAuthoringPane;
	unique_ptr<CEffectAuthoringResourceTree> m_pAuthoringResources;
	unique_ptr<CEffectAuthoringSequencer> m_pAuthoringSequencer;
	unordered_map<string, string> m_AuthoringParents;
	EFFECT_RESOURCE_KEY m_AuthoringPreviousKey;
	uint64_t m_iAuthoringPreviewGeneration = 0u;
	bool m_bAuthoringInteraction = false;
	bool m_bNativeWindows = true, m_bNativeRestorePending = false;
	optional<EFFECT_V2_DOCUMENT> m_PreservedNativeDraft;
	bool m_bPreservedNativeHidden = false;
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	shared_ptr<Engine::CShader> m_pModelShader;
	shared_ptr<Engine::CShader> m_pAnimModelShader;

	EFFECT_TYPE m_eType = EFFECT_TYPE::MESH;
	RESOURCE_SLOT m_eSelectedSlot = RESOURCE_SLOT::BASE;
	RESOURCE_SLOT m_eCompositionSelectedSlot = RESOURCE_SLOT::BASE;
	array<SLOT_BINDINGS, static_cast<size_t>(EFFECT_TYPE::END)> m_SlotBindings;

	bool_t m_bScanned = false;
	// 두 pane가 같은 소유자를 사용한다. 탐색 중에도 이전 목록과 선택 binding은 유지한다.
	CPhysicalResourceScan m_ResourceScan;
	bool m_bResourceScanRunning = false;
	int m_iPreparedResourceFrame = -1;
	vector<RESOURCE_ENTRY> m_Resources;
	vector<string> m_Domains;
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Rebuild_VisibleResources에서 bDirty 필드에 값을 기록한다.
	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_ResourceBrowser에서 Indices 값을 읽는다.
	struct RESOURCE_FILTER_VIEW final
	{
		vector<size_t> Indices;
		bool bDirty = true;
	};
	// MODEL/TEXTURE를 번갈아 표시해도 전체 inventory를 다시 검색하지 않는다.
	// index의 owner는 m_Resources이며 성공한 scan commit에서 모든 view를 무효화한다.
	array<RESOURCE_FILTER_VIEW, static_cast<size_t>(RESOURCE_KIND::END)> m_ResourceViews;
	string m_strDomainFilter;
	char m_szNameFilter[128] = {};
	unordered_map<string, TEXTURE_USAGE> m_TextureUsage;
	string m_strUsageStatus;

	unordered_map<string, PREVIEW_ENTRY> m_Previews;
	uint32_t m_iLoadsThisFrame = 0u;

	weak_ptr<CEffectV2Object> m_pPreview;
	EFFECT_TYPE m_ePreviewType = EFFECT_TYPE::MESH;
	bool_t m_bPreviewPrototypeRegistered = false;
	bool_t m_bTuningWindowOpen = false;
	string m_strPreviewStatus;

	char m_szEffectId[96] = {};
	vector<string> m_Documents;
	bool_t m_bDocumentsScanned = false;
	string m_strDocumentStatus;
	string m_strLoadedDocumentId;
	string m_strLoadedDocumentDisplayName;
	string m_strLoadedDocumentBytes;

	bool_t m_bAttachWindowOpen = false;
	EFFECT_V2_TARGET m_Target;
	string m_strTargetArchetypeId;
	string m_strSelectedArchetypeId;
	float3_t m_vTargetPosition = {0.f, 0.f, 0.f};
	f32_t m_fTargetYawDegrees = 0.f;
	vector<string> m_TargetBoneNames;
	bool_t m_bTargetClipLoop = true;
	bool_t m_bRuntimeOnTarget = false;
	bool_t m_bTargetBorrowed = false;
	f32_t m_fTargetLastClipSeconds = -1.f;
	PIVOT_MODE m_ePivotMode = PIVOT_MODE::WORLD;
	PIVOT_ROTATION m_ePivotRotation = PIVOT_ROTATION::TARGET_YAW;
	string m_strPivotBone;
	int32_t m_iSpawnFrame = 0;
	float3_t m_vBindingOffset = {0.f, 0.f, 0.f};
	f32_t m_fBindingYawDegrees = 0.f;
	vector<EFFECT_BINDING> m_Bindings;
	string m_strAttachStatus;

	bool_t m_bGroupWindowOpen = false;
	bool_t m_bGroupsScanned = false;
	vector<string> m_Groups;
	/* Data Files에서 탐색을 요청할 때 한 번 읽어 둔다. 매 프레임 계층을
	   그릴 때는 그룹 파일을 다시 열지 않는다. */
	vector<EFFECT_V2_GROUP> m_GroupLibrary;
	EFFECT_V2_GROUP m_Group;
	char m_szGroupId[96] = {};
	string m_strBindingGroupId;
	uint32_t m_iGroupPreviewHandle = 0u;
	float4x4_t m_GroupPreviewBasePivot = {
		1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
	bool_t m_bGroupPreviewLoop = false;
	/* 도구가 그룹 시계를 소유해 편집 중에도 일시정지한 자세를 유지한다.
	   런타임은 전달받은 시각을 샘플하며 렌더에서 별도로 전진시키지 않는다.
	   단위는 자식의 Start·Duration과 같은 밀리초다. */
	f64_t m_fGroupClockMs = 0.0;
	bool_t m_bGroupPreviewPaused = false;
	/* 편집하거나 시간축을 끈 프레임에 표시해 둔다. Update는
	   멈춘 시각을 한 번만 다시 샘플한다. */
	bool_t m_bGroupPreviewResample = false;
	/* 마우스를 누르는 동안 끌고 있는 자식의 인덱스와 잡은
	   막대 가장자리를 보관한다. */
	size_t m_iGroupDragChild = static_cast<size_t>(-1);
	int32_t m_iGroupDragEdge = 0;
	int32_t m_iGroupDragGrabMs = 0;
	string m_strGroupStatus;

	VALTAN_PATTERN_TREE_VIEW m_ValtanTree;
	VALTAN_VIEW_ADMISSION m_eValtanTreeAdmission = VALTAN_VIEW_ADMISSION::UNLOADED;
	bool_t m_bValtanTreeLoadAttempted = false;
	bool_t m_bValtanTreeReloadRetryPending = false;
	double m_dNextValtanTreeReloadRetrySeconds = 0.0;
	uint32_t m_iValtanTreeAutomaticRetryCount = 0u;
	string m_strValtanTreeStatus;
	vector<const VALTAN_PATTERN_VIEW*> m_ValtanPatterns;
	int32_t m_iValtanPatternSelection = -1;
	VALTAN_PATTERN_PREVIEW_PATH m_eValtanPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	vector<VALTAN_TIMELINE_STAGE> m_ValtanTimeline;
	uint32_t m_iValtanTimelineDurationMs = 0u;
	bool_t m_bValtanTimelineActive = false;
	bool_t m_bValtanTimelinePaused = false;
	bool_t m_bValtanTimelineLoop = true;
	f32_t m_fValtanTimelineSeconds = 0.f;
	size_t m_iValtanTimelineStage = static_cast<size_t>(-1);
	int32_t m_iValtanSpawnTimelineMs = 0;
	string m_strValtanServerPatternStatus;

	CKoukuSaydonCompositionDocument m_KoukuComposition;
	bool_t m_bKoukuCompositionLoadAttempted = false;
	string m_strKoukuCompositionStatus;
	int32_t m_iKoukuPatternSelection = -1;
	vector<KOUKU_TIMELINE_ROW> m_KoukuTimeline;
	uint32_t m_iKoukuTimelineDurationMs = 0u;
	bool_t m_bKoukuTimelineActive = false;
	bool_t m_bKoukuTimelinePaused = false;
	bool_t m_bKoukuTimelineLoop = true;
	f32_t m_fKoukuTimelineSeconds = 0.f;
	size_t m_iKoukuTimelineRow = static_cast<size_t>(-1);
	int32_t m_iKoukuSpawnTimelineMs = 0;

	bool_t m_bTestOrbit = false;
	float3_t m_vTestOrbitCenter = {0.f, 0.f, 0.f};
	f32_t m_fTestOrbitRadius = 1.f;
	f32_t m_fTestOrbitSpeed = 2.f;
	f32_t m_fTestOrbitAngle = 0.f;

	string m_strStatus;

};

NS_END
