#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Network/PacketType.h"
#include "Effect_Presentation.h"
#include "DirectXTK/SimpleMath.h"
#include "Effect_ManualParticleAuthoring.h"
#include "Effect_ParticleDomainAuthoring.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_Object.h"
#include "Effect_VisualProgramCorpus.h"
#include "Logic_DimensionMaster.h"
#include "Logic_LanceMaster.h"
#include "RuntimeAssetRoot.h"
#include "Model.h"
#include "Transform.h"
#include "Effect_ThumbnailCache.h"
#include "EffectAuthoringSequencer.h"
#include <bit>
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 같은 자산 ID가 다른 도메인에 있어도 현재 슬롯이 허용하는 종류만 선택한다.
static auto Find_CatalogResource(
	const auto& Catalog, const string& strAssetId, const string& strDomainId, EFFECT_RESOURCE_FILE_KIND eFileKind)
{
	// 판단 1. 조건을 만족한 시점의 반환값은 Entry이다. 끝까지 순회한 뒤의 반환값은 Catalog.end()이다.
	for (auto Entry = Catalog.begin(); Entry != Catalog.end(); ++Entry)
	{
		if (Entry->strAssetId == strAssetId && Entry->strDomainId == strDomainId && Entry->eFileKind == eFileKind)
		{
			return Entry;
		}
	}

	return Catalog.end();
}

static void Remove_SlotBindings(auto& Bindings, const string& strSlotId)
{
	// 판단 1. Bindings에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = Bindings.begin(); it != Bindings.end();)
	{
		if (it->strSlotId == strSlotId)
		{
			it = Bindings.erase(it);
			continue;
		}

		++it;
	}
}

static bool Is_NonspaceCharacter(const unsigned char Character)
{
	return 0 == std::isspace(Character);
}

// 호출 위치 · CEffect_Tool::Try_CreateMeshEffect
bool CEffect_Tool::Initialize_NewElementIdentity(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const Client::EFFECT_AUTHORING_FAMILY Family,
	const string_view DisplayName,
	Client::EFFECT_ELEMENT_DESC& Element,
	string& Error)
{
	if (!DisplayName.empty() &&
		(DisplayName.size() > 64u || std::none_of(DisplayName.begin(), DisplayName.end(), Is_NonspaceCharacter)))
	{
		Error =
			"Layer Name must contain visible text and be at most 64 UTF-8 bytes; leave it empty for an automatic name.";
		return false;
	}

	const string Prefix = string(AuthoringFamily_ElementPrefix(Family)) + "_";
	size_t Candidate = Document.Elements.size() + 1u;
	string ElementId;

	// 판단 1. Layer Name은 표시용 UTF-8 이름이다. 저장 참조는 문서 안에서 유일한 ASCII ID를
	// 따로 발급하여 한글 이름이나 같은 표시 이름이 codec의 identity 검증을 막지 않게 한다.
	do
	{
		ElementId = Prefix + std::to_string(Candidate++);
	} while (
		(ranges::find(Document.Elements, ElementId, &Client::EFFECT_ELEMENT_DESC::strElementId) !=
		 Document.Elements.end()));

	Element.strElementId = std::move(ElementId);
	Element.strDisplayName = DisplayName.empty() ? Element.strElementId : string(DisplayName);
	Error.clear();

	return true;
}

NS_END

// staged 값을 인자 destinationsCm에 기록한다.
bool EffectToolDetail::Resolve_ElectricPreviewDestinations(
	const Client::EFFECT_DOCUMENT_DESC& document, array<float3_t, 3>& destinationsCm, string& error)
{
	error.clear();

	if (document.strEffectAssetId != "effect.kouku.gate3.backstep.electric.source.aim.preview")
	{
		return false;
	}

	array<float3_t, 3> staged{};

	for (size_t branch = 0; branch < staged.size(); ++branch)
	{
		const string group = "kouku.electric.aim." + std::to_string(branch);
		const Client::EFFECT_SOURCE_TRANSFORM_NODE* flight = nullptr;
		size_t arrivals = 0;

		for (const auto& element : document.Elements)
		{
			// 판단 1. 이번 순회의 ID 기준은 group이다. element.strGroupId 값이 다르면 이 항목을 건너뛴다.
			if (element.strGroupId != group)
			{
				continue;
			}

			if (!element.SourceTransformTrack || element.SourceTransformTrack->Nodes.size() != 1)
			{
				error = "Projectile destination requires one source node per branch Element.";
				return false;
			}

			const auto& track = *element.SourceTransformTrack;
			const auto& node = track.Nodes.front();

			if (track.strSourceOccurrenceId == group + ".flight")
			{
				if (node.Position.Keys.size() != 2 || node.Position.Keys.front().fTime != 0.f ||
					node.Position.Keys.back().fTime <= 0.f)
				{
					error = "Projectile flight must keep its launch and arrival keys.";
					return false;
				}

				if (flight)
				{
					const auto& a = flight->Position.Keys.back();
					const auto& b = node.Position.Keys.back();

					if (a.fTime != b.fTime || a.vMinimum.x != b.vMinimum.x || a.vMinimum.y != b.vMinimum.y ||
						a.vMinimum.z != b.vMinimum.z)
					{
						error = "Branch flight tracks differ; restore their common destination before editing.";
						return false;
					}
				}

				flight = &node;
			}
			else if (
				track.strSourceOccurrenceId == group + ".arrival" || track.strSourceOccurrenceId == group + ".light")
			{
				if (!node.Position.Keys.empty())
				{
					error = "Arrival Elements must keep their stationary source node.";
					return false;
				}

				++arrivals;
			}
			else
			{
				error = "Unknown projectile branch role; destination change was rejected.";
				return false;
			}
		}

		// 판단 2. flight의 멤버 Position에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!flight || !arrivals)
		{
			error = "Each projectile branch requires flight and arrival Elements.";
			return false;
		}

		const auto& value = flight->Position.Keys.back().vMinimum;
		staged[branch] = {value.x, value.y, value.z};
	}

	destinationsCm = staged;

	return true;
}

// 직접 호출 · CEffect_Tool::Render_ProjectileDestinationControls(Effect_Tool_Detail.cpp)
// Client::CEffectDocumentCodec::Validate_Drawable(staged, error) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 document로 이동해 보관한다. 입력 document와 previous, error를 Resolve_ElectricPreviewDestinations에 전달한다.
bool EffectToolDetail::Change_ElectricPreviewDestination(
	Client::EFFECT_DOCUMENT_DESC& document, const size_t branch, const float3_t& destinationCm, string& error)
{
	array<float3_t, 3> previous{};

	if (!Resolve_ElectricPreviewDestinations(document, previous, error))
	{
		return false;
	}

	// 판단 1. destinationCm.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (branch >= previous.size() || !std::isfinite(destinationCm.x) || !std::isfinite(destinationCm.y) ||
		!std::isfinite(destinationCm.z))
	{
		error = "Destination must contain three finite coordinates.";
		return false;
	}

	const string group = "kouku.electric.aim." + std::to_string(branch);

	// 도착 지점과 조명도 같은 그룹이다. 발사 시각은 비행 트랙에서만 읽는다.
	const string flightId = group + ".flight";
	const Client::EFFECT_ELEMENT_DESC* pFlight = nullptr;

	for (const auto& Element : document.Elements)
	{
		if (Element.strGroupId == group && Element.SourceTransformTrack &&
			Element.SourceTransformTrack->strSourceOccurrenceId == flightId)
		{
			pFlight = &Element;
			break;
		}
	}

	// 판단 2. pFlight의 멤버 SourceTransformTrack에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pFlight)
	{
		error = "Each projectile branch requires flight and arrival Elements.";
		return false;
	}

	const auto& oldNode = pFlight->SourceTransformTrack->Nodes.front();
	const auto& start = oldNode.Position.Keys.front().vMinimum;
	const float dx = destinationCm.x - start.x, dy = destinationCm.y - start.y, dz = destinationCm.z - start.z;
	const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);

	if (!std::isfinite(distance) || distance < 1.f || distance > 5000.f)
	{
		error = "Destination must be between 0.01 m and the source 50 m range from the launch point.";
		return false;
	}

	const float arrival = distance / 7500.f;
	const float deltaTime = arrival - oldNode.Position.Keys.back().fTime;
	const float3_t delta = {
		destinationCm.x - previous[branch].x,
		destinationCm.y - previous[branch].y,
		destinationCm.z - previous[branch].z};
	auto staged = document;

	for (auto& element : staged.Elements)
	{
		// 판단 3. 이번 순회의 ID 기준은 group이다. element.strGroupId 값이 다르면 이 항목을 건너뛴다.
		if (element.strGroupId != group)
		{
			continue;
		}

		auto& track = *element.SourceTransformTrack;
		auto& node = track.Nodes.front();

		if (track.strSourceOccurrenceId == group + ".flight")
		{
			auto& key = node.Position.Keys.back();
			key.fTime = arrival;
			key.vMinimum = key.vMaximum = {destinationCm.x, destinationCm.y, destinationCm.z, 0.f};
			node.vInitialEulerDegrees.z = std::atan2(dy, dx) * 180.f / 3.14159265358979323846f;
		}
		else
		{
			node.vInitialPositionUE3Cm.x += delta.x;
			node.vInitialPositionUE3Cm.y += delta.y;
			node.vInitialPositionUE3Cm.z += delta.z;
			element.Detail.Timing.fStartDelaySeconds += deltaTime;
			element.SourcePresentation.fSourceTimeSeconds += deltaTime;
		}
	}

	if (!Client::CEffectDocumentCodec::Validate_Drawable(staged, error))
	{
		return false;
	}

	document = std::move(staged);

	return true;
}

// 0.f 값을 인자 seconds에 기록한다.
bool EffectToolDetail::Resolve_CinematicLeadingDelay(
	const Client::EFFECT_DOCUMENT_DESC& document, float& seconds, string& error)
{
	seconds = 0.f;
	error.clear();

	if (document.Elements.empty() || !document.ModelCues.empty() || document.SourceModelPreview ||
		!document.RuntimeExtensions.Is_Empty())
	{
		error =
			"Leading-delay removal requires independent map tracks without model cues, actor animation or baked history.";
		return false;
	}

	float first = numeric_limits<float>::max();

	for (const auto& element : document.Elements)
	{
		// 판단 1. element.SourceTransformTrack의 멤버 fSourceTimeOriginSeconds에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!element.SourceTransformTrack || element.SourceTransformTrack->Nodes.empty() ||
			element.ActionCueAttachment.bEnabled || element.TransformInheritance.bEnabled ||
			element.SourcePresentation.bEnabled || element.eKind == Client::EFFECT_ELEMENT_KIND::LIGHT ||
			element.eKind == Client::EFFECT_ELEMENT_KIND::SCREEN_POST)
		{
			error = "Leading-delay removal requires an independent map source track on every Element: " +
					element.strElementId;
			return false;
		}

		const float delay = element.Detail.Timing.fStartDelaySeconds;
		const float origin = element.SourceTransformTrack->fSourceTimeOriginSeconds;

		// 판단 2. delay가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(delay) || delay < 0.f || delay > 600.f || !std::isfinite(origin))
		{
			error = "Leading-delay removal rejected a non-finite source clock: " + element.strElementId;
			return false;
		}

		first = (std::min)(first, delay);
	}

	for (const auto& element : document.Elements)
	{
		if (!std::isfinite(element.SourceTransformTrack->fSourceTimeOriginSeconds + first))
		{
			error = "Leading-delay removal would overflow a source clock.";
			return false;
		}
	}

	seconds = first;

	return true;
}

// first 값이 0.f 이하인 경우 false를 반환한다. 0.f 값을 인자 removedSeconds에 기록한다.
bool EffectToolDetail::Remove_CinematicLeadingDelay(
	Client::EFFECT_DOCUMENT_DESC& document, float& removedSeconds, string& error)
{
	removedSeconds = 0.f;
	float first = 0.f;

	if (!Resolve_CinematicLeadingDelay(document, first, error))
	{
		return false;
	}

	// 판단 1. 첫 연출 지연이 이미 0이면 요소의 시각을 그대로 둔다. 공통으로 제거할 수 있는 선행 시간만 모든 요소에 동일하게 적용한다.
	if (first <= 0.f)
	{
		error = "This map Effect already starts at zero.";
		return false;
	}

	// sourceTime = localEffectTime + origin. Moving the local origin forward
	// preserves the original transform, alpha and named material curve samples.
	for (auto& element : document.Elements)
	{
		element.Detail.Timing.fStartDelaySeconds -= first;
		element.SourceTransformTrack->fSourceTimeOriginSeconds += first;
	}

	removedSeconds = first;

	return true;
}

NS_BEGIN(Client)

// 문서와 미리보기 복원이 모두 성공해야 기록을 반대쪽 스택으로 옮긴다.
void CEffect_Tool::Render_DocumentHistoryControls()
{
	const bool blocked = Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty;
	ImGui::BeginDisabled(blocked || !m_DocumentHistory.Can_Undo());

	if (ImGui::SmallButton("Undo##EffectDocument"))
	{
		const auto* pEntry = m_DocumentHistory.Prepare_Undo();

		if (pEntry && Restore_DocumentHistory(pEntry->before))
		{
			m_DocumentHistory.Finish_Undo();
		}
	}

	ImGui::EndDisabled();

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			blocked
				? "Apply or Revert the open Detail draft first; its values are preserved."
				: "Undo the last committed Effect edit, including deleted Elements and selection. Saved files stay unchanged.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(blocked || !m_DocumentHistory.Can_Redo());

	if (ImGui::SmallButton("Redo##EffectDocument"))
	{
		const auto* pEntry = m_DocumentHistory.Prepare_Redo();

		if (pEntry && Restore_DocumentHistory(pEntry->after))
		{
			m_DocumentHistory.Finish_Redo();
		}
	}

	ImGui::EndDisabled();
}

// 생성과 Change Anchor가 공유하는 실제 모델 검증이다. UI에 표시된 본 이름만으로
// 승인하지 않고 선택 당시 모델 identity/세대와 현재 finite bone transform을 함께 확인한다.
bool_t CEffect_Tool::Validate_ElementAnchorDraft(const ELEMENT_ANCHOR_DRAFT& Draft, string& Error) const
{
	Error.clear();

	if (!Draft.bBoneFollow)
	{
		return true;
	}

	const auto Model = CAnimationTargetService::Resolve_Model();

	// 판단 1. Model의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Model || Draft.strBoneName.empty())
	{
		Error = "Load an Animation model and select one of its actual bones before Bone Follow.";
		return false;
	}

	if (Draft.pOwnerModel.lock() != Model ||
		Draft.iTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		Draft.strOwnerAssetName != CAnimationTargetService::Resolve_AssetName())
	{
		Error = "The Owner model changed. Select the bone again on the current model.";
		return false;
	}

	float4x4_t AnchorWorld{};

	if (!Model->Has_Bone(Draft.strBoneName.c_str()) ||
		!CAnimationTargetService::Resolve_AnchorTransform(Draft.strBoneName.c_str(), &AnchorWorld))
	{
		Error = "The selected bone cannot be resolved on the current Owner model.";
		return false;
	}

	for (const auto& Row : AnchorWorld.m)
	{
		for (const float Value : Row)
		{
			// 판단 2. Value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(Value))
			{
				Error = "The selected bone transform is invalid; the current Effect was preserved.";
				return false;
			}
		}
	}

	return true;
}

// Element ID가 확정된 staging 복사본에만 부착을 적용한다. 새 Particle의 Follow 기본값과
// 기존 Particle의 emission 공간 편집은 구분해 기존 저장값을 자동으로 바꾸지 않는다.
// 호출 위치 · CEffect_Tool::Try_CreateElementDraft
bool_t CEffect_Tool::Try_ApplyElementAnchorDraft(
	const ELEMENT_ANCHOR_DRAFT& Draft, EFFECT_ELEMENT_DESC& Element, const bool_t bNewElement, string& Error) const
{
	Error.clear();

	if (!Can_EditElementFollowAttachment(Element))
	{
		if (!Draft.bBoneFollow)
		{
			return true; // source-bound seed의 attachment는 그 원본 계약이 계속 소유한다.
		}

		Error = "This source/carrier Element keeps its original attachment.";
		return false;
	}

	if (!Validate_ElementAnchorDraft(Draft, Error))
	{
		return false;
	}

	if (!Draft.bBoneFollow)
	{
		Element.ActionCueAttachment = {};
		return true;
	}

	auto& Attachment = Element.ActionCueAttachment;
	Attachment.bEnabled = true;
	Attachment.bFollow = true;
	// 판단 1. 이 선택은 Animation owner의 본이다. 이전 내부 ModelCue owner로 다시 resolve하지 않는다.
	Attachment.strModelCueId.clear();
	Attachment.strSourceAnchorSlotId = Draft.strBoneName;
	Attachment.strRuntimeAnchorSlotId = Element.strElementId;
	Attachment.strRuntimeBoneName = Draft.strBoneName;
	Attachment.fSnapshotRootSourceBasisYawDegrees = 0.f;

	if (bNewElement && Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		Element.Detail.Particle.bLocalSpace = true;
	}

	return true;
}

static char Normalize_PatternCharacter(unsigned char character)
{
	return std::isalnum(character) ? static_cast<char>(std::tolower(character)) : '-';
}

// All Effects와 Detail의 생성 명령. 안전한 고유 ID를 정하고 기존 NEW_DOCUMENT 경로로 commit한다.
bool_t CEffect_Tool::Try_CreateManualEffect(const VALTAN_PATTERN_VIEW* pattern)
{
	if (Has_UnsavedWork() || Has_ClassMovieContext() || !m_AllEffectsView.NewManualEffectName[0] ||
		m_ValtanPatternProductUnlinkOperation.has_value())
	{
		m_strDocumentStatus = "Enter an Effect name and save or explicitly discard current edits before Create Effect.";
		return false;
	}

	if (pattern && (!Can_MutateValtanView(m_eValtanPatternTreeAdmission) || !Is_ValtanAllEffectsPattern(*pattern) ||
					pattern->strPatternId != m_strSelectedValtanPatternId))
	{
		m_strDocumentStatus = "Refresh and select one current Valtan Pattern before Create Effect.";
		return false;
	}

	const string PatternId = pattern ? pattern->strPatternId : string{};
	const bool_t bValtan = pattern != nullptr || m_AllEffectsView.bNewEffectValtanOwner;
	const bool_t bKouku = !bValtan && m_AllEffectsView.bNewEffectKoukuOwner;
	const int32_t iKoukuGate = m_AllEffectsView.iNewEffectKoukuGate + 1;

	// 생성 창에서 고정한 보스와 분류를 ID와 저장 소속에 함께 사용한다.
	// 잘못된 관문은 기존 문서를 바꾸기 전에 거부한다.
	const string Parent = bValtan  ? CEffectAuthoringResourceTree::Valtan_CreationParent(PatternId)
						  : bKouku ? CEffectAuthoringResourceTree::Kouku_CreationParent(iKoukuGate)
								   : string{};
	int32_t iVerifiedKoukuGate = 0;

	if (bKouku && (!CEffectAuthoringResourceTree::Try_ParseKoukuCreationParent(Parent, iVerifiedKoukuGate) ||
				   iVerifiedKoukuGate != iKoukuGate))
	{
		m_strDocumentStatus = "Select Gate 1, Gate 2, Gate 3 or Common before Create Effect.";
		return false;
	}

	string VerifiedPattern;

	if (bValtan && !CEffectAuthoringResourceTree::Try_ParseValtanCreationParent(Parent, VerifiedPattern))
	{
		m_strDocumentStatus = "The selected Pattern cannot form a valid saved creation folder.";
		return false;
	}

	string prefix = bValtan ? "effect.valtan.manual." : "effect.user.manual.";

	if (bKouku)
	{
		constexpr array<string_view, 4u> Gates = {"gate1", "gate2", "gate3", "common"};
		prefix = "effect.koukusaydon." + string(Gates[static_cast<size_t>(iKoukuGate - 1)]) + ".manual.";
	}

	if (pattern)
	{
		string patternName = pattern->strPatternId;
		std::transform(patternName.begin(), patternName.end(), patternName.begin(), Normalize_PatternCharacter);
		prefix += patternName.substr(0u, 48u) + ".";
	}

	string assetId;

	for (uint32_t attempt = 0u; attempt < 1024u; ++attempt)
	{
		assetId =
			prefix + std::to_string(GetTickCount64()) + "." + std::to_string(++m_AllEffectsView.iManualEffectSerial);

		const std::filesystem::path path =
			CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"Authored" / (assetId + ".effect.json"));
		error_code error;
		const bool exists = !path.empty() && std::filesystem::exists(path, error);

		if (path.empty() || error)
		{
			m_strDocumentStatus = "Create Effect could not verify its new authored destination.";
			return false;
		}

		if (!exists && !CEffectCatalog::Contains(assetId))
		{
			break;
		}

		assetId.clear();
	}

	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (assetId.empty())
	{
		m_strDocumentStatus = "Create Effect could not allocate an unused Effect ID.";
		return false;
	}

	Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), assetId);
	Copy_Buffer(m_NewDisplayName.data(), m_NewDisplayName.size(), m_AllEffectsView.NewManualEffectName.data());

	if (!Try_CreateDocument())
	{
		return false;
	}

	Reset_MeshAuthoringDraft();

	// 판단 2. 메모리 문서와 제작 소속만 선택한다. 파일/폴더는 Save, 실제 cue는 Workbench가 따로 저장한다.
	if (bValtan || bKouku)
	{
		m_Sequencer.strAuthoringParentId = Parent;
		m_Sequencer.AuthoringParents
			[std::to_string(static_cast<int>(EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)) + ":" + assetId] = Parent;
		Select_AuthoringDomain(bKouku ? "KoukuSaydon" : "Valtan");
		m_AllEffectsView.bRevealCreatedEffect = true;

		if (bValtan)
		{
			m_strSelectedValtanPatternId = PatternId;
			m_SelectedValtanPatternEffect.reset();
		}
	}

	m_AllEffectsView.search[0] = '\0';

	if (pattern)
	{
		Select_AuthoringDomain("Valtan");
		m_strValtanPatternEffectStatus =
			"Created " + string(m_AllEffectsView.NewManualEffectName.data()) + " for " + PatternId +
			". Choose Animation and Element resources; Save Changes, then Add Saved Effect to Pattern.";
	}

	return true;
}

bool_t CEffect_Tool::Try_CreateDocument()
{
	// 판단 1. 새 문서는 새 timeline owner를 가진다. 이전 Animation/Camera/Effect 편집은
	// 문서 commit 전에 보호하고, clean한 이전 문서의 행을 새 제작에 이어 붙이지 않는다.
	if (m_Sequencer.pSequencer &&
		!m_Sequencer.pSequencer->Can_OpenEffectTimeline({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_NewAssetId.data()}))
	{
		m_strDocumentStatus = m_Sequencer.pSequencer->Status();
		return false;
	}

	if (Has_ClassMovieContext())
	{
		m_strDocumentStatus =
			"End Movie Editing before creating a new Effect. Save Changes updates the current Movie Effect.";
		return false;
	}

	if (Has_UnsavedWork())
	{
		m_strDocumentStatus = "Save or explicitly discard the active Effect changes first.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Document;
	Document.iFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	Document.strEffectAssetId = m_NewAssetId.data();
	Document.strDisplayName = m_NewDisplayName.data();

	if (Document.strDisplayName.empty())
	{
		Document.strDisplayName = Document.strEffectAssetId;
	}

	string Error;

	// 판단 2. CEffectDocumentCodec::Validate_Drawable도 Document를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CEffectDocumentCodec::Validate(Document, Error))
	{
		m_strDocumentStatus = Error;
		return false;
	}

	string DrawableError;
	const bool_t bDrawable = CEffectDocumentCodec::Validate_Drawable(Document, DrawableError);
	const std::filesystem::path ExistingPath = CEffectCatalog::Get_DirectAuthoredPath(Document.strEffectAssetId);

	if (ExistingPath.empty() || std::filesystem::is_regular_file(ExistingPath))
	{
		m_strDocumentStatus = ExistingPath.empty()
								  ? "New Effect path escaped Data/Effects/Authored."
								  : "New refuses an existing Effect ID; load that file or choose another ID.";
		return false;
	}

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_ElementPreview())
	{
		m_Sequencer.pSequencer->Stop();
	}

	m_MarkedElementIds.clear();
	Release_WorldPreview(true);
	Clear_ProductCuePreview();
	// 이전 Product의 별도 애니메이션 시계는 새 문서에 이어 붙이지 않는다.
	Reset_SynchronizedAnimationSequence();
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;
	m_Sequencer.KoukuPatternPreviewContext.reset();
	m_Sequencer.strKoukuPatternPreviewStatus.clear();
	Clear_DocumentHistory();
	m_ActiveDocument = std::move(Document);
	m_bMarkedElementIdsNeedPrune = true;
	m_ActiveRegistryBoundTestProvenance.reset();
	Set_ActiveDocumentDrawableStatus(bDrawable, std::move(DrawableError));
	m_ActiveDocumentPath.clear();
	m_strActiveDocumentBaselineCanonical.clear();
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT;
	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	m_strActiveValtanPatternDraftId.clear();
	m_eActiveValtanPatternDraftPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_ModelCueDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::NONE;
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_EffectDetail.strSelectedModelCueId.clear();
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.strPreviewIsolationModelCueId.clear();
	m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_bDocumentDirty = true;
	m_bActiveDocumentMatchesRuntime = false;
	m_Preview.fTimeSeconds = 0.f;
	Recalculate_PreviewDuration();
	m_strDocumentStatus =
		"Created a new Current Effect in memory. Create an Element, bind WModel/DDS slots, tune Details, then use Save Changes.";

	// 판단 3. 빈 문서는 하나의 root Effect box로 시작한다. Element 생성은 이 문서 내부만
	// 바꾸며, Animation Append 이후의 전체 시간은 각 occurrence 끝의 최댓값이다.
	if (m_Sequencer.pSequencer && !m_Sequencer.pSequencer->Initialize_EffectTimeline(
									  {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId},
									  1000u,
									  false))
	{
		m_strDocumentStatus += " Timeline: " + m_Sequencer.pSequencer->Status();
		return false;
	}

	return true;
}

bool_t CEffect_Tool::Try_CreateElementDraft()
{
	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before creating another Element.";
		return false;
	}

	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value() || (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource &&
										  EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource))
	{
		m_strElementStatus = "Create or open one editable Current Effect before creating an Element.";
		return false;
	}

	if (m_bOccurrenceTuningDirty)
	{
		m_strElementStatus = "Save the occurrence tuning artifact before editing Current Effect.";
		return false;
	}

	const EFFECT_AUTHORING_FAMILY eFamily = m_eSelectedAuthoringFamily;
	const bool_t bImportedSeed = m_SourceElementPresetSelection.has_value();
	const bool_t bPreserveSourceRuntime = bImportedSeed && m_SourceElementPresetSelection->bPreserveSourceRuntime;

	if (bImportedSeed && m_SourceElementPresetSelection->strSourceEffectAssetId == ARTIST_F_VISUAL_PROGRAM_ASSET_ID &&
		m_ActiveDocument->strEffectAssetId != ARTIST_F_UNIFIED_EFFECT_ASSET_ID)
	{
		m_strElementStatus =
			"Artist F Track A Seed belongs to the Artist F Editable Skill Effect. Open that parent before Create Element.";
		return false;
	}

	const EFFECT_ELEMENT_KIND eKind = AuthoringFamily_Kind(eFamily);

	if (!AuthoringFamily_CanCreate(eFamily) || EFFECT_ELEMENT_KIND::END == eKind)
	{
		m_strElementStatus =
			"Select one drawable Element Type. Presentation Light and Screen Post creation requires source-backed materialization.";
		return false;
	}

	if (EFFECT_AUTHORING_FAMILY::MESH_PARTICLE == eFamily &&
		nullptr == Find_Binding(m_MeshAuthoringDraft, EFFECT_MESH_SHAPE_SLOT_ID))
	{
		m_strElementStatus = "Choose a WModel seed before creating Mesh Particle so its Family remains stable.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	EFFECT_ELEMENT_DESC Element = m_MeshAuthoringDraft;
	Element.eKind = eKind;
	Element.strGroupId = "manual.hit1";

	if (!bPreserveSourceRuntime)
	{
		Element.Renderer = {};
		Element.strSourceNode.clear();
		Element.SourceRecipe = {};
		Element.SourcePresentation = {};
	}
	else
	{
		// Bone FOLLOW와 source emitter는 같은 모델/clip, 공통 system 값이 있어야
		// 원본과 같은 고정 스텝 이력을 만든다. 기존 다른 문맥은 덮어쓰지 않는다.
		const auto& Source = m_SourceElementPresetSelection->SourceRuntimeDocument;

		if (!Source || !Source->SourceModelPreview || Source->Elements.size() != 1u)
		{
			m_strElementStatus = "Reload the Source Element before Create Element.";
			return false;
		}

		// 판단 2. 기존 v13 Element 값은 유지하고 새 RuntimeCarrier가 요구하는 저장 schema만
		// v15로 올린다. 전체 staged 문서는 아래 기존 commit 검증을 다시 거친다.
		if (Source->iLoadedFormatVersion == EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION)
		{
			Staged.iLoadedFormatVersion = EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION;
		}

		if (Staged.SourceModelPreview && Staged.SourceModelPreview != Source->SourceModelPreview)
		{
			m_strElementStatus =
				"Current Effect uses another model animation; create a separate Effect for this source.";
			return false;
		}

		const auto& A = Staged.ParticleSystem;
		const auto& B = Source->ParticleSystem;

		if (!Staged.Elements.empty() &&
			(A.fUniformScaleMultiplier != B.fUniformScaleMultiplier || A.fYawOffsetDegrees != B.fYawOffsetDegrees ||
			 A.fDirectionYawDegrees != B.fDirectionYawDegrees ||
			 A.fInitialSpeedMultiplier != B.fInitialSpeedMultiplier))
		{
			m_strElementStatus = "Source Element requires matching Effect-level Particle System controls.";
			return false;
		}

		if (Staged.Elements.empty())
		{
			Staged.ParticleSystem = Source->ParticleSystem;
			Staged.fBloomIntensity = Source->fBloomIntensity;
		}

		Staged.SourceModelPreview = Source->SourceModelPreview;
	}

	if (!bImportedSeed)
	{
		Element.ActionCueAttachment = {};
		Element.TransformInheritance = {};
		Element.Detail.Mesh.vSourceTypeDataRotationDegrees = {};
		Element.Material.strTemplateId = string(EFFECT_STANDARD_MATERIAL_TEMPLATE_ID);
		Element.Material.eRenderProfile = EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ;
		Element.Material.strSourceMaterialPath.clear();
		Element.Material.SourceMaterial = {};
		Element.Material.Execution = {};
		Element.Detail.Mesh.bUseModelMaterial = false;
	}

	if (EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind && !bImportedSeed &&
		Element.Detail.Particle.fSpawnRatePerSecond <= 0.f && 0u == Element.Detail.Particle.iBurstCount &&
		Element.Detail.Particle.fFixedCenterSpacingWorldUnits <= 0.f)
	{
		Element.Detail.Particle.iMaxParticles = 1u;
		Element.Detail.Particle.iBurstCount = 1u;
		Element.Detail.Particle.vLifeTimeSeconds = {1.f, 1.f};

		if (Element.Detail.Particle.vStartSize.x <= 0.f || Element.Detail.Particle.vStartSize.y <= 0.f)
		{
			Element.Detail.Particle.vStartSize = {1.f, 1.f};
		}
	}

	if (EFFECT_ELEMENT_KIND::TRAIL == Element.eKind && !bImportedSeed && !m_NewElementAnchorDraft.bBoneFollow &&
		std::abs(Element.Detail.Transform.vVelocityPerSecond.x) <= 1e-6f &&
		std::abs(Element.Detail.Transform.vVelocityPerSecond.y) <= 1e-6f &&
		std::abs(Element.Detail.Transform.vVelocityPerSecond.z) <= 1e-6f)
	{
		Element.Detail.Transform.vVelocityPerSecond = {1.f, 0.f, 0.f};
	}

	if (!Initialize_NewElementIdentity(Staged, eFamily, m_NewElementId.data(), Element, m_strElementStatus))
	{
		return false;
	}

	set<string> Slots;

	for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
	{
		// 판단 3. Slots의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Slots.insert(Binding.strSlotId).second || !Slot_Allowed(Element, Binding.strSlotId) ||
			!AuthoringFamily_AllowsSlot(eFamily, Binding.strSlotId))
		{
			m_strElementStatus = "Create Element rejected a duplicate or unsupported resource slot.";
			return false;
		}
	}

	// 판단 4. 본 선택 검증과 부착 적용은 아직 공개되지 않은 candidate에만 수행한다.
	// 실패하면 문서/선택/dirty 상태는 그대로이며, 성공한 완성본만 codec transaction에 제출한다.
	if (!bPreserveSourceRuntime &&
		!Try_ApplyElementAnchorDraft(m_NewElementAnchorDraft, Element, true, m_strElementStatus))
	{
		return false;
	}

	// Root Trail의 가시성 기본 이동은 본 궤적을 기록하는 새 Follow Trail에 더하지 않는다.
	if (!bImportedSeed && Element.eKind == EFFECT_ELEMENT_KIND::TRAIL && m_NewElementAnchorDraft.bBoneFollow)
	{
		Element.Detail.Transform.vVelocityPerSecond = {};
	}

	// 판단 5. 빈 입자/리본은 공통 의미 입력으로 바로 편집 가능한 기존 simulation을 준비한다.
	// 원본 seed의 recipe와 사용자가 정한 합성 순서는 그대로 유지한다.
	if (!bImportedSeed &&
		(eFamily == EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE || eFamily == EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON))
	{
		// 판단 5-1. Staged.Elements.push_back도 Element를 사용하므로 먼저 Try_EnableParticleDomainAuthoring의 결과를 확인한다.
		// 이 경우에는 false를 반환한다.
		if (!Try_EnableParticleDomainAuthoring(Element, m_strElementStatus))
		{
			return false;
		}

		Staged.iLoadedFormatVersion = EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION;
	}

	Staged.Elements.push_back(Element);

	if (!Try_CommitDocument(std::move(Staged)))
	{
		return false;
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_MeshAuthoringDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::ELEMENT;
	m_EffectDetail.strSelectedElementId = Element.strElementId;
	m_EffectDetail.strSelectedElementGroupId = Element.strGroupId;
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();

	const bool_t bHasMesh = nullptr != Find_Binding(Element, EFFECT_MESH_SHAPE_SLOT_ID);

	m_ResourceBrowser.strSelectedResourceSlotId = AuthoringFamily_RequiresMesh(eFamily) && !bHasMesh
													  ? string(EFFECT_MESH_SHAPE_SLOT_ID)
													  : string(EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId);
	m_ResourceBrowser.eResourceLibraryFileKind = Slot_FileKind(Element, m_ResourceBrowser.strSelectedResourceSlotId);
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_NewElementId[0u] = '\0';

	// 현재 문서의 timeline이 있으면 별도 World preview 시계를 만들지 않는다.
	// 활성 재생은 Try_CommitDocument가 같은 box를 갱신하고, idle 상태는 명시 Play를 기다린다.
	if (m_bActiveDocumentDrawable &&
		(!m_Sequencer.pSequencer || !m_Sequencer.pSequencer->Uses_Resource(
										{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId})))
	{
		Start_WorldPreviewFromBeginning();
	}

	m_strElementStatus = "Created one unsaved " + string(AuthoringFamily_Label(eFamily)) +
						 " Element in Current Effect. Bind WModel/DDS slots and tune Details, then use Save Changes.";

	if (bImportedSeed && !m_bActiveDocumentDrawable)
	{
		m_strElementStatus +=
			" The Track A data was normalized to the standard renderer and needs a generic slot binding before preview: " +
			m_strActiveDocumentDrawableError;
	}

	m_strDocumentStatus = "Current Effect has unsaved Element changes; no Data File was written.";

	return true;
}

// 시험 재생 또는 저장에 실패했을 때 복원할 값만 이번 생성 호출이 끝날 때까지 소유한다.
struct CEffect_Tool::CREATION_PREVIEW final
{
	optional<EFFECT_PRODUCT_PREVIEW> ProductPreview{};
	optional<VALTAN_PRODUCT_PREVIEW> ValtanProductPreview{};
	optional<EFFECT_DOCUMENT_DESC> SourcePreviewDocument{};
	bool_t bReconstructedSource{};
	string strIsolationElement{};
	string strIsolationGroup{};
	EFFECT_PREVIEW_FILTER ePreviewFilter{};
	f32_t fPreviewTimeSeconds{};
	f32_t fPreviewDurationSeconds{};
	uint32_t iValtanWorldOwnerStageDurationMs{};
	uint32_t iValtanReferenceEffectStartMs{};
	bool_t bPreviewPlaying{};
	bool_t bPreviewVisibleRequested{};
	float4x4_t ProductCueSnapshotRoot{};
	bool_t bProductCueSnapshotCaptured{};
	f32_t fProductCueActionFacingYawDegrees{};
	bool_t bProductCueActionFacingCaptured{};
};

CEffect_Tool::CREATION_PREVIEW CEffect_Tool::Capture_CreationPreview() const
{
	CREATION_PREVIEW Previous;
	Previous.ProductPreview = m_ProductPreview;
	Previous.ValtanProductPreview = m_ValtanProductPreview;
	Previous.SourcePreviewDocument = m_SourcePreviewDocument;
	Previous.bReconstructedSource = m_bReconstructedSourceRuntimeActive;
	Previous.strIsolationElement = m_Preview.strPreviewIsolationElementId;
	Previous.strIsolationGroup = m_Preview.strPreviewIsolationGroupId;
	Previous.ePreviewFilter = m_Preview.eFilter;
	Previous.fPreviewTimeSeconds = m_Preview.fTimeSeconds;
	Previous.fPreviewDurationSeconds = m_Preview.fDurationSeconds;
	Previous.iValtanWorldOwnerStageDurationMs = m_iValtanWorldOwnerStageDurationMs;
	Previous.iValtanReferenceEffectStartMs = m_iValtanReferenceEffectStartMs;
	Previous.bPreviewPlaying = m_Preview.bPlaying;
	Previous.bPreviewVisibleRequested = m_Preview.bPreviewVisibleRequested;
	Previous.ProductCueSnapshotRoot = m_ProductCueSnapshotRoot;
	Previous.bProductCueSnapshotCaptured = m_bProductCueSnapshotCaptured;
	Previous.fProductCueActionFacingYawDegrees = m_fProductCueActionFacingYawDegrees;
	Previous.bProductCueActionFacingCaptured = m_bProductCueActionFacingCaptured;

	return Previous;
}

bool CEffect_Tool::Restore_CreationPreview(const CREATION_PREVIEW& Previous, string& strError)
{
	m_ProductPreview = Previous.ProductPreview;
	m_ValtanProductPreview = Previous.ValtanProductPreview;
	m_SourcePreviewDocument = Previous.SourcePreviewDocument;
	m_Preview.strPreviewIsolationElementId = Previous.strIsolationElement;
	m_Preview.strPreviewIsolationGroupId = Previous.strIsolationGroup;
	m_Preview.eFilter = Previous.ePreviewFilter;
	m_Preview.fTimeSeconds = Previous.fPreviewTimeSeconds;
	m_Preview.fDurationSeconds = Previous.fPreviewDurationSeconds;
	m_iValtanWorldOwnerStageDurationMs = Previous.iValtanWorldOwnerStageDurationMs;
	m_iValtanReferenceEffectStartMs = Previous.iValtanReferenceEffectStartMs;
	Reset_ProductCueSnapshot();

	if (!Previous.bReconstructedSource)
	{
		if (m_ValtanProductPreview.has_value())
		{
			return Restore_ValtanProductPreviewPlayback(
				m_ValtanProductPreview,
				Previous.fPreviewTimeSeconds,
				Previous.fPreviewDurationSeconds,
				Previous.bPreviewPlaying,
				Previous.bPreviewVisibleRequested,
				Previous.ProductCueSnapshotRoot,
				Previous.bProductCueSnapshotCaptured,
				strError);
		}
		else
		{
			m_ProductCueSnapshotRoot = Previous.ProductCueSnapshotRoot;
			m_bProductCueSnapshotCaptured = Previous.bProductCueSnapshotCaptured;
			m_fProductCueActionFacingYawDegrees = Previous.fProductCueActionFacingYawDegrees;
			m_bProductCueActionFacingCaptured = Previous.bProductCueActionFacingCaptured;
			Synchronize_LoadedSkillPreview();
		}
	}

	return true;
}

void CEffect_Tool::Restore_CreationIsolation(const CREATION_PREVIEW& Previous)
{
	if (!Previous.strIsolationElement.empty())
	{
		Try_SetVisualPreviewOccurrenceIsolation(Previous.strIsolationElement);
		return;
	}

	if (Previous.strIsolationGroup.empty())
	{
		return;
	}

	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection =
		nullptr == pObject ? nullptr : pObject->Get_SourceVisualProgramProjection();
	const shared_ptr<const EFFECT_VISUAL_PROGRAM> Program =
		nullptr == pProjection ? nullptr : CEffectCatalog::Find_VisualProgram(pProjection->Get_EffectAssetId());

	// 판단 1. 원래 선택이 개별 요소가 아닌 계열이면 현재 투영의 프로그램에서 그 계열을 다시 찾아야 한다. 프로그램이 없을 때 다른 계열을 임의로 고르지 않는다.
	if (nullptr == Program)
	{
		return;
	}

	for (int32_t iFamily = 0; iFamily < static_cast<int32_t>(EFFECT_VISUAL_PROGRAM_FAMILY::END); ++iFamily)
	{
		const EFFECT_VISUAL_PROGRAM_FAMILY eFamily = static_cast<EFFECT_VISUAL_PROGRAM_FAMILY>(iFamily);

		if (Previous.strIsolationGroup == VisualProgramFamilyLabel(eFamily))
		{
			Try_SetVisualPreviewFamilyIsolation(*Program, eFamily);
			return;
		}
	}
}

void CEffect_Tool::Restore_CreationPlayback(const CREATION_PREVIEW& Previous)
{
	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. pObject의 멤버 Set_SampleTime에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pObject)
	{
		return;
	}

	if (Previous.bReconstructedSource)
	{
		Seek_ReconstructedSourceRuntimeTimeline(Previous.fPreviewTimeSeconds);
	}
	else
	{
		m_Preview.fTimeSeconds = Previous.fPreviewTimeSeconds;
		pObject->Set_SampleTime(Resolve_EffectSampleTime(Previous.fPreviewTimeSeconds));
	}

	m_Preview.bPlaying = Previous.bPreviewPlaying;
	m_Preview.bPreviewVisibleRequested = Previous.bPreviewVisibleRequested;
	pObject->Set_Playing(Previous.bPreviewPlaying);
	pObject->Set_Visible(Previous.bPreviewVisibleRequested && Is_ProductCueVisible(Previous.fPreviewTimeSeconds));
	Set_SynchronizedAnimationPaused(!Previous.bPreviewPlaying);
}

// 리소스 카탈로그 준비 상태를 확인하고 수동 메시 이펙트 저작 데이터를 구성한다. 제품 사용에 필요한 바인딩 안내를 상태에 남긴다.
bool_t CEffect_Tool::Try_CreateMeshEffect(const bool_t bAddToCurrentEffect)
{
	if ((!m_ResourceBrowser.bResourceCatalogRefreshAttempted && !Refresh_ResourceCatalog()) ||
		(m_ResourceBrowser.bResourceCatalogRefreshAttempted &&
		 m_ResourceBrowser.ResourceCatalogByDomain.end() ==
			 m_ResourceBrowser.ResourceCatalogByDomain.find(m_DataFilesWindow.strSelectedDomainId) &&
		 !Refresh_ResourceCatalogDomain(m_DataFilesWindow.strSelectedDomainId, false)))
	{
		return false;
	}

	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (bAddToCurrentEffect &&
		(!m_ActiveDocument.has_value() || (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource &&
										   EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource)))
	{
		m_strElementStatus = "Add to Current Effect requires one open authored Effect.";
		return false;
	}

	const string strTargetEffectId =
		bAddToCurrentEffect ? m_ActiveDocument->strEffectAssetId : string(m_NewAssetId.data());

	// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strTargetEffectId.empty())
	{
		m_strElementStatus = "Enter an Effect Name before creating the authored Effect.";
		return false;
	}

	const EFFECT_AUTHORING_FAMILY eAuthoringFamily = m_eSelectedAuthoringFamily;
	const EFFECT_ELEMENT_KIND eElementKind = AuthoringFamily_Kind(eAuthoringFamily);

	if (!AuthoringFamily_CanCreate(eAuthoringFamily) || EFFECT_ELEMENT_KIND::END == eElementKind)
	{
		m_strElementStatus =
			"Select one drawable authoring family. Presentation Light and Screen Post creation requires source-backed materialization.";
		return false;
	}

	const bool_t bUsesActiveDocument = bAddToCurrentEffect;

	if (!bUsesActiveDocument && Has_UnsavedWork())
	{
		m_strElementStatus = "Save or discard the different active Effect before creating this named Data File.";
		return false;
	}

	if (m_ActiveDocument.has_value() && m_ActiveDocument->strEffectAssetId == strTargetEffectId && !bUsesActiveDocument)
	{
		m_strElementStatus =
			"Imported/runtime Effects are read-only; enter a unique Effect Name for the authored Data File.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged;

	if (bUsesActiveDocument)
	{
		Staged = *m_ActiveDocument;

		if (m_EffectDetail.bParticleSystemDraftDirty)
		{
			Apply_ParticleSystemDraft(Staged);
		}

		if (m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(Staged))
		{
			m_strElementStatus =
				"The open Detail draft no longer matches its Element; the authoring transaction preserved all data.";
			return false;
		}
	}
	else
	{
		Staged.iFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
		Staged.strEffectAssetId = strTargetEffectId;
	}

	const string strRequestedDisplayName = m_NewDisplayName.data();

	if (!bUsesActiveDocument && !strRequestedDisplayName.empty())
	{
		Staged.strDisplayName = strRequestedDisplayName;
	}
	else if (Staged.strDisplayName.empty())
	{
		Staged.strDisplayName = strTargetEffectId;
	}

	EFFECT_ELEMENT_DESC Element = m_MeshAuthoringDraft;
	Element.eKind = eElementKind;
	Element.Renderer = {};

	if (Element.Material.strTemplateId.empty())
	{
		Element.Material.strTemplateId = string(EFFECT_STANDARD_MATERIAL_TEMPLATE_ID);
	}

	Element.strGroupId = "manual.hit1";
	Element.strSourceNode.clear();
	Element.SourceRecipe = {};
	Element.SourcePresentation = {};
	Element.ActionCueAttachment = {};
	Element.TransformInheritance = {};
	Element.Detail.Mesh.vSourceTypeDataRotationDegrees = {};

	if (!Initialize_NewElementIdentity(Staged, eAuthoringFamily, m_NewElementId.data(), Element, m_strElementStatus))
	{
		return false;
	}

	const EFFECT_RESOURCE_BINDING_DESC* pMesh = Find_Binding(Element, EFFECT_MESH_SHAPE_SLOT_ID);
	const EFFECT_RESOURCE_BINDING_DESC* pBase = Find_Binding(Element, EFFECT_STANDARD_MATERIAL_INPUTS[0u].strSlotId);
	const bool_t bUnsafeBase = nullptr != pBase && Is_UnsafeEffectBaseTextureAssetId(pBase->strAssetId);
	const bool_t bRequiresMesh = AuthoringFamily_RequiresMesh(eAuthoringFamily);

	if (nullptr == pBase || bUnsafeBase || (bRequiresMesh && nullptr == pMesh))
	{
		m_strElementStatus =
			bRequiresMesh
				? "Mesh and Mesh Particle require one WModel Mesh and one safe 2D Base texture."
				: "Sprite, Sprite Particle, Local Decal, and Trail / Ribbon require one safe 2D Base texture.";
		return false;
	}

	set<string> Slots;

	for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
	{
		// 판단 3. Slots의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Slots.insert(Binding.strSlotId).second || !Slot_Allowed(Element, Binding.strSlotId) ||
			!AuthoringFamily_AllowsSlot(eAuthoringFamily, Binding.strSlotId))
		{
			m_strElementStatus = "Create Effect rejected a duplicate or unsupported resource slot.";
			return false;
		}

		const EFFECT_RESOURCE_FILE_KIND eExpected = Slot_FileKind(Element, Binding.strSlotId);
		const auto CatalogEntry = Find_CatalogResource(
			m_ResourceBrowser.Catalog,
			Binding.strAssetId,
			m_DataFilesWindow.strSelectedDomainId,
			eExpected);

		// 판단 4. m_ResourceBrowser.Catalog의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (CatalogEntry == m_ResourceBrowser.Catalog.end())
		{
			m_strElementStatus = "Create Effect preserved the draft: a resource left the active domain or file kind.";
			return false;
		}
	}

	Staged.Elements.push_back(Element);

	string Error;

	// 판단 5. CEffectDocumentCodec::Validate_Drawable도 Staged를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectDocumentCodec::Validate(Staged, Error))
	{
		m_strElementStatus = Error;
		return false;
	}

	string DrawableError;

	if (!CEffectDocumentCodec::Validate_Drawable(Staged, DrawableError))
	{
		m_strElementStatus = "The authoring transaction rejected a non-drawable Element: " + DrawableError;
		return false;
	}

	const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(strTargetEffectId);

	if (Path.empty())
	{
		m_strElementStatus = "Effect Name escaped Data/Effects/Authored.";
		return false;
	}

	if (!bUsesActiveDocument && std::filesystem::is_regular_file(Path))
	{
		m_strElementStatus = "That Effect Name already exists in Data Files; load it before adding another layer.";
		return false;
	}

	if (bUsesActiveDocument && EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource &&
		std::filesystem::is_regular_file(Path))
	{
		m_strElementStatus = "The new Effect Name appeared on disk; Create Effect preserved it and refused overwrite.";
		return false;
	}

	const CREATION_PREVIEW Previous = Capture_CreationPreview();
	string ValtanRestoreError;

	Clear_ProductCuePreview();
	m_iValtanWorldOwnerStageDurationMs = Previous.iValtanWorldOwnerStageDurationMs;
	m_iValtanReferenceEffectStartMs = Previous.iValtanReferenceEffectStartMs;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;

	if (!Stage_WorldPreview(Staged))
	{
		const string StageError = m_Preview.strStatus;
		const bool_t bRestored = Restore_CreationPreview(Previous, ValtanRestoreError);

		m_strElementStatus =
			"Element preview failed; the active Document, Data File, and builder were preserved: " + StageError +
			(bRestored ? string{} : " Previous exact Valtan preview rollback failed: " + ValtanRestoreError);
		return false;
	}

	const string_view strExpectedCanonical =
		bUsesActiveDocument && EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource
			? string_view(m_strActiveDocumentBaselineCanonical)
			: string_view{};

	if (!CEffectDocumentCodec::Save_AtomicIfUnchanged(Path, Staged, strExpectedCanonical, Error))
	{
		const bool_t bRestored = Restore_CreationPreview(Previous, ValtanRestoreError);

		if (bRestored && Previous.ValtanProductPreview.has_value())
		{
			/* The exact helper already re-staged the Valtan document, sample,
			   root, visibility, and held animation pose. */
		}
		else if (bRestored && Previous.bReconstructedSource)
		{
			Try_StartArtist31470FullPreview();
			Restore_CreationIsolation(Previous);
			Restore_CreationPlayback(Previous);
		}
		else if (bRestored && m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value())
		{
			Stage_WorldPreview(*m_SourcePreviewDocument, true);
			Restore_CreationIsolation(Previous);
			Restore_CreationPlayback(Previous);
		}
		else if (bRestored && m_ActiveDocument.has_value())
		{
			if (m_bActiveDocumentDrawable)
			{
				Stage_WorldPreview(*m_ActiveDocument);
				Restore_CreationPlayback(Previous);
			}
			else
			{
				Release_WorldPreview(true);
			}
		}
		else if (bRestored)
		{
			Release_WorldPreview(true);
		}

		m_strElementStatus =
			bRestored ? "Element save failed; previous Document and preview were restored: " + Error
					  : "Element save failed and the previous exact Valtan preview could not be restored: " + Error +
							" Rollback failed: " + ValtanRestoreError;
		return false;
	}

	if (bUsesActiveDocument)
	{
		Begin_DocumentHistory();
	}
	else
	{
		Clear_DocumentHistory();
	}

	m_ActiveDocument = std::move(Staged);
	m_bMarkedElementIdsNeedPrune = true;
	Set_ActiveDocumentDrawableStatus(true, {});
	m_ActiveDocumentPath = Path;
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::AUTHORED;

	if (!bUsesActiveDocument)
	{
		m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	}

	m_strActiveDocumentBaselineCanonical = CEffectDocumentCodec::Serialize(*m_ActiveDocument);
	m_bDocumentDirty = false;
	m_bActiveDocumentMatchesRuntime = false;
	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_ModelCueDraft();

	const string strCreatedElementId = Element.strElementId;

	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::ELEMENT;
	m_EffectDetail.strSelectedElementId = strCreatedElementId;
	m_EffectDetail.strSelectedElementGroupId = Element.strGroupId;
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_eSelectedEffectType = Element.eKind;
	m_ResourceBrowser.strSelectedResourceSlotId =
		bRequiresMesh ? string(EFFECT_MESH_SHAPE_SLOT_ID) : string(EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId);
	m_ResourceBrowser.eResourceLibraryFileKind =
		bRequiresMesh ? EFFECT_RESOURCE_FILE_KIND::MODEL : EFFECT_RESOURCE_FILE_KIND::TEXTURE;
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_DataFilesWindow.strSelectedAssetId = strTargetEffectId;
	m_DataFilesWindow.strSelectedElementId.clear();
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_NewElementId[0u] = '\0';
	Recalculate_PreviewDuration();
	Synchronize_LoadedSkillPreview();
	Start_WorldPreviewFromBeginning();
	Refresh_RuntimeEquivalence();
	Refresh_DataFiles();
	Refresh_AllEffects();
	m_strElementStatus = string(bUsesActiveDocument ? "Added one " : "Created one ") +
						 AuthoringFamily_Label(eAuthoringFamily) +
						 " Element and saved the Effect atomically; builder selections were preserved.";
	m_strDocumentStatus =
		"Saved Authored atomically: " + Path.string() +
		" Live preview is active; add an exact EffectCatalog direct row and gameplay cue before Product use.";

	return true;
}

// pSelected가 null인 경우 또는 m_ActiveDocument가 설정되지 않은 경우 false를 반환한다.
bool_t CEffect_Tool::Try_UseSelectedElementAsAuthoringPreset()
{
	const EFFECT_ELEMENT_DESC* pSelected = Find_SelectedElement();

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (nullptr == pSelected || !m_ActiveDocument.has_value())
	{
		m_strElementStatus = "Select one drawable Element before using a preset.";
		return false;
	}

	SOURCE_ELEMENT_PRESET_SELECTION Selection;
	Selection.strSourceEffectAssetId = m_ActiveDocument->strEffectAssetId;
	Selection.strTargetElementId = pSelected->strElementId;
	Selection.strSourceRecordId = pSelected->strSourceNode.empty() ? pSelected->strElementId : pSelected->strSourceNode;
	Selection.strSourceFamily = AuthoringFamily_Label(Resolve_AuthoringFamily(*pSelected));

	return Try_StageElementAsAuthoringPreset(*m_ActiveDocument, pSelected->strElementId, std::move(Selection));
}

// m_MeshAuthoringDraft.ResourceBindings에서 strSlotId 값이 m_ResourceBrowser.s와 일치하는 항목을 찾는다.
bool_t CEffect_Tool::Try_BindMeshAuthoringResource(const string& strAssetId)
{
	if (!m_bMeshAuthoringDraftInitialized)
	{
		Reset_MeshAuthoringDraft();
	}

	if (!Slot_Allowed(m_MeshAuthoringDraft, m_ResourceBrowser.strSelectedResourceSlotId) ||
		!AuthoringFamily_AllowsSlot(m_eSelectedAuthoringFamily, m_ResourceBrowser.strSelectedResourceSlotId))
	{
		m_ResourceBrowser.strStatus = "Select Mesh, Base, Noise, Mask, Emissive, or Dissolve first.";
		return false;
	}

	const EFFECT_RESOURCE_FILE_KIND eExpectedKind =
		Slot_FileKind(m_MeshAuthoringDraft, m_ResourceBrowser.strSelectedResourceSlotId);
	const auto CatalogEntry = Find_CatalogResource(
		m_ResourceBrowser.Catalog,
		strAssetId,
		m_DataFilesWindow.strSelectedDomainId,
		eExpectedKind);

	if (CatalogEntry == m_ResourceBrowser.Catalog.end() && !Is_AuthoringWorldResource(strAssetId, eExpectedKind))
	{
		m_ResourceBrowser.strStatus = "The selected resource is outside the active domain or file kind.";
		return false;
	}

	const bool_t bBaseSlot =
		m_ResourceBrowser.strSelectedResourceSlotId == EFFECT_STANDARD_MATERIAL_INPUTS[0u].strSlotId;
	const bool_t bNoiseSlot =
		m_ResourceBrowser.strSelectedResourceSlotId == EFFECT_STANDARD_MATERIAL_INPUTS[1u].strSlotId;

	if ((bBaseSlot || bNoiseSlot) && Is_UnsafeEffectBaseTextureAssetId(strAssetId))
	{
		m_ResourceBrowser.strStatus = bBaseSlot
										  ? "Base rejects blank/normal/bump textures."
										  : "Noise rejects normal data without source Material distortion evidence.";
		return false;
	}

	auto Binding = ranges::find(
		m_MeshAuthoringDraft.ResourceBindings,
		m_ResourceBrowser.strSelectedResourceSlotId,
		&EFFECT_RESOURCE_BINDING_DESC::strSlotId);

	// 판단 1. m_MeshAuthoringDraft.ResourceBindings의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는
	// m_MeshAuthoringDraft.ResourceBindings에 결과를 추가한다.
	if (Binding == m_MeshAuthoringDraft.ResourceBindings.end())
	{
		m_MeshAuthoringDraft.ResourceBindings.push_back({m_ResourceBrowser.strSelectedResourceSlotId, strAssetId});
	}
	else
	{
		Binding->strAssetId = strAssetId;
	}

	m_ResourceBrowser.strStatus = "Selected " + strAssetId + " for " +
								  Slot_Label(m_MeshAuthoringDraft, m_ResourceBrowser.strSelectedResourceSlotId) + ".";

	return true;
}

// m_ResourceBrowser.strSelectedResourceAssetId에 보관한 항목을 비운다.
bool_t CEffect_Tool::Try_ClearMeshAuthoringSlot()
{
	if (!m_bMeshAuthoringDraftInitialized ||
		!Slot_Allowed(m_MeshAuthoringDraft, m_ResourceBrowser.strSelectedResourceSlotId) ||
		!AuthoringFamily_AllowsSlot(m_eSelectedAuthoringFamily, m_ResourceBrowser.strSelectedResourceSlotId))
	{
		return false;
	}

	Remove_SlotBindings(m_MeshAuthoringDraft.ResourceBindings, m_ResourceBrowser.strSelectedResourceSlotId);
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_ResourceBrowser.strStatus = "Cleared the selected Element Authoring slot.";

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다. CopiedMarks의 내용을 m_MarkedElementIds로 이동해 보관한다. CEffectDocumentCodec::Build_DuplicatedAuthoredElements에 Targets, Staged, DuplicateIds를 인자로 전달한다.
bool_t CEffect_Tool::Try_DuplicateSelectedElement()
{
	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before duplicating Elements.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() ||
		(EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource &&
		 EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource) ||
		(m_MarkedElementIds.empty() && m_EffectDetail.strSelectedElementId.empty()))
	{
		m_strElementStatus = "Open an authored Effect and select or mark Elements to duplicate.";
		return false;
	}

	const vector<string> Targets = m_MarkedElementIds.empty()
									   ? vector<string>{m_EffectDetail.strSelectedElementId}
									   : vector<string>(m_MarkedElementIds.begin(), m_MarkedElementIds.end());
	EFFECT_DOCUMENT_DESC Staged;
	unordered_map<string, string> DuplicateIds;
	string Error;

	// 판단 2. copyIds.push_back도 DuplicateIds를 사용하므로 먼저 Build_DuplicatedAuthoredElements의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!CEffectDocumentCodec::Build_DuplicatedAuthoredElements(
			*m_ActiveDocument,
			Targets,
			Staged,
			DuplicateIds,
			Error))
	{
		m_strElementStatus = Error;
		return false;
	}

	bool independentGroup = true;

	for (const auto& id : Targets)
	{
		const auto& Elements = m_ActiveDocument->Elements;
		const auto element = ranges::find(Elements, id, &EFFECT_ELEMENT_DESC::strElementId);

		// 판단 3. Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (element == Elements.end() || !Is_ManualElementGroupMember(*element))
		{
			independentGroup = false;
			break;
		}
	}

	if (independentGroup)
	{
		vector<string> copyIds;

		// 판단 4. copyIds에 넣을 값은 Targets의 각 항목에서 가져온다.
		for (const auto& id : Targets)
		{
			copyIds.push_back(DuplicateIds.at(id));
		}

		string groupId;

		if (!Create_IndependentElementGroup(Staged, copyIds, groupId, Error))
		{
			m_strElementStatus = Error;
			return false;
		}
	}

	const auto OpenCopy = DuplicateIds.find(m_EffectDetail.strSelectedElementId);
	const string DuplicateId = OpenCopy == DuplicateIds.end() ? DuplicateIds.at(Targets.front()) : OpenCopy->second;
	const auto SelectedDuplicate = ranges::find(Staged.Elements, DuplicateId, &EFFECT_ELEMENT_DESC::strElementId);
	const string SelectedGroupId = SelectedDuplicate->strGroupId;
	const EFFECT_ELEMENT_KIND eSelectedKind = SelectedDuplicate->eKind;
	const string SelectedSlotId = Default_SlotId(eSelectedKind);
	const EFFECT_RESOURCE_FILE_KIND eSelectedFileKind = Slot_FileKind(*SelectedDuplicate, SelectedSlotId);
	set<string, std::less<>> CopiedMarks;

	for (const auto& [SourceId, CopyId] : DuplicateIds)
	{
		CopiedMarks.insert(CopyId);
	}

	const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;

	if (EFFECT_PREVIEW_FILTER::SOLO_SELECTED == m_Preview.eFilter ||
		EFFECT_PREVIEW_FILTER::MUTE_SELECTED == m_Preview.eFilter)
	{
		m_Preview.strPreviewIsolationElementId = DuplicateId;
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
		return false;
	}

	Reset_DetailDraft();
	m_MarkedElementIds = std::move(CopiedMarks);
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::ELEMENT;
	m_EffectDetail.strSelectedElementId = DuplicateId;
	m_EffectDetail.strSelectedElementGroupId = SelectedGroupId;
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_eSelectedEffectType = eSelectedKind;
	m_ResourceBrowser.strSelectedResourceSlotId = SelectedSlotId;
	m_ResourceBrowser.eResourceLibraryFileKind = eSelectedFileKind;
	m_ResourceBrowser.strSelectedResourceAssetId.clear();

	if (m_bActiveDocumentDrawable && m_Preview.bPreviewVisibleRequested &&
		(!m_Sequencer.pSequencer || !m_Sequencer.pSequencer->Uses_Resource(
										{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId})))
	{
		Start_WorldPreviewFromBeginning();
	}

	m_strElementStatus =
		"Duplicated " + std::to_string(DuplicateIds.size()) +
		" Element(s); timing, material, resources, attachment, and source recipe were preserved. Copies remain marked.";
	m_strDocumentStatus = "Current Effect has " + std::to_string(DuplicateIds.size()) +
						  " unsaved duplicated Element(s); no Data File was written.";

	return true;
}

// 직접 호출 · CEffect_Tool::Render_ActiveAuthoredEffectTree(Effect_Tool_ResourceBrowser.cpp)
// -1 값이 iDirection와 다른 경우 그리고 1 값이 iDirection와 다른 경우 false를 반환한다.
bool_t CEffect_Tool::Try_MoveSelectedElement(const int32_t iDirection)
{
	if (-1 != iDirection && 1 != iDirection)
	{
		m_strElementStatus = "Element order move requires exactly Up or Down.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before moving an Element.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() ||
		(EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource &&
		 EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource) ||
		EFFECT_DETAIL_SELECTION::ELEMENT != m_EffectDetail.eSelection || m_EffectDetail.strSelectedElementId.empty() ||
		!m_MarkedElementIds.empty())
	{
		m_strElementStatus = "Open an authored Effect and select exactly one Element to move.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	const auto Selected =
		ranges::find(Staged.Elements, m_EffectDetail.strSelectedElementId, &EFFECT_ELEMENT_DESC::strElementId);

	// 판단 2. Staged.Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Selected == Staged.Elements.end())
	{
		m_strElementStatus = "The selected stable Element no longer exists in Current Effect.";
		return false;
	}

	const EFFECT_AUTHORING_FAMILY eSelectedFamily = Resolve_AuthoringFamily(*Selected);
	auto SwapWith = Staged.Elements.end();

	if (iDirection < 0)
	{
		for (auto Candidate = Selected; Candidate != Staged.Elements.begin();)
		{
			--Candidate;

			if (Resolve_AuthoringFamily(*Candidate) == eSelectedFamily)
			{
				SwapWith = Candidate;
				break;
			}
		}
	}
	else
	{
		for (auto Candidate = std::next(Selected); Candidate != Staged.Elements.end(); ++Candidate)
		{
			if (Resolve_AuthoringFamily(*Candidate) == eSelectedFamily)
			{
				SwapWith = Candidate;
				break;
			}
		}
	}

	if (SwapWith == Staged.Elements.end())
	{
		m_strElementStatus = iDirection < 0 ? "The selected Element is already first in its Family order."
											: "The selected Element is already last in its Family order.";
		return false;
	}

	std::iter_swap(Selected, SwapWith);

	if (!Try_CommitDocument(std::move(Staged)))
	{
		return false;
	}

	if (m_bActiveDocumentDrawable && m_Preview.bPreviewVisibleRequested)
	{
		Start_WorldPreviewFromBeginning();
	}

	m_strElementStatus = "Moved '" + m_EffectDetail.strSelectedElementId + (iDirection < 0 ? "' Up" : "' Down") +
						 " within its Family order. Stable IDs and Element payloads were preserved.";
	m_strDocumentStatus = "Current Effect has an unsaved Element order change; no Data File was written.";

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다. Remove_CinematicLeadingDelay에 staged, removed, error를 인자로 전달한다.
bool_t CEffect_Tool::Try_RemoveCinematicLeadingDelay()
{
	if (!m_ActiveDocument || (m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
							  m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		m_strElementStatus = "Open an authored Current Effect before removing its leading delay.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply the open Detail edits before removing the whole Effect's leading delay.";
		return false;
	}

	EFFECT_DOCUMENT_DESC staged = *m_ActiveDocument;
	float removed = 0.f;
	string error;

	// 판단 1. 미적용 상세 초안이 없을 때 문서 사본에서 지연을 제거한다. 문서 반영이 성공한 뒤에만 시퀀서와 표시 중인 미리보기를 다시 맞춘다.
	if (!Remove_CinematicLeadingDelay(staged, removed, error))
	{
		m_strElementStatus = std::move(error);
		return false;
	}

	if (!Try_CommitDocument(std::move(staged)))
	{
		return false;
	}

	Reset_DetailDraft();

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active())
	{
		m_Sequencer.pSequencer->Stop();
	}

	if (m_bActiveDocumentDrawable && m_Preview.bPreviewVisibleRequested)
	{
		Start_WorldPreviewFromBeginning();
	}

	ostringstream status;
	status
		<< std::fixed << std::setprecision(3) << "Removed " << removed
		<< " s of leading delay. Relative emission and source motion/material timing are preserved. Use Save Changes, then place the Effect on the Sequencer timeline.";
	m_strElementStatus = m_strDocumentStatus = status.str();

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다. m_MarkedElementIds에 보관한 항목을 비운다.
bool_t CEffect_Tool::Try_DeleteSelectedElement()
{
	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before deleting an Element.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || (m_MarkedElementIds.empty() && m_EffectDetail.strSelectedElementId.empty()))
	{
		m_strElementStatus = "Select one Element to delete.";
		return false;
	}

	/* Marked rows are the delete set when there are any; otherwise the single
       open Element stays the target so every existing caller behaves the same. */
	const set<string, std::less<>> Targets =
		m_MarkedElementIds.empty() ? set<string, std::less<>>{m_EffectDetail.strSelectedElementId} : m_MarkedElementIds;

	if (Targets.size() >= m_ActiveDocument->Elements.size())
	{
		m_strElementStatus = "Deleting every Element would leave no drawable Effect; keep at least one.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	// 남길 요소를 원래 순서대로 모아 한 번에 지운다.
	auto NewEnd = Staged.Elements.begin();

	for (auto it = Staged.Elements.begin(); it != Staged.Elements.end(); ++it)
	{
		if (Targets.contains(it->strElementId))
		{
			continue;
		}

		if (NewEnd != it)
		{
			*NewEnd = std::move(*it);
		}

		++NewEnd;
	}

	// 판단 2. Staged.Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (NewEnd == Staged.Elements.end())
	{
		return false;
	}

	const size_t iRemovedCount = static_cast<size_t>(std::distance(NewEnd, Staged.Elements.end()));
	Staged.Elements.erase(NewEnd, Staged.Elements.end());

	// Keep selection and marks until the document/preview transaction succeeds.
	const auto previousIsolationIds = m_Preview.PreviewIsolationElementIds;
	const auto previousIsolationFamily = m_Preview.ePreviewIsolationAuthoringFamily;
	auto& IsolationIds = m_Preview.PreviewIsolationElementIds;
	IsolationIds.clear();

	// 판단 3. IsolationIds에 넣을 값은 previousIsolationIds의 각 항목에서 가져온다.
	for (const auto& id : previousIsolationIds)
	{
		if (!Targets.contains(id))
		{
			IsolationIds.push_back(id);
		}
	}

	const EFFECT_PREVIEW_FILTER ePreviousFilter = m_Preview.eFilter;

	if (!previousIsolationIds.empty() && m_Preview.PreviewIsolationElementIds.empty() &&
		m_Preview.strPreviewIsolationGroupId.empty() &&
		(m_Preview.eFilter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP ||
		 m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP))
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	}

	const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousIsolationGroup = m_Preview.strPreviewIsolationGroupId;

	// The last member of a family can be deleted while its Solo filter is set.
	// Do not send an empty filtered document to the preview transaction.
	if (m_Preview.eFilter == EFFECT_PREVIEW_FILTER::SOLO_AUTHORING_FAMILY &&
		ranges::find(Staged.Elements, m_Preview.ePreviewIsolationAuthoringFamily, Resolve_AuthoringFamily) ==
			Staged.Elements.end())
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
		m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;
	}

	if (!m_Preview.strPreviewIsolationElementId.empty() &&
		(ranges::find(Staged.Elements, m_Preview.strPreviewIsolationElementId, &EFFECT_ELEMENT_DESC::strElementId) ==
		 Staged.Elements.end()))
	{
		m_Preview.strPreviewIsolationElementId.clear();

		if (EFFECT_PREVIEW_FILTER::SOLO_SELECTED == m_Preview.eFilter ||
			EFFECT_PREVIEW_FILTER::MUTE_SELECTED == m_Preview.eFilter)
		{
			m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
		}
	}

	if (!m_Preview.strPreviewIsolationGroupId.empty() &&
		(ranges::find(Staged.Elements, m_Preview.strPreviewIsolationGroupId, &EFFECT_ELEMENT_DESC::strGroupId) ==
		 Staged.Elements.end()))
	{
		m_Preview.strPreviewIsolationGroupId.clear();

		if (EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP == m_Preview.eFilter ||
			EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP == m_Preview.eFilter)
		{
			m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
		}
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		m_Preview.eFilter = ePreviousFilter;
		m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
		m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
		m_Preview.PreviewIsolationElementIds = previousIsolationIds;
		m_Preview.ePreviewIsolationAuthoringFamily = previousIsolationFamily;
		return false;
	}

	m_MarkedElementIds.clear();
	Reset_DetailDraft();
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_strElementStatus = 1u == iRemovedCount ? "Deleted the selected Element."
											 : "Deleted " + std::to_string(iRemovedCount) + " marked Elements.";

	return true;
}

// 적용되지 않은 상세 편집이 있으면 삭제를 거부한다. 전체 시각 레이어를 비울 때 기존 초안이 조용히 손실되지 않게 한다.
bool_t CEffect_Tool::Try_ClearElements()
{
	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before clearing Elements.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	Staged.Elements.clear();

	const EFFECT_PREVIEW_FILTER ePreviousFilter = m_Preview.eFilter;
	const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousIsolationGroup = m_Preview.strPreviewIsolationGroupId;

	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();

	if (EFFECT_PREVIEW_FILTER::SOLO_SELECTED == m_Preview.eFilter ||
		EFFECT_PREVIEW_FILTER::MUTE_SELECTED == m_Preview.eFilter ||
		EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP == m_Preview.eFilter ||
		EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP == m_Preview.eFilter)
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		m_Preview.eFilter = ePreviousFilter;
		m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
		m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
		return false;
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::NONE;
	m_strElementStatus = "Cleared all visual layers.";

	return true;
}

bool CEffect_Tool::Has_SameDomain(
	const EFFECT_RESOURCE_DOMAIN_CATALOG& Left, const EFFECT_RESOURCE_DOMAIN_CATALOG& Right)
{
	return Left.strDomainId == Right.strDomainId;
}

// StagedDomains가 비어 있는 경우 false를 반환한다. StagedDomains의 내용을 m_ResourceBrowser.Domains로 이동해 보관한다. StagedDomains 항목을 strDomainId 값의 오름차순으로 정렬한다.
bool_t CEffect_Tool::Refresh_ResourceCatalog()
{
	m_ResourceBrowser.bResourceCatalogRefreshAttempted = true;

	const std::filesystem::path Root = CRuntimeAssetRoot::Get();

	const std::filesystem::path EffectRoot = Root / L"Effect";
	error_code Error;

	if (!std::filesystem::is_directory(EffectRoot, Error) || Error)
	{
		m_ResourceBrowser.strStatus = "Resources/Effect is unavailable at '" + EffectRoot.generic_string() + "'.";
		return false;
	}

	vector<EFFECT_RESOURCE_DOMAIN_CATALOG> StagedDomains;

	for (std::filesystem::directory_iterator
			 Iterator(EffectRoot, std::filesystem::directory_options::skip_permission_denied, Error),
		 End;
		 Iterator != End;
		 Iterator.increment(Error))
	{
		if (Error)
		{
			m_ResourceBrowser.strStatus = "Unable to enumerate Resources/Effect categories: " + Error.message();
			return false;
		}

		error_code EntryError;

		if (!Iterator->is_directory(EntryError) || EntryError)
		{
			continue;
		}

		const string DomainId = Iterator->path().filename().string();

		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (DomainId.empty())
		{
			continue;
		}

		const auto Cached = m_ResourceBrowser.ResourceDomainCatalogById.find(DomainId);

		// 판단 2. Cached가 m_ResourceBrowser.ResourceDomainCatalogById의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Cached != m_ResourceBrowser.ResourceDomainCatalogById.end())
		{
			StagedDomains.push_back(Cached->second);
		}
		else
		{
			EFFECT_RESOURCE_DOMAIN_CATALOG Domain;
			Domain.strDomainId = DomainId;
			StagedDomains.push_back(std::move(Domain));
		}
	}

	if (Error)
	{
		m_ResourceBrowser.strStatus = "Unable to enumerate Resources/Effect categories: " + Error.message();
		return false;
	}

	ranges::sort(StagedDomains, {}, &EFFECT_RESOURCE_DOMAIN_CATALOG::strDomainId);
	StagedDomains.erase(std::unique(StagedDomains.begin(), StagedDomains.end(), Has_SameDomain), StagedDomains.end());

	if (StagedDomains.empty())
	{
		m_ResourceBrowser.strStatus = "Resources/Effect contains no authoring category folders.";
		return false;
	}

	m_ResourceBrowser.Domains = std::move(StagedDomains);

	const auto SelectedDomain = ranges::find(
		m_ResourceBrowser.Domains,
		m_DataFilesWindow.strSelectedDomainId,
		&EFFECT_RESOURCE_DOMAIN_CATALOG::strDomainId);

	if (SelectedDomain == m_ResourceBrowser.Domains.end())
	{
		const char* pPreferredDomain = Resource_DomainId(m_AllEffectsView.playerClass);
		const auto Preferred = nullptr == pPreferredDomain ? m_ResourceBrowser.Domains.end()
														   : ranges::find(
																 m_ResourceBrowser.Domains,
																 pPreferredDomain,
																 &EFFECT_RESOURCE_DOMAIN_CATALOG::strDomainId);

		m_DataFilesWindow.strSelectedDomainId =
			(Preferred == m_ResourceBrowser.Domains.end() ? m_ResourceBrowser.Domains.front() : *Preferred).strDomainId;
		Copy_Buffer(m_ResourceBrowser.ResourceCategory.data(), m_ResourceBrowser.ResourceCategory.size(), "All");
		m_ResourceBrowser.strSelectedResourceAssetId.clear();
	}

	return Refresh_ResourceCatalogDomain(m_DataFilesWindow.strSelectedDomainId, true);
}

static char Lowercase_Character(const char Character)
{
	return static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));
}

bool CEffect_Tool::Has_SameAsset(const EFFECT_RESOURCE_CATALOG_ENTRY& Left, const EFFECT_RESOURCE_CATALOG_ENTRY& Right)
{
	return Left.strAssetId == Right.strAssetId;
}

// 호출 위치 · CEffect_Tool::Try_CreateMeshEffect
// strDomainId가 비어 있는 경우 false를 반환한다. Extension가 ".dds"인 분기에서는 eKind에 EFFECT_RESOURCE_FILE_KIND::TEXTURE를 기록한다.
bool_t CEffect_Tool::Refresh_ResourceCatalogDomain(const string& strDomainId, const bool_t bForceRefresh)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strDomainId.empty())
	{
		m_ResourceBrowser.strStatus = "Select one Resources/Effect category before loading files.";
		return false;
	}

	const auto DomainIterator =
		ranges::find(m_ResourceBrowser.Domains, strDomainId, &EFFECT_RESOURCE_DOMAIN_CATALOG::strDomainId);

	// 판단 2. m_ResourceBrowser.Domains의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (DomainIterator == m_ResourceBrowser.Domains.end())
	{
		m_ResourceBrowser.strStatus = "Resources/Effect/" + strDomainId + " is not an available authoring category.";
		return false;
	}

	if (!bForceRefresh &&
		m_ResourceBrowser.ResourceCatalogByDomain.end() != m_ResourceBrowser.ResourceCatalogByDomain.find(strDomainId))
	{
		return Activate_ResourceCatalogDomain(strDomainId);
	}

	const std::filesystem::path Root = CRuntimeAssetRoot::Get();

	const std::filesystem::path DomainRoot = Root / L"Effect" / std::filesystem::path(strDomainId);
	error_code Error;

	if (!std::filesystem::is_directory(DomainRoot, Error) || Error)
	{
		m_ResourceBrowser.strStatus =
			"Resources/Effect/" + strDomainId + " is unavailable at '" + DomainRoot.generic_string() + "'.";
		return false;
	}

	vector<EFFECT_RESOURCE_CATALOG_ENTRY> Staged;

	for (std::filesystem::recursive_directory_iterator
			 Iterator(DomainRoot, std::filesystem::directory_options::skip_permission_denied, Error),
		 End;
		 Iterator != End;
		 Iterator.increment(Error))
	{
		if (Error)
		{
			m_ResourceBrowser.strStatus = "Unable to scan Resources/Effect/" + strDomainId + ": " + Error.message();
			return false;
		}

		error_code EntryError;

		if (!Iterator->is_regular_file(EntryError) || EntryError)
		{
			continue;
		}

		string Extension = Iterator->path().extension().string();
		std::transform(Extension.begin(), Extension.end(), Extension.begin(), Lowercase_Character);
		EFFECT_RESOURCE_FILE_KIND eKind = EFFECT_RESOURCE_FILE_KIND::END;

		if (".dds" == Extension)
		{
			eKind = EFFECT_RESOURCE_FILE_KIND::TEXTURE;
		}
		else if (".wmodel" == Extension)
		{
			eKind = EFFECT_RESOURCE_FILE_KIND::MODEL;
		}
		else
		{
			continue;
		}

		const std::filesystem::path Relative = Iterator->path().lexically_relative(Root);
		const std::filesystem::path DomainRelative = Iterator->path().lexically_relative(DomainRoot);

		if (Relative.empty() || DomainRelative.empty())
		{
			continue;
		}

		const std::filesystem::path CategoryPath = DomainRelative.parent_path();
		const string Category = CategoryPath.empty() ? "Root" : CategoryPath.generic_string();
		Staged.push_back({Relative.generic_string(), strDomainId, Category, eKind});
	}

	if (Error)
	{
		m_ResourceBrowser.strStatus = "Unable to scan Resources/Effect/" + strDomainId + ": " + Error.message();
		return false;
	}

	ranges::sort(Staged, {}, &EFFECT_RESOURCE_CATALOG_ENTRY::strAssetId);
	Staged.erase(std::unique(Staged.begin(), Staged.end(), Has_SameAsset), Staged.end());

	array<set<string>, static_cast<size_t>(EFFECT_RESOURCE_FILE_KIND::END)> StagedCategorySets;

	for (set<string>& Categories : StagedCategorySets)
	{
		Categories.insert("All");
	}

	EFFECT_RESOURCE_DOMAIN_CATALOG StagedDomain;
	StagedDomain.strDomainId = strDomainId;

	for (const EFFECT_RESOURCE_CATALOG_ENTRY& Entry : Staged)
	{
		const size_t iKind = static_cast<size_t>(Entry.eFileKind);
		StagedCategorySets[iKind].insert(Entry.strCategory);
		++StagedDomain.ResourceCounts[iKind];
	}

	for (size_t iKind = 0u; iKind < StagedCategorySets.size(); ++iKind)
	{
		StagedDomain.Categories[iKind].assign(StagedCategorySets[iKind].begin(), StagedCategorySets[iKind].end());
	}

	m_ResourceBrowser.ResourceCatalogByDomain[strDomainId] = std::move(Staged);
	m_ResourceBrowser.ResourceDomainCatalogById[strDomainId] = StagedDomain;
	*DomainIterator = std::move(StagedDomain);

	if (!Activate_ResourceCatalogDomain(strDomainId))
	{
		return false;
	}

	m_ResourceBrowser.strStatus = "Loaded Resources/Effect/" + strDomainId + ": " +
								  std::to_string(m_ResourceBrowser.Catalog.size()) +
								  " supported DDS/WModel files. Other categories remain unloaded.";

	return true;
}

// Cached 값이 m_ResourceBrowser.ResourceCatalogByDomain.end()와 같은 경우 false를 반환한다. m_ResourceBrowser.VisibleResourceIndices에 보관한 항목을 비운다.
bool_t CEffect_Tool::Activate_ResourceCatalogDomain(const string& strDomainId)
{
	const auto Cached = m_ResourceBrowser.ResourceCatalogByDomain.find(strDomainId);

	// 판단 1. m_ResourceBrowser.ResourceCatalogByDomain의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Cached == m_ResourceBrowser.ResourceCatalogByDomain.end())
	{
		m_ResourceBrowser.strStatus = "Resources/Effect/" + strDomainId + " has not been loaded.";
		return false;
	}

	m_ResourceBrowser.Catalog = Cached->second;
	++m_ResourceBrowser.iResourceCatalogRevision;

	if (0u == m_ResourceBrowser.iResourceCatalogRevision)
	{
		m_ResourceBrowser.iResourceCatalogRevision = 1u;
	}

	m_ResourceBrowser.iResourceViewRevision = UINT64_MAX;
	m_ResourceBrowser.VisibleResourceIndices.clear();
	m_pThumbnailCache->Invalidate(m_ResourceBrowser.iResourceCatalogRevision);

	return true;
}

// strDomainId가 비어 있는 경우 이 단계에서 반환한다. 입력 strDomainId와 false를 Refresh_ResourceCatalogDomain에 전달한다.
void CEffect_Tool::Select_AuthoringDomain(const string& strDomainId)
{
	if (strDomainId.empty())
	{
		return;
	}

	const bool_t bSelectionChanged = m_DataFilesWindow.strSelectedDomainId != strDomainId;

	if (bSelectionChanged)
	{
		m_DataFilesWindow.strSelectedDomainId = strDomainId;
		Copy_Buffer(m_ResourceBrowser.ResourceCategory.data(), m_ResourceBrowser.ResourceCategory.size(), "All");
		m_ResourceBrowser.strSelectedResourceAssetId.clear();
		m_ResourceBrowser.iResourceViewRevision = UINT64_MAX;
	}

	if (!m_ResourceBrowser.bResourceCatalogRefreshAttempted)
	{
		m_ResourceBrowser.strStatus =
			"Resource browser category selected: " + strDomainId + ". Files load when Resource Library opens.";
		return;
	}

	if (!bSelectionChanged &&
		m_ResourceBrowser.ResourceCatalogByDomain.end() != m_ResourceBrowser.ResourceCatalogByDomain.find(strDomainId))
	{
		return;
	}

	// 판단 1. 도메인 선택이 그대로일 때는 불필요한 재조회를 피한다. 새 자원 목록을 불러오지 못해도 작성 중인 요소와 슬롯 연결을 버리지 않는다.
	if (!Refresh_ResourceCatalogDomain(strDomainId, false))
	{
		return;
	}

	m_ResourceBrowser.strStatus += " The Element draft and its bound slots were preserved.";
}

// 직접 호출 · CEffect_Tool::Render_AllEffects_ShowCategory(Effect_Tool_AllEffects.cpp)
// pDomainId가 null인 경우 false를 반환한다.
bool_t CEffect_Tool::Select_AuthoringDomainForClass(const CHARACTER_CLASS_ID eClass)
{
	const char* pDomainId = Resource_DomainId(eClass);

	if (nullptr == pDomainId)
	{
		return false;
	}

	if (!m_ResourceBrowser.bResourceCatalogRefreshAttempted)
	{
		Select_AuthoringDomain(pDomainId);
		return true;
	}

	const auto Domain =
		ranges::find(m_ResourceBrowser.Domains, pDomainId, &EFFECT_RESOURCE_DOMAIN_CATALOG::strDomainId);

	// 판단 1. m_ResourceBrowser.Domains의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Domain == m_ResourceBrowser.Domains.end())
	{
		m_ResourceBrowser.strStatus = string("Resources/Effect/") + pDomainId +
									  " is not available; the previous authoring category was preserved.";
		return false;
	}

	Select_AuthoringDomain(Domain->strDomainId);

	return true;
}

static bool Is_UnboundTexture(const EFFECT_NAMED_TEXTURE_DESC& Slot)
{
	return Slot.strAssetId.empty();
}

static bool Is_UnboundLane(const EFFECT_MATERIAL_TEXTURE_LANE_DESC& Lane)
{
	return Lane.strAssetId.empty();
}

bool_t CEffect_Tool::Try_BindResource(const string& strAssetId)
{
	if (m_ActiveDocument && m_EffectDetail.ElementDraft &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId &&
		Is_ManualParticleElement(*m_EffectDetail.ElementDraft) && !m_ActiveDocument->bSourceContract &&
		(m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT ||
		 m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED))
	{
		// 수동 입자도 표준 표면의 base/noise/mask와 typed texture lane을 사용한다.
		// 선택한 슬롯의 자원만 후보에 바꾸며 sampler·채널·기존 override 기준값은 보존한다.
		EFFECT_ELEMENT_DESC Candidate = *m_EffectDetail.ElementDraft;
		auto* Texture = Find_SourceMaterialTexture(Candidate, m_ResourceBrowser.strSelectedResourceSlotId);
		auto* MaterialLane = Find_MaterialExecutionLane(Candidate, m_ResourceBrowser.strSelectedResourceSlotId);
		const auto Binding = ranges::find(
			Candidate.ResourceBindings,
			m_ResourceBrowser.strSelectedResourceSlotId,
			&EFFECT_RESOURCE_BINDING_DESC::strSlotId);
		const bool_t bTemplateTextureSlot =
			Slot_Allowed(Candidate, m_ResourceBrowser.strSelectedResourceSlotId) &&
			Slot_FileKind(Candidate, m_ResourceBrowser.strSelectedResourceSlotId) ==
				EFFECT_RESOURCE_FILE_KIND::TEXTURE &&
			nullptr !=
				Find_EffectMaterialInput(Candidate.Material.strTemplateId, m_ResourceBrowser.strSelectedResourceSlotId);

		// 판단 1. Texture의 멤버 strAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!Texture && !MaterialLane && !bTemplateTextureSlot)
		{
			m_ResourceBrowser.strStatus = "Select a declared texture slot for this material.";
			return false;
		}

		const auto Resource = Find_CatalogResource(
			m_ResourceBrowser.Catalog,
			strAssetId,
			m_DataFilesWindow.strSelectedDomainId,
			EFFECT_RESOURCE_FILE_KIND::TEXTURE);

		// 판단 2. m_ResourceBrowser.Catalog의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Resource == m_ResourceBrowser.Catalog.end())
		{
			m_ResourceBrowser.strStatus = "Choose a texture from the active resource category.";
			return false;
		}

		const bool_t bHasOverride =
			(ranges::find(
				 Candidate.AuthoringOverrides.ResourceBindings,
				 m_ResourceBrowser.strSelectedResourceSlotId,
				 &EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC::strSlotId) !=
			 Candidate.AuthoringOverrides.ResourceBindings.end());

		if (bHasOverride)
		{
			string Error;

			if (!CEffectDocumentCodec::Set_AuthoringResourceOverride(
					Candidate,
					m_ResourceBrowser.strSelectedResourceSlotId,
					strAssetId,
					Error))
			{
				m_ResourceBrowser.strStatus = "Resource override rejected: " + Error;
				return false;
			}
		}
		else if (Texture)
		{
			Texture->strAssetId = strAssetId;
			Texture->strSourceObjectPath = "authored:" + strAssetId;
		}
		else if (MaterialLane)
		{
			MaterialLane->strAssetId = strAssetId;
		}
		else if (Binding != Candidate.ResourceBindings.end())
		{
			Binding->strAssetId = strAssetId;
		}
		else
		{
			Candidate.ResourceBindings.push_back({m_ResourceBrowser.strSelectedResourceSlotId, strAssetId});
		}

		*m_EffectDetail.ElementDraft = std::move(Candidate);
		m_EffectDetail.bDetailDraftDirty = true;
		m_EffectDetail.bDetailDraftPreviewPending = false;

		// 판단 3. 슬롯을 하나씩 연결하는 동안 active 문서와 실행 중인 이펙트는 보존한다.
		// schema가 증거용 미완성 재질을 허용해도 이 수동 편집 경로는 완성 전에 commit하지 않는다.
		if (std::any_of(
				m_EffectDetail.ElementDraft->Material.SourceMaterial.Textures.begin(),
				m_EffectDetail.ElementDraft->Material.SourceMaterial.Textures.end(),
				Is_UnboundTexture) ||
			std::any_of(
				m_EffectDetail.ElementDraft->Material.Execution.TextureLanes.begin(),
				m_EffectDetail.ElementDraft->Material.Execution.TextureLanes.end(),
				Is_UnboundLane))
		{
			m_ResourceBrowser.strStatus = "Texture bound in draft. Bind each remaining empty texture slot.";
			return true;
		}

		Refresh_DetailDraftAdmission(*m_EffectDetail.ElementDraft);
		EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
		string Error;

		if (m_EffectDetail.bDetailDraftCapabilityDeferred ||
			!Is_EffectElementAuthoringExecutionTarget(*m_EffectDetail.ElementDraft) || !Apply_DetailDraft(Staged) ||
			!CEffectDocumentCodec::Validate_Drawable(Staged, Error))
		{
			m_ResourceBrowser.strStatus = "Texture bound in draft. Complete remaining slots/settings: " + Error;
			return true;
		}

		if (!Try_CommitDocument(std::move(Staged)))
		{
			m_ResourceBrowser.strStatus = "Texture kept in draft: " + m_strElementStatus;
			return true;
		}

		if (const auto* Committed = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *Committed;
			Refresh_DetailDraftAdmission(*Committed);
		}

		m_EffectDetail.bDetailDraftDirty = false;
		m_ResourceBrowser.strStatus = "Bound " + strAssetId + ". Material is ready; Save preserves it.";
		return true;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_ResourceBrowser.strStatus = "Apply or Revert the open Detail draft before changing resources.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource &&
		nullptr != m_pSelectedVisualSourceProjection &&
		m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
			EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
	{
		m_ResourceBrowser.strStatus =
			"The exact adapter packet is inspection-only. Save the selected Decal/Trail as a generic Authored starting copy before binding resources.";
		return false;
	}

	const EFFECT_ELEMENT_DESC* pSelectedElement = Find_SelectedElement();

	// 판단 4. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || nullptr == pSelectedElement)
	{
		m_ResourceBrowser.strStatus = "Select an Element before choosing a resource.";
		return false;
	}

	if (pSelectedElement->eKind == EFFECT_ELEMENT_KIND::LIGHT ||
		pSelectedElement->eKind == EFFECT_ELEMENT_KIND::SCREEN_POST)
	{
		m_ResourceBrowser.strStatus =
			"Presentation Light and Screen Post have no material resource lanes; edit their typed fields or delete the occurrence.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	EFFECT_ELEMENT_DESC* pElement = nullptr;

	for (EFFECT_ELEMENT_DESC& Element : Staged.Elements)
	{
		if (Element.strElementId == m_EffectDetail.strSelectedElementId)
		{
			pElement = &Element;
			break;
		}
	}

	EFFECT_MATERIAL_TEXTURE_LANE_DESC* pMaterialLane =
		nullptr == pElement ? nullptr
							: Find_MaterialExecutionLane(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	EFFECT_NAMED_TEXTURE_DESC* pSourceTexture =
		nullptr == pElement ? nullptr
							: Find_SourceMaterialTexture(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	EFFECT_RESOURCE_BINDING_DESC* pBinding = nullptr;

	// 판단 5. pElement의 참조를 얻은 경우에만 멤버 ResourceBindings에 접근한다.
	if (nullptr != pElement)
	{
		const auto Binding = ranges::find(
			pElement->ResourceBindings,
			m_ResourceBrowser.strSelectedResourceSlotId,
			&EFFECT_RESOURCE_BINDING_DESC::strSlotId);

		if (Binding != pElement->ResourceBindings.end())
		{
			pBinding = &*Binding;
		}
	}

	if (nullptr == pElement || (nullptr == pMaterialLane && nullptr == pSourceTexture &&
								!Slot_Allowed(*pElement, m_ResourceBrowser.strSelectedResourceSlotId)))
	{
		m_ResourceBrowser.strStatus = "That resource slot is not allowed for this Element.";
		return false;
	}

	const EFFECT_RESOURCE_FILE_KIND eExpectedKind =
		(nullptr != pMaterialLane || nullptr != pSourceTexture)
			? EFFECT_RESOURCE_FILE_KIND::TEXTURE
			: Slot_FileKind(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	const auto CatalogEntry = Find_CatalogResource(
		m_ResourceBrowser.Catalog,
		strAssetId,
		m_DataFilesWindow.strSelectedDomainId,
		eExpectedKind);

	// 판단 6. m_ResourceBrowser.Catalog의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (CatalogEntry == m_ResourceBrowser.Catalog.end() && !Is_AuthoringWorldResource(strAssetId, eExpectedKind))
	{
		m_ResourceBrowser.strStatus = "Selected resource is outside the active authoring category or file kind.";
		return false;
	}

	string strSlotLabel;
	bool_t bUnlockedMissingBaseSourceDecal = false;
	const bool_t bUnlockMissingBaseSourceDecal =
		Is_BaseTextureSlot(m_ResourceBrowser.strSelectedResourceSlotId) && Is_MissingBaseSourceDecal(*pElement);

	/* A hand-authored Element has no compiler lane set to override. Its
	   material template is the declaration, so the first bind of a template
	   slot creates the binding instead of being rejected as undeclared.
	   Imported and runtime documents keep the compiler lane set authoritative. */
	const bool_t bAuthoredTemplateSlot =
		(EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
		 EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource) &&
		Is_DirectHandAuthoredElement(*pElement) && nullptr == pMaterialLane && nullptr == pSourceTexture &&
		nullptr == pBinding &&
		(m_ResourceBrowser.strSelectedResourceSlotId == EFFECT_MESH_SHAPE_SLOT_ID
			 ? (EFFECT_ELEMENT_KIND::MESH == pElement->eKind || EFFECT_ELEMENT_KIND::PARTICLE == pElement->eKind)
			 : nullptr != Find_EffectMaterialInput(
							  pElement->Material.strTemplateId,
							  m_ResourceBrowser.strSelectedResourceSlotId));

	if (bUnlockMissingBaseSourceDecal && nullptr == pBinding)
	{
		// Decal Base is the sole contract that may create a previously absent
		// resource target and change fail-closed preview admission.
		pElement->ResourceBindings.push_back({m_ResourceBrowser.strSelectedResourceSlotId, strAssetId});
		pElement->Material.Execution.bFailClosed = false;
		pElement->bVisible = true;
		bUnlockedMissingBaseSourceDecal = true;
		strSlotLabel = Slot_Label(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	}
	else if (bAuthoredTemplateSlot)
	{
		pElement->ResourceBindings.push_back({m_ResourceBrowser.strSelectedResourceSlotId, strAssetId});
		strSlotLabel = Slot_Label(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	}
	else
	{
		if (nullptr == pMaterialLane && nullptr == pSourceTexture && nullptr == pBinding)
		{
			m_ResourceBrowser.strStatus = "Bind rejected: the compiler did not declare that resource lane.";
			return false;
		}

		string strError;

		if (!CEffectDocumentCodec::Set_AuthoringResourceOverride(
				*pElement,
				m_ResourceBrowser.strSelectedResourceSlotId,
				strAssetId,
				strError))
		{
			m_ResourceBrowser.strStatus = "Resource override rejected: " + strError;
			return false;
		}

		if (nullptr != pMaterialLane)
		{
			strSlotLabel = pMaterialLane->strRole.empty() ? pMaterialLane->strLaneId : pMaterialLane->strRole;
		}
		else if (nullptr != pSourceTexture)
		{
			strSlotLabel = pSourceTexture->strName;
		}
		else
		{
			strSlotLabel = Slot_Label(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
		}
	}

	const bool_t bWasDrawable = m_bActiveDocumentDrawable;

	if (!Try_CommitDocument(std::move(Staged)))
	{
		return false;
	}

	if (!m_EffectDetail.bDetailDraftDirty && m_EffectDetail.ElementDraft.has_value() &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId)
	{
		if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *pCommitted;
			Refresh_DetailDraftAdmission(*pCommitted);
		}
	}

	m_ResourceBrowser.strStatus = "Bound " + strAssetId + " to " + strSlotLabel + ".";

	if (bUnlockedMissingBaseSourceDecal)
	{
		m_ResourceBrowser.strStatus +=
			" The imported Decal is now visible and admitted for preview; Save persists this authored Base binding.";
	}

	if (!bWasDrawable && m_bActiveDocumentDrawable)
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
		m_Preview.strPreviewIsolationElementId.clear();
		m_Preview.strPreviewIsolationGroupId.clear();
		m_Preview.strPreviewIsolationModelCueId.clear();
		m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;

		if (m_Sequencer.pSequencer &&
			m_Sequencer.pSequencer->Uses_Resource(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId}))
		{
			m_ResourceBrowser.strStatus +=
				" The Effect is ready in its timeline box. Press Play to preview all tracks.";
		}
		else
		{
			Start_WorldPreviewFromBeginning();
			m_ResourceBrowser.strStatus += " The Effect became drawable and its Complete preview started.";
		}
	}

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다. 입력 strSlotId와 strError를 CEffectDocumentCodec::Reset_AuthoringResourceOverride에 전달한다.
bool_t CEffect_Tool::Try_ResetAuthoringResourceOverride(const string& strSlotId)
{
	if (Has_UnappliedDetailDraft())
	{
		m_ResourceBrowser.strStatus = "Apply or Revert the open Detail draft before resetting resources.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	EFFECT_ELEMENT_DESC* pElement = nullptr;

	for (EFFECT_ELEMENT_DESC& Element : Staged.Elements)
	{
		if (Element.strElementId == m_EffectDetail.strSelectedElementId)
		{
			pElement = &Element;
			break;
		}
	}

	if (nullptr == pElement)
	{
		return false;
	}

	string strError;

	if (!CEffectDocumentCodec::Reset_AuthoringResourceOverride(*pElement, strSlotId, strError))
	{
		m_ResourceBrowser.strStatus = "Reset to Source rejected: " + strError;
		return false;
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		return false;
	}

	if (!m_EffectDetail.bDetailDraftDirty && m_EffectDetail.ElementDraft.has_value() &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId)
	{
		if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *pCommitted;
			Refresh_DetailDraftAdmission(*pCommitted);
		}
	}

	m_ResourceBrowser.strStatus = "Reset " + strSlotId + " to the source value.";

	return true;
}

// 상세 창에 미적용 초안이 있으면 오버라이드 초기화를 거부한다. 초기화가 가능하면 저작 값을 원본 값으로 되돌린다.
bool_t CEffect_Tool::Try_ClearAuthoringOverrides()
{
	if (Has_UnappliedDetailDraft())
	{
		m_ResourceBrowser.strStatus = "Apply or Revert the open Detail draft before resetting overrides.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	EFFECT_ELEMENT_DESC* pElement = nullptr;

	for (EFFECT_ELEMENT_DESC& Element : Staged.Elements)
	{
		if (Element.strElementId == m_EffectDetail.strSelectedElementId)
		{
			pElement = &Element;
			break;
		}
	}

	if (nullptr == pElement || pElement->AuthoringOverrides.Is_Empty())
	{
		return false;
	}

	string strError;

	if (!Reset_AllAuthoringOverrides(*pElement, strError))
	{
		m_ResourceBrowser.strStatus = "Reset all to Source rejected: " + strError;
		return false;
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		return false;
	}

	if (!m_EffectDetail.bDetailDraftDirty && m_EffectDetail.ElementDraft.has_value() &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId)
	{
		if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *pCommitted;
			Refresh_DetailDraftAdmission(*pCommitted);
		}
	}

	m_ResourceBrowser.strStatus = "All authoring overrides reset to source values.";

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다.
bool_t CEffect_Tool::Try_ClearSelectedSlot()
{
	if (Has_UnappliedDetailDraft())
	{
		m_ResourceBrowser.strStatus = "Apply or Revert the open Detail draft before clearing resources.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource &&
		nullptr != m_pSelectedVisualSourceProjection &&
		m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
			EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
	{
		m_ResourceBrowser.strStatus =
			"The exact adapter packet is inspection-only. Save the selected Decal/Trail as a generic Authored starting copy before clearing resources.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || nullptr == Find_SelectedElement())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	bool_t bReset = false;
	bool_t bDeletedOptionalAuthoredBinding = false;
	bool_t bRelockedMissingBaseSourceDecal = false;

	for (EFFECT_ELEMENT_DESC& Element : Staged.Elements)
	{
		// 판단 2. 이번 순회의 ID 기준은 m_EffectDetail이다. Element.strElementId 값이 다르면 이 항목을 건너뛴다.
		if (Element.strElementId != m_EffectDetail.strSelectedElementId)
		{
			continue;
		}

		const auto Binding = ranges::find(
			Element.ResourceBindings,
			m_ResourceBrowser.strSelectedResourceSlotId,
			&EFFECT_RESOURCE_BINDING_DESC::strSlotId);
		const bool_t bHasAuthoringOverride = Element.AuthoringOverrides.ResourceBindings.end() !=
											 ranges::find(
												 Element.AuthoringOverrides.ResourceBindings,
												 m_ResourceBrowser.strSelectedResourceSlotId,
												 &EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC::strSlotId);
		const bool_t bDeleteOptionalAuthoredBinding =
			(EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
			 EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource) &&
			Binding != Element.ResourceBindings.end() && !bHasAuthoringOverride &&
			nullptr == Find_MaterialExecutionLane(Element, m_ResourceBrowser.strSelectedResourceSlotId) &&
			nullptr == Find_SourceMaterialTexture(Element, m_ResourceBrowser.strSelectedResourceSlotId) &&
			Is_OptionalHandAuthoredResourceSlot(Element, m_ResourceBrowser.strSelectedResourceSlotId);

		if (bDeleteOptionalAuthoredBinding)
		{
			Element.ResourceBindings.erase(Binding);
			bReset = true;
			bDeletedOptionalAuthoredBinding = true;
		}
		else if (
			Is_BaseTextureSlot(m_ResourceBrowser.strSelectedResourceSlotId) &&
			Is_SourceDecalBaseAdmissionCarrier(Element))
		{
			const size_t iPreviousCount = Element.ResourceBindings.size();

			Remove_SlotBindings(Element.ResourceBindings, m_ResourceBrowser.strSelectedResourceSlotId);
			Remove_SlotBindings(
				Element.AuthoringOverrides.ResourceBindings,
				m_ResourceBrowser.strSelectedResourceSlotId);
			bReset = Element.ResourceBindings.size() != iPreviousCount;

			if (bReset)
			{
				Element.Material.Execution.bFailClosed = true;
				Element.bVisible = false;
				bRelockedMissingBaseSourceDecal = true;
			}
		}
		else
		{
			string strError;
			bReset = CEffectDocumentCodec::Reset_AuthoringResourceOverride(
				Element,
				m_ResourceBrowser.strSelectedResourceSlotId,
				strError);

			if (!bReset)
			{
				m_ResourceBrowser.strStatus = "Compiler-owned lanes cannot be deleted. " + strError;
				return false;
			}
		}

		break;
	}

	if (!bReset)
	{
		m_ResourceBrowser.strStatus = "The selected resource lane no longer exists on this Element.";
		return false;
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		return false;
	}

	if (bDeletedOptionalAuthoredBinding)
	{
		m_ResourceBrowser.strSelectedResourceAssetId.clear();
	}

	if (!m_EffectDetail.bDetailDraftDirty && m_EffectDetail.ElementDraft.has_value() &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId)
	{
		if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *pCommitted;
			Refresh_DetailDraftAdmission(*pCommitted);
		}
	}

	m_ResourceBrowser.strStatus =
		bRelockedMissingBaseSourceDecal ? "Cleared the Decal Base exception."
		: bDeletedOptionalAuthoredBinding
			? "Deleted the selected optional authored resource slot. Save Changes to persist it."
			: "Reset the selected resource lane to Source.";

	if (bRelockedMissingBaseSourceDecal)
	{
		m_ResourceBrowser.strStatus +=
			" The imported Decal was hidden and returned to fail-closed until a Base DDS is bound.";
	}

	return true;
}

bool_t CEffect_Tool::Try_SetSelectedElementFollowAnchor(const ELEMENT_ANCHOR_DRAFT& Draft)
{
	if (Has_UnappliedDetailDraft())
	{
		m_Preview.strStatus = "Apply or Revert the open Detail draft before changing Element follow.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		m_Preview.strStatus = "Load an authored Effect and select an editable Element before setting follow.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource &&
		EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource)
	{
		m_Preview.strStatus = "Element follow is editable only on a New or Authored Effect document.";
		return false;
	}

	// 판단 2. Try_ApplyElementAnchorDraft도 Draft를 사용하므로 먼저 Validate_ElementAnchorDraft의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Draft.bBoneFollow || !Validate_ElementAnchorDraft(Draft, m_Preview.strStatus))
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	auto Selected =
		ranges::find(Staged.Elements, m_EffectDetail.strSelectedElementId, &EFFECT_ELEMENT_DESC::strElementId);

	// 판단 3. Staged.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Selected == Staged.Elements.end() || !Can_EditElementFollowAttachment(*Selected))
	{
		m_Preview.strStatus = "Select an editable generic Element before setting follow.";
		return false;
	}

	if (!Try_ApplyElementAnchorDraft(Draft, *Selected, false, m_Preview.strStatus))
	{
		return false;
	}

	if (!Try_CommitDocument(std::move(Staged)))
	{
		m_Preview.strStatus = m_strElementStatus;
		return false;
	}

	if (!m_EffectDetail.bDetailDraftDirty && m_EffectDetail.ElementDraft.has_value() &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId)
	{
		if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *pCommitted;
			Refresh_DetailDraftAdmission(*pCommitted);
		}
	}

	// Try_CommitDocument가 현재 cursor에서 preview를 교체하므로 재생을 처음부터 시작하지 않는다.
	m_Preview.strStatus =
		"Selected Element now follows model bone '" + Draft.strBoneName + "'. Save Changes to persist the attachment.";

	return true;
}

bool_t CEffect_Tool::Try_ClearSelectedElementFollowAnchor()
{
	if (Has_UnappliedDetailDraft())
	{
		m_Preview.strStatus = "Apply or Revert the open Detail draft before clearing Element follow.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource &&
		EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource)
	{
		m_Preview.strStatus = "Element follow is editable only on a New or Authored Effect document.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	auto Selected =
		ranges::find(Staged.Elements, m_EffectDetail.strSelectedElementId, &EFFECT_ELEMENT_DESC::strElementId);

	// 판단 2. Staged.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Selected == Staged.Elements.end() || !Can_EditElementFollowAttachment(*Selected) ||
		!Selected->ActionCueAttachment.bEnabled)
	{
		m_Preview.strStatus = "The selected Element has no element-local follow to clear.";
		return false;
	}

	Selected->ActionCueAttachment = {};

	if (!Try_CommitDocument(std::move(Staged)))
	{
		m_Preview.strStatus = m_strElementStatus;
		return false;
	}

	if (!m_EffectDetail.bDetailDraftDirty && m_EffectDetail.ElementDraft.has_value() &&
		m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId)
	{
		if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
		{
			m_EffectDetail.ElementDraft = *pCommitted;
			Refresh_DetailDraftAdmission(*pCommitted);
		}
	}

	// Try_CommitDocument가 현재 cursor에서 preview를 교체하므로 재생을 처음부터 시작하지 않는다.
	m_Preview.strStatus = "Cleared the selected Element follow. Save Changes to persist the attachment change.";

	return true;
}

bool_t CEffect_Tool::Try_CommitDocument(EFFECT_DOCUMENT_DESC&& Staged)
{
	if (m_bOccurrenceTuningDirty || EFFECT_DETAIL_SELECTION::RUNTIME_OCCURRENCE == m_EffectDetail.eSelection)
	{
		m_strElementStatus =
			"Save the occurrence tuning artifact, then select an authored Effect before editing its Document.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource &&
		nullptr != m_pSelectedVisualSourceProjection &&
		m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
			EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
	{
		m_strElementStatus =
			"The exact adapter packet is read-only in full Details. Persist position/rotation/scale through Stable occurrence tuning; material/resource Save As requires a paired adapter authoring contract.";
		return false;
	}

	string Error;

	// 판단 1. CEffectDocumentCodec::Validate_Drawable도 Staged를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectDocumentCodec::Validate(Staged, Error))
	{
		m_strElementStatus = Error;
		return false;
	}

	string DrawableError;

	if (!CEffectDocumentCodec::Validate_Drawable(Staged, DrawableError))
	{
		// 슬롯을 비운 새 저작 row도 같은 transaction으로 숨겨야 이전 파티클이 남지 않는다.
		const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Staged.strEffectAssetId};

		if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active() &&
			m_Sequencer.pSequencer->Uses_DraftEffect(key) && !Stage_WorldPreview(Staged))
		{
			m_strElementStatus = "Change rejected; previous timeline preserved: " + m_Preview.strStatus;
			return false;
		}

		Begin_DocumentHistory();
		m_ActiveDocument = std::move(Staged);
		m_bMarkedElementIdsNeedPrune = true;
		Set_ActiveDocumentDrawableStatus(false, DrawableError);
		m_bDocumentDirty = true;
		m_bActiveDocumentMatchesRuntime = false;
		Recalculate_PreviewDuration();
		Release_WorldPreview(true);
		m_Preview.strStatus =
			(Has_ClassMovieContext()
				 ? "Document draft committed; previous Movie Effect preserved until required resources bind: "
				 : "Document draft committed; preview hidden until required resources bind: ") +
			DrawableError;
		return true;
	}

	// Open is CPU-only. Editing that document must not require a preview model,
	// source bones, or GPU resources until the user explicitly starts playback.
	// A live preview still stages before commit and preserves the old state on failure.
	const bool_t bRefreshPreview = Has_ClassMovieContext() || m_Preview.bPreviewVisibleRequested ||
								   (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active());

	if (bRefreshPreview && !Stage_WorldPreview(Staged))
	{
		m_strElementStatus = "Change rejected; active Document and preview were preserved: " + m_Preview.strStatus;
		return false;
	}

	Begin_DocumentHistory();
	m_ActiveDocument = std::move(Staged);
	m_bMarkedElementIdsNeedPrune = true;
	Set_ActiveDocumentDrawableStatus(true, {});
	m_bDocumentDirty = true;
	m_bActiveDocumentMatchesRuntime = false;
	Recalculate_PreviewDuration();

	if (!bRefreshPreview)
	{
		m_Preview.strStatus = "Document edit committed; preview resources are deferred until Play.";
	}

	return true;
}

// 호출 위치 · CEffect_Tool::Begin_DocumentHistory
// 반환할 state의 value에 m_DocumentHistoryCurrent를 기록한다. selection에는 m_EffectDetail.eSelection를 대응시킨다.
Client::CEffect_Tool::DOCUMENT_HISTORY_STATE CEffect_Tool::Capture_DocumentHistory(const bool reuseValue) const
{
	DOCUMENT_HISTORY_STATE state;

	if (!m_ActiveDocument)
	{
		return state;
	}

	if (reuseValue && m_DocumentHistoryCurrent)
	{
		state.value = m_DocumentHistoryCurrent;
	}
	else
	{
		state.value = std::make_shared<const DOCUMENT_HISTORY_VALUE>(
			DOCUMENT_HISTORY_VALUE{*m_ActiveDocument, CEffectDocumentCodec::Serialize(*m_ActiveDocument)});
	}

	state.selection = m_EffectDetail.eSelection;
	state.kind = m_eSelectedEffectType;
	state.resourceKind = m_ResourceBrowser.eResourceLibraryFileKind;
	state.element = m_EffectDetail.strSelectedElementId;
	state.group = m_EffectDetail.strSelectedElementGroupId;
	state.modelCue = m_EffectDetail.strSelectedModelCueId;
	state.ownerControl = m_EffectDetail.strSelectedOwnerControlId;
	state.component = m_EffectDetail.strSelectedComponentId;
	state.emitter = m_EffectDetail.strSelectedEmitterId;
	state.sourceModule = m_EffectDetail.strSelectedSourceModuleId;
	state.resourceSlot = m_ResourceBrowser.strSelectedResourceSlotId;
	state.resourceAsset = m_ResourceBrowser.strSelectedResourceAssetId;
	state.marked = m_MarkedElementIds;

	return state;
}

// 저작 또는 새 이펙트 문서에서 편집 전 상태를 이력으로 기록한다. 이력을 적용 중이거나 이미 대기 중인 변경이 있으면 중첩 기록을 피한다.
void CEffect_Tool::Begin_DocumentHistory()
{
	if (m_DocumentHistoryApplying || m_DocumentHistory.Is_Pending() || !m_ActiveDocument ||
		(m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
		 m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		return;
	}

	m_DocumentHistory.Begin(Capture_DocumentHistory(true));
}

// 선택이나 표시 상태만 바뀐 프레임은 문서 편집으로 기록하지 않는다.
bool CEffect_Tool::Is_SameDocument(const DOCUMENT_HISTORY_STATE& Before, const DOCUMENT_HISTORY_STATE& After)
{
	return Before.value->canonical == After.value->canonical;
}

void CEffect_Tool::Finish_DocumentHistory()
{
	// Group repeated commits from one drag/text gesture. Selection is captured
	// after the caller completes its successful create/duplicate/delete command.
	if (!m_DocumentHistory.Is_Pending() || ImGui::IsAnyItemActive())
	{
		return;
	}

	if (!m_ActiveDocument)
	{
		Clear_DocumentHistory();
		return;
	}

	auto after = Capture_DocumentHistory(false);

	m_DocumentHistoryCurrent = after.value;
	m_DocumentHistory.Commit(std::move(after), Is_SameDocument);
}

// m_DocumentHistoryCurrent의 참조를 해제한다.
void CEffect_Tool::Clear_DocumentHistory()
{
	m_DocumentHistory.Clear();
	m_DocumentHistoryCurrent.reset();
}

// EFFECT_PREVIEW_FILTER::COMPLETE 값을 m_Preview.eFilter에 기록한다. state.selection 값을 m_EffectDetail.eSelection에 대응시켜 기록한다.
bool CEffect_Tool::Restore_DocumentHistory(const DOCUMENT_HISTORY_STATE& state)
{
	// 판단 1. state.value의 멤버 document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!state.value || !m_ActiveDocument || Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty ||
		state.value->document.strEffectAssetId != m_ActiveDocument->strEffectAssetId)
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before Undo/Redo; the current draft is preserved.";
		return false;
	}

	// A deleted Solo target must not make the restored document's preview empty.
	// Keep the current preview filter if validation/staging rejects the restore.
	const auto filter = m_Preview.eFilter;
	const auto family = m_Preview.ePreviewIsolationAuthoringFamily;
	const auto element = m_Preview.strPreviewIsolationElementId, group = m_Preview.strPreviewIsolationGroupId;
	const auto cue = m_Preview.strPreviewIsolationModelCueId;
	const auto ids = m_Preview.PreviewIsolationElementIds;

	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.strPreviewIsolationModelCueId.clear();
	m_Preview.PreviewIsolationElementIds.clear();

	auto staged = state.value->document;

	m_DocumentHistoryApplying = true;

	const bool accepted = Try_CommitDocument(std::move(staged));

	m_DocumentHistoryApplying = false;

	if (!accepted)
	{
		m_Preview.eFilter = filter;
		m_Preview.ePreviewIsolationAuthoringFamily = family;
		m_Preview.strPreviewIsolationElementId = element;
		m_Preview.strPreviewIsolationGroupId = group;
		m_Preview.strPreviewIsolationModelCueId = cue;
		m_Preview.PreviewIsolationElementIds = ids;
		return false;
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_ModelCueDraft();
	m_EffectDetail.eSelection = state.selection;
	m_eSelectedEffectType = state.kind;
	m_ResourceBrowser.eResourceLibraryFileKind = state.resourceKind;
	m_EffectDetail.strSelectedElementId = state.element;
	m_EffectDetail.strSelectedElementGroupId = state.group;
	m_EffectDetail.strSelectedModelCueId = state.modelCue;
	m_EffectDetail.strSelectedOwnerControlId = state.ownerControl;
	m_EffectDetail.strSelectedComponentId = state.component;
	m_EffectDetail.strSelectedEmitterId = state.emitter;
	m_EffectDetail.strSelectedSourceModuleId = state.sourceModule;
	m_ResourceBrowser.strSelectedResourceSlotId = state.resourceSlot;
	m_ResourceBrowser.strSelectedResourceAssetId = state.resourceAsset;
	m_MarkedElementIds = state.marked;
	m_bMarkedElementIdsNeedPrune = true;
	m_DocumentHistoryCurrent = state.value;
	// Save baselines and disk files never travel through the history stack.
	m_bDocumentDirty =
		m_strActiveDocumentBaselineCanonical.empty() || state.value->canonical != m_strActiveDocumentBaselineCanonical;
	Refresh_RuntimeEquivalence();
	m_strElementStatus = m_strDocumentStatus =
		"Restored the Effect document and selection. Save Changes persists this draft.";

	return true;
}

// 호출 위치 · CEffect_Tool::Try_SoloElement
// EFFECT_PREVIEW_FILTER::END 값이 eFilter와 같은 경우 false를 반환한다. eFilter 값을 m_Preview.eFilter에 기록한다. Apply_ParticleSystemDraft에 Staged를 인자로 전달한다.
bool_t CEffect_Tool::Try_SetPreviewFilter(const EFFECT_PREVIEW_FILTER eFilter)
{
	if (Has_ClassMovieContext())
	{
		return Try_SetClassMoviePreviewFilter(eFilter);
	}

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active())
	{
		m_Sequencer.pSequencer->Stop();
	}

	if (EFFECT_PREVIEW_FILTER::END == eFilter)
	{
		return false;
	}

	// 판단 1. m_ActiveDocument의 멤버 ModelCues에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		m_Preview.strStatus = "Load one Data File before choosing a preview scope.";
		return false;
	}

	if ((EFFECT_PREVIEW_FILTER::SOLO_SELECTED == eFilter || EFFECT_PREVIEW_FILTER::MUTE_SELECTED == eFilter) &&
		m_Preview.strPreviewIsolationElementId.empty())
	{
		m_Preview.strStatus = "Use an Element Solo button before choosing Element Solo/Mute.";
		return false;
	}

	if ((EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP == eFilter ||
		 EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP == eFilter) &&
		m_Preview.strPreviewIsolationGroupId.empty() && m_Preview.PreviewIsolationElementIds.empty())
	{
		m_Preview.strStatus = "Use a Play Group button before choosing Group Solo/Mute.";
		return false;
	}

	if (EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUE == eFilter && m_Preview.strPreviewIsolationModelCueId.empty())
	{
		m_Preview.strStatus = "Use a Model / Summon Solo button before choosing Model Cue Solo.";
		return false;
	}

	if (EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUES == eFilter && m_ActiveDocument->ModelCues.empty())
	{
		m_Preview.strStatus = "The active Effect has no Model / Summon cue.";
		return false;
	}

	if (EFFECT_PREVIEW_FILTER::SOLO_AUTHORING_FAMILY == eFilter &&
		EFFECT_AUTHORING_FAMILY::END == m_Preview.ePreviewIsolationAuthoringFamily)
	{
		m_Preview.strStatus = "Use a Play Family button before choosing Family preview.";
		return false;
	}

	if (EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP == eFilter && m_Preview.strPreviewIsolationGroupId.empty() &&
		!m_Preview.PreviewIsolationElementIds.empty())
	{
		EFFECT_DOCUMENT_DESC Selected;

		if (!Build_ElementsPreviewDocument(
				*m_ActiveDocument,
				m_Preview.PreviewIsolationElementIds,
				Selected,
				m_Preview.strStatus))
		{
			return false;
		}
	}

	// Loading an authored document is CPU-only. Solo must select its own
	// character before resolving player-root or bone attachments.
	if (m_Sequencer.pSequencer && !m_ProductPreview &&
		Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) && !Prepare_RecoveryPreviewTarget())
	{
		return false;
	}

	const EFFECT_PREVIEW_FILTER ePrevious = m_Preview.eFilter;
	const f32_t fPreviousTime = m_Preview.fTimeSeconds;
	const f32_t fPreviousDuration = m_Preview.fDurationSeconds;

	m_Preview.eFilter = eFilter;
	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (m_EffectDetail.bParticleSystemDraftDirty)
	{
		Apply_ParticleSystemDraft(Staged);
	}

	if (m_EffectDetail.bDetailDraftDirty)
	{
		Apply_DetailDraft(Staged);
	}

	if (m_EffectDetail.bModelCueDraftDirty)
	{
		Apply_ModelCueDraft(Staged);
	}

	Recalculate_PreviewDuration(Build_PreviewDocument(Staged));

	if (!Stage_WorldPreview(Staged))
	{
		m_Preview.eFilter = ePrevious;
		m_Preview.fTimeSeconds = fPreviousTime;
		m_Preview.fDurationSeconds = fPreviousDuration;
		return false;
	}

	return true;
}

// bBuilt 조건이 꺼진 경우 또는 GenericCopy.Elements.size() 값이 1u와 다른 경우 false를 반환한다. Preset의 내용을 m_MeshAuthoringDraft로 이동해 보관한다.
bool_t CEffect_Tool::Try_StageElementAsAuthoringPreset(
	const EFFECT_DOCUMENT_DESC& SourceDocument, const string& strElementId, SOURCE_ELEMENT_PRESET_SELECTION Selection)
{
	EFFECT_DOCUMENT_DESC GenericCopy;
	string Error;
	const bool_t bPreserveSourceRuntime = Selection.bPreserveSourceRuntime;
	const bool_t bBuilt = bPreserveSourceRuntime ? CEffectDocumentCodec::Build_SourceRuntimeAuthoredElementStartingCopy(
													   SourceDocument,
													   strElementId,
													   "effect.authoring.preset",
													   GenericCopy,
													   Error)
												 : CEffectDocumentCodec::Build_GenericAuthoredElementStartingCopy(
													   SourceDocument,
													   strElementId,
													   "effect.authoring.preset",
													   GenericCopy,
													   Error);

	// 판단 1. 선택한 요소 하나를 편집 시드로 옮기는 명령이므로 복사 결과도 정확히 하나여야 한다. 여러 요소로 풀린 결과를 임의의 첫 요소로 대신하지 않는다.
	if (!bBuilt || GenericCopy.Elements.size() != 1u)
	{
		m_strElementStatus = Error.empty() ? "The selected Element could not be loaded into the builder." : Error;
		return false;
	}

	EFFECT_ELEMENT_DESC Preset = GenericCopy.Elements.front();
	const EFFECT_AUTHORING_FAMILY eFamily = Resolve_AuthoringFamily(Preset);

	if (!AuthoringFamily_CanCreate(eFamily))
	{
		m_strElementStatus =
			"Presentation Light and Screen Post are edited or deleted in the active Effect; creating them from a drawable Element preset is not admitted.";
		return false;
	}

	Preset.strGroupId = "manual.hit1";
	Preset.strElementId.clear();
	Preset.strDisplayName = AuthoringFamily_Label(eFamily);
	Selection.GenericElement = Preset;

	if (bPreserveSourceRuntime)
	{
		Selection.SourceRuntimeDocument = GenericCopy;
	}

	if (Selection.strSourceFamily.empty())
	{
		Selection.strSourceFamily = AuthoringFamily_Label(eFamily);
	}

	/* Commit only after the complete immutable source selection and generic
	   builder copy have validated.  The current Effect document, Detail draft,
	   save baseline, and preview are intentionally not part of this transaction. */
	m_MeshAuthoringDraft = std::move(Preset);
	m_NewElementAnchorDraft = {};
	m_SourceElementPresetSelection = std::move(Selection);
	m_eSelectedAuthoringFamily = eFamily;
	m_eSelectedEffectType = AuthoringFamily_Kind(eFamily);
	m_bMeshAuthoringDraftInitialized = true;

	const bool_t bRequiresMesh = AuthoringFamily_RequiresMesh(eFamily);

	m_ResourceBrowser.strSelectedResourceSlotId =
		bRequiresMesh ? string(EFFECT_MESH_SHAPE_SLOT_ID) : string(EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId);
	m_ResourceBrowser.eResourceLibraryFileKind =
		bRequiresMesh ? EFFECT_RESOURCE_FILE_KIND::MODEL : EFFECT_RESOURCE_FILE_KIND::TEXTURE;
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_ResourceBrowser.iResourceViewRevision = UINT64_MAX;
	m_strElementStatus =
		string("Loaded one ") + AuthoringFamily_Label(eFamily) +
		" Source Element seed into Element Authoring. Current Effect was not changed; use Create Element, then Save Changes.";

	return true;
}

// 호출 위치 · CEffect_Tool::Try_PlayVisualProgramFamily
// iCueIndex 값이 Entry.ProductCues.size() 이상인 경우 false를 반환한다. Preview의 내용을 m_ProductPreview로 이동해 보관한다. Entry.Skill.eCharacterClass 값을 m_AllEffectsView.playerClass에 대응시켜 기록한다.
bool_t CEffect_Tool::Try_SelectProductCue(const EFFECT_SKILL_TREE_ENTRY& Entry, const size_t iCueIndex)
{
	// 판단 1. iCueIndex를 Entry.ProductCues의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iCueIndex >= Entry.ProductCues.size())
	{
		m_strElementStatus = "The selected BA stage has no playable Effect.";
		return false;
	}

	const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue = Entry.ProductCues[iCueIndex];

	if (ProductCue.Cue.strEffectAssetId.empty() || !CEffectCatalog::Contains(ProductCue.Cue.strEffectAssetId))
	{
		m_strElementStatus = "Play Full Effect rejected an Effect that is no longer available.";
		return false;
	}

	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProductVisualProjection =
		CEffectCatalog::Find_VisualProjection(ProductCue.Cue.strEffectAssetId);
	const shared_ptr<const EFFECT_DOCUMENT_DESC> pRuntimeDocument =
		nullptr == pProductVisualProjection ? CEffectCatalog::Find(ProductCue.Cue.strEffectAssetId) : nullptr;
	const EFFECT_DOCUMENT_DESC* pSourceDocument =
		nullptr != pProductVisualProjection ? &pProductVisualProjection->Get_Document() : pRuntimeDocument.get();

	if (nullptr == pSourceDocument)
	{
		const shared_ptr<const EFFECT_VISUAL_PROGRAM> Program =
			CEffectCatalog::Find_VisualProgram(ProductCue.Cue.strEffectAssetId);

		if (ProductCue.Cue.strEffectAssetId == ARTIST_F_VISUAL_PROGRAM_ASSET_ID && nullptr != Program &&
			Program->eProjectionKind == EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
		{
			const optional<EFFECT_PRODUCT_PREVIEW> PreviousProductPreview = m_ProductPreview;
			const optional<VALTAN_PRODUCT_PREVIEW> PreviousValtanProductPreview = m_ValtanProductPreview;
			const optional<EFFECT_DOCUMENT_DESC> PreviousSourcePreviewDocument = m_SourcePreviewDocument;
			const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;
			const string strPreviousIsolationGroup = m_Preview.strPreviewIsolationGroupId;
			const f32_t fPreviousPreviewTimeSeconds = m_Preview.fTimeSeconds;
			const f32_t fPreviousPreviewDurationSeconds = m_Preview.fDurationSeconds;
			const bool_t bPreviousPreviewPlaying = m_Preview.bPlaying;
			const bool_t bPreviousPreviewVisibleRequested = m_Preview.bPreviewVisibleRequested;
			const float4x4_t PreviousProductCueSnapshotRoot = m_ProductCueSnapshotRoot;
			const bool_t bPreviousProductCueSnapshotCaptured = m_bProductCueSnapshotCaptured;
			const f32_t fPreviousProductCueActionFacingYawDegrees = m_fProductCueActionFacingYawDegrees;
			const bool_t bPreviousProductCueActionFacingCaptured = m_bProductCueActionFacingCaptured;
			const bool_t bPreviousBufferedComboTestActive = m_bBufferedComboTestActive;
			const CHARACTER_CLASS_ID ePreviousBufferedComboTestClass = m_eBufferedComboTestClass;
			const LostArk::Shared::SKILL_ID iPreviousBufferedComboTestSkillId = m_iBufferedComboTestSkillId;
			const f32_t fPreviousBufferedComboTestDurationSeconds = m_fBufferedComboTestDurationSeconds;

			Clear_ProductCuePreview();

			if (!Try_StartArtist31470FullPreview())
			{
				const string ArtistStartError = m_Preview.strStatus;

				m_ProductPreview = PreviousProductPreview;
				m_ValtanProductPreview = PreviousValtanProductPreview;
				m_SourcePreviewDocument = PreviousSourcePreviewDocument;
				m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
				m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
				Reset_ProductCueSnapshot();
				string ValtanRestoreError;
				bool_t bRestored = true;

				if (m_ValtanProductPreview.has_value())
				{
					bRestored = Restore_ValtanProductPreviewPlayback(
						m_ValtanProductPreview,
						fPreviousPreviewTimeSeconds,
						fPreviousPreviewDurationSeconds,
						bPreviousPreviewPlaying,
						bPreviousPreviewVisibleRequested,
						PreviousProductCueSnapshotRoot,
						bPreviousProductCueSnapshotCaptured,
						ValtanRestoreError);
				}
				else
				{
					m_ProductCueSnapshotRoot = PreviousProductCueSnapshotRoot;
					m_bProductCueSnapshotCaptured = bPreviousProductCueSnapshotCaptured;
					m_fProductCueActionFacingYawDegrees = fPreviousProductCueActionFacingYawDegrees;
					m_bProductCueActionFacingCaptured = bPreviousProductCueActionFacingCaptured;
					m_bBufferedComboTestActive = bPreviousBufferedComboTestActive;
					m_eBufferedComboTestClass = ePreviousBufferedComboTestClass;
					m_iBufferedComboTestSkillId = iPreviousBufferedComboTestSkillId;
					m_fBufferedComboTestDurationSeconds = fPreviousBufferedComboTestDurationSeconds;
					Synchronize_LoadedSkillPreview();
				}

				m_strElementStatus =
					bRestored ? "Artist F full preview failed; the previous preview was restored: " + ArtistStartError
							  : "Artist F full preview failed and the previous exact Valtan preview rollback failed: " +
									ArtistStartError + " Rollback failed: " + ValtanRestoreError;
				return false;
			}

			m_AllEffectsView.playerClass = Entry.Skill.eCharacterClass;
			m_strElementStatus =
				"Playing full Effect | " + Entry.Skill.strDisplayName + " | " + ProductCue.Cue.strClipName;
			return true;
		}

		m_strElementStatus = "This Effect needs its Track A adapter prepared before playback.";
		return false;
	}

	const optional<EFFECT_PRODUCT_PREVIEW> PreviousProductPreview = m_ProductPreview;
	const optional<VALTAN_PRODUCT_PREVIEW> PreviousValtanProductPreview = m_ValtanProductPreview;
	const optional<EFFECT_DOCUMENT_DESC> PreviousSourcePreviewDocument = m_SourcePreviewDocument;
	const EFFECT_PREVIEW_FILTER ePreviousPreviewFilter = m_Preview.eFilter;
	const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousIsolationGroup = m_Preview.strPreviewIsolationGroupId;
	const f32_t fPreviousPreviewTimeSeconds = m_Preview.fTimeSeconds;
	const f32_t fPreviousPreviewDurationSeconds = m_Preview.fDurationSeconds;
	const bool_t bPreviousScreenPostEnabled = m_Preview.bPreviewScreenPostEnabled;
	const bool_t bPreviousPreviewPlaying = m_Preview.bPlaying;
	const bool_t bPreviousPreviewVisibleRequested = m_Preview.bPreviewVisibleRequested;
	const float4x4_t PreviousProductCueSnapshotRoot = m_ProductCueSnapshotRoot;
	const bool_t bPreviousProductCueSnapshotCaptured = m_bProductCueSnapshotCaptured;
	const f32_t fPreviousProductCueActionFacingYawDegrees = m_fProductCueActionFacingYawDegrees;
	const bool_t bPreviousProductCueActionFacingCaptured = m_bProductCueActionFacingCaptured;
	const bool_t bPreviousBufferedComboTestActive = m_bBufferedComboTestActive;
	const CHARACTER_CLASS_ID ePreviousBufferedComboTestClass = m_eBufferedComboTestClass;
	const LostArk::Shared::SKILL_ID iPreviousBufferedComboTestSkillId = m_iBufferedComboTestSkillId;
	const f32_t fPreviousBufferedComboTestDurationSeconds = m_fBufferedComboTestDurationSeconds;

	Reset_BufferedComboTest();
	EFFECT_PRODUCT_PREVIEW Preview;
	Preview.eCharacterClass = Entry.Skill.eCharacterClass;
	Preview.iSkillId = Entry.Skill.iSkillId;
	Preview.ProductCue = ProductCue;
	m_ValtanProductPreview.reset();
	m_ProductPreview = std::move(Preview);
	m_SourcePreviewDocument = *pSourceDocument;
	Reset_ProductCueSnapshot();
	m_AllEffectsView.playerClass = Entry.Skill.eCharacterClass;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_Preview.bPreviewScreenPostEnabled = true;
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.fTimeSeconds = 0.f;
	Recalculate_PreviewDuration(*m_SourcePreviewDocument);
	Synchronize_LoadedSkillPreview();

	if (!Stage_WorldPreview(*m_SourcePreviewDocument, true))
	{
		const string StageError = m_Preview.strStatus;

		m_ProductPreview = PreviousProductPreview;
		m_ValtanProductPreview = PreviousValtanProductPreview;
		m_SourcePreviewDocument = PreviousSourcePreviewDocument;
		m_Preview.eFilter = ePreviousPreviewFilter;
		m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
		m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
		m_Preview.fTimeSeconds = fPreviousPreviewTimeSeconds;
		m_Preview.fDurationSeconds = fPreviousPreviewDurationSeconds;
		m_Preview.bPreviewScreenPostEnabled = bPreviousScreenPostEnabled;
		m_bBufferedComboTestActive = bPreviousBufferedComboTestActive;
		m_eBufferedComboTestClass = ePreviousBufferedComboTestClass;
		m_iBufferedComboTestSkillId = iPreviousBufferedComboTestSkillId;
		m_fBufferedComboTestDurationSeconds = fPreviousBufferedComboTestDurationSeconds;
		Reset_ProductCueSnapshot();
		string ValtanRestoreError;
		bool_t bRestored = true;

		if (m_ValtanProductPreview.has_value())
		{
			bRestored = Restore_ValtanProductPreviewPlayback(
				m_ValtanProductPreview,
				fPreviousPreviewTimeSeconds,
				fPreviousPreviewDurationSeconds,
				bPreviousPreviewPlaying,
				bPreviousPreviewVisibleRequested,
				PreviousProductCueSnapshotRoot,
				bPreviousProductCueSnapshotCaptured,
				ValtanRestoreError);
		}
		else
		{
			m_ProductCueSnapshotRoot = PreviousProductCueSnapshotRoot;
			m_bProductCueSnapshotCaptured = bPreviousProductCueSnapshotCaptured;
			m_fProductCueActionFacingYawDegrees = fPreviousProductCueActionFacingYawDegrees;
			m_bProductCueActionFacingCaptured = bPreviousProductCueActionFacingCaptured;
			Synchronize_LoadedSkillPreview();
		}

		m_strElementStatus =
			"Play Full Effect could not stage this source preview: " + StageError +
			(bRestored ? string{} : " Previous exact Valtan preview rollback failed: " + ValtanRestoreError);
		return false;
	}

	Start_WorldPreviewFromBeginning();
	m_strElementStatus = "Playing full Effect | " + Entry.Skill.strDisplayName + " | " + ProductCue.Cue.strClipName;

	if (nullptr == pProductVisualProjection)
	{
		m_strElementStatus += Describe_ProductPlaybackAuthoredDivergence(ProductCue.Cue.strEffectAssetId);
	}

	return true;
}

// ProductCues의 유효한 순번에 대해 시각 프로그램을 찾은 뒤 선택한 렌더 계열만 미리보도록 격리한다.
bool_t CEffect_Tool::Try_PlayVisualProgramFamily(
	const EFFECT_SKILL_TREE_ENTRY& Entry, const size_t iCueIndex, const EFFECT_VISUAL_PROGRAM_FAMILY eFamily)
{
	// 판단 1. iCueIndex를 Entry.ProductCues의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iCueIndex >= Entry.ProductCues.size())
	{
		return false;
	}

	const string& strEffectAssetId = Entry.ProductCues[iCueIndex].Cue.strEffectAssetId;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM> Program = CEffectCatalog::Find_VisualProgram(strEffectAssetId);

	if (nullptr == Program)
	{
		m_Preview.strStatus = "This Effect has no Track A Family program.";
		return false;
	}

	if (!Try_SelectProductCue(Entry, iCueIndex))
	{
		return false;
	}

	return Try_SetVisualPreviewFamilyIsolation(*Program, eFamily);
}

// 제품 큐 순번과 시각 프로그램을 확인한 뒤 지정 요소의 발생만 재생하도록 미리보기 격리를 적용한다.
bool_t CEffect_Tool::Try_PlayVisualProgramElement(
	const EFFECT_SKILL_TREE_ENTRY& Entry, const size_t iCueIndex, const string& strTargetElementId)
{
	// 판단 1. iCueIndex를 Entry.ProductCues의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iCueIndex >= Entry.ProductCues.size())
	{
		return false;
	}

	const string& strEffectAssetId = Entry.ProductCues[iCueIndex].Cue.strEffectAssetId;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM> Program = CEffectCatalog::Find_VisualProgram(strEffectAssetId);

	if (nullptr == Program)
	{
		return false;
	}

	if (!Try_SelectProductCue(Entry, iCueIndex))
	{
		return false;
	}

	return Try_SetVisualPreviewOccurrenceIsolation(strTargetElementId);
}

static bool Is_ParticleElement(const EFFECT_ELEMENT_DESC& Element)
{
	return EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind;
}

// bHasParticles 조건이 꺼진 경우 false를 반환한다. EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM 값을 m_EffectDetail.eSelection에 기록한다.
bool_t CEffect_Tool::Try_SelectParticleSystem(const string& strEffectAssetId)
{
	const bool_t bChangesSelection = !m_ActiveDocument.has_value() ||
									 m_ActiveDocument->strEffectAssetId != strEffectAssetId ||
									 EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM != m_EffectDetail.eSelection;

	// 판단 1. 미반영 세부 초안이나 발생 보정이 있으면 다른 입자 문서로 전환하지 않는다. 선택한 문서에 입자가 실제로 있는지 보고 미리보기를 준비한다.
	if (bChangesSelection && (Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty))
	{
		m_strElementStatus = "Save, Apply, or Revert the open Detail/tuning work before selecting the Particle System.";
		return false;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	const bool_t bHasParticles =
		std::any_of(m_ActiveDocument->Elements.begin(), m_ActiveDocument->Elements.end(), Is_ParticleElement);

	if (!bHasParticles)
	{
		m_strElementStatus = "The selected Effect has no Particle layers to group.";
		return false;
	}

	Reset_DetailDraft();
	Reset_ParticleSystemDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM;
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	Recalculate_PreviewDuration();

	if (!Stage_WorldPreview())
	{
		return false;
	}

	m_strElementStatus = "Selected the complete Particle System; child layers remain available below.";

	return true;
}

// bChangesSelection 조건이 꺼진 경우 true를 반환한다. strElementId 값을 m_EffectDetail.strSelectedElementId에 기록한다.
bool_t CEffect_Tool::Try_SelectElement(const string& strEffectAssetId, const string& strElementId)
{
	const bool_t bChangesSelection = !m_ActiveDocument.has_value() ||
									 m_ActiveDocument->strEffectAssetId != strEffectAssetId ||
									 EFFECT_DETAIL_SELECTION::ELEMENT != m_EffectDetail.eSelection ||
									 (!strElementId.empty() && m_EffectDetail.strSelectedElementId != strElementId);

	if (bChangesSelection && (Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty))
	{
		m_strElementStatus = "Save, Apply, or Revert the open Detail/tuning work before selecting another Element.";
		return false;
	}

	if (!bChangesSelection)
	{
		return true;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	if (strElementId.empty())
	{
		return true;
	}

	const auto Iterator = ranges::find(m_ActiveDocument->Elements, strElementId, &EFFECT_ELEMENT_DESC::strElementId);

	// 판단 1. m_ActiveDocument->Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Iterator == m_ActiveDocument->Elements.end())
	{
		m_strElementStatus = "Selected Element ID is no longer present.";
		return false;
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::ELEMENT;
	m_EffectDetail.strSelectedElementId = strElementId;
	m_EffectDetail.strSelectedElementGroupId = Iterator->strGroupId;
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_eSelectedEffectType = Iterator->eKind;
	m_ResourceBrowser.strSelectedResourceSlotId = Default_SlotId(Iterator->eKind);
	m_ResourceBrowser.eResourceLibraryFileKind = Slot_FileKind(*Iterator, m_ResourceBrowser.strSelectedResourceSlotId);
	m_ResourceBrowser.strSelectedResourceAssetId.clear();

	return true;
}

// bChangesSelection 조건이 꺼진 경우 true를 반환한다. strCueId 값을 m_EffectDetail.strSelectedModelCueId에 기록한다.
bool_t CEffect_Tool::Try_SelectModelCue(const string& strEffectAssetId, const string& strCueId)
{
	const bool_t bChangesSelection = !m_ActiveDocument.has_value() ||
									 m_ActiveDocument->strEffectAssetId != strEffectAssetId ||
									 EFFECT_DETAIL_SELECTION::MODEL_CUE != m_EffectDetail.eSelection ||
									 m_EffectDetail.strSelectedModelCueId != strCueId;

	if (!bChangesSelection)
	{
		return true;
	}

	if (Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty)
	{
		m_strElementStatus = "Save, Apply, or Revert the open Detail before selecting another Model Cue.";
		return false;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	const auto Iterator = ranges::find(m_ActiveDocument->ModelCues, strCueId, &EFFECT_MODEL_CUE_DESC::strCueId);

	// 판단 1. m_ActiveDocument->ModelCues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Iterator == m_ActiveDocument->ModelCues.end())
	{
		m_strElementStatus = "Selected Model Cue ID is no longer present.";
		return false;
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_ModelCueDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::MODEL_CUE;
	m_EffectDetail.strSelectedModelCueId = strCueId;
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_ResourceBrowser.strSelectedResourceAssetId.clear();

	return true;
}

// strEffectAssetId가 비어 있는 경우 또는 strElementId가 비어 있는 경우 false를 반환한다. strElementId 값을 m_Preview.strPreviewIsolationElementId에 기록한다.
bool_t CEffect_Tool::Try_SoloElement(const string& strEffectAssetId, const string& strElementId)
{
	if (strEffectAssetId.empty() || strElementId.empty())
	{
		return false;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	const auto Element = ranges::find(m_ActiveDocument->Elements, strElementId, &EFFECT_ELEMENT_DESC::strElementId);

	// 판단 1. m_ActiveDocument->Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Element == m_ActiveDocument->Elements.end())
	{
		m_Preview.strStatus = "Element Solo rejected a missing stable Element ID.";
		return false;
	}

	if (!Is_ElementPreviewAdmitted(*Element))
	{
		m_Preview.strStatus =
			!Is_EffectElementAuthoringExecutionTarget(*Element)
				? "Element Solo is locked by material/runtime fail-closed admission; editing and Save remain available."
				: "Element Solo is unavailable while the authored Element is hidden.";
		return false;
	}

	if (Has_ClassMovieContext())
	{
		return Try_PreviewElementTimeline(strElementId);
	}

	if (m_Sequencer.pSequencer && !m_ProductPreview &&
		((m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.action.") &&
		  m_ActiveDocument->strEffectAssetId.ends_with(".full.restore")) ||
		 Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId)))
	{
		return Try_PreviewElementTimeline(strElementId);
	}

	const string strPreviousElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousGroup = m_Preview.strPreviewIsolationGroupId;

	m_Preview.strPreviewIsolationElementId = strElementId;
	m_Preview.strPreviewIsolationGroupId.clear();

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_SELECTED))
	{
		m_Preview.strPreviewIsolationElementId = strPreviousElement;
		m_Preview.strPreviewIsolationGroupId = strPreviousGroup;
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

// strEffectAssetId가 비어 있는 경우 또는 strGroupId가 비어 있는 경우 false를 반환한다. strGroupId 값을 m_Preview.strPreviewIsolationGroupId에 기록한다.
bool_t CEffect_Tool::Try_SoloElementGroup(const string& strEffectAssetId, const string& strGroupId)
{
	if (strEffectAssetId.empty() || strGroupId.empty())
	{
		return false;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	vector<string> ElementIds;

	// 판단 1. ElementIds에 넣을 값은 m_ActiveDocument->Elements의 각 항목에서 가져온다.
	for (const auto& Element : m_ActiveDocument->Elements)
	{
		if (Element.strGroupId == strGroupId && Is_ElementPreviewAdmitted(Element))
		{
			ElementIds.push_back(Element.strElementId);
		}
	}

	// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (ElementIds.empty())
	{
		m_Preview.strStatus =
			"Group Solo has no visible authoring-admitted Element to play; hard-locked Elements remain editable and APPROXIMATE Elements remain authoring-preview targets.";
		return false;
	}

	if (m_Sequencer.pSequencer && !m_ProductPreview &&
		((m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.action.") &&
		  m_ActiveDocument->strEffectAssetId.ends_with(".full.restore")) ||
		 Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId)))
	{
		return Try_PreviewElementsTimeline(ElementIds, false);
	}

	const string strPreviousElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousGroup = m_Preview.strPreviewIsolationGroupId;

	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId = strGroupId;

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP))
	{
		m_Preview.strPreviewIsolationElementId = strPreviousElement;
		m_Preview.strPreviewIsolationGroupId = strPreviousGroup;
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

// strEffectAssetId가 비어 있는 경우 또는 strCueId가 비어 있는 경우 false를 반환한다. strCueId 값을 m_Preview.strPreviewIsolationModelCueId에 기록한다.
bool_t CEffect_Tool::Try_SoloModelCue(const string& strEffectAssetId, const string& strCueId)
{
	if (strEffectAssetId.empty() || strCueId.empty())
	{
		return false;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	// 판단 1. 요청한 모델 큐가 현재 문서에 실제로 있는지 본다. 존재하는 큐에만 Solo 필터를 켜 다른 자산의 동명 입력이 표시되지 않게 한다.
	if ((ranges::find(m_ActiveDocument->ModelCues, strCueId, &EFFECT_MODEL_CUE_DESC::strCueId) ==
		 m_ActiveDocument->ModelCues.end()))
	{
		m_Preview.strStatus = "Model Cue Solo rejected a missing stable Cue ID.";
		return false;
	}

	const string strPreviousCue = m_Preview.strPreviewIsolationModelCueId;
	const EFFECT_PREVIEW_FILTER ePreviousFilter = m_Preview.eFilter;

	m_Preview.strPreviewIsolationModelCueId = strCueId;

	if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUE))
	{
		m_Preview.strPreviewIsolationModelCueId = strPreviousCue;
		m_Preview.eFilter = ePreviousFilter;
		return false;
	}

	Start_WorldPreviewFromBeginning();

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 또는 m_bOccurrenceTuningDirty 조건이 켜진 경우 false를 반환한다. strComponentAssetId 값을 m_EffectDetail.strSelectedComponentId에 기록한다. 입력 strComponentAssetId를 CEffectCatalog::Find_Component에 전달한다.
bool_t CEffect_Tool::Try_SelectComponent(const string& strEffectAssetId, const string& strComponentAssetId)
{
	// 판단 1. 미적용 초안과 발생 보정을 보호한 뒤 요청한 문서를 로드한다. 대상 컴포넌트를 확인하고 나서만 편집 선택을 새 대상으로 바꾼다.
	if (Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty)
	{
		m_strElementStatus = "Save, Apply, or Revert the open Detail/tuning work before selecting a Component.";
		return false;
	}

	if (!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != strEffectAssetId)
	{
		if (!Try_LoadDocument(strEffectAssetId))
		{
			return false;
		}
	}

	const shared_ptr<const EFFECT_COMPONENT_DESC> Component = CEffectCatalog::Find_Component(strComponentAssetId);

	if (nullptr == Component ||
		(Component->strSourceEffectAssetId != strEffectAssetId && Component->strComponentAssetId != strEffectAssetId))
	{
		m_strElementStatus = "Selected Component is not admitted by this Assembly.";
		return false;
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::COMPONENT;
	m_EffectDetail.strSelectedComponentId = strComponentAssetId;
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_strElementStatus = "Selected stable Effect Component.";

	return true;
}

// strComponentAssetId 값을 m_EffectDetail.strSelectedComponentId에 기록한다. 입력 strComponentAssetId를 CEffectCatalog::Find_Component에 전달한다.
bool_t CEffect_Tool::Try_SelectEmitter(
	const string& strEffectAssetId, const string& strComponentAssetId, const string& strEmitterId)
{
	const shared_ptr<const EFFECT_COMPONENT_DESC> Component = CEffectCatalog::Find_Component(strComponentAssetId);

	// 판단 1. Component의 멤버 Emitters에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Component ||
		(Component->strSourceEffectAssetId != strEffectAssetId && Component->strComponentAssetId != strEffectAssetId))
	{
		m_strElementStatus = "Selected Emitter has no admitted Component.";
		return false;
	}

	const auto Emitter = ranges::find(Component->Emitters, strEmitterId, &EFFECT_COMPONENT_EMITTER_DESC::strEmitterId);
	const string strActiveDocumentId =
		m_ActiveDocument.has_value() ? m_ActiveDocument->strEffectAssetId : strEffectAssetId;

	if (Component->Emitters.end() == Emitter || !Try_SelectElement(strActiveDocumentId, Emitter->strElementId))
	{
		m_strElementStatus = "Selected Emitter identity is no longer present.";
		return false;
	}

	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::EMITTER;
	m_EffectDetail.strSelectedComponentId = strComponentAssetId;
	m_EffectDetail.strSelectedEmitterId = strEmitterId;
	m_EffectDetail.strSelectedSourceModuleId.clear();

	if (const EFFECT_ELEMENT_DESC* pElement = Find_SelectedElement();
		nullptr != pElement && !pElement->ResourceBindings.empty())
	{
		m_ResourceBrowser.strSelectedResourceSlotId = pElement->ResourceBindings.front().strSlotId;
		m_ResourceBrowser.eResourceLibraryFileKind = Resource_FileKind(pElement->ResourceBindings.front());
	}

	m_strElementStatus = "Selected source Emitter; Renderer, Resources, and Module Stack are active.";

	return true;
}

// Try_SelectEmitter에서 strEffectAssetId, strComponentAssetId, strEmitterId를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffect_Tool::Try_SelectSourceModule(
	const string& strEffectAssetId,
	const string& strComponentAssetId,
	const string& strEmitterId,
	const string& strModuleStableId)
{
	if (!Try_SelectEmitter(strEffectAssetId, strComponentAssetId, strEmitterId))
	{
		return false;
	}

	const EFFECT_ELEMENT_DESC* pElement = Find_SelectedElement();

	if (nullptr == pElement ||
		(ranges::find(pElement->SourceRecipe.Modules, strModuleStableId, &EFFECT_SOURCE_MODULE_DESC::strStableId) ==
		 pElement->SourceRecipe.Modules.end()))
	{
		m_strElementStatus = "Selected source Module identity is no longer present.";
		return false;
	}

	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::SOURCE_MODULE;
	m_EffectDetail.strSelectedSourceModuleId = strModuleStableId;
	m_strElementStatus = "Selected source Module; Effect Detail follows its source class.";

	return true;
}

// 입력 strEffectAssetId를 CEffectCatalog::Find_Assembly에 전달한다.
bool_t CEffect_Tool::Try_SelectFirstEmitter(const string& strEffectAssetId, const string& strComponentAssetId)
{
	if (!strComponentAssetId.empty())
	{
		const shared_ptr<const EFFECT_COMPONENT_DESC> Component = CEffectCatalog::Find_Component(strComponentAssetId);

		if (nullptr != Component && !Component->Emitters.empty())
		{
			return Try_SelectEmitter(
				strEffectAssetId,
				Component->strComponentAssetId,
				Component->Emitters.front().strEmitterId);
		}

		m_strElementStatus = "The selected Component has no admitted Emitter.";
		return false;
	}

	const shared_ptr<const EFFECT_ASSEMBLY_DESC> Assembly = CEffectCatalog::Find_Assembly(strEffectAssetId);

	// 판단 1. Assembly의 참조를 얻은 경우에만 멤버 ComponentCues에 접근한다.
	if (nullptr != Assembly)
	{
		for (const EFFECT_COMPONENT_CUE_DESC& Cue : Assembly->ComponentCues)
		{
			const shared_ptr<const EFFECT_COMPONENT_DESC> Component =
				CEffectCatalog::Find_Component(Cue.strComponentAssetId);

			// 판단 1-1. Component의 멤버 strComponentAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == Component || Component->Emitters.empty())
			{
				continue;
			}

			return Try_SelectEmitter(
				strEffectAssetId,
				Component->strComponentAssetId,
				Component->Emitters.front().strEmitterId);
		}
	}

	m_strElementStatus = "The selected Skill has no admitted Emitter.";

	return false;
}

// m_ActiveDocument가 설정되지 않은 경우 false를 반환한다. EFFECT_PREVIEW_FILTER::SOLO_PARTICLE_SYSTEM 값을 m_Preview.eFilter에 기록한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
bool_t CEffect_Tool::Try_TestParticleSystem()
{
	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		m_Preview.strStatus = "Load an Effect before starting a Particle System test.";
		return false;
	}

	if (Has_ClassMovieContext())
	{
		return Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_PARTICLE_SYSTEM);
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(Staged))
	{
		m_Preview.strStatus = "Particle System test rejected: the draft is missing.";
		return false;
	}

	const bool_t bHasParticles = std::any_of(Staged.Elements.begin(), Staged.Elements.end(), Is_ParticleElement);

	if (!bHasParticles)
	{
		m_Preview.strStatus = "Particle System test rejected: no Particle layers exist.";
		return false;
	}

	const EFFECT_PREVIEW_FILTER ePreviousFilter = m_Preview.eFilter;
	const f32_t fPreviousTime = m_Preview.fTimeSeconds;
	const f32_t fPreviousDuration = m_Preview.fDurationSeconds;
	const bool_t bPreviousPlaying = m_Preview.bPlaying;

	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::SOLO_PARTICLE_SYSTEM;
	m_Preview.fTimeSeconds = 0.f;
	Recalculate_PreviewDuration(Build_PreviewDocument(Staged));

	if (!Stage_WorldPreview(Staged))
	{
		m_Preview.eFilter = ePreviousFilter;
		m_Preview.fTimeSeconds = fPreviousTime;
		m_Preview.fDurationSeconds = fPreviousDuration;
		m_Preview.bPlaying = bPreviousPlaying;
		return false;
	}

	// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock())
	{
		Reset_ProductCueSnapshot();
		Restart_SynchronizedAnimationSequence();
		pObject->Reset();

		const f32_t fEffectSampleSeconds = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);
		string TransformError;
		bool_t bTransformApplied = true;

		if (m_bValtanBossPatternTransformHistoryRequired)
		{
			bTransformApplied = Seek_ValtanBossPatternTransformHistory(pObject, fEffectSampleSeconds, TransformError);
		}
		else
		{
			pObject->Set_SampleTime(fEffectSampleSeconds);
		}

		if (!bTransformApplied)
		{
			pObject->Set_Visible(false);
			Set_SynchronizedAnimationPaused(true);
			m_Preview.bPlaying = false;
			m_Preview.strStatus = "Valtan particle test could not restore the transform history. " + TransformError;
			return false;
		}

		m_Preview.bPreviewVisibleRequested = true;
		m_Preview.bPlaying = true;
	}
	else
	{
		m_Preview.bPlaying = false;
	}

	m_Preview.strStatus = "Testing all Particle layers without Model Cues, Decals, or other kinds.";
	m_EffectDetail.strStatus = m_EffectDetail.bParticleSystemDraftDirty
								   ? "Test uses the live Particle System draft; Apply then Save to persist."
								   : "Testing the committed Particle System.";

	return true;
}

// m_ActiveDocument가 설정되지 않은 경우 또는 m_EffectDetail.strSelectedElementId가 비어 있는 경우 false를 반환한다. EFFECT_PREVIEW_FILTER::COMPLETE 값을 m_Preview.eFilter에 기록한다. Apply_DetailDraft에 Staged를 인자로 전달한다.
bool_t CEffect_Tool::Try_TestSelectedElement()
{
	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || m_EffectDetail.strSelectedElementId.empty())
	{
		m_Preview.strStatus = "Select an Element before starting a test preview.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(Staged))
	{
		m_Preview.strStatus = "Element test rejected: the Detail draft target is missing.";
		return false;
	}

	const auto Selected =
		ranges::find(Staged.Elements, m_EffectDetail.strSelectedElementId, &EFFECT_ELEMENT_DESC::strElementId);

	// 판단 2. Staged.Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Selected == Staged.Elements.end())
	{
		m_Preview.strStatus = "Element test rejected: the selected Element is missing.";
		return false;
	}

	if (!Is_ElementPreviewAdmitted(*Selected))
	{
		m_Preview.strStatus =
			!Is_EffectElementAuthoringExecutionTarget(*Selected)
				? "Element test is locked by material/runtime fail-closed admission; editing and Save remain available."
				: "Element test is unavailable while the authored Element is hidden.";
		return false;
	}

	const EFFECT_PREVIEW_FILTER ePreviousFilter = m_Preview.eFilter;
	const f32_t fPreviousTime = m_Preview.fTimeSeconds;
	const f32_t fPreviousDuration = m_Preview.fDurationSeconds;
	const bool_t bPreviousPlaying = m_Preview.bPlaying;
	EFFECT_DOCUMENT_DESC TestDocument = Staged;
	TestDocument.Elements.clear();

	// 판단 3. TestDocument.Elements에 넣을 값은 Staged.Elements의 각 항목에서 가져온다.
	for (const auto& Element : Staged.Elements)
	{
		if (Element.strElementId == m_EffectDetail.strSelectedElementId)
		{
			TestDocument.Elements.push_back(Element);
		}
	}

	TestDocument.ModelCues.clear();
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_Preview.fTimeSeconds = Resolve_EffectTimelineTime(Selected->Detail.Timing.fStartDelaySeconds);
	Recalculate_PreviewDuration(TestDocument);

	if (!Stage_WorldPreview(TestDocument))
	{
		m_Preview.eFilter = ePreviousFilter;
		m_Preview.fTimeSeconds = fPreviousTime;
		m_Preview.fDurationSeconds = fPreviousDuration;
		m_Preview.bPlaying = bPreviousPlaying;
		return false;
	}

	m_Preview.eFilter = ePreviousFilter;
	m_EffectDetail.bDetailDraftPreviewRestartRequested = false;

	// 판단 4. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock())
	{
		Reset_ProductCueSnapshot();
		/* Seek uses the requested play state when deciding whether to hold the
		   model. Commit it only after the test document staged successfully. */
		m_Preview.bPlaying = true;
		Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
		float4x4_t Root{};
		const bool_t bRootResolved = Resolve_PreviewRoot(Root);

		if (bRootResolved)
		{
			pObject->Set_RootWorld(Root);
		}

		pObject->Reset();

		const f32_t fEffectSampleSeconds = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);
		string TransformError;
		bool_t bTransformApplied = true;

		if (m_bValtanBossPatternTransformHistoryRequired)
		{
			bTransformApplied = Seek_ValtanBossPatternTransformHistory(pObject, fEffectSampleSeconds, TransformError);
		}
		else
		{
			pObject->Set_SampleTime(fEffectSampleSeconds);
		}

		if (!bTransformApplied)
		{
			pObject->Set_Visible(false);
			Set_SynchronizedAnimationPaused(true);
			m_Preview.bPlaying = false;
			m_Preview.strStatus = "Valtan element test could not restore the transform history. " + TransformError;
			return false;
		}

		pObject->Set_Visible(bRootResolved && Is_ProductCueVisible(m_Preview.fTimeSeconds));
		m_Preview.bPreviewVisibleRequested = true;
	}
	else
	{
		m_Preview.bPlaying = false;
	}

	m_Preview.strStatus = "Testing selected Element from " + std::to_string(m_Preview.fTimeSeconds) + " s.";
	m_EffectDetail.strStatus = m_EffectDetail.bDetailDraftDirty
								   ? "Test uses the live Detail draft; Apply Detail then Save to persist."
								   : "Testing the committed Detail; Save is only required after Apply.";

	return true;
}

NS_END

NS_BEGIN(EffectToolDetail)

// group 항목을 groups 끝에 추가해 수집한 순서를 보존한다.
vector<ATTACHMENT_ELEMENT_GROUP> Build_AttachmentElementGroups(
	const Client::EFFECT_DOCUMENT_DESC& document, const string& elementId)
{
	vector<ATTACHMENT_ELEMENT_GROUP> groups;
	// The view is scoped to this call: a draft mutation never leaves cached pointers.
	// Numeric bits preserve the existing hexfloat key's signed-zero distinction.
	using GROUP_IDENTITY = tuple<
		bool,
		bool,
		unsigned,
		string_view,
		string_view,
		string_view,
		array<uint32_t, 16u>,
		string_view,
		bool,
		string_view>;
	map<GROUP_IDENTITY, size_t> indices;
	vector<vector<const EFFECT_ELEMENT_DESC*>> members;

	for (const auto& element : document.Elements)
	{
		// 판단 1. 이번 순회의 ID 기준은 elementId이다. element.strElementId 값이 다르면 이 항목을 건너뛴다.
		if (!elementId.empty() && element.strElementId != elementId)
		{
			continue;
		}

		const auto& attachment = element.ActionCueAttachment;

		// 숫자 키와 편집기에 표시할 문자열 키의 축 순서를 동일하게 유지한다.
		const auto& Socket = attachment.SocketLocalTransform;
		const float3_t* const Channels[] = {
			&Socket.vPosition,
			&Socket.vRotationDegrees,
			&Socket.vScale,
			&Socket.vVelocityPerSecond,
			&Socket.vRevolutionDegreesPerSecond};
		array<uint32_t, 16u> anchorBits{};

		if (attachment.bEnabled)
		{
			anchorBits[0] = std::bit_cast<uint32_t>(attachment.fSnapshotRootSourceBasisYawDegrees);
			size_t component = 1u;

			for (const auto* pValue : Channels)
			{
				anchorBits[component++] = std::bit_cast<uint32_t>(pValue->x);
				anchorBits[component++] = std::bit_cast<uint32_t>(pValue->y);
				anchorBits[component++] = std::bit_cast<uint32_t>(pValue->z);
			}
		}

		const auto [found, inserted] = indices.emplace(
			GROUP_IDENTITY{
				attachment.bEnabled,
				attachment.bEnabled && attachment.bFollow,
				attachment.bEnabled ? static_cast<unsigned>(attachment.eOrientation) : 0u,
				attachment.bEnabled ? string_view(attachment.strModelCueId) : string_view{},
				attachment.bEnabled ? string_view(attachment.strRuntimeBoneName) : string_view{},
				attachment.bEnabled ? string_view(attachment.strRuntimeAnchorSlotId) : string_view{},
				anchorBits,
				Is_ManualElementGroupMember(element) ? string_view(element.strGroupId) : string_view{},
				element.TransformInheritance.bEnabled,
				element.TransformInheritance.strMasterElementId},
			groups.size());

		if (inserted)
		{
			ostringstream key;
			key << std::hexfloat;
			string label;

			if (!attachment.bEnabled)
			{
				key << "unattached";
				label = "Unattached / Effect root";

				// Explicit manual groups share an anchor but retain independent
				// edit centers. Native source groups keep the existing grouping.
				if (Is_ManualElementGroupMember(element))
				{
					key << "|manual|" << std::quoted(element.strGroupId);
					label = ManualGroup_Label(element.strGroupId) + " / Effect root";
				}
			}
			else
			{
				key << "attachment|" << attachment.bFollow << '|' << static_cast<unsigned>(attachment.eOrientation)
					<< '|' << std::quoted(attachment.strModelCueId) << '|' << std::quoted(attachment.strRuntimeBoneName)
					<< '|' << std::quoted(attachment.strRuntimeAnchorSlotId) << '|'
					<< attachment.fSnapshotRootSourceBasisYawDegrees;

				for (const auto* pValue : Channels)
				{
					key << '|' << pValue->x << '|' << pValue->y << '|' << pValue->z;
				}

				const string owner =
					attachment.strModelCueId.empty() ? "Source model" : "Model " + attachment.strModelCueId;

				label = attachment.bFollow
							? ((attachment.strRuntimeBoneName.empty() ? "Root" : attachment.strRuntimeBoneName) +
							   " / " + owner)
							: "Captured root / " + owner;

				if (document.SourceModelPreview && document.SourceModelPreview->strActorProfileId == "MN_RPCT_05" &&
					attachment.bFollow && attachment.strModelCueId.empty())
				{
					if (attachment.strRuntimeBoneName == "b_wp_2")
					{
						label = "Left hand / " + label;
					}
					else if (attachment.strRuntimeBoneName == "b_wp_1")
					{
						label = "Right hand / " + label;
					}
				}

				if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
				{
					label += " / Owner yaw";
				}

				if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
				{
					label += " / Camera view";
				}
			}

			if (attachment.bEnabled && Is_ManualElementGroupMember(element))
			{
				key << "|manual|" << std::quoted(element.strGroupId);
				label = ManualGroup_Label(element.strGroupId) + " / " + label;
			}

			key << "|inherit|" << element.TransformInheritance.bEnabled << '|'
				<< std::quoted(element.TransformInheritance.strMasterElementId);

			const auto groupKey = key.str();
			ATTACHMENT_ELEMENT_GROUP group;
			group.key = groupKey;
			group.label = std::move(label);
			group.manual = Is_ManualElementGroupMember(element);
			group.startSeconds = element.Detail.Timing.fStartDelaySeconds;
			group.rootLocal = !attachment.bEnabled;
			group.anchorEditable = !document.bSourceContract && attachment.bEnabled && attachment.bFollow &&
								   !attachment.strRuntimeBoneName.empty() &&
								   attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW;
			group.anchorPosition = attachment.SocketLocalTransform.vPosition;
			group.anchorRotationDegrees = attachment.SocketLocalTransform.vRotationDegrees;
			group.editable =
				!document.bSourceContract &&
				(group.rootLocal ||
				 (!attachment.bFollow && attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW) ||
				 (attachment.bFollow && !attachment.strRuntimeBoneName.empty() &&
				  attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW));

			if (!group.editable)
			{
				group.editReason =
					document.bSourceContract
						? "SourceContract documents are read-only."
						: "Group position editing requires an effect root, captured root or following bone attachment.";
			}

			groups.push_back(std::move(group));
			members.emplace_back();
		}

		auto& group = groups[found->second];
		group.elementIds.push_back(element.strElementId);
		members[found->second].push_back(&element);
		group.startSeconds = (std::min)(group.startSeconds, element.Detail.Timing.fStartDelaySeconds);

		if (!element.RuntimeCarrier.Is_Empty() || element.SourceTransformTrack || element.TransformInheritance.bEnabled)
		{
			group.editable = false;
			group.editReason =
				"This group uses a runtime carrier, source transform track or master transform. Edit that transform owner instead.";
		}
	}

	for (size_t groupIndex = 0u; groupIndex < groups.size(); ++groupIndex)
	{
		auto& group = groups[groupIndex];
		double x = 0., y = 0., z = 0.;
		const EFFECT_ELEMENT_DESC* first = nullptr;

		for (const auto* found : members[groupIndex])
		{
			if (!first)
			{
				first = &*found;
			}

			const auto& position = found->Detail.Transform.vPosition;
			x += position.x;
			y += position.y;
			z += position.z;

			if ((document.ParticleSystem.fUniformScaleMultiplier != 1.f ||
				 document.ParticleSystem.fYawOffsetDegrees != 0.f) &&
				(first->eKind != found->eKind || first->SourceRecipe.bEnabled != found->SourceRecipe.bEnabled))
			{
				group.editable = false;
				group.editReason =
					"Mixed carriers use different particle-system parent transforms. Edit their positions separately.";
			}
		}

		const double count = static_cast<double>(group.elementIds.size());
		group.center =
			float3_t(static_cast<float>(x / count), static_cast<float>(y / count), static_cast<float>(z / count));
		group.rotationDegrees = first->Detail.Transform.vRotationDegrees;
		group.rotationEditable = group.editable;
		group.rotationEditReason = group.editReason;

		for (const auto* member : members[groupIndex])
		{
			const auto& detail = member->Detail;
			const auto& spin = detail.Transform.vRevolutionDegreesPerSecond;

			// The authored rotation curve interpolates Euler components. A
			// shared quaternion delta cannot preserve that curve in general.
			if (group.rotationEditable && (detail.LinearLerp.bRotation || detail.LinearLerp.bRevolution ||
										   spin.x != 0.f || spin.y != 0.f || spin.z != 0.f))
			{
				group.rotationEditable = false;
				group.rotationEditReason =
					"This group has animated Element rotation. Edit its rotation owner; Group Center remains available.";
			}
		}
	}

	return groups;
}

bool Create_IndependentElementGroup(
	Client::EFFECT_DOCUMENT_DESC& document, const vector<string>& elementIds, string& groupId, string& error)
{
	if (document.bSourceContract || elementIds.empty())
	{
		error = "Select authored Elements before creating an independent group.";
		return false;
	}

	const set<string> selected(elementIds.begin(), elementIds.end());

	if (selected.size() != elementIds.size())
	{
		error = "Group selection contains repeated Element IDs.";
		return false;
	}

	set<string> usedGroups, usedSlots;
	size_t found = 0u;

	for (const auto& element : document.Elements)
	{
		usedGroups.insert(element.strGroupId);
		usedSlots.insert(element.ActionCueAttachment.strRuntimeAnchorSlotId);

		if (!selected.contains(element.strElementId))
		{
			continue;
		}

		++found;

		if (!element.RuntimeCarrier.Is_Empty() || (element.TransformInheritance.bEnabled &&
												   !selected.contains(element.TransformInheritance.strMasterElementId)))
		{
			error =
				"Select a complete transform-owner group without a runtime carrier; the current selection is unchanged.";
			return false;
		}

		const auto& attachment = element.ActionCueAttachment;

		if (attachment.bEnabled && (!attachment.bFollow || attachment.strRuntimeBoneName.empty() ||
									attachment.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW))
		{
			error = "An independent attached group requires a following bone anchor.";
			return false;
		}
	}

	if (found != selected.size())
	{
		error = "A marked Element is no longer present; nothing was grouped.";
		return false;
	}

	for (const auto& element : document.Elements)
	{
		if (!selected.contains(element.strElementId) && element.TransformInheritance.bEnabled &&
			selected.contains(element.TransformInheritance.strMasterElementId))
		{
			error = "Another Element inherits this selection; include it before grouping.";
			return false;
		}
	}

	string nextGroup;

	for (size_t i = 1u;; ++i)
	{
		nextGroup = "manual.selection." + std::to_string(i);

		if (!usedGroups.contains(nextGroup))
		{
			break;
		}
	}

	auto staged = document;
	map<string, string> slots;
	size_t nextSlot = 1u;

	for (auto& element : staged.Elements)
	{
		if (!selected.contains(element.strElementId))
		{
			continue;
		}

		element.strGroupId = nextGroup;
		auto& attachment = element.ActionCueAttachment;

		if (!attachment.bEnabled)
		{
			continue;
		}

		auto foundSlot = slots.find(attachment.strRuntimeAnchorSlotId);

		// 판단 1. slots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 usedSlots.insert을 호출한다.
		if (foundSlot == slots.end())
		{
			string slot;

			do
			{
				slot = "manual.anchor." + std::to_string(nextSlot++);
			} while (usedSlots.contains(slot));

			// Some older resources attach import-scale policy to an exact slot.
			// A group cannot silently change that measured coordinate basis.
			if (Client::CEffectPresentationService::Requires_SourceBoneImportScaleNormalization(
					document.strEffectAssetId,
					attachment.strRuntimeAnchorSlotId) !=
				Client::CEffectPresentationService::Requires_SourceBoneImportScaleNormalization(
					document.strEffectAssetId,
					slot))
			{
				error =
					"This anchor has slot-specific import scaling; independent grouping would change its source basis.";
				return false;
			}

			usedSlots.insert(slot);
			foundSlot = slots.emplace(attachment.strRuntimeAnchorSlotId, std::move(slot)).first;
		}

		attachment.strRuntimeAnchorSlotId = foundSlot->second;
	}

	if (!Client::CEffectDocumentCodec::Validate(staged, error))
	{
		return false;
	}

	document = std::move(staged);
	groupId = std::move(nextGroup);
	error.clear();

	return true;
}

// 직접 호출 · CEffect_Tool::Try_SetAttachmentGroupStart(Effect_Tool_Detail.cpp)
// Client::CEffectDocumentCodec::Validate(staged, error) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 document로 이동해 보관한다. 입력 document를 Build_AttachmentElementGroups에 전달한다.
bool Set_AttachmentGroupStart(
	Client::EFFECT_DOCUMENT_DESC& document, const string& groupKey, const float startSeconds, string& error)
{
	const auto groups = Build_AttachmentElementGroups(document);
	const auto group = ranges::find(groups, groupKey, &ATTACHMENT_ELEMENT_GROUP::key);

	// 판단 1. startSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (group == groups.end() || !group->manual || !std::isfinite(startSeconds) || startSeconds < 0.f ||
		startSeconds > 600.f)
	{
		error = "Select an independent group and a start time between 0 and 600 seconds.";
		return false;
	}

	const float delta = startSeconds - group->startSeconds;
	auto staged = document;

	for (auto& element : staged.Elements)
	{
		if (std::find(group->elementIds.begin(), group->elementIds.end(), element.strElementId) ==
			group->elementIds.end())
		{
			continue;
		}

		if (!element.RuntimeCarrier.Is_Empty())
		{
			error = "A runtime carrier owns this group's clock; timing was preserved.";
			return false;
		}

		element.Detail.Timing.fStartDelaySeconds += delta;

		// Source tracks sample effectTime + origin. Preserve each member's
		// original motion/material phase at the newly placed group start.
		if (element.SourceTransformTrack)
		{
			element.SourceTransformTrack->fSourceTimeOriginSeconds -= delta;
		}
	}

	if (!Client::CEffectDocumentCodec::Validate(staged, error))
	{
		return false;
	}

	document = std::move(staged);
	error.clear();

	return true;
}

// 같은 제한을 소켓·시작점·보간 끝점에 적용해야 묶음을 통째로 반영할 수 있다.
static bool Is_FiniteVector(const float3_t& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
}

static bool Is_WithinTransformLimit(const float3_t& Value, float fLimit)
{
	return Is_FiniteVector(Value) && std::abs(Value.x) <= fLimit && std::abs(Value.y) <= fLimit &&
		   std::abs(Value.z) <= fLimit;
}

static float3_t Translate_Position(const float3_t& Position, const float3_t& Delta)
{
	return {Position.x + Delta.x, Position.y + Delta.y, Position.z + Delta.z};
}

static DirectX::XMVECTOR To_RotationQuaternion(const float3_t& Degrees)
{
	return XMQuaternionRotationRollPitchYaw(
		XMConvertToRadians(Degrees.x),
		XMConvertToRadians(Degrees.y),
		XMConvertToRadians(Degrees.z));
}

static float3_t Rotate_Direction(const float3_t& Direction, DirectX::FXMVECTOR Rotation)
{
	float3_t Rotated;

	XMStoreFloat3(&Rotated, XMVector3Rotate(XMLoadFloat3(&Direction), Rotation));

	return Rotated;
}

// 위치만 기준점까지의 상대 벡터로 바꾼다. 속도는 방향 벡터이므로 평행 이동을 적용하지 않는다.
static float3_t Rotate_Position(const float3_t& Position, const float3_t& Center, DirectX::FXMVECTOR Rotation)
{
	const float3_t Relative{Position.x - Center.x, Position.y - Center.y, Position.z - Center.z};

	return Translate_Position(Center, Rotate_Direction(Relative, Rotation));
}

// groups에서 key 값이 groupKey와 일치하는 항목을 찾는다.
bool Set_AttachmentGroupAnchor(
	Client::EFFECT_DOCUMENT_DESC& document,
	const string& groupKey,
	const float3_t& position,
	const float3_t& rotationDegrees,
	string& error)
{
	if (!Is_WithinTransformLimit(position, 100000.f) || !Is_WithinTransformLimit(rotationDegrees, 36000.f))
	{
		error = "Anchor position/rotation must be finite and within the authored range.";
		return false;
	}

	const auto groups = Build_AttachmentElementGroups(document);
	const auto group = ranges::find(groups, groupKey, &ATTACHMENT_ELEMENT_GROUP::key);

	// 판단 1. 같은 그룹 ID라도 앵커를 편집할 수 있는 그룹인지 먼저 확인한다. 대상 그룹이 유효해야 그 그룹에 속한 요소에만 새 위치·회전을 적용한다.
	if (group == groups.end() || !group->anchorEditable)
	{
		error = "Select an editable following bone anchor group.";
		return false;
	}

	set<string> slots;

	for (const auto& element : document.Elements)
	{
		if (std::find(group->elementIds.begin(), group->elementIds.end(), element.strElementId) !=
			group->elementIds.end())
		{
			slots.insert(element.ActionCueAttachment.strRuntimeAnchorSlotId);
		}
	}

	// A runtime slot owns exactly one socket transform; never create two
	// conflicting definitions by changing only one of its member groups.
	for (const auto& element : document.Elements)
	{
		if (element.ActionCueAttachment.bEnabled &&
			slots.contains(element.ActionCueAttachment.strRuntimeAnchorSlotId) &&
			std::find(group->elementIds.begin(), group->elementIds.end(), element.strElementId) ==
				group->elementIds.end())
		{
			error =
				"This runtime anchor is shared by another group; keep its socket transform consistent before editing.";
			return false;
		}
	}

	for (auto& element : document.Elements)
	{
		if (std::find(group->elementIds.begin(), group->elementIds.end(), element.strElementId) !=
			group->elementIds.end())
		{
			auto& socket = element.ActionCueAttachment.SocketLocalTransform;
			const auto oldRotation = socket.vRotationDegrees;

			if ((oldRotation.x != rotationDegrees.x || oldRotation.y != rotationDegrees.y ||
				 oldRotation.z != rotationDegrees.z) &&
				Has_SourceLockedAxisSprite(element))
			{
				element.Detail.Sprite.bFollowEmitterAxisRotation = true;
			}

			socket.vPosition = position;
			socket.vRotationDegrees = rotationDegrees;
		}
	}

	error.clear();

	return true;
}

// groups에서 key 값이 groupKey와 일치하는 항목을 찾는다.
bool Translate_AttachmentElementGroup(
	Client::EFFECT_DOCUMENT_DESC& document, const string& groupKey, const float3_t& delta, string& error)
{
	if (!Is_FiniteVector(delta))
	{
		error = "Group translation must be finite; all Elements are unchanged.";
		return false;
	}

	const auto groups = Build_AttachmentElementGroups(document);
	const auto group = ranges::find(groups, groupKey, &ATTACHMENT_ELEMENT_GROUP::key);

	// 판단 1. groups의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (group == groups.end())
	{
		error = "The attachment group changed. Select its current anchor group again.";
		return false;
	}

	if (!group->editable)
	{
		error = group->editReason;
		return false;
	}

	// EffectToolDetail::Translate_AttachmentElementGroup의 edits에서 index, start를 함께 보관한다.
	struct POSITION_EDIT
	{
		size_t index;
		float3_t start, end;
		bool hasEnd;
	};
	vector<POSITION_EDIT> edits;

	// 판단 2. edits에 넣을 값은 group->elementIds의 각 항목에서 가져온다.
	for (const auto& id : group->elementIds)
	{
		const auto member = ranges::find(document.Elements, id, &EFFECT_ELEMENT_DESC::strElementId);

		// 판단 2-1. document.Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (member == document.Elements.end())
		{
			error = "A group member is unavailable; all Elements are unchanged.";
			return false;
		}

		POSITION_EDIT edit{
			static_cast<size_t>(member - document.Elements.begin()),
			Translate_Position(member->Detail.Transform.vPosition, delta),
			Translate_Position(member->Detail.LinearLerp.vEndPosition, delta),
			member->Detail.LinearLerp.bPosition};

		if (!Is_WithinTransformLimit(edit.start, 100000.f) ||
			(edit.hasEnd && !Is_WithinTransformLimit(edit.end, 100000.f)))
		{
			error = "Group translation exceeds an Element position range; all Elements are unchanged.";
			return false;
		}

		edits.push_back(edit);
	}

	// 판단 3. 한 요소라도 범위를 넘으면 원래 위치가 유지되도록 검사를 마친 뒤 한 번에 적용한다.
	for (const auto& edit : edits)
	{
		auto& detail = document.Elements[edit.index].Detail;
		detail.Transform.vPosition = edit.start;

		if (edit.hasEnd)
		{
			detail.LinearLerp.vEndPosition = edit.end;
		}
	}

	error.clear();

	return true;
}

// 모든 요소의 회전 결과가 유효할 때만 시작과 끝 변환을 함께 바꾼다.
bool Rotate_AttachmentElementGroup(
	Client::EFFECT_DOCUMENT_DESC& document,
	const string& groupKey,
	const float3_t& rotationDegrees,
	string& error,
	const float3_t* pivot,
	const string& elementId)
{
	if (!Is_WithinTransformLimit(rotationDegrees, 36000.f))
	{
		error = "Group rotation must be finite and within +/-36000 degrees; all Elements are unchanged.";
		return false;
	}

	const auto groups = Build_AttachmentElementGroups(document);
	const auto group = ranges::find(groups, groupKey, &ATTACHMENT_ELEMENT_GROUP::key);

	// 판단 1. groups의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (group == groups.end())
	{
		error = "The attachment group changed. Select its current anchor group again.";
		return false;
	}

	if (elementId.empty())
	{
		if (!group->rotationEditable)
		{
			error = group->rotationEditReason;
			return false;
		}
	}
	else
	{
		const auto target = Build_AttachmentElementGroups(document, elementId);

		if (target.empty() || !target.front().rotationEditable)
		{
			error = target.empty() ? "The rotation target is unavailable." : target.front().rotationEditReason;
			return false;
		}
	}

	if (!pivot && !group->editable)
	{
		error =
			"Group center is unavailable across distinct transform owners. Choose Anchor origin, Custom point or Element origin.";
		return false;
	}

	const float3_t center = pivot ? *pivot : group->center;

	if (!Is_WithinTransformLimit(center, 100000.f))
	{
		error = "Rotation pivot must be finite and within +/-100000 metres.";
		return false;
	}

	float3_t referenceRotation = group->rotationDegrees;

	if (!elementId.empty())
	{
		if (std::find(group->elementIds.begin(), group->elementIds.end(), elementId) == group->elementIds.end())
		{
			error = "The rotation target is no longer in this group; all Elements are unchanged.";
			return false;
		}

		const auto member = ranges::find(document.Elements, elementId, &EFFECT_ELEMENT_DESC::strElementId);
		referenceRotation = member->Detail.Transform.vRotationDegrees;
	}

	// 행 벡터 순서로 기존 회전을 제거한 뒤 편집한 회전을 적용한다.
	const auto delta = XMQuaternionNormalize(XMQuaternionMultiply(
		XMQuaternionInverse(To_RotationQuaternion(referenceRotation)),
		To_RotationQuaternion(rotationDegrees)));
	// EffectToolDetail::Rotate_AttachmentElementGroup의 edits에서 index, transform를 함께 보관한다.
	struct ROTATION_EDIT
	{
		size_t index;
		Client::EFFECT_TRANSFORM_DESC transform;
		Client::EFFECT_LINEAR_LERP_DESC lerp;
		bool followAxis;
	};
	vector<ROTATION_EDIT> edits;

	for (const auto& id : group->elementIds)
	{
		// 판단 2. id와 elementId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (!elementId.empty() && id != elementId)
		{
			continue;
		}

		const auto member = ranges::find(document.Elements, id, &EFFECT_ELEMENT_DESC::strElementId);

		if (member == document.Elements.end())
		{
			error = "A group member is unavailable; all Elements are unchanged.";
			return false;
		}

		ROTATION_EDIT edit{
			static_cast<size_t>(member - document.Elements.begin()),
			member->Detail.Transform,
			member->Detail.LinearLerp,
			member->Detail.Sprite.bFollowEmitterAxisRotation || Has_SourceLockedAxisSprite(*member)};

		edit.transform.vPosition = Rotate_Position(edit.transform.vPosition, center, delta);
		edit.transform.vVelocityPerSecond = Rotate_Direction(edit.transform.vVelocityPerSecond, delta);
		DirectX::SimpleMath::Quaternion composed;

		XMStoreFloat4(
			&composed,
			XMQuaternionNormalize(XMQuaternionMultiply(To_RotationQuaternion(edit.transform.vRotationDegrees), delta)));

		const auto angles = composed.ToEuler();
		edit.transform.vRotationDegrees =
			edits.empty()
				? rotationDegrees
				: float3_t(XMConvertToDegrees(angles.x), XMConvertToDegrees(angles.y), XMConvertToDegrees(angles.z));

		if (edit.lerp.bPosition)
		{
			edit.lerp.vEndPosition = Rotate_Position(edit.lerp.vEndPosition, center, delta);
		}

		if (edit.lerp.bVelocity)
		{
			edit.lerp.vEndVelocityPerSecond = Rotate_Direction(edit.lerp.vEndVelocityPerSecond, delta);
		}

		if (!Is_WithinTransformLimit(edit.transform.vPosition, 100000.f) ||
			!Is_WithinTransformLimit(edit.transform.vRotationDegrees, 36000.f) ||
			!Is_WithinTransformLimit(edit.transform.vVelocityPerSecond, 100000.f) ||
			(edit.lerp.bPosition && !Is_WithinTransformLimit(edit.lerp.vEndPosition, 100000.f)) ||
			(edit.lerp.bVelocity && !Is_WithinTransformLimit(edit.lerp.vEndVelocityPerSecond, 100000.f)))
		{
			error = "Group rotation exceeds an Element transform range; all Elements are unchanged.";
			return false;
		}

		edits.push_back(edit);
	}

	for (const auto& edit : edits)
	{
		auto& detail = document.Elements[edit.index].Detail;
		detail.Transform = edit.transform;
		detail.LinearLerp = edit.lerp;
		// An explicit placement edit opts only locked-axis sprites into the
		// existing emitter-basis path; original replay remains unchanged.
		detail.Sprite.bFollowEmitterAxisRotation = edit.followAxis;
	}

	error.clear();

	return true;
}

// Marks가 비어 있는 경우 이 단계에서 반환한다.
void Prune_MissingElementMarks(const Client::EFFECT_DOCUMENT_DESC& Document, set<string, std::less<>>& Marks)
{
	if (Marks.empty())
	{
		return;
	}

	// This view lives only during pruning: no pointers survive a document edit.
	unordered_set<string_view> ElementIds;
	ElementIds.reserve(Document.Elements.size());

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		ElementIds.insert(Element.strElementId);
	}

	// 판단 1. Marks에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = Marks.begin(); it != Marks.end();)
	{
		if (!ElementIds.contains(*it))
		{
			it = Marks.erase(it);
			continue;
		}

		++it;
	}
}

// "manual."를 Element::strGroupId의 starts_with에 전달해 얻은 결과를 반환한다.
bool_t Is_ManualElementGroupMember(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Element.strGroupId.starts_with("manual.");
}

// strLeaf의 접두사를 "hit"와 비교해 문자열을 분류한다.
string ManualGroup_Label(const string& strGroupId)
{
	const size_t iSeparator = strGroupId.find_last_of('.');
	const string strLeaf = string::npos == iSeparator ? strGroupId : strGroupId.substr(iSeparator + 1u);
	const size_t ray = strGroupId.rfind(".ray.");

	if (ray != string::npos && ray + 5u < strGroupId.size())
	{
		return "Ray " + strGroupId.substr(ray + 5u) + " | " + strGroupId;
	}

	if (strLeaf.starts_with("hit") && strLeaf.size() > 3u)
	{
		return "Hit " + strLeaf.substr(3u) + " | " + strGroupId;
	}

	return strGroupId;
}

// string(Element.bVisible 조건을 만족하는 경우 "[ON] "를 반환한다. 그 밖에는 "[OFF] ") + strLeaf + "##" + Element.strElementId를 반환한다.
string ManualElement_Label(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const size_t iSeparator = Element.strElementId.find_last_of('.');
	const string strLeaf =
		string::npos == iSeparator ? Element.strElementId : Element.strElementId.substr(iSeparator + 1u);

	return string(Element.bVisible ? "[ON] " : "[OFF] ") + strLeaf + "##" + Element.strElementId;
}

NS_END
