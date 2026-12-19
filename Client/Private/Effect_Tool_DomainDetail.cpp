#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Effect_ParticleDomainAuthoring.h"
#include "Effect_MaterialDomainAuthoring.h"
#include "Effect_ManualParticleAuthoring.h"

NS_BEGIN(Client)

// UI는 표시용 값 사본만 수정한다. 실제 단위 변환·모듈 합성·실패 보존은
// DomainAuthoring API가 맡으므로 이 파일에서 raw module/LUT를 조립하지 않는다.
// 대표 호출 위치 · CEffect_Tool::Has_Range
array<float, 4u> CEffect_Tool::Components(const float4_t& Value)
{
	return {Value.x, Value.y, Value.z, Value.w};
}

// 호출 위치 · CEffect_Tool::Edit_ParticleControl
// 표시 대상 성분들의 최솟값·최댓값을 비교해 실제 편집할 범위 차이가 있는지 검사한다.
bool CEffect_Tool::Has_Range(const float4_t& Minimum, const float4_t& Maximum, uint32_t Count)
{
	const auto Low = Components(Minimum);
	const auto High = Components(Maximum);

	for (uint32_t i = 0u; i < Count; ++i)
	{
		if (Low[i] != High[i])
		{
			return true;
		}
	}

	return false;
}

// 대표 호출 위치 · CEffect_Tool::Edit_ParticleValue
// pLabel 편집 컨트롤을 Minimum에 연결한다.
bool CEffect_Tool::Edit_Value(
	const char* pLabel, float4_t& Value, uint32_t Count, float Step, float Minimum, float Maximum, bool Integer)
{
	auto Values = Components(Value);
	const bool Changed = ImGui::DragScalarN(
		pLabel,
		ImGuiDataType_Float,
		Values.data(),
		static_cast<int>(Count),
		Step,
		&Minimum,
		&Maximum,
		Integer ? "%.0f" : "%.4g",
		ImGuiSliderFlags_AlwaysClamp);

	// 판단 1. 위젯 값이 바뀐 때만 대상 필드에 반영한다. 정수 속성의 반올림과 실제 성분 수를 지켜 다른 채널을 덮지 않는다.
	if (Changed)
	{
		if (Integer)
		{
			for (uint32_t i = 0u; i < Count; ++i)
			{
				Values[i] = std::round(Values[i]);
			}
		}

		Value = {Values[0], Values[1], Values[2], Values[3]};
	}

	return Changed;
}

// 대표 호출 위치 · CEffect_Tool::Edit_ParticleValue
bool CEffect_Tool::Edit_Color(const char* pLabel, float4_t& Value, float Minimum, float Maximum)
{
	array<float, 3u> RGB = {Value.x, Value.y, Value.z};
	const bool Changed = ImGui::ColorEdit3(pLabel, RGB.data(), ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);

	if (Changed)
	{
		// 색 견본과 float 입력은 같은 선형 HDR 값이다. 명시적으로 편집한
		// RGB만 이 항목의 계약 범위로 제한하고 보이지 않는 alpha는 유지한다.
		Value.x = std::clamp(RGB[0], Minimum, Maximum);
		Value.y = std::clamp(RGB[1], Minimum, Maximum);
		Value.z = std::clamp(RGB[2], Minimum, Maximum);
	}

	return Changed;
}

// 호출 위치 · CEffect_Tool::Edit_ParticleControl
// pLabel, Value, Control.iComponentCount를 Edit_Value에 넘긴다.
bool CEffect_Tool::Edit_ParticleValue(
	const char* pLabel, float4_t& Value, const EFFECT_PARTICLE_DOMAIN_CONTROL& Control)
{
	if (Control.eField == EFFECT_PARTICLE_DOMAIN_FIELD::INITIAL_COLOR)
	{
		return Edit_Color(pLabel, Value, Control.fMinimumAllowed, Control.fMaximumAllowed);
	}

	return Edit_Value(
		pLabel,
		Value,
		Control.iComponentCount,
		Control.bInteger ? 1.f : 0.01f,
		Control.fMinimumAllowed,
		Control.fMaximumAllowed,
		Control.bInteger);
}

// 대표 호출 위치 · CEffect_Tool::Render_MaterialDomainDetail
// 도움말 문자열이 있고 해당 컨트롤 위에 포인터가 있을 때만 설명을 띄운다.
void CEffect_Tool::Help_Text(const char* pText)
{
	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (pText && *pText && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", pText);
	}
}

// 호출 위치 · CEffect_Tool::Render_ParticleDomainDetail
// Field의 EFFECT_PARTICLE_DOMAIN_FIELD::MAX_PARTICLES 분기는 "Emission"로 대응한다. 별도 분기가 없는 값은 "Particle Surface"를 반환한다.
const char* CEffect_Tool::Particle_Group(EFFECT_PARTICLE_DOMAIN_FIELD Field)
{
	switch (Field)
	{
	case EFFECT_PARTICLE_DOMAIN_FIELD::EMISSION_RATE:
	case EFFECT_PARTICLE_DOMAIN_FIELD::DISTANCE_SPACING:
	case EFFECT_PARTICLE_DOMAIN_FIELD::MAX_PARTICLES:
		return "Emission";
	case EFFECT_PARTICLE_DOMAIN_FIELD::LIFETIME:
	case EFFECT_PARTICLE_DOMAIN_FIELD::START_SIZE:
	case EFFECT_PARTICLE_DOMAIN_FIELD::INITIAL_COLOR:
	case EFFECT_PARTICLE_DOMAIN_FIELD::INITIAL_OPACITY:
	case EFFECT_PARTICLE_DOMAIN_FIELD::SPAWN_OFFSET:
	case EFFECT_PARTICLE_DOMAIN_FIELD::SPAWN_RADIUS:
	case EFFECT_PARTICLE_DOMAIN_FIELD::INITIAL_VELOCITY:
		return "Birth and Motion";
	case EFFECT_PARTICLE_DOMAIN_FIELD::SIZE_OVER_LIFE:
	case EFFECT_PARTICLE_DOMAIN_FIELD::ALPHA_OVER_LIFE:
	case EFFECT_PARTICLE_DOMAIN_FIELD::SIZE_OVER_TIME:
		return "Size and Opacity";
	case EFFECT_PARTICLE_DOMAIN_FIELD::RIBBON_MAX_POINTS:
	case EFFECT_PARTICLE_DOMAIN_FIELD::RIBBON_TILING_DISTANCE:
	case EFFECT_PARTICLE_DOMAIN_FIELD::RIBBON_TESSELLATION_DISTANCE:
		return "Ribbon Geometry";
	default:
		return "Particle Surface";
	}
}

// 호출 위치 · CEffect_Tool::Draw_Curve
// Control.eField 값이 EFFECT_PARTICLE_DOMAIN_FIELD::SIZE_OVER_TIME와 같은 경우 "Particle age (s)"를 반환한다.
const char* CEffect_Tool::Curve_TimeLabel(const EFFECT_PARTICLE_DOMAIN_CONTROL& Control)
{
	if (Control.bNormalizedLife)
	{
		return "Particle lifetime (0 to 1)";
	}

	if (Control.eField == EFFECT_PARTICLE_DOMAIN_FIELD::SIZE_OVER_TIME)
	{
		return "Particle age (s)";
	}

	return "Emitter time (s)";
}

auto CEffect_Tool::Get_CurvePoint(
	float& Minimum,
	float& Maximum,
	const float& EndTime,
	const ImVec2& Size,
	const ImVec2& Start,
	float Time,
	float Amount)
{
	return ImVec2(
		Start.x + 5.f + (Size.x - 10.f) * Time / EndTime,
		Start.y + Size.y - 5.f - (Size.y - 10.f) * (Amount - Minimum) / (Maximum - Minimum));
}

// 실제 key의 시간·값을 선형 구간으로 표시한다. X는 선택한 시간 단위,
// Y는 표시 단위의 min/max이며 GPU LUT index와는 관계가 없다.
// 호출 위치 · CEffect_Tool::Edit_ParticleControl
void CEffect_Tool::Draw_Curve(
	const EFFECT_PARTICLE_DOMAIN_CONTROL& Control, const EFFECT_PARTICLE_DOMAIN_VALUE& Value, bool Range)
{
	// 판단 1. 서로 다른 두 키가 있어야 변화 구간을 그릴 수 있다. 시간축은 수명 비율을 쓰는 곡선이면 0~1로, 초 단위면 마지막 키까지 잡는다.
	if (Value.Keys.size() < 2u)
	{
		return;
	}

	float Minimum = 0.f;
	float Maximum = 0.f;
	bool First = true;

	for (const auto& Key : Value.Keys)
	{
		const auto Low = Components(Key.vMinimum);
		const auto High = Components(Key.vMaximum);

		for (uint32_t i = 0u; i < Control.iComponentCount; ++i)
		{
			const float A = Low[i];
			const float B = Range ? High[i] : A;
			Minimum = First ? A : (std::min)(Minimum, A);
			Maximum = First ? B : (std::max)(Maximum, B);
			First = false;
		}
	}

	const float Margin = (std::max)(0.05f, (Maximum - Minimum) * 0.08f);
	Minimum -= Margin;
	Maximum += Margin;

	const float EndTime = Control.bNormalizedLife ? 1.f : (std::max)(1.f, Value.Keys.back().fTime);
	const ImVec2 Size((std::max)(160.f, ImGui::GetContentRegionAvail().x), 92.f);
	const ImVec2 Start = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##curve", Size);
	ImDrawList* Draw = ImGui::GetWindowDrawList();
	Draw->PushClipRect(Start, ImVec2(Start.x + Size.x, Start.y + Size.y), true);
	Draw->AddRectFilled(Start, ImVec2(Start.x + Size.x, Start.y + Size.y), IM_COL32(23, 28, 35, 255), 3.f);

	for (int i = 1; i < 4; ++i)
	{
		const float Y = Start.y + Size.y * static_cast<float>(i) / 4.f;
		Draw->AddLine(ImVec2(Start.x, Y), ImVec2(Start.x + Size.x, Y), IM_COL32(55, 65, 78, 180));
	}

	constexpr array<ImU32, 4u> Colors = {
		IM_COL32(92, 196, 255, 255),
		IM_COL32(111, 223, 150, 255),
		IM_COL32(255, 185, 91, 255),
		IM_COL32(213, 143, 255, 255)};

	for (uint32_t Component = 0u; Component < Control.iComponentCount; ++Component)
	{
		for (size_t i = 0u; i < Value.Keys.size(); ++i)
		{
			const auto& Key = Value.Keys[i];
			const ImVec2 Low =
				Get_CurvePoint(Minimum, Maximum, EndTime, Size, Start, Key.fTime, Components(Key.vMinimum)[Component]);

			Draw->AddCircleFilled(Low, 2.5f, Colors[Component]);

			if (i > 0u)
			{
				const auto& Previous = Value.Keys[i - 1u];
				Draw->AddLine(
					Get_CurvePoint(
						Minimum,
						Maximum,
						EndTime,
						Size,
						Start,
						Previous.fTime,
						Components(Previous.vMinimum)[Component]),
					Low,
					Colors[Component],
					1.7f);

				if (Range)
				{
					Draw->AddLine(
						Get_CurvePoint(
							Minimum,
							Maximum,
							EndTime,
							Size,
							Start,
							Previous.fTime,
							Components(Previous.vMaximum)[Component]),
						Get_CurvePoint(
							Minimum,
							Maximum,
							EndTime,
							Size,
							Start,
							Key.fTime,
							Components(Key.vMaximum)[Component]),
						(Colors[Component] & 0x00ffffffu) | 0x90000000u,
						1.f);
				}
			}
		}
	}

	Draw->AddRect(Start, ImVec2(Start.x + Size.x, Start.y + Size.y), IM_COL32(74, 88, 105, 255), 3.f);
	Draw->PopClipRect();
	ImGui::TextDisabled(
		"%s | %.3g to %.3g %s",
		Curve_TimeLabel(Control),
		Minimum + Margin,
		Maximum - Margin,
		Control.pUnit);

	if (Control.iComponentCount > 1u)
	{
		ImGui::TextDisabled("Components: blue X / green Y / orange Z");
	}
}

auto CEffect_Tool::Interpolate_CurveMidpoint(const float4_t& Left, const float4_t& Right)
{
	return float4_t{
		(Left.x + Right.x) * .5f,
		(Left.y + Right.y) * .5f,
		(Left.z + Right.z) * .5f,
		(Left.w + Right.w) * .5f};
}

// 새 점은 가장 넓은 구간의 중간을 선형 보간해 삽입한다. 점 추가만으로
// 기존 곡선 모양을 바꾸지 않으며 소비자가 허용한 시간 범위 안에 남는다.
// 호출 위치 · CEffect_Tool::Edit_ParticleControl
void CEffect_Tool::Insert_CurveKey(EFFECT_PARTICLE_DOMAIN_VALUE& Value)
{
	size_t Gap = 1u;

	for (size_t i = 2u; i < Value.Keys.size(); ++i)
	{
		if (Value.Keys[i].fTime - Value.Keys[i - 1u].fTime > Value.Keys[Gap].fTime - Value.Keys[Gap - 1u].fTime)
		{
			Gap = i;
		}
	}

	const auto& A = Value.Keys[Gap - 1u];
	const auto& B = Value.Keys[Gap];

	EFFECT_PARTICLE_DOMAIN_KEY Key;
	Key.fTime = (A.fTime + B.fTime) * .5f;
	Key.vMinimum = Interpolate_CurveMidpoint(A.vMinimum, B.vMinimum);
	Key.vMaximum = Interpolate_CurveMidpoint(A.vMaximum, B.vMaximum);
	Value.Keys.insert(Value.Keys.begin() + static_cast<ptrdiff_t>(Gap), Key);
}

// 호출 위치 · CEffect_Tool::Render_ParticleDomainDetail
bool CEffect_Tool::Edit_ParticleControl(
	const EFFECT_PARTICLE_DOMAIN_CONTROL& Control, EFFECT_PARTICLE_DOMAIN_VALUE& Value)
{
	bool Changed = false;
	bool Range = Has_Range(Value.vMinimum, Value.vMaximum, Control.iComponentCount);

	for (const auto& Key : Value.Keys)
	{
		Range |= Has_Range(Key.vMinimum, Key.vMaximum, Control.iComponentCount);
	}

	ImGuiStorage* Storage = ImGui::GetStateStorage();
	const ImGuiID RangeId = ImGui::GetID("range-input");
	const ImGuiID ModeId = ImGui::GetID("input-mode");
	// 동일 min/max인 범위도 사용자가 먼저 Range를 고른 뒤 편집할 수 있게
	// 화면 선택만 보관한다. 저장 값과 곡선은 항상 Domain 값이 정본이다.
	Range = Control.bAllowRange && (Range || Storage->GetBool(RangeId, false));
	int Mode = !Value.Keys.empty() || (Control.bAllowCurve && Storage->GetInt(ModeId, -1) == 2) ? 2 : Range ? 1 : 0;

	// 판단 1. 일정한 두 key는 decoder가 Constant로 축약할 수 있다. Curve를 고른
	// 사용자가 다음 프레임에 두 번째 값을 편집할 수 있도록 동등한 표시용
	// 끝점을 유지하며, 실제 편집 전에는 원본 저장 데이터에 다시 쓰지 않는다.
	if (Mode == 2 && Value.Keys.empty())
	{
		Value.Keys.push_back({0.f, Value.vMinimum, Value.vMaximum});
		Value.Keys.push_back({1.f, Value.vMinimum, Value.vMaximum});
	}

	if (Control.bAllowRange || Control.bAllowCurve)
	{
		constexpr const char* Modes[] = {"Constant", "Random Range", "Curve"};

		// 판단 2. ‘Input’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Input", Modes[Mode]))
		{
			for (int Next = 0; Next < 3; ++Next)
			{
				if ((Next == 1 && !Control.bAllowRange) || (Next == 2 && !Control.bAllowCurve))
				{
					continue;
				}

				if (ImGui::Selectable(Modes[Next], Next == Mode) && Next != Mode)
				{
					// 판단 2-1. Value.Keys에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
					if (!Value.Keys.empty())
					{
						Value.vMinimum = Value.Keys.front().vMinimum;
						Value.vMaximum = Value.Keys.front().vMaximum;
					}

					Value.Keys.clear();

					if (Next == 0)
					{
						Value.vMaximum = Value.vMinimum;
					}

					if (Next == 2)
					{
						Value.Keys.push_back({0.f, Value.vMinimum, Value.vMaximum});
						Value.Keys.push_back({1.f, Value.vMinimum, Value.vMaximum});
					}

					Range = Next == 1 || (Next == 2 && Range);
					Storage->SetBool(RangeId, Range);
					Storage->SetInt(ModeId, Next);
					Mode = Next;
					Changed = true;
				}
			}

			ImGui::EndCombo();
		}
	}

	if (Mode != 2)
	{
		Changed |= Edit_ParticleValue(Range ? "Minimum" : "Value", Value.vMinimum, Control);

		if (Range)
		{
			Changed |= Edit_ParticleValue("Maximum", Value.vMaximum, Control);
		}
		else
		{
			Value.vMaximum = Value.vMinimum;
		}

		return Changed;
	}

	if (Control.bAllowRange && ImGui::Checkbox("Random range at each key", &Range))
	{
		Storage->SetBool(RangeId, Range);

		if (!Range)
		{
			for (auto& Key : Value.Keys)
			{
				Key.vMaximum = Key.vMinimum;
			}
		}

		Changed = true;
	}

	Draw_Curve(Control, Value, Range);
	ImGui::BeginDisabled(Value.Keys.size() >= 128u);

	if (ImGui::SmallButton("Add Point"))
	{
		Insert_CurveKey(Value);
		Changed = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("Linear interpolation; times must increase.");
	size_t Remove = Value.Keys.size();

	for (size_t i = 0u; i < Value.Keys.size(); ++i)
	{
		auto& Key = Value.Keys[i];
		ImGui::PushID(static_cast<int>(i));
		ImGui::Separator();
		ImGui::TextDisabled("Point %zu", i + 1u);
		ImGui::SameLine();
		ImGui::BeginDisabled(Value.Keys.size() <= 2u);

		if (ImGui::SmallButton("Remove"))
		{
			Remove = i;
		}

		ImGui::EndDisabled();
		Changed |= ImGui::DragFloat(
			Control.bNormalizedLife ? "Life (0 to 1)" : "Time (s)",
			&Key.fTime,
			0.01f,
			0.f,
			Control.bNormalizedLife ? 1.f : 120.f,
			"%.4g",
			ImGuiSliderFlags_AlwaysClamp);
		Changed |= Edit_ParticleValue(Range ? "Minimum" : "Value", Key.vMinimum, Control);

		if (Range)
		{
			Changed |= Edit_ParticleValue("Maximum", Key.vMaximum, Control);
		}
		else
		{
			Key.vMaximum = Key.vMinimum;
		}

		ImGui::PopID();
	}

	if (Remove < Value.Keys.size())
	{
		Value.Keys.erase(Value.Keys.begin() + static_cast<ptrdiff_t>(Remove));
		Changed = true;
	}

	return Changed;
}

// 호출 위치 · CEffect_Tool::Render_MaterialDomainDetail
// Domain의 EFFECT_MATERIAL_AUTHORING_DOMAIN::STANDARD 분기는 "Standard"로 대응한다. 별도 분기가 없는 값은 "Existing Surface"를 반환한다.
const char* CEffect_Tool::Surface_Label(EFFECT_MATERIAL_AUTHORING_DOMAIN Domain)
{
	switch (Domain)
	{
	case EFFECT_MATERIAL_AUTHORING_DOMAIN::STANDARD:
		return "Standard";
	case EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED:
		return "Flow + Mask";
	case EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT:
		return "Channel Split";
	default:
		return "Existing Surface";
	}
}

// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
void CEffect_Tool::Render_ParticleDomainDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	const auto Controls = Get_ParticleDomainControls(Element);

	if (Controls.empty() || !ImGui::CollapsingHeader("Particle Controls"))
	{
		return;
	}

	ImGui::PushID(Element.strElementId.c_str());
	constexpr array<const char*, 5u> Groups =
		{"Emission", "Birth and Motion", "Size and Opacity", "Ribbon Geometry", "Particle Surface"};

	for (const char* Group : Groups)
	{
		bool HasControls = false;

		for (const auto& Control : Controls)
		{
			if (string_view(Particle_Group(Control.eField)) == Group)
			{
				HasControls = true;
				break;
			}
		}

		if (!HasControls || !ImGui::TreeNode(Group))
		{
			continue;
		}

		if (string_view(Group) == "Ribbon Geometry" && Is_ManualParticleElement(Element) &&
			Element.eKind == EFFECT_ELEMENT_KIND::TRAIL)
		{
			// 기존 portable ribbon playback이 사용하는 공간 선택이다. 별도 시뮬레이터나
			// 원본 좌표 변환을 만들지 않고 저장 가능한 Detail 필드만 편집한다.
			int Space = Element.Detail.Particle.bLocalSpace ? 0 : 1;

			// 판단 1. ‘Ribbon Space’의 값이 실제로 바뀐 경우에만 Element.Detail.Particle.bLocalSpace에 Space == 0 값을 저장한다.
			if (ImGui::Combo("Ribbon Space", &Space, "Emitter Local\0World\0"))
			{
				Element.Detail.Particle.bLocalSpace = Space == 0;
				bChanged = true;
			}

			Help_Text(
				"Emitter Local follows the emitter transform. World preserves each point's birth transform while the emitter moves.");
		}

		for (const auto& Control : Controls)
		{
			if (string_view(Particle_Group(Control.eField)) != Group)
			{
				continue;
			}

			ImGui::PushID(static_cast<int>(Control.eField));
			ImGui::SeparatorText(Control.pLabel);
			Help_Text(Control.pDescription);
			ImGui::TextDisabled("%s", Control.pUnit);

			auto Value = Control.Value;
			ImGui::BeginDisabled(!Control.bEditable);

			const bool Edited = Edit_ParticleControl(Control, Value);
			ImGui::EndDisabled();

			if (!Control.bEditable)
			{
				ImGui::TextWrapped("%s", Control.strReadOnlyReason.c_str());
			}

			if (Edited && Control.bEditable)
			{
				string Error;

				if (Try_SetParticleDomainValue(Element, Control.eField, Value, Error))
				{
					bChanged = true;
				}
				else
				{
					m_EffectDetail.strStatus = Error;
				}
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AuthoringMaterialParameters
bool_t CEffect_Tool::Render_MaterialDomainDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	auto Domain = Get_EffectMaterialAuthoringDomain(Element);
	const bool Manual = Is_ManualParticleElement(Element);

	if (Domain == EFFECT_MATERIAL_AUTHORING_DOMAIN::END)
	{
		return false;
	}

	if (Manual)
	{
		// 판단 1. ‘Surface’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Surface", Surface_Label(Domain)))
		{
			for (const auto Next :
				 {EFFECT_MATERIAL_AUTHORING_DOMAIN::STANDARD,
				  EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED,
				  EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT})
			{
				auto Candidate = Element;
				string Error;
				const bool Allowed = Try_AssignEffectMaterialDomain(Next, Candidate, Error);
				ImGui::BeginDisabled(!Allowed);

				const bool Selected = ImGui::Selectable(Surface_Label(Next), Next == Domain);
				ImGui::EndDisabled();

				if (!Allowed)
				{
					Help_Text(Error.c_str());
				}

				if (Selected && Allowed && Next != Domain)
				{
					Element = std::move(Candidate);
					Domain = Next;
					bChanged = true;
					m_EffectDetail.strStatus = "Surface created. Bind its texture roles in Resources.";
				}
			}

			ImGui::EndCombo();
		}

		Help_Text(
			"Choose a surface on a blank element before binding textures. Existing resources and source materials are preserved.");
	}

	if (Domain == EFFECT_MATERIAL_AUTHORING_DOMAIN::STANDARD)
	{
		return false;
	}

	if (!ImGui::CollapsingHeader("Surface Controls"))
	{
		return true;
	}

	ImGui::PushID(Element.strElementId.c_str());

	const auto Controls = Get_EffectMaterialDomainControls(Domain);
	constexpr array<string_view, 5u> Groups = {"Flow", "Color", "Opacity", "Mask", "Distortion"};

	for (const auto Group : Groups)
	{
		const bool HasControls =
			ranges::find(Controls, Group, &EFFECT_MATERIAL_DOMAIN_CONTROL::strGroup) != Controls.end();

		if (!HasControls || !ImGui::TreeNode(Group.data()))
		{
			continue;
		}

		for (const auto& Control : Controls)
		{
			if (Control.strGroup != Group)
			{
				continue;
			}

			ImGui::PushID(Control.strId.data(), Control.strId.data() + Control.strId.size());
			float4_t Value{};
			string Error;

			if (Try_ReadEffectMaterialDomainValue(Element, Control.strId, Value, Error))
			{
				const string Label(Control.strLabel);
				const bool Edited = Control.iComponentCount == 3u && Control.strId.starts_with("color.")
										? Edit_Color(Label.c_str(), Value, Control.fMinimum, Control.fMaximum)
										: Edit_Value(
											  Label.c_str(),
											  Value,
											  Control.iComponentCount,
											  Control.fStep,
											  Control.fMinimum,
											  Control.fMaximum);
				const string Tooltip(Control.strTooltip);

				Help_Text(Tooltip.c_str());

				if (Edited)
				{
					if (Try_SetEffectMaterialDomainValue(Element, Control.strId, Value, Error))
					{
						bChanged = true;
					}
					else
					{
						m_EffectDetail.strStatus = Error;
					}
				}

				if (Is_EffectMaterialDomainValueModified(Element, Control.strId))
				{
					ImGui::SameLine();

					if (ImGui::SmallButton("Reset"))
					{
						if (Try_ResetEffectMaterialDomainValue(Element, Control.strId, Error))
						{
							bChanged = true;
						}
						else
						{
							m_EffectDetail.strStatus = Error;
						}
					}

					Help_Text(
						Manual ? "Restore this control's creation baseline."
							   : "Restore this control's source baseline.");
				}
			}
			else
			{
				ImGui::TextWrapped("%s", Error.c_str());
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	if (ImGui::TreeNode("Texture Sampling"))
	{
		// 판단 2. 이름·순서·출처·기존 sampling evidence는 그대로 둔다. 사용자가 명시적으로
		// 고른 색 공간/address만 바꾸며 후속 draft 검증과 자원 stage가 재바인딩을 맡는다.
		for (auto& Texture : Element.Material.SourceMaterial.Textures)
		{
			const auto Role = Get_EffectMaterialDomainTextureLabel(Element, Texture.strName);

			if (Role.empty())
			{
				continue;
			}

			ImGui::PushID(Texture.strName.c_str());

			const string Label(Role);

			if (ImGui::TreeNode(Label.c_str()))
			{
				int ColorSpace = static_cast<int>(Texture.eColorSpace);

				// 판단 2-1. ‘Color Space’의 값이 실제로 바뀐 경우에만 bChanged에 true 값을 저장한다.
				if (ImGui::Combo("Color Space", &ColorSpace, "Linear\0sRGB\0"))
				{
					Texture.eColorSpace = static_cast<EFFECT_TEXTURE_COLOR_SPACE>(ColorSpace);
					bChanged = true;
				}

				Help_Text(
					"sRGB decodes color to linear light. Data textures normally stay Linear; the current choice is preserved until edited.");
				int AddressU = static_cast<int>(Texture.eAddressU);
				int AddressV = static_cast<int>(Texture.eAddressV);

				if (ImGui::Combo("U Edge", &AddressU, "Repeat\0Clamp\0"))
				{
					Texture.eAddressU = static_cast<EFFECT_TEXTURE_ADDRESS_MODE>(AddressU);
					bChanged = true;
				}

				if (ImGui::Combo("V Edge", &AddressV, "Repeat\0Clamp\0"))
				{
					Texture.eAddressV = static_cast<EFFECT_TEXTURE_ADDRESS_MODE>(AddressV);
					bChanged = true;
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	ImGui::PopID();

	return true;
}

NS_END

NS_BEGIN(EffectToolDetail)

// ImGui::InputFloat2에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool InputFloat2(const char* Label, float2_t& Value)
{
	return ImGui::InputFloat2(Label, &Value.x, "%.3f");
}

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
// ImGui::InputFloat3에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool InputFloat3(const char* Label, float3_t& Value)
{
	return ImGui::InputFloat3(Label, &Value.x, "%.3f");
}

// ImGui::InputFloat4에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool InputFloat4(const char* Label, float4_t& Value)
{
	return ImGui::InputFloat4(Label, &Value.x, "%.3f");
}

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVDetail
// ImGui::DragFloat2에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool DragFloat2(
	const char* Label, float2_t& Value, const float Speed, const float Minimum, const float Maximum, const char* Format)
{
	return ImGui::DragFloat2(Label, &Value.x, Speed, Minimum, Maximum, Format, ImGuiSliderFlags_AlwaysClamp);
}

// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_KindDetail
// ImGui::DragFloat3에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool DragFloat3(
	const char* Label, float3_t& Value, const float Speed, const float Minimum, const float Maximum, const char* Format)
{
	return ImGui::DragFloat3(Label, &Value.x, Speed, Minimum, Maximum, Format, ImGuiSliderFlags_AlwaysClamp);
}

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
// ImGui::DragFloat4에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool DragFloat4(
	const char* Label, float4_t& Value, const float Speed, const float Minimum, const float Maximum, const char* Format)
{
	return ImGui::DragFloat4(Label, &Value.x, Speed, Minimum, Maximum, Format, ImGuiSliderFlags_AlwaysClamp);
}

NS_END
