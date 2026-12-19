#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "imgui.h"
#include "Effect_VisualProgramCorpus.h"
#include "../../Effect_Tool_Internal.h"
#include "Effect_DimensionMasterQMaterial.h"
#include "ActorCatalog.h"
#include "Loading_CharacterSkillBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_DirectAuthoredSourceIndex.h"
#include "EffectResourceCatalog.h"
#include "ValtanPatternEffectCueDocument.h"
#include "Effect_RuntimeAuthority.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Transform.h"
#include "EffectAuthoringSequencer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// Resources 패널과 시퀀서가 저장 ID로 미리보기를 요청한다. 로드가 필요한 통합 문서는 승인된 뒤 재생하고, 나머지는 이펙트 시간축으로 보낸다.
bool CEffect_Tool::Preview_EffectResource(
	const EFFECT_RESOURCE_KEY& key, string& status, const uint32_t savedDurationMs)
{
	if (!key.Is_Valid() || !m_Sequencer.pSequencer)
	{
		status = "Effect preview requires a valid saved resource and its authoring workspace.";
		return false;
	}

	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
		(key.strStableId.starts_with("effect.kouku.") || key.strStableId.starts_with("effect.valtan.") ||
		 key.strStableId.starts_with("effect.maharaka.")))
	{
		const bool active = m_ActiveDocument && m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
							m_ActiveDocument->strEffectAssetId == key.strStableId;

		if (active || Open_AuthoringResource(key))
		{
			const bool played = Try_PlayActiveUnifiedEffect();
			status = m_Preview.strStatus;
			return played;
		}

		if (m_PendingDocumentLoad && m_PendingDocumentLoad->strSelectionId == key.strStableId)
		{
			m_PendingDocumentLoad->strElementSelectionId.clear();
			m_PendingDocumentLoad->strModelCueSelectionId.clear();
			m_PendingDocumentLoad->bPlayCompleteAfterLoad = true;
		}

		status = m_strDocumentStatus;
		return false;
	}

	const uint32_t duration = m_ActiveDocument && key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
									  m_ActiveDocument->strEffectAssetId == key.strStableId
								  ? static_cast<uint32_t>((std::max)(0.001f, m_Preview.fDurationSeconds) * 1000.f)
								  : (savedDurationMs ? savedDurationMs : 3000u);
	const bool played = m_Sequencer.pSequencer->Preview(key, duration);
	status = m_Sequencer.pSequencer->Status();

	if (played)
	{
		Release_WorldPreview(true);
	}

	return played;
}

// 문서 로드와 Valtan owner 후처리가 공유한다. 저장 sequence가 없거나 해석에 실패해도
// 이전 직업 행을 남기지 않고 선택 Effect의 기본 행을 만든다. 실제 편집은 preflight에서 보호된다.
// 직접 호출 · CEffect_Tool::Execute_PendingDocumentLoad(Effect_Tool_DocumentIo.cpp)
bool CEffect_Tool::Refresh_OpenEffectTimeline(
	const bool refreshPreparedTarget, const vector<VALTAN_CLIP_OCCURRENCE_VIEW>* valtanClips)
{
	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument || !m_Sequencer.pSequencer || Has_ClassMovieContext())
	{
		return true;
	}

	const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId};

	if (!m_Sequencer.pSequencer->Can_OpenEffectTimeline(key))
	{
		m_strDocumentStatus = m_Sequencer.pSequencer->Status();
		return false;
	}

	if (m_Sequencer.pSequencer->Has_RecoveryTimeline(key) &&
		((!refreshPreparedTarget && !m_Sequencer.pSequencer->Has_EffectTimelineSourceError()) ||
		 m_Sequencer.pSequencer->Has_RecoveryTimeline(key, true) || m_Sequencer.pSequencer->Has_EffectTimelineEdits()))
	{
		return true;
	}

	bool saved = false;

	if (!refreshPreparedTarget && m_Sequencer.pSequencer->Open_RecoveryTimeline(key, &saved))
	{
		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		return true;
	}

	string warning = !refreshPreparedTarget ? m_Sequencer.pSequencer->Status() : string{};
	const bool hasExactValtanClips = valtanClips && !valtanClips->empty();
	const bool hasSourceTarget =
		hasExactValtanClips || Is_SceneAnchoredEffectAssetId(key.strStableId) ||
		Is_SequencerRecoveryEffectAssetId(key.strStableId) ||
		(m_ValtanProductPreview && m_ValtanProductPreview->Cue.strEffectAssetId == key.strStableId) ||
		m_ValtanFullRestoreSourceClips.contains(key.strStableId) ||
		(ranges::find(
			 m_UnifiedCandidateBindings,
			 key.strStableId,
			 &UNIFIED_EFFECT_CANDIDATE_BINDING::strEffectAssetId) != m_UnifiedCandidateBindings.end());
	bool prepared = false;

	if (warning.empty() && hasSourceTarget)
	{
		prepared = hasExactValtanClips ? m_Sequencer.pSequencer->Select_ValtanEffect(key.strStableId, *valtanClips)
									   : Prepare_RecoveryPreviewTarget();

		if (!prepared)
		{
			warning = hasExactValtanClips || m_Preview.strStatus.empty() ? m_Sequencer.pSequencer->Status()
																		 : m_Preview.strStatus;
		}
	}

	const auto duration = static_cast<uint32_t>(
		(std::clamp)(std::ceil((std::max)(.001f, m_Preview.fDurationSeconds) * 1000.f), 1.f, 600000.f));

	if (!m_Sequencer.pSequencer->Initialize_EffectTimeline(key, duration, prepared))
	{
		warning = m_Sequencer.pSequencer->Status();

		// 판단 2. metadata 준비 실패의 잔여 target을 쓰지 않는 기본 Effect 행은 항상 표시할 수 있다.
		if (!m_Sequencer.pSequencer->Initialize_EffectTimeline(key, duration, false))
		{
			m_strDocumentStatus = m_Sequencer.pSequencer->Status();
			return false;
		}
	}

	const bool valtanCue =
		prepared && m_ValtanProductPreview && m_ValtanProductPreview->Cue.strEffectAssetId == key.strStableId;
	const bool valtanWorld = key.strStableId.starts_with("effect.valtan.") && m_iValtanWorldOwnerStageDurationMs != 0u;

	if (valtanCue || valtanWorld)
	{
		float sourceSeconds = .001f;

		for (const auto& element : m_ActiveDocument->Elements)
		{
			if (element.bVisible)
			{
				sourceSeconds = (std::max)(sourceSeconds, Element_PreviewEndSeconds(element));
			}
		}

		for (const auto& model : m_ActiveDocument->ModelCues)
		{
			if (model.bVisible)
			{
				sourceSeconds = (std::max)(sourceSeconds, Effect_ModelCueEndSeconds(model));
			}
		}

		const auto sourceMs = static_cast<uint32_t>((std::clamp)(std::ceil(sourceSeconds * 1000.f), 1.f, 600000.f));
		bool mapped = false;

		if (valtanCue)
		{
			const auto& owner = *m_ValtanProductPreview;
			mapped = m_Sequencer.pSequencer->Set_ValtanEffectTimelineOccurrence(
				key,
				owner.Cue,
				owner.Clip,
				owner.iOwningClipTimelineOffsetMs,
				owner.iOwningStageTimelineOffsetMs,
				sourceMs);
		}
		else
		{
			mapped = m_Sequencer.pSequencer->Set_WorldEffectTimelineOccurrence(
				key,
				m_iValtanReferenceEffectStartMs,
				sourceMs,
				m_PreviewWorldRoot);
		}

		if (!mapped)
		{
			warning = m_Sequencer.pSequencer->Status();
		}
	}

	m_Sequencer.pSequencer->Set_EffectTimelineSourceError(key, warning);
	m_Preview.strStatus = m_Sequencer.pSequencer->Status();

	if (!warning.empty())
	{
		m_Preview.strStatus += " Source unavailable: " + warning;
	}

	return true;
}

// 화면의 “Play” 항목의 입력 분기에서 Try_PlaySavedUnifiedEffect를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_RecoveryEffectForProduct(const string& strProductEffectId)
{
	const string_view suffix = strProductEffectId.ends_with(".unified") ? ".unified" : ".restore";

	if (!strProductEffectId.ends_with(suffix))
	{
		return;
	}

	const string stem = strProductEffectId.substr(0, strProductEffectId.size() - suffix.size());

	// Snapshot IDs because Play/Open Editor may refresh the binding/cache vectors.
	const array<string, 3> recoveryIds = {stem + ".restore", stem + ".full.restore", stem + ".tuning.restore"};
	bool headingShown = false;

	for (const string& recoveryId : recoveryIds)
	{
		if (recoveryId == strProductEffectId)
		{
			continue;
		}

		const auto binding =
			ranges::find(m_UnifiedCandidateBindings, recoveryId, &UNIFIED_EFFECT_CANDIDATE_BINDING::strEffectAssetId);

		// 판단 1. m_UnifiedCandidateBindings의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (binding == m_UnifiedCandidateBindings.end())
		{
			continue;
		}

		auto cache = m_UnifiedCandidateCaches.find(recoveryId);

		if (cache == m_UnifiedCandidateCaches.end())
		{
			continue;
		}

		const UNIFIED_EFFECT_CANDIDATE_BINDING selectedBinding = *binding;

		if (!headingShown)
		{
			ImGui::SeparatorText("Recovery Effect");
			ImGui::TextDisabled("Independent preview. The Product skill still uses its current Effect.");
			headingShown = true;
		}

		const string name = cache->second.bValid && !cache->second.Document.strDisplayName.empty()
								? cache->second.Document.strDisplayName
								: recoveryId;

		ImGui::PushID(recoveryId.c_str());
		ImGui::TextUnformatted(name.c_str());

		// Listing sibling recoveries must not decode every full composition.
		// Each command keeps its existing exact-file validation and failure path.
		// 판단 2. ‘Play’에 선택 입력이 들어온 프레임에만 Try_PlaySavedUnifiedEffect을 호출한다.
		if (ImGui::SmallButton("Play"))
		{
			(void)Try_PlaySavedUnifiedEffect(selectedBinding);
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Open Editor"))
		{
			(void)Try_LoadDocument(recoveryId);
		}

		cache = m_UnifiedCandidateCaches.find(recoveryId);

		if (cache != m_UnifiedCandidateCaches.end())
		{
			ImGui::SameLine();

			if (ImGui::SmallButton(cache->second.bObserved ? "Refresh Elements" : "Show Elements"))
			{
				(void)Refresh_UnifiedEffectCache(cache->second, selectedBinding.Path, recoveryId);
			}

			if (cache->second.bValid)
			{
				Render_UnifiedEffectTree(cache->second, name);
			}
			else if (cache->second.bObserved)
			{
				ImGui::TextWrapped(
					"Recovery unavailable (%s): %s",
					recoveryId.c_str(),
					cache->second.strStatus.c_str());
			}
		}

		ImGui::PopID();
	}
}

bool_t CEffect_Tool::Refresh_UnifiedEffectCache(
	UNIFIED_EFFECT_CACHE& Cache, const std::filesystem::path& Path, const string& strExpectedEffectAssetId)
{
	error_code FileError;
	const bool_t bExists = !Path.empty() && std::filesystem::exists(Path, FileError);

	if (FileError)
	{
		Cache.Path = Path;
		Cache.bObserved = true;
		Cache.bExists = true;
		Cache.bValid = false;
		Cache.bDrawable = false;
		Cache.bPreviewReady = false;
		Cache.Document = {};
		Cache.strDrawableError.clear();
		Cache.strPreviewReadinessError.clear();
		Cache.strStatus = "Unified Effect path could not be inspected: " + FileError.message();
		return false;
	}

	if (!bExists)
	{
		if (!Cache.bObserved || Cache.Path != Path || Cache.bExists)
		{
			Cache = {};
			Cache.Path = Path;
			Cache.bObserved = true;
			Cache.strStatus = "Unified Effect has not been created yet.";
		}

		return false;
	}

	const bool_t bRegular = std::filesystem::is_regular_file(Path, FileError);

	if (FileError || !bRegular)
	{
		Cache.Path = Path;
		Cache.bObserved = true;
		Cache.bExists = true;
		Cache.bValid = false;
		Cache.bDrawable = false;
		Cache.bPreviewReady = false;
		Cache.Document = {};
		Cache.strDrawableError.clear();
		Cache.strPreviewReadinessError.clear();
		Cache.strStatus = FileError ? ("Unified Effect path could not be inspected: " + FileError.message())
									: "Unified Effect path exists but is not a regular file; overwrite is blocked.";
		return false;
	}

	const std::filesystem::file_time_type LastWriteTime = std::filesystem::last_write_time(Path, FileError);

	if (FileError)
	{
		Cache.Path = Path;
		Cache.bObserved = true;
		Cache.bExists = true;
		Cache.bValid = false;
		Cache.bDrawable = false;
		Cache.bPreviewReady = false;
		Cache.Document = {};
		Cache.strDrawableError.clear();
		Cache.strPreviewReadinessError.clear();
		Cache.strStatus = "Unified Effect timestamp could not be read: " + FileError.message();
		return false;
	}

	const uint64_t iFileSize = static_cast<uint64_t>(std::filesystem::file_size(Path, FileError));

	if (FileError)
	{
		Cache.Path = Path;
		Cache.bObserved = true;
		Cache.bExists = true;
		Cache.bValid = false;
		Cache.bDrawable = false;
		Cache.bPreviewReady = false;
		Cache.Document = {};
		Cache.strDrawableError.clear();
		Cache.strPreviewReadinessError.clear();
		Cache.strStatus = "Unified Effect size could not be read: " + FileError.message();
		return false;
	}

	if (Cache.bObserved && Cache.bExists && Cache.Path == Path && Cache.LastWriteTime == LastWriteTime &&
		Cache.iFileSize == iFileSize)
	{
		return Cache.bValid;
	}

	UNIFIED_EFFECT_CACHE Staged;
	Staged.Path = Path;
	Staged.LastWriteTime = LastWriteTime;
	Staged.iFileSize = iFileSize;
	Staged.bObserved = true;
	Staged.bExists = true;
	string Error;

	if (!CEffectDocumentCodec::Load(Path, Staged.Document, Error))
	{
		Staged.strStatus = "Unified Effect could not be parsed: " + Error;
		Cache = std::move(Staged);
		return false;
	}

	if (Staged.Document.strEffectAssetId != strExpectedEffectAssetId)
	{
		Staged.strStatus = "Unified Effect ID mismatch; expected '" + strExpectedEffectAssetId + "', found '" +
						   Staged.Document.strEffectAssetId + "'. Overwrite is blocked.";
		Staged.Document = {};
		Staged.bDrawable = false;
		Staged.strDrawableError.clear();
		Cache = std::move(Staged);
		return false;
	}

	if (!CEffectDocumentCodec::Validate_Drawable(Staged.Document, Error))
	{
		Staged.bValid = true;
		Staged.bDrawable = false;
		Staged.bPreviewReady = false;
		Staged.strDrawableError = Error;
		Staged.strPreviewReadinessError = Error;
		Staged.strStatus = "Saved authoring parent is structurally valid but not drawable yet: " + Error;
		Cache = std::move(Staged);
		return true;
	}

	Staged.bValid = true;
	Staged.bDrawable = true;
	Staged.strDrawableError.clear();
	Staged.bPreviewReady = Validate_UnifiedEffectPreviewReadiness(Staged.Document, Staged.strPreviewReadinessError);
	Staged.strStatus = Staged.bPreviewReady
						   ? "Document validation passed; individual Element Solo eligibility is shown on its row."
						   : ("Editable Skill Effect is not ready for preview: " + Staged.strPreviewReadinessError);
	Cache = std::move(Staged);

	return true;
}

bool CEffect_Tool::Compare_AssetOrder(const EFFECT_DATA_FILE_ENTRY& Left, const EFFECT_DATA_FILE_ENTRY& Right)
{
	return std::tie(Left.strDomainId, Left.eSource, Left.strAssetId) <
		   std::tie(Right.strDomainId, Right.eSource, Right.strAssetId);
}

// m_bCatalogMetadataViewInitialized 조건이 켜진 경우 이 단계에서 반환한다. StagedDataFiles의 내용을 m_DataFilesWindow.Files로 이동해 보관한다. Select_AuthoringDomain에 m_DataFilesWindow.Domains.front()를 인자로 전달한다.
void CEffect_Tool::Initialize_CatalogMetadataView()
{
	if (m_bCatalogMetadataViewInitialized)
	{
		return;
	}

	m_bCatalogMetadataViewInitialized = true;

	/* A typed deep-link can explicitly refresh the exact authored/Product
	   indexes before the first visible Render.  Keep that admitted result;
	   the lightweight bootstrap must never replace a user-requested refresh. */
	if (m_ResourceBrowser.bResourceCatalogRefreshAttempted || m_AllEffectsView.bAllEffectsRefreshAttempted ||
		m_DataFilesWindow.bRefreshAttempted)
	{
		return;
	}

	/* Seed a failure-preserving tree from the already admitted runtime catalog.
	   All Effects discovers authored metadata on its first visible open.
	   Open/Play alone decode one exact document. */
	vector<EFFECT_DATA_FILE_ENTRY> StagedDataFiles;
	set<string> StagedDomains;
	unordered_map<string, DIRECT_AUTHORED_EDITABLE_ENTRY> StagedEditableEntries;
	vector<EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY> StagedValtanSources;
	const vector<string> EffectAssetIds = CEffectCatalog::Get_EffectAssetIds();
	StagedDataFiles.reserve(EffectAssetIds.size());
	StagedEditableEntries.reserve(EffectAssetIds.size());
	StagedValtanSources.reserve(EffectAssetIds.size());

	// 판단 1. StagedDataFiles에 넣을 값은 EffectAssetIds의 각 항목에서 가져온다.
	for (const string& strEffectAssetId : EffectAssetIds)
	{
		const string strDomainId = EffectAsset_DomainId(strEffectAssetId);

		if (CEffectCatalog::Is_DirectAuthoredDocument(strEffectAssetId))
		{
			const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(strEffectAssetId);

			// 판단 1-1. 빈 경로로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
			if (Path.empty())
			{
				continue;
			}

			EFFECT_DATA_FILE_ENTRY Entry{strEffectAssetId, strDomainId, Path, EFFECT_DOCUMENT_SOURCE::AUTHORED};
			Entry.strDocumentParseStatus = "Catalog metadata only; Open Editor loads Details on demand.";
			StagedDataFiles.push_back(std::move(Entry));
			DIRECT_AUTHORED_EDITABLE_ENTRY Editable;
			Editable.Path = Path;
			Editable.strStatus = "Catalog metadata ready; exact identity is checked when Open or Play is pressed.";
			StagedEditableEntries.emplace(strEffectAssetId, std::move(Editable));

			if (strEffectAssetId.starts_with("effect.valtan."))
			{
				EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY Source;
				Source.strEffectAssetId = strEffectAssetId;
				Source.Path = Path;
				StagedValtanSources.push_back(std::move(Source));
			}

			StagedDomains.insert(strDomainId);
			continue;
		}

		if (nullptr != CEffectCatalog::Find_Assembly(strEffectAssetId))
		{
			StagedDataFiles.push_back(
				{strEffectAssetId + "::assembly", strDomainId, {}, EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY});
			StagedDomains.insert(strDomainId);
		}
	}

	for (const string& strComponentId : CEffectCatalog::Get_ComponentAssetIds())
	{
		const shared_ptr<const EFFECT_COMPONENT_DESC> Component = CEffectCatalog::Find_Component(strComponentId);

		// 판단 2. Component의 멤버 strSourceEffectAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == Component)
		{
			continue;
		}

		const string strDomainId = EffectAsset_DomainId(Component->strSourceEffectAssetId);
		StagedDataFiles.push_back({strComponentId, strDomainId, {}, EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT});
		StagedDomains.insert(strDomainId);
	}

	ranges::sort(StagedDataFiles, Compare_AssetOrder);
	ranges::sort(StagedValtanSources, {}, &EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY::strEffectAssetId);

	vector<EFFECT_SKILL_TREE_ENTRY> StagedSkills;
	vector<UNIFIED_EFFECT_CANDIDATE_BINDING> StagedBindings;
	unordered_map<string, UNIFIED_EFFECT_CACHE> StagedCaches;
	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	StagedSkills.reserve(Skills.size());
	StagedBindings.reserve(StagedDataFiles.size());
	StagedCaches.reserve(StagedDataFiles.size());

	for (const PLAYER_SKILL_DEFINITION& Skill : Skills)
	{
		EFFECT_SKILL_TREE_ENTRY Entry;
		Entry.Skill = Skill;
		StagedSkills.push_back(std::move(Entry));

		const char_t* const pDomainId = Resource_DomainId(Skill.eCharacterClass);

		if (nullptr == pDomainId)
		{
			continue;
		}

		const string strSkillEffectPrefix =
			"effect." + Lower_Ascii(pDomainId) + ".skill." + std::to_string(static_cast<uint32_t>(Skill.iSkillId));

		for (const EFFECT_DATA_FILE_ENTRY& DataFile : StagedDataFiles)
		{
			// 판단 3. 이번 순회가 찾는 자산 ID는 strSkillEffectPrefix다. DataFile.strAssetId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (EFFECT_DOCUMENT_SOURCE::AUTHORED != DataFile.eSource ||
				(DataFile.strAssetId != strSkillEffectPrefix &&
				 !DataFile.strAssetId.starts_with(strSkillEffectPrefix + ".")))
			{
				continue;
			}

			UNIFIED_EFFECT_CANDIDATE_BINDING Binding;
			Binding.eCharacterClass = Skill.eCharacterClass;
			Binding.iSkillId = Skill.iSkillId;
			Binding.strEffectAssetId = DataFile.strAssetId;
			Binding.Path = DataFile.Path;
			StagedBindings.push_back(std::move(Binding));
			UNIFIED_EFFECT_CACHE Cache;
			Cache.Path = DataFile.Path;
			StagedCaches.emplace(DataFile.strAssetId, std::move(Cache));
		}
	}

	m_DataFilesWindow.Files = std::move(StagedDataFiles);
	m_DataFilesWindow.Domains.assign(StagedDomains.begin(), StagedDomains.end());
	m_DirectAuthoredEditableEntries = std::move(StagedEditableEntries);
	m_UnifiedCandidateBindings = std::move(StagedBindings);
	m_UnifiedCandidateCaches = std::move(StagedCaches);
	m_ValtanExactAuthoredSources = std::move(StagedValtanSources);
	m_AllEffectsView.Skills = std::move(StagedSkills);

	if (m_DataFilesWindow.Domains.end() == std::find(
											   m_DataFilesWindow.Domains.begin(),
											   m_DataFilesWindow.Domains.end(),
											   m_DataFilesWindow.strSelectedDomainId) &&
		!m_DataFilesWindow.Domains.empty())
	{
		Select_AuthoringDomain(m_DataFilesWindow.Domains.front());
	}

	m_strDocumentStatus = "Catalog metadata ready: " + std::to_string(m_DataFilesWindow.Files.size()) +
						  " meaningful entries; document decode is deferred until Open or Play.";
	m_strDirectAuthoredEditableStatus =
		"Catalog metadata view is ready; stable authored paths are available on demand.";
	m_strUnifiedCandidateStatus = "Catalog stable IDs staged " + std::to_string(m_UnifiedCandidateBindings.size()) +
								  " saved Player Effects; no Effect document was decoded.";
}

// StagedEntries의 내용을 m_DirectAuthoredEditableEntries로 이동해 보관한다. CProjectDataRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
bool_t CEffect_Tool::Refresh_DirectAuthoredEditableIndex(const vector<EFFECT_DATA_FILE_ENTRY>& DataFiles)
{

	const std::filesystem::path CatalogPath =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json");
	const std::filesystem::path TestCatalogPath = CEffectDirectAuthoredSourceIndex::Resolve_TestCatalogPath();
	const std::filesystem::path AuthoredRoot =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"Authored");
	string SkillCatalogStatus;
	EFFECT_DIRECT_AUTHORED_OWNER_SET PlayerSkillOwners;
	string PlayerOwnerIsolationStatus;

	if (Ensure_PlayerSkillCatalog(SkillCatalogStatus))
	{
		for (const PLAYER_SKILL_DEFINITION& Skill : CPlayerSkillCatalog::Get_Skills())
		{
			PlayerSkillOwners.emplace(Skill.eCharacterClass, Skill.iSkillId);
		}
	}
	else
	{
		PlayerOwnerIsolationStatus =
			"Player Product joins were isolated while exact authored documents remained editor-eligible: " +
			SkillCatalogStatus;
	}

	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT BossCueDocument;
	string BossCueStatus;
	EFFECT_DIRECT_AUTHORED_BOSS_OWNER_MAP BossPatternOwners;
	unordered_map<string, size_t> StagedBossProductCueMappingCounts;
	EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER_MAP
	BossCombatObjectOwners;
	string BossOwnerIsolationStatus;

	if (CValtanPatternEffectCueDocument::Load_ReadOnlyProduct(BossCueDocument, BossCueStatus))
	{
		for (const VALTAN_PATTERN_EFFECT_CUE& Cue : BossCueDocument.Cues)
		{
			const EFFECT_DIRECT_AUTHORED_BOSS_OWNER Owner{
				BossCueDocument.strOwnerArchetypeId,
				Cue.strPatternId,
				Cue.strStageId,
				Cue.strActionId};

			BossPatternOwners.emplace(Cue.strEffectAssetId, Owner);
			++StagedBossProductCueMappingCounts[Cue.strEffectAssetId];

			if (!Cue.strV1EffectAssetId.empty())
			{
				BossPatternOwners.emplace(Cue.strV1EffectAssetId, Owner);
				++StagedBossProductCueMappingCounts[Cue.strV1EffectAssetId];
			}
		}

		const BOSS_ACTOR_ENTRY* pBossActor = CActorCatalog::Find_Boss(BossCueDocument.strOwnerArchetypeId);

		if (nullptr == pBossActor)
		{
			BossOwnerIsolationStatus = "Valtan combat-object saved rows were isolated: " + CActorCatalog::Get_Status();
		}
		else
		{
			for (const BOSS_COMBAT_OBJECT_VISUAL_ENTRY& Visual : pBossActor->combatObjectVisuals)
			{
				const EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER Owner{
					pBossActor->archetypeId,
					Visual.combatObjectArchetypeId,
					Visual.clientVisualId};

				BossCombatObjectOwners.emplace(Visual.effectAssetId, Owner);
				++StagedBossProductCueMappingCounts[Visual.effectAssetId];

				if (!Visual.armedEffectAssetId.empty())
				{
					BossCombatObjectOwners.emplace(Visual.armedEffectAssetId, Owner);
					++StagedBossProductCueMappingCounts[Visual.armedEffectAssetId];
				}

				if (!Visual.hitEffectAssetId.empty())
				{
					BossCombatObjectOwners.emplace(Visual.hitEffectAssetId, Owner);
					++StagedBossProductCueMappingCounts[Visual.hitEffectAssetId];
				}
			}
		}
	}
	else
	{
		BossOwnerIsolationStatus =
			"Valtan saved rows were isolated while Player saved rows remained available: " + BossCueStatus;
	}

	vector<EFFECT_DIRECT_AUTHORED_SCANNED_FILE> ScannedFiles;
	ScannedFiles.reserve(DataFiles.size());

	// 판단 1. ScannedFiles에 넣을 값은 DataFiles의 각 항목에서 가져온다.
	for (const EFFECT_DATA_FILE_ENTRY& DataFile : DataFiles)
	{
		if (EFFECT_DOCUMENT_SOURCE::AUTHORED == DataFile.eSource)
		{
			ScannedFiles.push_back({DataFile.strAssetId, DataFile.Path});
		}
	}

	EFFECT_DIRECT_AUTHORED_SOURCE_INDEX SourceIndex;
	string SourceIndexStatus;

	// 판단 2. StagedEntries.reserve도 SourceIndex를 사용하므로 먼저 Build의 결과를 확인한다. 이 경우에는
	// Preserve_AuthoredIndex(SourceIndexStatus)를 반환한다.
	if (!CEffectDirectAuthoredSourceIndex::Build(
			CatalogPath,
			TestCatalogPath,
			AuthoredRoot,
			ScannedFiles,
			PlayerSkillOwners,
			BossPatternOwners,
			BossCombatObjectOwners,
			SourceIndex,
			SourceIndexStatus))
	{
		return Preserve_AuthoredIndex(SourceIndexStatus);
	}

	unordered_map<string, DIRECT_AUTHORED_EDITABLE_ENTRY> StagedEntries;
	StagedEntries.reserve(SourceIndex.Entries.size());
	vector<UNIFIED_EFFECT_CANDIDATE_BINDING> StagedBindings;
	StagedBindings.reserve(SourceIndex.Entries.size());
	vector<EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY> StagedValtanExactAuthoredSources;
	StagedValtanExactAuthoredSources.reserve(SourceIndex.Entries.size());

	for (const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Source : SourceIndex.Entries)
	{
		DIRECT_AUTHORED_EDITABLE_ENTRY Staged;
		Staged.Path = Source.Path;
		Staged.bRegistryBoundTestOnly = Source.bRegistryBoundTestOnly;
		Staged.bTestSourceFreshnessValid = Source.bTestSourceFreshnessValid;
		Staged.strSourceEffectAssetId = Source.strSourceEffectAssetId;
		Staged.SourceDocumentPath = Source.SourceDocumentPath;
		Staged.strSourceDocumentRawSha256 = Source.strSourceDocumentRawSha256;
		Staged.LastWriteTime = Source.LastWriteTime;
		Staged.iFileSize = Source.iFileSize;

		const auto Existing = m_DirectAuthoredEditableEntries.find(Source.strEffectAssetId);

		if (Existing != m_DirectAuthoredEditableEntries.end() &&
			Existing->second.Path.lexically_normal() == Staged.Path.lexically_normal() &&
			Existing->second.bRegistryBoundTestOnly == Staged.bRegistryBoundTestOnly &&
			Existing->second.bTestSourceFreshnessValid == Staged.bTestSourceFreshnessValid &&
			Existing->second.strSourceEffectAssetId == Staged.strSourceEffectAssetId &&
			Existing->second.SourceDocumentPath.lexically_normal() == Staged.SourceDocumentPath.lexically_normal() &&
			Existing->second.strSourceDocumentRawSha256 == Staged.strSourceDocumentRawSha256 &&
			Existing->second.LastWriteTime == Staged.LastWriteTime && Existing->second.iFileSize == Staged.iFileSize)
		{
			Staged = Existing->second;
		}

		StagedEntries.emplace(Source.strEffectAssetId, std::move(Staged));

		const bool_t bValtanOwner =
			((EFFECT_DIRECT_AUTHORED_OWNER_KIND::BOSS_PATTERN == Source.eOwnerKind ||
			  EFFECT_DIRECT_AUTHORED_OWNER_KIND::BOSS_COMBAT_OBJECT == Source.eOwnerKind) &&
			 "BOSS_VALTAN" == Source.strOwnerArchetypeId);

		if (bValtanOwner || Source.strEffectAssetId.starts_with("effect.valtan."))
		{
			StagedValtanExactAuthoredSources.push_back(Source);
		}

		/* A syntactically stable player source identity is sufficient to keep the
		   document discoverable in the editor. PlayerSkills admission is a
		   separate Product Play join and must not turn an exact source into
		   Saved 0. */
		if (LostArk::Shared::CHARACTER_CLASS_ID::END != Source.eCharacterClass &&
			LostArk::Shared::INVALID_SKILL_ID != Source.iSkillId)
		{
			UNIFIED_EFFECT_CANDIDATE_BINDING Binding;
			Binding.eCharacterClass = Source.eCharacterClass;
			Binding.iSkillId = Source.iSkillId;
			Binding.strEffectAssetId = Source.strEffectAssetId;
			Binding.Path = Source.Path;
			Binding.bProductOwnerJoined = EFFECT_DIRECT_AUTHORED_OWNER_KIND::PLAYER_SKILL == Source.eOwnerKind;
			StagedBindings.push_back(std::move(Binding));
		}
	}

	ranges::sort(StagedValtanExactAuthoredSources, {}, &EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY::strEffectAssetId);
	unordered_map<string, UNIFIED_EFFECT_CACHE> StagedCaches;
	StagedCaches.reserve(StagedBindings.size());

	for (const UNIFIED_EFFECT_CANDIDATE_BINDING& Binding : StagedBindings)
	{
		const auto Existing = m_UnifiedCandidateCaches.find(Binding.strEffectAssetId);

		if (Existing != m_UnifiedCandidateCaches.end() &&
			Existing->second.Path.lexically_normal() == Binding.Path.lexically_normal())
		{
			StagedCaches.emplace(Binding.strEffectAssetId, std::move(Existing->second));
		}
		else
		{
			UNIFIED_EFFECT_CACHE Cache;
			Cache.Path = Binding.Path;
			StagedCaches.emplace(Binding.strEffectAssetId, std::move(Cache));
		}
	}

	m_DirectAuthoredEditableEntries = std::move(StagedEntries);
	m_UnifiedCandidateBindings = std::move(StagedBindings);
	m_UnifiedCandidateCaches = std::move(StagedCaches);
	m_ValtanExactAuthoredSources = std::move(StagedValtanExactAuthoredSources);
	m_BossProductCueMappingCounts = std::move(StagedBossProductCueMappingCounts);
	m_strDirectAuthoredEditableStatus = SourceIndexStatus;

	if (!PlayerOwnerIsolationStatus.empty())
	{
		m_strDirectAuthoredEditableStatus += " " + PlayerOwnerIsolationStatus;
	}

	if (!BossOwnerIsolationStatus.empty())
	{
		m_strDirectAuthoredEditableStatus += " " + BossOwnerIsolationStatus;
	}

	const size_t iJoinedPlayerProductOwners = static_cast<size_t>(
		ranges::count_if(m_UnifiedCandidateBindings, &UNIFIED_EFFECT_CANDIDATE_BINDING::bProductOwnerJoined));

	m_strUnifiedCandidateStatus =
		"Saved authored catalog indexed " + std::to_string(m_DirectAuthoredEditableEntries.size()) +
		" editor-ready documents and " + std::to_string(m_UnifiedCandidateBindings.size()) +
		" stable Player source identities (" + std::to_string(iJoinedPlayerProductOwners) +
		" Product owner joins) from EffectCatalog.json; document decode is deferred until Open or Play.";

	if (0u != SourceIndex.iOwnerJoinUnavailableCount)
	{
		m_strUnifiedCandidateStatus +=
			" Product ownership was isolated for " + std::to_string(SourceIndex.iOwnerJoinUnavailableCount) +
			" documents without removing Open Editor; first: " + SourceIndex.strFirstOwnerJoinUnavailable;
	}

	if (0u != SourceIndex.iUnavailableCount)
	{
		const string IsolationStatus = " Isolated " + std::to_string(SourceIndex.iUnavailableCount) +
									   " unavailable rows; first: " + SourceIndex.strFirstUnavailable;

		m_strUnifiedCandidateStatus += IsolationStatus;
	}

	return true;
}

bool CEffect_Tool::Preserve_AuthoredIndex(string Status)
{
	m_strDirectAuthoredEditableStatus = std::move(Status);
	m_strUnifiedCandidateStatus =
		"Saved authored catalog refresh preserved the previous index: " + m_strDirectAuthoredEditableStatus;

	return false;
}

// strEffectAssetId로 m_DirectAuthoredEditableEntries를 검색한다. 찾으면 보관 중인 값을 포인터로 빌려주고 없으면 nullptr다.
// 직접 호출 · CEffect_Tool::Render_AllEffects_Character(Effect_Tool_AllEffects.cpp)
const std::filesystem::path* CEffect_Tool::Observe_DirectAuthoredEditablePath(
	const string& strEffectAssetId, string& strOutStatus) const
{
	const auto Iterator = m_DirectAuthoredEditableEntries.find(strEffectAssetId);

	// 판단 1. m_DirectAuthoredEditableEntries의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Iterator == m_DirectAuthoredEditableEntries.end() || Iterator->second.Path.empty())
	{
		strOutStatus = "Direct-authored source is unavailable in the admitted catalog metadata.";
		return nullptr;
	}

	strOutStatus = Iterator->second.strStatus.empty()
					   ? "Catalog metadata ready; exact identity is checked when Open or Play is pressed."
					   : Iterator->second.strStatus;

	return &Iterator->second.Path;
}

// 호출 위치 · CEffect_Tool::Try_LoadUnifiedElement
// strEffectAssetId를 키로 m_DirectAuthoredEditableEntries에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const std::filesystem::path* CEffect_Tool::Resolve_DirectAuthoredEditablePath(
	const string& strEffectAssetId, string& strOutStatus)
{
	const auto Iterator = m_DirectAuthoredEditableEntries.find(strEffectAssetId);

	// 판단 1. m_DirectAuthoredEditableEntries의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 nullptr를 반환한다.
	if (Iterator == m_DirectAuthoredEditableEntries.end())
	{
		strOutStatus = "Direct-authored source is unavailable: this Effect is not an exact writable "
					   "DIRECT_AUTHORED_DOCUMENT source path.";
		return nullptr;
	}

	DIRECT_AUTHORED_EDITABLE_ENTRY& Entry = Iterator->second;

	if (Entry.bRegistryBoundTestOnly)
	{
		string FreshnessStatus;

		if (!Entry.bTestSourceFreshnessValid || !Validate_RegistryBoundTestSourceFreshness(
													Entry.SourceDocumentPath,
													Entry.strSourceDocumentRawSha256,
													FreshnessStatus))
		{
			Entry.strStatus =
				Entry.bTestSourceFreshnessValid
					? FreshnessStatus
					: "Registry-bound test source pin was stale when the index was refreshed. Correct the source/hash pair, then Refresh Index.";
			strOutStatus = Entry.strStatus;
			return nullptr;
		}
	}

	error_code FileError;
	const std::filesystem::file_time_type LastWriteTime = std::filesystem::last_write_time(Entry.Path, FileError);
	uint64_t iFileSize = 0u;

	if (!FileError)
	{
		iFileSize = static_cast<uint64_t>(std::filesystem::file_size(Entry.Path, FileError));
	}

	if (FileError)
	{
		Entry.bIdentityObserved = true;
		Entry.bIdentityValid = false;
		Entry.strStatus = "Direct-authored source is unavailable: the file cannot be inspected: " + FileError.message();
		strOutStatus = Entry.strStatus;
		return nullptr;
	}

	if (Entry.LastWriteTime != LastWriteTime || Entry.iFileSize != iFileSize)
	{
		Entry.LastWriteTime = LastWriteTime;
		Entry.iFileSize = iFileSize;
		Entry.bIdentityObserved = false;
		Entry.bIdentityValid = false;
		Entry.strStatus.clear();
	}

	if (!Entry.bIdentityObserved)
	{
		EFFECT_DOCUMENT_DESC Document;
		string Error;
		Entry.bIdentityValid =
			CEffectDocumentCodec::Load(Entry.Path, Document, Error) && Document.strEffectAssetId == strEffectAssetId;
		Entry.bIdentityObserved = true;

		if (Entry.bIdentityValid)
		{
			Entry.strStatus =
				Entry.bRegistryBoundTestOnly
					? "Validated the writable registry-bound test document and its pinned Product source. Save updates only this test candidate; Product cues cannot consume its Effect ID."
					: "Validated the writable Data/Effects/Authored document. "
					  "Save commits this file as the canonical Product source when the exact ID is mapped by a gameplay cue. The next spawn uses it immediately; a failed activation restores the previous disk and prepared target.";
		}
		else if (!Error.empty())
		{
			Entry.strStatus = "Direct-authored source validation failed: " + Error;
		}
		else
		{
			Entry.strStatus =
				"Direct-authored source is unavailable: the embedded Effect ID disagrees with EffectCatalog.json.";
		}
	}

	strOutStatus = Entry.strStatus;

	return Entry.bIdentityValid ? &Entry.Path : nullptr;
}

// Entry.SourceDocumentPath, Entry.strSourceDocumentRawSha256, strOutStatus를 Validate_RegistryBoundTestSourceFreshness에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffect_Tool::Validate_ActiveRegistryBoundTestFreshness(string& strOutStatus) const
{
	if (!m_ActiveDocument.has_value() || !m_ActiveRegistryBoundTestProvenance.has_value() ||
		m_ActiveDocument->strEffectAssetId != m_ActiveRegistryBoundTestProvenance->strEffectAssetId)
	{
		strOutStatus.clear();
		return true;
	}

	const REGISTRY_BOUND_TEST_PROVENANCE& Provenance = *m_ActiveRegistryBoundTestProvenance;
	EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY Expected;
	Expected.strEffectAssetId = Provenance.strEffectAssetId;
	Expected.Path = Provenance.DocumentPath;
	Expected.bRegistryBoundTestOnly = true;
	Expected.strSourceEffectAssetId = Provenance.strSourceEffectAssetId;
	Expected.SourceDocumentPath = Provenance.SourceDocumentPath;
	Expected.strSourceDocumentRawSha256 = Provenance.strSourceDocumentRawSha256;
	string CatalogStatus;

	if (!CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh(
			CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json"),
			CEffectDirectAuthoredSourceIndex::Resolve_TestCatalogPath(),
			CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"Authored"),
			Expected,
			CatalogStatus))
	{
		strOutStatus = "Live EffectCatalog provenance validation failed. " + CatalogStatus;
		return false;
	}

	const auto Current = m_DirectAuthoredEditableEntries.find(Provenance.strEffectAssetId);

	// 판단 1. m_DirectAuthoredEditableEntries의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Current == m_DirectAuthoredEditableEntries.end() || !Current->second.bRegistryBoundTestOnly)
	{
		strOutStatus =
			"Registry-bound test metadata disappeared or was reclassified after this document was opened. Refresh Index, then reopen the exact test row.";
		return false;
	}

	const DIRECT_AUTHORED_EDITABLE_ENTRY& Entry = Current->second;

	if (Entry.Path.lexically_normal() != Provenance.DocumentPath.lexically_normal() ||
		Entry.strSourceEffectAssetId != Provenance.strSourceEffectAssetId ||
		Entry.SourceDocumentPath.lexically_normal() != Provenance.SourceDocumentPath.lexically_normal() ||
		Entry.strSourceDocumentRawSha256 != Provenance.strSourceDocumentRawSha256)
	{
		strOutStatus =
			"Registry-bound test metadata changed after this document was opened. Reopen the test row before Play or Save.";
		return false;
	}

	if (!Entry.bTestSourceFreshnessValid)
	{
		strOutStatus =
			"Registry-bound test source pin was stale when the index was refreshed. Correct the source/hash pair, Refresh Index, and reopen the test row.";
		return false;
	}

	return Validate_RegistryBoundTestSourceFreshness(
		Entry.SourceDocumentPath,
		Entry.strSourceDocumentRawSha256,
		strOutStatus);
}

// 통합 이펙트 캐시가 유효하고 현재 저작 문서의 에셋 ID와 정규화한 파일 경로가 모두 캐시와 일치할 때 활성으로 본다.
bool_t CEffect_Tool::Is_UnifiedEffectActive(const UNIFIED_EFFECT_CACHE& Cache) const
{
	return Cache.bValid && m_ActiveDocument.has_value() &&
		   EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource &&
		   m_ActiveDocument->strEffectAssetId == Cache.Document.strEffectAssetId && !m_ActiveDocumentPath.empty() &&
		   m_ActiveDocumentPath.lexically_normal() == Cache.Path.lexically_normal();
}

// pProgram가 null인 경우 false를 반환한다. Document.Elements의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
bool_t CEffect_Tool::Validate_UnifiedEffectPreviewReadiness(
	const EFFECT_DOCUMENT_DESC& Document, string& strOutError) const
{
	if (Document.strEffectAssetId != ARTIST_F_UNIFIED_EFFECT_ASSET_ID)
	{
		const bool_t bHasVisibleCarrier =
			std::any_of(Document.Elements.begin(), Document.Elements.end(), Is_ElementPreviewAdmitted) ||
			ranges::any_of(Document.ModelCues, &EFFECT_MODEL_CUE_DESC::bVisible);

		if (!bHasVisibleCarrier)
		{
			strOutError = "Candidate has no visible Element or Model / Summon cue to stage.";
			return false;
		}

		strOutError.clear();
		return true;
	}

	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram =
		CEffectCatalog::Find_ReconstructedRuntimeProgram(ARTIST_F_VISUAL_PROGRAM_ASSET_ID);

	if (nullptr == pProgram)
	{
		strOutError = "Artist F Track A Program metadata is unavailable.";
		return false;
	}

	EFFECT_ARTIST31470_UNIFIED_UPGRADE_STATS Stats;

	return CEffectDocumentCodec::Validate_Artist31470UnifiedAuthoredReadiness(*pProgram, Document, Stats, strOutError);
}

// pEditablePath가 null인 경우 false를 반환한다. Resolve_DirectAuthoredEditablePath에 Cache.Document.strEffectAssetId, strEditableStatus를 인자로 전달한다.
bool_t CEffect_Tool::Try_LoadUnifiedElement(const UNIFIED_EFFECT_CACHE& Cache, const string& strElementId)
{
	if (!Cache.bValid || strElementId.empty())
	{
		return false;
	}

	string strEditableStatus;
	const std::filesystem::path* pEditablePath =
		Resolve_DirectAuthoredEditablePath(Cache.Document.strEffectAssetId, strEditableStatus);

	if (nullptr == pEditablePath)
	{
		m_strDocumentStatus = strEditableStatus;
		return false;
	}

	if (!Is_UnifiedEffectActive(Cache))
	{
		if (!Try_LoadDocumentPath(*pEditablePath, EFFECT_DOCUMENT_SOURCE::AUTHORED, Cache.Document.strEffectAssetId))
		{
			if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == *pEditablePath)
			{
				m_PendingDocumentLoad->strElementSelectionId = strElementId;
				m_PendingDocumentLoad->strModelCueSelectionId.clear();
			}

			return false;
		}
	}

	return Try_SelectElement(Cache.Document.strEffectAssetId, strElementId);
}

// pEditablePath가 null인 경우 false를 반환한다. Resolve_DirectAuthoredEditablePath에 Cache.Document.strEffectAssetId, strEditableStatus를 인자로 전달한다.
bool_t CEffect_Tool::Try_LoadUnifiedModelCue(const UNIFIED_EFFECT_CACHE& Cache, const string& strCueId)
{
	if (!Cache.bValid || strCueId.empty())
	{
		return false;
	}

	string strEditableStatus;
	const std::filesystem::path* pEditablePath =
		Resolve_DirectAuthoredEditablePath(Cache.Document.strEffectAssetId, strEditableStatus);

	if (nullptr == pEditablePath)
	{
		m_strDocumentStatus = strEditableStatus;
		return false;
	}

	if (!Is_UnifiedEffectActive(Cache))
	{
		if (!Try_LoadDocumentPath(*pEditablePath, EFFECT_DOCUMENT_SOURCE::AUTHORED, Cache.Document.strEffectAssetId))
		{
			if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == *pEditablePath)
			{
				m_PendingDocumentLoad->strElementSelectionId.clear();
				m_PendingDocumentLoad->strModelCueSelectionId = strCueId;
			}

			return false;
		}
	}

	return Try_SelectModelCue(Cache.Document.strEffectAssetId, strCueId);
}

// 직접 호출 · CEffect_Tool::Render_ActiveAuthoredEffectTree(Effect_Tool_ResourceBrowser.cpp)
// Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_AUTHORING_FAMILY) 검사를 통과하지 못한 경우 false를 반환한다. eFamily 값을 m_Preview.ePreviewIsolationAuthoringFamily에 기록한다.
bool_t CEffect_Tool::Try_PlayUnifiedAuthoringFamily(
	const string& strEffectAssetId, const EFFECT_AUTHORING_FAMILY eFamily)
{
	// 판단 1. m_ActiveDocument의 멤버 Elements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId ||
		EFFECT_AUTHORING_FAMILY::END == eFamily)
	{
		m_Preview.strStatus = "Load this Effect before playing one Family.";
		return false;
	}

	bool noPreviewElement = true;

	for (const auto& Element : m_ActiveDocument->Elements)
	{
		if (Resolve_AuthoringFamily(Element) == eFamily && Is_ElementPreviewAdmitted(Element))
		{
			noPreviewElement = false;
			break;
		}
	}

	if (noPreviewElement)
	{
		m_Preview.strStatus =
			"The selected Family has no visible authoring-admitted Element to play. Hard-locked Elements remain editable; APPROXIMATE Elements are admitted for authoring preview.";
		return false;
	}

	const EFFECT_AUTHORING_FAMILY ePreviousFamily = m_Preview.ePreviewIsolationAuthoringFamily;

	m_Preview.ePreviewIsolationAuthoringFamily = eFamily;

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_AUTHORING_FAMILY))
	{
		m_Preview.ePreviewIsolationAuthoringFamily = ePreviousFamily;
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

// pEditablePath가 null인 경우 false를 반환한다. Resolve_DirectAuthoredEditablePath에 Cache.Document.strEffectAssetId, strEditableStatus를 인자로 전달한다.
bool_t CEffect_Tool::Try_PlayUnifiedEffect(const UNIFIED_EFFECT_CACHE& Cache)
{
	if (!Cache.bValid)
	{
		m_Preview.strStatus = "The saved Skill Effect is unavailable.";
		return false;
	}

	string strEditableStatus;
	const std::filesystem::path* pEditablePath =
		Resolve_DirectAuthoredEditablePath(Cache.Document.strEffectAssetId, strEditableStatus);

	if (nullptr == pEditablePath)
	{
		m_Preview.strStatus = strEditableStatus;
		return false;
	}

	const bool_t bActive = Is_UnifiedEffectActive(Cache);
	string ActiveReadinessError;
	const bool_t bPreviewReady =
		bActive ? Validate_UnifiedEffectPreviewReadiness(*m_ActiveDocument, ActiveReadinessError) : Cache.bPreviewReady;

	if (!bPreviewReady)
	{
		const string& ReadinessError = bActive ? ActiveReadinessError : Cache.strPreviewReadinessError;

		m_Preview.strStatus =
			ReadinessError.empty() ? "The saved Skill Effect is not ready for preview." : ReadinessError;
		return false;
	}

	if (!bActive)
	{
		if (!Try_LoadDocumentPath(*pEditablePath, EFFECT_DOCUMENT_SOURCE::AUTHORED, Cache.Document.strEffectAssetId))
		{
			if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == *pEditablePath)
			{
				m_PendingDocumentLoad->strElementSelectionId.clear();
				m_PendingDocumentLoad->strModelCueSelectionId.clear();
				m_PendingDocumentLoad->bPlayCompleteAfterLoad = true;
			}

			m_Preview.strStatus = m_strDocumentStatus.empty()
									  ? "Play All could not load the saved Effect; the current document was preserved."
									  : m_strDocumentStatus;
			return false;
		}
	}

	if (m_ActiveDocument && !m_ProductPreview &&
		m_eActiveDocumentPreviewIntent != EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT &&
		((m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.action.") &&
		  m_ActiveDocument->strEffectAssetId.ends_with(".full.restore")) ||
		 Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 (m_Sequencer.pSequencer &&
		  m_Sequencer.pSequencer->Has_RecoveryTimeline(
			  {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId}))))
	{
		return Try_PlayRecoveryEffect();
	}

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::COMPLETE))
	{
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

// m_ActiveDocument가 설정되지 않은 경우 false를 반환한다. Validate_ActiveRegistryBoundTestFreshness에 FreshnessStatus를 인자로 전달한다.
bool_t CEffect_Tool::Try_PlayActiveUnifiedEffect()
{
	if (Has_ClassMovieContext())
	{
		return Play_ClassMovie();
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		m_Preview.strStatus = "No saved Effect is loaded for preview.";
		return false;
	}

	if (!m_bActiveDocumentDrawable)
	{
		m_Preview.strStatus = m_strActiveDocumentDrawableError.empty() ? "The saved Effect is not drawable."
																	   : m_strActiveDocumentDrawableError;
		return false;
	}

	string FreshnessStatus;

	if (!Validate_ActiveRegistryBoundTestFreshness(FreshnessStatus))
	{
		m_Preview.strStatus = "Play rejected: registry-bound test source freshness failed. " + FreshnessStatus;
		return false;
	}

	string ReadinessError;

	if (!Validate_UnifiedEffectPreviewReadiness(*m_ActiveDocument, ReadinessError))
	{
		m_Preview.strStatus = ReadinessError.empty() ? "The saved Effect is not ready for preview." : ReadinessError;
		return false;
	}

	if (m_ActiveDocument && !m_ProductPreview &&
		m_eActiveDocumentPreviewIntent != EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT &&
		((m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.action.") &&
		  m_ActiveDocument->strEffectAssetId.ends_with(".full.restore")) ||
		 Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 (m_Sequencer.pSequencer &&
		  m_Sequencer.pSequencer->Has_RecoveryTimeline(
			  {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId}))))
	{
		return Try_PlayRecoveryEffect();
	}

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::COMPLETE))
	{
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

static bool Requires_AnchorPose(const TOOL_SOURCE_ANCHOR_REQUEST& request)
{
	return request.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW;
}

bool_t CEffect_Tool::Prepare_RecoveryPreviewTarget()
{
	m_Sequencer.strKoukuPatternPreviewStatus.clear();

	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument || !m_Sequencer.pSequencer)
	{
		m_Preview.strStatus = "Load the recovery Effect and its authoring workspace first.";
		return false;
	}

	const string assetId = m_ActiveDocument->strEffectAssetId;

	if (assetId.starts_with("effect.valtan.") && m_ValtanProductPreview &&
		m_ValtanProductPreview->Cue.strEffectAssetId == assetId && !m_ValtanProductPreview->TimelineClips.empty())
	{
		const bool selected =
			m_Sequencer.pSequencer->Select_ValtanEffect(assetId, m_ValtanProductPreview->TimelineClips);

		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		return selected;
	}

	if (assetId.starts_with("effect.valtan.action.") && assetId.ends_with(".full.restore"))
	{
		const auto source = m_ValtanFullRestoreSourceClips.find(assetId);
		const auto* clips = source != m_ValtanFullRestoreSourceClips.end()
								? &source->second
								: (m_ValtanProductPreview && m_ValtanProductPreview->bEditorSourceClip &&
										   m_ValtanProductPreview->Cue.strEffectAssetId == assetId
									   ? &m_ValtanProductPreview->TimelineClips
									   : nullptr);

		if (!clips || clips->empty())
		{
			m_Preview.strStatus = "Reopen this Full Restore to load its exact saved source animation.";
			return false;
		}

		const bool selected = m_Sequencer.pSequencer->Select_ValtanEffect(assetId, *clips);

		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		return selected;
	}

	if (Is_WorldEffectAssetId(assetId))
	{
		const bool selected = m_Sequencer.pSequencer->Select_WorldEffect(assetId);

		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		return selected;
	}

	// 판단 2. 수동 Kouku 이펙트의 모델과 Animation은 현재 타임라인이 소유하므로 제품 Pattern 재선택을 막는다.
	if (Is_KoukuEffectAssetId(assetId) && Is_SceneAnchoredEffectAssetId(assetId))
	{
		EFFECT_DOCUMENT_DESC draft = *m_ActiveDocument;

		if ((m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(draft)) ||
			(m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(draft)) ||
			(m_EffectDetail.bModelCueDraftDirty && !Apply_ModelCueDraft(draft)))
		{
			m_Preview.strStatus = "Player-anchor preview could not apply the current draft.";
			return false;
		}

		const auto requests = Collect_ToolSourceAnchorRequests(draft);
		const bool requiresSourceModel = std::any_of(requests.begin(), requests.end(), Requires_AnchorPose);
		optional<uint32_t> contextDurationMs;
		uint32_t modelStartMs = 0u;
		bool loopEffectToDuration = false;

		Resolve_KoukuPatternPreviewContext(draft, contextDurationMs, modelStartMs, loopEffectToDuration);

		const bool selected = m_Sequencer.pSequencer->Select_KoukuEffect(
			assetId,
			requiresSourceModel,
			false,
			&draft,
			contextDurationMs,
			modelStartMs,
			loopEffectToDuration);

		m_Preview.strStatus = m_Sequencer.pSequencer->Status();

		if (!m_Sequencer.strKoukuPatternPreviewStatus.empty())
		{
			m_Preview.strStatus += " " + m_Sequencer.strKoukuPatternPreviewStatus;
		}

		return selected;
	}

	const auto binding =
		ranges::find(m_UnifiedCandidateBindings, assetId, &UNIFIED_EFFECT_CANDIDATE_BINDING::strEffectAssetId);

	// 판단 3. m_UnifiedCandidateBindings의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (binding == m_UnifiedCandidateBindings.end())
	{
		m_Preview.strStatus = "The recovery Effect has no indexed character/skill identity.";
		return false;
	}

	const char_t* modelAsset = Animation_AssetName(binding->eCharacterClass);

	if (!modelAsset)
	{
		m_Preview.strStatus = "The recovery Effect class has no admitted model.";
		return false;
	}

	const uint32_t skillId = static_cast<uint32_t>(binding->iSkillId);
	optional<uint32_t> stageIndex;
	string productOwnerId = assetId;
	const auto sourceEntry = m_DirectAuthoredEditableEntries.find(assetId);

	if (sourceEntry != m_DirectAuthoredEditableEntries.end() && !sourceEntry->second.strSourceEffectAssetId.empty())
	{
		productOwnerId = sourceEntry->second.strSourceEffectAssetId;
	}

	const auto* skill = CPlayerSkillCatalog::Find_ById(binding->iSkillId);

	if (skill && skill->eSkillKind == LostArk::Shared::PLAYER_SKILL_KIND::COMBO)
	{
		// Resolve the selected class directly. An unrelated class enrichment
		// failure can leave the navigation tree without ProductCues on cold entry.
		if (!m_Sequencer.pSequencer->Select_CharacterSkill(modelAsset, skillId))
		{
			m_Preview.strStatus = m_Sequencer.pSequencer->Status();
			return false;
		}

		// Selection can reload the catalog and invalidate its previous definition pointer.
		const auto* selectedSkill = CPlayerSkillCatalog::Find_ById(binding->iSkillId);

		if (!selectedSkill)
		{
			m_Preview.strStatus = "The selected COMBO skill is no longer available.";
			return false;
		}

		const auto model = CAnimationTargetService::Resolve_Model();

		// 판단 4. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!model)
		{
			m_Preview.strStatus = "The selected recovery model is unavailable.";
			return false;
		}

		vector<string> clipNames;

		for (uint32_t i = 0u; i < model->Get_NumAnimations(); ++i)
		{
			if (const auto* name = model->Get_AnimationName(i))
			{
				clipNames.emplace_back(name);
			}
		}

		ANIMATION_SKILL_BINDING_DOCUMENT bindings;
		ANIMATION_EFFECT_CUE_DOCUMENT cues;

		if (!CAnimationSkillBindingDocument::Load(
				modelAsset,
				binding->eCharacterClass,
				CPlayerSkillCatalog::Get_Skills(),
				clipNames,
				bindings,
				m_Preview.strStatus) ||
			!CAnimationEffectCueDocument::Load(modelAsset, clipNames, cues, m_Preview.strStatus, true))
		{
			return false;
		}

		for (const auto& owner : bindings.Bindings)
		{
			// 판단 5. 이번 순회가 찾는 스킬 ID는 binding다. owner.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (owner.iSkillId != binding->iSkillId)
			{
				continue;
			}

			for (size_t stage = 0u; stage < owner.Stages.size(); ++stage)
			{
				for (const auto& clip : owner.Stages[stage].Clips)
				{
					for (const auto& cue : cues.Cues)
					{
						if (cue.strClipName != clip.strClipName ||
							(cue.strEffectAssetId != assetId && cue.strEffectAssetId != productOwnerId) ||
							!CAnimationEffectCueDocument::Is_CueStartInClipWindow(clip, cue.iStartMs))
						{
							continue;
						}

						if (stage >= selectedSkill->ComboStages.size() || (stageIndex && *stageIndex != stage))
						{
							m_Preview.strStatus = "Recovery Effect belongs to ambiguous or stale COMBO stages.";
							return false;
						}

						stageIndex = static_cast<uint32_t>(stage);
					}
				}
			}
		}

		if (!stageIndex)
		{
			m_Preview.strStatus = "This COMBO recovery needs an exact Product clip-stage binding.";
			return false;
		}
	}

	if (!m_Sequencer.pSequencer->Select_CharacterSkill(modelAsset, skillId, stageIndex))
	{
		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		return false;
	}

	return true;
}

bool_t CEffect_Tool::Try_PlayRecoveryEffect()
{
	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument || !m_Sequencer.pSequencer)
	{
		m_Preview.strStatus = "Load the recovery Effect and its authoring workspace first.";
		return false;
	}

	const string assetId = m_ActiveDocument->strEffectAssetId;
	EFFECT_DOCUMENT_DESC preview = *m_ActiveDocument;

	if ((m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(preview)) ||
		(m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(preview)) ||
		(m_EffectDetail.bModelCueDraftDirty && !Apply_ModelCueDraft(preview)))
	{
		m_Preview.strStatus = "Recovery preview could not apply the current draft.";
		return false;
	}

	float durationSeconds = 1.f;

	for (const auto& element : preview.Elements)
	{
		if (element.bVisible)
		{
			durationSeconds = (std::max)(durationSeconds, Element_PreviewEndSeconds(element));
		}
	}

	for (const auto& cue : preview.ModelCues)
	{
		if (cue.bVisible)
		{
			durationSeconds = (std::max)(durationSeconds, Effect_ModelCueEndSeconds(cue));
		}
	}

	const uint32_t duration = static_cast<uint32_t>((std::clamp)(std::ceil(durationSeconds * 1000.f), 1.f, 600000.f));
	const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, assetId};

	// Open Editor가 읽은 저장 타임라인은 사용자가 편집한 행과 시간을 그대로 재생한다.
	// 다시 Product skill을 선택하면 custom Animation 행이 지워지므로 독립 preview만 target을 준비한다.
	// 장면 anchor의 미저장 metadata 행은 Play 때 현재 플레이어/prop basis와 loop 창을 다시 캡처한다.
	const bool savedTimeline =
		m_Sequencer.pSequencer->Has_RecoveryTimeline(key) &&
		(!Is_SceneAnchoredEffectAssetId(assetId) || m_Sequencer.pSequencer->Has_RecoveryTimeline(key, true));

	if (!savedTimeline && !Prepare_RecoveryPreviewTarget())
	{
		return false;
	}

	const bool result = savedTimeline ? m_Sequencer.pSequencer->Restart_RecoveryTimeline(key)
									  : m_Sequencer.pSequencer->Preview(key, duration);

	m_Preview.strStatus = m_Sequencer.pSequencer->Status();

	if (!m_Sequencer.strKoukuPatternPreviewStatus.empty())
	{
		m_Preview.strStatus += " " + m_Sequencer.strKoukuPatternPreviewStatus;
	}

	if (!result)
	{
		return false;
	}

	Release_WorldPreview(true);
	Set_SynchronizedAnimationPaused(true);
	Reset_SynchronizedAnimationSequence();
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_Preview.fTimeSeconds = 0.f;
	m_Preview.fDurationSeconds = static_cast<float>(m_Sequencer.pSequencer->Preview_DurationMs()) * .001f;

	return true;
}

// false를 Try_PreviewElementsTimeline에 넘긴다.
bool_t CEffect_Tool::Try_PreviewElementTimeline(const string& strElementId)
{
	if (m_ProductPreview)
	{
		m_Preview.strStatus = "Open an authored Effect before using Timeline Solo.";
		return false;
	}

	return Try_PreviewElementsTimeline({strElementId}, false);
}

// selected, true를 Try_PreviewElementsTimeline에 넘긴다.
bool_t CEffect_Tool::Try_PlayMarkedElementGroup()
{
	if (!m_ActiveDocument || m_MarkedElementIds.empty())
	{
		m_Preview.strStatus = "Shift-click Element rows before Play Group.";
		return false;
	}

	const vector<string> selected(m_MarkedElementIds.begin(), m_MarkedElementIds.end());

	return Try_PreviewElementsTimeline(selected, true);
}

// 호출 위치 · CEffect_Tool::Try_PreviewElementTimeline
bool_t CEffect_Tool::Try_PreviewElementsTimeline(const vector<string>& requestedElementIds, const bool loop)
{
	m_Sequencer.strKoukuPatternPreviewStatus.clear();

	if (!m_ActiveDocument || !m_Sequencer.pSequencer || requestedElementIds.empty())
	{
		m_Preview.strStatus = "Open an authored Effect and select elements before previewing.";
		return false;
	}

	if (!Validate_ActiveRegistryBoundTestFreshness(m_Preview.strStatus))
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC draft = *m_ActiveDocument;

	if ((m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(draft)) ||
		(m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(draft)) ||
		(m_EffectDetail.bModelCueDraftDirty && !Apply_ModelCueDraft(draft)))
	{
		m_Preview.strStatus = "Element preview could not apply the current draft.";
		return false;
	}

	auto elementIds = requestedElementIds;

	if (loop || elementIds.size() > 1u)
	{
		// Inactive presentation placeholders belong to the authored anchor group,
		// but have no playback payload. Keep them in the document and omit only
		// these explicit no-ops from the group's draw selection. Solo stays strict.
		{
			auto output = elementIds.begin();

			for (auto iter = elementIds.begin(); iter != elementIds.end(); ++iter)
			{
				const auto& id = *iter;
				const auto element = ranges::find(draft.Elements, id, &EFFECT_ELEMENT_DESC::strElementId);

				// 판단 1. draft.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (element != draft.Elements.end() &&
					((element->eKind == EFFECT_ELEMENT_KIND::LIGHT && !element->Detail.Light.bEnabled) ||
					 (element->eKind == EFFECT_ELEMENT_KIND::SCREEN_POST && !element->Detail.ScreenPost.bEnabled)))
				{
					continue;
				}

				if (output != iter)
				{
					*output = std::move(*iter);
				}

				++output;
			}

			elementIds.erase(output, elementIds.end());
		}

		// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (elementIds.empty())
		{
			m_Preview.strStatus =
				"The selected group contains only inactive presentation elements; previous preview preserved.";
			return false;
		}
	}

	EFFECT_DOCUMENT_DESC preview;

	// 판단 3. Resolve_ElementsPreviewWindow도 preview를 사용하므로 먼저 Build_ElementsPreviewDocument의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Build_ElementsPreviewDocument(draft, elementIds, preview, m_Preview.strStatus))
	{
		return false;
	}

	uint32_t focus = 0u, duration = 0u;
	string label;

	if (!Resolve_ElementsPreviewWindow(preview, elementIds, focus, duration, label, m_Preview.strStatus))
	{
		return false;
	}

	if (Has_ClassMovieContext())
	{
		if (!m_ClassMovieCallbacks.playSelection || !m_ClassMovieCallbacks.playSelection(
														m_strClassMovieId,
														m_bClassMovieLoop,
														draft,
														preview,
														elementIds,
														focus,
														duration,
														loop,
														m_Preview.strStatus))
		{
			return false;
		}

		m_Preview.PreviewIsolationElementIds = elementIds;
		m_ClassMovieFilterTargetIds = elementIds;
		m_Preview.strPreviewIsolationElementId = elementIds.size() == 1u ? elementIds.front() : string{};
		m_Preview.strPreviewIsolationGroupId.clear();
		m_Preview.eFilter = (loop || elementIds.size() > 1u) ? EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP
															 : EFFECT_PREVIEW_FILTER::SOLO_SELECTED;
		m_bClassMovieSelectionRepeat = loop;
		m_bClassMovieScrubbing = false;
		m_strClassMovieStatus = m_Preview.strStatus;
		return true;
	}

	const bool valtanSource = preview.strEffectAssetId.starts_with("effect.valtan.action.") &&
							  preview.strEffectAssetId.ends_with(".full.restore");

	if (valtanSource && !Prepare_RecoveryPreviewTarget())
	{
		return false;
	}

	if (preview.strEffectAssetId.starts_with("effect.valtan.") && !valtanSource)
	{
		// Boss groups keep the same clip/source clock as Complete and Solo.
		// Attachment groups and marked selections can span authored group IDs.
		const auto previousIds = m_Preview.PreviewIsolationElementIds;
		const auto previousGroup = m_Preview.strPreviewIsolationGroupId;

		m_Preview.PreviewIsolationElementIds = elementIds;
		m_Preview.strPreviewIsolationGroupId.clear();

		if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP))
		{
			m_Preview.PreviewIsolationElementIds = previousIds;
			m_Preview.strPreviewIsolationGroupId = previousGroup;
			return false;
		}

		m_Preview.bLoop = loop;
		Start_WorldPreviewFromBeginning();
		return m_Preview.bPlaying;
	}

	const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, preview.strEffectAssetId};

	// Selected projections include their hidden source providers. Keep the
	// captured root when Solo/Group changes while staging any new model need.
	if (Is_WorldEffectAssetId(key.strStableId))
	{
		if (!m_Sequencer.pSequencer->Select_WorldEffect(key.strStableId, true))
		{
			m_Preview.strStatus = m_Sequencer.pSequencer->Status();
			return false;
		}
	}
	// 판단 4. Solo/Group도 수동 타임라인을 보존하며 복원 이펙트만 제품 anchor를 다시 준비한다.
	else if (Is_KoukuEffectAssetId(key.strStableId) && Is_SceneAnchoredEffectAssetId(key.strStableId))
	{
		const auto requests = Collect_ToolSourceAnchorRequests(preview);
		const bool requiresSourceModel = std::any_of(requests.begin(), requests.end(), Requires_AnchorPose);
		optional<uint32_t> contextDurationMs;
		uint32_t modelStartMs = 0u;
		bool loopEffectToDuration = false;

		Resolve_KoukuPatternPreviewContext(preview, contextDurationMs, modelStartMs, loopEffectToDuration);

		if (contextDurationMs)
		{
			duration = *contextDurationMs;
		}

		if (!m_Sequencer.pSequencer->Select_KoukuEffect(
				key.strStableId,
				requiresSourceModel,
				true,
				&preview,
				contextDurationMs,
				modelStartMs,
				loopEffectToDuration))
		{
			m_Preview.strStatus = m_Sequencer.pSequencer->Status();
			return false;
		}
	}
	else if (
		Is_SequencerRecoveryEffectAssetId(key.strStableId) && !m_Sequencer.pSequencer->Uses_Resource(key) &&
		!Prepare_RecoveryPreviewTarget())
	{
		return false;
	}

	const bool result = (loop || elementIds.size() > 1u)
							? m_Sequencer.pSequencer->Preview_Elements(key, elementIds, label, duration, focus, loop)
							: m_Sequencer.pSequencer->Preview_Element(key, elementIds.front(), label, duration, focus);

	m_Preview.strStatus = m_Sequencer.pSequencer->Status();

	if (!m_Sequencer.strKoukuPatternPreviewStatus.empty())
	{
		m_Preview.strStatus += " " + m_Sequencer.strKoukuPatternPreviewStatus;
	}

	if (!result)
	{
		return false;
	}

	Release_WorldPreview(true);
	Set_SynchronizedAnimationPaused(true);
	Reset_SynchronizedAnimationSequence();
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;
	m_Preview.eFilter = (loop || elementIds.size() > 1u) ? EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP
														 : EFFECT_PREVIEW_FILTER::SOLO_SELECTED;
	m_Preview.PreviewIsolationElementIds = elementIds;
	m_Preview.strPreviewIsolationElementId = elementIds.size() == 1u ? elementIds.front() : string{};
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.fTimeSeconds = static_cast<float>(focus) * .001f;
	m_Preview.fDurationSeconds = static_cast<float>(m_Sequencer.pSequencer->Preview_DurationMs()) * .001f;

	return true;
}

// Cache 값이 m_UnifiedCandidateCaches.end()와 같은 경우 false를 반환한다. Refresh_UnifiedEffectCache에 Binding.Path, Binding.strEffectAssetId를 인자로 전달한다.
bool_t CEffect_Tool::Try_PlaySavedUnifiedEffect(const UNIFIED_EFFECT_CANDIDATE_BINDING& Binding)
{
	const auto Cache = m_UnifiedCandidateCaches.find(Binding.strEffectAssetId);

	// 판단 1. m_UnifiedCandidateCaches의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Cache == m_UnifiedCandidateCaches.end())
	{
		m_Preview.strStatus = "The saved authored Effect is no longer in the source catalog index.";
		return false;
	}

	if (!Refresh_UnifiedEffectCache(Cache->second, Binding.Path, Binding.strEffectAssetId))
	{
		m_Preview.strStatus = Cache->second.strStatus;
		return false;
	}

	return Try_PlayUnifiedEffect(Cache->second);
}

// Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUES) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CEffect_Tool::Try_PlayUnifiedModelCues(const string& strEffectAssetId)
{
	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId ||
		m_ActiveDocument->ModelCues.empty())
	{
		m_Preview.strStatus = "Load this Effect before playing Model / Summon.";
		return false;
	}

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUES))
	{
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

NS_END

NS_BEGIN(EffectToolDetail)

// strIdentity에서 0u 위치부터 잘라 낸 문자열을 사용한다.
string StableIdentityLeaf(const string_view strIdentity)
{
	const size_t iEvent = strIdentity.find(".event_source-");
	const string_view Primary = string_view::npos == iEvent ? strIdentity : strIdentity.substr(0u, iEvent);
	const size_t iSeparator = Primary.find_last_of("./:\\");
	string Label = string_view::npos == iSeparator ? string(Primary) : string(Primary.substr(iSeparator + 1u));

	if (string_view::npos != iEvent)
	{
		Label += " @ ";
		Label += strIdentity.substr(iEvent + string_view(".event_source-").size());
	}

	return Label.empty() ? string("unnamed") : Label;
}

// strAssetId가 비어 있는 경우 빈 값을 반환한다. strAssetId에 empty를 전달한다.
string ResourceAssetLeaf(const string_view strAssetId)
{
	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 {}를 돌려준다.
	if (strAssetId.empty())
	{
		return {};
	}

	return std::filesystem::path(strAssetId).filename().string();
}

// Resources에서 strSlotId 값이 strSlot와 일치하는 항목을 찾는다.
static bool Has_ResourceAsset(const Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW& Resource)
{
	return !Resource.strAssetId.empty();
}

string PrimaryVisualResourceLeaf(const vector<Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources)
{
	static constexpr array<string_view, 9u>
		SLOT_PRIORITY{"meshModel", "base", "emissive", "mask", "noise", "dissolve", "base2", "mask2", "noise2"};

	for (const string_view strSlot : SLOT_PRIORITY)
	{
		auto Found = Resources.begin();

		for (; Found != Resources.end(); ++Found)
		{
			const auto& Resource = *Found;

			if (Resource.strSlotId == strSlot && !Resource.strAssetId.empty())
			{
				break;
			}
		}

		// 판단 1. Found가 Resources의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Found != Resources.end())
		{
			return ResourceAssetLeaf(Found->strAssetId);
		}
	}

	const auto Found = std::find_if(Resources.begin(), Resources.end(), Has_ResourceAsset);

	return Found == Resources.end() ? string("unbound") : ResourceAssetLeaf(Found->strAssetId);
}

// Element.ResourceBindings에서 strSlotId 값이 strSlot와 일치하는 항목을 찾는다.
static bool Has_TextureAsset(const Client::EFFECT_NAMED_TEXTURE_DESC& Texture)
{
	return !Texture.strAssetId.empty();
}

string PrimaryAuthoringResourceLeaf(const Client::EFFECT_ELEMENT_DESC& Element)
{
	static constexpr array<string_view, 9u>
		SLOT_PRIORITY{"meshModel", "base", "emissive", "mask", "noise", "dissolve", "base2", "mask2", "noise2"};

	for (const string_view strSlot : SLOT_PRIORITY)
	{
		auto Found = Element.ResourceBindings.begin();

		for (; Found != Element.ResourceBindings.end(); ++Found)
		{
			const auto& Binding = *Found;

			if (Binding.strSlotId == strSlot && !Binding.strAssetId.empty())
			{
				break;
			}
		}

		// 판단 1. Found가 Element.ResourceBindings의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Found != Element.ResourceBindings.end())
		{
			return ResourceAssetLeaf(Found->strAssetId);
		}
	}

	const auto Found = std::find_if(
		Element.Material.SourceMaterial.Textures.begin(),
		Element.Material.SourceMaterial.Textures.end(),
		Has_TextureAsset);

	if (Found != Element.Material.SourceMaterial.Textures.end())
	{
		return ResourceAssetLeaf(Found->strAssetId);
	}

	const auto* pQProgram =
		Client::Find_DimensionMasterQProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);

	if (nullptr != pQProgram && 47u == pQProgram->iProfileIndex && Element.Material.SourceMaterial.bEnabled &&
		Element.ResourceBindings.empty() && Client::Has_DimensionMasterQMaterialContract(Element))
	{
		return "Procedural Glow (no texture)";
	}

	return "unbound";
}

// 소환 모델 큐의 순번을 정해진 자릿수로 포맷해 도구에 표시할 이름을 만든다.
string FriendlyModelCueLabel(const size_t iOrdinal, const Client::EFFECT_MODEL_CUE_DESC& Cue)
{
	ostringstream Label;
	Label << "Summon ";

	if (iOrdinal < 10u)
	{
		Label << '0';
	}

	Label << iOrdinal << " | ";

	const string ResourceLeaf = ResourceAssetLeaf(Cue.strModelAssetId);
	Label << (ResourceLeaf.empty() ? string("unbound") : ResourceLeaf);

	return Label.str();
}

// strFallback가 비어 있는 경우 string("Effect") : std:를 반환한다. 그 밖에는 string(strFallback)를 반환한다.
string FriendlyDocumentLabel(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const string_view strFallback,
	const Client::VALTAN_PATTERN_TREE_VIEW* pValtanView,
	const Client::VALTAN_FULL_RESTORE_CLIP_INDEX* pValtanClips)
{
	if (pValtanView && pValtanClips && Document.strEffectAssetId.starts_with("effect.valtan."))
	{
		return Client::CValtanPatternTree::Describe_EffectResource(
			*pValtanView,
			Document.strEffectAssetId,
			Document.strDisplayName,
			*pValtanClips);
	}

	if (!strFallback.empty() && (Document.strEffectAssetId == ARTIST_F_UNIFIED_EFFECT_ASSET_ID ||
								 Document.strEffectAssetId == DIMENSION_MASTER_T_UNIFIED_EFFECT_ASSET_ID))
	{
		return string(strFallback);
	}

	if (!Document.strDisplayName.empty())
	{
		return Document.strDisplayName;
	}

	return strFallback.empty() ? string("Effect") : string(strFallback);
}

// Digest에서 0u 위치부터 잘라 낸 문자열을 사용한다.
string StableUnifiedElementId(const Client::EFFECT_GPU_RENDER_FAMILY eFamily, const string_view strSourceIdentity)
{
	const string Digest = Client::CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(
		string(ArtistCoreFamilyLabel(eFamily)) + "\n" + string(strSourceIdentity));
	string Prefix;

	switch (eFamily)
	{
	case Client::EFFECT_GPU_RENDER_FAMILY::MESH:
		Prefix = "mesh";
		break;
	case Client::EFFECT_GPU_RENDER_FAMILY::SPRITE:
		Prefix = "sprite";
		break;
	case Client::EFFECT_GPU_RENDER_FAMILY::DECAL:
		Prefix = "decal";
		break;
	case Client::EFFECT_GPU_RENDER_FAMILY::RIBBON:
		Prefix = "ribbon";
		break;
	case Client::EFFECT_GPU_RENDER_FAMILY::END:
	default:
		return {};
	}

	return Prefix + "." + Digest.substr(0u, 16u);
}

// Summary가 비어 있는 경우 string("no bound slots")를 반환한다. 그 밖에는 Summary를 반환한다.
string VisualProgramResourceSlotSummary(const vector<Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources)
{
	string Summary;

	for (const Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW& Resource : Resources)
	{
		// 판단 1. 빈 슬롯 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (Resource.strSlotId.empty())
		{
			continue;
		}

		if (!Summary.empty())
		{
			Summary += ", ";
		}

		Summary += Resource.strSlotId;

		if (!Resource.strAssetId.empty())
		{
			Summary += "=";
			Summary += std::filesystem::path(Resource.strAssetId).filename().string();
		}
	}

	return Summary.empty() ? string("no bound slots") : Summary;
}

static void Append_ResourceSummary(
	string& Summary, set<string, std::less<>>& SeenSlots, const string& strSlotId, const string& strAssetId)
{
	if (strSlotId.empty() || strAssetId.empty() || !SeenSlots.insert(strSlotId).second)
	{
		return;
	}

	if (!Summary.empty())
	{
		Summary += ", ";
	}

	Summary += strSlotId + "=" + std::filesystem::path(strAssetId).filename().string();
}

// Append에 Binding.strSlotId, Binding.strAssetId를 인자로 전달한다.
string AuthoringElementResourceSlotSummary(const Client::EFFECT_ELEMENT_DESC& Element)
{
	string Summary;
	set<string, std::less<>> SeenSlots;

	for (const Client::EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
	{
		Append_ResourceSummary(Summary, SeenSlots, Binding.strSlotId, Binding.strAssetId);
	}

	for (const Client::EFFECT_NAMED_TEXTURE_DESC& Texture : Element.Material.SourceMaterial.Textures)
	{
		Append_ResourceSummary(Summary, SeenSlots, Texture.strName, Texture.strAssetId);
	}

	for (const Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC& Lane : Element.Material.Execution.TextureLanes)
	{
		Append_ResourceSummary(
			Summary,
			SeenSlots,
			Lane.strRole.empty() ? Lane.strLaneId : Lane.strRole,
			Lane.strAssetId);
	}

	return Summary.empty() ? string("no bound slots") : Summary;
}

// 시각 프로그램의 렌더 계열과 리소스 이름으로 요소 행의 레이블을 구성한다.
string VisualProgramElementRowLabel(
	const Client::EFFECT_VISUAL_PROGRAM_FAMILY eFamily,
	const size_t iElementOrdinal,
	const string& strSourceRecordId,
	const vector<Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources)
{
	(void)strSourceRecordId;
	return string(VisualProgramFamilyLabel(eFamily)) + " " + (iElementOrdinal < 10u ? "0" : "") +
		   std::to_string(iElementOrdinal) + " | " + PrimaryVisualResourceLeaf(Resources);
}

// OutStatus를 Client::CPlayerSkillCatalog::Load에 넘긴다.
bool_t Ensure_PlayerSkillCatalog(string& OutStatus)
{
	if (!Client::CPlayerSkillCatalog::Get_Skills().empty())
	{
		OutStatus = "Using the loaded player skill catalog.";
		return true;
	}

	return Client::CPlayerSkillCatalog::Load(OutStatus);
}

// 직접 호출 · CEffect_Tool::Prepare_RecoveryPreviewTarget
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "LanceMaster", CHARACTER_CLASS_ID::GUNSLINGER → "GunSlinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* Animation_AssetName(const CHARACTER_CLASS_ID eClass)
{
	switch (eClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LanceMaster";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "GunSlinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GuardianKnight";
	case CHARACTER_CLASS_ID::END:
	default:
		return nullptr;
	}
}

// pName 항목을 Clips 끝에 추가해 수집한 순서를 보존한다.
vector<string> Collect_AnimationClipNames(const shared_ptr<Engine::CModel>& pModel)
{
	vector<string> Clips;

	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return Clips;
	}

	Clips.reserve(pModel->Get_NumAnimations());

	for (uint32_t iAnimation = 0u; iAnimation < pModel->Get_NumAnimations(); ++iAnimation)
	{
		const char* pName = pModel->Get_AnimationName(iAnimation);

		if (nullptr != pName)
		{
			Clips.emplace_back(pName);
		}
	}

	return Clips;
}

// 행동 바인딩 안의 단계별 클립을 순서대로 하나의 목록에 모아 호출자에게 전달한다.
vector<Client::ANIMATION_SKILL_CLIP> Flatten_BindingClips(const Client::ANIMATION_SKILL_BINDING& Binding)
{
	vector<Client::ANIMATION_SKILL_CLIP> Clips;

	for (const Client::ANIMATION_SKILL_STAGE& Stage : Binding.Stages)
	{
		Clips.insert(Clips.end(), Stage.Clips.begin(), Stage.Clips.end());
	}

	return Clips;
}

// string_view::npos 값이 iPayload와 같은 경우 false를 반환한다. false 값을 인자 OutImported에 기록한다.
bool Try_ParseEffectDiagnosticRow(const string_view Line, string& OutClip, bool_t& OutImported, bool_t& OutEmptyPayload)
{
	OutClip.clear();
	OutImported = false;
	OutEmptyPayload = false;

	if (Line.empty() || Line.front() != '"')
	{
		return false;
	}

	const size_t iClipEnd = Line.find('"', 1u);

	if (string_view::npos == iClipEnd || string_view::npos == Line.find(" EFFECT ", iClipEnd) ||
		string_view::npos != Line.find(" effectref=asset "))
	{
		return false;
	}

	const size_t iPayload = Line.find(" payload=\"", iClipEnd);

	if (string_view::npos == iPayload)
	{
		return false;
	}

	const size_t iValueBegin = iPayload + 10u;
	const size_t iValueEnd = Line.find('"', iValueBegin);

	if (string_view::npos == iValueEnd)
	{
		return false;
	}

	OutClip.assign(Line.substr(1u, iClipEnd - 1u));
	OutImported = string_view::npos != Line.find(" src=orig");
	OutEmptyPayload = iValueBegin == iValueEnd;

	return true;
}

// 직접 호출 · CEffect_Tool::Render_DataFiles_References(Effect_Tool_DataFiles.cpp)
// eSource의 Client::EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT 분기는 "New"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* Source_Label(const Client::EFFECT_DOCUMENT_SOURCE eSource)
{
	switch (eSource)
	{
	case Client::EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT:
		return "New";
	case Client::EFFECT_DOCUMENT_SOURCE::AUTHORED:
		return "Authored";
	case Client::EFFECT_DOCUMENT_SOURCE::IMPORTED:
		return "Imported";
	case Client::EFFECT_DOCUMENT_SOURCE::IMPORTED_REFERENCE:
		return "Imported Draft";
	case Client::EFFECT_DOCUMENT_SOURCE::MIGRATION_REFERENCE:
		return "Migration Reference";
	case Client::EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY:
		return "Assembly";
	case Client::EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT:
		return "WFX Component";
	case Client::EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM:
		return "Visual Program Copy";
	case Client::EFFECT_DOCUMENT_SOURCE::END:
	default:
		return "Invalid";
	}
}

// AssetId에 “.authored-baseline”, “.unified” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
string Unified_CandidateAssetId(const string_view AssetId)
{
	constexpr string_view LegacyToken = ".authored-baseline";
	constexpr string_view UnifiedSuffix = ".unified";
	string Candidate(AssetId);

	if (const size_t iLegacyToken = Candidate.find(LegacyToken); iLegacyToken != string::npos)
	{
		Candidate.erase(iLegacyToken, LegacyToken.size());
	}

	if (!Candidate.ends_with(UnifiedSuffix))
	{
		Candidate += UnifiedSuffix;
	}

	return Candidate;
}

// 직접 호출 · CEffect_Tool::Render_EmitterSelectionDetail(Effect_Tool_Detail.cpp)
// eProfile의 Client::EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE 분기는 "Opaque / Back / Depth Write"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* Profile_Label(const Client::EFFECT_RENDER_PROFILE eProfile)
{
	switch (eProfile)
	{
	case Client::EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE:
		return "Opaque / Back / Depth Write";
	case Client::EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ:
		return "Alpha / Two Sided / Depth Read";
	case Client::EFFECT_RENDER_PROFILE::ADDITIVE_TWO_SIDED_DEPTH_READ:
		return "Additive / Two Sided / Depth Read";
	case Client::EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ:
		return "Alpha / One Sided / Depth Read";
	case Client::EFFECT_RENDER_PROFILE::ADDITIVE_ONE_SIDED_DEPTH_READ:
		return "Additive / One Sided / Depth Read";
	case Client::EFFECT_RENDER_PROFILE::MULTIPLY_ONE_SIDED_DEPTH_READ:
		return "Multiply / One-sided / Depth read";
	case Client::EFFECT_RENDER_PROFILE::END:
	default:
		return "Invalid";
	}
}

NS_END
