#include "SequenceViewerCatalog.h"
#include "Client_StdDefines.h"
#include "ActionWorkbenchSessions.h"
#include "KoukuSaydonBossTool.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include "Loading_MapCatalog.h"
#include "ProjectDataRoot.h"
#include "WorldGameplayDocument.h"
#include <cctype>

NS_BEGIN(Client)

const char* const CSequenceViewerCatalog::AREAS[2] = {"LV_LUT_MIDNIGHTC_ED", "LV_LUT_HEARTRB_ED"};
const char* const CSequenceViewerCatalog::AREA_NAMES[2] = {"쿠크세이튼", "발탄"};

// 선택 문자열 field를 복사한다. 누락·다른 타입은 빈 문자열이며 원본 JSON을 변경하지 않는다.
// 호출 위치 · CSequenceViewerCatalog::Reload
static string JsonText(const DATA_JSON_VALUE& value, const char* key)
{
	const auto* field = value.Find(key);

	return field && field->Is_String() ? field->Get_String() : string{};
}

// 표시용으로 Mario 1~4 식별자를 분류하고 나머지는 Area 이름을 사용한다. 실제 실행 대상 ID는 바꾸지 않는다.
// 호출 위치 · CSequenceViewerCatalog::Reload
static string LocationName(const string& id, const int area)
{
	const auto key = CSequenceViewerCatalog::SearchText(id);

	for (int stage = 1; stage <= 4; ++stage)
	{
		if (key.find("mario" + std::to_string(stage)) != string::npos ||
			key.find("mario_m" + std::to_string(stage)) != string::npos)
		{
			return std::to_string(stage) + "마리오";
		}
	}

	return CSequenceViewerCatalog::AREA_NAMES[area];
}

// 알려진 소수 연출 이름에 한글 설명을 붙인다.
// 호출 위치 · CSequenceViewerCatalog::Reload
static string FriendlyName(const string& name)
{
	// 판단 1. 원본 이름과 stable ID를 대체하는 저장 계약은 아니다.
	const auto key = CSequenceViewerCatalog::SearchText(name);

	if (key == "paper_2")
	{
		return "종이무대 펼침 | " + name;
	}

	if (key == "lever_on")
	{
		return "레버 당기기 | " + name;
	}

	if (key == "lever_off")
	{
		return "레버 되돌리기 | " + name;
	}

	return name;
}

// Debug 패널 최초 열기·Refresh에서 두 Area의 trigger·연출·보스 패턴 목록을 다시 만든다.
// 종류별 읽기 실패는 해당 이전 행을 보존하며, 표시 이름 실패는 원본 ID를 사용할 수 있게 격리한다.
// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Refresh
void CSequenceViewerCatalog::Reload(ISequenceViewerCommands& commands, CActionWorkbenchSessions& workbenches)
{
	DATA_JSON_VALUE labels;
	string labelsError;
	auto labelsPath = CMapAssetCatalog::Get_MapAuthoringRoot() / "SequenceViewer.labels.json";
	error_code labelsFileError;

	if (!std::filesystem::is_regular_file(labelsPath, labelsFileError))
	{
		labelsPath = CMapAssetCatalog::Get_MapDataRoot().parent_path() / "World" / "SequenceViewer.labels.json";
	}

	if (std::filesystem::is_regular_file(labelsPath, labelsFileError))
	{
		const auto size = std::filesystem::file_size(labelsPath, labelsFileError);
		ifstream stream(labelsPath, std::ios::binary);

		if (labelsFileError || size > 1024u * 1024u || !stream ||
			!CDataJson::Parse(string(std::istreambuf_iterator<char>(stream), {}), labels, labelsError) ||
			JsonText(labels, "schema") != "lostark.sequence-viewer-labels" || !labels.Find("formatVersion") ||
			!labels.Find("formatVersion")->Is_Number() || labels.Find("formatVersion")->Get_Number() != 1.0 ||
			!labels.Find("entries") || !labels.Find("entries")->Is_Array())
		{
			labels = {};
			labelsError = "표시 이름 파일 오류: 원본 ID로 표시합니다. " + labelsError;
		}
	}

	// 판단 1. Area마다 지역 목록에 종류별 결과를 모아 교체한다. 한 종류의 실패 때문에 정상인 다른 종류까지 버리지 않는다.
	for (int area = 0; area < 2; ++area)
	{
		vector<SEQUENCE_VIEWER_ROW> staged;
		string report, error;
		CWorldGameplayDocument gameplay;
		auto path = CProjectDataRoot::Resolve(std::filesystem::path(L"Worlds") / AREAS[area] / L"Gameplay.world.json");
		error_code sourceError;

		if (!std::filesystem::is_regular_file(path, sourceError))
		{
			path = CMapAssetCatalog::Get_MapDataRoot().parent_path() / "World" /
				   (string(AREAS[area]) + ".viewer.world.json");
		}

		if (gameplay.Load(path, AREAS[area], error))
		{
			// 판단 1-1. staged에 넣을 값은 gameplay.Get_Placements()의 각 항목에서 가져온다.
			for (const auto& trigger : gameplay.Get_Placements())
			{
				if (trigger.eKind != WORLD_PLACEMENT_KIND::TRIGGER_BOX)
				{
					continue;
				}

				SEQUENCE_VIEWER_ROW row;
				row.id = trigger.placementId;
				row.name = trigger.placementId;
				row.location = LocationName(row.id, area);
				row.position = trigger.position;
				row.hasPosition = true;
				row.enabled = trigger.isEnabled;

				if (trigger.triggerEvents.size() != 1)
				{
					row.enabled = false;
					row.error = "지원되는 동작 한 개가 필요합니다.";
				}
				else
				{
					const auto& event = trigger.triggerEvents.front();

					switch (event.eKind)
					{
					case WORLD_TRIGGER_EVENT_KIND::PLAY_SEQUENCE:
						row.action = "연출 재생";
						row.sequenceId = event.targetId;
						break;
					case WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER:
						row.action = "플레이어 이동 / 점프";
						break;
					case WORLD_TRIGGER_EVENT_KIND::CHANGE_LEVEL:
						row.action = "다른 맵으로 이동";
						break;
					case WORLD_TRIGGER_EVENT_KIND::ACTIVATE_SPAWN_GROUP:
						row.action = "몬스터 그룹 소환";
						break;
					case WORLD_TRIGGER_EVENT_KIND::ACTIVATE_ENCOUNTER:
						row.action = "보스 전투 활성화";
						break;
					case WORLD_TRIGGER_EVENT_KIND::CLAIM_CARD_MAZE_TELESCOPE:
						row.action = "카드미로 망원경 (망치 타격)";
						break;
					default:
						row.enabled = false;
						row.error = "지원하지 않는 트리거 동작";
						break;
					}

					row.related = event.targetId;
				}

				if (!trigger.isEnabled)
				{
					row.error = "저작 데이터에서 비활성화되어 있습니다.";
				}

				staged.push_back(std::move(row));
			}
		}
		else
		{
			report = "트리거 읽기 실패 (이전 목록 유지): " + error;

			for (const auto& previous : m_SequenceViewerRows[area])
			{
				if (previous.kind == 0)
				{
					staged.push_back(previous);
				}
			}
		}

		// 이 문서는 조회 목록만 구성한다. 실제 재생 가능 여부는 기존 player와 Server가 다시 검증한다.
		auto sequencePath = CProjectDataRoot::Resolve(
			std::filesystem::path("Maps/Authoring") / AREAS[area] / (string(AREAS[area]) + ".worldsequences.json"));
		error_code ec;
		const bool authoring = std::filesystem::is_regular_file(sequencePath, ec);

		if (!authoring)
		{
			sequencePath = CMapAssetCatalog::Get_MapDataRoot() / (string(AREAS[area]) + ".worldsequences.json");
		}

		bool sequencesLoaded = false;

		if (authoring || std::filesystem::is_regular_file(CRuntimeDocument::Get_MapLayerPath(sequencePath), ec))
		{
			DATA_JSON_VALUE document;
			bool parsed = false;

			if (authoring)
			{
				const auto bytes = std::filesystem::file_size(sequencePath, ec);
				ifstream input(sequencePath, std::ios::binary);

				if (!ec && bytes <= 16u * 1024u * 1024u && input)
				{
					const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
					parsed = CDataJson::Parse(text, document, error);
				}
			}
			else
			{
				parsed = CRuntimeDocument::Load_MapLayer(sequencePath, document);

				if (!parsed)
				{
					error = "게시된 월드 시퀀스의 바이너리가 올바르지 않습니다.";
				}
			}

			if (parsed && JsonText(document, "areaId") == AREAS[area] && document.Find("instances") &&
				document.Find("instances")->Is_Array() && document.Find("templates") &&
				document.Find("templates")->Is_Array())
			{
				unordered_map<string, string> names;
				sequencesLoaded = true;

				for (const auto& item : document.Find("templates")->Get_Array())
				{
					names.emplace(JsonText(item, "sequenceId"), FriendlyName(JsonText(item, "displayName")));
				}

				for (const auto& item : document.Find("instances")->Get_Array())
				{
					SEQUENCE_VIEWER_ROW row;
					row.kind = 1;
					row.id = JsonText(item, "instanceId");
					row.sequenceId = row.id;

					const auto found = names.find(JsonText(item, "templateId"));
					row.name = found == names.end() ? row.id : found->second;
					row.location = LocationName(row.id, area);
					row.action = "맵 연출 재생";

					const auto* enabled = item.Find("enabled");
					row.enabled = enabled && enabled->Is_Boolean() && enabled->Get_Boolean() && found != names.end();

					if (!row.enabled)
					{
						row.error = "비활성화되었거나 템플릿 연결이 없습니다.";
					}

					for (const auto& trigger : staged)
					{
						if (trigger.kind == 0 && trigger.sequenceId == row.id)
						{
							if (!row.hasPosition)
							{
								row.position = trigger.position;
								row.location = trigger.location;
								row.hasPosition = true;
							}

							if (!row.related.empty())
							{
								row.related += ", ";
							}

							row.related += trigger.id;
						}
					}

					if (row.related.empty())
					{
						row.related = "연결된 트리거 없음 (시퀀스 단독 재생)";
					}

					staged.push_back(std::move(row));
				}
			}
			else
			{
				report += "\n시퀀스 읽기 실패: " + error;
			}
		}

		if (!sequencesLoaded)
		{
			for (const auto& previous : m_SequenceViewerRows[area])
			{
				if (previous.kind == 1)
				{
					staged.push_back(previous);
				}
			}
		}

		if (area == 1)
		{
			const auto options = commands.Read_SequenceViewerValtanOptions();

			for (size_t i = 0; i < options.ids.size(); ++i)
			{
				SEQUENCE_VIEWER_ROW row;
				row.kind = 2;
				row.id = options.ids[i];
				row.name = options.labels[i];
				row.location = "발탄 보스 아레나";
				row.action = "서버 보스 패턴 / 연출";
				staged.push_back(std::move(row));
			}
		}
		else
		{
			workbenches.Ensure_KoukuBoss();

			if (!workbenches.KoukuBoss()->Reload(error))
			{
				report += "\n쿠크 보스 목록: " + error;
			}

			for (const auto& pattern : workbenches.KoukuBoss()->Get_ProductPatterns())
			{
				SEQUENCE_VIEWER_ROW row;
				row.kind = 2;
				row.id = pattern.strPatternId;
				row.name = pattern.strDisplayName;
				row.location = pattern.strCategory;
				row.action = "서버 보스 패턴 / 연출";
				row.error = pattern.strLoadError;
				row.enabled = row.error.empty();
				staged.push_back(std::move(row));
			}
		}

		// 판단 1-2. 선택적 표시 이름은 kind와 stable targetId가 함께 맞는 행만 바꾼다. 실행 identity는 유지한다.
		if (const auto* entries = labels.Find("entries"))
		{
			for (const auto& label : entries->Get_Array())
			{
				if (JsonText(label, "areaId") != AREAS[area])
				{
					continue;
				}

				const auto kind = JsonText(label, "kind");
				const int kindIndex = kind == "trigger" ? 0 : kind == "sequence" ? 1 : kind == "pattern" ? 2 : -1;

				for (auto& row : staged)
				{
					if (row.kind == kindIndex && row.id == JsonText(label, "targetId"))
					{
						const auto name = JsonText(label, "displayName"), location = JsonText(label, "location");

						if (!name.empty())
						{
							row.name = name;
						}

						if (!location.empty())
						{
							row.location = location;
						}
					}
				}
			}
		}

		if (!labelsError.empty())
		{
			report += "\n" + labelsError;
		}

		if (report.empty() || !staged.empty())
		{
			m_SequenceViewerRows[area] = std::move(staged);
		}

		m_SequenceViewerLoadStatus[area] = report;
	}
}

// 검색용 복사본의 ASCII 영문만 접는다. 한글 UTF-8 bytes는 보존한다.
// 대표 호출 위치 · FriendlyName
string CSequenceViewerCatalog::SearchText(string value)
{
	// 판단 1. 128 미만의 ASCII만 변환하므로 UTF-8 한글을 이루는 상위 bytes는 바뀌지 않는다.
	for (auto& ch : value)
	{
		if (static_cast<unsigned char>(ch) < 128)
		{
			ch = static_cast<char>(std::tolower(ch));
		}
	}

	return value;
}

NS_END
