#include "Effect_Tool_V2.h"
#include "Client_StdDefines.h"
#include "ValtanPatternTree.h"
#include "imgui.h"
#include "Engine_VertexTypes.h"
#include "CharacterPreviewPanel.h"
#include "EffectAuthoringV2Pane.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectAuthoringSequencer.h"
#include "ActorCatalog.h"
#include "AnimationPreviewAssets.h"
#include "AnimationTargetService.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "BinaryAsset/ModelAssetData.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "Character.h"
#include "DataJson.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Object.h"
#include "EffectV2_Runtime.h"
#include "GameInstance.h"
#include "ClientDeveloperTools.h"
#include "Model.h"
#include "ActorObject.h"
#include "KoukuSaydon.h"
#include "EstherSummon.h"
#include "ModelPreviewActor.h"
#include "Loading_Npc.h"
#include "Loading_Vehicle.h"
#include "Part_Body.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "PhysicalResourceCatalog.h"
#include "Profiler.h"
#include "Shader.h"
#include "Valtan.h"
#include "ValtanPatternTestService.h"
#include "Loading_BossValtan.h"
#include "DirectXTK/DDSTextureLoader.h"
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ranges>

static constexpr const wchar_t* EFFECT_V2_PREVIEW_LAYER_TAG = L"Layer_EffectPreviewV2";

static constexpr uint32_t MAX_PREVIEW_LOADS_PER_FRAME = 2u;
static constexpr size_t MAX_PREVIEW_DIMENSION = 512u;
static constexpr uint32_t MODEL_THUMBNAIL_SIZE = 128u;
static constexpr float SLOT_CARD_SIZE = 96.f;
static constexpr float BROWSER_TILE_SIZE = 80.f;
static constexpr float PREVIEW_PANEL_SIZE = 256.f;
static constexpr double VALTAN_TREE_RELOAD_RETRY_SECONDS = 0.25;
static constexpr uint32_t VALTAN_TREE_MAX_AUTOMATIC_RETRY_COUNT = 3u;

static constexpr const char* ASSET_KIND_FOLDERS[] = {"meshes", "textures", "models", "animations", "vectorfields"};

static char Lowercase_Character(const char Character)
{
	return static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));
}

// 대표 호출 위치 · CEffect_Tool_V2::Advance_ResourceScan (Value에 asset.fileName 전달)
// 문자열 각 문자를 소문자로 변환해 폴더·에셋 이름 분류에 쓸 값을 반환한다.
static string To_Lower(string Value)
{
	std::transform(Value.begin(), Value.end(), Value.begin(), Lowercase_Character);
	return Value;
}

// 호출 위치 · CEffect_Tool_V2::Domain_FromRelativePath
// 폴더 이름을 소문자로 통일해 지원하는 에셋 종류 폴더 목록에 있는지 검사한다.
static bool_t Is_AssetKindFolder(const string& strName)
{
	const string Lower = To_Lower(strName);

	// 판단 1. ASSET_KIND_FOLDERS의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const char* pFolder : ASSET_KIND_FOLDERS)
	{
		if (Lower == pFolder)
		{
			return true;
		}
	}

	return false;
}

// 대표 호출 위치 · CEffect_Tool_V2::Save_Group
// 호출자가 이 항목을 구분하거나 표시할 때 사용하는 고정 문자열 " Saved source; the next preview or occurrence reloads its selected resources."를 반환한다.
static string Refresh_EffectV2AfterSave()
{
	Client::CEffectV2Runtime::Invalidate_Caches();
	return " Saved source; the next preview or occurrence reloads its selected resources.";
}

NS_BEGIN(Client)

// V2 이펙트 저작 도구에서 사용할 D3D 장치·컨텍스트 COM 참조를 인계받는다.
// 생성 위치 · CToolWorkspace::Open_EffectV2(ToolWorkspace.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffect_Tool_V2::CEffect_Tool_V2(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice(std::move(pDevice)), m_pContext(std::move(pContext))
{
}

CEffect_Tool_V2::~CEffect_Tool_V2()
{
	Deactivate();
}

// 파일 ID가 같아도 그룹과 단일 리소스는 서로 다른 부모를 가질 수 있다.
string CEffect_Tool_V2::Make_ParentKey(const EFFECT_RESOURCE_KEY& key)
{
	return std::to_string(static_cast<int>(key.eOwnerKind)) + ":" + key.strStableId;
}

bool CEffect_Tool_V2::Has_Texture(const EFFECT_V2_DOCUMENT& document, CEffectV2Object::TEXTURE_INPUT input)
{
	return !document.Desc.TextureAssetIds[static_cast<size_t>(input)].empty();
}

int32_t CEffect_Tool_V2::Find_ValtanPatternIndex(const string& patternId) const
{
	// 판단 1. 조건을 만족한 시점의 반환값은 static_cast<int32_t>(index)이다. 끝까지 순회한 뒤의 반환값은 -1이다.
	for (size_t index = 0; index < m_ValtanPatterns.size(); ++index)
	{
		const auto* pattern = m_ValtanPatterns[index];

		if (pattern && pattern->strPatternId == patternId)
		{
			return static_cast<int32_t>(index);
		}
	}

	return -1;
}

bool CEffect_Tool_V2::Compare_StartTime(const KOUKU_TIMELINE_ROW& left, const KOUKU_TIMELINE_ROW& right)
{
	return left.Occurrence.iStartOffsetMs < right.Occurrence.iStartOffsetMs;
}

void CEffect_Tool_V2::Update_AuthoringWorkspace(float dt, bool active)
{
	if (!m_pAuthoringSequencer || !m_pAuthoringPane)
	{
		return;
	}

	m_pAuthoringSequencer->Update(dt, active);

	// 판단 1. V2 편집 창의 변경 세대와 선택 리소스를 맞추고 재생 요청은 미리보기에, 저장된 리소스는 저작 트리에 연결한다.
	if (active && m_pAuthoringSequencer->Is_Active() &&
		m_iAuthoringPreviewGeneration != m_pAuthoringPane->Edit_Generation() && !ImGui::IsAnyItemActive())
	{
		m_iAuthoringPreviewGeneration = m_pAuthoringPane->Edit_Generation();
		(void)m_pAuthoringSequencer->Refresh_Effects();
	}

	const auto current = m_pAuthoringPane->Current_Key();

	if (current.Is_Valid() && !(current == m_AuthoringPreviousKey))
	{
		const auto previous = m_AuthoringParents.find(Make_ParentKey(m_AuthoringPreviousKey));

		if (!m_AuthoringParents.contains(Make_ParentKey(current)) && previous != m_AuthoringParents.end())
		{
			m_AuthoringParents.emplace(Make_ParentKey(current), previous->second);
		}

		m_AuthoringPreviousKey = current;
	}

	EFFECT_RESOURCE_KEY play;
	string child;

	if (active && m_pAuthoringPane->Consume_Play(play, child))
	{
		(void)m_pAuthoringSequencer->Preview(play, m_pAuthoringPane->DurationMs());
	}

	EFFECT_RESOURCE_KEY saved;
	string name;

	if (m_pAuthoringPane->Consume_Saved(saved, name))
	{
		string status;
		(void)m_pAuthoringResources->Attach_Saved(
			saved.eOwnerKind,
			saved.strStableId,
			name,
			m_AuthoringParents[Make_ParentKey(saved)],
			status);
		m_pAuthoringResources->Set_Status(status);

		if (m_pAuthoringSequencer->Is_Active() && m_pAuthoringSequencer->Uses_Resource(saved))
		{
			(void)m_pAuthoringSequencer->Refresh_Effects(&saved);
		}
	}
}

// 현재 도구 창에 “Effect Resource Library”, “EffectToolV2Body” 항목을 구성해 표시한다.
void CEffect_Tool_V2::Render()
{
	Begin_CompositionFrame();
	Render_AuthoringWorkspace();

	if (m_bNativeRestorePending)
	{
		m_bNativeRestorePending = false;

		if (m_PreservedNativeDraft && m_pPreview.expired())
		{
			(void)Restore_NativeDraft();
		}
	}

	if (!m_bNativeWindows)
	{
		Update_Attach(ImGui::GetIO().DeltaTime);
		Render_AttachWindow();
		return;
	}

	if (m_bValtanTreeReloadRetryPending && ImGui::GetTime() >= m_dNextValtanTreeReloadRetrySeconds)
	{
		(void)Reload_ValtanTree(false);
	}

	Update_ValtanServerPatternStatus();

	if (!m_bScanned)
	{
		Scan_Resources();
	}

	if (!Slot_VisibleForType(m_eSelectedSlot))
	{
		m_eSelectedSlot = RESOURCE_SLOT::BASE;
	}

	const bool libraryVisible = ImGui::Begin("Effect Resource Library");

	Claim_AuthoringInteraction();

	if (libraryVisible)
	{
		Render_TypeSelector();
		ImGui::Separator();
		Render_SlotCards();
		ImGui::Separator();

		// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable("EffectToolV2Body", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
		{
			ImGui::TableSetupColumn("Resources", ImGuiTableColumnFlags_WidthStretch, 0.62f);
			ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch, 0.38f);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			Render_ResourceBrowser();
			ImGui::TableSetColumnIndex(1);
			Render_PreviewPanel();
			ImGui::Separator();
			Render_CreatePanel();
			ImGui::Separator();
			Render_DocumentPanel();
			ImGui::EndTable();
		}

		if (!m_strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strStatus.c_str());
		}
	}

	ImGui::End();

	Update_Attach(ImGui::GetIO().DeltaTime);
	Render_TuningPanel();
	Render_AttachWindow();
	Render_GroupWindow();
}

// panel의 내용을 m_pAuthoringPanel로 이동해 보관한다. 입력 player를 m_pAuthoringSequencer->Set_Player에 전달한다.
void CEffect_Tool_V2::Configure_AuthoringWorkspace(
	shared_ptr<CCharacterPreviewPanel> panel, CKoukuSaydonPresentationPlayer* player)
{
	m_pAuthoringPanel = std::move(panel);

	if (!m_pAuthoringPane)
	{
		m_pAuthoringPane = std::make_unique<CEffectAuthoringV2Pane>(*this);
	}

	if (!m_pAuthoringResources)
	{
		m_pAuthoringResources = std::make_unique<CEffectAuthoringResourceTree>(EFFECT_RESOURCE_OWNER_KIND::V2_LEAF);
	}

	if (!m_pAuthoringSequencer)
	{
		m_pAuthoringSequencer = std::make_unique<CEffectAuthoringSequencer>(
			m_pDevice,
			m_pContext,
			m_pAuthoringPanel,
			"effect.sequence.v2.default");
		m_pAuthoringSequencer->Set_V2Pane(*m_pAuthoringPane);
	}

	m_pAuthoringSequencer->Set_Player(player);
}

// 입력 player를 m_pAuthoringSequencer->Set_Player에 전달한다.
void CEffect_Tool_V2::Set_AuthoringPlayer(CKoukuSaydonPresentationPlayer* player)
{
	if (m_pAuthoringSequencer)
	{
		m_pAuthoringSequencer->Set_Player(player);
	}
}

// 입력 camera를 m_pAuthoringSequencer->Set_Camera에 전달한다.
void CEffect_Tool_V2::Set_AuthoringCamera(const shared_ptr<Engine::CCamera>& camera)
{
	if (m_pAuthoringSequencer)
	{
		m_pAuthoringSequencer->Set_Camera(camera);
	}
}

// V2 저작 시퀀서가 연결돼 있고 실제 재생이 활성일 때만 저작 미리보기가 켜졌다고 반환한다.
bool CEffect_Tool_V2::Is_AuthoringPreviewActive() const
{
	return m_pAuthoringSequencer && m_pAuthoringSequencer->Is_Active();
}

// 직접 호출 · CDevTool_Manager::Update_FrameInput(AuthoringFrame.cpp)
// 입력 active를 m_pAuthoringSequencer->Update_PreviewPlacementInput에 전달한다.
bool CEffect_Tool_V2::Update_AuthoringPlacementInput(const bool active)
{
	return m_pAuthoringSequencer && m_pAuthoringSequencer->Update_PreviewPlacementInput(active);
}

// false 값을 m_bAuthoringInteraction에 기록한다.
bool CEffect_Tool_V2::Consume_AuthoringInteraction()
{
	const bool interaction = m_bAuthoringInteraction;

	m_bAuthoringInteraction = false;

	const bool sequenceInteraction = m_pAuthoringSequencer && m_pAuthoringSequencer->Consume_InteractionRequest();

	return interaction || sequenceInteraction;
}

void CEffect_Tool_V2::Activate()
{
	m_bNativeRestorePending = true;
}

void CEffect_Tool_V2::Deactivate()
{
	if (m_pAuthoringSequencer)
	{
		m_pAuthoringSequencer->Stop();
	}

	EFFECT_V2_DOCUMENT nativeDraft;

	if (Capture_PreviewDocument(nativeDraft))
	{
		m_PreservedNativeDraft = std::move(nativeDraft);

		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (auto preview = m_pPreview.lock())
		{
			m_bPreservedNativeHidden = preview->Is_Hidden();
		}
	}

	m_bNativeRestorePending = false;
	Stop_GroupPreview();
	Stop_ValtanTimeline();
	Stop_KoukuTimeline();
	m_bTestOrbit = false;

	if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock())
	{
		pPreview->Clear_FollowTarget();
		pPreview->Set_Hidden(true);
		pPreview->Finish();
		CGameInstance::Get().Remove_GameObject_from_Layer(
			CGameInstance::Get().Get_CurrentLevelID(),
			EFFECT_V2_PREVIEW_LAYER_TAG,
			pPreview);
	}

	m_pPreview.reset();
	Despawn_Target();
	m_fTargetLastClipSeconds = -1.f;
	m_strPreviewStatus = "Effect Resource library hidden: active preview/playback released; authored draft preserved.";
}

// m_TargetBoneNames에 보관한 항목을 비운다. m_Target에 Reset를 호출해 내부 상태를 초기화한다.
void CEffect_Tool_V2::On_LevelChanged()
{
	Deactivate();
	m_Target.Reset();
	m_TargetBoneNames.clear();
	m_strAttachStatus = "Level changed: spawn a new preview target in the active Level.";
}

bool_t CEffect_Tool_V2::Open_Resource(const EFFECT_RESOURCE_KEY& Key)
{
	// 판단 1. m_pAuthoringPane의 멤버 Open에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pAuthoringPane)
	{
		m_strDocumentStatus = "Open Effect Tool V2 before selecting its document.";
		return false;
	}

	const bool opened = m_pAuthoringPane->Open(Key);

	m_strDocumentStatus = m_pAuthoringPane->Status();

	return opened;
}

// 동일 editor의 native/Composition 호출은 한 ImGui 프레임에 탐색과 로드 예산을 공유한다.
void CEffect_Tool_V2::Begin_CompositionFrame()
{
	const int iFrame = ImGui::GetFrameCount();

	if (m_iPreparedResourceFrame == iFrame)
	{
		return;
	}

	m_iPreparedResourceFrame = iFrame;
	m_iLoadsThisFrame = 0u;
	Advance_ResourceScan();
}

// 최초 요청과 Rescan은 iterator만 시작한다. 전체 디렉터리를 한 UI 프레임에서 소진하지 않는다.
void CEffect_Tool_V2::Scan_Resources()
{
	if (m_bResourceScanRunning)
	{
		return;
	}

	m_bScanned = true;
	m_bResourceScanRunning = m_ResourceScan.Begin({"Effect"}, m_strStatus);
}

// Begin_CompositionFrame만 호출하므로 두 pane가 열려도 프레임당 Advance는 한 번이다.
// 실패 시 현재 목록을 보존하고, 완료된 metadata만 교체해 검색 index와 usage 포인터를 함께 갱신한다.
void CEffect_Tool_V2::Advance_ResourceScan()
{
	if (!m_bResourceScanRunning)
	{
		return;
	}

	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectToolV2.ResourceScanStep");
	if (!m_ResourceScan.Advance())
	{
		return;
	}

	m_bResourceScanRunning = false;
	vector<PHYSICAL_RESOURCE_ASSET> physical;

	if (!m_ResourceScan.Commit(physical, m_strStatus))
	{
		return;
	}

	vector<RESOURCE_ENTRY> Resources;
	Resources.reserve(physical.size());
	set<string> Domains;
	size_t iTextures = 0u;
	size_t iModels = 0u;

	// 판단 1. Resources에 넣을 값은 physical의 각 항목에서 가져온다.
	for (const auto& asset : physical)
	{
		const auto relative = std::filesystem::path(asset.assetId).lexically_relative("Effect");
		const auto domain = Domain_FromRelativePath(relative);

		if (domain.empty())
		{
			continue;
		}

		const auto kind = PHYSICAL_RESOURCE_KIND::TEXTURE == asset.kind ? RESOURCE_KIND::TEXTURE : RESOURCE_KIND::MODEL;
		Domains.insert(domain);
		(RESOURCE_KIND::TEXTURE == kind ? iTextures : iModels)++;
		RESOURCE_ENTRY Entry;
		Entry.strAssetId = asset.assetId;
		Entry.strDomain = domain;
		Entry.strFileName = asset.fileName;
		Entry.strLowerFileName = To_Lower(asset.fileName);
		Entry.strTileLabel = asset.fileName.size() > 12u ? asset.fileName.substr(0u, 10u) + ".." : asset.fileName;
		Entry.eKind = kind;
		Resources.push_back(std::move(Entry));
	}

	// 공용 scanner의 Commit은 asset ID 순서다. 필터링한 부분열도 그 순서를 보존한다.
	m_Resources = std::move(Resources);
	m_Domains.assign(Domains.begin(), Domains.end());
	Load_TextureUsage();
	size_t iWithUsage = 0u;

	for (RESOURCE_ENTRY& Entry : m_Resources)
	{
		if (RESOURCE_KIND::TEXTURE != Entry.eKind)
		{
			continue;
		}

		const auto Iterator = m_TextureUsage.find(Entry.strLowerFileName);
		Entry.pUsage = m_TextureUsage.end() == Iterator ? nullptr : &Iterator->second;
		iWithUsage += nullptr != Entry.pUsage ? 1u : 0u;

		// 판단 2. Entry.pUsage의 멤버 Counts에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == Entry.pUsage)
		{
			continue;
		}

		for (int32_t iSlot = static_cast<int32_t>(RESOURCE_SLOT::BASE);
			 iSlot < static_cast<int32_t>(RESOURCE_SLOT::END);
			 ++iSlot)
		{
			const uint32_t iCount = Entry.pUsage->Counts[static_cast<size_t>(iSlot)];

			if (0u == iCount)
			{
				continue;
			}

			if (!Entry.strUsageBadge.empty())
			{
				Entry.strUsageBadge += ' ';
			}

			Entry.strUsageBadge += Slot_Label(static_cast<RESOURCE_SLOT>(iSlot))[0];
			Entry.strUsageBadge += std::to_string(iCount);
		}
	}

	Invalidate_ResourceFilters();
	m_strStatus = "Scanned " + std::to_string(iTextures) + " DDS (" + std::to_string(iWithUsage) +
				  " with slot usage), " + std::to_string(iModels) + " WModel in " + std::to_string(m_Domains.size()) +
				  " domains. " + m_strUsageStatus;
}

// 캐시한 모든 리소스 필터 뷰를 dirty로 표시해 다음 조회에서 목록을 다시 계산하게 한다.
void CEffect_Tool_V2::Invalidate_ResourceFilters()
{
	for (RESOURCE_FILTER_VIEW& View : m_ResourceViews)
	{
		View.bDirty = true;
	}
}

// Path 경로를 바이너리 스트림 File으로 열어 읽는다.
void CEffect_Tool_V2::Load_TextureUsage()
{
	m_TextureUsage.clear();

	const std::filesystem::path Path = CProjectDataRoot::Resolve(L"Effects/V2/TextureSlotUsage.v1.json");
	ifstream File(Path, std::ios::binary);

	if (!File)
	{
		m_strUsageStatus = "TextureSlotUsage.v1.json not found.";
		return;
	}

	const string Text{std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE Root;
	string Error;

	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		m_strUsageStatus = "TextureSlotUsage parse failed: " + Error;
		return;
	}

	const DATA_JSON_VALUE* pVersion = Root.Find("formatVersion");
	const DATA_JSON_VALUE* pTextures = Root.Find("textures");

	if (nullptr == pVersion || !pVersion->Is_Number() || 1 != static_cast<int32_t>(pVersion->Get_Number()) ||
		nullptr == pTextures || !pTextures->Is_Object())
	{
		m_strUsageStatus = "TextureSlotUsage has an unsupported format.";
		return;
	}

	// 판단 1. Usage.Params에 넣을 값은 pTextures->Get_ObjectInsertionOrder()의 각 항목에서 가져온다.
	for (const string& Name : pTextures->Get_ObjectInsertionOrder())
	{
		const DATA_JSON_VALUE* pEntry = pTextures->Find(Name);

		// 판단 1-1. pEntry의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pEntry || !pEntry->Is_Object())
		{
			continue;
		}

		TEXTURE_USAGE Usage;

		for (int32_t iSlot = static_cast<int32_t>(RESOURCE_SLOT::BASE);
			 iSlot < static_cast<int32_t>(RESOURCE_SLOT::END);
			 ++iSlot)
		{
			const DATA_JSON_VALUE* pCount = pEntry->Find(To_Lower(Slot_Label(static_cast<RESOURCE_SLOT>(iSlot))));

			// 판단 1-2. pCount의 JSON 태그를 검사한 뒤 Get_Number로 값을 읽는다.
			if (nullptr != pCount && pCount->Is_Number())
			{
				Usage.Counts[static_cast<size_t>(iSlot)] = static_cast<uint32_t>((std::max)(0.0, pCount->Get_Number()));
			}
		}

		if (const DATA_JSON_VALUE* pParams = pEntry->Find("params"); nullptr != pParams && pParams->Is_Array())
		{
			// 판단 1-3. Usage.Params에 넣을 값은 pParams->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& Param : pParams->Get_Array())
			{
				// 판단 1-3-1. Param의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
				if (Param.Is_String())
				{
					Usage.Params.push_back(Param.Get_String());
				}
			}
		}

		m_TextureUsage.emplace(To_Lower(Name), std::move(Usage));
	}

	m_strUsageStatus = "Slot usage: " + std::to_string(m_TextureUsage.size()) + " textures.";
}

// Filter를 키로 LowerName에서 대상 항목을 찾아 이후 처리 대상을 결정한다.
void CEffect_Tool_V2::Rebuild_VisibleResources()
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectToolV2.ResourceFilter");
	const RESOURCE_KIND eKind = Slot_Kind(m_eSelectedSlot);
	RESOURCE_FILTER_VIEW& View = m_ResourceViews[static_cast<size_t>(eKind)];
	View.bDirty = false;
	View.Indices.clear();

	const string Filter = To_Lower(m_szNameFilter);
	const bool_t bDedupeByName = m_strDomainFilter.empty();
	set<string> SeenNames;

	for (size_t iEntry = 0u; iEntry < m_Resources.size(); ++iEntry)
	{
		const RESOURCE_ENTRY& Entry = m_Resources[iEntry];

		if (Entry.eKind != eKind)
		{
			continue;
		}

		if (!m_strDomainFilter.empty() && Entry.strDomain != m_strDomainFilter)
		{
			continue;
		}

		const string& LowerName = Entry.strLowerFileName;

		if (!Filter.empty() && string::npos == LowerName.find(Filter))
		{
			continue;
		}

		// 판단 1. SeenNames의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (bDedupeByName && !SeenNames.insert(LowerName).second)
		{
			continue;
		}

		View.Indices.push_back(iEntry);
	}
}

// strAssetId로 m_Previews를 검색한다. 찾으면 보관 중인 값을 포인터로 빌려주고 없으면 nullptr다.
// 호출 위치 · CEffect_Tool_V2::Render_SlotCards
const Client::CEffect_Tool_V2::PREVIEW_ENTRY* CEffect_Tool_V2::Request_Preview(
	const string& strAssetId, const RESOURCE_KIND eKind)
{
	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (strAssetId.empty())
	{
		return nullptr;
	}

	auto Iterator = m_Previews.find(strAssetId);

	// 판단 2. Iterator가 m_Previews의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Iterator != m_Previews.end())
	{
		return &Iterator->second;
	}

	if (m_iLoadsThisFrame >= MAX_PREVIEW_LOADS_PER_FRAME)
	{
		return nullptr;
	}

	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectToolV2.ThumbnailLoad");
	m_iLoadsThisFrame += RESOURCE_KIND::MODEL == eKind ? MAX_PREVIEW_LOADS_PER_FRAME : 1u;

	PREVIEW_ENTRY Staged;
	const std::filesystem::path Path = CRuntimeAssetRoot::Resolve(std::filesystem::path(strAssetId));
	error_code Error;

	if (Path.empty() || !std::filesystem::is_regular_file(Path, Error))
	{
		Staged.strError = "Missing: " + strAssetId;
	}
	else if (RESOURCE_KIND::MODEL == eKind)
	{
		if (Create_ModelThumbnail(Path, Staged.pTextureView, Staged.strError, Staged.strInfo))
		{
			Staged.iWidth = MODEL_THUMBNAIL_SIZE;
			Staged.iHeight = MODEL_THUMBNAIL_SIZE;
		}
	}
	else
	{
		ComPtr<ID3D11Resource> pResource;

		if (FAILED(
				DirectX::CreateDDSTextureFromFile(
					m_pDevice.Get(),
					Path.c_str(),
					&pResource,
					&Staged.pTextureView,
					MAX_PREVIEW_DIMENSION)))
		{
			Staged.strError = "DDS load failed: " + strAssetId;
		}
		else
		{
			ComPtr<ID3D11Texture2D> pTexture;

			// 판단 3. pResource.As의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 pTexture->GetDesc을 호출한다.
			if (SUCCEEDED(pResource.As(&pTexture)))
			{
				D3D11_TEXTURE2D_DESC Desc{};
				pTexture->GetDesc(&Desc);
				Staged.iWidth = Desc.Width;
				Staged.iHeight = Desc.Height;
			}
		}
	}

	return &m_Previews.emplace(strAssetId, std::move(Staged)).first->second;
}

bool_t CEffect_Tool_V2::Create_ModelThumbnail(
	const std::filesystem::path& Path,
	ComPtr<ID3D11ShaderResourceView>& OutTextureView,
	string& strOutError,
	string& strOutInfo)
{
	unique_ptr<Engine::CModel> Model =
		Engine::CModel::Create(m_pDevice, m_pContext, MODEL::NONANIM, Path.string().c_str(), XMMatrixIdentity());
	bool_t bSkinned = false;

	if (nullptr == Model)
	{
		Model = Engine::CModel::Create(m_pDevice, m_pContext, MODEL::ANIM, Path.string().c_str(), XMMatrixIdentity());
		bSkinned = nullptr != Model;
	}

	// 판단 1. Model의 멤버 Has_LocalBounds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Model)
	{
		strOutError =
			"WModel load failed: " + Path.string() + "\n" + CModelDecoderRegistry::Get().Get_LastReport().error;
		return false;
	}

	float3_t Minimum{};
	float3_t Maximum{};

	if (Model->Has_LocalBounds())
	{
		Minimum = Model->Get_LocalBoundsMin();
		Maximum = Model->Get_LocalBoundsMax();
	}
	else if (!Compute_SkinnedBounds(Path, *Model, Minimum, Maximum, strOutInfo))
	{
		strOutError =
			"WModel bounds failed: " + Path.string() + "\n" + CModelDecoderRegistry::Get().Get_LastReport().error;
		return false;
	}

	{
		char szBounds[192] = {};
		std::snprintf(
			szBounds,
			sizeof(szBounds),
			"%s | meshes=%u | min(%.2f %.2f %.2f) max(%.2f %.2f %.2f)",
			bSkinned ? "skinned" : "static",
			Model->Get_NumMeshes(),
			Minimum.x,
			Minimum.y,
			Minimum.z,
			Maximum.x,
			Maximum.y,
			Maximum.z);
		strOutInfo = strOutInfo.empty() ? szBounds : szBounds + ("\n" + strOutInfo);
	}

	shared_ptr<Engine::CShader>& pShader = bSkinned ? m_pAnimModelShader : m_pModelShader;

	if (nullptr == pShader)
	{
		unique_ptr<Engine::CShader> Shader = bSkinned
												 ? Engine::CShader::Create(
													   m_pDevice,
													   m_pContext,
													   TEXT("../Bin/ShaderFiles/Shader_VtxAnimMeshPreview_V2.hlsl"),
													   VTXANIMMESH::Elements,
													   VTXANIMMESH::iNumElements)
												 : Engine::CShader::Create(
													   m_pDevice,
													   m_pContext,
													   TEXT("../Bin/ShaderFiles/Shader_VtxMeshPreview.hlsl"),
													   VTXMESH::Elements,
													   VTXMESH::iNumElements);

		if (nullptr == Shader)
		{
			strOutError =
				bSkinned ? "Skinned mesh preview shader creation failed." : "Mesh preview shader creation failed.";
			return false;
		}

		pShader = std::move(Shader);
	}

	D3D11_TEXTURE2D_DESC ColorDesc{};
	ColorDesc.Width = MODEL_THUMBNAIL_SIZE;
	ColorDesc.Height = MODEL_THUMBNAIL_SIZE;
	ColorDesc.MipLevels = 1u;
	ColorDesc.ArraySize = 1u;
	ColorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	ColorDesc.SampleDesc.Count = 1u;
	ColorDesc.Usage = D3D11_USAGE_DEFAULT;
	ColorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	ComPtr<ID3D11Texture2D> ColorTexture;
	ComPtr<ID3D11RenderTargetView> ColorRTV;
	ComPtr<ID3D11ShaderResourceView> ColorSRV;

	if (FAILED(m_pDevice->CreateTexture2D(&ColorDesc, nullptr, &ColorTexture)) ||
		FAILED(m_pDevice->CreateRenderTargetView(ColorTexture.Get(), nullptr, &ColorRTV)) ||
		FAILED(m_pDevice->CreateShaderResourceView(ColorTexture.Get(), nullptr, &ColorSRV)))
	{
		strOutError = "Mesh preview color target creation failed.";
		return false;
	}

	D3D11_TEXTURE2D_DESC DepthDesc = ColorDesc;
	DepthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	DepthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
	ComPtr<ID3D11Texture2D> DepthTexture;
	ComPtr<ID3D11DepthStencilView> DepthDSV;

	if (FAILED(m_pDevice->CreateTexture2D(&DepthDesc, nullptr, &DepthTexture)) ||
		FAILED(m_pDevice->CreateDepthStencilView(DepthTexture.Get(), nullptr, &DepthDSV)))
	{
		strOutError = "Mesh preview depth target creation failed.";
		return false;
	}

	const uint32_t WhitePixel = 0xffffffffu;
	D3D11_TEXTURE2D_DESC WhiteDesc{};
	WhiteDesc.Width = 1u;
	WhiteDesc.Height = 1u;
	WhiteDesc.MipLevels = 1u;
	WhiteDesc.ArraySize = 1u;
	WhiteDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	WhiteDesc.SampleDesc.Count = 1u;
	WhiteDesc.Usage = D3D11_USAGE_IMMUTABLE;
	WhiteDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA WhiteData{};
	WhiteData.pSysMem = &WhitePixel;
	WhiteData.SysMemPitch = sizeof(WhitePixel);
	ComPtr<ID3D11Texture2D> WhiteTexture;
	ComPtr<ID3D11ShaderResourceView> WhiteSRV;

	if (FAILED(m_pDevice->CreateTexture2D(&WhiteDesc, &WhiteData, &WhiteTexture)) ||
		FAILED(m_pDevice->CreateShaderResourceView(WhiteTexture.Get(), nullptr, &WhiteSRV)))
	{
		strOutError = "Mesh preview fallback texture creation failed.";
		return false;
	}

	const float3_t Center(
		(Minimum.x + Maximum.x) * 0.5f,
		(Minimum.y + Maximum.y) * 0.5f,
		(Minimum.z + Maximum.z) * 0.5f);
	const float3_t HalfExtent(
		(Maximum.x - Minimum.x) * 0.5f,
		(Maximum.y - Minimum.y) * 0.5f,
		(Maximum.z - Minimum.z) * 0.5f);
	const f32_t Radius =
		std::sqrt(HalfExtent.x * HalfExtent.x + HalfExtent.y * HalfExtent.y + HalfExtent.z * HalfExtent.z);

	// 판단 2. Radius가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(Radius) || Radius <= 0.0001f)
	{
		strOutError = "Mesh preview bounds are invalid.";
		return false;
	}

	ComPtr<ID3D11RenderTargetView> PreviousRTV;
	ComPtr<ID3D11DepthStencilView> PreviousDSV;

	m_pContext->OMGetRenderTargets(1u, &PreviousRTV, &PreviousDSV);
	array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> PreviousViewports{};
	uint32_t iPreviousViewportCount = static_cast<uint32_t>(PreviousViewports.size());

	m_pContext->RSGetViewports(&iPreviousViewportCount, PreviousViewports.data());

	ID3D11RenderTargetView* pTarget = ColorRTV.Get();

	m_pContext->OMSetRenderTargets(1u, &pTarget, DepthDSV.Get());

	const float ClearColor[4] = {0.035f, 0.045f, 0.06f, 1.f};

	m_pContext->ClearRenderTargetView(ColorRTV.Get(), ClearColor);
	m_pContext->ClearDepthStencilView(DepthDSV.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.f, 0u);
	D3D11_VIEWPORT Viewport{};
	Viewport.Width = static_cast<f32_t>(MODEL_THUMBNAIL_SIZE);
	Viewport.Height = static_cast<f32_t>(MODEL_THUMBNAIL_SIZE);
	Viewport.MinDepth = 0.f;
	Viewport.MaxDepth = 1.f;
	m_pContext->RSSetViewports(1u, &Viewport);

	const f32_t Distance = Radius / std::sin(XMConvertToRadians(22.5f));
	const matrix_t WorldMatrix = XMMatrixTranslation(-Center.x, -Center.y, -Center.z) *
								 XMMatrixRotationRollPitchYaw(XMConvertToRadians(18.f), XMConvertToRadians(-32.f), 0.f);
	const vector_t Eye = XMVectorSet(0.f, 0.f, -Distance, 1.f);
	const matrix_t ViewMatrix = XMMatrixLookAtLH(Eye, XMVectorZero(), XMVectorSet(0.f, 1.f, 0.f, 0.f));
	const matrix_t ProjectionMatrix = XMMatrixPerspectiveFovLH(
		XMConvertToRadians(45.f),
		1.f,
		(std::max)(0.001f, Distance - Radius * 1.25f),
		Distance + Radius * 3.f);
	float4x4_t World{};
	float4x4_t View{};
	float4x4_t Projection{};

	XMStoreFloat4x4(&World, WorldMatrix);
	XMStoreFloat4x4(&View, ViewMatrix);
	XMStoreFloat4x4(&Projection, ProjectionMatrix);
	float3_t CameraPosition{};

	XMStoreFloat3(&CameraPosition, Eye);

	const float3_t LightDirection(-0.45f, -0.75f, 0.35f);

	bool_t bRendered = SUCCEEDED(pShader->Bind_Matrix("g_WorldMatrix", &World)) &&
					   SUCCEEDED(pShader->Bind_Matrix("g_ViewMatrix", &View)) &&
					   SUCCEEDED(pShader->Bind_Matrix("g_ProjMatrix", &Projection)) &&
					   SUCCEEDED(pShader->Bind_RawValue("g_CameraPosition", &CameraPosition, sizeof(CameraPosition))) &&
					   SUCCEEDED(pShader->Bind_RawValue("g_LightDirection", &LightDirection, sizeof(LightDirection)));

	for (uint32_t iMesh = 0u; bRendered && iMesh < Model->Get_NumMeshes(); ++iMesh)
	{
		const uint32_t iHasNormal = Model->Has_MaterialTexture(iMesh, aiTextureType_NORMALS) ? 1u : 0u;
		bRendered = SUCCEEDED(pShader->Bind_RawValue("g_HasNormalTexture", &iHasNormal, sizeof(iHasNormal)));

		if (bRendered && bSkinned)
		{
			bRendered = SUCCEEDED(Model->Bind_BoneMatrices(pShader, "g_BoneMatrices", iMesh));
		}

		if (bRendered && Model->Has_MaterialTexture(iMesh, aiTextureType_DIFFUSE))
		{
			bRendered = SUCCEEDED(Model->Bind_Material(pShader, "g_DiffuseTexture", iMesh, aiTextureType_DIFFUSE));
		}
		else if (bRendered)
		{
			bRendered = SUCCEEDED(pShader->Bind_Texture("g_DiffuseTexture", WhiteSRV));
		}

		if (bRendered && 0u != iHasNormal)
		{
			bRendered = SUCCEEDED(Model->Bind_Material(pShader, "g_NormalTexture", iMesh, aiTextureType_NORMALS));
		}

		bRendered = bRendered && SUCCEEDED(pShader->Begin(0u)) && SUCCEEDED(Model->Render(iMesh));
	}

	ID3D11RenderTargetView* pPreviousTarget = PreviousRTV.Get();

	m_pContext->OMSetRenderTargets(1u, &pPreviousTarget, PreviousDSV.Get());

	if (0u != iPreviousViewportCount)
	{
		m_pContext->RSSetViewports(iPreviousViewportCount, PreviousViewports.data());
	}

	if (!bRendered)
	{
		strOutError = "Mesh preview render failed: " + Path.string();
		return false;
	}

	OutTextureView = std::move(ColorSRV);
	strOutError.clear();

	return true;
}

// 유효한 정점만 경계에 포함한다. 모든 좌표가 무효라면 호출자는 이전 경계를 유지한다.
bool CEffect_Tool_V2::Include_Position(const float3_t& position, float3_t& minimum, float3_t& maximum)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		return false;
	}

	minimum.x = (std::min)(minimum.x, position.x);
	minimum.y = (std::min)(minimum.y, position.y);
	minimum.z = (std::min)(minimum.z, position.z);
	maximum.x = (std::max)(maximum.x, position.x);
	maximum.y = (std::max)(maximum.y, position.y);
	maximum.z = (std::max)(maximum.z, position.z);

	return true;
}

// bAny 조건이 꺼진 경우 false를 반환한다. Minimum 값을 인자 OutMinimum에 기록한다. Current.filename가 "Resources"인 분기에서는 Desc.assetRoot에 Current를 기록한다.
bool_t CEffect_Tool_V2::Compute_SkinnedBounds(
	const std::filesystem::path& Path,
	const Engine::CModel& Model,
	float3_t& OutMinimum,
	float3_t& OutMaximum,
	string& strOutInfo)
{
	MODEL_ASSET_LOAD_DESC Desc{};
	Desc.meshPath = Path.lexically_normal();
	error_code Error;
	const std::filesystem::path Absolute = std::filesystem::absolute(Desc.meshPath, Error).lexically_normal();

	for (std::filesystem::path Current = Absolute.parent_path(); !Current.empty() && Current != Current.parent_path();
		 Current = Current.parent_path())
	{
		if (L"Resources" == Current.filename())
		{
			Desc.assetRoot = Current;
			break;
		}
	}

	MODEL_ASSET_DATA Asset{};

	if (!CModelDecoderRegistry::Get().Decode(Desc, Asset) || Asset.meshes.empty())
	{
		return false;
	}

	const f32_t fMax = (numeric_limits<f32_t>::max)();
	float3_t Minimum(fMax, fMax, fMax);
	float3_t Maximum(-fMax, -fMax, -fMax);
	bool_t bAny = false;
	const size_t iBoneCount = Asset.skeleton.bones.size();
	vector<matrix_t> SkinMatrices(iBoneCount, XMMatrixIdentity());

	for (size_t iBone = 0u; iBone < iBoneCount; ++iBone)
	{
		matrix_t Combined = XMMatrixIdentity();

		if (!Model.Get_BoneCombinedMatrix(static_cast<uint32_t>(iBone), Combined))
		{
			return false;
		}

		SkinMatrices[iBone] = XMLoadFloat4x4(&Asset.skeleton.bones[iBone].inverseBind) * Combined;
	}

	for (const MODEL_MESH_DATA& Mesh : Asset.meshes)
	{
		for (const VTXANIMMESH& Vertex : Mesh.skinnedVertices)
		{
			const uint32_t Indices[4] =
				{Vertex.vBlendIndices.x, Vertex.vBlendIndices.y, Vertex.vBlendIndices.z, Vertex.vBlendIndices.w};
			const f32_t Weights[4] =
				{Vertex.vBlendWeights.x, Vertex.vBlendWeights.y, Vertex.vBlendWeights.z, Vertex.vBlendWeights.w};
			matrix_t Skin = XMMatrixSet(0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f);
			f32_t fTotalWeight = 0.f;

			for (uint32_t iInfluence = 0u; iInfluence < 4u; ++iInfluence)
			{
				if (Weights[iInfluence] <= 0.f || Indices[iInfluence] >= iBoneCount)
				{
					continue;
				}

				Skin += SkinMatrices[Indices[iInfluence]] * Weights[iInfluence];
				fTotalWeight += Weights[iInfluence];
			}

			if (fTotalWeight <= 0.f)
			{
				if (Include_Position(Vertex.vPosition, Minimum, Maximum))
				{
					bAny = true;
				}

				continue;
			}

			float3_t Position{};

			XMStoreFloat3(&Position, XMVector3TransformCoord(XMLoadFloat3(&Vertex.vPosition), Skin));

			if (Include_Position(Position, Minimum, Maximum))
			{
				bAny = true;
			}
		}

		for (const VTXMESH& Vertex : Mesh.vertices)
		{
			if (Include_Position(Vertex.vPosition, Minimum, Maximum))
			{
				bAny = true;
			}
		}
	}

	if (!bAny)
	{
		return false;
	}

	OutMinimum = Minimum;
	OutMaximum = Maximum;

	strOutInfo = "bones=" + std::to_string(Asset.skeleton.bones.size()) +
				 " anims=" + std::to_string(Asset.animations.size()) +
				 " materials=" + std::to_string(Asset.materials.size());

	for (size_t iMesh = 0u; iMesh < Asset.meshes.size(); ++iMesh)
	{
		const MODEL_MESH_DATA& Mesh = Asset.meshes[iMesh];
		strOutInfo += "\n[" + std::to_string(iMesh) + "] " + Mesh.name +
					  " v=" + std::to_string(Mesh.skinnedVertices.size() + Mesh.vertices.size()) +
					  " mat=" + std::to_string(Mesh.materialIndex);

		// 판단 1. Mesh.materialIndex를 Asset.materials의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (Mesh.materialIndex < Asset.materials.size())
		{
			strOutInfo += " diffuse=" + Asset.materials[Mesh.materialIndex].diffusePath.filename().string();
		}
	}

	return true;
}

// 저작 창 또는 하위 창이 포커스를 받았는지 등 현재 입력 상태를 확인해 도구 조작을 점유한다.
void CEffect_Tool_V2::Claim_AuthoringInteraction()
{
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
		(ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)))
	{
		m_bAuthoringInteraction = true;
	}
}

// 화면의 “Append to V2 Sequencer” 항목의 입력 분기에서 Append를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_AuthoringWorkspace()
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectToolV2.AuthoringWorkspace");
	if (!m_pAuthoringPane || !m_pAuthoringResources || !m_pAuthoringSequencer)
	{
		return;
	}

	ImGui::SetNextWindowSize({620.f, 760.f}, ImGuiCond_FirstUseEver);

	if (ImGui::Begin("Effect Tool V2###EffectToolV2"))
	{
		Claim_AuthoringInteraction();
		ImGui::Checkbox("Native preview windows", &m_bNativeWindows);
		m_pAuthoringPane->Render_ToolContents();

		const auto key = m_pAuthoringPane->Current_Key();
		ImGui::BeginDisabled(!key.Is_Valid());

		// 판단 1. ‘Append to V2 Sequencer’에 선택 입력이 들어온 프레임에만 m_pAuthoringSequencer->Append을 호출한다.
		if (ImGui::Button("Append to V2 Sequencer"))
		{
			(void)m_pAuthoringSequencer->Append(key, m_pAuthoringPane->DurationMs());
		}

		ImGui::EndDisabled();

		if (ImGui::BeginTabBar("##V2DocumentPanels"))
		{
			// 판단 2. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
			if (ImGui::BeginTabItem("Saved Effects"))
			{
				m_pAuthoringResources->Render();
				CEffectAuthoringResourceTree::COMMAND command;

				while (m_pAuthoringResources->Take_Command(command))
				{
					EFFECT_RESOURCE_KEY selected{command.eKind, command.strAssetId};

					if (command.eKind != EFFECT_RESOURCE_OWNER_KIND::V2_LEAF &&
						command.eKind != EFFECT_RESOURCE_OWNER_KIND::V2_GROUP)
					{
						continue;
					}

					// 판단 2-1. CEffectAuthoringResourceTree::COMMAND_KIND::OPEN 상태에 들어온 경우의 동작은 Set_Status 호출로 처리한다.
					if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::OPEN)
					{
						if (Open_Resource(selected))
						{
							m_AuthoringParents[Make_ParentKey(selected)] = command.strParentId;
						}

						m_pAuthoringResources->Set_Status(m_strDocumentStatus);
					}
					else if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::CREATE_EFFECT)
					{
						if (m_pAuthoringPane->Create(command.strDisplayName, EFFECT_V2_TYPE::PARTICLE, command.eKind))
						{
							m_AuthoringParents[Make_ParentKey(m_pAuthoringPane->Current_Key())] = command.strParentId;
						}

						m_pAuthoringResources->Set_Status(m_pAuthoringPane->Status());
					}
					else if (
						command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::PREVIEW ||
						command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::APPEND)
					{
						const uint32_t duration =
							m_pAuthoringPane->Current_Key() == selected ? m_pAuthoringPane->DurationMs() : 3000u;

						if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::APPEND)
						{
							(void)m_pAuthoringSequencer->Append(selected, duration);
						}
						else
						{
							(void)m_pAuthoringSequencer->Preview(selected, duration);
						}

						m_pAuthoringResources->Set_Status(m_pAuthoringSequencer->Status());
					}
				}

				ImGui::EndTabItem();
			}

			if (ImGui::BeginTabItem("Detail"))
			{
				m_pAuthoringPane->Render_DetailContents();
				ImGui::EndTabItem();
			}

			if (ImGui::BeginTabItem("Resources"))
			{
				m_pAuthoringPane->Render_ResourceContents();
				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}
	}

	ImGui::End();

	if (ImGui::Begin("Model View V2###EffectModelViewV2"))
	{
		Claim_AuthoringInteraction();
		m_pAuthoringPanel->Render_Selector(false, {}, true);
		m_pAuthoringSequencer->Render_ModelView();
	}

	ImGui::End();
	m_pAuthoringSequencer->Render_Sequencer("Sequencer V2###EffectAuthoringV2");
}

// document.strEffectId에 m_szEffectId 값을 기록한다. preview의 Creation_Desc 결과를 document.Desc에 기록한다.
bool CEffect_Tool_V2::Capture_PreviewDocument(EFFECT_V2_DOCUMENT& document) const
{
	const auto preview = m_pPreview.lock();

	// 판단 1. preview의 멤버 Creation_Desc에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!preview)
	{
		return false;
	}

	document = {};
	document.strEffectId = m_szEffectId;
	document.strDisplayName = m_strLoadedDocumentDisplayName;
	document.eType = m_ePreviewType;
	document.Desc = preview->Creation_Desc();
	document.Desc.Params = preview->Params();
	document.Desc.PivotWorld = preview->PivotWorld();
	document.Desc.bParamsAuthored = true;

	const char* clip = preview->Animation_Name(preview->Params().iAnimationIndex);
	document.strAnimationClip = clip ? clip : "";

	for (uint32_t part = 0u; part < preview->Part_Count(); ++part)
	{
		document.Parts.push_back({preview->Part_Visible(part), preview->Part_BaseAssetId(part)});
	}

	return true;
}

// m_PreservedNativeDraft에 보관한 참조를 해제한다. draft.eType 값을 m_eType에 대응시켜 기록한다.
bool CEffect_Tool_V2::Restore_NativeDraft()
{
	if (!m_PreservedNativeDraft)
	{
		return false;
	}

	const EFFECT_V2_DOCUMENT draft = *m_PreservedNativeDraft;
	const EFFECT_TYPE previousType = m_eType;

	m_eType = draft.eType;

	if (!Spawn_Preview(draft.Desc, draft.Parts, draft.strAnimationClip))
	{
		m_eType = previousType;
		return false;
	}

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto preview = m_pPreview.lock())
	{
		preview->PivotWorld() = draft.Desc.PivotWorld;
		preview->Set_Hidden(m_bPreservedNativeHidden);
	}

	m_PreservedNativeDraft.reset();

	return true;
}

// 현재 도구 창에 “Effect Type” 항목을 구성해 표시한다.
void CEffect_Tool_V2::Render_TypeSelector()
{
	ImGui::TextUnformatted("Effect Type");

	for (int32_t iType = 0; iType < static_cast<int32_t>(EFFECT_TYPE::END); ++iType)
	{
		if (0 != iType)
		{
			ImGui::SameLine();
		}

		const EFFECT_TYPE eType = static_cast<EFFECT_TYPE>(iType);

		if (ImGui::RadioButton(Type_Label(eType), m_eType == eType))
		{
			m_eType = eType;
		}
	}
}

// 화면의 “Clear” 항목의 입력 분기에서 strAssetId.clear를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_SlotCards()
{
	ImGui::Text("%s Slots", Type_Label(m_eType));
	SLOT_BINDINGS& Bindings = Current_Bindings();
	bool_t bFirst = true;

	for (int32_t iSlot = 0; iSlot < static_cast<int32_t>(RESOURCE_SLOT::END); ++iSlot)
	{
		const RESOURCE_SLOT eSlot = static_cast<RESOURCE_SLOT>(iSlot);

		if (!Slot_VisibleForType(eSlot))
		{
			continue;
		}

		string& strAssetId = Bindings[static_cast<size_t>(iSlot)];

		if (!bFirst)
		{
			ImGui::SameLine();
		}

		bFirst = false;
		ImGui::PushID(iSlot);
		ImGui::BeginGroup();

		const PREVIEW_ENTRY* pPreview = Request_Preview(strAssetId, Slot_Kind(eSlot));
		bool_t bClicked = false;

		if (nullptr != pPreview && nullptr != pPreview->pTextureView)
		{
			bClicked = ImGui::ImageButton("slot", pPreview->pTextureView.Get(), ImVec2(SLOT_CARD_SIZE, SLOT_CARD_SIZE));
		}
		else
		{
			const char* pLabel = strAssetId.empty() ? "Empty" : (nullptr == pPreview ? "Loading" : "Error");
			bClicked = ImGui::Button(pLabel, ImVec2(SLOT_CARD_SIZE + 8.f, SLOT_CARD_SIZE + 8.f));

			// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (nullptr != pPreview && !pPreview->strError.empty() && ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", pPreview->strError.c_str());
			}
		}

		if (m_eSelectedSlot == eSlot)
		{
			ImGui::GetWindowDrawList()->AddRect(
				ImGui::GetItemRectMin(),
				ImGui::GetItemRectMax(),
				ImGui::GetColorU32(ImGuiCol_HeaderActive),
				2.f,
				0,
				3.f);
		}

		if (bClicked && m_eSelectedSlot != eSlot)
		{
			m_eSelectedSlot = eSlot;
		}

		ImGui::TextUnformatted(Slot_Label(eSlot));

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", Slot_Description(eSlot));
		}

		if (strAssetId.empty())
		{
			ImGui::TextDisabled("(none)");
		}
		else
		{
			string Name = std::filesystem::path(strAssetId).filename().string();

			if (Name.size() > 12u)
			{
				Name = Name.substr(0u, 10u) + "..";
			}

			ImGui::TextDisabled("%s", Name.c_str());

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", strAssetId.c_str());
			}

			// 판단 2. ‘Clear’에 선택 입력이 들어온 프레임에만 strAssetId의 내용을 비운다.
			if (ImGui::SmallButton("Clear"))
			{
				strAssetId.clear();
			}
		}

		ImGui::EndGroup();
		ImGui::PopID();
	}
}

// 화면의 “Rescan” 항목의 입력 분기에서 Scan_Resources를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_ResourceBrowser()
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectToolV2.ResourceBrowser");
	const RESOURCE_KIND eKind = Slot_Kind(m_eSelectedSlot);
	ImGui::Text(
		"Resource Library (%s) -> %s / %s",
		RESOURCE_KIND::MODEL == eKind ? "WModel" : "DDS",
		Type_Label(m_eType),
		Slot_Label(m_eSelectedSlot));

	ImGui::BeginDisabled(m_bResourceScanRunning);

	// 판단 1. ‘Rescan’에 선택 입력이 들어온 프레임에만 Scan_Resources을 호출한다.
	if (ImGui::Button("Rescan"))
	{
		Scan_Resources();
	}

	ImGui::EndDisabled();

	if (m_bResourceScanRunning)
	{
		ImGui::SameLine();
		ImGui::TextUnformatted("Scanning...");
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(180.f);

	if (ImGui::BeginCombo("Domain", m_strDomainFilter.empty() ? "All" : m_strDomainFilter.c_str()))
	{
		if (ImGui::Selectable("All", m_strDomainFilter.empty()))
		{
			m_strDomainFilter.clear();
			Invalidate_ResourceFilters();
		}

		for (const string& Domain : m_Domains)
		{
			if (ImGui::Selectable(Domain.c_str(), m_strDomainFilter == Domain))
			{
				m_strDomainFilter = Domain;
				Invalidate_ResourceFilters();
			}
		}

		ImGui::EndCombo();
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(200.f);

	if (ImGui::InputTextWithHint("##NameFilter", "filename filter", m_szNameFilter, sizeof(m_szNameFilter)))
	{
		Invalidate_ResourceFilters();
	}

	if (m_ResourceViews[static_cast<size_t>(eKind)].bDirty)
	{
		Rebuild_VisibleResources();
	}

	const auto& VisibleResources = m_ResourceViews[static_cast<size_t>(eKind)].Indices;
	ImGui::TextDisabled("%zu shown", VisibleResources.size());

	if (!ImGui::BeginChild("ResourceGrid", ImVec2(0.f, 0.f), ImGuiChildFlags_Borders))
	{
		ImGui::EndChild();
		return;
	}

	const float fTileWidth = BROWSER_TILE_SIZE + 12.f;
	const int32_t iColumns = (std::max)(1, static_cast<int32_t>(ImGui::GetContentRegionAvail().x / fTileWidth));
	const int32_t iRows = static_cast<int32_t>((VisibleResources.size() + iColumns - 1u) / iColumns);
	string& strBoundAssetId = Current_SlotAssetId();

	ImGuiListClipper Clipper;
	Clipper.Begin(iRows, BROWSER_TILE_SIZE + 56.f);

	while (Clipper.Step())
	{
		for (int32_t iRow = Clipper.DisplayStart; iRow < Clipper.DisplayEnd; ++iRow)
		{
			for (int32_t iColumn = 0; iColumn < iColumns; ++iColumn)
			{
				const size_t iVisible = static_cast<size_t>(iRow * iColumns + iColumn);

				// 판단 2. iVisible를 VisibleResources의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (iVisible >= VisibleResources.size())
				{
					break;
				}

				const RESOURCE_ENTRY& Entry = m_Resources[VisibleResources[iVisible]];

				if (0 != iColumn)
				{
					ImGui::SameLine();
				}

				ImGui::PushID(Entry.strAssetId.c_str());
				ImGui::BeginGroup();

				const PREVIEW_ENTRY* pPreview = Request_Preview(Entry.strAssetId, Entry.eKind);
				bool_t bClicked = false;

				if (nullptr != pPreview && nullptr != pPreview->pTextureView)
				{
					bClicked = ImGui::ImageButton(
						"tile",
						pPreview->pTextureView.Get(),
						ImVec2(BROWSER_TILE_SIZE, BROWSER_TILE_SIZE));
				}
				else
				{
					bClicked = ImGui::Button(
						nullptr == pPreview ? "..." : (RESOURCE_KIND::MODEL == Entry.eKind ? "Mesh" : "DDS"),
						ImVec2(BROWSER_TILE_SIZE + 8.f, BROWSER_TILE_SIZE + 8.f));

					// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (nullptr != pPreview && !pPreview->strError.empty() && ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("%s", pPreview->strError.c_str());
					}
				}

				if (Entry.strAssetId == strBoundAssetId)
				{
					ImGui::GetWindowDrawList()->AddRect(
						ImGui::GetItemRectMin(),
						ImGui::GetItemRectMax(),
						ImGui::GetColorU32(ImGuiCol_HeaderActive),
						2.f,
						0,
						3.f);
				}

				ImGui::TextUnformatted(Entry.strTileLabel.c_str());

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", Entry.strAssetId.c_str());
				}

				// 판단 4. Entry.pUsage의 참조를 얻은 경우에만 멤버 Params에 접근한다.
				if (nullptr != Entry.pUsage)
				{
					ImGui::TextDisabled("%s", Entry.strUsageBadge.c_str());

					// 판단 4-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (ImGui::IsItemHovered())
					{
						string Tip = "Source usage (B=Base N=Noise M=Mask E=Emissive D=Dissolve)";

						for (const string& Param : Entry.pUsage->Params)
						{
							Tip += "\n  " + Param;
						}

						ImGui::SetTooltip("%s", Tip.c_str());
					}
				}

				ImGui::EndGroup();

				if (bClicked)
				{
					strBoundAssetId = Entry.strAssetId;
					m_strStatus = string("Bound ") + Slot_Label(m_eSelectedSlot) + " <- " + Entry.strAssetId;
				}

				ImGui::PopID();
			}
		}
	}

	ImGui::EndChild();
}

// strAssetId가 비어 있는 경우 이 단계에서 반환한다. Request_Preview에 strAssetId를 넘겨 요청을 제출한다.
void CEffect_Tool_V2::Render_PreviewPanel()
{
	ImGui::Text("Preview: %s / %s", Type_Label(m_eType), Slot_Label(m_eSelectedSlot));

	const string& strAssetId = Current_SlotAssetId();

	if (strAssetId.empty())
	{
		ImGui::TextDisabled("Select a slot card, then click a resource in the library.");
		return;
	}

	const PREVIEW_ENTRY* pPreview = Request_Preview(strAssetId, Slot_Kind(m_eSelectedSlot));

	// 판단 1. pPreview의 멤버 pTextureView에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPreview)
	{
		ImGui::TextDisabled("Loading...");
		return;
	}

	if (nullptr == pPreview->pTextureView)
	{
		ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "%s", pPreview->strError.c_str());
		return;
	}

	const float fAvail = (std::max)(64.f, (std::min)(PREVIEW_PANEL_SIZE, ImGui::GetContentRegionAvail().x));
	float fWidth = fAvail;
	float fHeight = fAvail;

	if (pPreview->iWidth > 0u && pPreview->iHeight > 0u)
	{
		const float fAspect = static_cast<float>(pPreview->iWidth) / static_cast<float>(pPreview->iHeight);

		if (fAspect >= 1.f)
		{
			fHeight = fAvail / fAspect;
		}
		else
		{
			fWidth = fAvail * fAspect;
		}
	}

	ImGui::Image(pPreview->pTextureView.Get(), ImVec2(fWidth, fHeight));
	ImGui::TextWrapped("%s", strAssetId.c_str());

	if (RESOURCE_KIND::MODEL == Slot_Kind(m_eSelectedSlot))
	{
		ImGui::TextDisabled("WModel thumbnail %u px", pPreview->iWidth);
	}
	else
	{
		ImGui::TextDisabled("%u x %u", pPreview->iWidth, pPreview->iHeight);
	}

	if (!pPreview->strInfo.empty())
	{
		ImGui::TextWrapped("%s", pPreview->strInfo.c_str());
	}
}

// 화면의 “Create Effect” 항목의 입력 분기에서 Try_CreatePreview를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_CreatePanel()
{
	ImGui::TextUnformatted("World Preview");

	const SLOT_BINDINGS& Bindings = Current_Bindings();
	const bool_t bMeshType = EFFECT_TYPE::MESH == m_eType;
	const bool_t bSupportedType = true;
	const bool_t bHasBase =
		EFFECT_TYPE::SCREEN_POST == m_eType || !Bindings[static_cast<size_t>(RESOURCE_SLOT::BASE)].empty();
	const bool_t bHasMesh = !Bindings[static_cast<size_t>(RESOURCE_SLOT::MESH)].empty();
	const bool_t bCanCreate = bSupportedType && bHasBase && (!bMeshType || bHasMesh);
	ImGui::BeginDisabled(!bCanCreate);

	// 판단 1. ‘Create Effect’에 선택 입력이 들어온 프레임에만 Try_CreatePreview을 호출한다.
	if (ImGui::Button("Create Effect"))
	{
		Try_CreatePreview();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_pPreview.expired());

	if (ImGui::Button("Open Tuning"))
	{
		m_bTuningWindowOpen = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Attach..."))
	{
		m_bAttachWindowOpen = true;
	}

	ImGui::SameLine();

	if (ImGui::Button("Group..."))
	{
		m_bGroupWindowOpen = true;
	}

	if (!bHasBase)
	{
		ImGui::TextDisabled("Bind a Base texture first.");
	}
	else if (bMeshType && !bHasMesh)
	{
		ImGui::TextDisabled("Bind a Mesh first.");
	}

	if (!m_strPreviewStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strPreviewStatus.c_str());
	}
}

// 화면의 “Save” 항목의 입력 분기에서 Save_Document를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_DocumentPanel()
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectToolV2.DocumentPanel");
	if (!m_bDocumentsScanned)
	{
		Scan_Documents();
	}

	if (!m_bGroupsScanned)
	{
		Scan_Groups();
	}

	ImGui::TextUnformatted("Document (Data/Effects/V2/Authored)");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint("##EffectId", "Effect ID (e.g. esther.wei.dochul)", m_szEffectId, sizeof(m_szEffectId));
	ImGui::BeginDisabled(m_pPreview.expired() || '\0' == m_szEffectId[0]);

	// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 Save_Document을 호출한다.
	if (ImGui::Button("Save"))
	{
		Save_Document();
	}

	ImGui::EndDisabled();

	if (m_pPreview.expired())
	{
		ImGui::SameLine();
		ImGui::TextDisabled("(Create Effect first)");
	}

	ImGui::SameLine();

	if (ImGui::Button("Rescan"))
	{
		Scan_Documents();
	}

	ImGui::SeparatorText("Valtan Effect Resources");
	ImGui::TextDisabled(
		"%zu groups | %zu elements. Double-click a group or Element to open it in the Effect Tool.",
		m_GroupLibrary.size(),
		m_Documents.size());

	for (const EFFECT_V2_GROUP& Group : m_GroupLibrary)
	{
		ImGui::PushID(Group.strGroupId.c_str());

		const string GroupLabel = Group.strGroupId + " (" + std::to_string(Group.Children.size()) + ")";
		const bool_t bOpen = ImGui::TreeNodeEx(
			GroupLabel.c_str(),
			ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth);

		if (ImGui::IsItemClicked())
		{
			std::snprintf(m_szGroupId, sizeof(m_szGroupId), "%s", Group.strGroupId.c_str());

			if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && Load_Group(Group.strGroupId))
			{
				m_bGroupWindowOpen = true;
			}
		}

		if (bOpen)
		{
			for (const EFFECT_V2_GROUP_CHILD& Child : Group.Children)
			{
				ImGui::PushID(Child.strEffectId.c_str());

				const string ChildLabel = Child.strEffectId + " @ +" + std::to_string(Child.iStartMs) + " ms";

				if (ImGui::Selectable(ChildLabel.c_str(), Child.strEffectId == m_szEffectId))
				{
					std::snprintf(m_szEffectId, sizeof(m_szEffectId), "%s", Child.strEffectId.c_str());

					if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						Load_Document(Child.strEffectId);
					}
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::SeparatorText("All Effect Elements");

	if (m_Documents.empty())
	{
		ImGui::TextDisabled("No saved documents.");
	}
	else if (ImGui::BeginListBox("##Documents", ImVec2(-1.f, 88.f)))
	{
		for (const string& strDocument : m_Documents)
		{
			const bool_t bSelected = strDocument == m_szEffectId;

			if (ImGui::Selectable(strDocument.c_str(), bSelected))
			{
				std::snprintf(m_szEffectId, sizeof(m_szEffectId), "%s", strDocument.c_str());
			}

			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			{
				Load_Document(strDocument);
			}
		}

		ImGui::EndListBox();
	}

	ImGui::BeginDisabled('\0' == m_szEffectId[0]);

	if (ImGui::Button("Load"))
	{
		Load_Document(m_szEffectId);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("(double-click a row to load)");

	if (!m_strDocumentStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strDocumentStatus.c_str());
	}
}

// Desc, Parts, strAnimationClip를 Spawn_Preview에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffect_Tool_V2::Try_CreatePreview()
{
	const SLOT_BINDINGS& Bindings = Current_Bindings();
	CEffectV2Object::DESC Desc{};
	Desc.eShape = CEffectV2Document::Shape_ForType(m_eType);
	Desc.strMeshAssetId = Bindings[static_cast<size_t>(RESOURCE_SLOT::MESH)];

	for (int32_t iSlot = static_cast<int32_t>(RESOURCE_SLOT::BASE); iSlot < static_cast<int32_t>(RESOURCE_SLOT::END);
		 ++iSlot)
	{
		Desc.TextureAssetIds[static_cast<size_t>(iSlot - static_cast<int32_t>(RESOURCE_SLOT::BASE))] =
			Bindings[static_cast<size_t>(iSlot)];
	}

	vector<PART_OVERRIDE> Parts;
	string strAnimationClip;
	const shared_ptr<CEffectV2Object> pPrevious = m_pPreview.lock();

	// 판단 1. 같은 형상의 미리보기를 다시 만들 때 모델까지 같아야 파츠와 애니메이션 편집 상태를 보존할 수 있다. 다른 메시로 교체하면 이전 선택을 가져가지 않는다.
	if (nullptr != pPrevious && pPrevious->Creation_Desc().eShape == Desc.eShape)
	{
		Desc.Params = pPrevious->Params();
		Desc.bParamsAuthored = true;

		if (pPrevious->Creation_Desc().strMeshAssetId == Desc.strMeshAssetId)
		{
			for (uint32_t iPart = 0u; iPart < pPrevious->Part_Count(); ++iPart)
			{
				PART_OVERRIDE Part;
				Part.bVisible = pPrevious->Part_Visible(iPart);
				Part.strBaseAssetId = pPrevious->Part_BaseAssetId(iPart);
				Parts.push_back(std::move(Part));
			}

			const char_t* pClip = pPrevious->Animation_Name(pPrevious->Params().iAnimationIndex);
			strAnimationClip = nullptr != pClip ? pClip : "";
		}
	}

	return Spawn_Preview(Desc, Parts, strAnimationClip);
}

// pCameraPosition가 null인 경우 또는 pCameraWorld가 null인 경우 false를 반환한다. true 값을 m_bTuningWindowOpen에 기록한다. GameInstance.Add_Prototype에 L"Prototype_GameObject_EffectPreviewV2"를 인자로 전달한다.
bool_t CEffect_Tool_V2::Spawn_Preview(
	const CEffectV2Object::DESC& SourceDesc, const vector<PART_OVERRIDE>& Parts, const string& strAnimationClip)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	if (!m_bPreviewPrototypeRegistered)
	{
		unique_ptr<CEffectV2Object> pPrototype = CEffectV2Object::Create(m_pDevice, m_pContext);

		if (nullptr == pPrototype)
		{
			m_strPreviewStatus = "Preview prototype creation failed.";
			return false;
		}

		const HRESULT hResult = GameInstance.Add_Prototype(
			ETOUI(LEVEL::STATIC),
			L"Prototype_GameObject_EffectPreviewV2",
			std::move(pPrototype));

		if (FAILED(hResult))
		{
			m_strPreviewStatus =
				"Prototype registration returned failure (already registered or STATIC level unavailable); continuing.";
		}

		m_bPreviewPrototypeRegistered = true;
	}

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CEffectV2Object> pPrevious = m_pPreview.lock())
	{
		pPrevious->Set_Hidden(true);
	}

	CEffectV2Object::DESC Desc = SourceDesc;
	const float4_t* pCameraPosition = GameInstance.Get_CamPosition();
	const float4x4_t* pCameraWorld = GameInstance.Get_InverseTransform(D3DTS::VIEW);

	if (nullptr == pCameraPosition || nullptr == pCameraWorld)
	{
		m_strPreviewStatus = "Camera is not available in this level.";
		return false;
	}

	const vector_t Look = XMVector3Normalize(XMLoadFloat4x4(pCameraWorld).r[2]);
	const vector_t Spawn = XMLoadFloat4(pCameraPosition) + Look * 3.f;

	XMStoreFloat4x4(&Desc.PivotWorld, XMMatrixTranslationFromVector(Spawn));

	shared_ptr<CGameObject> pGameObject;

	// 판단 2. 현재 활성 레벨과 STATIC의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (FAILED(GameInstance.Add_GameObject_to_Layer(
			ETOUI(LEVEL::STATIC),
			L"Prototype_GameObject_EffectPreviewV2",
			GameInstance.Get_CurrentLevelID(),
			EFFECT_V2_PREVIEW_LAYER_TAG,
			&Desc,
			&pGameObject)))
	{
		m_strPreviewStatus =
			"Create failed: " + (CEffectV2Object::Last_Error().empty() ? string("prototype clone or layer add failed.")
																	   : CEffectV2Object::Last_Error());
		return false;
	}

	const shared_ptr<CEffectV2Object> pPreview = std::dynamic_pointer_cast<CEffectV2Object>(pGameObject);

	// 판단 3. pPreview의 멤버 Part_Count에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPreview)
	{
		m_strPreviewStatus = "Create failed: unexpected object type.";
		return false;
	}

	for (uint32_t iPart = 0u; iPart < Parts.size() && iPart < pPreview->Part_Count(); ++iPart)
	{
		pPreview->Part_Visible(iPart) = Parts[iPart].bVisible;

		if (!Parts[iPart].strBaseAssetId.empty() && FAILED(pPreview->Set_PartBase(iPart, Parts[iPart].strBaseAssetId)))
		{
			m_strPreviewStatus = "Part texture load failed: " + Parts[iPart].strBaseAssetId;
		}
	}

	if (!strAnimationClip.empty())
	{
		bool_t bFound = false;

		for (uint32_t iClip = 0u; iClip < pPreview->Animation_Count(); ++iClip)
		{
			const char_t* pName = pPreview->Animation_Name(iClip);

			if (nullptr != pName && strAnimationClip == pName)
			{
				pPreview->Params().iAnimationIndex = iClip;
				bFound = true;
				break;
			}
		}

		if (!bFound)
		{
			m_strPreviewStatus = "Animation clip not found in model: " + strAnimationClip;
		}
	}

	m_pPreview = pPreview;
	m_PreservedNativeDraft.reset();
	m_ePreviewType = m_eType;
	m_bTuningWindowOpen = true;

	if (m_strPreviewStatus.empty() || 0 == m_strPreviewStatus.rfind("Pivot", 0))
	{
		m_strPreviewStatus = "Pivot spawned at camera forward 3 m.";
	}

	return true;
}

// true 값을 m_bDocumentsScanned에 기록한다. m_Documents 항목을 정렬해 후속 작업에 넘긴다.
void CEffect_Tool_V2::Scan_Documents()
{
	m_bDocumentsScanned = true;
	m_Documents.clear();
	error_code Error;
	const std::filesystem::path Directory = CEffectV2Document::Document_Directory();

	if (Directory.empty() || !std::filesystem::is_directory(Directory, Error))
	{
		return;
	}

	for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Directory, Error))
	{
		// 판단 1. 실제 일반 파일 중 V2 문서 접미사에 맞는 항목만 목록으로 만든 다음 정렬한다. 디렉터리 순회 순서에 따라 목록이 흔들리지 않게 한다.
		if (!Entry.is_regular_file(Error))
		{
			continue;
		}

		const string strName = Entry.path().filename().string();
		constexpr const char* SUFFIX = ".effectv2.json";
		const size_t iSuffix = std::strlen(SUFFIX);

		if (strName.size() <= iSuffix || strName.compare(strName.size() - iSuffix, iSuffix, SUFFIX) != 0)
		{
			continue;
		}

		m_Documents.push_back(strName.substr(0u, strName.size() - iSuffix));
	}

	std::sort(m_Documents.begin(), m_Documents.end());
}

// Path 경로를 바이너리 스트림 Input으로 열어 읽는다. 읽은 데이터를 bOutExists에 기록한다.
bool_t CEffect_Tool_V2::Read_DocumentSource(
	const std::filesystem::path& Path, string& strOutBytes, bool_t& bOutExists, string& strOutError)
{
	strOutBytes.clear();
	error_code Error;
	bOutExists = std::filesystem::exists(Path, Error);

	if (Error)
	{
		strOutError = "Cannot inspect effect source: " + Error.message();
		return false;
	}

	if (!bOutExists)
	{
		return true;
	}

	ifstream Input(Path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!Input.is_open())
	{
		strOutError = "Cannot open effect source: " + Path.string();
		return false;
	}

	strOutBytes.assign(std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>());

	if (Input.bad())
	{
		strOutError = "Cannot read effect source: " + Path.string();
		return false;
	}

	return true;
}

// CEffectV2Document::Is_ValidEffectId(strEffectId) 검사를 통과하지 못한 경우 false를 반환한다. false 값을 m_bDocumentsScanned에 기록한다. Document.strDisplayName 값을 m_strLoadedDocumentDisplayName에 대응시켜 기록한다.
bool_t CEffect_Tool_V2::Save_Document()
{
	const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();
	const string strEffectId = m_szEffectId;

	if (nullptr == pPreview)
	{
		m_strDocumentStatus = "Create Effect first; Save writes the live preview.";
		return false;
	}

	if (!CEffectV2Document::Is_ValidEffectId(strEffectId))
	{
		m_strDocumentStatus = "Effect ID must be 1-80 chars of [A-Za-z0-9._-].";
		return false;
	}

	EFFECT_V2_DOCUMENT Document;
	(void)Capture_PreviewDocument(Document);
	string strError;
	const string strBytes = CEffectV2Document::Serialize_Document(Document);
	EFFECT_V2_DOCUMENT Validated;

	if (!CEffectV2Document::Parse_Document(strBytes, Validated, strError))
	{
		m_strDocumentStatus = "Save rejected: " + strError;
		return false;
	}

	const std::filesystem::path Path = CEffectV2Document::Document_Path(strEffectId);
	string strCurrentBytes;
	bool_t bExists = false;

	// 판단 1. CEffectV2Document::Write_AtomicFile도 Path를 사용하므로 먼저 Read_DocumentSource의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Read_DocumentSource(Path, strCurrentBytes, bExists, strError))
	{
		m_strDocumentStatus = "Save rejected: " + strError;
		return false;
	}

	if (strEffectId == m_strLoadedDocumentId)
	{
		if (!bExists || strCurrentBytes != m_strLoadedDocumentBytes)
		{
			m_strDocumentStatus = "Save rejected: the loaded effect source was changed or deleted. "
								  "Load its current version or use a new Effect ID; the saved source was preserved.";
			return false;
		}
	}
	else if (bExists)
	{
		m_strDocumentStatus = "Save rejected: this Effect ID already exists and was not loaded. "
							  "Load it first or use a new Effect ID; the saved source was preserved.";
		return false;
	}

	if (!CEffectV2Document::Write_AtomicFile(Path, strBytes, strError))
	{
		m_strDocumentStatus = strError;
		return false;
	}

	m_strLoadedDocumentId = strEffectId;
	m_strLoadedDocumentDisplayName = Document.strDisplayName;
	m_strLoadedDocumentBytes = strBytes;
	m_bDocumentsScanned = false;
	m_strDocumentStatus = "Saved " + strEffectId + ".effectv2.json." + Refresh_EffectV2AfterSave();

	return true;
}

// CEffectV2Document::Is_ValidEffectId(strEffectId) 검사를 통과하지 못한 경우 false를 반환한다. strBytes의 내용을 m_strLoadedDocumentBytes로 이동해 보관한다. Document.eType 값을 m_eType에 대응시켜 기록한다.
bool_t CEffect_Tool_V2::Load_Document(const string& strEffectId)
{
	if (!CEffectV2Document::Is_ValidEffectId(strEffectId))
	{
		m_strDocumentStatus = "Load rejected: Effect ID must be 1-80 chars of [A-Za-z0-9._-].";
		return false;
	}

	EFFECT_V2_DOCUMENT Document;
	string strError;
	string strBytes;
	bool_t bExists = false;

	if (!Read_DocumentSource(CEffectV2Document::Document_Path(strEffectId), strBytes, bExists, strError))
	{
		m_strDocumentStatus = "Load rejected (" + strEffectId + "): " + strError;
		return false;
	}

	if (!bExists)
	{
		m_strDocumentStatus = "Load rejected: effect source does not exist (" + strEffectId + ").";
		return false;
	}

	if (!CEffectV2Document::Parse_Document(strBytes, Document, strError))
	{
		m_strDocumentStatus = "Load rejected (" + strEffectId + "): " + strError;
		return false;
	}

	// 판단 1. 파일 내용의 이펙트 ID를 사용자가 고른 ID와 대조한다. 다른 문서는 자원 슬롯과 미리보기 객체를 바꾸기 전에 거절한다.
	if (Document.strEffectId != strEffectId)
	{
		m_strDocumentStatus = "Load rejected: effect ID does not match its source filename.";
		return false;
	}

	const EFFECT_TYPE ePreviousType = m_eType;
	const SLOT_BINDINGS PreviousBindings = m_SlotBindings[static_cast<size_t>(Document.eType)];

	m_eType = Document.eType;
	SLOT_BINDINGS& Bindings = Current_Bindings();
	Bindings[static_cast<size_t>(RESOURCE_SLOT::MESH)] = Document.Desc.strMeshAssetId;

	for (size_t iInput = 0u; iInput < Document.Desc.TextureAssetIds.size(); ++iInput)
	{
		Bindings[static_cast<size_t>(RESOURCE_SLOT::BASE) + iInput] = Document.Desc.TextureAssetIds[iInput];
	}

	if (!Spawn_Preview(Document.Desc, Document.Parts, Document.strAnimationClip))
	{
		m_SlotBindings[static_cast<size_t>(Document.eType)] = PreviousBindings;
		m_eType = ePreviousType;
		m_strDocumentStatus = "Load failed (" + strEffectId + "): " + m_strPreviewStatus;
		return false;
	}

	m_strLoadedDocumentId = strEffectId;
	m_strLoadedDocumentDisplayName = Document.strDisplayName;
	m_strLoadedDocumentBytes = std::move(strBytes);
	std::snprintf(m_szEffectId, sizeof(m_szEffectId), "%s", strEffectId.c_str());
	m_strDocumentStatus = "Loaded " + strEffectId;

	return true;
}

string CEffect_Tool_V2::Domain_FromRelativePath(const std::filesystem::path& EffectRelative)
{
	string Domain;
	const std::filesystem::path Parent = EffectRelative.parent_path();

	// 판단 1. 이펙트의 상대 부모 경로에서 도메인을 구성해 리소스 트리의 분류 키를 만든다.
	for (const std::filesystem::path& Component : Parent)
	{
		const string Name = Component.string();

		if (Is_AssetKindFolder(Name))
		{
			break;
		}

		if (!Domain.empty())
		{
			Domain += '/';
		}

		Domain += Name;
	}

	if (Domain.empty() && Parent.begin() != Parent.end())
	{
		Domain = Parent.begin()->string();
	}

	return Domain;
}

NS_END

NS_BEGIN(EffectToolV2Private)

constexpr const wchar_t* TARGET_LAYER_TAG = L"Layer_EffectPreviewV2Target";
constexpr f32_t BINDING_FRAME_RATE = 30.f;
constexpr const char* VALTAN_TARGET_ARCHETYPE_ID = "BOSS_VALTAN";

/* 바인딩 소유자는 실제 골격이다. MN_RPCT_00은 MN_RPCT_05의 리그와 클립을
	   공유하므로 두 경우 모두 MN_RPCT_05에 저장한다. */
// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow에서 pAssetName·pLabel 값을 읽는다.
struct KOUKU_PREVIEW_TARGET final
{
	const char* pAssetName;
	const char* pLabel;
	const char* pBindingArchetypeId;
};

constexpr array<KOUKU_PREVIEW_TARGET, 4u> KOUKU_PREVIEW_TARGETS = {
	KOUKU_PREVIEW_TARGET{"MN_RPCZ_00", "Kouku clown, 91 clips", "MN_RPCZ_00"},
	KOUKU_PREVIEW_TARGET{"MN_RPCT_05", "Saydon with Kouku parts, 249 clips", "MN_RPCT_05"},
	KOUKU_PREVIEW_TARGET{"MN_RPCT_00", "Saydon plain body, same rig as 05", "MN_RPCT_05"},
	KOUKU_PREVIEW_TARGET{"MN_RPCT_06", "Large Saydon, own rig, 34 clips", "MN_RPCT_06"},
};

constexpr const char* ARENA_BOSS_ARCHETYPE_PREFIX = "BOSS_KOUKUSAYDON_";
constexpr array<const char*, 6u> ARENA_BOSS_ARCHETYPES = {
	"BOSS_KOUKUSAYDON_G1_SAYDON",
	"BOSS_KOUKUSAYDON_G1_KOUKU",
	"BOSS_KOUKUSAYDON_G2_BIG_SAYDON",
	"BOSS_KOUKUSAYDON_G2_KOUKU",
	"BOSS_KOUKUSAYDON_G3_SAYDON",
	"BOSS_KOUKUSAYDON_BINGO_SAYDON",
};

// 대표 호출 위치 · CEffect_Tool_V2::Render_KoukuPatternSection (strAssetName에 m_Target.strArchetypeId 전달)
// KOUKU_PREVIEW_TARGETS를 순회해 조건에 맞는 항목의 &Entry를 반환한다. 찾지 못하면 nullptr다.
const KOUKU_PREVIEW_TARGET* Find_KoukuPreviewTarget(const string_view strAssetName)
{
	// 판단 1. KOUKU_PREVIEW_TARGETS의 항목이 조건을 만족하면 &Entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const KOUKU_PREVIEW_TARGET& Entry : KOUKU_PREVIEW_TARGETS)
	{
		if (strAssetName == Entry.pAssetName)
		{
			return &Entry;
		}
	}

	return nullptr;
}

// 호출 위치 · CEffect_Tool_V2::Spawn_PreviewBodyTarget (반환값을 pAsset에 저장)
// ANIMATION_PREVIEW_ASSETS를 순회해 조건에 맞는 항목의 &Asset를 반환한다. 찾지 못하면 nullptr다.
const ANIMATION_PREVIEW_ASSET* Find_PreviewAsset(const string_view strAssetName)
{
	// 판단 1. ANIMATION_PREVIEW_ASSETS의 항목이 조건을 만족하면 &Asset을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const ANIMATION_PREVIEW_ASSET& Asset : ANIMATION_PREVIEW_ASSETS)
	{
		if (strAssetName == Asset.pAssetName)
		{
			return &Asset;
		}
	}

	return nullptr;
}

/* 파츠가 이 포인터를 보관한다. 항등행렬을 넘겨 몸체의 변환만 월드
	   원점에 반영한다. */
const float4x4_t PREVIEW_BODY_PARENT_IDENTITY{
	1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};

// 호출 위치 · CEffect_Tool_V2::Spawn_PreviewBodyTarget
// Asset.fPreviewYawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool_t Register_PreviewBodyPrototype(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const ANIMATION_PREVIEW_ASSET& Asset,
	const uint32_t iLevel,
	string& strOutError)
{
	const std::filesystem::path ModelPath = CRuntimeAssetRoot::Resolve(Asset.pModelAssetId);
	error_code Error;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (ModelPath.empty() || !std::filesystem::is_regular_file(ModelPath, Error))
	{
		strOutError = string("Preview body model is missing from Resources: ") + Asset.pModelAssetId;
		return false;
	}

	const matrix_t PreviewTransform = XMMatrixScaling(Asset.fPreviewScale, Asset.fPreviewScale, Asset.fPreviewScale) *
									  XMMatrixRotationY(XMConvertToRadians(Asset.fPreviewYawDegrees));
	MODEL_ASSET_LOAD_DESC Description;

	if (Asset.bPlayableClassBody && (nullptr == Asset.pAssetName || '\0' == Asset.pAssetName[0]))
	{
		strOutError = "Playable preview body has no catalog identity.";
		return false;
	}

	if (!CActorCatalog::Build_ModelLoadDescription(
			Asset.pModelAssetId,
			Description,
			strOutError,
			Asset.bPlayableClassBody ? string_view(Asset.pAssetName) : string_view{}))
	{
		return false;
	}

	unique_ptr<CModel> pModel = CModel::Create(pDevice, pContext, MODEL::ANIM, Description, PreviewTransform);

	// 판단 2. pModel의 멤버 Attach_AnimationSet에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		strOutError = string("Preview body model failed to decode: ") + Asset.pModelAssetId;
		return false;
	}

	if (nullptr != Asset.pAnimationSetAssetId)
	{
		const std::filesystem::path DonorPath = CRuntimeAssetRoot::Resolve(Asset.pAnimationSetAssetId);
		unique_ptr<CModel> pDonor;

		if (!DonorPath.empty() && std::filesystem::is_regular_file(DonorPath, Error))
		{
			pDonor = CModel::Create(pDevice, pContext, MODEL::ANIM, DonorPath.string().c_str(), PreviewTransform);
		}

		if (nullptr == pDonor || FAILED(pModel->Attach_AnimationSet(*pDonor)))
		{
			strOutError = string("Preview animation set is not admitted: ") + Asset.pAnimationSetAssetId;
			return false;
		}
	}

	if (FAILED(CGameInstance::Get().Add_Prototype(iLevel, Asset.pPrototypeTag, std::move(pModel))))
	{
		strOutError = string("Preview body prototype registration failed: ") + Asset.pModelAssetId;
		return false;
	}

	return true;
}

// 대표 호출 위치 · CEffect_Tool_V2::Build_ValtanTimeline
// strStageKind의 "WINDUP" 토큰을 WORLD_ENTITY_ACTION::PATTERN_WINDUP로 해석해 eOutAction에 기록한다.
bool_t Resolve_ValtanStageAction(const string_view strStageKind, LostArk::Shared::WORLD_ENTITY_ACTION& eOutAction)
{
	using LostArk::Shared::WORLD_ENTITY_ACTION;

	if ("WINDUP" == strStageKind)
	{
		eOutAction = WORLD_ENTITY_ACTION::PATTERN_WINDUP;
	}
	else if ("ACTIVE" == strStageKind || "GROGGY" == strStageKind)
	{
		eOutAction = WORLD_ENTITY_ACTION::PATTERN_ACTIVE;
	}
	else if ("RECOVERY" == strStageKind || "PART_BREAK" == strStageKind)
	{
		eOutAction = WORLD_ENTITY_ACTION::PATTERN_RECOVERY;
	}
	else
	{
		return false;
	}

	return true;
}

NS_END

using namespace EffectToolV2Private;

NS_BEGIN(Client)

bool_t CEffect_Tool_V2::Collect_BoneNames(const string& strModelAssetId, vector<string>& OutNames)
{
	OutNames.clear();
	MODEL_ASSET_LOAD_DESC Desc{};
	Desc.meshPath = CRuntimeAssetRoot::Resolve(std::filesystem::path(strModelAssetId));

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Desc.meshPath.empty())
	{
		return false;
	}

	Desc.assetRoot = CRuntimeAssetRoot::Get();
	MODEL_ASSET_DATA Asset{};

	if (!CModelDecoderRegistry::Get().Decode(Desc, Asset))
	{
		return false;
	}

	// 판단 2. OutNames에 넣을 값은 Asset.skeleton.bones의 각 항목에서 가져온다.
	for (const MODEL_BONE_DATA& Bone : Asset.skeleton.bones)
	{
		OutNames.push_back(Bone.name);
	}

	return !OutNames.empty();
}

NS_END

// 호출 위치 · Resolve_SpawnAnchorPosition (반환값을 pCharacter에 저장)
static shared_ptr<Client::CCharacter> Resolve_SpawnAnchorCharacter()
{
	// 판단 1. 장면 캐릭터 등 사용 가능한 애니메이션 타깃에서 이펙트를 붙일 캐릭터를 찾고 없으면 nullptr를 반환한다.
	if (const auto pCharacter = Client::CAnimationTargetService::Resolve_SceneCharacter())
	{
		return pCharacter;
	}

	if (const auto* pArena = Client::CLevel_KoukuSaydonArena::Get_Active())
	{
		return pArena->Get_LocalCharacter();
	}

	if (const auto* pArena = Client::CLevel_ValtanArena::Get_Active())
	{
		return pArena->Get_LocalCharacter();
	}

	return nullptr;
}

// 대표 호출 위치 · CEffect_Tool_V2::Spawn_Target (반환값을 vPosition에 저장)
// 미리보기 캐릭터의 Transform에서 이펙트 생성 위치를 얻고 대상이 없으면 카메라 위치와 전방 방향을 이용해 대체 위치를 계산한다.
static float3_t Resolve_SpawnAnchorPosition()
{
	float3_t vPosition{0.f, 0.f, 0.f};

	if (const auto pCharacter = Resolve_SpawnAnchorCharacter();
		nullptr != pCharacter && nullptr != pCharacter->Get_Transform())
	{
		XMStoreFloat3(
			&vPosition,
			pCharacter->Get_Transform()->Get_State(STATE::POSITION) + XMVectorSet(2.5f, 0.f, 0.f, 0.f));
		return vPosition;
	}

	CGameInstance& GameInstance = CGameInstance::Get();

	const float4_t* pCameraPosition = GameInstance.Get_CamPosition();
	const float4x4_t* pCameraWorld = GameInstance.Get_InverseTransform(D3DTS::VIEW);

	if (nullptr != pCameraPosition && nullptr != pCameraWorld)
	{
		const vector_t Look = XMVector3Normalize(XMLoadFloat4x4(pCameraWorld).r[2]);

		XMStoreFloat3(&vPosition, XMLoadFloat4(pCameraPosition) + Look * 5.f);
	}

	return vPosition;
}

NS_BEGIN(Client)

// true 값을 m_bAttachWindowOpen에 기록한다. Key.strStableId 값을 m_strBindingGroupId에 대응시켜 기록한다.
bool_t CEffect_Tool_V2::Open_Attach(const EFFECT_RESOURCE_KEY& Key)
{
	if (!Open_PreviewResource(Key))
	{
		return false;
	}

	if (EFFECT_RESOURCE_OWNER_KIND::V2_GROUP == Key.eOwnerKind)
	{
		m_strBindingGroupId = Key.strStableId;
	}
	else
	{
		m_strBindingGroupId.clear();
	}

	m_bAttachWindowOpen = true;

	return true;
}

// Key가 유효하지 않은 경우 false를 반환한다. pResources에서 Key에 대응하는 항목을 찾는다.
bool_t CEffect_Tool_V2::Open_PreviewResource(const EFFECT_RESOURCE_KEY& Key)
{
	if (!Key.Is_Valid())
	{
		m_strDocumentStatus = "Typed Effect owner rejected an invalid resource key.";
		return false;
	}

	const shared_ptr<const EFFECT_RESOURCE_CATALOG_SNAPSHOT> pResources = CEffectResourceCatalog::Get().Get_Snapshot();

	const EFFECT_RESOURCE_DESCRIPTOR* pDescriptor = nullptr == pResources ? nullptr : pResources->Find(Key);

	if (nullptr == pDescriptor || !pDescriptor->Capabilities.bCanLoad)
	{
		m_strDocumentStatus = "Typed Effect owner rejected a stale or unresolved resource key: " + Key.strStableId;
		return false;
	}

	// 판단 1. 카탈로그의 로드 가능 여부를 확인한 뒤 V2 잎 문서와 그룹 문서를 각각의 reader로 보낸다. 열기 실패는 해당 리소스의 상태로 남긴다.
	if (EFFECT_RESOURCE_OWNER_KIND::V2_LEAF == Key.eOwnerKind)
	{
		m_bGroupWindowOpen = false;
		return Load_Document(Key.strStableId);
	}

	if (EFFECT_RESOURCE_OWNER_KIND::V2_GROUP == Key.eOwnerKind)
	{
		m_bGroupWindowOpen = true;

		const bool_t bLoaded = Load_Group(Key.strStableId);

		if (!bLoaded)
		{
			m_strDocumentStatus = m_strGroupStatus;
		}

		return bLoaded;
	}

	m_strDocumentStatus = "Typed Effect owner cannot open a V1 document; dispatch it to the "
						  "direct-authored Effect editor.";

	return false;
}

void CEffect_Tool_V2::Render_AttachWindow()
{
	if (!m_bAttachWindowOpen)
	{
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(460.f, 640.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("Effect Attach v2", &m_bAttachWindowOpen))
	{
		ImGui::End();
		return;
	}

	Claim_AuthoringInteraction();
	EFFECT_V2_TARGET_VIEW View;
	const bool_t bHasTarget = Resolve_TargetView(View);
	const shared_ptr<Engine::CModel> pModel = bHasTarget ? View.pModel : nullptr;

	ImGui::SeparatorText("Target (NPC / vehicle / Valtan / KoukuSaydon body)");

	const vector<NPC_ACTOR_ENTRY>& Npcs = CActorCatalog::Get_Npcs();

	// 판단 1. ‘Archetype’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Archetype",
			m_strSelectedArchetypeId.empty() ? "(select)" : m_strSelectedArchetypeId.c_str()))
	{
		// 판단 1-1. ‘BOSS_VALTAN (Valtan)’에 선택 입력이 들어온 프레임에만 m_strSelectedArchetypeId에
		// VALTAN_TARGET_ARCHETYPE_ID 값을 저장한다.
		if (ImGui::Selectable("BOSS_VALTAN  (Valtan)", VALTAN_TARGET_ARCHETYPE_ID == m_strSelectedArchetypeId))
		{
			m_strSelectedArchetypeId = VALTAN_TARGET_ARCHETYPE_ID;
		}

		ImGui::Separator();
#ifdef _DEBUG
		if (const CLevel_KoukuSaydonArena* pArena = CLevel_KoukuSaydonArena::Get_Active())
		{
			ImGui::TextDisabled("Live arena bosses (Server-spawned, real body/scale)");

			for (const char* pArchetypeId : ARENA_BOSS_ARCHETYPES)
			{
				const BOSS_ACTOR_ENTRY* pBoss = CActorCatalog::Find_Boss(pArchetypeId);

				// 판단 1-2. pBoss의 멤버 bodyModel에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (nullptr == pBoss)
				{
					continue;
				}

				const bool_t bLive = nullptr != pArena->Debug_FindArenaBoss(pArchetypeId);
				const string strLabel = string(pArchetypeId) + "  (" +
										std::filesystem::path(pBoss->bodyModel).stem().string() +
										(bLive ? ", live)" : ", not spawned)");

				ImGui::BeginDisabled(!bLive);

				if (ImGui::Selectable(strLabel.c_str(), pArchetypeId == m_strSelectedArchetypeId))
				{
					m_strSelectedArchetypeId = pArchetypeId;
				}

				ImGui::EndDisabled();
			}

			ImGui::Separator();
		}
#endif
		ImGui::TextDisabled("Preview bodies (tool-spawned, admission scale)");

		for (const KOUKU_PREVIEW_TARGET& Entry : KOUKU_PREVIEW_TARGETS)
		{
			const string strLabel = string(Entry.pAssetName) + "  (" + Entry.pLabel + ")";

			if (ImGui::Selectable(strLabel.c_str(), Entry.pAssetName == m_strSelectedArchetypeId))
			{
				m_strSelectedArchetypeId = Entry.pAssetName;
			}
		}

		ImGui::Separator();

		for (const NPC_ACTOR_ENTRY& Entry : Npcs)
		{
			// 판단 1-3. 이번 순회의 시각 기준은 "supported"이다. Entry.runtimeStatus 값이 다르면 이 항목을 건너뛴다.
			if (Entry.runtimeStatus != "supported")
			{
				continue;
			}

			const string strLabel =
				Entry.archetypeId + "  (" + std::filesystem::path(Entry.modelAssetId).stem().string() + ")";

			if (ImGui::Selectable(strLabel.c_str(), Entry.archetypeId == m_strSelectedArchetypeId))
			{
				m_strSelectedArchetypeId = Entry.archetypeId;
			}
		}

		ImGui::Separator();

		for (const VEHICLE_ACTOR_ENTRY& Entry : CActorCatalog::Get_Vehicles())
		{
			const string strLabel = Entry.archetypeId + "  (vehicle " + std::to_string(Entry.vehicleId) + ")";

			if (ImGui::Selectable(strLabel.c_str(), Entry.archetypeId == m_strSelectedArchetypeId))
			{
				m_strSelectedArchetypeId = Entry.archetypeId;
			}
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(m_strSelectedArchetypeId.empty());

	if (ImGui::Button("Spawn Target"))
	{
		Spawn_Target(m_strSelectedArchetypeId);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!bHasTarget);

	if (ImGui::Button("Despawn"))
	{
		Despawn_Target();
	}

	ImGui::EndDisabled();

	if (bHasTarget)
	{
		ImGui::Text("Live: %s", m_strTargetArchetypeId.c_str());
		ImGui::BeginDisabled(m_bTargetBorrowed);
		bool runtimeOnTarget = m_bTargetBorrowed || m_bRuntimeOnTarget;

		if (ImGui::Checkbox("Runtime spawns on target", &runtimeOnTarget))
		{
			m_bRuntimeOnTarget = runtimeOnTarget;

			if (!m_bTargetBorrowed)
			{
				CEffectV2Runtime::Set_Ignored(m_Target, !m_bRuntimeOnTarget);
			}

			if (m_bRuntimeOnTarget && nullptr != pModel)
			{
				const char_t* pClip = pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

				if (nullptr != pClip)
				{
					CEffectV2Runtime::Notify_Clip(m_Target, pClip);
				}
			}
		}

		ImGui::EndDisabled();

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Let CEffectV2Runtime apply the saved bindings to this tool target (in-game behaviour check). Hide the preview to avoid doubles.");
		}

		float3_t vPosition = m_vTargetPosition;
		f32_t fYaw = m_fTargetYawDegrees;
		ImGui::BeginDisabled(m_bTargetBorrowed);

		if (ImGui::DragFloat3("Target Position", &vPosition.x, 0.05f))
		{
			Move_Target(vPosition, fYaw);
		}

		if (ImGui::DragFloat("Target Yaw (deg)", &fYaw, 1.f, -360.f, 360.f))
		{
			Move_Target(vPosition, fYaw);
		}

		if (ImGui::Button("Beside Character"))
		{
			vPosition = Resolve_SpawnAnchorPosition();
			Move_Target(vPosition, fYaw);
		}

		ImGui::EndDisabled();

		if (m_bTargetBorrowed)
		{
			ImGui::TextDisabled("Live boss: position and clip are Server-driven.");
		}
	}

	if (!m_bTargetBorrowed && nullptr != pModel && 0u < pModel->Get_NumAnimations())
	{
		ImGui::SeparatorText("Target Playback");

		const uint32_t iCurrent = pModel->Get_CurrentAnimIndex();
		const char_t* pCurrentName = pModel->Get_AnimationName(iCurrent);

		if (ImGui::BeginCombo("Target Clip", nullptr != pCurrentName ? pCurrentName : "(none)"))
		{
			for (uint32_t iClip = 0u; iClip < pModel->Get_NumAnimations(); ++iClip)
			{
				const char_t* pName = pModel->Get_AnimationName(iClip);

				if (nullptr == pName)
				{
					continue;
				}

				if (ImGui::Selectable(pName, iClip == iCurrent))
				{
					if (m_bKoukuTimelineActive)
					{
						Stop_KoukuTimeline();
					}

					Play_TargetClip(pName, m_bTargetClipLoop);
				}
			}

			ImGui::EndCombo();
		}

		f32_t fPosition = 0.f;
		f32_t fDuration = 0.f;
		const bool_t bHasTrack = pModel->Get_AnimationProgress(iCurrent, fPosition, fDuration) && fDuration > 0.f;
		const f32_t fTickPerSecond = pModel->Get_AnimationTickPerSecond(iCurrent);

		if (bHasTrack)
		{
			f32_t fScrub = fPosition;
			char_t szFormat[64]{};
			std::snprintf(szFormat, sizeof(szFormat), "frame %%.1f / %.0f", fDuration);
			ImGui::SetNextItemWidth(-1.f);

			if (ImGui::SliderFloat("##TargetScrub", &fScrub, 0.f, fDuration, szFormat))
			{
				pModel->Set_AnimPaused(true);
				pModel->Set_AnimTrackPosition(iCurrent, fScrub);
			}

			if (fTickPerSecond > 0.f)
			{
				ImGui::TextDisabled("%.2f / %.2f s", fPosition / fTickPerSecond, fDuration / fTickPerSecond);
			}
		}

		const bool_t bPaused = pModel->Is_AnimPaused();

		if (ImGui::Button(bPaused ? "Play" : "Pause"))
		{
			pModel->Set_AnimPaused(!bPaused);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!bHasTrack);

		if (ImGui::Button("< Frame"))
		{
			pModel->Set_AnimPaused(true);
			pModel->Set_AnimTrackPosition(iCurrent, (std::max)(0.f, fPosition - 1.f));
		}

		ImGui::SameLine();

		if (ImGui::Button("Frame >"))
		{
			pModel->Set_AnimPaused(true);
			pModel->Set_AnimTrackPosition(iCurrent, (std::min)(fDuration, fPosition + 1.f));
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Restart Clip"))
		{
			pModel->Set_AnimTrackPosition(iCurrent, 0.f);
			m_fTargetLastClipSeconds = -1.f;

			// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock())
			{
				pPreview->Restart();
			}
		}

		ImGui::SameLine();

		if (ImGui::Checkbox("Loop", &m_bTargetClipLoop))
		{
			pModel->Set_Animation(iCurrent, m_bTargetClipLoop);
		}
	}

	Render_ValtanPatternSection();
	Render_KoukuPatternSection();

	ImGui::SeparatorText("Effect Pivot");
	int32_t iMode = static_cast<int32_t>(m_ePivotMode);

	if (ImGui::Combo("Pivot Mode", &iMode, "World\0Target Bone (follow)\0Target Bone (snap once)\0"))
	{
		m_ePivotMode = static_cast<PIVOT_MODE>(iMode);

		// 판단 4. PIVOT_MODE::TARGET_BONE_FIXED 상태에 들어온 경우의 동작은 Snap_PivotToTarget 호출로 처리한다.
		if (PIVOT_MODE::TARGET_BONE_FIXED == m_ePivotMode)
		{
			Snap_PivotToTarget();
		}
	}

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"follow: pivot tracks the bone every frame. snap once: pivot is captured from the bone at spawn/restart and then stays put (ground decals, summoning circles).");
	}

	if (PIVOT_MODE::TARGET_BONE_FIXED == m_ePivotMode)
	{
		ImGui::SameLine();

		if (ImGui::SmallButton("Snap Now"))
		{
			Snap_PivotToTarget();
		}
	}

	ImGui::BeginDisabled(m_TargetBoneNames.empty());

	if (ImGui::BeginCombo("Pivot Bone", m_strPivotBone.empty() ? "(none)" : m_strPivotBone.c_str()))
	{
		for (const string& strBone : m_TargetBoneNames)
		{
			if (ImGui::Selectable(strBone.c_str(), strBone == m_strPivotBone))
			{
				m_strPivotBone = strBone;
			}
		}

		ImGui::EndCombo();
	}

	ImGui::EndDisabled();
	int32_t iRotation = static_cast<int32_t>(m_ePivotRotation);

	if (ImGui::Combo("Pivot Rotation", &iRotation, "Bone\0Target Yaw\0World\0"))
	{
		m_ePivotRotation = static_cast<PIVOT_ROTATION>(iRotation);
	}

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Bone: inherit bone orientation. Target Yaw: bone position + target facing (default). World: bone position only.");
	}

	if (PIVOT_MODE::TARGET_BONE == m_ePivotMode && !bHasTarget)
	{
		ImGui::TextDisabled("Spawn a target to follow a bone.");
	}

	ImGui::InputInt("Spawn Frame (30 fps)", &m_iSpawnFrame);
	m_iSpawnFrame = (std::max)(0, (std::min)(m_iSpawnFrame, 18000));
	ImGui::TextDisabled(
		"Effect restarts when the target clip passes the spawn frame (= %u ms).",
		static_cast<uint32_t>(static_cast<f32_t>(m_iSpawnFrame) * 1000.f / BINDING_FRAME_RATE));

	ImGui::SeparatorText("Bindings (Data/Effects/V2/Bindings)");

	const bool_t bDirectBindingMutationAllowed = VALTAN_TARGET_ARCHETYPE_ID != m_strTargetArchetypeId;

	if (!m_strTargetArchetypeId.empty() && !bDirectBindingMutationAllowed)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.72f, 0.18f, 1.f),
			"BOSS_VALTAN bindings are READ ONLY here. Use Action Composition and "
			"its canonical Save command.");
	}

	const char_t* pClipForBinding =
		nullptr != pModel ? pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex()) : nullptr;
	string strStageForBinding;
	uint32_t iStageOffsetForBinding = 0u;

	if (m_bValtanTimelineActive)
	{
		size_t iSpawnStage = 0u;

		if (Try_ResolveValtanTimelineStage(
				static_cast<uint32_t>((std::max)(0, m_iValtanSpawnTimelineMs)),
				iSpawnStage,
				iStageOffsetForBinding))
		{
			strStageForBinding = m_ValtanTimeline[iSpawnStage].strActionId;
		}
	}

	const bool_t bStageBinding = !strStageForBinding.empty();

	if (!m_bGroupsScanned)
	{
		Scan_Groups();
	}

	const string strBindAsLabel = m_strBindingGroupId.empty() ? "(effect document)" : "group: " + m_strBindingGroupId;

	if (ImGui::BeginCombo("Bind As", strBindAsLabel.c_str()))
	{
		if (ImGui::Selectable("(effect document)", m_strBindingGroupId.empty()))
		{
			m_strBindingGroupId.clear();
		}

		for (const string& strGroup : m_Groups)
		{
			if (ImGui::Selectable(strGroup.c_str(), strGroup == m_strBindingGroupId))
			{
				m_strBindingGroupId = strGroup;
			}
		}

		ImGui::EndCombo();
	}

	const bool_t bGroupBinding = !m_strBindingGroupId.empty();
	ImGui::DragFloat3("Binding Offset", &m_vBindingOffset.x, 0.01f);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Pivot-local placement for this binding row. Group child offsets stack on top, so the same group can aim differently per hit.");
	}

	ImGui::DragFloat("Binding Yaw", &m_fBindingYawDegrees, 0.5f, -360.f, 360.f);

	if (!m_strBindingGroupId.empty())
	{
		ImGui::SameLine();

		if (ImGui::SmallButton(0u != m_iGroupPreviewHandle ? "Restart Preview" : "Preview Here"))
		{
			if (m_Group.strGroupId == m_strBindingGroupId || Load_Group(m_strBindingGroupId))
			{
				Play_GroupPreview();
			}
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Plays the bound group at the current pivot; Binding Offset/Yaw move it live while it runs.");
		}
	}

	ImGui::Text(
		"%s: %s | %s: %s | Bone: %s",
		bGroupBinding ? "Group" : "Effect",
		bGroupBinding ? m_strBindingGroupId.c_str() : ('\0' == m_szEffectId[0] ? "(none)" : m_szEffectId),
		bStageBinding ? "Stage" : "Clip",
		bStageBinding ? strStageForBinding.c_str() : (nullptr != pClipForBinding ? pClipForBinding : "(none)"),
		m_strPivotBone.empty() ? "(none)" : m_strPivotBone.c_str());
	ImGui::BeginDisabled(
		!bDirectBindingMutationAllowed || (!bGroupBinding && '\0' == m_szEffectId[0]) || !bHasTarget ||
		(!bStageBinding && nullptr == pClipForBinding));

	if (ImGui::Button("Add / Update Binding"))
	{
		EFFECT_BINDING Binding;

		if (bGroupBinding)
		{
			Binding.strGroupId = m_strBindingGroupId;
		}
		else
		{
			Binding.strEffectId = m_szEffectId;
		}

		if (bStageBinding)
		{
			Binding.strStage = strStageForBinding;
			Binding.iStartMs = iStageOffsetForBinding;
		}
		else
		{
			Binding.strClip = pClipForBinding;
			Binding.iStartMs = static_cast<uint32_t>(static_cast<f32_t>(m_iSpawnFrame) * 1000.f / BINDING_FRAME_RATE);
		}

		Binding.strBone = PIVOT_MODE::WORLD != m_ePivotMode ? m_strPivotBone : string();
		Binding.bFollowBone = PIVOT_MODE::TARGET_BONE == m_ePivotMode;
		Binding.eRotation = m_ePivotRotation;
		Binding.vOffset = m_vBindingOffset;
		Binding.fYawDegrees = m_fBindingYawDegrees;
		bool_t bReplaced = false;

		for (EFFECT_BINDING& Existing : m_Bindings)
		{
			if (Existing.strEffectId == Binding.strEffectId && Existing.strGroupId == Binding.strGroupId &&
				Existing.strClip == Binding.strClip && Existing.strStage == Binding.strStage &&
				Existing.iStartMs == Binding.iStartMs && Existing.strBone == Binding.strBone)
			{
				Binding.bStopWithClip = Existing.bStopWithClip;
				Existing = Binding;
				bReplaced = true;
				break;
			}
		}

		if (!bReplaced)
		{
			m_Bindings.push_back(Binding);
		}

		m_strAttachStatus = bReplaced ? "Binding updated (unsaved)." : "Binding added (unsaved).";
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_strTargetArchetypeId.empty() || !bDirectBindingMutationAllowed);

	if (ImGui::Button("Save Bindings"))
	{
		Save_Bindings();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_strTargetArchetypeId.empty());

	if (ImGui::Button("Reload"))
	{
		Load_Bindings(m_strTargetArchetypeId);
	}

	ImGui::EndDisabled();

	if (m_Bindings.empty())
	{
		ImGui::TextDisabled("No bindings.");
	}

	for (size_t iIndex = 0u; iIndex < m_Bindings.size(); ++iIndex)
	{
		EFFECT_BINDING& Binding = m_Bindings[iIndex];
		ImGui::PushID(static_cast<int32_t>(iIndex));
		char_t szRow[256]{};
		const string strRowName = Binding.strGroupId.empty() ? Binding.strEffectId : "group:" + Binding.strGroupId;
		const bool_t bRowPlaced = 0.f != Binding.vOffset.x || 0.f != Binding.vOffset.y || 0.f != Binding.vOffset.z ||
								  0.f != Binding.fYawDegrees;

		std::snprintf(
			szRow,
			sizeof(szRow),
			"%s @ %s%s +%ums %s%s%s",
			strRowName.c_str(),
			Binding.strStage.empty() ? "" : "stage:",
			Binding.strStage.empty() ? Binding.strClip.c_str() : Binding.strStage.c_str(),
			Binding.iStartMs,
			Binding.strBone.empty() ? "(world)" : Binding.strBone.c_str(),
			Binding.bFollowBone ? "" : " [snap once]",
			bRowPlaced ? " [placed]" : "");

		/* 선택 행이 가로폭 전체를 사용한다. 같은 줄에 겹쳐 놓은 체크 상자와
		삭제 버튼도 클릭을 받도록 AllowOverlap을 적용한다. */
		if (ImGui::Selectable(szRow, false, ImGuiSelectableFlags_AllowOverlap))
		{
			if (Binding.strGroupId.empty())
			{
				m_strBindingGroupId.clear();
				std::snprintf(m_szEffectId, sizeof(m_szEffectId), "%s", Binding.strEffectId.c_str());
			}
			else
			{
				m_strBindingGroupId = Binding.strGroupId;
				m_bGroupWindowOpen = true;
				Load_Group(Binding.strGroupId);
			}

			m_ePivotMode = Binding.strBone.empty()
							   ? PIVOT_MODE::WORLD
							   : (Binding.bFollowBone ? PIVOT_MODE::TARGET_BONE : PIVOT_MODE::TARGET_BONE_FIXED);
			m_ePivotRotation = Binding.eRotation;
			m_vBindingOffset = Binding.vOffset;
			m_fBindingYawDegrees = Binding.fYawDegrees;

			if (!Binding.strBone.empty())
			{
				m_strPivotBone = Binding.strBone;
			}

			if (PIVOT_MODE::TARGET_BONE_FIXED == m_ePivotMode)
			{
				Snap_PivotToTarget();
			}

			if (!Binding.strStage.empty())
			{
				Try_LocateValtanStage(Binding.strStage, Binding.iStartMs);
			}
			else
			{
				if (m_bValtanTimelineActive)
				{
					Stop_ValtanTimeline();
				}

				if (m_bKoukuTimelineActive)
				{
					Stop_KoukuTimeline();
				}

				m_iSpawnFrame =
					static_cast<int32_t>(static_cast<f32_t>(Binding.iStartMs) * BINDING_FRAME_RATE / 1000.f + 0.5f);
				Play_TargetClip(Binding.strClip.c_str(), m_bTargetClipLoop);
			}
		}

		ImGui::BeginDisabled(!bDirectBindingMutationAllowed);
		ImGui::SameLine();
		ImGui::Checkbox("Stop w/ clip", &Binding.bStopWithClip);
		ImGui::SameLine();

		const bool_t bRemove = ImGui::SmallButton("Remove");
		ImGui::EndDisabled();

		if (bRemove)
		{
			m_Bindings.erase(m_Bindings.begin() + static_cast<ptrdiff_t>(iIndex));
			ImGui::PopID();
			break;
		}

		ImGui::PopID();
	}

	if (!m_strAttachStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strAttachStatus.c_str());
	}

	ImGui::End();
}

// bSpawned 조건이 꺼진 경우 false를 반환한다. 0.f 값을 m_fTargetYawDegrees에 대응시켜 기록한다.
bool_t CEffect_Tool_V2::Spawn_Target(const string& strArchetypeId)
{
	Despawn_Target();
	float3_t vPosition = Resolve_SpawnAnchorPosition();
	bool_t bSpawned = false;

	if (VALTAN_TARGET_ARCHETYPE_ID == strArchetypeId)
	{
		bSpawned = Spawn_ValtanTarget(vPosition);
	}
	else if (0u == strArchetypeId.rfind(ARENA_BOSS_ARCHETYPE_PREFIX, 0u))
	{
		bSpawned = Attach_ArenaBossTarget(strArchetypeId, vPosition);
	}
	else if (const KOUKU_PREVIEW_TARGET* pKouku = Find_KoukuPreviewTarget(strArchetypeId))
	{
		bSpawned = Spawn_PreviewBodyTarget(pKouku->pAssetName, pKouku->pBindingArchetypeId, vPosition);
	}
	else if (nullptr != CActorCatalog::Find_VehicleByArchetype(strArchetypeId))
	{
		bSpawned = Spawn_VehicleTarget(strArchetypeId, vPosition);
	}
	else
	{
		bSpawned = Spawn_NpcTarget(strArchetypeId, vPosition);
	}

	if (!bSpawned)
	{
		return false;
	}

	EFFECT_V2_TARGET_VIEW View;

	if (!Resolve_TargetView(View))
	{
		Despawn_Target();
		m_strAttachStatus = "Target spawn returned an unexpected object.";
		return false;
	}

	// 판단 1. 편집기가 전투 중인 보스를 빌려온 경우에는 직접 생성한 미리보기 객체처럼 다루면 안 된다. 타깃에서 V2 실행을 무시할지 정하는 옵션은 직접 생성한 대상에만 반영해 실제 보스의 실행 상태를 보존한다.
	if (!m_bTargetBorrowed)
	{
		CEffectV2Runtime::Set_Ignored(m_Target, !m_bRuntimeOnTarget);
	}

	m_strTargetArchetypeId = m_Target.strArchetypeId.empty() ? strArchetypeId : m_Target.strArchetypeId;
	m_vTargetPosition = vPosition;
	m_fTargetYawDegrees = 0.f;
	m_fTargetLastClipSeconds = -1.f;

	if (m_strPivotBone.empty() || !View.pModel->Has_Bone(m_strPivotBone.c_str()))
	{
		m_strPivotBone = View.pModel->Has_Bone("b_effectroot")
							 ? "b_effectroot"
							 : (m_TargetBoneNames.empty() ? string() : m_TargetBoneNames.front());
	}

	Load_Bindings(m_strTargetArchetypeId);
	m_strAttachStatus =
		(m_bTargetBorrowed ? "Attached to the live arena boss " + strArchetypeId + "."
						   : "Target " + strArchetypeId + " spawned beside the scene character.") +
		(m_strTargetArchetypeId != strArchetypeId ? " Bindings owner: " + m_strTargetArchetypeId + "." : string());

	return true;
}

// pDefinition가 null인 경우 또는 strModelTag가 비어 있는 경우 false를 반환한다. m_TargetBoneNames에 보관한 항목을 비운다. shaderProfile가 "esther"인 분기에서는 Desc.fOutlineWidth에 CEstherSummon::ESTHER_OUTLINE_WIDTH를 기록한다.
bool_t CEffect_Tool_V2::Spawn_NpcTarget(const string& strArchetypeId, const float3_t& vPosition)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	const uint32_t iLevel = GameInstance.Get_CurrentLevelID();
	const NPC_ACTOR_ENTRY* pDefinition = CActorCatalog::Find_Npc(strArchetypeId);
	const wstring_t strModelTag = CLoading_Npc::Get_ModelPrototypeTag(strArchetypeId);

	// 판단 1. pDefinition의 멤버 shaderProfile에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pDefinition || strModelTag.empty())
	{
		m_strAttachStatus = "Unknown NPC archetype: " + strArchetypeId;
		return false;
	}

	if (FAILED(CLoading_Npc::Ensure_Prototypes(m_pDevice, m_pContext, iLevel, strArchetypeId)))
	{
		m_strAttachStatus = "NPC presentation prototypes failed: " + strArchetypeId;
		return false;
	}

	CActorObject::ACTOR_DESC Desc{};
	Desc.iPrototypeLevelIndex = iLevel;
	Desc.strModelTag = strModelTag;
	Desc.strShaderTag = pDefinition->shaderProfile == "esther" ? TEXT("Prototype_Component_Shader_VtxEstherNpc")
															   : TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
	Desc.pIdleClip = pDefinition->idleClip.c_str();
	Desc.isLoop = true;
	Desc.vPosition = vPosition;
	Desc.fYawDegree = 0.f;
	Desc.fCollisionRadius = 0.f;

	if (pDefinition->shaderProfile == "esther")
	{
		Desc.fOutlineWidth = CEstherSummon::ESTHER_OUTLINE_WIDTH;
	}

	shared_ptr<CGameObject> pGameObject;

	if (FAILED(GameInstance.Add_GameObject_to_Layer(
			iLevel,
			CLoading_Npc::Get_ObjectPrototypeTag(strArchetypeId).c_str(),
			iLevel,
			TARGET_LAYER_TAG,
			&Desc,
			&pGameObject)))
	{
		m_strAttachStatus = "Target spawn failed: " + strArchetypeId;
		return false;
	}

	const shared_ptr<CActorObject> pActor = std::dynamic_pointer_cast<CActorObject>(pGameObject);

	if (nullptr == pActor || nullptr == pActor->Get_Model())
	{
		GameInstance.Remove_GameObject_from_Layer(iLevel, TARGET_LAYER_TAG, pGameObject);
		m_strAttachStatus = "Target spawn returned an unexpected object.";
		return false;
	}

	m_Target = EFFECT_V2_TARGET::From_Actor(pActor);

	vector<string> BoneNames;

	Collect_BoneNames(pDefinition->modelAssetId, BoneNames);
	m_TargetBoneNames.clear();

	// 판단 2. m_TargetBoneNames에 넣을 값은 BoneNames의 각 항목에서 가져온다.
	for (const string& strBone : BoneNames)
	{
		if (pActor->Get_Model()->Has_Bone(strBone.c_str()))
		{
			m_TargetBoneNames.push_back(strBone);
		}
	}

	const auto Strike = pDefinition->actionClips.find("esther.strike");

	if (Strike != pDefinition->actionClips.end() && !Strike->second.empty())
	{
		Play_TargetClip(Strike->second.front().c_str(), m_bTargetClipLoop);
	}

	return true;
}

// pVehicle가 null인 경우 false를 반환한다. m_TargetBoneNames에 보관한 항목을 비운다. strBone 항목을 m_TargetBoneNames 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffect_Tool_V2::Spawn_VehicleTarget(const string& strArchetypeId, const float3_t& vPosition)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	const uint32_t iLevel = GameInstance.Get_CurrentLevelID();
	const VEHICLE_ACTOR_ENTRY* pVehicle = CActorCatalog::Find_VehicleByArchetype(strArchetypeId);

	// 판단 1. pVehicle의 멤버 vehicleId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pVehicle)
	{
		m_strAttachStatus = "Unknown vehicle archetype: " + strArchetypeId;
		return false;
	}

	if (FAILED(CLoading_Vehicle::Ensure_Prototypes(m_pDevice, m_pContext, iLevel, pVehicle->vehicleId)) ||
		FAILED(CLoading_Npc::Ensure_ModelPreviewObjectPrototype(m_pDevice, m_pContext, iLevel)))
	{
		m_strAttachStatus =
			"Vehicle presentation prototypes failed: " + strArchetypeId + " " + CLoading_Vehicle::Get_Status();
		return false;
	}

	CActorObject::ACTOR_DESC Desc{};
	Desc.iPrototypeLevelIndex = iLevel;
	Desc.strModelTag = CLoading_Vehicle::Get_ModelPrototypeTag(pVehicle->vehicleId);
	Desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
	Desc.pIdleClip = pVehicle->vehicleIdleClip.c_str();
	Desc.isLoop = true;
	Desc.vPosition = vPosition;
	Desc.fYawDegree = 0.f;
	Desc.fCollisionRadius = 0.f;
	shared_ptr<CGameObject> pGameObject;

	if (FAILED(GameInstance.Add_GameObject_to_Layer(
			iLevel,
			CLoading_Npc::Get_ModelPreviewObjectPrototypeTag().c_str(),
			iLevel,
			TARGET_LAYER_TAG,
			&Desc,
			&pGameObject)))
	{
		m_strAttachStatus = "Target spawn failed: " + strArchetypeId;
		return false;
	}

	const shared_ptr<CModelPreviewActor> pActor = std::dynamic_pointer_cast<CModelPreviewActor>(pGameObject);

	// 판단 2. pActor의 멤버 Get_Model에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pActor || nullptr == pActor->Get_Model())
	{
		GameInstance.Remove_GameObject_from_Layer(iLevel, TARGET_LAYER_TAG, pGameObject);
		m_strAttachStatus = "Target spawn returned an unexpected object.";
		return false;
	}

	m_Target = EFFECT_V2_TARGET::From_Actor(pActor);

	vector<string> BoneNames;

	Collect_BoneNames(pVehicle->modelAssetId, BoneNames);
	m_TargetBoneNames.clear();

	// 판단 3. m_TargetBoneNames에 넣을 값은 BoneNames의 각 항목에서 가져온다.
	for (const string& strBone : BoneNames)
	{
		if (pActor->Get_Model()->Has_Bone(strBone.c_str()))
		{
			m_TargetBoneNames.push_back(strBone);
		}
	}

	return true;
}

// m_TargetBoneNames에 보관한 항목을 비운다. strBone 항목을 m_TargetBoneNames 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffect_Tool_V2::Spawn_ValtanTarget(const float3_t& vPosition)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	const uint32_t iLevel = GameInstance.Get_CurrentLevelID();
	const BOSS_ACTOR_ENTRY* pBoss = CActorCatalog::Find_Boss(VALTAN_TARGET_ARCHETYPE_ID);

	// 판단 1. pBoss의 멤버 presentationScale에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pBoss || pBoss->clientPresentationId != "boss.valtan.client.v1")
	{
		m_strAttachStatus = "Valtan presentation contract is not admitted.";
		return false;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!CLoading_BossValtan::Is_Ready(iLevel) &&
		FAILED(CLoading_BossValtan::Ensure_Prototypes(m_pDevice, m_pContext, iLevel)))
	{
		m_strAttachStatus = "Valtan presentation prototypes failed.";
		return false;
	}

	CValtan::VALTAN_DESC Desc{};
	Desc.iPrototypeLevelIndex = iLevel;
	Desc.vPosition = vPosition;
	Desc.fScale = pBoss->presentationScale;
	Desc.fCollisionRadius = 0.f;
	Desc.isServerAuthoritative = false;
	shared_ptr<CGameObject> pGameObject;

	if (FAILED(GameInstance.Add_GameObject_to_Layer(
			iLevel,
			TEXT("Prototype_GameObject_Valtan"),
			iLevel,
			TARGET_LAYER_TAG,
			&Desc,
			&pGameObject)))
	{
		m_strAttachStatus = "Valtan target spawn failed.";
		return false;
	}

	const shared_ptr<CValtan> pValtan = std::dynamic_pointer_cast<CValtan>(pGameObject);
	float4x4_t PresentationRoot{};

	if (nullptr == pValtan || nullptr == pValtan->Get_BodyModel() ||
		!pValtan->Try_Get_PresentationRootMatrix(&PresentationRoot))
	{
		GameInstance.Remove_GameObject_from_Layer(iLevel, TARGET_LAYER_TAG, pGameObject);
		m_strAttachStatus = "Valtan target did not expose its body presentation root.";
		return false;
	}

	m_Target = EFFECT_V2_TARGET::From_Valtan(pValtan);

	vector<string> BoneNames;

	Collect_BoneNames(pBoss->bodyModel, BoneNames);
	m_TargetBoneNames.clear();

	// 판단 3. m_TargetBoneNames에 넣을 값은 BoneNames의 각 항목에서 가져온다.
	for (const string& strBone : BoneNames)
	{
		if (pValtan->Get_BodyModel()->Has_Bone(strBone.c_str()))
		{
			m_TargetBoneNames.push_back(strBone);
		}
	}

	if (!pBoss->presentationClips.idle.empty())
	{
		Play_TargetClip(pBoss->presentationClips.idle.c_str(), m_bTargetClipLoop);
	}

	return true;
}

// true 값을 m_bTargetBorrowed에 기록한다. strBone 항목을 m_TargetBoneNames 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffect_Tool_V2::Attach_ArenaBossTarget(const string& strArchetypeId, float3_t& OutPosition)
{
#ifdef _DEBUG
	const CLevel_KoukuSaydonArena* pArena = CLevel_KoukuSaydonArena::Get_Active();
	const shared_ptr<CKoukuSaydon> pActor = nullptr == pArena ? nullptr : pArena->Debug_FindArenaBoss(strArchetypeId);
	// 판단 1. pActor의 멤버 Get_Model에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pActor || nullptr == pActor->Get_Model())
	{
		m_strAttachStatus = nullptr == pArena ? "Live arena bosses are only available inside the KoukuSaydon Arena."
											  : "Live arena boss is not spawned: " + strArchetypeId +
													". Raise its gate in F1 KoukuSaydon Arena first.";
		return false;
	}
	m_Target = EFFECT_V2_TARGET::From_Actor(pActor);
	m_bTargetBorrowed = true;
	m_TargetBoneNames.clear();
	if (const BOSS_ACTOR_ENTRY* pBoss = CActorCatalog::Find_Boss(strArchetypeId))
	{
		vector<string> BoneNames;

		Collect_BoneNames(pBoss->bodyModel, BoneNames);

		// 판단 2. m_TargetBoneNames에 넣을 값은 BoneNames의 각 항목에서 가져온다.
		for (const string& strBone : BoneNames)
		{
			if (pActor->Get_Model()->Has_Bone(strBone.c_str()))
			{
				m_TargetBoneNames.push_back(strBone);
			}
		}
	}
	if (const shared_ptr<Engine::CTransform> pTransform = pActor->Get_Transform())
	{
		XMStoreFloat3(&OutPosition, pTransform->Get_State(STATE::POSITION));
	}
	return true;
#else
	UNREFERENCED_PARAMETER(strArchetypeId);
	UNREFERENCED_PARAMETER(OutPosition);
	m_strAttachStatus = "Live arena boss attach is a Debug tool feature.";
	return false;
#endif
}

// m_TargetBoneNames에 보관한 항목을 비운다. strBone 항목을 m_TargetBoneNames 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffect_Tool_V2::Spawn_PreviewBodyTarget(
	const string& strAssetName, const string& strBindingArchetypeId, const float3_t& vPosition)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	const uint32_t iLevel = GameInstance.Get_CurrentLevelID();
	const ANIMATION_PREVIEW_ASSET* pAsset = Find_PreviewAsset(strAssetName);

	// 판단 1. pAsset의 멤버 pPrototypeTag에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pAsset || nullptr == pAsset->pPrototypeTag || nullptr == pAsset->pModelAssetId)
	{
		m_strAttachStatus = "Preview body is not an admitted authoring asset: " + strAssetName;
		return false;
	}

	CPart_Body::PART_BODY_DESC Desc{};
	Desc.pParentMatrix = &PREVIEW_BODY_PARENT_IDENTITY;
	Desc.iPrototypeLevelIndex = iLevel;
	Desc.strModelTag = pAsset->pPrototypeTag;
	Desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
	Desc.pInitialAnimation = nullptr;
	shared_ptr<CGameObject> pGameObject;

	if (FAILED(GameInstance.Add_GameObject_to_Layer(
			iLevel,
			TEXT("Prototype_GameObject_Part_Body"),
			iLevel,
			TARGET_LAYER_TAG,
			&Desc,
			&pGameObject)))
	{
		string strError;

		if (!Register_PreviewBodyPrototype(m_pDevice, m_pContext, *pAsset, iLevel, strError))
		{
			m_strAttachStatus = strError;
			return false;
		}

		pGameObject.reset();

		if (FAILED(GameInstance.Add_GameObject_to_Layer(
				iLevel,
				TEXT("Prototype_GameObject_Part_Body"),
				iLevel,
				TARGET_LAYER_TAG,
				&Desc,
				&pGameObject)))
		{
			m_strAttachStatus = "Preview body spawn failed: " + strAssetName;
			return false;
		}
	}

	const shared_ptr<CPart_Body> pBody = std::dynamic_pointer_cast<CPart_Body>(pGameObject);
	const shared_ptr<CTransform> pTransform =
		nullptr != pBody ? std::dynamic_pointer_cast<CTransform>(pBody->Get_Component(g_strTransformComTag)) : nullptr;

	if (nullptr == pBody || nullptr == pBody->Get_Model() || nullptr == pTransform)
	{
		GameInstance.Remove_GameObject_from_Layer(iLevel, TARGET_LAYER_TAG, pGameObject);
		m_strAttachStatus = "Preview body did not expose an animated CModel.";
		return false;
	}

	pTransform->Set_State(STATE::POSITION, XMVectorSet(vPosition.x, vPosition.y, vPosition.z, 1.f));
	m_Target = EFFECT_V2_TARGET::From_PreviewBody(pBody, strBindingArchetypeId);

	vector<string> BoneNames;

	Collect_BoneNames(pAsset->pModelAssetId, BoneNames);
	m_TargetBoneNames.clear();

	// 판단 2. m_TargetBoneNames에 넣을 값은 BoneNames의 각 항목에서 가져온다.
	for (const string& strBone : BoneNames)
	{
		if (pBody->Get_Model()->Has_Bone(strBone.c_str()))
		{
			m_TargetBoneNames.push_back(strBone);
		}
	}

	const shared_ptr<Engine::CModel> pModel = pBody->Get_Model();

	if (const char_t* pFirstClip = pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex()))
	{
		Play_TargetClip(pFirstClip, m_bTargetClipLoop);
	}

	return true;
}

// 입력 OutView와 m_Target를 CEffectV2Object::Resolve_TargetView에 전달한다.
bool_t CEffect_Tool_V2::Resolve_TargetView(EFFECT_V2_TARGET_VIEW& OutView) const
{
	return m_Target.Is_Valid() && CEffectV2Object::Resolve_TargetView(m_Target, OutView);
}

// 호출 위치 · CEffect_Tool_V2::Spawn_NpcTarget
// m_bTargetBorrowed 조건이 켜진 경우 이 단계에서 반환한다. 입력 pClipName와 bLoop를 View.pModel->Set_Animation에 전달한다.
void CEffect_Tool_V2::Play_TargetClip(const char_t* pClipName, const bool_t bLoop)
{
	// 판단 1. 빌린 대상의 재생 시계는 이 도구가 바꾸지 않는다. 직접 관리하는 모델에서 클립 전환이 성공한 뒤에만 V2 재생기에 그 클립을 통지한다.
	if (m_bTargetBorrowed)
	{
		m_strAttachStatus = "Live boss animation is controlled by the Server.";
		return;
	}

	EFFECT_V2_TARGET_VIEW View;

	if (nullptr == pClipName || !Resolve_TargetView(View))
	{
		return;
	}

	View.pModel->Set_AnimationSpeed(1.f);

	if (!View.pModel->Set_Animation(pClipName, bLoop))
	{
		return;
	}

	View.pModel->Set_AnimTrackPosition(View.pModel->Get_CurrentAnimIndex(), 0.f);
	m_fTargetLastClipSeconds = -1.f;
	CEffectV2Runtime::Notify_Clip(m_Target, pClipName);
}

// 화면의 “Retry” 항목의 입력 분기에서 Reload_ValtanTree를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_ValtanPatternSection()
{
	if (EFFECT_V2_TARGET_KIND::VALTAN != m_Target.eKind || !m_Target.Is_Valid())
	{
		return;
	}

	ImGui::SeparatorText("Pattern Timeline (Valtan master)");
	(void)Ensure_ValtanTree();

	if (!Can_DisplayValtanView(m_eValtanTreeAdmission))
	{
		ImGui::TextWrapped("%s", m_strValtanTreeStatus.c_str());
		ImGui::SameLine();

		// 판단 1. ‘Retry’에 선택 입력이 들어온 프레임에만 Reload_ValtanTree을 호출한다.
		if (ImGui::SmallButton("Retry"))
		{
			(void)Reload_ValtanTree(true);
		}

		return;
	}

	if (!Can_MutateValtanView(m_eValtanTreeAdmission))
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "STALE_PRESERVED / READ ONLY");
		ImGui::TextWrapped("%s", m_strValtanTreeStatus.c_str());
		ImGui::SameLine();

		if (ImGui::SmallButton("Retry"))
		{
			(void)Reload_ValtanTree(true);
			return;
		}
	}
	else
	{
		if (!m_strValtanTreeStatus.empty())
		{
			ImGui::TextDisabled("%s", m_strValtanTreeStatus.c_str());
		}

		if (ImGui::SmallButton("Refresh Pattern View"))
		{
			(void)Reload_ValtanTree(true);
			return;
		}
	}

	const bool_t bMutationAdmitted = Can_MutateValtanView(m_eValtanTreeAdmission);

#ifdef _DEBUG
	if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
	{
		const string& strSharedPatternId = pApp->Debug_GetSelectedCompletePlayPatternId();

		if (!strSharedPatternId.empty())
		{
			m_iValtanPatternSelection = Find_ValtanPatternIndex(strSharedPatternId);
		}
	}
#endif
	const char* pPatternLabel =
		m_iValtanPatternSelection >= 0 && m_iValtanPatternSelection < static_cast<int32_t>(m_ValtanPatterns.size())
			? m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)]->strPatternId.c_str()
			: "(select)";

	if (ImGui::BeginCombo("Pattern", pPatternLabel))
	{
		for (int32_t iIndex = 0; iIndex < static_cast<int32_t>(m_ValtanPatterns.size()); ++iIndex)
		{
			const VALTAN_PATTERN_VIEW& Pattern = *m_ValtanPatterns[static_cast<size_t>(iIndex)];
			const string strLabel = Pattern.strPatternId + "  (" + std::to_string(Pattern.Stages.size()) + " stages)";

			if (ImGui::Selectable(strLabel.c_str(), iIndex == m_iValtanPatternSelection))
			{
				m_iValtanPatternSelection = iIndex;
#ifdef _DEBUG
				if (bMutationAdmitted)
				{
					if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
					{
						(void)pApp->Debug_SelectCompletePlayPattern(Pattern.strPatternId);
					}
				}
#endif
				if (m_bValtanTimelineActive)
				{
					Stop_ValtanTimeline();
				}
			}
		}

		ImGui::EndCombo();
	}

	int32_t iPath = static_cast<int32_t>(m_eValtanPath);

	if (ImGui::Combo("Branch Path", &iPath, "NORMAL\0COUNTER_GROGGY\0WALL_GROGGY\0PART_BREAK\0"))
	{
		m_eValtanPath = static_cast<VALTAN_PATTERN_PREVIEW_PATH>(iPath);

		if (m_bValtanTimelineActive)
		{
			Stop_ValtanTimeline();
		}
	}

	const bool_t bHasPattern =
		m_iValtanPatternSelection >= 0 && m_iValtanPatternSelection < static_cast<int32_t>(m_ValtanPatterns.size());

	ImGui::BeginDisabled(!bHasPattern || !bMutationAdmitted);

	if (ImGui::Button(
			m_bValtanTimelineActive ? (m_bValtanTimelinePaused ? "Resume Offline" : "Pause Offline")
									: "Pattern Offline"))
	{
		if (!m_bValtanTimelineActive)
		{
			if (Build_ValtanTimeline(*m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)], m_eValtanPath))
			{
				m_bValtanTimelineActive = true;
				m_bValtanTimelinePaused = false;
				m_fValtanTimelineSeconds = 0.f;
				m_iValtanSpawnTimelineMs =
					(std::min)(m_iValtanSpawnTimelineMs, static_cast<int32_t>(m_iValtanTimelineDurationMs));
				Apply_ValtanTimeline(0.f, true);

				// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();
					nullptr != pPreview && 0 == m_iValtanSpawnTimelineMs)
				{
					pPreview->Restart();
				}
			}
		}
		else
		{
			m_bValtanTimelinePaused = !m_bValtanTimelinePaused;
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!bHasPattern || !bMutationAdmitted);

	if (ImGui::Button("Complete Play (Server/Arena)"))
	{
		(void)Try_PlayValtanServerPattern();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bValtanTimelineActive || !bMutationAdmitted);

	if (ImGui::Button("Stop"))
	{
		Stop_ValtanTimeline();
	}

	ImGui::SameLine();

	if (ImGui::Button("Restart Pattern"))
	{
		m_fValtanTimelineSeconds = 0.f;
		m_bValtanTimelinePaused = false;
		Apply_ValtanTimeline(0.f, true);

		if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();
			nullptr != pPreview && 0 == m_iValtanSpawnTimelineMs)
		{
			pPreview->Restart();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!bMutationAdmitted);
	ImGui::Checkbox("Loop##Pattern", &m_bValtanTimelineLoop);
	ImGui::EndDisabled();

	if (!m_strValtanServerPatternStatus.empty())
	{
		ImGui::TextWrapped("Server: %s", m_strValtanServerPatternStatus.c_str());
	}

	ImGui::TextDisabled(
		"Arena playback uses the saved V2 document/bindings on the replicated boss. Unsaved tuning remains in the local model preview.");

	if (!m_bValtanTimelineActive)
	{
		ImGui::TextDisabled("Play a pattern to scrub its stages and place the spawn point.");
		return;
	}

	ImGui::BeginDisabled(!bMutationAdmitted);
	int32_t iTimelineMs = static_cast<int32_t>(std::lround(m_fValtanTimelineSeconds * 1000.f));
	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::SliderInt("##PatternScrub", &iTimelineMs, 0, static_cast<int32_t>(m_iValtanTimelineDurationMs), "%d ms"))
	{
		m_bValtanTimelinePaused = true;
		m_fValtanTimelineSeconds = static_cast<f32_t>(iTimelineMs) * 0.001f;
		Apply_ValtanTimeline(m_fValtanTimelineSeconds, true);
	}

	size_t iStage = 0u;
	uint32_t iStageOffsetMs = 0u;

	if (Try_ResolveValtanTimelineStage(static_cast<uint32_t>((std::max)(0, iTimelineMs)), iStage, iStageOffsetMs))
	{
		const VALTAN_TIMELINE_STAGE& Stage = m_ValtanTimeline[iStage];
		ImGui::Text(
			"Stage %zu/%zu  %s [%s]  +%u / %u ms",
			iStage + 1u,
			m_ValtanTimeline.size(),
			Stage.strActionId.c_str(),
			Stage.strStageKind.c_str(),
			iStageOffsetMs,
			Stage.iDurationMs);
	}

	if (ImGui::Button("Spawn Here"))
	{
		m_iValtanSpawnTimelineMs = (std::max)(0, iTimelineMs);
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(140.f);
	ImGui::InputInt("Spawn Point (ms)", &m_iValtanSpawnTimelineMs);
	ImGui::EndDisabled();
	m_iValtanSpawnTimelineMs =
		(std::max)(0, (std::min)(m_iValtanSpawnTimelineMs, static_cast<int32_t>(m_iValtanTimelineDurationMs)));
	size_t iSpawnStage = 0u;
	uint32_t iSpawnOffsetMs = 0u;

	if (Try_ResolveValtanTimelineStage(static_cast<uint32_t>(m_iValtanSpawnTimelineMs), iSpawnStage, iSpawnOffsetMs))
	{
		ImGui::TextDisabled(
			"Binding will store stage %s +%u ms (Server stage clock).",
			m_ValtanTimeline[iSpawnStage].strActionId.c_str(),
			iSpawnOffsetMs);
	}
}

// Can_DisplayValtanView(m_eValtanTreeAdmission) 검사를 통과한 경우 그리고 m_ValtanPatterns가 비어 있지 않은 경우 true를 반환한다.
bool_t CEffect_Tool_V2::Ensure_ValtanTree()
{
	if (!m_bValtanTreeLoadAttempted)
	{
		return Reload_ValtanTree(true);
	}

	return Can_DisplayValtanView(m_eValtanTreeAdmission) && !m_ValtanPatterns.empty();
}

// 호출 위치 · CEffect_Tool_V2::Render
bool_t CEffect_Tool_V2::Reload_ValtanTree(const bool_t bResetAutomaticRetryBudget)
{
	m_bValtanTreeLoadAttempted = true;
	m_bValtanTreeReloadRetryPending = false;

	if (bResetAutomaticRetryBudget)
	{
		m_iValtanTreeAutomaticRetryCount = 0u;
	}

	string strSelectedPatternId;

	if (m_iValtanPatternSelection >= 0 && m_iValtanPatternSelection < static_cast<int32_t>(m_ValtanPatterns.size()) &&
		nullptr != m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)])
	{
		strSelectedPatternId = m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)]->strPatternId;
	}

	const bool_t bHasPreservedView = Can_DisplayValtanView(m_eValtanTreeAdmission) && !m_ValtanPatterns.empty();

	/* 다시 읽기 전에 명령 권한부터 거둔다. 교체본 전체를
	   확정할 때까지 이전 트리는 같은 주소에 남아 화면에
	   표시할 수 있다. */
	if (m_bValtanTimelineActive)
	{
		Stop_ValtanTimeline();
	}

	m_eValtanTreeAdmission =
		bHasPreservedView ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::UNLOADED;

	VALTAN_PATTERN_TREE_VIEW Staged;
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;

	if (!CValtanPatternTree::Load(Staged, Diagnostic))
	{
		const bool_t bRetryScheduled = Diagnostic.Is_AutomaticRetryable() && Schedule_ValtanTreeReloadRetry();
		string Status = Diagnostic.strStatus;

		if (Diagnostic.Requires_ProductProjection())
		{
			Status = "REPROJECTION_REQUIRED: project the joined Valtan source "
					 "before Pattern playback or binding mutation. Recovery command: " +
					 string{VALTAN_CANONICAL_READ_DIAGNOSTIC::PRODUCT_PROJECTION_COMMAND} + " | " + Status;

			if (!Diagnostic.strRejectedPatternId.empty())
			{
				Status += " | quarantined source owner=" + Diagnostic.strRejectedPatternId;

				if (!Diagnostic.strRejectedStageId.empty())
				{
					Status += "/" + Diagnostic.strRejectedStageId;
				}
			}
		}

		if (Diagnostic.Is_AutomaticRetryable())
		{
			Status += bRetryScheduled
						  ? " | bounded automatic retry " + std::to_string(m_iValtanTreeAutomaticRetryCount) + "/" +
								std::to_string(VALTAN_TREE_MAX_AUTOMATIC_RETRY_COUNT) + " scheduled"
						  : " | automatic retry budget exhausted; press Retry";
		}

		m_eValtanTreeAdmission =
			bHasPreservedView ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanTreeStatus = bHasPreservedView ? "STALE_PRESERVED / READ ONLY: previous Valtan Pattern view was "
													"preserved after reload rejection. " +
														Status
												  : "Valtan Pattern view rejected before first commit. " + Status;

		if (m_bValtanTimelineActive)
		{
			Stop_ValtanTimeline();
		}

		return false;
	}

	size_t iPatternCount = 0u;

	for (const VALTAN_PATTERN_VIEW& Pattern : Staged.Gimmicks)
	{
		if (Pattern.bAuthoringMasterManaged && !Pattern.Stages.empty())
		{
			++iPatternCount;
		}
	}

	for (const VALTAN_PATTERN_VIEW& Pattern : Staged.Rotation)
	{
		if (Pattern.bAuthoringMasterManaged && !Pattern.Stages.empty())
		{
			++iPatternCount;
		}
	}

	if (0u == iPatternCount)
	{
		m_eValtanTreeAdmission =
			bHasPreservedView ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanTreeStatus = bHasPreservedView
									? "STALE_PRESERVED / READ ONLY: strict reload produced no master-managed "
									  "Pattern; the previous view was preserved."
									: "Valtan Pattern view rejected: strict reload produced no master-managed Pattern.";

		if (m_bValtanTimelineActive)
		{
			Stop_ValtanTimeline();
		}

		return false;
	}

	m_ValtanTree = std::move(Staged);
	m_ValtanPatterns.clear();

	// 판단 1. m_ValtanPatterns에 넣을 값은 m_ValtanTree.Gimmicks의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_VIEW& Pattern : m_ValtanTree.Gimmicks)
	{
		if (Pattern.bAuthoringMasterManaged && !Pattern.Stages.empty())
		{
			m_ValtanPatterns.push_back(&Pattern);
		}
	}

	for (const VALTAN_PATTERN_VIEW& Pattern : m_ValtanTree.Rotation)
	{
		if (Pattern.bAuthoringMasterManaged && !Pattern.Stages.empty())
		{
			m_ValtanPatterns.push_back(&Pattern);
		}
	}

	m_iValtanPatternSelection = -1;

	if (!strSelectedPatternId.empty())
	{
		const int32_t index = Find_ValtanPatternIndex(strSelectedPatternId);

		if (index >= 0)
		{
			m_iValtanPatternSelection = index;
		}
	}

	m_eValtanTreeAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;
	m_iValtanTreeAutomaticRetryCount = 0u;
	m_strValtanTreeStatus =
		"ADMITTED: loaded " + std::to_string(m_ValtanPatterns.size()) + " master pattern(s). " + Diagnostic.strStatus;

	return !m_ValtanPatterns.empty();
}

// m_iValtanTreeAutomaticRetryCount 값이 VALTAN_TREE_MAX_AUTOMATIC_RETRY_COUNT 이상인 경우 false를 반환한다. true 값을 m_bValtanTreeReloadRetryPending에 기록한다.
bool_t CEffect_Tool_V2::Schedule_ValtanTreeReloadRetry()
{
	if (m_iValtanTreeAutomaticRetryCount >= VALTAN_TREE_MAX_AUTOMATIC_RETRY_COUNT)
	{
		m_bValtanTreeReloadRetryPending = false;
		return false;
	}

	++m_iValtanTreeAutomaticRetryCount;
	m_bValtanTreeReloadRetryPending = true;
	m_dNextValtanTreeReloadRetrySeconds = ImGui::GetTime() + VALTAN_TREE_RELOAD_RETRY_SECONDS;

	return true;
}

// 호출 위치 · CEffect_Tool_V2::Try_LocateValtanStage
bool_t CEffect_Tool_V2::Build_ValtanTimeline(
	const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_PATTERN_PREVIEW_PATH ePath)
{
	if (!Can_MutateValtanView(m_eValtanTreeAdmission))
	{
		m_strAttachStatus = "Pattern Timeline playback requires a freshly ADMITTED Valtan view; "
							"the preserved tree is display-only.";
		return false;
	}

	m_ValtanTimeline.clear();
	m_iValtanTimelineDurationMs = 0u;
	m_iValtanTimelineStage = static_cast<size_t>(-1);
	vector<const VALTAN_STAGE_VIEW*> Path;
	string strError;
	string strPathNote;

	if (!CValtanPatternTree::Build_PreviewStagePath(Pattern, ePath, Path, strError))
	{
		/* 잡기처럼 분기가 순환하면 미리보기 경로를 하나의 연속 구간으로 펼
		   수 없다. 원본의 단계 순서에는 모든 서버 단계가 한 번씩 있어 단계
		   키로 바인딩을 찾을 수 있다. */
		Path.clear();

		// 판단 1. Path에 넣을 값은 Pattern.Stages의 각 항목에서 가져온다.
		for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
		{
			Path.push_back(&Stage);
		}

		strPathNote = " (no linear path: " + strError + "; authored stage order)";
	}

	uint64_t iCursorMs = 0u;

	for (const VALTAN_STAGE_VIEW* pStage : Path)
	{
		// 판단 2. pStage의 멤버 strStageKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pStage)
		{
			continue;
		}

		LostArk::Shared::WORLD_ENTITY_ACTION eAction = LostArk::Shared::WORLD_ENTITY_ACTION::END;

		if (!Resolve_ValtanStageAction(pStage->strStageKind, eAction))
		{
			m_strAttachStatus = "Stage kind has no arena action: " + pStage->strStageKind;
			m_ValtanTimeline.clear();
			return false;
		}

		VALTAN_TIMELINE_STAGE Stage;
		Stage.strActionId = pStage->strActionId;
		Stage.strStageId = pStage->strStageId;
		Stage.strStageKind = pStage->strStageKind;
		Stage.iStartMs = static_cast<uint32_t>(iCursorMs);
		Stage.iDurationMs = pStage->iDurationMs;
		iCursorMs += pStage->iDurationMs;
		m_ValtanTimeline.push_back(std::move(Stage));
	}

	if (m_ValtanTimeline.empty() || 0u == iCursorMs)
	{
		m_strAttachStatus = "Pattern has no timed stage on this path.";
		m_ValtanTimeline.clear();
		return false;
	}

	m_iValtanTimelineDurationMs = static_cast<uint32_t>(iCursorMs);
	m_strAttachStatus = "Pattern timeline " + std::to_string(m_iValtanTimelineDurationMs) + " ms over " +
						std::to_string(m_ValtanTimeline.size()) + " stage(s)" + strPathNote;

	return true;
}

// 호출 위치 · CEffect_Tool_V2::Apply_ValtanTimeline
// 성공 경로에서 iOutStage에 iStage를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool_t CEffect_Tool_V2::Try_ResolveValtanTimelineStage(
	const uint32_t iTimelineMs, size_t& iOutStage, uint32_t& iOutStageOffsetMs) const
{
	for (size_t iStage = 0u; iStage < m_ValtanTimeline.size(); ++iStage)
	{
		const VALTAN_TIMELINE_STAGE& Stage = m_ValtanTimeline[iStage];
		const bool_t bLast = iStage + 1u == m_ValtanTimeline.size();

		if (iTimelineMs >= Stage.iStartMs && (iTimelineMs < Stage.iStartMs + Stage.iDurationMs || bLast))
		{
			iOutStage = iStage;
			iOutStageOffsetMs = (std::min)(iTimelineMs - Stage.iStartMs, Stage.iDurationMs);
			return true;
		}
	}

	return false;
}

// 호출 위치 · CEffect_Tool_V2::Update_ValtanTimeline
// Can_MutateValtanView(m_eValtanTreeAdmission) 검사를 통과하지 못한 경우 false를 반환한다. pValtan->Apply_LocalPatternPresentationSample에 eAction, Stage.strActionId, bEdge를 인자로 전달한다.
bool_t CEffect_Tool_V2::Apply_ValtanTimeline(const f32_t fSeconds, const bool_t bForceEdge)
{
	if (!Can_MutateValtanView(m_eValtanTreeAdmission))
	{
		return false;
	}

	const shared_ptr<CGameObject> pOwner = m_Target.pOwner.lock();

	// 판단 1. fSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (EFFECT_V2_TARGET_KIND::VALTAN != m_Target.eKind || nullptr == pOwner || m_ValtanTimeline.empty() ||
		!std::isfinite(fSeconds))
	{
		return false;
	}

	const shared_ptr<CValtan> pValtan = std::static_pointer_cast<CValtan>(pOwner);
	const uint32_t iTimelineMs = static_cast<uint32_t>(std::lround((std::max)(0.f, fSeconds) * 1000.f));
	size_t iStage = 0u;
	uint32_t iOffsetMs = 0u;

	if (!Try_ResolveValtanTimelineStage(iTimelineMs, iStage, iOffsetMs))
	{
		return false;
	}

	const VALTAN_TIMELINE_STAGE& Stage = m_ValtanTimeline[iStage];
	LostArk::Shared::WORLD_ENTITY_ACTION eAction = LostArk::Shared::WORLD_ENTITY_ACTION::END;

	if (!Resolve_ValtanStageAction(Stage.strStageKind, eAction))
	{
		return false;
	}

	const bool_t bEdge = bForceEdge || iStage != m_iValtanTimelineStage;

	if (!pValtan->Apply_LocalPatternPresentationSample(
			eAction,
			Stage.strActionId,
			static_cast<f32_t>(iOffsetMs) * 0.001f,
			bEdge))
	{
		return false;
	}

	if (const shared_ptr<Engine::CModel> pModel = pValtan->Get_BodyModel())
	{
		pModel->Set_AnimPaused(true);
	}

	m_iValtanTimelineStage = iStage;

	return true;
}

// 호출 위치 · CEffect_Tool_V2::Update_Attach
// m_bValtanTimelineActive 조건이 꺼진 경우 이 단계에서 반환한다. 0.f 값을 m_fValtanTimelineSeconds에 대응시켜 기록한다.
void CEffect_Tool_V2::Update_ValtanTimeline(const f32_t fTimeDelta)
{
	if (!m_bValtanTimelineActive)
	{
		return;
	}

	if (!Can_MutateValtanView(m_eValtanTreeAdmission))
	{
		Stop_ValtanTimeline();
		return;
	}

	if (EFFECT_V2_TARGET_KIND::VALTAN != m_Target.eKind || !m_Target.Is_Valid() || m_ValtanTimeline.empty())
	{
		Stop_ValtanTimeline();
		return;
	}

	const f32_t fDuration = static_cast<f32_t>(m_iValtanTimelineDurationMs) * 0.001f;
	const f32_t fPrevious = m_fValtanTimelineSeconds;

	if (!m_bValtanTimelinePaused && std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fValtanTimelineSeconds += fTimeDelta;

		if (m_fValtanTimelineSeconds >= fDuration)
		{
			if (m_bValtanTimelineLoop)
			{
				m_fValtanTimelineSeconds = 0.f;
			}
			else
			{
				m_fValtanTimelineSeconds = fDuration;
				m_bValtanTimelinePaused = true;
			}
		}
	}

	Apply_ValtanTimeline(m_fValtanTimelineSeconds, false);

	if (m_bValtanTimelinePaused)
	{
		return;
	}

	const f32_t fSpawn = static_cast<f32_t>(m_iValtanSpawnTimelineMs) * 0.001f;
	const bool_t bWrapped = m_fValtanTimelineSeconds < fPrevious;
	const bool_t bCrossed =
		bWrapped ? m_fValtanTimelineSeconds >= fSpawn : (fPrevious < fSpawn && m_fValtanTimelineSeconds >= fSpawn);

	if (bCrossed)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock())
		{
			// 판단 1-1. PIVOT_MODE::TARGET_BONE_FIXED 상태에 들어온 경우의 동작은 Snap_PivotToTarget 호출로 처리한다.
			if (PIVOT_MODE::TARGET_BONE_FIXED == m_ePivotMode)
			{
				Snap_PivotToTarget();
			}

			pPreview->Restart();
		}
	}
}

// m_fValtanTimelineSeconds를 0.f로 되돌린다.
void CEffect_Tool_V2::Stop_ValtanTimeline()
{
	const bool_t bWasActive = m_bValtanTimelineActive;

	m_bValtanTimelineActive = false;
	m_bValtanTimelinePaused = false;
	m_fValtanTimelineSeconds = 0.f;
	m_iValtanTimelineStage = static_cast<size_t>(-1);

	if (!bWasActive)
	{
		return;
	}

	const shared_ptr<CGameObject> pOwner = m_Target.pOwner.lock();

	// 판단 1. 실제로 재생 중이던 발탄 전투이고 소유 보스를 찾을 수 있을 때만 idle 복구를 시도한다. 다른 대상의 포즈를 종료 처리로 바꾸지 않는다.
	if (EFFECT_V2_TARGET_KIND::VALTAN != m_Target.eKind || nullptr == pOwner)
	{
		return;
	}

	std::static_pointer_cast<CValtan>(pOwner)->Reset_LocalPatternPresentationSample();

	const BOSS_ACTOR_ENTRY* pBoss = CActorCatalog::Find_Boss(VALTAN_TARGET_ARCHETYPE_ID);

	if (nullptr != pBoss && !pBoss->presentationClips.idle.empty())
	{
		Play_TargetClip(pBoss->presentationClips.idle.c_str(), m_bTargetClipLoop);
	}
}

// 호출 위치 · CEffect_Tool_V2::Render_AttachWindow
// m_ValtanTimeline에 보관한 항목을 비운다. Pattern.Stages의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
bool_t CEffect_Tool_V2::Try_LocateValtanStage(const string& strActionId, const uint32_t iOffsetMs)
{
	if (EFFECT_V2_TARGET_KIND::VALTAN != m_Target.eKind || !Ensure_ValtanTree() ||
		!Can_MutateValtanView(m_eValtanTreeAdmission))
	{
		m_strAttachStatus = "Stage binding preview requires a freshly ADMITTED Valtan Pattern view.";
		return false;
	}

	constexpr VALTAN_PATTERN_PREVIEW_PATH Paths[] = {
		VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
		VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY,
		VALTAN_PATTERN_PREVIEW_PATH::WALL_GROGGY,
		VALTAN_PATTERN_PREVIEW_PATH::PART_BREAK,
		VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS};

	for (size_t iPattern = 0u; iPattern < m_ValtanPatterns.size(); ++iPattern)
	{
		const VALTAN_PATTERN_VIEW& Pattern = *m_ValtanPatterns[iPattern];
		const bool_t bOwnsStage =
			(ranges::find(Pattern.Stages, strActionId, &VALTAN_STAGE_VIEW::strActionId) != Pattern.Stages.end());

		if (!bOwnsStage)
		{
			continue;
		}

		for (const VALTAN_PATTERN_PREVIEW_PATH ePath : Paths)
		{
			// 판단 1. pApp->Debug_SelectCompletePlayPattern도 Pattern를 사용하므로 먼저 Build_ValtanTimeline의 결과를 확인한다. 이
			// 항목은 건너뛴다.
			if (!Build_ValtanTimeline(Pattern, ePath))
			{
				continue;
			}

			for (const VALTAN_TIMELINE_STAGE& Stage : m_ValtanTimeline)
			{
				// 판단 2. 이번 순회의 ID 기준은 strActionId이다. Stage.strActionId 값이 다르면 이 항목을 건너뛴다.
				if (Stage.strActionId != strActionId)
				{
					continue;
				}

				m_iValtanPatternSelection = static_cast<int32_t>(iPattern);
#ifdef _DEBUG
				if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
				{
					(void)pApp->Debug_SelectCompletePlayPattern(Pattern.strPatternId);
				}
#endif
				m_eValtanPath = ePath;
				m_iValtanSpawnTimelineMs =
					static_cast<int32_t>(Stage.iStartMs + (std::min)(iOffsetMs, Stage.iDurationMs));
				m_bValtanTimelineActive = true;
				m_bValtanTimelinePaused = true;
				m_fValtanTimelineSeconds = static_cast<f32_t>(m_iValtanSpawnTimelineMs) * 0.001f;
				Apply_ValtanTimeline(m_fValtanTimelineSeconds, true);
				return true;
			}
		}
	}

	m_ValtanTimeline.clear();
	m_strAttachStatus = "No master pattern stage owns actionId " + strActionId;

	return false;
}

// pApp가 null인 경우 false를 반환한다.
bool_t CEffect_Tool_V2::Try_PlayValtanServerPattern()
{
	if (!Ensure_ValtanTree() || !Can_MutateValtanView(m_eValtanTreeAdmission) || m_iValtanPatternSelection < 0 ||
		m_iValtanPatternSelection >= static_cast<int32_t>(m_ValtanPatterns.size()))
	{
		m_strValtanServerPatternStatus = "Select one admitted Valtan pattern before Server playback.";
		return false;
	}

	const VALTAN_PATTERN_VIEW& Pattern = *m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)];
#ifdef _DEBUG
	auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands();
	// 판단 1. pApp의 멤버 Debug_SelectCompletePlayPattern에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pApp)
	{
		m_strValtanServerPatternStatus = "Complete Play workspace is unavailable.";
		return false;
	}
	if (!pApp->Debug_SelectCompletePlayPattern(Pattern.strPatternId))
	{
		m_strValtanServerPatternStatus = "The selected V2 pattern is not in the shared Server inventory.";
		return false;
	}
	return pApp->Debug_CompletePlaySelected(m_strValtanServerPatternStatus);
#else
	m_strValtanServerPatternStatus = "Complete Play is available only in a Debug authoring build.";
	return false;
#endif
}

// 발탄 패턴 오디션 서비스의 스냅샷에서 패턴·진행 상태를 읽어 V2 도구에 표시할 서버 패턴 상태 문구를 갱신한다.
void CEffect_Tool_V2::Update_ValtanServerPatternStatus()
{
	const VALTAN_PATTERN_TEST_SNAPSHOT& snapshot = CValtanPatternTestService::Get().Get_Snapshot();

	if (snapshot.strPatternId.empty() || m_iValtanPatternSelection < 0 ||
		m_iValtanPatternSelection >= static_cast<int32_t>(m_ValtanPatterns.size()) ||
		nullptr == m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)] ||
		snapshot.strPatternId != m_ValtanPatterns[static_cast<size_t>(m_iValtanPatternSelection)]->strPatternId)
	{
		return;
	}

	m_strValtanServerPatternStatus =
		string(Describe_ValtanPatternTestState(snapshot.eState)) + " | " + snapshot.strStatus;
}

// 화면의 “Refresh Composition” 항목의 입력 분기에서 Stop_KoukuTimeline를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_KoukuPatternSection()
{
	if (EFFECT_V2_TARGET_KIND::PREVIEW_BODY != m_Target.eKind || !m_Target.Is_Valid() ||
		nullptr == Find_KoukuPreviewTarget(m_Target.strArchetypeId))
	{
		return;
	}

	ImGui::SeparatorText("Pattern Reference (KoukuSaydon composition)");
	(void)Ensure_KoukuComposition(false);

	if (!m_strKoukuCompositionStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strKoukuCompositionStatus.c_str());
	}

	// 판단 1. ‘Refresh Composition’에 선택 입력이 들어온 프레임에만 Stop_KoukuTimeline을 호출한다.
	if (ImGui::SmallButton("Refresh Composition"))
	{
		Stop_KoukuTimeline();
		m_iKoukuPatternSelection = -1;
		m_KoukuTimeline.clear();
		(void)Ensure_KoukuComposition(true);
		return;
	}

	if (!m_KoukuComposition.Has_LastGood())
	{
		return;
	}

	const vector<KOUKU_SAYDON_COMPOSITION_PATTERN>& Patterns = m_KoukuComposition.Get_LastGood().Patterns;
	const bool_t bHasPattern =
		m_iKoukuPatternSelection >= 0 && m_iKoukuPatternSelection < static_cast<int32_t>(Patterns.size());
	const string strPatternLabel =
		bHasPattern ? Patterns[static_cast<size_t>(m_iKoukuPatternSelection)].strPatternId : "(select)";

	if (ImGui::BeginCombo("Pattern##Kouku", strPatternLabel.c_str()))
	{
		for (int32_t iIndex = 0; iIndex < static_cast<int32_t>(Patterns.size()); ++iIndex)
		{
			const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern = Patterns[static_cast<size_t>(iIndex)];
			const bool_t bThisBody = Pattern.strActorProfileId == m_Target.strArchetypeId;
			const string strLabel = Pattern.strPatternId + "  [" + Pattern.strAuthoringStatus + "] " +
									Pattern.strDisplayName + "  (" + Pattern.strActorProfileId + ", " +
									std::to_string(Pattern.Stages.size()) + " stages)";

			if (!bThisBody)
			{
				ImGui::BeginDisabled();
			}

			if (ImGui::Selectable(strLabel.c_str(), iIndex == m_iKoukuPatternSelection))
			{
				m_iKoukuPatternSelection = iIndex;

				if (m_bKoukuTimelineActive)
				{
					Stop_KoukuTimeline();
				}

				m_KoukuTimeline.clear();
			}

			if (!bThisBody)
			{
				ImGui::EndDisabled();
			}
		}

		ImGui::EndCombo();
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Patterns authored in Composition Actions > Boss for this body. Other bodies are greyed out. This view never saves the composition.");
	}

	ImGui::BeginDisabled(!bHasPattern);

	if (ImGui::Button(
			m_bKoukuTimelineActive ? (m_bKoukuTimelinePaused ? "Resume Pattern" : "Pause Pattern") : "Play Pattern"))
	{
		if (!m_bKoukuTimelineActive)
		{
			if (Build_KoukuTimeline(Patterns[static_cast<size_t>(m_iKoukuPatternSelection)]))
			{
				m_bKoukuTimelineActive = true;
				m_bKoukuTimelinePaused = false;
				m_fKoukuTimelineSeconds = 0.f;
				m_iKoukuSpawnTimelineMs =
					(std::min)(m_iKoukuSpawnTimelineMs, static_cast<int32_t>(m_iKoukuTimelineDurationMs));
				Apply_KoukuTimeline(0.f);

				// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();
					nullptr != pPreview && 0 == m_iKoukuSpawnTimelineMs)
				{
					pPreview->Restart();
				}
			}
		}
		else
		{
			m_bKoukuTimelinePaused = !m_bKoukuTimelinePaused;
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bKoukuTimelineActive);

	if (ImGui::Button("Stop##Kouku"))
	{
		Stop_KoukuTimeline();
	}

	ImGui::SameLine();

	if (ImGui::Button("Restart##Kouku"))
	{
		m_fKoukuTimelineSeconds = 0.f;
		m_bKoukuTimelinePaused = false;
		Apply_KoukuTimeline(0.f);

		if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();
			nullptr != pPreview && 0 == m_iKoukuSpawnTimelineMs)
		{
			pPreview->Restart();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::Checkbox("Loop##KoukuPattern", &m_bKoukuTimelineLoop);

	if (bHasPattern && !m_bKoukuTimelineActive)
	{
		const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern = Patterns[static_cast<size_t>(m_iKoukuPatternSelection)];

		for (const KOUKU_SAYDON_COMPOSITION_STAGE& Stage : Pattern.Stages)
		{
			for (const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& Occurrence : Stage.AnimationOccurrences)
			{
				ImGui::TextDisabled(
					"%s [%s]  %s  +%u ms x%u ms  rate %.2f  %s",
					Stage.strStageId.c_str(),
					Stage.strStageKind.c_str(),
					Occurrence.strRuntimeClip.c_str(),
					Occurrence.iStartOffsetMs,
					Occurrence.iPlayMs,
					Occurrence.fPlayRate,
					Occurrence.strEndPolicy.c_str());
			}
		}

		if (Pattern.Stages.empty())
		{
			ImGui::TextDisabled("No stages authored yet.");
		}

		return;
	}

	if (!m_bKoukuTimelineActive)
	{
		return;
	}

	int32_t iTimelineMs = static_cast<int32_t>(std::lround(m_fKoukuTimelineSeconds * 1000.f));
	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::SliderInt(
			"##KoukuPatternScrub",
			&iTimelineMs,
			0,
			static_cast<int32_t>(m_iKoukuTimelineDurationMs),
			"%d ms"))
	{
		m_bKoukuTimelinePaused = true;
		m_fKoukuTimelineSeconds = static_cast<f32_t>(iTimelineMs) * 0.001f;
		Apply_KoukuTimeline(m_fKoukuTimelineSeconds);
	}

	size_t iRow = 0u;
	uint32_t iClipMs = 0u;

	if (Try_ResolveKoukuTimelineRow(static_cast<uint32_t>((std::max)(0, iTimelineMs)), iRow, iClipMs))
	{
		const KOUKU_TIMELINE_ROW& Row = m_KoukuTimeline[iRow];
		ImGui::Text(
			"Clip %zu/%zu  %s [%s]  %s  clip +%u ms",
			iRow + 1u,
			m_KoukuTimeline.size(),
			Row.strStageId.c_str(),
			Row.strStageKind.c_str(),
			Row.Occurrence.strRuntimeClip.c_str(),
			iClipMs);
	}

	if (ImGui::Button("Spawn Here##Kouku"))
	{
		m_iKoukuSpawnTimelineMs = (std::max)(0, iTimelineMs);
		size_t iSpawnRow = 0u;
		uint32_t iSpawnClipMs = 0u;

		if (Try_ResolveKoukuTimelineRow(static_cast<uint32_t>(m_iKoukuSpawnTimelineMs), iSpawnRow, iSpawnClipMs))
		{
			m_iSpawnFrame = static_cast<int32_t>(static_cast<f32_t>(iSpawnClipMs) * BINDING_FRAME_RATE / 1000.f + 0.5f);
		}
	}

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Marks the effect start on this pattern clock and copies the clip-local time into Spawn Frame, so Add Binding stores clip + offset.");
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(140.f);
	ImGui::InputInt("Spawn Point (ms)##Kouku", &m_iKoukuSpawnTimelineMs);
	m_iKoukuSpawnTimelineMs =
		(std::max)(0, (std::min)(m_iKoukuSpawnTimelineMs, static_cast<int32_t>(m_iKoukuTimelineDurationMs)));
	size_t iSpawnRow = 0u;
	uint32_t iSpawnClipMs = 0u;

	if (Try_ResolveKoukuTimelineRow(static_cast<uint32_t>(m_iKoukuSpawnTimelineMs), iSpawnRow, iSpawnClipMs))
	{
		ImGui::TextDisabled(
			"Binding will store clip %s +%u ms (clip lane).",
			m_KoukuTimeline[iSpawnRow].Occurrence.strRuntimeClip.c_str(),
			iSpawnClipMs);
	}
}

// 호출 위치 · CEffect_Tool_V2::Render_KoukuPatternSection
// true 값을 m_bKoukuCompositionLoadAttempted에 기록한다. m_KoukuComposition.Reload에 strStatus를 인자로 전달한다.
bool_t CEffect_Tool_V2::Ensure_KoukuComposition(const bool_t bForceReload)
{
	if (m_bKoukuCompositionLoadAttempted && !bForceReload)
	{
		return m_KoukuComposition.Has_LastGood();
	}

	m_bKoukuCompositionLoadAttempted = true;
	string strStatus;

	if (!m_KoukuComposition.Reload(strStatus))
	{
		m_strKoukuCompositionStatus = strStatus;
		return m_KoukuComposition.Has_LastGood();
	}

	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document = m_KoukuComposition.Get_LastGood();

	m_strKoukuCompositionStatus = "Composition revision " + std::to_string(Document.iRevision) + ", " +
								  std::to_string(Document.Patterns.size()) + " pattern(s) (read-only reference)";

	return true;
}

// m_KoukuTimeline에 보관한 항목을 비운다. Row 항목을 m_KoukuTimeline 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffect_Tool_V2::Build_KoukuTimeline(const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern)
{
	EFFECT_V2_TARGET_VIEW View;

	if (!Resolve_TargetView(View))
	{
		return false;
	}

	m_KoukuTimeline.clear();
	m_iKoukuTimelineDurationMs = 0u;
	m_iKoukuTimelineRow = static_cast<size_t>(-1);
	string strSkipped;
	uint64_t iCursorMs = 0u;

	// 판단 1. m_KoukuTimeline에 넣을 값은 Pattern.Stages의 각 항목에서 가져온다.
	for (const KOUKU_SAYDON_COMPOSITION_STAGE& Stage : Pattern.Stages)
	{
		// 판단 1-1. m_KoukuTimeline에 넣을 값은 Stage.AnimationOccurrences의 각 항목에서 가져온다.
		for (const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& Occurrence : Stage.AnimationOccurrences)
		{
			bool_t bHasClip = false;

			for (uint32_t iClip = 0u; iClip < View.pModel->Get_NumAnimations() && !bHasClip; ++iClip)
			{
				const char_t* pName = View.pModel->Get_AnimationName(iClip);
				bHasClip = nullptr != pName && Occurrence.strRuntimeClip == pName;
			}

			if (!bHasClip || 0u == Occurrence.iPlayMs)
			{
				strSkipped += " " + Occurrence.strRuntimeClip;
				continue;
			}

			KOUKU_TIMELINE_ROW Row;
			Row.strStageId = Stage.strStageId;
			Row.strStageKind = Stage.strStageKind;
			Row.Occurrence = Occurrence;
			Row.Occurrence.iStartOffsetMs = static_cast<uint32_t>(iCursorMs + Occurrence.iStartOffsetMs);
			m_KoukuTimeline.push_back(std::move(Row));
		}

		iCursorMs += Stage.iDurationMs;
	}

	if (m_KoukuTimeline.empty() || 0u == iCursorMs)
	{
		m_strAttachStatus = "Pattern " + Pattern.strPatternId + " has no playable animation on this body." +
							(strSkipped.empty() ? string() : " Skipped:" + strSkipped);
		m_KoukuTimeline.clear();
		return false;
	}

	// 시작 시각이 같으면 원본에 기록된 순서를 유지한다.
	std::stable_sort(m_KoukuTimeline.begin(), m_KoukuTimeline.end(), Compare_StartTime);
	m_iKoukuTimelineDurationMs = static_cast<uint32_t>(iCursorMs);
	m_strAttachStatus = "Pattern timeline " + std::to_string(m_iKoukuTimelineDurationMs) + " ms over " +
						std::to_string(Pattern.Stages.size()) + " stage(s), " + std::to_string(m_KoukuTimeline.size()) +
						" clip(s)." + (strSkipped.empty() ? string() : " Skipped:" + strSkipped);

	return true;
}

// 호출 위치 · CEffect_Tool_V2::Apply_KoukuTimeline
// pSelected가 null인 경우 false를 반환한다.
bool_t CEffect_Tool_V2::Try_ResolveKoukuTimelineRow(
	const uint32_t iTimelineMs, size_t& iOutRow, uint32_t& iOutClipMs) const
{
	const KOUKU_TIMELINE_ROW* pSelected = nullptr;
	const KOUKU_TIMELINE_ROW* pPrevious = nullptr;
	double dPreviousEndMs = 0.0;
	double dSampleMs = static_cast<double>(iTimelineMs);

	for (const KOUKU_TIMELINE_ROW& Row : m_KoukuTimeline)
	{
		const double dEndMs = static_cast<double>(Row.Occurrence.iStartOffsetMs) + Row.Occurrence.iPlayMs;

		if (dSampleMs >= Row.Occurrence.iStartOffsetMs && dSampleMs < dEndMs)
		{
			pSelected = &Row;
		}

		if (dEndMs <= dSampleMs && dEndMs >= dPreviousEndMs)
		{
			pPrevious = &Row;
			dPreviousEndMs = dEndMs;
		}
	}

	if (nullptr == pSelected)
	{
		pSelected = pPrevious;
		dSampleMs = dPreviousEndMs;
	}

	// 판단 1. pSelected의 멤버 Occurrence에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSelected)
	{
		return false;
	}

	const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& Occurrence = pSelected->Occurrence;
	iOutRow = static_cast<size_t>(pSelected - m_KoukuTimeline.data());
	iOutClipMs = static_cast<uint32_t>(
		std::lround(Occurrence.iSourceStartMs + (dSampleMs - Occurrence.iStartOffsetMs) * Occurrence.fPlayRate));

	return true;
}

// 호출 위치 · CEffect_Tool_V2::Update_KoukuTimeline
// Try_ResolveKoukuTimelineRow(iTimelineMs, iRow, iClipMs) 검사를 통과하지 못한 경우 이 단계에서 반환한다. pModel->Set_AnimPaused에 true를 인자로 전달한다.
void CEffect_Tool_V2::Apply_KoukuTimeline(const f32_t fSeconds)
{
	EFFECT_V2_TARGET_VIEW View;

	if (m_KoukuTimeline.empty() || !std::isfinite(fSeconds) || !Resolve_TargetView(View))
	{
		return;
	}

	const uint32_t iTimelineMs = static_cast<uint32_t>(std::lround((std::max)(0.f, fSeconds) * 1000.f));
	size_t iRow = 0u;
	uint32_t iClipMs = 0u;

	if (!Try_ResolveKoukuTimelineRow(iTimelineMs, iRow, iClipMs))
	{
		return;
	}

	const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& Occurrence = m_KoukuTimeline[iRow].Occurrence;
	const shared_ptr<Engine::CModel>& pModel = View.pModel;
	const char_t* pCurrentClip = pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

	if (iRow != m_iKoukuTimelineRow || nullptr == pCurrentClip || Occurrence.strRuntimeClip != pCurrentClip)
	{
		Play_TargetClip(Occurrence.strRuntimeClip.c_str(), false);
		m_iKoukuTimelineRow = iRow;
	}

	const uint32_t iClip = pModel->Get_CurrentAnimIndex();
	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTickPerSecond = pModel->Get_AnimationTickPerSecond(iClip);

	if (fTickPerSecond <= 0.f || !pModel->Get_AnimationProgress(iClip, fPosition, fDuration) || fDuration <= 0.f)
	{
		return;
	}

	double dTicks = static_cast<double>(iClipMs) * fTickPerSecond * 0.001;

	// 판단 1. 현재 타임라인 행에 맞는 클립을 고른 뒤 초를 모델 틱으로 바꾼다. 반복 창이면 해당 구간을 되감고 아니면 허용된 끝 위치에 맞춘다.
	if ("LOOP_TO_WINDOW" == Occurrence.strEndPolicy)
	{
		dTicks = std::fmod(dTicks, static_cast<double>(fDuration));
	}

	dTicks = std::clamp(dTicks, 0.0, static_cast<double>(fDuration));
	pModel->Set_AnimPaused(true);
	pModel->Set_AnimTrackPosition(iClip, static_cast<f32_t>(dTicks));
}

// 호출 위치 · CEffect_Tool_V2::Update_Attach
// m_bKoukuTimelineActive 조건이 꺼진 경우 이 단계에서 반환한다. 0.f 값을 m_fKoukuTimelineSeconds에 대응시켜 기록한다.
void CEffect_Tool_V2::Update_KoukuTimeline(const f32_t fTimeDelta)
{
	if (!m_bKoukuTimelineActive)
	{
		return;
	}

	if (EFFECT_V2_TARGET_KIND::PREVIEW_BODY != m_Target.eKind || !m_Target.Is_Valid() || m_KoukuTimeline.empty())
	{
		Stop_KoukuTimeline();
		return;
	}

	const f32_t fDuration = static_cast<f32_t>(m_iKoukuTimelineDurationMs) * 0.001f;
	const f32_t fPrevious = m_fKoukuTimelineSeconds;

	if (!m_bKoukuTimelinePaused && std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fKoukuTimelineSeconds += fTimeDelta;

		if (m_fKoukuTimelineSeconds >= fDuration)
		{
			if (m_bKoukuTimelineLoop)
			{
				m_fKoukuTimelineSeconds = 0.f;
			}
			else
			{
				m_fKoukuTimelineSeconds = fDuration;
				m_bKoukuTimelinePaused = true;
			}
		}
	}

	Apply_KoukuTimeline(m_fKoukuTimelineSeconds);

	if (m_bKoukuTimelinePaused)
	{
		return;
	}

	const f32_t fSpawn = static_cast<f32_t>(m_iKoukuSpawnTimelineMs) * 0.001f;
	const bool_t bWrapped = m_fKoukuTimelineSeconds < fPrevious;
	const bool_t bCrossed =
		bWrapped ? m_fKoukuTimelineSeconds >= fSpawn : (fPrevious < fSpawn && m_fKoukuTimelineSeconds >= fSpawn);

	if (bCrossed)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock())
		{
			// 판단 1-1. PIVOT_MODE::TARGET_BONE_FIXED 상태에 들어온 경우의 동작은 Snap_PivotToTarget 호출로 처리한다.
			if (PIVOT_MODE::TARGET_BONE_FIXED == m_ePivotMode)
			{
				Snap_PivotToTarget();
			}

			pPreview->Restart();
		}
	}
}

// m_fKoukuTimelineSeconds를 0.f로 되돌린다.
void CEffect_Tool_V2::Stop_KoukuTimeline()
{
	const bool_t bWasActive = m_bKoukuTimelineActive;

	m_bKoukuTimelineActive = false;
	m_bKoukuTimelinePaused = false;
	m_fKoukuTimelineSeconds = 0.f;
	m_iKoukuTimelineRow = static_cast<size_t>(-1);

	if (!bWasActive)
	{
		return;
	}

	EFFECT_V2_TARGET_VIEW View;

	// 판단 1. 재생하던 쿠크 타임라인이 도구가 소유한 미리보기 몸체일 때만 복구한다. 현재 클립을 확인한 뒤 일시정지를 풀어 원래 모델 재생으로 돌아간다.
	if (EFFECT_V2_TARGET_KIND::PREVIEW_BODY != m_Target.eKind || !Resolve_TargetView(View))
	{
		return;
	}

	if (const char_t* pClip = View.pModel->Get_AnimationName(View.pModel->Get_CurrentAnimIndex()))
	{
		Play_TargetClip(pClip, m_bTargetClipLoop);
	}

	View.pModel->Set_AnimPaused(false);
}

// false 값을 m_bValtanTimelineActive에 기록한다. 0.f 값을 m_fValtanTimelineSeconds에 대응시켜 기록한다.
void CEffect_Tool_V2::Despawn_Target()
{
	m_bValtanTimelineActive = false;
	m_bValtanTimelinePaused = false;
	m_fValtanTimelineSeconds = 0.f;
	m_iValtanTimelineStage = static_cast<size_t>(-1);
	m_ValtanTimeline.clear();
	m_bKoukuTimelineActive = false;
	m_bKoukuTimelinePaused = false;
	m_fKoukuTimelineSeconds = 0.f;
	m_iKoukuTimelineRow = static_cast<size_t>(-1);
	m_KoukuTimeline.clear();

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock())
	{
		pPreview->Clear_FollowTarget();
	}

	m_ePivotMode = PIVOT_MODE::WORLD;

	if (const shared_ptr<CGameObject> pOwner = m_Target.pOwner.lock())
	{
		if (!m_bTargetBorrowed)
		{
			CEffectV2Runtime::Set_Ignored(m_Target, false);
		}

		if (!m_bTargetBorrowed)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				CGameInstance::Get().Get_CurrentLevelID(),
				TARGET_LAYER_TAG,
				pOwner);
		}
	}

	m_bTargetBorrowed = false;
	m_Target.Reset();
	m_TargetBoneNames.clear();
}

// 호출 위치 · CEffect_Tool_V2::Render_AttachWindow
// pOwner가 null인 경우 이 단계에서 반환한다. vPosition 값을 m_vTargetPosition에 기록한다. pTransform->Set_State에 STATE::POSITION를 인자로 전달한다.
void CEffect_Tool_V2::Move_Target(const float3_t& vPosition, const f32_t fYawDegrees)
{
	const shared_ptr<CGameObject> pOwner = m_Target.pOwner.lock();

	// 판단 1. pOwner의 멤버 Get_Component에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pOwner)
	{
		return;
	}

	if (m_bTargetBorrowed)
	{
		m_strAttachStatus = "Live arena bosses are moved by the Server, not by this tool.";
		return;
	}

	if (EFFECT_V2_TARGET_KIND::ACTOR == m_Target.eKind)
	{
		if (!std::static_pointer_cast<CActorObject>(pOwner)->Apply_NetworkState(vPosition, fYawDegrees))
		{
			return;
		}
	}
	else if (EFFECT_V2_TARGET_KIND::VALTAN == m_Target.eKind || EFFECT_V2_TARGET_KIND::PREVIEW_BODY == m_Target.eKind)
	{
		const shared_ptr<CTransform> pTransform =
			EFFECT_V2_TARGET_KIND::VALTAN == m_Target.eKind
				? std::static_pointer_cast<CValtan>(pOwner)->Get_Transform()
				: std::dynamic_pointer_cast<CTransform>(pOwner->Get_Component(g_strTransformComTag));

		if (nullptr == pTransform)
		{
			return;
		}

		pTransform->Set_State(STATE::POSITION, XMVectorSet(vPosition.x, vPosition.y, vPosition.z, 1.f));
		pTransform->Rotation(0.f, fYawDegrees, 0.f);
	}
	else
	{
		return;
	}

	m_vTargetPosition = vPosition;
	m_fTargetYawDegrees = fYawDegrees;
}

// 호출 위치 · CEffect_Tool_V2::Render
void CEffect_Tool_V2::Update_Attach(const f32_t fTimeDelta)
{
	Update_ValtanTimeline(fTimeDelta);
	Update_KoukuTimeline(fTimeDelta);

	/* NPC와 발탄은 각자의 Update에서 런타임을 전진시킨다. 도구가 만든 미리보기 몸체는
	   갱신할 소유자가 따로 없어 여기서 진행한다. */
	if (EFFECT_V2_TARGET_KIND::PREVIEW_BODY == m_Target.eKind && m_Target.Is_Valid())
	{
		CEffectV2Runtime::Tick(m_Target, m_pDevice, m_pContext);
	}

	CEffectV2Runtime::Advance_FreeGroups(fTimeDelta, m_pDevice, m_pContext);

	if (0u != m_iGroupPreviewHandle)
	{
		string GroupFailure;

		if (CEffectV2Runtime::Consume_GroupFailure(m_iGroupPreviewHandle, GroupFailure))
		{
			Stop_GroupPreview();
			m_strGroupStatus = "Group preview stopped after a deferred spawn failure: " + GroupFailure;
		}
		else if (CEffectV2Runtime::Group_Seconds(m_iGroupPreviewHandle) < 0.f)
		{
			m_iGroupPreviewHandle = 0u;

			if (m_bGroupPreviewLoop)
			{
				m_fGroupClockMs = 0.0;
				Play_GroupPreview();
			}
		}
		else
		{
			float4x4_t BasePivot = m_GroupPreviewBasePivot;

			if (Resolve_GroupPreviewBasePivot(BasePivot))
			{
				m_GroupPreviewBasePivot = BasePivot;
			}

			CEffectV2Runtime::Set_GroupPivot(m_iGroupPreviewHandle, Composed_GroupPreviewPivot(BasePivot));
			CEffectV2Runtime::Update_Group(m_iGroupPreviewHandle, m_Group);

			/* 외부 시계를 쓰는 트랙은 이 시각을 샘플할 때 자세가
			   바뀐다. 정지 중에도 편집 직후에는 한 번 다시 샘플한다. */
			const f64_t fEndMs = static_cast<f64_t>((std::max)(1u, Group_TimelineEndMs()));
			const bool_t bHeld = m_bGroupPreviewPaused;

			if (!bHeld)
			{
				m_fGroupClockMs = (std::min)(fEndMs, m_fGroupClockMs + static_cast<f64_t>(fTimeDelta) * 1000.0);
			}

			if (!bHeld || m_bGroupPreviewResample)
			{
				CEffectV2Runtime::Sample_Group(
					m_iGroupPreviewHandle,
					static_cast<f32_t>(m_fGroupClockMs * 0.001),
					bHeld || m_bGroupPreviewResample,
					m_pDevice,
					m_pContext);
				m_bGroupPreviewResample = false;
			}

			if (!bHeld && m_fGroupClockMs >= fEndMs)
			{
				if (m_bGroupPreviewLoop)
				{
					m_fGroupClockMs = 0.0;
					Play_GroupPreview();
				}
				else
				{
					m_bGroupPreviewPaused = true;
					CEffectV2Runtime::Set_GroupPaused(m_iGroupPreviewHandle, true);
				}
			}
		}
	}

	EFFECT_V2_TARGET_VIEW View;
	const bool_t bHasTarget = Resolve_TargetView(View);
	const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();

	// 판단 1. pPreview의 참조를 얻은 경우에만 멤버 Set_FollowTarget에 접근한다.
	if (nullptr != pPreview)
	{
		if (PIVOT_MODE::TARGET_BONE == m_ePivotMode && bHasTarget && !m_strPivotBone.empty())
		{
			pPreview->Set_FollowTarget(m_Target, m_strPivotBone, m_ePivotRotation);
		}
		else if (pPreview->Has_FollowTarget())
		{
			pPreview->Clear_FollowTarget();
		}
	}

	if (m_bTestOrbit && nullptr != pPreview && PIVOT_MODE::WORLD == m_ePivotMode)
	{
		m_fTestOrbitAngle += fTimeDelta * m_fTestOrbitSpeed;
		pPreview->PivotWorld()._41 = m_vTestOrbitCenter.x + std::cos(m_fTestOrbitAngle) * m_fTestOrbitRadius;
		pPreview->PivotWorld()._42 = m_vTestOrbitCenter.y;
		pPreview->PivotWorld()._43 = m_vTestOrbitCenter.z + std::sin(m_fTestOrbitAngle) * m_fTestOrbitRadius;
	}

	const bool_t bSnapOnRestart = PIVOT_MODE::TARGET_BONE_FIXED == m_ePivotMode;

	if (!bHasTarget)
	{
		return;
	}

	const shared_ptr<Engine::CModel>& pModel = View.pModel;

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const uint32_t iClip = pModel->Get_CurrentAnimIndex();
	const f32_t fTickPerSecond = pModel->Get_AnimationTickPerSecond(iClip);

	if (fTickPerSecond <= 0.f || !pModel->Get_AnimationProgress(iClip, fPosition, fDuration))
	{
		return;
	}

	const f32_t fSeconds = fPosition / fTickPerSecond;
	const f32_t fSpawnSeconds = static_cast<f32_t>(m_iSpawnFrame) / BINDING_FRAME_RATE;

	if (nullptr != pPreview && !pModel->Is_AnimPaused() && m_fTargetLastClipSeconds >= 0.f &&
		m_fTargetLastClipSeconds < fSpawnSeconds && fSeconds >= fSpawnSeconds)
	{
		if (bSnapOnRestart)
		{
			Snap_PivotToTarget();
		}

		pPreview->Restart();
	}

	if (!m_bValtanTimelineActive && !m_bKoukuTimelineActive && fSeconds < m_fTargetLastClipSeconds &&
		nullptr != pPreview && 0 == m_iSpawnFrame)
	{
		if (bSnapOnRestart)
		{
			Snap_PivotToTarget();
		}

		pPreview->Restart();
	}

	m_fTargetLastClipSeconds = fSeconds;
}

// Resolve_TargetView에 View를 인자로 전달한다.
void CEffect_Tool_V2::Snap_PivotToTarget()
{
	EFFECT_V2_TARGET_VIEW View;
	const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock();

	if (!Resolve_TargetView(View) || nullptr == pPreview)
	{
		return;
	}

	float4x4_t Pivot;

	if (!CEffectV2Object::Resolve_TargetPivot(View, m_strPivotBone, m_ePivotRotation, Pivot))
	{
		m_strAttachStatus = "Snap failed: bone not found " + m_strPivotBone;
		return;
	}

	pPreview->Clear_FollowTarget();
	pPreview->PivotWorld() = Pivot;
}

// m_strTargetArchetypeId가 비어 있는 경우 false를 반환한다. CEffectV2Document::Write_AtomicFile에 strError를 인자로 전달한다.
bool_t CEffect_Tool_V2::Save_Bindings()
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_strTargetArchetypeId.empty())
	{
		m_strAttachStatus = "Spawn a target first.";
		return false;
	}

	if (VALTAN_TARGET_ARCHETYPE_ID == m_strTargetArchetypeId)
	{
		m_strAttachStatus = "BOSS_VALTAN bindings are read-only in Effect Attach v2. Edit and "
							"stage them in Action Composition, then use its Save command to commit "
							"Pattern, Sound, and Effect V2 through one canonical transaction. "
							"No binding owner was written.";
		return false;
	}

	string strError;

	if (!CEffectV2Document::Write_AtomicFile(
			CEffectV2Document::Binding_Path(m_strTargetArchetypeId),
			CEffectV2Document::Serialize_Bindings(m_strTargetArchetypeId, m_Bindings),
			strError))
	{
		m_strAttachStatus = strError;
		return false;
	}

	m_strAttachStatus = "Saved " + m_strTargetArchetypeId + ".effectv2bindings.json." + Refresh_EffectV2AfterSave();

	return true;
}

// CEffectV2Document::Load_BindingsFile(strArchetypeId, Bindings, strError) 검사를 통과하지 못한 경우 false를 반환한다. Bindings의 내용을 m_Bindings로 이동해 보관한다. 입력 strArchetypeId를 CEffectV2Document::Binding_Path에 전달한다.
bool_t CEffect_Tool_V2::Load_Bindings(const string& strArchetypeId)
{
	m_Bindings.clear();
	error_code Error;
	const std::filesystem::path Target = CEffectV2Document::Binding_Path(strArchetypeId);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (Target.empty() || !std::filesystem::is_regular_file(Target, Error))
	{
		m_strAttachStatus = "No bindings yet for " + strArchetypeId + ".";
		return true;
	}

	string strError;
	vector<EFFECT_BINDING> Bindings;

	if (!CEffectV2Document::Load_BindingsFile(strArchetypeId, Bindings, strError))
	{
		m_strAttachStatus = "Bindings rejected (" + strArchetypeId + "): " + strError;
		return false;
	}

	m_Bindings = std::move(Bindings);
	m_strAttachStatus = "Loaded " + std::to_string(m_Bindings.size()) + " binding(s) for " + strArchetypeId + ".";

	return true;
}

// 화면의 “New” 항목의 입력 분기에서 Stop_GroupPreview를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_GroupWindow()
{
	if (!m_bGroupWindowOpen)
	{
		return;
	}

	if (!m_bGroupsScanned)
	{
		Scan_Groups();
	}

	if (!m_bDocumentsScanned)
	{
		Scan_Documents();
	}

	ImGui::SetNextWindowSize(ImVec2(560.f, 560.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("Effect Group v2", &m_bGroupWindowOpen))
	{
		ImGui::End();
		return;
	}

	Claim_AuthoringInteraction();

	ImGui::SeparatorText("Group (Data/Effects/V2/Groups)");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint("##GroupId", "Group ID (e.g. boss.valtan.portal)", m_szGroupId, sizeof(m_szGroupId));

	// 판단 1. ‘New’에 선택 입력이 들어온 프레임에만 Stop_GroupPreview을 호출한다.
	if (ImGui::Button("New"))
	{
		Stop_GroupPreview();
		m_Group = {};
		m_Group.strGroupId = m_szGroupId;
		m_strGroupStatus = "New group (unsaved).";
	}

	ImGui::SameLine();
	ImGui::BeginDisabled('\0' == m_szGroupId[0]);

	if (ImGui::Button("Load"))
	{
		Load_Group(m_szGroupId);
	}

	ImGui::SameLine();

	if (ImGui::Button("Save"))
	{
		Save_Group();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Rescan"))
	{
		Scan_Groups();
	}

	if (m_Groups.empty())
	{
		ImGui::TextDisabled("No saved groups.");
	}
	else if (ImGui::BeginListBox("##Groups", ImVec2(-1.f, 72.f)))
	{
		for (const string& strGroup : m_Groups)
		{
			if (ImGui::Selectable(strGroup.c_str(), strGroup == m_szGroupId))
			{
				std::snprintf(m_szGroupId, sizeof(m_szGroupId), "%s", strGroup.c_str());
			}

			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			{
				Load_Group(strGroup);
			}
		}

		ImGui::EndListBox();
	}

	int32_t iGroupDuration = static_cast<int32_t>(m_Group.iDurationMs);

	if (ImGui::InputInt("Group Duration (ms, 0 = last child)", &iGroupDuration))
	{
		m_Group.iDurationMs = static_cast<uint32_t>(std::clamp(iGroupDuration, 0, 600000));
	}

	ImGui::SeparatorText("Children");
	ImGui::BeginDisabled('\0' == m_szEffectId[0]);

	if (ImGui::Button("Add Child (current Effect ID)"))
	{
		EFFECT_V2_GROUP_CHILD Child;
		Child.strEffectId = m_szEffectId;
		Child.strResourceId = m_szEffectId;
		Child.eResourceKind = EFFECT_V2_RESOURCE_KIND::LEAF;
		Child.strChildId = Make_GroupChildId();
		m_Group.Children.push_back(std::move(Child));
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("Effect ID comes from the Document panel.");
	uint32_t iEndMs = m_Group.iDurationMs;

	for (size_t iIndex = 0u; iIndex < m_Group.Children.size(); ++iIndex)
	{
		EFFECT_V2_GROUP_CHILD& Child = m_Group.Children[iIndex];
		ImGui::PushID(static_cast<int32_t>(iIndex));

		if (ImGui::BeginCombo("Effect", Child.strEffectId.empty() ? "(select)" : Child.strEffectId.c_str()))
		{
			for (const string& strDocument : m_Documents)
			{
				if (ImGui::Selectable(strDocument.c_str(), strDocument == Child.strEffectId))
				{
					Child.strEffectId = strDocument;
					Child.strResourceId = strDocument;
					Child.eResourceKind = EFFECT_V2_RESOURCE_KIND::LEAF;
					Child.strGroupId.clear();
				}
			}

			ImGui::EndCombo();
		}

		int32_t iStart = static_cast<int32_t>(Child.iStartMs);
		int32_t iDuration = static_cast<int32_t>(Child.iDurationMs);

		if (ImGui::InputInt("Start (ms)", &iStart))
		{
			Child.iStartMs = static_cast<uint32_t>(std::clamp(iStart, 0, 600000));
			m_bGroupPreviewResample = true;
		}

		if (ImGui::InputInt("Duration (ms, 0 = own lifetime)", &iDuration))
		{
			Child.iDurationMs = static_cast<uint32_t>(std::clamp(iDuration, 0, 600000));
			m_bGroupPreviewResample = true;
		}

		int32_t iStop = static_cast<int32_t>(Child.eStop);

		if (ImGui::Combo("Stop", &iStop, "Kill\0Deactivate\0"))
		{
			Child.eStop = static_cast<EFFECT_V2_CHILD_STOP>(iStop);
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Kill: remove at once. Deactivate: particles/trails stop spawning and drain; other shapes end.");
		}

		if (ImGui::DragFloat3("Offset (m)", &Child.vOffset.x, 0.05f))
		{
			Child.LocalTransform.vTranslation = Child.vOffset;
			m_bGroupPreviewResample = true;
		}

		f32_t fRotation[3] = {Child.fPitchDegrees, Child.fYawDegrees, Child.fRollDegrees};

		if (ImGui::DragFloat3("Rotation X/Y/Z (deg)", fRotation, 1.f, -360.f, 360.f))
		{
			Child.fPitchDegrees = fRotation[0];
			Child.fYawDegrees = fRotation[1];
			Child.fRollDegrees = fRotation[2];
			Child.LocalTransform.vRotation = {fRotation[0], fRotation[1], fRotation[2]};
			m_bGroupPreviewResample = true;
		}

		if (ImGui::DragFloat3("Scale", &Child.vScale.x, 0.01f, 0.001f, 100.f))
		{
			Child.LocalTransform.vScale = Child.vScale;
			m_bGroupPreviewResample = true;
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Multiplies the document's scale track; particle sprite sizes use X uniformly.");
		}

		if (ImGui::SmallButton("Remove"))
		{
			m_Group.Children.erase(m_Group.Children.begin() + static_cast<ptrdiff_t>(iIndex));
			ImGui::PopID();
			break;
		}

		ImGui::Separator();
		ImGui::PopID();
		iEndMs = (std::max)(iEndMs, Child.iDurationMs > 0u ? Child.iStartMs + Child.iDurationMs : Child.iStartMs);
	}

	Render_GroupTimeline(iEndMs);
	ImGui::TextDisabled(
		"Preview plays the unsaved group. Offset/Yaw/Scale move live; Start/Duration/Stop apply to children not spawned yet (or on the next loop).");

	if (!m_strGroupStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strGroupStatus.c_str());
	}

	ImGui::End();
}

// StagedGroups의 내용을 m_GroupLibrary로 이동해 보관한다. StagedGroups 항목을 strGroupId 값의 오름차순으로 정렬한다.
void CEffect_Tool_V2::Scan_Groups()
{
	m_bGroupsScanned = true;
	vector<EFFECT_V2_GROUP> StagedGroups;
	error_code Error;
	const std::filesystem::path Directory = CEffectV2Document::Group_Directory();

	if (Directory.empty() || !std::filesystem::is_directory(Directory, Error))
	{
		return;
	}

	for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Directory, Error))
	{
		// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (!Entry.is_regular_file(Error))
		{
			continue;
		}

		const string strName = Entry.path().filename().string();
		constexpr const char* SUFFIX = ".effectv2group.json";
		const size_t iSuffix = std::strlen(SUFFIX);

		if (strName.size() <= iSuffix || strName.compare(strName.size() - iSuffix, iSuffix, SUFFIX) != 0)
		{
			continue;
		}

		const string strGroupId = strName.substr(0u, strName.size() - iSuffix);
		EFFECT_V2_GROUP Group;
		string strError;

		// 판단 2. ranges::sort도 strGroupId를 사용하므로 먼저 Load_GroupFile의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!CEffectV2Document::Load_GroupFile(strGroupId, Group, strError))
		{
			m_strGroupStatus = "An invalid group was isolated: " + strError;
			continue;
		}

		StagedGroups.push_back(std::move(Group));
	}

	ranges::sort(StagedGroups, {}, &EFFECT_V2_GROUP::strGroupId);
	vector<string> StagedIds;
	StagedIds.reserve(StagedGroups.size());

	// 판단 3. StagedIds에 넣을 값은 StagedGroups의 각 항목에서 가져온다.
	for (const EFFECT_V2_GROUP& Group : StagedGroups)
	{
		StagedIds.push_back(Group.strGroupId);
	}

	m_GroupLibrary = std::move(StagedGroups);
	m_Groups = std::move(StagedIds);
}

// CEffectV2Document::Load_GroupFile(strGroupId, Group, strError) 검사를 통과하지 못한 경우 false를 반환한다. Group의 내용을 m_Group로 이동해 보관한다. 입력 strGroupId와 Group, strError를 CEffectV2Document::Load_GroupFile에 전달한다.
bool_t CEffect_Tool_V2::Load_Group(const string& strGroupId)
{
	EFFECT_V2_GROUP Group;
	string strError;

	if (!CEffectV2Document::Load_GroupFile(strGroupId, Group, strError))
	{
		m_strGroupStatus = "Load rejected (" + strGroupId + "): " + strError;
		return false;
	}

	Stop_GroupPreview();
	m_Group = std::move(Group);
	std::snprintf(m_szGroupId, sizeof(m_szGroupId), "%s", strGroupId.c_str());
	m_strGroupStatus = "Loaded " + strGroupId;

	return true;
}

// m_Group.Children의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
string CEffect_Tool_V2::Make_GroupChildId() const
{
	for (uint32_t iCandidate = 0u; iCandidate < 100000u; ++iCandidate)
	{
		char_t szChildId[32]{};
		std::snprintf(szChildId, sizeof(szChildId), "child.authored.%05u", iCandidate);

		const bool_t bTaken =
			(ranges::find(m_Group.Children, szChildId, &EFFECT_V2_GROUP_CHILD::strChildId) != m_Group.Children.end());

		if (!bTaken)
		{
			return szChildId;
		}
	}

	return {};
}

// CEffectV2Document::Is_ValidEffectId(strGroupId) 검사를 통과하지 못한 경우 false를 반환한다. false 값을 m_bGroupsScanned에 기록한다. CEffectV2Document::Write_AtomicFile에 strError를 인자로 전달한다.
bool_t CEffect_Tool_V2::Save_Group()
{
	const string strGroupId = m_szGroupId;

	if (!CEffectV2Document::Is_ValidEffectId(strGroupId))
	{
		m_strGroupStatus = "Group ID must be 1-80 chars of [A-Za-z0-9._-].";
		return false;
	}

	// 판단 1. m_Group.Children에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_Group.Children.empty())
	{
		m_strGroupStatus = "Add at least one child before saving.";
		return false;
	}

	for (const EFFECT_V2_GROUP_CHILD& Child : m_Group.Children)
	{
		if (!CEffectV2Document::Is_ValidEffectId(Child.strEffectId) || Child.strEffectId == strGroupId)
		{
			m_strGroupStatus = "Every child needs an effect ID different from the group.";
			return false;
		}
	}

	m_Group.strGroupId = strGroupId;

	for (EFFECT_V2_GROUP_CHILD& Child : m_Group.Children)
	{
		if (Child.strChildId.empty())
		{
			Child.strChildId = Make_GroupChildId();
		}
	}

	error_code Error;
	std::filesystem::create_directories(CEffectV2Document::Group_Directory(), Error);
	string strError;

	if (!CEffectV2Document::Write_AtomicFile(
			CEffectV2Document::Group_Path(strGroupId),
			CEffectV2Document::Serialize_Group(m_Group),
			strError))
	{
		m_strGroupStatus = strError;
		return false;
	}

	m_bGroupsScanned = false;
	m_strGroupStatus = "Saved " + strGroupId + ".effectv2group.json." + Refresh_EffectV2AfterSave();

	return true;
}

bool_t CEffect_Tool_V2::Play_GroupPreview()
{
	Stop_GroupPreview();

	const string strGroupId = m_szGroupId;

	// 판단 1. m_Group.Children에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_Group.Children.empty())
	{
		m_strGroupStatus = "Add at least one child to preview.";
		return false;
	}

	for (const EFFECT_V2_GROUP_CHILD& Child : m_Group.Children)
	{
		if (!CEffectV2Document::Is_ValidEffectId(Child.strEffectId))
		{
			m_strGroupStatus = "Every child needs a saved effect document.";
			return false;
		}
	}

	string CatalogStatus;

	if (!CEffectV2Catalog::Get().Reload_BossValtan(CatalogStatus))
	{
		m_strGroupStatus =
			"Group preview rejected because the current Effect V2 authoring set did not validate. The previous snapshot was preserved: " +
			CatalogStatus;
		return false;
	}

	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot = CEffectV2Catalog::Get().Get_Snapshot();

	// 판단 2. pSnapshot의 멤버 Find_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pSnapshot || !pSnapshot->Is_Ready())
	{
		m_strGroupStatus = "Group preview rejected because no ready typed Effect V2 snapshot was staged.";
		return false;
	}

	for (const EFFECT_V2_GROUP_CHILD& Child : m_Group.Children)
	{
		if (nullptr == pSnapshot->Find_Document(Child.strEffectId))
		{
			m_strGroupStatus =
				"Group preview rejected because its staged child document is missing: " + Child.strEffectId;
			return false;
		}
	}

	float4x4_t Pivot;

	// 판단 3. Composed_GroupPreviewPivot도 Pivot를 사용하므로 먼저 Resolve_GroupPreviewBasePivot의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Resolve_GroupPreviewBasePivot(Pivot))
	{
		m_strGroupStatus = "Create a preview effect or spawn a target to place the group.";
		return false;
	}

	m_GroupPreviewBasePivot = Pivot;
	m_Group.strGroupId = strGroupId;

	/* 일시정지와 시간축 탐색에서 한 자세를 유지할 수 있도록 도구가 시계를
	   전진시킨다. 런타임 Render에서 같은 시계를 다시 진행하면 안 된다. */
	EFFECT_V2_GROUP_PLAYBACK_DESC Playback;
	Playback.PivotWorld = Composed_GroupPreviewPivot(Pivot);
	Playback.fInitialAgeSeconds = static_cast<f32_t>(m_fGroupClockMs * 0.001);
	Playback.bExternalClock = true;
	m_iGroupPreviewHandle = CEffectV2Runtime::Play_Group(m_Group, pSnapshot, Playback, m_pDevice, m_pContext);

	if (0u == m_iGroupPreviewHandle)
	{
		m_strGroupStatus = "Group preview failed: " + CEffectV2Runtime::Last_Error();
		return false;
	}

	if (!CEffectV2Runtime::Sample_Group(
			m_iGroupPreviewHandle,
			static_cast<f32_t>(m_fGroupClockMs * 0.001),
			true,
			m_pDevice,
			m_pContext))
	{
		Stop_GroupPreview();
		m_strGroupStatus = "Group preview failed: " + CEffectV2Runtime::Last_Error();
		return false;
	}

	m_strGroupStatus = "Playing " + strGroupId + " (live: edits apply while it runs)";

	return true;
}

// m_iGroupDragEdge를 0로 되돌린다.
void CEffect_Tool_V2::Stop_GroupPreview()
{
	if (0u == m_iGroupPreviewHandle)
	{
		return;
	}

	CEffectV2Runtime::Stop_Group(m_iGroupPreviewHandle);
	m_iGroupPreviewHandle = 0u;
	m_bGroupPreviewResample = false;
	m_iGroupDragChild = static_cast<size_t>(-1);
	m_iGroupDragEdge = 0;
}

uint32_t CEffect_Tool_V2::Group_TimelineEndMs() const
{
	uint32_t iEndMs = m_Group.iDurationMs;

	for (const EFFECT_V2_GROUP_CHILD& Child : m_Group.Children)
	{
		iEndMs = (std::max)(iEndMs, Group_ChildEndMs(Child));
	}

	return iEndMs;
}

uint32_t CEffect_Tool_V2::Group_ChildEndMs(const EFFECT_V2_GROUP_CHILD& Child) const
{
	/* 자식의 지속시간 0은 리소스 고유 수명을 쓰겠다는
	   뜻이다. 표시할 막대 길이도 그 수명에서 계산한다.
	   반복·무한 자식은 시작점만 제공하므로 막대의 끝은
	   그룹 시간 또는 다른 자식들의 끝에서 결정된다. */
	if (Child.iDurationMs > 0u)
	{
		return Child.iStartMs + Child.iDurationMs;
	}

	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot = CEffectV2Catalog::Get().Get_Snapshot();

	// 판단 1. pSnapshot의 멤버 Find_Group에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSnapshot)
	{
		return Child.iStartMs;
	}

	if (EFFECT_V2_RESOURCE_KIND::GROUP == Child.eResourceKind)
	{
		const EFFECT_V2_GROUP* pNested = pSnapshot->Find_Group(Child.strResourceId);

		return nullptr != pNested && pNested->iDurationMs > 0u ? Child.iStartMs + pNested->iDurationMs : Child.iStartMs;
	}

	const EFFECT_V2_DOCUMENT* pDocument = pSnapshot->Find_Document(Child.strEffectId);

	// 판단 2. pDocument의 멤버 Desc에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pDocument || pDocument->Desc.Params.bLoop || pDocument->Desc.Params.fLifetime <= 0.f)
	{
		return Child.iStartMs;
	}

	return Child.iStartMs + static_cast<uint32_t>(pDocument->Desc.Params.fLifetime * 1000.f + 0.5f);
}

// 호출 위치 · CEffect_Tool_V2::Render_GroupTimeline
// true 값을 m_bGroupPreviewResample에 기록한다.
void CEffect_Tool_V2::Seek_GroupPreview(const f64_t fClockMs)
{
	m_fGroupClockMs = std::clamp(fClockMs, 0.0, static_cast<f64_t>((std::max)(1u, Group_TimelineEndMs())));
	m_bGroupPreviewResample = true;
}

int32_t CEffect_Tool_V2::TIMELINE_SCALE::To_Milliseconds(f32_t x) const
{
	return static_cast<int32_t>((x - originX) / width * durationMs + 0.5f);
}

f32_t CEffect_Tool_V2::TIMELINE_SCALE::To_Pixel(uint32_t timeMs) const
{
	return originX + static_cast<f32_t>(timeMs) / durationMs * width;
}

// 호출 위치 · CEffect_Tool_V2::Render_GroupWindow
void CEffect_Tool_V2::Render_GroupTimeline(const uint32_t iEndMs)
{
	ImGui::SeparatorText("Timeline");

	const f32_t fTotalMs = static_cast<f32_t>((std::max)(1000u, iEndMs));
	constexpr f32_t ROW_HEIGHT = 18.f;
	constexpr f32_t EDGE_GRAB_PIXELS = 5.f;
	const size_t iRowCount = m_Group.Children.size();
	const f32_t fWidth = (std::max)(64.f, ImGui::GetContentRegionAvail().x);
	const f32_t fHeight = ROW_HEIGHT * static_cast<f32_t>(iRowCount) + ROW_HEIGHT;
	const ImVec2 Origin = ImGui::GetCursorScreenPos();
	ImDrawList* pDraw = ImGui::GetWindowDrawList();

	/* 시간축 전체를 버튼 하나가 점유해, 끌기 시작한 막대 밖으로 커서가
	   나가도 같은 드래그를 이어간다. */
	ImGui::InvisibleButton("##GroupTimeline", ImVec2(fWidth, fHeight));

	const bool_t bStripHovered = ImGui::IsItemHovered();
	const bool_t bStripActive = ImGui::IsItemActive();
	const f32_t fMouseX = ImGui::GetIO().MousePos.x;
	const f32_t fMouseY = ImGui::GetIO().MousePos.y;
	const TIMELINE_SCALE scale{Origin.x, fWidth, fTotalMs};

	if (ImGui::IsItemActivated())
	{
		m_iGroupDragChild = static_cast<size_t>(-1);
		m_iGroupDragEdge = 0;

		const int32_t iRow = static_cast<int32_t>((fMouseY - Origin.y) / ROW_HEIGHT);

		if (iRow >= 0 && static_cast<size_t>(iRow) < iRowCount)
		{
			const EFFECT_V2_GROUP_CHILD& Child = m_Group.Children[static_cast<size_t>(iRow)];
			const uint32_t iChildEndMs = Group_ChildEndMs(Child);
			const bool_t bOpenEnded = iChildEndMs <= Child.iStartMs;
			const f32_t fX0 = scale.To_Pixel(Child.iStartMs);
			const f32_t fX1 = bOpenEnded ? Origin.x + fWidth : scale.To_Pixel(iChildEndMs);

			if (fMouseX >= fX0 - EDGE_GRAB_PIXELS && fMouseX <= fX1 + EDGE_GRAB_PIXELS)
			{
				m_iGroupDragChild = static_cast<size_t>(iRow);

				if (std::abs(fMouseX - fX0) <= EDGE_GRAB_PIXELS)
				{
					m_iGroupDragEdge = -1;
				}
				else if (!bOpenEnded && std::abs(fMouseX - fX1) <= EDGE_GRAB_PIXELS)
				{
					m_iGroupDragEdge = 1;
				}
				else
				{
					m_iGroupDragEdge = 0;
				}

				m_iGroupDragGrabMs = scale.To_Milliseconds(fMouseX) - static_cast<int32_t>(Child.iStartMs);
			}
		}

		/* 어느 막대에도 닿지 않은 곳을 잡으면 재생 커서를 이동한다. */
		if (m_iGroupDragChild == static_cast<size_t>(-1))
		{
			Seek_GroupPreview(static_cast<f64_t>(scale.To_Milliseconds(fMouseX)));
		}
	}
	else if (bStripActive)
	{
		// 판단 1. m_iGroupDragChild를 m_Group.Children의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (m_iGroupDragChild < m_Group.Children.size())
		{
			EFFECT_V2_GROUP_CHILD& Child = m_Group.Children[m_iGroupDragChild];
			const int32_t iCursorMs = scale.To_Milliseconds(fMouseX);

			if (-1 == m_iGroupDragEdge)
			{
				/* 왼쪽 가장자리를 끌 때는 시작 시각과 길이를 함께 바꾸어 기존 종료 시각을 유지한다. */
				const int32_t iEnd = static_cast<int32_t>(Child.iStartMs + Child.iDurationMs);
				const int32_t iStart = std::clamp(iCursorMs, 0, 600000);
				Child.iStartMs = static_cast<uint32_t>(iStart);

				if (Child.iDurationMs > 0u)
				{
					Child.iDurationMs = static_cast<uint32_t>((std::max)(1, iEnd - iStart));
				}
			}
			else if (1 == m_iGroupDragEdge)
			{
				Child.iDurationMs =
					static_cast<uint32_t>(std::clamp(iCursorMs - static_cast<int32_t>(Child.iStartMs), 1, 600000));
			}
			else
			{
				Child.iStartMs = static_cast<uint32_t>(std::clamp(iCursorMs - m_iGroupDragGrabMs, 0, 600000));
			}

			m_bGroupPreviewResample = true;
		}
		else
		{
			Seek_GroupPreview(static_cast<f64_t>(scale.To_Milliseconds(fMouseX)));
		}
	}
	else if (ImGui::IsItemDeactivated())
	{
		m_iGroupDragChild = static_cast<size_t>(-1);
		m_iGroupDragEdge = 0;
	}

	pDraw->AddRectFilled(Origin, ImVec2(Origin.x + fWidth, Origin.y + fHeight), IM_COL32(28, 28, 34, 255));

	for (size_t iIndex = 0u; iIndex < iRowCount; ++iIndex)
	{
		const EFFECT_V2_GROUP_CHILD& Child = m_Group.Children[iIndex];
		const uint32_t iChildEndMs = Group_ChildEndMs(Child);
		const f32_t fY = Origin.y + static_cast<f32_t>(iIndex) * ROW_HEIGHT;
		const f32_t fX0 = scale.To_Pixel(Child.iStartMs);

		/* 자연 종료가 없는 리소스는 시간축의 끝까지 표시한다. */
		const bool_t bOpenEnded = iChildEndMs <= Child.iStartMs;
		const f32_t fX1 = bOpenEnded ? Origin.x + fWidth : scale.To_Pixel(iChildEndMs);

		/* 멈춘 시각에서 활성 상태인 자식이 사용자가 현재 배치할 대상이다. */
		const f64_t fEndForLife = bOpenEnded ? static_cast<f64_t>(fTotalMs) : static_cast<f64_t>(iChildEndMs);
		const bool_t bAlive = m_fGroupClockMs >= static_cast<f64_t>(Child.iStartMs) && m_fGroupClockMs < fEndForLife;
		pDraw->AddRectFilled(
			ImVec2(fX0, fY + 2.f),
			ImVec2((std::max)(fX1, fX0 + 3.f), fY + ROW_HEIGHT - 2.f),
			bAlive ? IM_COL32(120, 210, 255, 235)
				   : (bOpenEnded ? IM_COL32(110, 110, 128, 120) : IM_COL32(70, 110, 160, 140)));

		if (bAlive)
		{
			pDraw->AddRect(
				ImVec2(fX0, fY + 2.f),
				ImVec2((std::max)(fX1, fX0 + 3.f), fY + ROW_HEIGHT - 2.f),
				IM_COL32(255, 235, 150, 255));
		}

		pDraw->AddText(
			ImVec2(fX0 + 4.f, fY + 1.f),
			bAlive ? IM_COL32(20, 24, 30, 255) : IM_COL32(220, 220, 230, 220),
			Child.strEffectId.c_str());
	}

	const f32_t fPlayheadX =
		scale.To_Pixel(static_cast<uint32_t>(std::clamp(m_fGroupClockMs, 0.0, static_cast<f64_t>(fTotalMs))));

	pDraw->AddLine(
		ImVec2(fPlayheadX, Origin.y),
		ImVec2(fPlayheadX, Origin.y + fHeight),
		IM_COL32(255, 200, 60, 255),
		2.f);

	if (bStripHovered || bStripActive)
	{
		ImGui::SetTooltip("Drag a bar to move it, its edges to retime it, empty space to scrub.");
	}

	ImGui::TextDisabled("0 ms .. %.0f ms", fTotalMs);
	int32_t iClockMs = static_cast<int32_t>(m_fGroupClockMs + 0.5);
	ImGui::SetNextItemWidth(-160.f);

	// 판단 2. ‘Clock (ms)’의 값이 실제로 바뀐 경우에만 Seek_GroupPreview을 호출한다.
	if (ImGui::SliderInt("Clock (ms)", &iClockMs, 0, static_cast<int32_t>(fTotalMs)))
	{
		Seek_GroupPreview(static_cast<f64_t>(iClockMs));
	}

	if (ImGui::Button(0u != m_iGroupPreviewHandle ? "Restart Preview" : "Play Preview"))
	{
		m_fGroupClockMs = 0.0;
		m_bGroupPreviewPaused = false;
		Play_GroupPreview();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(0u == m_iGroupPreviewHandle);

	if (ImGui::Button(m_bGroupPreviewPaused ? "Resume" : "Pause"))
	{
		m_bGroupPreviewPaused = !m_bGroupPreviewPaused;
		CEffectV2Runtime::Set_GroupPaused(m_iGroupPreviewHandle, m_bGroupPreviewPaused);
		m_bGroupPreviewResample = true;
	}

	ImGui::SameLine();

	if (ImGui::Button("<< 1f"))
	{
		m_bGroupPreviewPaused = true;
		CEffectV2Runtime::Set_GroupPaused(m_iGroupPreviewHandle, true);
		Seek_GroupPreview(m_fGroupClockMs - 1000.0 / 30.0);
	}

	ImGui::SameLine();

	if (ImGui::Button("1f >>"))
	{
		m_bGroupPreviewPaused = true;
		CEffectV2Runtime::Set_GroupPaused(m_iGroupPreviewHandle, true);
		Seek_GroupPreview(m_fGroupClockMs + 1000.0 / 30.0);
	}

	ImGui::SameLine();

	if (ImGui::Button("Stop Preview"))
	{
		Stop_GroupPreview();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::Checkbox("Loop##GroupPreview", &m_bGroupPreviewLoop);
	ImGui::SameLine();
	ImGui::Text("%.3f s", m_fGroupClockMs * 0.001);
}

// View를 Resolve_TargetView에 넘긴다.  pPreview의 PivotWorld 결과를 OutPivot에 기록한다.
bool_t CEffect_Tool_V2::Resolve_GroupPreviewBasePivot(float4x4_t& OutPivot)
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CEffectV2Object> pPreview = m_pPreview.lock())
	{
		OutPivot = pPreview->PivotWorld();
		return true;
	}

	EFFECT_V2_TARGET_VIEW View;

	return Resolve_TargetView(View) &&
		   CEffectV2Object::Resolve_TargetPivot(View, m_strPivotBone, m_ePivotRotation, OutPivot);
}

// m_fBindingYawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
float4x4_t CEffect_Tool_V2::Composed_GroupPreviewPivot(const float4x4_t& BasePivot) const
{
	if (m_strBindingGroupId.empty() || m_strBindingGroupId != m_Group.strGroupId)
	{
		return BasePivot;
	}

	float4x4_t Composed;

	XMStoreFloat4x4(
		&Composed,
		XMMatrixRotationY(XMConvertToRadians(m_fBindingYawDegrees)) *
			XMMatrixTranslation(m_vBindingOffset.x, m_vBindingOffset.y, m_vBindingOffset.z) *
			XMLoadFloat4x4(&BasePivot));

	return Composed;
}

NS_END

// 호출 위치 · CEffect_Tool_V2::Render_DraftDetail (Track에 P.Position 전달)
// "##Lerp" 편집 컨트롤을 Track.bLerp에 연결한다.
static void Draw_LerpTrack(
	const char* szLabel,
	Client::CEffectV2Object::LERP_FLOAT3& Track,
	const float fSpeed,
	const float fMin,
	const float fMax)
{
	ImGui::PushID(szLabel);
	ImGui::Checkbox("##Lerp", &Track.bLerp);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Interpolate Start -> End over Lifetime.");
	}

	ImGui::SameLine();
	ImGui::DragFloat3(szLabel, &Track.vStart.x, fSpeed, fMin, fMax);

	if (Track.bLerp)
	{
		ImGui::Indent(24.f);
		ImGui::DragFloat3("End", &Track.vEnd.x, fSpeed, fMin, fMax);
		ImGui::Unindent(24.f);
	}

	ImGui::PopID();
}

// 호출 위치 · CEffect_Tool_V2::Render_DraftDetail
// "##ColorMulLerp" 편집 컨트롤을 P.bColorMulLerp에 연결한다.
static void Draw_ColorTracks(Client::CEffectV2Object::PARAMS& P, const bool_t bShowOffset)
{
	ImGui::Checkbox("##ColorMulLerp", &P.bColorMulLerp);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Lerp Color Mul from Start to End over the lifetime.");
	}

	ImGui::SameLine();
	ImGui::ColorEdit4(
		P.bColorMulLerp ? "Color Mul Start" : "Color Mul",
		&P.vColorMul.x,
		ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("HDR: values above 1 push the effect past the bloom threshold (type into the fields).");
	}

	if (P.bColorMulLerp)
	{
		ImGui::Indent(24.f);
		ImGui::ColorEdit4("Color Mul End", &P.vColorMulEnd.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
		ImGui::Unindent(24.f);
	}

	if (bShowOffset)
	{
		ImGui::Checkbox("##ColorOffsetLerp", &P.bColorOffsetLerp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Lerp Color Offset from Start to End over the lifetime.");
		}

		ImGui::SameLine();
		ImGui::DragFloat4(
			P.bColorOffsetLerp ? "Color Offset Start" : "Color Offset",
			&P.vColorOffset.x,
			0.01f,
			-1.f,
			1.f);

		if (P.bColorOffsetLerp)
		{
			ImGui::Indent(24.f);
			ImGui::DragFloat4("Color Offset End", &P.vColorOffsetEnd.x, 0.01f, -1.f, 1.f);
			ImGui::Unindent(24.f);
		}
	}

	ImGui::SliderFloat("Alpha In End (life 0-1, 0 = off)", &P.fAlphaInEnd, 0.f, 1.f);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Alpha fades in from 0 to full until this life ratio.");
	}

	ImGui::SliderFloat("Alpha Out Start (life 0-1, 1 = off)", &P.fAlphaOutStart, 0.f, 1.f);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Alpha fades out from full to 0 starting at this life ratio. Multiplies Color Mul alpha, so color lerp can stay for tinting.");
	}

	if (0.f < P.fAlphaInEnd && P.fAlphaOutStart < P.fAlphaInEnd)
	{
		ImGui::TextDisabled("Alpha Out Start clamped to %.2f so the fade-in finishes first.", P.fAlphaInEnd);
	}

	if ((P.bColorMulLerp || (bShowOffset && P.bColorOffsetLerp) || 0.f < P.fAlphaInEnd || P.fAlphaOutStart < 1.f) &&
		P.fLifetime <= 0.f)
	{
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.3f, 1.f), "Lifetime is 0: color stays at Start.");
	}
}

// 호출 위치 · CEffect_Tool_V2::Render_DraftDetail
// "Lifetime (s, 0 = infinite)" 편집 컨트롤을 P.fLifetime에 연결한다.
static void Draw_PlaybackSection(Client::CEffectV2Object::PARAMS& P, const bool_t bFinished)
{
	ImGui::SeparatorText("Playback");
	ImGui::DragFloat("Lifetime (s, 0 = infinite)", &P.fLifetime, 0.05f, 0.f, 600.f);
	ImGui::Checkbox("Loop", &P.bLoop);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(120.f);
	ImGui::DragFloat("Play Rate", &P.fPlayRate, 0.01f, 0.f, 16.f);

	if (bFinished)
	{
		ImGui::TextDisabled("Finished (lifetime reached). Restart to replay.");
	}
}

NS_BEGIN(Client)

// document.eType 값을 m_eType에 대응시켜 기록한다.
void CEffect_Tool_V2::Render_CompositionResources(EFFECT_V2_DOCUMENT& document)
{
	if (!m_bScanned)
	{
		Scan_Resources();
	}

	const auto previousType = m_eType;
	const auto previousSlot = m_eSelectedSlot;
	const auto previousBindings = m_SlotBindings[static_cast<size_t>(document.eType)];

	m_eType = document.eType;
	m_eSelectedSlot = m_eCompositionSelectedSlot;

	// 판단 1. 효과 종류가 달라져 선택 슬롯이 보이지 않으면 유효한 슬롯으로 고친다. 리소스 행을 표시하는 동안 바꾼 슬롯은 그리기가 끝난 뒤 복구한다.
	if (!Slot_VisibleForType(m_eSelectedSlot))
	{
		m_eSelectedSlot = RESOURCE_SLOT::BASE;
	}

	auto& slots = Current_Bindings();
	slots[static_cast<size_t>(RESOURCE_SLOT::MESH)] = document.Desc.strMeshAssetId;

	for (size_t i = 0; i < document.Desc.TextureAssetIds.size(); ++i)
	{
		slots[static_cast<size_t>(RESOURCE_SLOT::BASE) + i] = document.Desc.TextureAssetIds[i];
	}

	Render_SlotCards();
	Render_ResourceBrowser();
	document.Desc.strMeshAssetId = slots[static_cast<size_t>(RESOURCE_SLOT::MESH)];

	for (size_t i = 0; i < document.Desc.TextureAssetIds.size(); ++i)
	{
		document.Desc.TextureAssetIds[i] = slots[static_cast<size_t>(RESOURCE_SLOT::BASE) + i];
	}

	m_eCompositionSelectedSlot = m_eSelectedSlot;
	m_SlotBindings[static_cast<size_t>(document.eType)] = previousBindings;
	m_eType = previousType;
	m_eSelectedSlot = previousSlot;
}

// 화면의 “Test Orbit (pivot circles in place)” 값을 바꾸면 float3_t를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_DraftDetail(EFFECT_V2_DOCUMENT& document, const shared_ptr<CEffectV2Object>& pPreview)
{
	auto& P = document.Desc.Params;
	const auto eShape = document.Desc.eShape;
	ImGui::TextUnformatted(Type_Label(document.eType));

	if (pPreview)
	{
		ImGui::TextDisabled("%.2f s | %s", pPreview->Time(), pPreview->Status().c_str());
	}

	// 판단 1. CEffectV2Object::SHAPE::SCREEN_POST 상태에 들어온 경우의 동작은 ScreenPost_Intensity 호출로 처리한다.
	if (CEffectV2Object::SHAPE::SCREEN_POST == eShape)
	{
		CEffectV2Object::SCREEN_POST_PARAMS& S = P.ScreenPost;
		ImGui::SeparatorText("Screen Post (full-screen)");
		int32_t iProfile = static_cast<int32_t>(S.eProfile);

		if (ImGui::Combo(
				"Profile",
				&iProfile,
				"Zoom Blur\0RGB Noise (chromatic)\0Film Noise\0Chromatic Aberration (radial)\0Textured Overlay\0"))
		{
			S.eProfile = static_cast<CEffectV2Object::SCREEN_POST_PROFILE>(iProfile);
		}

		if (CEffectV2Object::SCREEN_POST_PROFILE::TEXTURED_OVERLAY == S.eProfile)
		{
			ImGui::TextDisabled("Base texture covers the screen in normalized viewport coordinates.");
			ImGui::DragFloat2("Position Start", &S.vOverlayPositionStart.x, 0.01f);
			ImGui::DragFloat2("Position Hold", &S.vOverlayPositionHold.x, 0.01f);
			ImGui::DragFloat2("Position End", &S.vOverlayPositionEnd.x, 0.01f);
			ImGui::DragFloat2("Screen Scale", &S.vOverlayScale.x, 0.01f, 0.01f, 10.f);
			ImGui::SliderFloat("Enter End (life ratio)", &S.fOverlayEnterEnd, 0.f, S.fOverlayExitStart);
			ImGui::SliderFloat("Exit Start (life ratio)", &S.fOverlayExitStart, S.fOverlayEnterEnd, 1.f);
			ImGui::DragFloat("Screen Rotation", &S.fOverlayRotationDegrees, 0.1f);
			ImGui::Checkbox("Keep image brightness during scene darkening", &S.bDisplaySpace);
			ImGui::SliderFloat("Opacity", &S.fIntensityStart, 0.f, 1.f);
			ImGui::Checkbox("Opacity Lerp", &S.bIntensityLerp);

			if (S.bIntensityLerp)
			{
				ImGui::SliderFloat("Opacity End", &S.fIntensityEnd, 0.f, 1.f);
			}

			ImGui::ColorEdit4("Tint", &S.vTint.x, ImGuiColorEditFlags_Float);

			if (!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::BASE))
			{
				ImGui::TextColored(ImVec4(1.f, 0.6f, 0.2f, 1.f), "Bind a Base texture to display this overlay.");
			}

			Draw_PlaybackSection(P, (pPreview && pPreview->Is_Finished()));
			return;
		}

		const char* pIntensityLabel = "Intensity";
		const char* pSecondaryLabel = "Secondary";
		const char* pHint = "";

		switch (S.eProfile)
		{
		case CEffectV2Object::SCREEN_POST_PROFILE::RGB_NOISE:
			pIntensityLabel = "Chromatic Offset (0-8)";
			pSecondaryLabel = "Grain Amount (0-8)";
			pHint =
				"R/B channels shift by a per-pixel noise * Intensity; Secondary adds tinted grain. Frequency = noise refresh rate.";
			break;
		case CEffectV2Object::SCREEN_POST_PROFILE::FILM_NOISE:
			pIntensityLabel = "Grain (0-8)";
			pSecondaryLabel = "Scanline (0-8)";
			pHint = "Tinted grain + horizontal scanlines. Frequency scales both.";
			break;
		case CEffectV2Object::SCREEN_POST_PROFILE::CHROMATIC_ABERRATION:
			pIntensityLabel = "Fringe Width (0-8)";
			pSecondaryLabel = "Edge Falloff Exp (0 = 2.0)";
			pHint =
				"Smooth lens-style RGB split that grows toward the screen edge. Secondary is the radial falloff exponent; Tint multiplies the result.";
			break;
		default:
			pIntensityLabel = "Blur Strength (0-8)";
			pSecondaryLabel = "Mix (0-1, 0 = use strength)";
			pHint = "8-tap radial blur from screen centre. Tint multiplies the blurred layer.";
			break;
		}

		ImGui::Checkbox("Intensity Lerp over Lifetime", &S.bIntensityLerp);
		ImGui::DragFloat(S.bIntensityLerp ? "Intensity Start" : pIntensityLabel, &S.fIntensityStart, 0.01f, 0.f, 8.f);

		if (S.bIntensityLerp)
		{
			ImGui::DragFloat("Intensity End", &S.fIntensityEnd, 0.01f, 0.f, 8.f);

			if (P.fLifetime <= 0.f)
			{
				ImGui::TextColored(ImVec4(1.f, 0.8f, 0.3f, 1.f), "Lifetime is 0: intensity stays at Start.");
			}
		}

		ImGui::DragFloat(pSecondaryLabel, &S.fSecondaryIntensity, 0.01f, 0.f, 8.f);
		ImGui::DragFloat("Frequency", &S.fFrequency, 0.01f, 0.f, 64.f);
		ImGui::ColorEdit4("Tint", &S.vTint.x, ImGuiColorEditFlags_Float);
		int32_t iSeed = static_cast<int32_t>(S.iRandomSeed);

		if (ImGui::InputInt("Random Seed", &iSeed))
		{
			S.iRandomSeed = static_cast<uint32_t>((std::max)(1, iSeed));
		}

		ImGui::TextDisabled("%s", pHint);
		ImGui::TextDisabled("Now: intensity %.2f", (pPreview ? pPreview->ScreenPost_Intensity() : S.fIntensityStart));
		Draw_PlaybackSection(P, (pPreview && pPreview->Is_Finished()));
		return;
	}

	const bool_t bLifetimeKnown = P.fLifetime > 0.f;
	const bool_t bAnyLerp = P.Position.bLerp || P.Rotation.bLerp || P.Scale.bLerp || P.Velocity.bLerp;

	if (!bLifetimeKnown && (bAnyLerp || Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::DISSOLVE)))
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.8f, 0.3f, 1.f),
			"Lifetime is 0: Lerp tracks and Dissolve Start stay at their start values.");
	}

	ImGui::SeparatorText("Transform (relative to pivot)");

	if (PIVOT_MODE::TARGET_BONE == m_ePivotMode)
	{
		ImGui::TextDisabled(
			"Pivot follows target bone '%s' (Attach window). World pivot is read-only.",
			m_strPivotBone.c_str());
	}

	ImGui::BeginDisabled(PIVOT_MODE::TARGET_BONE == m_ePivotMode);

	if (pPreview)
	{
		ImGui::DragFloat3("Pivot (world)", &pPreview->PivotWorld()._41, 0.05f);
	}

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Parent pivot. Position/Rotation/Scale/Velocity below are relative to it.");
	}

	Draw_LerpTrack("Position", P.Position, 0.05f, -1000.f, 1000.f);

	const bool_t bTrailCenterline =
		CEffectV2Object::SHAPE::TRAIL == eShape && CEffectV2Object::TRAIL_EDGE_MODE::LOCAL_OFFSET != P.Trail.eEdgeMode;

	ImGui::BeginDisabled(bTrailCenterline);
	Draw_LerpTrack("Rotation (deg)", P.Rotation, 1.f, -3600.f, 3600.f);
	Draw_LerpTrack("Scale", P.Scale, 0.01f, 0.001f, 1000.f);
	ImGui::Indent(24.f);
	ImGui::SliderFloat("Scale In End (life 0-1, 0 = off)", &P.fScaleInEnd, 0.f, 1.f);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Scale grows from 0 to the Scale track value until this life ratio.");
	}

	ImGui::SliderFloat("Scale Out Start (life 0-1, 1 = off)", &P.fScaleOutStart, 0.f, 1.f);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Scale shrinks from the Scale track value to 0 starting at this life ratio. Multiplies Scale Start/End, so both can be combined.");
	}

	if (0.f < P.fScaleInEnd && P.fScaleOutStart < P.fScaleInEnd)
	{
		ImGui::TextDisabled("Scale Out Start clamped to %.2f so the grow-in finishes first.", P.fScaleInEnd);
	}

	if ((0.f < P.fScaleInEnd || P.fScaleOutStart < 1.f) && P.fLifetime <= 0.f)
	{
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.3f, 1.f), "Lifetime is 0: scale envelope is off.");
	}

	ImGui::Unindent(24.f);
	ImGui::EndDisabled();

	if (bTrailCenterline)
	{
		ImGui::TextDisabled(
			"Centerline trail samples the pivot position only: use Start/End Width for thickness, Point Lifetime for length.");
	}

	Draw_LerpTrack("Velocity (m/s)", P.Velocity, 0.05f, -1000.f, 1000.f);
	ImGui::DragFloat("Orbit Radius (m, 0 = off)", &P.fOrbitRadius, 0.05f, 0.f, 1000.f, "%.3f");

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Revolves around the Position track point on the pivot's XZ plane. Angle = Start + Speed x local time (Play Rate applies, resets on loop).");
	}

	ImGui::BeginDisabled(0.f == P.fOrbitRadius);
	ImGui::Indent(24.f);
	ImGui::DragFloat("Orbit Speed (deg/s)", &P.fOrbitDegreesPerSecond, 1.f, -3600.f, 3600.f);
	ImGui::DragFloat("Orbit Start (deg)", &P.fOrbitStartDegrees, 1.f, -360.f, 360.f);
	ImGui::Unindent(24.f);
	ImGui::EndDisabled();

	if (CEffectV2Object::SHAPE::MESH == eShape)
	{
		ImGui::DragFloat("Mesh Pre-Scale", &P.fMeshPreScale, 0.00005f, 0.00001f, 10.f, "%.5f");

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"WModel unit conversion applied before Scale. Static FX meshes are cm (0.01 = metres); NPC-pipeline skinned cooks carry a x100 armature node, so 0.0001 = metres.");
		}

		ImGui::SameLine();

		// 판단 3. ‘1’에 선택 입력이 들어온 프레임에만 P.fMeshPreScale에 1.f 값을 저장한다.
		if (ImGui::SmallButton("1"))
		{
			P.fMeshPreScale = 1.f;
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("0.01"))
		{
			P.fMeshPreScale = 0.01f;
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("0.0001"))
		{
			P.fMeshPreScale = 0.0001f;
		}
	}

	if (CEffectV2Object::SHAPE::PARTICLE == eShape)
	{
		CEffectV2Object::PARTICLE_PARAMS& E = P.Particle;
		ImGui::SeparatorText("Particle Emitter");
		int32_t iMax = static_cast<int32_t>(E.iMaxParticles);

		if (ImGui::DragInt("Max Particles", &iMax, 1.f, 1, 2048))
		{
			E.iMaxParticles = static_cast<uint32_t>((std::max)(1, iMax));
		}

		ImGui::DragFloat("Spawn Rate (/s)", &E.fSpawnRate, 0.5f, 0.f, 2048.f);
		int32_t iBurst = static_cast<int32_t>(E.iBurstCount);

		if (ImGui::DragInt("Burst Count", &iBurst, 1.f, 0, 2048))
		{
			E.iBurstCount = static_cast<uint32_t>((std::max)(0, iBurst));
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Spawned at once on Restart and on every lifetime loop.");
		}

		ImGui::DragFloat2("Particle Lifetime (s min/max)", &E.vLifetime.x, 0.01f, 0.01f, 60.f);

		if (E.vLifetime.y < E.vLifetime.x)
		{
			E.vLifetime.y = E.vLifetime.x;
		}

		int32_t iSeed = static_cast<int32_t>(E.iRandomSeed);

		if (ImGui::InputInt("Random Seed", &iSeed))
		{
			E.iRandomSeed = static_cast<uint32_t>((std::max)(1, iSeed));
		}

		ImGui::Checkbox("Local Space", &E.bLocalSpace);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"On: particles move with the pivot/transform. Off: particles are left behind in the world.");
		}

		ImGui::SeparatorText("Spawn Shape");
		int32_t iShape = static_cast<int32_t>(E.eSpawnShape);

		if (ImGui::Combo("Shape", &iShape, "Point\0Sphere\0Ring\0Box\0"))
		{
			E.eSpawnShape = static_cast<CEffectV2Object::PARTICLE_SPAWN_SHAPE>(iShape);
		}

		if (CEffectV2Object::PARTICLE_SPAWN_SHAPE::SPHERE == E.eSpawnShape ||
			CEffectV2Object::PARTICLE_SPAWN_SHAPE::RING == E.eSpawnShape)
		{
			ImGui::DragFloat("Radius", &E.fSpawnRadius, 0.01f, 0.f, 100.f);
			ImGui::DragFloat("Inner Radius", &E.fSpawnInnerRadius, 0.01f, 0.f, 100.f);

			if (E.fSpawnInnerRadius > E.fSpawnRadius)
			{
				E.fSpawnInnerRadius = E.fSpawnRadius;
			}
		}

		if (CEffectV2Object::PARTICLE_SPAWN_SHAPE::RING == E.eSpawnShape)
		{
			ImGui::DragFloat("Arc (deg)", &E.fSpawnArcDegrees, 1.f, 0.f, 360.f);
		}

		if (CEffectV2Object::PARTICLE_SPAWN_SHAPE::BOX == E.eSpawnShape)
		{
			ImGui::DragFloat3("Half Extents", &E.vSpawnExtents.x, 0.01f, 0.f, 100.f);
		}

		ImGui::SeparatorText("Initial Velocity");
		int32_t iVelocity = static_cast<int32_t>(E.eVelocityMode);

		if (ImGui::Combo("Mode", &iVelocity, "Fixed (random box)\0Outward\0Cone (+Y)\0"))
		{
			E.eVelocityMode = static_cast<CEffectV2Object::PARTICLE_VELOCITY_MODE>(iVelocity);
		}

		if (CEffectV2Object::PARTICLE_VELOCITY_MODE::FIXED == E.eVelocityMode)
		{
			ImGui::DragFloat3("Velocity Min (m/s)", &E.vVelocityMin.x, 0.05f, -100.f, 100.f);
			ImGui::DragFloat3("Velocity Max (m/s)", &E.vVelocityMax.x, 0.05f, -100.f, 100.f);
		}
		else
		{
			ImGui::DragFloat2("Speed (m/s min/max)", &E.vSpeedRange.x, 0.05f, -100.f, 100.f);

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"Negative speed with Outward mode pulls particles toward the spawn center (suction).");
			}

			if (E.vSpeedRange.y < E.vSpeedRange.x)
			{
				E.vSpeedRange.y = E.vSpeedRange.x;
			}
		}

		if (CEffectV2Object::PARTICLE_VELOCITY_MODE::CONE == E.eVelocityMode)
		{
			ImGui::DragFloat("Cone Half Angle (deg)", &E.fConeAngleDegrees, 0.5f, 0.f, 180.f);
		}

		ImGui::DragFloat3("Acceleration (m/s^2)", &E.vAcceleration.x, 0.05f, -100.f, 100.f);
		ImGui::DragFloat("Drag", &E.fDrag, 0.01f, 0.f, 20.f);

		ImGui::SeparatorText("Particle Size / Rotation");

		if (!document.Desc.strMeshAssetId.empty())
		{
			ImGui::TextDisabled("Mesh particles: Size Start/End X is the uniform scale (x Mesh Pre-Scale).");
			ImGui::DragFloat2("Size Start (m)", &E.vSizeStart.x, 0.005f, 0.f, 100.f);
			ImGui::DragFloat2("Size End (m)", &E.vSizeEnd.x, 0.005f, 0.f, 100.f);
			ImGui::DragFloat3("Mesh Rotation Min (deg)", &E.vMeshRotationMin.x, 1.f, -360.f, 360.f);
			ImGui::DragFloat3("Mesh Rotation Max (deg)", &E.vMeshRotationMax.x, 1.f, -360.f, 360.f);
			ImGui::DragFloat3("Mesh Spin Min (deg/s)", &E.vMeshSpinMin.x, 1.f, -3600.f, 3600.f);
			ImGui::DragFloat3("Mesh Spin Max (deg/s)", &E.vMeshSpinMax.x, 1.f, -3600.f, 3600.f);
			ImGui::DragFloat("Mesh Pre-Scale", &P.fMeshPreScale, 0.0001f, 0.0001f, 10.f, "%.4f");
		}
		else
		{
			ImGui::DragFloat2("Size Start (m)", &E.vSizeStart.x, 0.005f, 0.f, 100.f);
			ImGui::DragFloat2("Size End (m)", &E.vSizeEnd.x, 0.005f, 0.f, 100.f);
			ImGui::DragFloat2("Rotation (deg min/max)", &E.vRotationRange.x, 1.f, -360.f, 360.f);
			ImGui::DragFloat2("Spin (deg/s min/max)", &E.vSpinRange.x, 1.f, -3600.f, 3600.f);
			int32_t iAlignment = static_cast<int32_t>(E.eAlignment);

			if (ImGui::Combo("Alignment", &iAlignment, "Camera\0Velocity\0Horizontal\0"))
			{
				E.eAlignment = static_cast<CEffectV2Object::PARTICLE_ALIGNMENT>(iAlignment);
			}
		}

		ImGui::SeparatorText("Particle Color / Sub-UV");
		ImGui::ColorEdit4("Color Start", &E.vColorStart.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
		ImGui::ColorEdit4("Color End", &E.vColorEnd.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Multiplied with Color Mul below over each particle's life.");
		}

		ImGui::DragFloat2("Hue Shift (deg min/max)", &E.vHueShiftRange.x, 1.f, -360.f, 360.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Random per-particle hue rotation of Color Start/End. 0..360 = full rainbow.");
		}

		int32_t iColumns = static_cast<int32_t>(E.iTileColumns);
		int32_t iRows = static_cast<int32_t>(E.iTileRows);
		ImGui::SetNextItemWidth(90.f);

		if (ImGui::InputInt("##TileColumns", &iColumns))
		{
			E.iTileColumns = static_cast<uint32_t>((std::max)(1, iColumns));
		}

		ImGui::SameLine();
		ImGui::SetNextItemWidth(90.f);

		if (ImGui::InputInt("Atlas Columns x Rows", &iRows))
		{
			E.iTileRows = static_cast<uint32_t>((std::max)(1, iRows));
		}

		ImGui::Checkbox("Play Atlas Over Life", &E.bSubUVOverLife);
	}
	else if (CEffectV2Object::SHAPE::DECAL == eShape)
	{
		CEffectV2Object::DECAL_PARAMS& D = P.Decal;
		ImGui::SeparatorText("Decal Projection");
		ImGui::DragFloat2("Size X/Z (m)", &D.vSize.x, 0.01f, 0.01f, 100.f);
		ImGui::DragFloat("Depth Y (m)", &D.fDepth, 0.01f, 0.01f, 100.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Projection thickness along the pivot's local Y. Surfaces outside +-Depth/2 are not painted.");
		}

		ImGui::SliderFloat("Edge Fade", &D.fEdgeFade, 0.f, 1.f);
		ImGui::SliderFloat("Normal Cutoff (-1 = off)", &D.fNormalCutoff, -1.f, 1.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Skip surfaces whose normal deviates from the decal's up axis. 0.5 keeps ground/slopes and drops legs/walls; -1 paints everything inside the box.");
		}

		ImGui::TextDisabled("Projects onto the opaque scene depth. Rotation/Scale tracks tilt and scale the box.");
	}
	else if (CEffectV2Object::SHAPE::TRAIL == eShape)
	{
		CEffectV2Object::TRAIL_PARAMS& T = P.Trail;
		ImGui::SeparatorText("Trail Ribbon");
		int32_t iPoints = static_cast<int32_t>(T.iMaxPoints);

		if (ImGui::DragInt("Max Points", &iPoints, 1.f, 2, 4096))
		{
			T.iMaxPoints = static_cast<uint32_t>((std::max)(2, iPoints));
		}

		ImGui::DragFloat("Point Lifetime (s)", &T.fPointLifetime, 0.01f, 0.01f, 30.f);
		ImGui::DragFloat("Sample Interval (s)", &T.fSampleInterval, 0.001f, 0.f, 1.f, "%.3f");
		ImGui::DragFloat("Min Distance (m)", &T.fMinDistance, 0.001f, 0.f, 10.f, "%.3f");
		int32_t iEdge = static_cast<int32_t>(T.eEdgeMode);

		if (ImGui::Combo(
				"Edge Mode",
				&iEdge,
				"Centerline (face camera)\0Centerline (world up)\0Local Offset (pivot -> offset)\0"))
		{
			T.eEdgeMode = static_cast<CEffectV2Object::TRAIL_EDGE_MODE>(iEdge);
		}

		if (CEffectV2Object::TRAIL_EDGE_MODE::LOCAL_OFFSET == T.eEdgeMode)
		{
			ImGui::DragFloat3("Edge Offset (pivot local, m)", &T.vEdgeOffset.x, 0.01f, -100.f, 100.f);

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"Second ribbon edge = this offset in pivot space (e.g. blade tip). Width fields are ignored.");
			}
		}
		else
		{
			ImGui::DragFloat("Start Width (m)", &T.fStartWidth, 0.01f, 0.f, 100.f);
			ImGui::DragFloat("End Width (m)", &T.fEndWidth, 0.01f, 0.f, 100.f);
		}

		ImGui::DragFloat("Tiling Distance (m, 0 = per point)", &T.fTilingDistance, 0.01f, 0.f, 100.f);
		ImGui::Checkbox("Fade With Age", &T.bFadeWithAge);
		ImGui::TextDisabled(
			"A trail only appears while the pivot moves: attach to a bone, give it a Velocity, or use Test Orbit.");

		if (pPreview && ImGui::Checkbox("Test Orbit (pivot circles in place)", &m_bTestOrbit) && m_bTestOrbit)
		{
			m_vTestOrbitCenter =
				float3_t(pPreview->PivotWorld()._41, pPreview->PivotWorld()._42, pPreview->PivotWorld()._43);
			m_fTestOrbitAngle = 0.f;
			m_ePivotMode = PIVOT_MODE::WORLD;
		}

		if (pPreview && m_bTestOrbit)
		{
			ImGui::SameLine();
			ImGui::SetNextItemWidth(80.f);
			ImGui::DragFloat("Radius", &m_fTestOrbitRadius, 0.05f, 0.1f, 20.f);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(80.f);
			ImGui::DragFloat("rad/s", &m_fTestOrbitSpeed, 0.05f, 0.1f, 20.f);
		}
	}

	if (pPreview && pPreview->Is_Skinned())
	{
		ImGui::SeparatorText("Animation");

		const uint32_t iClipCount = pPreview->Animation_Count();

		if (0u == iClipCount)
		{
			ImGui::TextDisabled("Skinned mesh without clips (bind pose only).");
		}
		else
		{
			const char_t* pCurrentName = pPreview->Animation_Name(P.iAnimationIndex);
			char_t szCurrent[160]{};

			snprintf(
				szCurrent,
				sizeof(szCurrent),
				"[%u] %s",
				P.iAnimationIndex,
				nullptr != pCurrentName ? pCurrentName : "(none)");

			if (ImGui::BeginCombo("Clip", szCurrent))
			{
				for (uint32_t iClip = 0u; iClip < iClipCount; ++iClip)
				{
					const char_t* pName = pPreview->Animation_Name(iClip);
					char_t szItem[160]{};

					snprintf(
						szItem,
						sizeof(szItem),
						"[%u] %s (%.2fs)",
						iClip,
						nullptr != pName ? pName : "(none)",
						pPreview->Animation_DurationSeconds(iClip));

					const bool_t bSelected = iClip == P.iAnimationIndex;

					if (ImGui::Selectable(szItem, bSelected))
					{
						P.iAnimationIndex = iClip;
					}

					if (bSelected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}

				ImGui::EndCombo();
			}

			ImGui::Checkbox("Clip Loop", &P.bAnimationLoop);
			ImGui::SameLine();

			if (ImGui::Button("Lifetime = Clip Length"))
			{
				P.fLifetime = pPreview->Animation_DurationSeconds(P.iAnimationIndex);
			}

			f32_t fClipSeconds = 0.f;
			f32_t fClipDuration = 0.f;

			if (pPreview->Animation_Progress(fClipSeconds, fClipDuration))
			{
				ImGui::TextDisabled("Clip %.2f / %.2f s (Play Rate applies)", fClipSeconds, fClipDuration);
			}
		}
	}

	ImGui::SeparatorText("Color");
	Draw_ColorTracks(P, true);

	if (ImGui::Checkbox("Base/Emissive are sRGB (gamma) textures", &P.bColorTexturesSRGB))
	{
		if (pPreview)
		{
			pPreview->Params().bColorTexturesSRGB = P.bColorTexturesSRGB;

			if (FAILED(pPreview->Reload_ColorTextures()))
			{
				m_strPreviewStatus = "Color texture reload failed.";
			}
		}
	}

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"On (default): colour textures are decoded to linear before the HDR scene, matching the engine materials. Off: sampled raw (washed-out mid-tones for painted textures; correct for data/mask images used as Base).");
	}

	int32_t iClipChannel = static_cast<int32_t>(P.eColorClipChannel);
	ImGui::SetNextItemWidth(90.f);

	if (ImGui::Combo("##ClipChannel", &iClipChannel, "RGB\0Alpha\0"))
	{
		P.eColorClipChannel = static_cast<CEffectV2Object::COLOR_CLIP_CHANNEL>(iClipChannel);
	}

	ImGui::SameLine();
	ImGui::SliderFloat("Color Clip", &P.fColorClip, 0.f, 1.f);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Pixels whose max(RGB) or A is <= this value are discarded. 0 = off.");
	}

	if (CEffectV2Object::SHAPE::SPRITE == eShape || CEffectV2Object::SHAPE::DECAL == eShape ||
		CEffectV2Object::SHAPE::MESH == eShape)
	{
		ImGui::SliderFloat("Sector Degrees", &P.fSectorDegrees, 0.f, 360.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Keep only this angular range of the quad, measured from the texture top (+Z on Decal) clockwise. 0 or 360 = off.");
		}

		ImGui::SliderFloat("Sector Start", &P.fSectorStartDegrees, 0.f, 360.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Start angle of the kept range in degrees (0 = texture top / +Z).");
		}

		ImGui::SliderFloat("Sector Softness", &P.fSectorSoftness, 0.f, 45.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Alpha fade width at both edges of the range, in degrees.");
		}
	}

	if (CEffectV2Object::SHAPE::MESH == eShape)
	{
		ImGui::SeparatorText("Rim (Fresnel)");
		ImGui::ColorEdit3("Rim Color", &P.vRimColor.x, ImGuiColorEditFlags_Float);
		ImGui::DragFloat("Rim Power", &P.fRimPower, 0.05f, 0.1f, 16.f);
		ImGui::DragFloat("Rim Intensity", &P.fRimIntensity, 0.05f, 0.f, 8.f);
		ImGui::SliderFloat("Ghost Alpha", &P.fGhostAlpha, 0.f, 1.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"0 = alpha untouched, 1 = alpha multiplied by the fresnel term (only silhouettes remain).");
		}

		ImGui::SeparatorText("Outline (inverted hull)");
		ImGui::DragFloat("Outline Width (m, 0 = off)", &P.fOutlineWidth, 0.001f, 0.f, 0.5f, "%.3f");

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Front-culled copy pushed along the normals, stencil-tested against the body so it only shows at the silhouette. Follows the Dissolve texture.");
		}

		ImGui::ColorEdit4("Outline Color", &P.vOutlineColor.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
	}

	ImGui::SeparatorText("Bloom / Distortion");
	ImGui::BeginDisabled(!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::EMISSIVE));
	ImGui::DragFloat("Bloom Intensity", &P.fBloomIntensity, 0.05f, 0.f, 32.f);
	ImGui::EndDisabled();

	if (document.eType != EFFECT_V2_TYPE::SCREEN_POST && P.eBlend != CEffectV2Object::BLEND_MODE::MULTIPLY)
	{
		ImGui::SliderFloat("Scene Bloom", &P.fSceneBloomScale, 0.f, 1.f);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Bloom contribution of this surface. Does not change its visible color or other effects.");
		}
	}

	if (!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::EMISSIVE))
	{
		ImGui::TextDisabled("Bind an Emissive texture to use Bloom Intensity.");
	}

	ImGui::BeginDisabled(!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::NOISE));
	ImGui::DragFloat("Distortion Intensity", &P.fDistortionIntensity, 0.001f, 0.f, 0.1f, "%.3f");
	ImGui::DragFloat("Noise Strength", &P.fNoiseStrength, 0.005f, 0.f, 2.f);
	ImGui::DragFloat("Noise Scale", &P.fNoiseScale, 0.01f, 0.01f, 64.f);
	ImGui::DragFloat2("Noise Pan (uv/s)", &P.vNoisePan.x, 0.01f, -10.f, 10.f);
	ImGui::EndDisabled();

	if (!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::NOISE))
	{
		ImGui::TextDisabled("Bind a Noise texture to use Distortion and Noise.");
	}

	ImGui::SeparatorText("UV");
	ImGui::DragFloat2("UV Start", &P.vUVStart.x, 0.01f, -10.f, 10.f);
	ImGui::DragFloat2("UV Speed (uv/s)", &P.vUVSpeed.x, 0.01f, -10.f, 10.f);
	ImGui::DragFloat2("UV TileCount", &P.vUVTileCount.x, 0.01f, 0.01f, 64.f);

	ImGui::SeparatorText("Dissolve");
	ImGui::BeginDisabled(!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::DISSOLVE));
	ImGui::SliderFloat("Dissolve In End (life 0-1, 0 = off)", &P.fDissolveInEnd, 0.f, 1.f);
	ImGui::SliderFloat("Dissolve Start (life 0-1)", &P.fDissolveStart, 0.f, 1.f);
	ImGui::SliderFloat("Dissolve Softness", &P.fDissolveSoftness, 0.f, 0.5f);
	ImGui::Checkbox("Dissolve UV Warp", &P.bDissolveWarp);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Applies the Noise warp to the dissolve edge too, so the erosion boundary wobbles instead of tracing the mask exactly. Needs a Noise texture and Noise Strength.");
	}

	ImGui::EndDisabled();
	ImGui::BeginDisabled(!Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::MASK));
	ImGui::Checkbox("Mask UV Warp", &P.bMaskWarp);

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Applies the Noise warp to the Mask sample. Needs a Noise texture and Noise Strength.");
	}

	ImGui::EndDisabled();

	if (Has_Texture(document, CEffectV2Object::TEXTURE_INPUT::DISSOLVE))
	{
		ImGui::TextDisabled("Dissolve amount now %.2f", (pPreview ? pPreview->Dissolve_Amount() : 0.f));

		if (P.fLifetime <= 0.f)
		{
			ImGui::TextDisabled("Lifetime is infinite, so Dissolve stays at 0.");
		}
		else if (0.f < P.fDissolveInEnd && P.fDissolveStart < P.fDissolveInEnd)
		{
			ImGui::TextDisabled("Dissolve Start clamped to %.2f so the reveal finishes first.", P.fDissolveInEnd);
		}
	}
	else
	{
		ImGui::TextDisabled("Bind a Dissolve texture to use Dissolve In End and Start.");
	}

	if (pPreview && CEffectV2Object::SHAPE::MESH == eShape && 0u < pPreview->Part_Count())
	{
		ImGui::SeparatorText("Parts");
		ImGui::TextDisabled(
			"Base slot now: %s",
			Current_Bindings()[static_cast<size_t>(RESOURCE_SLOT::BASE)].empty()
				? "(none)"
				: std::filesystem::path(Current_Bindings()[static_cast<size_t>(RESOURCE_SLOT::BASE)])
					  .filename()
					  .string()
					  .c_str());

		for (uint32_t iPart = 0u; iPart < pPreview->Part_Count(); ++iPart)
		{
			ImGui::PushID(static_cast<int32_t>(iPart));
			ImGui::Checkbox("##Visible", &pPreview->Part_Visible(iPart));

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Visible");
			}

			ImGui::SameLine();

			const string& strOverride = pPreview->Part_BaseAssetId(iPart);
			ImGui::Text("#%u %s", iPart, pPreview->Part_Name(iPart).c_str());
			ImGui::SameLine();
			ImGui::TextDisabled(
				"%s",
				strOverride.empty() ? "(shared Base)" : std::filesystem::path(strOverride).filename().string().c_str());
			ImGui::SameLine();
			ImGui::BeginDisabled(Current_Bindings()[static_cast<size_t>(RESOURCE_SLOT::BASE)].empty());

			if (ImGui::SmallButton("<- Base slot"))
			{
				if (FAILED(pPreview->Set_PartBase(iPart, Current_Bindings()[static_cast<size_t>(RESOURCE_SLOT::BASE)])))
				{
					m_strPreviewStatus = "Part texture load failed.";
				}
			}

			ImGui::EndDisabled();

			if (!strOverride.empty())
			{
				ImGui::SameLine();

				if (ImGui::SmallButton("Clear"))
				{
					pPreview->Set_PartBase(iPart, string());
				}
			}

			ImGui::PopID();
		}
	}

	ImGui::SeparatorText("Render Pass / Blend");
	int32_t iBlend = static_cast<int32_t>(P.eBlend);

	if (ImGui::BeginCombo(
			"Render Pass",
			iBlend == 0   ? "Alpha"
			: iBlend == 1 ? "Additive"
			: iBlend == 2 ? "Opaque"
						  : "Multiply"))
	{
		constexpr const char* labels[] = {"Alpha", "Additive", "Opaque", "Multiply"};

		for (int index = 0; index < 4; ++index)
		{
			if (eShape == CEffectV2Object::SHAPE::DECAL && index == 2)
			{
				continue;
			}

			if (ImGui::Selectable(labels[index], index == iBlend))
			{
				P.eBlend = static_cast<CEffectV2Object::BLEND_MODE>(index);

				if (P.eBlend == CEffectV2Object::BLEND_MODE::MULTIPLY)
				{
					P.fSceneBloomScale = 1.f;
				}
			}
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(CEffectV2Object::BLEND_MODE::SOLID == P.eBlend || CEffectV2Object::SHAPE::DECAL == eShape);
	ImGui::Checkbox("Depth Test", &P.bDepthTest);
	ImGui::EndDisabled();

	if (CEffectV2Object::SHAPE::DECAL == eShape)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("(decal: Alpha/Additive/Multiply, no depth test)");
	}

	if (CEffectV2Object::SHAPE::SPRITE == eShape)
	{
		ImGui::SameLine();
		ImGui::Checkbox("Billboard", &P.bBillboard);
	}

	ImGui::BeginDisabled(CEffectV2Object::SHAPE::DECAL == eShape);
	ImGui::DragFloat("Soft Fade (world units, 0 = off)", &P.fSoftFadeDistance, 0.01f, 0.f, 10.f, "%.2f");
	ImGui::EndDisabled();

	if (CEffectV2Object::SHAPE::DECAL == eShape)
	{
		ImGui::TextDisabled("Decals fade through Decal Projection > Edge Fade instead.");
	}
	else if (0.f < P.fSoftFadeDistance && !P.bDepthTest)
	{
		ImGui::TextDisabled(
			"Depth Test is off, but Soft Fade still reads scene depth: "
			"this effect now dims behind geometry.");
	}

	ImGui::SeparatorText("Playback");
	ImGui::DragFloat("Lifetime (s, 0 = infinite)", &P.fLifetime, 0.05f, 0.f, 600.f);
	ImGui::Checkbox("Loop", &P.bLoop);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(120.f);
	ImGui::DragFloat("Play Rate", &P.fPlayRate, 0.01f, 0.f, 16.f);

	if ((pPreview && pPreview->Is_Finished()))
	{
		ImGui::TextDisabled("Finished (lifetime reached). Restart to replay.");
	}
}

// 화면의 “Restart” 항목의 입력 분기에서 Restart를 호출해 편집 명령을 적용한다.
void CEffect_Tool_V2::Render_TuningPanel()
{
	if (!m_bTuningWindowOpen)
	{
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(420.f, 720.f), ImGuiCond_FirstUseEver);

	if (ImGui::Begin("Effect Tuning v2", &m_bTuningWindowOpen))
	{
		Claim_AuthoringInteraction();

		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto preview = m_pPreview.lock())
		{
			EFFECT_V2_DOCUMENT document;
			document.eType = m_ePreviewType;
			document.Desc = preview->Creation_Desc();
			document.Desc.Params = preview->Params();

			// 판단 1-1. ‘Restart’에 선택 입력이 들어온 프레임에만 preview->Restart을 호출한다.
			if (ImGui::Button("Restart"))
			{
				preview->Restart();
			}

			ImGui::SameLine();
			bool_t bVisible = !preview->Is_Hidden();

			if (ImGui::Checkbox("Visible", &bVisible))
			{
				preview->Set_Hidden(!bVisible);
			}

			ImGui::SameLine();

			if (ImGui::Button("Bring To Camera"))
			{
				CGameInstance& GameInstance = CGameInstance::Get();

				const float4_t* pCameraPosition = GameInstance.Get_CamPosition();
				const float4x4_t* pCameraWorld = GameInstance.Get_InverseTransform(D3DTS::VIEW);

				m_ePivotMode = PIVOT_MODE::WORLD;

				if (nullptr != pCameraPosition && nullptr != pCameraWorld)
				{
					const vector_t Look = XMVector3Normalize(XMLoadFloat4x4(pCameraWorld).r[2]);

					XMStoreFloat4x4(
						&preview->PivotWorld(),
						XMMatrixTranslationFromVector(XMLoadFloat4(pCameraPosition) + Look * 3.f));
				}
			}

			if (CEffectV2Object::SHAPE::PARTICLE == preview->Shape())
			{
				ImGui::SameLine();
				ImGui::TextDisabled("| %u particles", preview->Particle_Count());
			}
			else if (CEffectV2Object::SHAPE::TRAIL == preview->Shape())
			{
				ImGui::SameLine();
				ImGui::TextDisabled("| %u points", preview->Trail_PointCount());
			}

			Render_DraftDetail(document, preview);
			preview->Params() = document.Desc.Params;
		}
		else
		{
			ImGui::TextDisabled("Use Effect Tool V2 to edit the CPU document without playback.");

			if (m_PreservedNativeDraft && ImGui::Button("Resume preserved native draft"))
			{
				(void)Restore_NativeDraft();
			}
		}
	}

	ImGui::End();
}

// 호출 위치 · CEffect_Tool_V2::Render_SlotCards
// m_eType를 인덱스로 사용해 m_SlotBindings의 해당 항목을 반환한다.
CEffect_Tool_V2::SLOT_BINDINGS& CEffect_Tool_V2::Current_Bindings()
{
	return m_SlotBindings[static_cast<size_t>(m_eType)];
}

// 호출 위치 · CEffect_Tool_V2::Render_ResourceBrowser
// 현재 이펙트 종류의 바인딩 목록에서 선택한 슬롯 순번에 연결된 에셋 ID를 반환한다.
string& CEffect_Tool_V2::Current_SlotAssetId()
{
	return Current_Bindings()[static_cast<size_t>(m_eSelectedSlot)];
}

// 입력 resource를 m_pAuthoringSequencer->Consume_WorldMotionRequest에 전달한다.
bool CEffect_Tool_V2::Consume_WorldMotionRequest(COMPOSITION_ANIMATION_RESOURCE& resource)
{
	return m_pAuthoringSequencer && m_pAuthoringSequencer->Consume_WorldMotionRequest(resource);
}

// 호출 위치 · CEffect_Tool_V2::Render
// RESOURCE_SLOT::MESH 값이 eSlot와 다른 경우 true를 반환한다.
bool_t CEffect_Tool_V2::Slot_VisibleForType(const RESOURCE_SLOT eSlot) const
{
	if (EFFECT_TYPE::SCREEN_POST == m_eType)
	{
		return RESOURCE_SLOT::BASE == eSlot;
	}

	if (RESOURCE_SLOT::MESH != eSlot)
	{
		return true;
	}

	return EFFECT_TYPE::MESH == m_eType || EFFECT_TYPE::PARTICLE == m_eType;
}

// 호출 위치 · CEffect_Tool_V2::Rebuild_VisibleResources
// RESOURCE_SLOT::MESH 값이 eSlot와 같은 경우 RESOURCE_KIND::MODEL를 선택하고 그 밖에는 RESOURCE_KIND::TEXTURE를 반환한다.
Client::CEffect_Tool_V2::RESOURCE_KIND CEffect_Tool_V2::Slot_Kind(const RESOURCE_SLOT eSlot)
{
	return RESOURCE_SLOT::MESH == eSlot ? RESOURCE_KIND::MODEL : RESOURCE_KIND::TEXTURE;
}

// 호출 위치 · CEffect_Tool_V2::Render_TypeSelector
// eType의 EFFECT_TYPE::MESH 분기는 "Mesh"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
const char* CEffect_Tool_V2::Type_Label(const EFFECT_TYPE eType)
{
	// 판단 1. eType의 각 값에 대응하는 문자열을 여기서 선택한다. EFFECT_TYPE::MESH에는 "Mesh"이 대응한다.
	switch (eType)
	{
	case EFFECT_TYPE::MESH:
		return "Mesh";
	case EFFECT_TYPE::TEXTURE:
		return "Texture";
	case EFFECT_TYPE::PARTICLE:
		return "Particle";
	case EFFECT_TYPE::DECAL:
		return "Decal";
	case EFFECT_TYPE::TRAIL:
		return "Trail";
	case EFFECT_TYPE::SCREEN_POST:
		return "Screen Post";
	default:
		return "Unknown";
	}
}

// 호출 위치 · CEffect_Tool_V2::Advance_ResourceScan
// eSlot의 RESOURCE_SLOT::MESH 분기는 "Mesh"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
const char* CEffect_Tool_V2::Slot_Label(const RESOURCE_SLOT eSlot)
{
	// 판단 1. eSlot의 각 값에 대응하는 문자열을 여기서 선택한다. RESOURCE_SLOT::MESH에는 "Mesh"이 대응한다.
	switch (eSlot)
	{
	case RESOURCE_SLOT::MESH:
		return "Mesh";
	case RESOURCE_SLOT::BASE:
		return "Base";
	case RESOURCE_SLOT::NOISE:
		return "Noise";
	case RESOURCE_SLOT::MASK:
		return "Mask";
	case RESOURCE_SLOT::EMISSIVE:
		return "Emissive";
	case RESOURCE_SLOT::DISSOLVE:
		return "Dissolve";
	default:
		return "Unknown";
	}
}

// 호출 위치 · CEffect_Tool_V2::Render_SlotCards
// eSlot의 RESOURCE_SLOT::BASE 분기는 "Base: RGB color, A opacity."로 대응한다. 별도 분기가 없는 값은 ""를 반환한다.
const char* CEffect_Tool_V2::Slot_Description(const RESOURCE_SLOT eSlot)
{
	// 판단 1. eSlot의 각 값에 대응하는 문자열을 여기서 선택한다. RESOURCE_SLOT::BASE에는 "Base: RGB color, A opacity."이 대응한다.
	switch (eSlot)
	{
	case RESOURCE_SLOT::MESH:
		return "Mesh: one WModel carrier shape. On a Particle it turns every particle into an instanced static mesh.";
	case RESOURCE_SLOT::BASE:
		return "Base: RGB color, A opacity.";
	case RESOURCE_SLOT::NOISE:
		return "Noise: UV distortion source.";
	case RESOURCE_SLOT::MASK:
		return "Mask: R channel multiplies opacity.";
	case RESOURCE_SLOT::EMISSIVE:
		return "Emissive: RGB added as glow.";
	case RESOURCE_SLOT::DISSOLVE:
		return "Dissolve: R channel threshold over lifetime.";
	default:
		return "";
	}
}

NS_END
