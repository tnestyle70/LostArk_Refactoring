#include "MaharakaAITool.h"
#include "Client_StdDefines.h"
#include "ClientReplication.h"
#include "PlayerCommandSink.h"
#include "imgui.h"

using namespace LostArk::Shared;
// 대표 호출 위치 · CMaharakaAITool::Is_Dirty
// iBotCount, iDecisionTicks, iMoveRetargetTicks, iSkillIntervalTicks 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
static bool SameValues(const MAHARAKA_AI_TUNING& a, const MAHARAKA_AI_TUNING& b)
{
	return a.iBotCount == b.iBotCount && a.iDecisionTicks == b.iDecisionTicks &&
		   a.iMoveRetargetTicks == b.iMoveRetargetTicks && a.iSkillIntervalTicks == b.iSkillIntervalTicks &&
		   a.fTargetRangeM == b.fTargetRangeM && a.fMoveProbability == b.fMoveProbability &&
		   a.fAggression == b.fAggression && a.fKnockbackRangeM == b.fKnockbackRangeM &&
		   a.iKnockbackMs == b.iKnockbackMs;
}

// 진단 표의 한 행에 항목 이름과 숫자를 표시한다. 사용할 수 있는 값이 없으면 두 개의 대시로 표시한다.
static void NumberRow(
	const char* label,
	uint32_t& draft,
	const uint32_t applied,
	const int minimum,
	const int maximum,
	const bool hasServer,
	const char* help)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::TextUnformatted(label);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", help);
	}

	ImGui::TableSetColumnIndex(1);
	ImGui::PushID(label);
	ImGui::SetNextItemWidth(-1.f);
	int value = static_cast<int>(draft);

	if (ImGui::SliderInt("##draft", &value, minimum, maximum, "%d", ImGuiSliderFlags_AlwaysClamp))
	{
		draft = static_cast<uint32_t>(value);
	}

	ImGui::PopID();
	ImGui::TableSetColumnIndex(2);

	if (hasServer)
	{
		ImGui::Text("%u", applied);
	}
	else
	{
		ImGui::TextUnformatted("--");
	}
}

// 진단 표에서 숫자 타입에 맞는 값을 표시하고 미측정 상태는 대시로 구분한다.
static void NumberRow(
	const char* label,
	float& draft,
	const float applied,
	const float minimum,
	const float maximum,
	const bool hasServer,
	const char* help)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::TextUnformatted(label);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", help);
	}

	ImGui::TableSetColumnIndex(1);
	ImGui::PushID(label);
	ImGui::SetNextItemWidth(-1.f);
	ImGui::SliderFloat("##draft", &draft, minimum, maximum, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	ImGui::PopID();
	ImGui::TableSetColumnIndex(2);

	if (hasServer)
	{
		ImGui::Text("%.2f", applied);
	}
	else
	{
		ImGui::TextUnformatted("--");
	}
}

// 호출 위치 · CMaharakaAITool::Render
// 마하라카 AI 도구의 표에서 구역을 구분할 배경색과 레이블을 가진 행을 추가한다.
static void SectionRow(const char* label)
{
	ImGui::TableNextRow();
	ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(45, 60, 76, 150));
	ImGui::TableSetColumnIndex(0);
	ImGui::TextUnformatted(label);
}

// 호출 위치 · CMaharakaAITool::Render_ColosseumGuide
// phase의 COLOSSEUM_MATCH_PHASE::LOADING 분기는 "Loading participants"로 대응한다. 별도 분기가 없는 값은 "No active match"를 반환한다.
static const char* ColosseumPhaseLabel(const COLOSSEUM_MATCH_PHASE phase)
{
	// 판단 1. phase의 각 값에 대응하는 문자열을 여기서 선택한다. COLOSSEUM_MATCH_PHASE::LOADING에는 "Loading participants"이
	// 대응한다.
	switch (phase)
	{
	case COLOSSEUM_MATCH_PHASE::LOADING:
		return "Loading participants";
	case COLOSSEUM_MATCH_PHASE::RECRUITING:
		return "Recruiting mercenaries";
	case COLOSSEUM_MATCH_PHASE::ENTRY_COUNTDOWN:
		return "Entry countdown";
	case COLOSSEUM_MATCH_PHASE::INTRO:
		return "Match intro";
	case COLOSSEUM_MATCH_PHASE::COUNTDOWN:
		return "Combat countdown";
	case COLOSSEUM_MATCH_PHASE::ACTIVE:
		return "Combat active";
	case COLOSSEUM_MATCH_PHASE::FINISHED:
		return "Match finished";
	default:
		return "No active match";
	}
}

// 호출 위치 · CMaharakaAITool::Render_ColosseumGuide
// characterClass의 CHARACTER_CLASS_ID::DIMENSIONMASTER 분기는 "DimensionMaster"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
static const char* ClassLabel(const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. characterClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::DIMENSIONMASTER에는
	// "DimensionMaster"이 대응한다.
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "Lance Master";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "Guardian Knight";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	default:
		return "Unknown";
	}
}

NS_BEGIN(Client)
// 마하라카 AI 조정 도구가 요청을 보내고 응답을 받을 IPlayerCommandSink의 소유권을 공유한다.
// 생성 위치 · CDeveloperEditorPanels::Ensure_Maharaka(DeveloperEditorPanels.cpp)에서 이 형식의 소유 객체를 생성한다.
CMaharakaAITool::CMaharakaAITool(shared_ptr<IPlayerCommandSink> sink) : m_sink(std::move(sink))
{
}

// 대표 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::Update_AI
// active 값이 m_active와 같은 경우 이 단계에서 반환한다. active 값을 m_active에 기록한다. Submit에 MAHARAKA_AI_OPERATION::GET를 넘겨 요청을 제출한다.
void CMaharakaAITool::Set_Active(const bool active)
{
	if (active == m_active)
	{
		return;
	}

	m_active = active;
	m_hasServer = false;
	m_pending = 0u;
	m_status = active ? "Refresh to read the Server's AI settings. Your draft is preserved."
					  : "Maharaka Server connection is unavailable. Your draft is preserved.";

	if (active && m_open)
	{
		Submit(MAHARAKA_AI_OPERATION::GET);
	}
}

// 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::Open_Maharaka
// true 값을 m_open에 기록한다. Submit에 MAHARAKA_AI_OPERATION::GET를 넘겨 요청을 제출한다.
void CMaharakaAITool::Open(const std::filesystem::path& localSource)
{
	m_open = true;

	if (m_localSource != localSource)
	{
		// 판단 1. 루트가 바뀌면 이전 파일에 대한 저장 권한만 놓고, 화면에서 편집하던 값은 유지한다.
		m_localSource = localSource;
		m_source = {};
		m_sourceStatus = "Load the current editor source before saving.";
	}

	if (!m_source.Is_Loaded() && !m_hasDraft)
	{
		Load_LocalSource();
	}

	if (m_active && !m_pending)
	{
		Submit(MAHARAKA_AI_OPERATION::GET);
	}
}

// 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::Update_AI
// result.Tuning 값을 m_server에 대응시켜 기록한다.
void CMaharakaAITool::Update()
{
	S2C_MAHARAKA_AI_TUNING result{};

	while (m_sink && m_sink->Consume_MaharakaAITuning(result))
	{
		// 판단 1. result.iRequestSequence와 m_pending가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (!m_pending || result.iRequestSequence != m_pending)
		{
			continue;
		}

		m_pending = 0u;
		m_hasServer = result.eResult != MAHARAKA_AI_RESULT::WRONG_WORLD;

		if (m_hasServer)
		{
			m_server = result.Tuning;
		}

		if (result.eResult == MAHARAKA_AI_RESULT::ACCEPTED)
		{
			if (m_operation == MAHARAKA_AI_OPERATION::APPLY || !m_hasDraft)
			{
				m_base = m_draft = m_server;
				m_hasDraft = true;
			}
			else if (!m_hasServerBase)
			{
				// 첫 서버 응답으로 Apply의 기준만 정한다. 이미 불러왔거나 편집한 로컬 초안은 보존한다.
				m_base = m_server;
			}

			m_hasServerBase = true;
			m_status = result.strStatus;

			if (m_operation == MAHARAKA_AI_OPERATION::GET && Is_Dirty())
			{
				m_status += " Edited draft preserved.";
			}
		}
		else
		{
			m_status =
				result.eResult == MAHARAKA_AI_RESULT::REVISION_CONFLICT ? "Revision conflict: " : "Not applied: ";
			m_status += result.strStatus + " Draft preserved.";
		}
	}

	if (m_pending && std::chrono::steady_clock::now() - m_submittedAt > std::chrono::seconds(10))
	{
		m_pending = 0u;
		m_hasServer = false;
		m_status = "Response timed out. The outcome is unknown; Refresh before retrying. Draft preserved.";
	}
}

// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MaharakaAI
void CMaharakaAITool::Render()
{
	if (!m_open)
	{
		return;
	}

	ImGui::SetNextWindowSizeConstraints(
		ImVec2(660.f, 460.f),
		ImVec2((numeric_limits<float>::max)(), (numeric_limits<float>::max)()));
	ImGui::SetNextWindowSize(ImVec2(820.f, 650.f), ImGuiCond_FirstUseEver);

	const bool expanded = ImGui::Begin("Waterpang AI Tool", &m_open);

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
		ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows))
	{
		m_interaction = true;
	}

	if (!expanded)
	{
		ImGui::End();
		return;
	}

	ImGui::TextColored(
		m_active ? ImVec4(.4f, .9f, .65f, 1.f) : ImVec4(1.f, .75f, .35f, 1.f),
		"%s",
		m_active ? "Connected to Maharaka" : "Offline: edit the local source or enter Maharaka to apply");
	ImGui::Text(
		"Server revision: %u | Draft base: %u | %s",
		m_hasServer ? m_server.iRevision : 0u,
		m_hasDraft ? m_base.iRevision : 0u,
		Is_Dirty() ? "Draft differs from room base" : "Draft matches room base");
	ImGui::TextWrapped("%s", m_status.c_str());
	ImGui::TextWrapped("%s", m_sourceStatus.c_str());

	if (m_hasDraft && m_hasServer && Is_Stale())
	{
		ImGui::TextColored(ImVec4(1.f, .75f, .35f, 1.f), "Server revision changed. Review and rebase before applying.");
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!m_active || m_pending != 0u);

	// 판단 1. ‘Refresh’에 선택 입력이 들어온 프레임에만 Submit을 호출한다.
	if (ImGui::Button("Refresh"))
	{
		Submit(MAHARAKA_AI_OPERATION::GET);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_hasServer || !m_hasDraft || Is_Stale() || !Is_Valid_MaharakaAITuning(m_draft));

	if (ImGui::Button("Apply to room"))
	{
		Submit(MAHARAKA_AI_OPERATION::APPLY);
	}

	ImGui::EndDisabled();
	ImGui::BeginDisabled(!m_hasServer);

	if (ImGui::Button("Discard draft / Use Server"))
	{
		m_base = m_draft = m_server;
		m_hasDraft = true;
		m_status = "Draft reset to the observed Server values.";
	}

	if (m_hasDraft && Is_Stale() && m_hasServer)
	{
		ImGui::SameLine();

		if (ImGui::Button("Rebase edited fields"))
		{
			Rebase_Draft();
		}

		ImGui::TextWrapped(
			"Server values changed. Refresh preserves your draft; Rebase keeps your edited fields and updates the other fields from the Server.");
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::BeginDisabled(m_pending != 0u);

	if (ImGui::Button("Load local source / replace draft"))
	{
		Load_LocalSource();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_source.Is_Loaded() || !m_hasDraft || !Is_Valid_MaharakaAITuning(m_draft));

	if (ImGui::Button("Save local source"))
	{
		Save_LocalSource();
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Save writes Data/AI/MaharakaWaterpangAI.json on this editor PC. Apply changes this room until it closes.");

	if (ImGui::BeginTabBar("waterpangAITabs"))
	{
		if (ImGui::BeginTabItem("Settings"))
		{
			if (m_hasDraft && m_draft.iMoveRetargetTicks < m_draft.iDecisionTicks)
			{
				ImGui::TextColored(ImVec4(1.f, .6f, .4f, 1.f), "Move retarget must be at least the decision interval.");
			}

			ImGui::BeginDisabled(!m_hasDraft || m_pending != 0u);

			// 판단 2. 긴 설정 목록만 스크롤하여 연결 상태와 저장 결과를 창 상단에 남긴다.
			if (ImGui::BeginTable(
					"aiValues",
					3,
					ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
						ImGuiTableFlags_ScrollY,
					ImVec2(0.f, (std::max)(100.f, ImGui::GetContentRegionAvail().y))))
			{
				ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, 1.5f);
				ImGui::TableSetupColumn("Local draft", ImGuiTableColumnFlags_WidthStretch, 1.5f);
				ImGui::TableSetupColumn("Applied on Server", ImGuiTableColumnFlags_WidthStretch, 1.f);
				ImGui::TableSetupScrollFreeze(0, 1);
				ImGui::TableHeadersRow();
				SectionRow("Population");
				NumberRow(
					"AI players",
					m_draft.iBotCount,
					m_server.iBotCount,
					0,
					20,
					m_hasServer,
					"Server-owned Waterpang participants. They do not occupy human party slots.");
				SectionRow("Timing (30 ticks = 1 second)");
				NumberRow(
					"Decision interval (ticks)",
					m_draft.iDecisionTicks,
					m_server.iDecisionTicks,
					1,
					300,
					m_hasServer,
					"Time between AI decisions. 30 Server ticks equal one second.");
				NumberRow(
					"Move retarget (ticks)",
					m_draft.iMoveRetargetTicks,
					m_server.iMoveRetargetTicks,
					1,
					900,
					m_hasServer,
					"Minimum interval between new movement targets; must be at least the decision interval.");
				NumberRow(
					"Skill interval (ticks)",
					m_draft.iSkillIntervalTicks,
					m_server.iSkillIntervalTicks,
					6,
					1800,
					m_hasServer,
					"Base interval between AI skill attempts, plus a per-AI offset of up to 6 ticks. Server skill admission still applies.");
				SectionRow("Target and movement");
				NumberRow(
					"Target range (m)",
					m_draft.fTargetRangeM,
					m_server.fTargetRangeM,
					1.f,
					30.f,
					m_hasServer,
					"Maximum distance considered while selecting a Waterpang target, in world meters.");
				NumberRow(
					"Move probability",
					m_draft.fMoveProbability,
					m_server.fMoveProbability,
					0.f,
					1.f,
					m_hasServer,
					"Movement decision probability: 0 means never, 1 means always when eligible.");
				NumberRow(
					"Attack probability",
					m_draft.fAggression,
					m_server.fAggression,
					0.f,
					1.f,
					m_hasServer,
					"Skill-attempt probability when the target and timing conditions are valid.");
				SectionRow("Knockback");
				NumberRow(
					"Knockback range (m)",
					m_draft.fKnockbackRangeM,
					m_server.fKnockbackRangeM,
					0.f,
					12.f,
					m_hasServer,
					"Water-gun knockback distance in meters. This is not a target-detection radius.");
				NumberRow(
					"Knockback duration (ms)",
					m_draft.iKnockbackMs,
					m_server.iKnockbackMs,
					1,
					3000,
					m_hasServer,
					"Water-gun knockback duration in milliseconds.");
				ImGui::EndTable();
			}

			ImGui::EndDisabled();
			ImGui::EndTabItem();
		}

		// 판단 3. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem("AI guide"))
		{
			ImGui::TextWrapped(
				"1. Load the local source to edit on this PC. Enter Maharaka and Refresh to compare active Server settings.");
			ImGui::TextWrapped("2. Edit the local draft and compare it with the Applied on Server column.");
			ImGui::TextWrapped(
				"3. Apply to room updates live settings. Save local source writes the editor PC file independently.");
			ImGui::Separator();
			ImGui::TextWrapped(
				"The Server selects valid nearby targets and runs movement and water-gun skills through the existing player systems. These controls tune rules and probabilities.");
			ImGui::TextWrapped(
				"Refresh preserves edited fields. A Server revision conflict blocks Apply until you review and rebase the draft. Closing this window preserves the draft.");
			ImGui::TextWrapped("Per-AI decision reasons are not included in the current network snapshot.");
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}

	ImGui::End();
}

// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ColosseumAI
void CMaharakaAITool::Render_ColosseumGuide(const CClientReplication* replication, bool& open)
{
	if (!open)
	{
		return;
	}

	ImGui::SetNextWindowSizeConstraints(
		ImVec2(740.f, 460.f),
		ImVec2((numeric_limits<float>::max)(), (numeric_limits<float>::max)()));
	ImGui::SetNextWindowSize(ImVec2(920.f, 620.f), ImGuiCond_FirstUseEver);

	const bool expanded = ImGui::Begin("Colosseum AI Guide", &open);

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
		ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows))
	{
		m_interaction = true;
	}

	if (!expanded)
	{
		ImGui::End();
		return;
	}

	// 실제 경기 roster·HP만 entity ID로 결합한다. Level을 나가면 빌린 포인터와 이전 경기 표시를 남기지 않는다.
	const auto* match = replication ? &replication->Get_ColosseumMatchState() : nullptr;
	const bool hasMatch = match && match->iMatchId != 0u;
	const bool combatActive = hasMatch && match->ePhase == COLOSSEUM_MATCH_PHASE::ACTIVE;
	ImGui::TextColored(
		combatActive ? ImVec4(.4f, .9f, .65f, 1.f) : ImVec4(1.f, .75f, .35f, 1.f),
		"%s",
		hasMatch ? ColosseumPhaseLabel(match->ePhase) : "No Server match in this view");

	if (hasMatch)
	{
		ImGui::Text(
			"Match %llu | Revision %u | Snapshot tick %u",
			static_cast<unsigned long long>(match->iMatchId),
			match->iRevision,
			replication->Get_LastServerTick());
		ImGui::Text("Team A %u : %u Team B", match->iLeftScore, match->iRightScore);
	}
	else
	{
		ImGui::TextWrapped(
			"Join matchmaking through the Bern Colosseum NPC to inspect a live match. Direct arena entry has no Server match.");
	}

	ImGui::Separator();

	if (ImGui::BeginTabBar("colosseumAIGuideTabs"))
	{
		if (ImGui::BeginTabItem("Live roster"))
		{
			if (hasMatch)
			{
				vector<REPLICATED_PLAYER_VIEW> players;
				replication->Collect_PlayerViews(players);
				ImGui::TextWrapped(
					"Selected mercenaries fight only during Combat active. Candidate mercenaries remain outside the combat roster.");

				// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
				if (ImGui::BeginTable(
						"colosseumAIPlayers",
						6,
						ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
							ImGuiTableFlags_ScrollY,
						ImVec2(0.f, (std::max)(100.f, ImGui::GetContentRegionAvail().y))))
				{
					ImGui::TableSetupColumn("Actor / Entity", ImGuiTableColumnFlags_WidthStretch, 1.8f);
					ImGui::TableSetupColumn("Class", ImGuiTableColumnFlags_WidthStretch, 1.3f);
					ImGui::TableSetupColumn("Team", ImGuiTableColumnFlags_WidthStretch, .5f);
					ImGui::TableSetupColumn("Role", ImGuiTableColumnFlags_WidthStretch, 1.f);
					ImGui::TableSetupColumn("HP", ImGuiTableColumnFlags_WidthStretch, 1.f);
					ImGui::TableSetupColumn("Kills", ImGuiTableColumnFlags_WidthStretch, .4f);
					ImGui::TableSetupScrollFreeze(0, 1);
					ImGui::TableHeadersRow();

					for (const auto& member : match->Players)
					{
						const auto found = std::find_if(
							players.begin(),
							players.end(),
							[&](const REPLICATED_PLAYER_VIEW& player)
							{
								return player.iNetEntityId == member.iNetEntityId;
							});
						const bool known = found != players.end();
						const bool ai = known && found->eControlKind == PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI;
						const auto health = replication->Get_PlayerHealth().Find(member.iNetEntityId);
						ImGui::TableNextRow();
						ImGui::TableSetColumnIndex(0);
						ImGui::TextUnformatted(known ? found->strNickname.c_str() : "Awaiting player snapshot");

						// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
						if (known && ImGui::IsItemHovered())
						{
							ImGui::SetTooltip("%s", found->strNickname.c_str());
						}

						ImGui::TextDisabled("#%u%s", member.iNetEntityId, known && found->isLocal ? " (you)" : "");
						ImGui::TableSetColumnIndex(1);
						ImGui::TextUnformatted(known ? ClassLabel(found->eCharacterClass) : "--");
						ImGui::TableSetColumnIndex(2);
						ImGui::TextUnformatted(member.iTeam == 0u ? "A" : member.iTeam == 1u ? "B" : "--");
						ImGui::TableSetColumnIndex(3);
						ImGui::TextColored(
							ai ? ImVec4(.4f, .8f, 1.f, 1.f) : ImVec4(.85f, .85f, .85f, 1.f),
							"%s",
							!known ? "Unknown"
							: ai   ? (member.bParticipant ? "AI selected" : "AI candidate")
								   : "Human");
						ImGui::TableSetColumnIndex(4);

						if (health.hasSnapshot)
						{
							ImGui::Text("%.0f%%", health.Get_Ratio() * 100.f);

							if (ImGui::IsItemHovered())
							{
								ImGui::SetTooltip("HP: %u / %u", health.iCurrentHp, health.iMaximumHp);
							}
						}
						else
						{
							ImGui::TextDisabled("No snapshot");
						}

						ImGui::TableSetColumnIndex(5);
						ImGui::Text("%u", member.iKills);
					}

					ImGui::EndTable();
				}
			}

			ImGui::EndTabItem();
		}

		// 판단 2. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem("AI behavior guide"))
		{
			ImGui::TextWrapped(
				"All five mercenary classes use their own available skills from the active Server gameplay catalog. Range, stance, cooldown and resources determine which skills can be used.");
			ImGui::Separator();
			ImGui::PushTextWrapPos(0.f);
			ImGui::BulletText(
				"Targets: living opponents in this match, with distance, HP, ally pressure and line of sight considered.");
			ImGui::BulletText(
				"Defense: observed attack danger, walkable escape routes, authored dodge motion and stand-up skills.");
			ImGui::BulletText(
				"Attack: weighted valid skills, native combo / hold input windows, and tactical awakening opportunities.");
			ImGui::BulletText(
				"Recovery: brief retreats under pressure, then re-engagement; the Server keeps normal skill admission.");
			ImGui::PopTextWrapPos();
			ImGui::Separator();
			ImGui::TextWrapped(
				"These are the implemented policy rules. The current protocol supplies roster, phase, score and HP; it does not supply a live AI target, candidate scores or decision reasons.");
			ImGui::TextWrapped(
				"Colosseum has no exposed AI tuning Save / Apply contract. Waterpang settings and DimensionMaster Guide dialogue are edited in their separate tools.");
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}

	ImGui::End();
}

// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MaharakaAI
// false 값을 m_interaction에 기록한다.
bool CMaharakaAITool::Consume_InteractionRequest()
{
	const bool result = m_interaction;

	m_interaction = false;

	return result;
}

// 대표 호출 위치 · CMaharakaAITool::Render
// AI 조정 초안이 있을 때 서버 기준값과 현재 편집 값을 비교해 미저장 변경 여부를 판정한다.
bool CMaharakaAITool::Is_Dirty() const
{
	return m_hasDraft && !SameValues(m_base, m_draft);
}

// 대표 호출 위치 · CMaharakaAITool::Render
// iRevision 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool CMaharakaAITool::Is_Stale() const
{
	return !m_hasServer || m_base.iRevision != m_server.iRevision || !SameValues(m_base, m_server);
}

// 대표 호출 위치 · CMaharakaAITool::Open
// operation 값을 m_operation에 기록한다. request.iRequestSequence 값을 m_pending에 대응시켜 기록한다.
void CMaharakaAITool::Submit(const MAHARAKA_AI_OPERATION operation)
{
	if (!m_active || m_pending || !m_sink)
	{
		return;
	}

	if (operation != MAHARAKA_AI_OPERATION::GET && (!m_hasDraft || Is_Stale() || !Is_Valid_MaharakaAITuning(m_draft)))
	{
		m_status = "Refresh and review the draft and its revision before applying. Draft preserved.";
		return;
	}

	C2S_MAHARAKA_AI_TUNING request{};

	// 판단 1. 요청 일련번호 0은 비어 있는 상태와 구별할 수 없다. 정수 순환으로 0이 나오면 건너뛰고 서버에 보낸다.
	if (0u == ++m_sequence)
	{
		++m_sequence;
	}

	request.iRequestSequence = m_sequence;
	request.iExpectedRevision = m_hasDraft ? m_base.iRevision : 0u;
	request.eOperation = operation;
	request.Tuning = m_draft;

	if (!m_sink->Request_MaharakaAITuning(request))
	{
		m_status = "Request was not sent. Check the Maharaka Server connection; draft preserved.";
		return;
	}

	m_pending = request.iRequestSequence;
	m_operation = operation;
	m_submittedAt = std::chrono::steady_clock::now();
	m_status = operation == MAHARAKA_AI_OPERATION::GET ? "Reading active settings from the Server..."
													   : "Server Apply pending...";
}

// 호출 위치 · CMaharakaAITool::Render
// m_server.iRevision 값을 m_draft.iRevision에 대응시켜 기록한다.
void CMaharakaAITool::Rebase_Draft()
{
	if (!m_hasServer || !m_hasDraft || m_pending)
	{
		return;
	}

	const auto merge = [&](auto member)
	{
		if (m_draft.*member == m_base.*member)
		{
			m_draft.*member = m_server.*member;
		}
	};

	merge(&MAHARAKA_AI_TUNING::iBotCount);
	merge(&MAHARAKA_AI_TUNING::iDecisionTicks);
	merge(&MAHARAKA_AI_TUNING::iMoveRetargetTicks);
	merge(&MAHARAKA_AI_TUNING::iSkillIntervalTicks);
	merge(&MAHARAKA_AI_TUNING::fTargetRangeM);
	merge(&MAHARAKA_AI_TUNING::fMoveProbability);
	merge(&MAHARAKA_AI_TUNING::fAggression);
	merge(&MAHARAKA_AI_TUNING::fKnockbackRangeM);
	merge(&MAHARAKA_AI_TUNING::iKnockbackMs);
	m_base = m_server;
	m_draft.iRevision = m_server.iRevision;
	m_status = "Rebased onto the observed Server revision. Edited fields kept; review before applying.";
}

// 로컬 Data를 다시 읽는 것은 사용자가 명시적으로 선택할 때만 기존 초안을 대체한다.
void CMaharakaAITool::Load_LocalSource()
{
	try
	{
		m_draft = m_source.Load(m_localSource);
		m_base = m_hasServer ? m_server : m_draft;
		m_hasServerBase = m_hasServer;
		m_hasDraft = true;
		m_sourceStatus = "Loaded this editor PC's Data/AI/MaharakaWaterpangAI.json.";
	}
	catch (const exception& error)
	{
		m_sourceStatus = error.what();
	}
}

// 로컬 저장의 성공·실패와 관계없이 서버 메모리는 독립적인 Apply 명령에서만 변경한다.
void CMaharakaAITool::Save_LocalSource()
{
	try
	{
		m_draft = m_source.Save(m_draft);
		m_sourceStatus =
			"Local source is current on this editor PC. Source revision " + std::to_string(m_draft.iRevision) + ".";
	}
	catch (const exception& error)
	{
		m_sourceStatus = error.what();
	}
}

NS_END
