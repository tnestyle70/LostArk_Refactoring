#include "RaidHUDPresenter.h"
#include "Client_StdDefines.h"
#include "CombatHUDViewModel.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"
#include "UILayoutRuntime.h"
#include "WorldHealthBarView.h"
#include "WorldPlayerNameplateView.h"
#include "imgui.h"
#include <locale>

static constexpr const char* HUD_BAR_POSITION_KEYS[] = {
	"mechanicHeadOffsetX",
	"mechanicHeadOffsetY",
	"allyOffsetX",
	"allyOffsetY",
	"enemyOffsetX",
	"enemyOffsetY",
	"koukuSaydonOffsetX",
	"koukuSaydonOffsetY",
	"koukuOffsetX",
	"koukuOffsetY",
	"valtanOffsetX",
	"valtanOffsetY"};
static constexpr const char* HUD_MECHANIC_SCALE_KEYS[] = {"mechanicWidthScale", "mechanicHeightScale"};
static constexpr const char* HUD_VALTAN_MECHANIC_KEYS[] = {
	"valtanStaggerHeadOffsetX",
	"valtanStaggerHeadOffsetY",
	"valtanStaggerWidthScale",
	"valtanStaggerHeightScale",
	"valtanArmorBreakOffsetX",
	"valtanArmorBreakOffsetY",
	"valtanArmorBreakWidthScale",
	"valtanArmorBreakHeightScale"};

// 보스 HP 표시가 발탄 본체·유령의 stable archetype ID를 같은 계열로 분류한다.
// 대표 호출 위치 · CRaidHUDPresenter::Update_MechanicBarAnchor (id에 boss.strArchetypeId 전달)
static bool Is_ValtanBossArchetype(const string& id)
{
	return id == "BOSS_VALTAN" || id == "BOSS_VALTAN_GHOST";
}

// HUD 위치 문서의 byte를 읽는다.
// 대표 호출 위치 · CRaidHUDPresenter::Save_HealthBarPositions
static bool Read_HudBarText(const std::filesystem::path& path, string& text)
{
	// 판단 1. 파일 열기 실패는 출력을 보존하지만 읽기 도중 실패는 출력 문자열을 바꿨을 수 있다.
	ifstream stream(path, std::ios::binary);

	if (!stream.is_open())
	{
		return false;
	}

	text.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());

	return !stream.bad();
}

// 로드·저장 검증이 schema와 각 숫자의 finite·범위를 확인해 지역 배열에 준비한다.
// 전부 성공한 뒤 세 출력 배열을 함께 바꾸므로 검증 실패는 이전 출력값을 보존한다.
// 대표 호출 위치 · CRaidHUDPresenter::Save_HealthBarPositions
static bool Read_HudBarPositions(
	const Client::DATA_JSON_VALUE& root,
	array<f32_t, 12>& offsets,
	array<f32_t, 2>& mechanicScale,
	array<f32_t, 8>& valtanTuning)
{
	const auto* schema = root.Find("schema");
	const auto* version = root.Find("formatVersion");

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!root.Is_Object() || !schema || !schema->Is_String() || schema->Get_String() != "lostark.kouku-hud-modes" ||
		!version || !version->Is_Number() || version->Get_Number() != 1.0)
	{
		return false;
	}

	// 기존 mechanicOffsetX/Y는 화면 기준 저장값이다. 새 머리 기준 offset은 0에서 시작해 이전 값을 다른 좌표계로 재해석하지 않는다.
	// 이전 저장 field는 문서에 보존하고 새 좌표계의 기본값만 별도로 준비한다.
	array<f32_t, 12> staged{};
	array<f32_t, 2> stagedScale{1.f / 3.f, 1.f};

	if (const auto* positions = root.Find("healthBarPositions"))
	{
		if (!positions->Is_Object())
		{
			return false;
		}

		for (size_t i = 0u; i < staged.size(); ++i)
		{
			if (const auto* value = positions->Find(HUD_BAR_POSITION_KEYS[i]))
			{
				// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
				if (!value->Is_Number() || !std::isfinite(value->Get_Number()) ||
					std::abs(value->Get_Number()) > 1280.0)
				{
					return false;
				}

				staged[i] = static_cast<f32_t>(value->Get_Number());
			}
		}

		// 판단 3. 보스별 field가 없는 이전 문서는 공통 적 X/Y를 초기값으로 물려받는다. 개별 저작값이 있으면 그대로 유지한다.
		for (size_t i = 6u; i < staged.size(); ++i)
		{
			if (!positions->Find(HUD_BAR_POSITION_KEYS[i]))
			{
				staged[i] = staged[4u + i % 2u];
			}
		}

		for (size_t i = 0u; i < stagedScale.size(); ++i)
		{
			if (const auto* value = positions->Find(HUD_MECHANIC_SCALE_KEYS[i]))
			{
				if (!value->Is_Number() || !std::isfinite(value->Get_Number()) || value->Get_Number() < 0.1 ||
					value->Get_Number() > 3.0)
				{
					return false;
				}

				stagedScale[i] = static_cast<f32_t>(value->Get_Number());
			}
		}
	}

	// 로드 때 기존 쿠크 튜닝을 초기값으로 한 번만 이어받고 이후 각 보스를 독립적으로 편집한다.
	array<f32_t, 8> stagedValtan{staged[0], staged[1], stagedScale[0], stagedScale[1], -24.f, -40.f, 1.f, 1.f};

	if (const auto* positions = root.Find("healthBarPositions"))
	{
		for (size_t i = 0u; i < stagedValtan.size(); ++i)
		{
			if (const auto* value = positions->Find(HUD_VALTAN_MECHANIC_KEYS[i]))
			{
				if (!value->Is_Number() || !std::isfinite(value->Get_Number()))
				{
					return false;
				}

				const double number = value->Get_Number();

				if (i % 4u < 2u ? std::abs(number) > 1280.0 : number < 0.1 || number > 3.0)
				{
					return false;
				}

				stagedValtan[i] = static_cast<f32_t>(number);
			}
		}
	}

	offsets = staged;
	mechanicScale = stagedScale;
	valtanTuning = stagedValtan;

	return true;
}

// HUD 저장이 기존 JSON의 모든 field를 재귀적으로 직렬화한다. 문자열은 Escape하고 숫자는 17자리 정밀도로 쓴다.
// 스트림 소유권과 최종 I/O 성공 확인은 호출자에게 있으며 여기서는 반환 상태를 제공하지 않는다.
// 호출 위치 · CRaidHUDPresenter::Save_HealthBarPositions
static void WriteHudBarJson(std::ostream& out, const Client::DATA_JSON_VALUE& value, const size_t depth = 0u)
{
	using Client::DATA_JSON_TYPE;

	switch (value.Get_Type())
	{
	case DATA_JSON_TYPE::NULL_VALUE:
		out << "null";
		break;
	case DATA_JSON_TYPE::BOOLEAN:
		out << (value.Get_Boolean() ? "true" : "false");
		break;
	case DATA_JSON_TYPE::NUMBER:
		out << std::setprecision(17) << value.Get_Number();
		break;
	case DATA_JSON_TYPE::STRING:
		out << '"' << Client::CDataJson::Escape(value.Get_String()) << '"';
		break;
	case DATA_JSON_TYPE::ARRAY:
		out << '[';
		for (size_t i = 0u; i < value.Get_Array().size(); ++i)
		{
			if (i)
			{
				out << ", ";
			}

			WriteHudBarJson(out, value.Get_Array()[i], depth + 1u);
		}
		out << ']';
		break;
	case DATA_JSON_TYPE::OBJECT:
		out << '{';
		{
			bool first = true;

			// 판단 1. value.Get_Object()에는 개별 적용 대상이 들어 있다. WriteHudBarJson 호출은 그 목록에서 꺼낸 항목마다 수행한다.
			for (const auto& [key, item] : value.Get_Object())
			{
				out << (first ? "\n" : ",\n") << string((depth + 1u) * 2u, ' ') << '"' << Client::CDataJson::Escape(key)
					<< "\": ";
				WriteHudBarJson(out, item, depth + 1u);
				first = false;
			}
		}
		out << '\n' << string(depth * 2u, ' ') << '}';
		break;
	}
}

NS_BEGIN(Client)
// Update 끝에서 현재 카메라와 배우 presentation으로 mechanic 막대의 머리 기준 위치를 다시 구한다.
// 먼저 세 슬롯을 숨겨 투영·상태 검사 실패 시 이전 위치의 막대가 남지 않게 한다. 위치 정보가 없는 보스는 저작 배치를 사용한다.
// 직접 호출 · CClientUIManager::Update_HUDProjection(ClientUIFrame.cpp)
void CRaidHUDPresenter::Update_MechanicBarAnchor(const bool_t screenSuppressed)
{
	// 판단 1. m_pBossUIView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pBossUIView)
	{
		return;
	}

	const auto hide = [&]()
	{
		for (const auto* slot : HUD_MECHANIC_SLOTS)
		{
			m_pBossUIView->Set_SlotVisible(slot, false);
		}
	};

	m_bMechanicBarHasHeadAnchor = false;
	hide();

	const auto& hud = CCombatHUDViewModel::Get();

	const auto& boss = hud.Get_Boss();
	using KIND = LostArk::Shared::BOSS_MECHANIC_GAUGE_KIND;
	// 발탄 Debug 미리보기는 유효하고 살아 있는 보스가 필요하지만 mechanic 종류·최대치 검사는 생략하고 비율0.65를 사용한다.
	const bool preview = m_bValtanStaggerDebug && Is_ValtanBossArchetype(boss.strArchetypeId) &&
						 CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA);

	if (!m_bMechanicBarUIAllowed || screenSuppressed || Is_MvpResultPageOpen() || !boss.isValid || !boss.iCurrentHp ||
		(!preview && (!boss.iMaximumMechanicGauge ||
					  (boss.eMechanicGaugeKind != KIND::STAGGER && boss.eMechanicGaugeKind != KIND::BOSS_HP))))
	{
		return;
	}

	// 판단 2. 위치가 있는 보스는 같은 entity의 살아 있는 비player 표시 상태를 찾는다. weak presentation으로 머리 위치를 구하지 못하면 숨긴 상태를 유지한다.
	if (boss.hasPosition)
	{
		const auto& states = hud.Get_WorldHealthBars();
		const auto state = std::find_if(
			states.begin(),
			states.end(),
			[&](const auto& value)
			{
				return !value.isPlayer && value.iNetEntityId == boss.iNetEntityId && value.iCurrentHp > 0u;
			});

		if (state == states.end() || boss.iNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
		{
			return;
		}

		auto& game = CGameInstance::Get();

		const auto* view = game.Get_Transform(D3DTS::VIEW);
		const auto* projection = game.Get_Transform(D3DTS::PROJ);
		const auto viewport = game.Get_ViewportSize();
		float3_t head{};
		float2_t screen{};

		if (!view || !projection || !CWorldHealthBarView::Try_GetHeadAnchor(*state, head) ||
			!CWorldPlayerNameplateView::Try_ProjectWorldPosition(head, *view, *projection, viewport, screen))
		{
			return;
		}

		// 투영 결과의 화면 픽셀 좌표를 Boss UI 문서의 기준 해상도로 바꾸어 저장한다.
		m_MechanicBarHeadAnchor = float2_t(
			screen.x * m_pBossUIView->Get_ResolutionWidth() / viewport.x,
			screen.y * m_pBossUIView->Get_ResolutionHeight() / viewport.y);
		m_bMechanicBarHasHeadAnchor = true;
	}

	Apply_MechanicBarRect();

	const f32_t ratio = preview
							? 0.65f
							: static_cast<f32_t>((std::min)(boss.iCurrentMechanicGauge, boss.iMaximumMechanicGauge)) /
								  static_cast<f32_t>(boss.iMaximumMechanicGauge);

	m_pBossUIView->Set_SlotVisible("Boss_StaggerBg", true);
	m_pBossUIView->Set_SlotVisible("Boss_StaggerTrack", false);
	m_pBossUIView->Set_SlotFillRatio("Boss_StaggerFill", ratio);
	m_pBossUIView->Set_SlotVisible("Boss_StaggerFill", ratio > 0.f);
}

// 화면의 “Save position” 항목의 입력 분기에서 Save_MadnessGaugePosition를 호출해 편집 명령을 적용한다.
void CRaidHUDPresenter::RenderHUDBarPositionControls()
{
	if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		float2_t offset{};
		f32_t head = 0.f;
		static string positionStatus;

		if (arena->Get_MadnessGaugePosition(offset, head))
		{
			ImGui::SeparatorText("Madness gauge position");
			bool changed =
				ImGui::DragFloat2("Screen offset X / Y##KoukuMadness", &offset.x, 1.f, -1280.f, 1280.f, "%.1f");

			changed |= ImGui::DragFloat("World height (m)##KoukuMadness", &head, 0.05f, -10.f, 10.f, "%.2f");

			if (changed)
			{
				(void)arena->Set_MadnessGaugePosition(offset, head);
			}

			// 판단 1. ‘Save position’에 선택 입력이 들어온 프레임에만 arena->Save_MadnessGaugePosition을 호출한다.
			if (ImGui::Button("Save position##KoukuMadness"))
			{
				(void)arena->Save_MadnessGaugePosition(positionStatus);
			}

			ImGui::SameLine();

			if (ImGui::Button("Reload saved position##KoukuMadness"))
			{
				(void)arena->Reload_MadnessGaugePosition(positionStatus);
			}

			ImGui::TextDisabled("1280 x 720 reference pixels; +Y moves down. Applies to all player gauges.");
			ImGui::TextDisabled("Save writes Data/UI/KoukuSaydon/KoukuHudModes.json. Card maze hides all gauges.");

			if (!positionStatus.empty())
			{
				ImGui::TextWrapped("%s", positionStatus.c_str());
			}
		}
	}

	ImGui::SeparatorText("Health bar positions");

	auto offsets = Get_HealthBarPositions();
	bool changed = ImGui::DragFloat2("Kouku Stagger head X / Y##HUDBar", &offsets[0], 1.f, -1280.f, 1280.f, "%.1f");
	auto mechanicScale = Get_MechanicBarScale();
	bool sizeChanged = ImGui::SliderFloat("Kouku Stagger width##HUDBar", &mechanicScale[0], 0.1f, 3.f, "%.3fx");
	sizeChanged |= ImGui::SliderFloat("Kouku Stagger thickness##HUDBar", &mechanicScale[1], 0.1f, 3.f, "%.3fx");

	if (sizeChanged && !Set_MechanicBarScale(mechanicScale))
	{
		m_strHealthBarPositionStatus = "Stagger size must be finite and between 0.1 and 3.";
	}

	ImGui::SeparatorText("Valtan Stagger");
	ImGui::Checkbox("Show debug##ValtanStagger", &m_bValtanStaggerDebug);

	auto valtanTuning = m_ValtanMechanicTuning;
	bool valtanChanged = ImGui::DragFloat2("Head X / Y##ValtanStagger", &valtanTuning[0], 1.f, -1280.f, 1280.f, "%.1f");
	valtanChanged |= ImGui::SliderFloat("Width##ValtanStagger", &valtanTuning[2], 0.1f, 3.f, "%.3fx");
	valtanChanged |= ImGui::SliderFloat("Thickness##ValtanStagger", &valtanTuning[3], 0.1f, 3.f, "%.3fx");
	ImGui::SeparatorText("Valtan Armor Break PNG");
	ImGui::Checkbox("Show debug##ValtanArmorBreak", &m_bValtanArmorBreakDebug);
	valtanChanged |= ImGui::DragFloat2("Head X / Y##ValtanArmorBreak", &valtanTuning[4], 1.f, -1280.f, 1280.f, "%.1f");
	valtanChanged |= ImGui::SliderFloat("Width##ValtanArmorBreak", &valtanTuning[6], 0.1f, 3.f, "%.3fx");
	valtanChanged |= ImGui::SliderFloat("Height##ValtanArmorBreak", &valtanTuning[7], 0.1f, 3.f, "%.3fx");

	if (valtanChanged && !Set_ValtanMechanicTuning(valtanTuning))
	{
		m_strHealthBarPositionStatus = "Valtan HUD values must be finite; offsets -1280..1280, size 0.1..3.";
	}

	ImGui::TextDisabled("Show debug uses the live Valtan head; it does not change combat state.");
	ImGui::SeparatorText("World HP offsets");
	changed |= ImGui::DragFloat2("Ally HP X / Y##HUDBar", &offsets[2], 1.f, -1280.f, 1280.f, "%.1f");
	changed |= ImGui::DragFloat2("Normal monster HP X / Y##HUDBar", &offsets[4], 1.f, -1280.f, 1280.f, "%.1f");
	changed |= ImGui::DragFloat2("KoukuSaydon HP X / Y##HUDBar", &offsets[6], 1.f, -1280.f, 1280.f, "%.1f");
	changed |= ImGui::DragFloat2("Kouku HP X / Y##HUDBar", &offsets[8], 1.f, -1280.f, 1280.f, "%.1f");
	changed |= ImGui::DragFloat2("Valtan HP X / Y##HUDBar", &offsets[10], 1.f, -1280.f, 1280.f, "%.1f");

	if (changed && !Set_HealthBarPositions(offsets))
	{
		m_strHealthBarPositionStatus = "Offsets must be finite and between -1280 and 1280.";
	}

	if (ImGui::Button("Save positions and stagger size##HUDBar"))
	{
		(void)Save_HealthBarPositions(m_strHealthBarPositionStatus);
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload saved positions and size##HUDBar"))
	{
		(void)Reload_HealthBarPositions(m_strHealthBarPositionStatus);
	}

	ImGui::TextDisabled("1280 x 720 reference pixels; +Y moves down. Frames and shields move together.");
	ImGui::TextDisabled("Kouku and Valtan stagger settings are independent; X/Y offsets the boss head.");
	ImGui::TextDisabled("Size uses the authored frame center. Default width 0.333x; thickness 1x.");
	ImGui::TextDisabled("Save writes Data/UI/KoukuSaydon/KoukuHudModes.json. Applies across levels.");

	if (!m_strHealthBarPositionStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strHealthBarPositionStatus.c_str());
	}
}

// Debug 위치 편집기가 현재 미리보기 offset을 값으로 받는다. 저장 완료 기준은 별도의 Saved 배열이 보관한다.
array<f32_t, 12> CRaidHUDPresenter::Get_HealthBarPositions() const
{
	return m_HealthBarOffsets;
}

// 공통 mechanic X/Y와 아군·적·쿠크세이튼·쿠크·발탄의 X/Y offset을 검사해 미리보기에 적용한다.
// 모든 값은 HUD 기준 좌표이며 유한한 ±1280 범위만 받는다. 입력 실패는 기존 배열을 유지하고 파일 저장은 별도 Save가 수행한다.
bool_t CRaidHUDPresenter::Set_HealthBarPositions(const array<f32_t, 12>& offsets)
{
	for (const f32_t value : offsets)
	{
		// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(value) || std::abs(value) > 1280.f)
		{
			return false;
		}
	}

	// 배열0/1은 mechanic용이며 뒤의 다섯 X/Y 쌍을 월드 체력바 view에 전달한다. 두 계층은 같은 finite·범위 검사를 사용한다.
	m_HealthBarOffsets = offsets;

	if (m_pWorldHealthBarView)
	{
		array<float2_t, 5> groups{};

		for (size_t i = 0u; i < groups.size(); ++i)
		{
			groups[i] = float2_t(offsets[2u + i * 2u], offsets[3u + i * 2u]);
		}

		(void)m_pWorldHealthBarView->Set_Offsets(groups);
	}

	Apply_MechanicBarRect();

	return true;
}

// 위치 편집기에 공통 mechanic의 가로·세로 배율을 값으로 반환한다. 발탄 전용 배율은 별도 tuning 배열에 있다.
array<f32_t, 2> CRaidHUDPresenter::Get_MechanicBarScale() const
{
	return m_MechanicBarScale;
}

// 공통 mechanic의 두 축 배율을 0.1~3 범위에서 적용한다. 발탄 보스일 때 실제 rect는 발탄 전용 tuning을 사용한다.
bool_t CRaidHUDPresenter::Set_MechanicBarScale(const array<f32_t, 2>& scale)
{
	for (const f32_t value : scale)
	{
		// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(value) || value < 0.1f || value > 3.f)
		{
			return false;
		}
	}

	m_MechanicBarScale = scale;
	Apply_MechanicBarRect();

	return true;
}

// 발탄 무력화와 갑옷 파괴 표시의 offset X/Y·배율 X/Y 두 묶음을 검사해 보관한다.
// 무력화 rect는 즉시 갱신하고 갑옷 파괴 값은 Update_WorldHealthBars가 별도 view에 전달한다.
bool_t CRaidHUDPresenter::Set_ValtanMechanicTuning(const array<f32_t, 8>& tuning)
{
	for (size_t i = 0u; i < tuning.size(); ++i)
	{
		if (!std::isfinite(tuning[i]) ||
			(i % 4u < 2u ? std::abs(tuning[i]) > 1280.f : tuning[i] < 0.1f || tuning[i] > 3.f))
		{
			return false;
		}
	}

	m_ValtanMechanicTuning = tuning;
	Apply_MechanicBarRect();

	return true;
}

// 현재 보스가 발탄인지에 따라 배치 값을 골라 보관한 기본 rect에서 mechanic 슬롯을 재계산한다.
// view 또는 기본 rect가 없으면 표시를 바꾸지 않는다. 이 함수는 배치만 갱신하며 visible 여부는 anchor 갱신이 결정한다.
void CRaidHUDPresenter::Apply_MechanicBarRect()
{
	if (!m_pBossUIView)
	{
		return;
	}

	const bool valtan = Is_ValtanBossArchetype(CCombatHUDViewModel::Get().Get_Boss().strArchetypeId);

	const array<f32_t, 2> scale =
		valtan ? array<f32_t, 2>{m_ValtanMechanicTuning[2], m_ValtanMechanicTuning[3]} : m_MechanicBarScale;
	const float2_t offset = valtan ? float2_t(m_ValtanMechanicTuning[0], m_ValtanMechanicTuning[1])
								   : float2_t(m_HealthBarOffsets[0], m_HealthBarOffsets[1]);
	float2_t center{}, placementCenter{};
	bool hasCenter = false;

	for (size_t i = 0u; i < m_MechanicBarBaseRects.size(); ++i)
	{
		if (m_MechanicBarHasBase[i])
		{
			const auto& base = m_MechanicBarBaseRects[i];
			center = float2_t(base.x + base.z * 0.5f, base.y + base.w * 0.5f);
			// 머리 anchor가 있으면 확대 후 frame 전체가 머리보다 기준 좌표 3만큼 위에 오도록 중심을 배치한다.
			placementCenter =
				m_bMechanicBarHasHeadAnchor
					? float2_t(m_MechanicBarHeadAnchor.x, m_MechanicBarHeadAnchor.y - 3.f - base.w * scale[1] * 0.5f)
					: center;
			hasCenter = true;
			break;
		}
	}

	if (!hasCenter)
	{
		return;
	}

	// 판단 1. 보관한 저작 rect를 첫 유효 frame의 중심 주위로 확대한다. 이미 조절한 runtime rect를 재사용해 크기가 누적되지 않게 한다.
	for (size_t i = 0u; i < m_MechanicBarBaseRects.size(); ++i)
	{
		if (m_MechanicBarHasBase[i])
		{
			const auto& base = m_MechanicBarBaseRects[i];

			m_pBossUIView->Set_SlotRect(
				HUD_MECHANIC_SLOTS[i],
				placementCenter.x + (base.x - center.x) * scale[0] + offset.x,
				placementCenter.y + (base.y - center.y) * scale[1] + offset.y,
				base.z * scale[0],
				base.w * scale[1]);
		}
	}
}

// Debug 저장 명령이 현재 미리보기에서 바꾼 field만 최신 디스크 문서에 병합한다.
// 같은 field의 외부 변경은 거절하고 무관한 값은 최신 문서에서 보존한다. 성공 뒤에만 미리보기·Saved 기준을 갱신한다.
// 교체 뒤 경합 감지는 자기 저장본이 남아 있을 때 복구를 시도하지만 복구 API의 성공을 보장하지 않는다.
bool_t CRaidHUDPresenter::Save_HealthBarPositions(string& status)
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(L"UI/KoukuSaydon/KoukuHudModes.json");

	// 다른 Client의 광기 위치 저장과 같은 문서 잠금 파일을 사용한다. 공유 모드0으로 연 handle을 함수 끝까지 유지한다.
	const std::filesystem::path lockPath = path.wstring() + L".madness-position.lock";
	const HANDLE lock = CreateFileW(
		lockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		0u,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
		nullptr);

	if (lock == INVALID_HANDLE_VALUE)
	{
		status = "HUD position save is already in progress.";
		return false;
	}

	// 성공한 Win32 핸들을 보관하고 범위를 벗어날 때 CloseHandle로 회수한다. 조기 반환에서도 같은 소멸 경로를 거친다.
	struct LOCK_GUARD
	{
		HANDLE handle;
		// 객체의 수명이 끝날 때 handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
		~LOCK_GUARD()
		{
			CloseHandle(handle);
		}
	} guard{lock};
	string before, error;
	DATA_JSON_VALUE root;
	array<f32_t, 12> saved{};
	array<f32_t, 2> savedScale{};
	array<f32_t, 8> savedValtan{};

	if (!Read_HudBarText(path, before) || !CDataJson::Parse(before, root, error) ||
		!Read_HudBarPositions(root, saved, savedScale, savedValtan))
	{
		status = "HUD configuration could not be read; disk and preview preserved. " + error;
		return false;
	}

	// 저장 기준과 미리보기를 비교해 사용자가 바꾼 field를 찾는다. 해당 field의 디스크 값도 저장 기준과 달라졌으면 충돌로 중단한다.
	array<bool, 12> changed{};
	bool anyChanged = false;

	for (size_t i = 0u; i < changed.size(); ++i)
	{
		changed[i] = m_HealthBarOffsets[i] != m_SavedHealthBarOffsets[i];
		anyChanged |= changed[i];

		if (changed[i] && saved[i] != m_SavedHealthBarOffsets[i])
		{
			status = "Edited position field changed on disk. Reload saved positions before saving; preview preserved.";
			return false;
		}
	}

	array<bool, 2> scaleChanged{};

	for (size_t i = 0u; i < scaleChanged.size(); ++i)
	{
		scaleChanged[i] = m_MechanicBarScale[i] != m_SavedMechanicBarScale[i];
		anyChanged |= scaleChanged[i];

		if (scaleChanged[i] && savedScale[i] != m_SavedMechanicBarScale[i])
		{
			status = "Edited stagger size field changed on disk. Reload before saving; preview preserved.";
			return false;
		}
	}

	array<bool, 8> valtanChanged{};

	for (size_t i = 0u; i < valtanChanged.size(); ++i)
	{
		valtanChanged[i] = m_ValtanMechanicTuning[i] != m_SavedValtanMechanicTuning[i];
		anyChanged |= valtanChanged[i];

		if (valtanChanged[i] && savedValtan[i] != m_SavedValtanMechanicTuning[i])
		{
			status = "Edited Valtan HUD field changed on disk. Reload before saving; preview preserved.";
			return false;
		}
	}

	// 판단 1. 로컬 편집이 없으면 파일을 쓰지 않고 현재 디스크의 배치를 미리보기와 저장 기준으로 받아들인다.
	if (!anyChanged)
	{
		(void)Set_HealthBarPositions(saved);
		m_SavedHealthBarOffsets = saved;
		(void)Set_MechanicBarScale(savedScale);
		m_SavedMechanicBarScale = savedScale;
		(void)Set_ValtanMechanicTuning(savedValtan);
		m_SavedValtanMechanicTuning = savedValtan;
		status = "No edits; refreshed health bar positions and stagger size from disk.";
		return true;
	}

	// 최신 문서의 전체 object를 복사하고 변경한 배치 field만 교체한다. 빠진 알려진 key에는 검증된 기본값을 채운다.
	auto fields = root.Get_Object();
	const auto* previous = root.Find("healthBarPositions");
	auto positions = previous ? previous->Get_Object() : DATA_JSON_VALUE::OBJECT{};

	for (size_t i = 0u; i < changed.size(); ++i)
	{
		if (changed[i] || !positions.contains(HUD_BAR_POSITION_KEYS[i]))
		{
			positions[HUD_BAR_POSITION_KEYS[i]] =
				DATA_JSON_VALUE::Number(changed[i] ? m_HealthBarOffsets[i] : saved[i]);
		}
	}

	for (size_t i = 0u; i < scaleChanged.size(); ++i)
	{
		if (scaleChanged[i] || !positions.contains(HUD_MECHANIC_SCALE_KEYS[i]))
		{
			positions[HUD_MECHANIC_SCALE_KEYS[i]] =
				DATA_JSON_VALUE::Number(scaleChanged[i] ? m_MechanicBarScale[i] : savedScale[i]);
		}
	}

	for (size_t i = 0u; i < valtanChanged.size(); ++i)
	{
		if (valtanChanged[i] || !positions.contains(HUD_VALTAN_MECHANIC_KEYS[i]))
		{
			positions[HUD_VALTAN_MECHANIC_KEYS[i]] =
				DATA_JSON_VALUE::Number(valtanChanged[i] ? m_ValtanMechanicTuning[i] : savedValtan[i]);
		}
	}

	fields["healthBarPositions"] = DATA_JSON_VALUE::Object(std::move(positions));
	ostringstream serialized;
	serialized.imbue(std::locale::classic());
	WriteHudBarJson(serialized, DATA_JSON_VALUE::Object(std::move(fields)));

	const string after = serialized.str() + "\n";

	// 직렬화한 문서를 다시 파싱·범위 검사한다. 검증된 세 배열은 저장 성공 뒤 반영할 최종 값이 된다.
	DATA_JSON_VALUE verified;

	// 판단 2. stream.write도 after를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(after, verified, error) || !Read_HudBarPositions(verified, saved, savedScale, savedValtan))
	{
		status = "Position serialization rejected; disk and preview preserved.";
		return false;
	}

	// 원본 옆에 process·시각 접미사의 임시 파일과 백업 경로를 만든다. 이 코드는 파일 교체 전에 임시 본문을 flush하고 다시 읽는다.
	const auto suffix = std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
	const std::filesystem::path temporary = path.wstring() + L".tmp." + suffix;
	const std::filesystem::path backup = path.wstring() + L".backup." + suffix;
	{
		ofstream stream(temporary, std::ios::binary | std::ios::trunc);
		stream.write(after.data(), static_cast<std::streamsize>(after.size()));
		stream.flush();

		if (!stream.good())
		{
			stream.close();
			DeleteFileW(temporary.c_str());
			status = "Position temporary write failed; source preserved.";
			return false;
		}
	}
	// 임시 파일 byte가 예상과 같은지 확인하고 원본도 최초 읽은 byte와 대조한 뒤 ReplaceFileW로 교체한다.
	// 잠금 규칙을 따르지 않는 외부 writer와의 경합은 교체 뒤 백업 대조로 한 번 더 검사한다.
	string current;

	if (!Read_HudBarText(temporary, current) || current != after || !Read_HudBarText(path, current) ||
		current != before)
	{
		DeleteFileW(temporary.c_str());
		status = "HUD source changed during save; disk and preview preserved.";
		return false;
	}

	if (!ReplaceFileW(path.c_str(), temporary.c_str(), backup.c_str(), 0u, nullptr, nullptr))
	{
		DeleteFileW(temporary.c_str());
		status = "Position atomic replace failed; backup preserved at " + backup.string();
		return false;
	}

	// 교체로 밀려난 백업이 최초 본문과 다르면 동시 저장으로 판단한다. 원본이 아직 자기 after인 경우에만 백업 복구를 시도하고 복구 자료를 남긴다.
	string displaced;

	if (!Read_HudBarText(backup, displaced) || displaced != before)
	{
		if (Read_HudBarText(path, current) && current == after)
		{
			const std::filesystem::path recovery = path.wstring() + L".conflict." + suffix;
			(void)ReplaceFileW(path.c_str(), backup.c_str(), recovery.c_str(), 0u, nullptr, nullptr);
		}

		status = "Concurrent HUD save detected; recovery files preserved beside source. Reload before retrying.";
		return false;
	}

	(void)Set_HealthBarPositions(saved);
	m_SavedHealthBarOffsets = saved;
	(void)Set_MechanicBarScale(savedScale);
	m_SavedMechanicBarScale = savedScale;
	(void)Set_ValtanMechanicTuning(savedValtan);
	m_SavedValtanMechanicTuning = savedValtan;
	status = "Saved health bar positions and stagger size. Backup: " + backup.string();

	return true;
}

// Debug 편집기가 디스크의 공통·발탄 체력바 배치를 다시 읽는다. 세 배열을 함께 검증한 뒤 미리보기와 Saved 기준을 갱신한다.
// 읽기·파싱·검증 실패는 현재 미리보기와 저장 기준을 유지하며 status로 이유를 반환한다.
bool_t CRaidHUDPresenter::Reload_HealthBarPositions(string& status)
{
	string text, error;
	DATA_JSON_VALUE root;
	array<f32_t, 12> staged{};
	array<f32_t, 2> stagedScale{};
	array<f32_t, 8> stagedValtan{};

	// 판단 1. Set_ValtanMechanicTuning도 stagedValtan를 사용하므로 먼저 ReadHudBarPositions의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Read_HudBarText(CProjectDataRoot::Resolve(L"UI/KoukuSaydon/KoukuHudModes.json"), text) ||
		!CDataJson::Parse(text, root, error) || !Read_HudBarPositions(root, staged, stagedScale, stagedValtan))
	{
		status = "Invalid health bar positions; current preview preserved. " + error;
		return false;
	}

	(void)Set_HealthBarPositions(staged);
	(void)Set_MechanicBarScale(stagedScale);
	m_SavedHealthBarOffsets = staged;
	m_SavedMechanicBarScale = stagedScale;
	(void)Set_ValtanMechanicTuning(stagedValtan);
	m_SavedValtanMechanicTuning = stagedValtan;
	status = "Reloaded saved health bar positions and stagger size.";

	return true;
}
NS_END
