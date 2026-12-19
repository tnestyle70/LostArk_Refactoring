#include "imgui.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringV2Pane.h"
#include "Effect_Tool_V2.h"
#include <cstdio>
#include <cstring>

NS_BEGIN(Client)
NS_BEGIN(EffectAuthoringV2PanePrivate)
using OWNER = EFFECT_RESOURCE_OWNER_KIND;
// 대표 호출 위치 · CEffectAuthoringV2Pane::Render_ToolContents
// name가 비어 있는 경우 id.c_str()를 선택하고 그 밖에는 name.c_str()를 반환한다.
const char* Label(const string& name, const string& id)
{
	return name.empty() ? id.c_str() : name.c_str();
}
// 대표 호출 위치 · CEffectAuthoringV2Pane::Render_ToolContents
// text 값을 인자 value에 기록한다.
bool Edit_Name(const char* label, string& value)
{
	char text[257]{};
	std::snprintf(text, sizeof(text), "%s", value.c_str());

	if (!ImGui::InputText(label, text, sizeof(text)))
	{
		return false;
	}

	value = text;

	return true;
}
// 대표 호출 위치 · CEffectAuthoringV2Pane::Render_ToolContents
// 밀리초 값을 임시 정수로 드래그 편집하고 실제 변경이 있을 때만 원래 값에 반영한다.
bool Edit_Ms(const char* label, uint32_t& value)
{
	int staged = static_cast<int>(value);

	if (!ImGui::DragInt(label, &staged, 1.f, 0, 600000, "%d ms"))
	{
		return false;
	}

	value = static_cast<uint32_t>((std::clamp)(staged, 0, 600000));

	return true;
}
NS_END

using namespace EffectAuthoringV2PanePrivate;

// 생성 인자 editor로 m_Editor를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
// 생성 위치 · CEffect_Tool_V2::Configure_AuthoringWorkspace(Effect_Tool_V2.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffectAuthoringV2Pane::CEffectAuthoringV2Pane(CEffect_Tool_V2& editor) : m_Editor(editor)
{
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_Resource
// key.eOwnerKind 값이 OWNER::V2_LEAF와 다른 경우 그리고 key.eOwnerKind 값이 OWNER::V2_GROUP와 다른 경우 false를 반환한다. key.strStableId, m_Status를 m_Edit.Load에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CEffectAuthoringV2Pane::Open(const EFFECT_RESOURCE_KEY& key)
{
	if (key.eOwnerKind != OWNER::V2_LEAF && key.eOwnerKind != OWNER::V2_GROUP)
	{
		m_Status = "Open this Effect in its original V1 editor.";
		return false;
	}

	return m_Edit.Load(
		key.eOwnerKind == OWNER::V2_LEAF ? EFFECT_V2_RESOURCE_KIND::LEAF : EFFECT_V2_RESOURCE_KIND::GROUP,
		key.strStableId,
		m_Status);
}

// V2 리프인 리소스만 그룹에 넣는다. 허용된 경우 stable ID를 편집 모델에 넘기고 거절 이유는 m_Status에 남긴다.
bool CEffectAuthoringV2Pane::Append(const EFFECT_RESOURCE_KEY& key)
{
	if (key.eOwnerKind != OWNER::V2_LEAF)
	{
		m_Status = "This V2 group accepts native V2 Effect elements. Other owner formats are not converted.";
		return false;
	}

	return m_Edit.Append(key.strStableId, m_Status);
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
// 화면의 “Play All” 항목의 입력 분기에서 requestPlay를 호출해 편집 명령을 적용한다.
void CEffectAuthoringV2Pane::Render_ToolContents()
{
	ImGui::SeparatorText("Current Effect");

	if (m_Edit.Empty())
	{
		ImGui::TextWrapped("Choose Open or Create Effect in the Saved Effects tab.");
		return;
	}

	const bool leaf = m_Edit.Resource_Kind() == EFFECT_V2_RESOURCE_KIND::LEAF;
	ImGui::TextDisabled("%s | %s", leaf ? "V2 Effect" : "V2 Group", m_Edit.Resource_Id().c_str());

	const auto requestPlay = [&](bool selectedOnly)
	{
		m_PlayKey = Current_Key();
		m_PlayChildId.clear();

		if (selectedOnly && !leaf)
		{
			const auto* child = m_Edit.Selected_Child();

			// 판단 1. child의 멤버 strEffectId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!child)
			{
				return;
			}

			m_PlayKey = {OWNER::V2_LEAF, child->strEffectId};
			m_PlayChildId = child->strChildId;
		}

		m_HasPlay = true;
	};

	// 판단 2. ‘Play All’에 선택 입력이 들어온 프레임에만 requestPlay을 호출한다.
	if (ImGui::Button("Play All"))
	{
		requestPlay(false);
	}

	ImGui::SameLine();

	if (ImGui::Button("Play Family"))
	{
		requestPlay(false);
	}

	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("A V2 group is one saved Effect family.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(m_Edit.Selected_Child() == nullptr);

	if (ImGui::Button("Play Element"))
	{
		requestPlay(true);
	}

	ImGui::EndDisabled();

	if (ImGui::Button("Save##V2CurrentEffect"))
	{
		if (m_Edit.Save(m_Status))
		{
			m_SavedKey = Current_Key();

			const auto* document = m_Edit.Selected_Document();

			m_SavedName = leaf && document ? document->strDisplayName : m_Edit.Group().strDisplayName;
			m_HasSaved = true;
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Revert##V2CurrentEffect"))
	{
		m_Edit.Revert(m_Status);
	}

	if (m_Edit.Dirty())
	{
		ImGui::SameLine();
		ImGui::TextUnformatted("Unsaved");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(m_Edit.Dirty());

	if (ImGui::Button("Attach / Spawn Target##V2CurrentEffect"))
	{
		m_Status = m_Editor.Open_Attach(Current_Key()) ? "Attach window opened for the saved Effect."
													   : m_Editor.Document_Status();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Spawn an NPC / boss / preview body target, follow a bone and save bindings. Save the Effect first.");
	}

	if (m_Edit.Empty())
	{
		return;
	}

	if (leaf)
	{
		if (ImGui::Button("Create Group from this Effect"))
		{
			m_Edit.Promote_ToGroup(m_Status);
		}
	}
	else
	{
		if (Edit_Name("Group name", m_Edit.Group().strDisplayName))
		{
			m_Edit.Touch();
		}

		if (Edit_Ms("Group duration (0 = auto)", m_Edit.Group().iDurationMs))
		{
			m_Edit.Touch();
		}

		ImGui::Combo("Add type", &m_AddType, "Mesh\0Texture\0Mesh / Sprite Particle\0Decal\0Trail\0Screen Post\0");
		ImGui::InputTextWithHint("##NewV2ElementName", "Element name", m_ElementName, sizeof(m_ElementName));

		if (ImGui::Button("Add Element"))
		{
			m_Edit.Add_Element(static_cast<EFFECT_V2_TYPE>(m_AddType), m_ElementName[0] ? m_ElementName : "Element");
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_Edit.Selected_Child() == nullptr);

		if (ImGui::Button("Delete Element"))
		{
			m_Edit.Remove_Selected();
		}

		ImGui::EndDisabled();
	}

	for (const auto& child : m_Edit.Group().Children)
	{
		const auto found = m_Edit.Leaves().find(child.strEffectId);
		const string name = found == m_Edit.Leaves().end()
								? child.strEffectId
								: Label(found->second.document.strDisplayName, child.strEffectId);

		ImGui::PushID(child.strChildId.c_str());

		if (ImGui::Selectable(name.c_str(), m_Edit.Selection() == child.strChildId))
		{
			m_Edit.Select(child.strChildId);
		}

		ImGui::PopID();
	}

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
// “Type” 편집 컨트롤을 type에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffectAuthoringV2Pane::Render_DetailContents()
{
	auto* document = m_Edit.Selected_Document();

	// 판단 1. document의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!document)
	{
		ImGui::TextWrapped("Select a Current Effect element to edit its details.");
		return;
	}

	if (Edit_Name("Effect name", document->strDisplayName))
	{
		m_Edit.Touch();
	}

	ImGui::TextDisabled("ID: %s", document->strEffectId.c_str());
	int type = static_cast<int>(document->eType);

	// 판단 2. ‘Type’의 값이 실제로 바뀐 경우에만 document->eType에 static_cast<EFFECT_V2_TYPE>(type) 값을 저장한다.
	if (ImGui::Combo("Type", &type, "Mesh\0Texture\0Mesh / Sprite Particle\0Decal\0Trail\0Screen Post\0"))
	{
		document->eType = static_cast<EFFECT_V2_TYPE>(type);
		document->Desc.eShape = CEffectV2Document::Shape_ForType(document->eType);
		m_Edit.Touch();
	}

	if (m_Edit.Resource_Kind() == EFFECT_V2_RESOURCE_KIND::GROUP)
	{
		if (auto* child = m_Edit.Selected_Child())
		{
			ImGui::SeparatorText("Element Lifetime");
			bool changed = Edit_Ms("Start", child->iStartMs);
			changed |= Edit_Ms("Duration (0 = native lifetime)", child->iDurationMs);
			int stop = static_cast<int>(child->eStop);

			if (ImGui::Combo("End", &stop, "Kill immediately\0Stop emission; keep remaining lifetime\0"))
			{
				child->eStop = static_cast<EFFECT_V2_CHILD_STOP>(stop);
				changed = true;
			}

			changed |= ImGui::DragFloat3("Offset", &child->vOffset.x, .01f);
			changed |= ImGui::DragFloat("Yaw", &child->fYawDegrees, .5f);
			changed |= ImGui::DragFloat("Pitch", &child->fPitchDegrees, .5f);
			changed |= ImGui::DragFloat("Roll", &child->fRollDegrees, .5f);
			changed |= ImGui::DragFloat3("Scale", &child->vScale.x, .01f, .001f, 1000.f);

			if (changed)
			{
				child->LocalTransform.vTranslation = child->vOffset;
				child->LocalTransform.vRotation = {child->fPitchDegrees, child->fYawDegrees, child->fRollDegrees};
				child->LocalTransform.vScale = child->vScale;
				m_Edit.Touch();
			}
		}
	}

	array<unsigned char, sizeof(CEffectV2Object::PARAMS)> before{};
	std::memcpy(before.data(), &document->Desc.Params, before.size());
	m_Editor.Render_DraftDetail(*document);

	if (std::memcmp(before.data(), &document->Desc.Params, before.size()) != 0)
	{
		m_Edit.Touch();
	}
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
// 현재 도구 창에 “Effect Resources”, “World Object Resource” 항목을 구성해 표시한다.
void CEffectAuthoringV2Pane::Render_ResourceContents()
{
	if (!ImGui::BeginTabBar("##V2EffectResourceSlots"))
	{
		return;
	}

	// 판단 1. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
	if (ImGui::BeginTabItem("Effect Resources"))
	{
		if (auto* document = m_Edit.Selected_Document())
		{
			const auto mesh = document->Desc.strMeshAssetId;
			const auto textures = document->Desc.TextureAssetIds;

			m_Editor.Begin_CompositionFrame();
			m_Editor.Render_CompositionResources(*document);

			if (mesh != document->Desc.strMeshAssetId || textures != document->Desc.TextureAssetIds)
			{
				m_Edit.Touch();
			}
		}
		else
		{
			ImGui::TextWrapped("Select a Current Effect element to assign resource slots.");
		}

		ImGui::EndTabItem();
	}

	if (ImGui::BeginTabItem("World Object Resource"))
	{
		Render_WorldObjects();
		ImGui::EndTabItem();
	}

	ImGui::EndTabBar();
}

// staged의 내용을 outSnapshot로 이동해 보관한다.
bool CEffectAuthoringV2Pane::Snapshot(
	EFFECT_RESOURCE_KEY& outKey, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& outSnapshot, string& error) const
{
	if (m_Edit.Empty())
	{
		error = "Create or open an Effect first.";
		return false;
	}

	vector<EFFECT_V2_DOCUMENT> documents;
	set<string> seen;

	// 판단 1. documents에 넣을 값은 m_Edit.Group().Children의 각 항목에서 가져온다.
	for (const auto& child : m_Edit.Group().Children)
	{
		// 판단 1-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!seen.insert(child.strEffectId).second)
		{
			continue;
		}

		const auto found = m_Edit.Leaves().find(child.strEffectId);

		if (found == m_Edit.Leaves().end())
		{
			error = "Missing selected Effect draft: " + child.strEffectId;
			return false;
		}

		documents.push_back(found->second.document);
	}

	vector<EFFECT_V2_GROUP> groups;

	if (m_Edit.Resource_Kind() == EFFECT_V2_RESOURCE_KIND::GROUP)
	{
		groups.push_back(m_Edit.Group());
	}

	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> staged;

	if (!CEffectV2Catalog::Get().Create_ResourceSnapshot(documents, groups, staged, error))
	{
		return false;
	}

	outSnapshot = std::move(staged);
	outKey = Current_Key();

	return true;
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
// m_SavedKey 값을 인자 outKey에 기록한다.
bool CEffectAuthoringV2Pane::Consume_Saved(EFFECT_RESOURCE_KEY& outKey, string& outName)
{
	if (!m_HasSaved)
	{
		return false;
	}

	outKey = m_SavedKey;
	outName = m_SavedName;
	m_HasSaved = false;

	return true;
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
// m_PlayKey 값을 인자 outKey에 기록한다.
bool CEffectAuthoringV2Pane::Consume_Play(EFFECT_RESOURCE_KEY& outKey, string& outChildId)
{
	if (!m_HasPlay)
	{
		return false;
	}

	outKey = m_PlayKey;
	outChildId = m_PlayChildId;
	m_HasPlay = false;

	return true;
}

// 대표 호출 위치 · CEffectAuthoringV2Pane::Snapshot
// 편집 대상이 없으면 빈 키를 반환한다. 현재 대상이 V2 단일 이펙트인지 그룹인지에 맞춰 소유 종류와 리소스 ID를 조합한다.
EFFECT_RESOURCE_KEY CEffectAuthoringV2Pane::Current_Key() const
{
	if (m_Edit.Empty())
	{
		return {};
	}

	return {
		m_Edit.Resource_Kind() == EFFECT_V2_RESOURCE_KIND::LEAF ? OWNER::V2_LEAF : OWNER::V2_GROUP,
		m_Edit.Resource_Id()};
}

// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
// std::ceil(end) 값을 1.0~600000.0 범위로 제한해 계산한다.
uint32_t CEffectAuthoringV2Pane::DurationMs() const
{
	if (m_Edit.Empty())
	{
		return 3000u;
	}

	const bool native = m_Edit.Resource_Kind() == EFFECT_V2_RESOURCE_KIND::LEAF;

	if (!native && m_Edit.Group().iDurationMs)
	{
		return m_Edit.Group().iDurationMs;
	}

	double end = 0.0;

	for (const auto& child : m_Edit.Group().Children)
	{
		const auto found = m_Edit.Leaves().find(child.strEffectId);

		if (found == m_Edit.Leaves().end())
		{
			continue;
		}

		const auto& document = found->second.document;
		const auto& params = document.Desc.Params;
		const double rate = (std::max)(.001, double(params.fPlayRate));
		const double emission = !native && child.iDurationMs ? child.iDurationMs
								: params.fLifetime > 0.f     ? std::ceil(double(params.fLifetime) * 1000.0 / rate)
															 : 3000.0;
		double tail = 0.0;

		// 판단 1. 방출이 끝나도 이미 생긴 입자와 트레일 점은 수명 동안 화면에 남는다. 단일 문서 또는 비활성화 방식의 자식은 이 잔여 시간을 배속에 맞춰 미리보기 종료 시각에 더한다.
		if (native || child.eStop == EFFECT_V2_CHILD_STOP::DEACTIVATE)
		{
			if (document.eType == EFFECT_V2_TYPE::PARTICLE)
			{
				tail = params.Particle.vLifetime.y * 1000.0 / rate;
			}

			if (document.eType == EFFECT_V2_TYPE::TRAIL)
			{
				tail = params.Trail.fPointLifetime * 1000.0 / rate;
			}
		}

		const double childEnd = (native ? 0.0 : double(child.iStartMs)) + emission + std::ceil(tail);

		if (std::isfinite(childEnd))
		{
			end = (std::max)(end, childEnd);
		}
	}

	return static_cast<uint32_t>((std::clamp)(std::ceil(end), 1.0, 600000.0));
}

// 호출 위치 · CEffectAuthoringV2Pane::Render_WorldObjects
// true 값을 m_WorldLoaded에 기록한다. Read_EffectCompositionWorldResources에 "LV_LUT_MIDNIGHTC_ED", m_WorldObjects, m_WorldRevision를 인자로 전달한다.
void CEffectAuthoringV2Pane::Refresh_WorldObjects()
{
	m_WorldLoaded = true;
	Read_EffectCompositionWorldResources("LV_LUT_MIDNIGHTC_ED", m_WorldObjects, m_WorldRevision, m_WorldStatus);
}

// 호출 위치 · CEffectAuthoringV2Pane::Render_ResourceContents
// 화면의 “Reload saved World Objects” 항목의 입력 분기에서 Refresh_WorldObjects를 호출해 편집 명령을 적용한다.
void CEffectAuthoringV2Pane::Render_WorldObjects()
{
	if (!m_WorldLoaded)
	{
		Refresh_WorldObjects();
	}

	// 판단 1. ‘Reload saved World Objects’에 선택 입력이 들어온 프레임에만 Refresh_WorldObjects을 호출한다.
	if (ImGui::Button("Reload saved World Objects"))
	{
		Refresh_WorldObjects();
	}

	if (!m_WorldStatus.empty())
	{
		ImGui::TextWrapped("%s", m_WorldStatus.c_str());
	}

	for (const auto& entry : m_WorldObjects)
	{
		const auto& object = entry.resource;
		ImGui::PushID(object.objectId.c_str());

		const bool open = ImGui::TreeNodeEx(
			"##WorldObject",
			ImGuiTreeNodeFlags_OpenOnArrow,
			"%s",
			Label(object.displayName, object.objectId));

		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
		{
			auto* document = m_Edit.Selected_Document();

			if (!document)
			{
				m_Status = "Select a Current Effect element first.";
			}
			else if (document->eType != EFFECT_V2_TYPE::MESH && document->eType != EFFECT_V2_TYPE::PARTICLE)
			{
				m_Status = "Select Mesh or Particle before binding a World Object mesh.";
			}
			else if (!entry.error.empty())
			{
				m_Status = entry.error;
			}
			else if (object.modelAssetId.empty())
			{
				m_Status = "This World Object is a sequence alias without a mesh.";
			}
			else
			{
				document->Desc.strMeshAssetId = object.modelAssetId;
				document->Desc.TextureAssetIds[0] = object.diffuseTextureAssetId;
				document->Desc.Params.fMeshPreScale = object.modelPreScale;
				document->Desc.Params.Scale.vStart = document->Desc.Params.Scale.vEnd = object.scale;
				m_Edit.Touch();
				m_Status = "Bound saved World Object mesh, Base texture and scale to this Effect draft.";
			}
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s\n%s", object.modelAssetId.c_str(), entry.error.c_str());
		}

		if (open)
		{
			for (const auto& motion : entry.motions)
			{
				ImGui::PushID(motion.instanceId.c_str());

				if (ImGui::Selectable(Label(motion.displayName, motion.instanceId)))
				{
					auto* document = m_Edit.Selected_Document();
					auto* child = m_Edit.Selected_Child();

					if (!document || !child)
					{
						m_Status = "Select a Current Effect element before importing Motion.";
					}
					else if (m_Edit.Resource_Kind() == EFFECT_V2_RESOURCE_KIND::LEAF)
					{
						m_Status = "Use Create Group from this Effect first to retain the Motion's child timing.";
					}
					else
					{
						auto stagedDocument = *document;
						auto stagedChild = *child;
						uint32_t duration = 0u;

						if (Apply_WorldMotionToEffect(entry, motion, stagedDocument, stagedChild, m_Status) &&
							Extend_GroupToChild(stagedDocument, stagedChild, duration, m_Status))
						{
							*document = std::move(stagedDocument);
							*child = std::move(stagedChild);
							m_Edit.Group().iDurationMs = duration;
							m_Edit.Touch();
						}
					}
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"%u ms | %.2fx | %zu clips\n%s",
						motion.durationMs,
						motion.playbackSpeed,
						motion.animationTracks.size(),
						motion.error.c_str());
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}
}

// 호출 위치 · CEffectAuthoringV2Pane::Render_WorldObjects
// 해당 검증에서 처리를 중단할 때 error에 “Motion and remaining lifetime exceed ten minutes; the Effect draft was preserved.”를 기록하고 해당 요청을 종료한다.
bool CEffectAuthoringV2Pane::Extend_GroupToChild(
	const EFFECT_V2_DOCUMENT& document, const EFFECT_V2_GROUP_CHILD& child, uint32_t& outDuration, string& error) const
{
	const auto& params = document.Desc.Params;
	const double rate = (std::max)(.001, double(params.fPlayRate));
	const double tail = document.eType == EFFECT_V2_TYPE::PARTICLE ? params.Particle.vLifetime.y / rate
						: document.eType == EFFECT_V2_TYPE::TRAIL  ? params.Trail.fPointLifetime / rate
																   : 0.0;
	const double end = double(child.iStartMs) + child.iDurationMs + std::ceil(tail * 1000.0);

	// 판단 1. end가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(end) || end > 600000.0)
	{
		error = "Motion and remaining lifetime exceed ten minutes; the Effect draft was preserved.";
		return false;
	}

	outDuration = (std::max)(m_Edit.Group().iDurationMs, static_cast<uint32_t>((std::max)(0.0, end)));

	return true;
}

// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
// 입력 name와 type를 m_Edit.Create에 전달한다.
bool CEffectAuthoringV2Pane::Create(const string& name, EFFECT_V2_TYPE type, OWNER owner)
{
	// 판단 1. 현재 이펙트 초안이 수정됐다면 새 문서를 만들기 전에 저장하거나 되돌려야 한다. 기존 초안을 빈 문서로 조용히 교체하지 않는다.
	if (m_Edit.Dirty())
	{
		m_Status = "Save or Revert the current Effect before creating another.";
		return false;
	}

	if (name.empty() || !CEffectV2Document::Is_ValidDisplayName(name) || type < EFFECT_V2_TYPE::MESH ||
		type >= EFFECT_V2_TYPE::END || (owner != OWNER::V2_LEAF && owner != OWNER::V2_GROUP))
	{
		m_Status = "Choose a valid Effect name and V2 type.";
		return false;
	}

	m_Edit.Create(name, type, owner == OWNER::V2_LEAF ? EFFECT_V2_RESOURCE_KIND::LEAF : EFFECT_V2_RESOURCE_KIND::GROUP);
	m_AddType = static_cast<int>(type);
	m_Status = "Created an unsaved Effect. Bind resources and tune its details.";

	return true;
}
NS_END
