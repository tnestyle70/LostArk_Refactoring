#include "ColosseumMatchView.h"
#include "Client_StdDefines.h"
#include "Camera_Free.h"
#include "Character.h"
#include "ClientReplication.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "UILayoutRuntime.h"
#include "UITextOcclusion.h"
#include "WorldPlayerNameplateView.h"
#include "Network/PacketMessages.h"

using namespace LostArk::Shared;

static constexpr uint64_t VICTORY_CAMERA_OWNER = 0x434F4C4F57494E31ull;
static constexpr double TICKS_PER_SECOND = 30.0;
// 호출 위치 · Number
// row에서 key 필드를 찾는다. 필수 필드가 빠지면 예외로 거부한다.
static const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& row, const char* key)
{
	const auto* value = row.Find(key);

	// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
	if (!value)
	{
		throw runtime_error(string("missing field: ") + key);
	}

	return *value;
}
// 호출 위치 · CColosseumMatchView::IMPLEMENTATION::Load_Document (maximum에 staged.duration 전달)
// key로 지정한 JSON 값을 숫자 형식으로 읽는다.
static float Number(const DATA_JSON_VALUE& row, const char* key, double minimum, double maximum)
{
	const auto& value = Field(row, key);

	if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < minimum ||
		value.Get_Number() > maximum)
	{
		throw runtime_error(string("invalid number: ") + key);
	}

	return static_cast<float>(value.Get_Number());
}
// 호출 위치 · Vector
// key로 지정한 JSON 값을 배열 형식으로 읽는다.
static const DATA_JSON_VALUE::ARRAY& Array(const DATA_JSON_VALUE& row, const char* key)
{
	const auto& value = Field(row, key);

	if (!value.Is_Array())
	{
		throw runtime_error(string("invalid array: ") + key);
	}

	return value.Get_Array();
}
// 호출 위치 · CColosseumMatchView::IMPLEMENTATION::Load_Document (반환값을 forward에 저장)
// 입력 JSON 값을 숫자 형식으로 읽는다.
static float3_t Vector(const DATA_JSON_VALUE& row, const char* key)
{
	const auto& values = Array(row, key);

	if (values.size() != 3u)
	{
		throw runtime_error("vector must have three coordinates");
	}

	float3_t result;
	float* out[] = {&result.x, &result.y, &result.z};

	for (size_t i = 0; i < 3u; ++i)
	{
		// 판단 1. 좌표는 정확히 세 개의 유한한 숫자로 복원한다. 원소 수가 맞더라도 NaN이나 다른 JSON 타입은 좌표 성분으로 사용할 수 없다.
		if (!values[i].Is_Number() || !std::isfinite(values[i].Get_Number()) ||
			std::abs(values[i].Get_Number()) > 100000.0)
		{
			throw runtime_error("invalid vector coordinate");
		}

		*out[i] = static_cast<float>(values[i].Get_Number());
	}

	return result;
}
// 호출 위치 · CColosseumMatchView::IMPLEMENTATION::Apply_Camera (a에 a.eye 전달)
// 두 3차원 값의 각 축 사이를 같은 보간 계수 t로 선형 보간한다.
static float3_t Lerp(const float3_t& a, const float3_t& b, float t)
{
	return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}
// 대표 호출 위치 · CColosseumMatchView::IMPLEMENTATION::Slot_Text
// text가 비어 있는 경우 이 단계에서 반환한다. 입력 pixels와 scale를 UILabelFont::Resolve에 전달한다.
static void Text(
	const wstring& text, float centerX, float topY, float pixels, const float4_t& color, float maxWidth = 0.f)
{
	// 판단 1. Resolve 호출에 필요한 text의 조건을 먼저 확인한다. text.empty()인 경우에는 이 호출을 끝낸다.
	if (text.empty())
	{
		return;
	}

	auto& game = CGameInstance::Get();

	float scale = 1.f;
	const auto font = UILabelFont::Resolve(TEXT("Font_YG760"), pixels, scale);
	const auto size = game.Measure_Text(font, text.c_str());

	if (maxWidth > 0.f && size.x * scale > maxWidth)
	{
		scale = maxWidth / size.x;
	}

	const float2_t position(std::round(centerX - size.x * scale * .5f), std::round(topY));
	game.Draw_Text(
		font,
		text.c_str(),
		float2_t(position.x + 1.f, position.y + 1.f),
		XMVectorSet(0.f, 0.f, 0.f, color.w),
		0.f,
		float2_t(),
		scale);
	game.Draw_Text(font, text.c_str(), position, XMLoadFloat4(&color), 0.f, float2_t(), scale);
}

// CColosseumMatchView가 투기장 경기 표시를 준비하고 Sample_Presentation에서 읽는 슬롯 배치와 재생 상태를 보관한다.
struct CColosseumMatchView::IMPLEMENTATION
{
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Capture_Rects에서 id 필드에 값을 기록한다.
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Update_Combat에서 id 값을 읽는다.
	struct RECT
	{
		string id;
		float x, y, width, height;
	};
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Load_Document에서 eye·forward 필드에 값을 기록한다.
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Apply_Camera에서 eye·forward 값을 읽는다.
	struct KEY
	{
		float time = 0.f;
		float3_t eye{}, forward{};
	};
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Load_Document에서 end·start 필드에 값을 기록한다.
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Apply_Camera에서 keys 값을 읽는다.
	struct SHOT
	{
		float start = 0.f, end = 0.f;
		vector<KEY> keys;
	};
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Load_Document에서 alpha·height 필드에 값을 기록한다.
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Load_Document에서 time 값을 읽는다.
	struct TITLE_KEY
	{
		float time = 0.f, x = 0.f, y = 0.f, width = 0.f, height = 0.f, alpha = 0.f;
	};
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Load_Document에서 clip·clipStart 필드에 값을 기록한다.
	struct ACTOR_SLOT
	{
		float3_t position{};
		float yaw = 0.f, clipStart = 0.f;
		string clip;
		bool loop = false;
	};
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Load_Document에서 aspect·bannerDuration 필드에 값을 기록한다.
	// ColosseumMatchView.cpp의 CColosseumMatchView::Sample_Presentation에서 bannerDuration 값을 읽는다.
	struct DOCUMENT
	{
		float bannerDuration = 3475.f, duration = 0.f, returnFade = 0.f;
		float fovX = 0.f, aspect = 2.35f;
		vector<pair<float, float>> fade;
		vector<SHOT> shots;
		vector<ACTOR_SLOT> actors;
		array<vector<TITLE_KEY>, 3> titles;
		array<float, 3> bannerDurations{};
	};
	// ColosseumMatchView.cpp의 CColosseumMatchView::IMPLEMENTATION::Build_Actors에서 character·id 필드에 값을 기록한다.
	// ColosseumMatchView.cpp의 CColosseumMatchView::Sample_Presentation에서 character 값을 읽는다.
	struct ACTOR
	{
		weak_ptr<CCharacter> character;
		NET_ENTITY_ID id = INVALID_NET_ENTITY_ID;
		wstring name;
		bool winner = false, previouslySuppressed = false, clipFailed = false;
		size_t slot = 0;
	};

	// CColosseumMatchView::IMPLEMENTATION가 combatText의 원소로 보관한다. 한 원소에는 slot, text 값이 함께 들어간다.
	struct COMBAT_TEXT
	{
		string slot;
		wstring text;
		float pixels;
		float4_t color;
	};
	vector<COMBAT_TEXT> combatText;
	unique_ptr<CUILayoutRuntime> hud, result, bars, combat;
	weak_ptr<CCamera_Free> camera;
	vector<RECT> hudRects, resultRects, combatRects;
	bool combatReady = false;
	vector<ACTOR> actors;
	DOCUMENT document;
	S2C_COLOSSEUM_MATCH_STATE state;
	string status;
	bool documentReady = false, uiReady = false, cinematic = false, returnIntent = false;
	bool showHud = false, showReturn = false, showingActors = false;
	float resultMs = 0.f, sceneMs = 0.f;
	float returnRequestCooldown = 0.f;
	double serverTick = 0.0;
	uint64_t matchId = 0;
	uint8_t localTeam = COLOSSEUM_DRAW_TEAM;
	string bannerId;
#ifdef _DEBUG
	DEBUG_PREVIEW debugPreview = DEBUG_PREVIEW::NONE;
	float debugClockMs = 0.f;
	bool debugPaused = false;
#endif

	// 대표 호출 위치 · CColosseumMatchView::Initialize
	// 진단 상태에 원인을 저장하고 투기장 경기 표시용 접두사를 붙여 디버그 출력에 남긴다.
	void Diagnose(const string& message)
	{
		status = message;
		OutputDebugStringA(("[Colosseum.MatchView] " + message + "\n").c_str());
	}
	// 호출 위치 · CColosseumMatchView::Initialize
	// path 경로를 바이너리 스트림 input으로 열어 읽는다.
	bool Load_Document()
	{
		try
		{
			const auto path = CProjectDataRoot::Resolve(L"Camera/ColosseumVictory.cutscene.json");

			if (std::filesystem::file_size(path) > 8u * 1024u * 1024u)
			{
				throw runtime_error("victory document exceeds 8 MiB");
			}

			ifstream input(path, std::ios::binary);
			ostringstream bytes;
			bytes << input.rdbuf();
			DATA_JSON_VALUE root;
			string error;

			if (!input || !CDataJson::Parse(bytes.str(), root, error))
			{
				throw runtime_error("victory parse failed: " + error);
			}

			const auto& schema = Field(root, "schema");

			// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!schema.Is_String() || schema.Get_String() != "lostark.colosseum-victory-cutscene" ||
				Number(root, "formatVersion", 1, 1) != 1.f)
			{
				throw runtime_error("unsupported victory schema");
			}

			DOCUMENT staged;
			staged.bannerDuration = Number(root, "bannerDurationMs", 100, 10000);
			staged.duration = Number(root, "durationMs", 100, 60000);
			staged.returnFade = Number(root, "returnFadeMs", 0, 5000);
			staged.fovX = Number(root, "fovXDegrees", 20, 150);
			staged.aspect = Number(root, "letterboxAspect", 1, 4);

			const auto& titleTracks = Field(root, "bannerTitles");
			const char* titleNames[] = {"Victory", "Defeat", "Draw"};

			for (size_t index = 0; index < staged.titles.size(); ++index)
			{
				const auto& track = Field(titleTracks, titleNames[index]);
				const float frameRate = Number(track, "frameRate", 1, 120);

				// 판단 2. keys에 넣을 값은 Array(track, "keys")의 각 항목에서 가져온다.
				for (const auto& row : Array(track, "keys"))
				{
					TITLE_KEY key;
					key.time = Number(row, "timeMs", 0, 10000);
					key.x = Number(row, "x", -1280, 2560);
					key.y = Number(row, "y", -720, 1440);
					key.width = Number(row, "width", 1, 1280);
					key.height = Number(row, "height", 1, 720);
					key.alpha = Number(row, "alpha", 0, 1);
					auto& keys = staged.titles[index];

					if ((keys.empty() && key.time != 0.f) || (!keys.empty() && key.time <= keys.back().time))
					{
						throw runtime_error("unordered result title track");
					}

					keys.push_back(key);
				}

				if (staged.titles[index].empty())
				{
					throw runtime_error("empty result title track");
				}

				staged.bannerDurations[index] = staged.titles[index].back().time + 1000.f / frameRate;
				// Keep the final Defeat/Draw frame and one common ceremony start for all peers.
				staged.bannerDuration = (std::max)(staged.bannerDuration, staged.bannerDurations[index]);
			}

			for (const auto& row : Array(root, "fade"))
			{
				const float time = Number(row, "timeMs", 0, staged.duration);

				if (!staged.fade.empty() && time <= staged.fade.back().first)
				{
					throw runtime_error("unordered victory fade");
				}

				staged.fade.emplace_back(time, Number(row, "value", 0, 1));
			}

			for (const auto& row : Array(root, "shots"))
			{
				SHOT shot;
				shot.start = Number(row, "startMs", 0, staged.duration);
				shot.end = Number(row, "endMs", 0, staged.duration);

				const auto forward = Vector(row, "forward");

				// 판단 3. staged.shots에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
				if (shot.end <= shot.start ||
					(staged.shots.empty() ? shot.start != 0.f : std::abs(shot.start - staged.shots.back().end) > .1f))
				{
					throw runtime_error("victory shots have a gap/overlap");
				}

				for (const auto& keyRow : Array(row, "keys"))
				{
					KEY key;
					key.time = Number(keyRow, "timeMs", shot.start, shot.end);
					key.eye = Vector(keyRow, "eye");
					key.forward = keyRow.Find("forward") ? Vector(keyRow, "forward") : forward;

					const float length2 =
						key.forward.x * key.forward.x + key.forward.y * key.forward.y + key.forward.z * key.forward.z;

					if (length2 < .001f || (!shot.keys.empty() && key.time <= shot.keys.back().time))
					{
						throw runtime_error("invalid victory camera key");
					}

					shot.keys.push_back(key);
				}

				if (shot.keys.empty() || shot.keys.front().time != shot.start)
				{
					throw runtime_error("victory shot has no initial key");
				}

				staged.shots.push_back(std::move(shot));
			}

			for (const auto& row : Array(root, "actors"))
			{
				ACTOR_SLOT actor;
				actor.position = Vector(row, "position");
				actor.yaw = Number(row, "yawDegrees", -720, 720);
				actor.clipStart = Number(row, "clipStartMs", 0, staged.duration);

				const auto& clip = Field(row, "clipName");
				const auto& loop = Field(row, "loop");

				if (!clip.Is_String() || clip.Get_String().empty() || !loop.Is_Boolean())
				{
					throw runtime_error("invalid exact victory animation binding");
				}

				actor.clip = clip.Get_String();
				actor.loop = loop.Get_Boolean();
				staged.actors.push_back(std::move(actor));
			}

			if (staged.fade.empty() || staged.shots.empty() || staged.actors.size() != 4u ||
				std::abs(staged.shots.back().end - staged.duration) > .1f)
			{
				throw runtime_error("incomplete victory document");
			}

			document = std::move(staged);
			return true;
		}
		catch (const exception& e)
		{
			Diagnose(e.what());
			return false;
		}
	}
	// 호출 위치 · CColosseumMatchView::Initialize
	// rect 항목을 rects 끝에 추가해 수집한 순서를 보존한다.
	static vector<RECT> Capture_Rects(const CUILayoutRuntime& view)
	{
		vector<RECT> rects;

		// 판단 1. rects에 넣을 값은 view.Get_SlotIds()의 각 항목에서 가져온다.
		for (const auto& id : view.Get_SlotIds())
		{
			RECT rect;
			rect.id = id;

			if (view.Get_SlotRect(id, rect.x, rect.y, rect.width, rect.height))
			{
				rects.push_back(rect);
			}
		}

		return rects;
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation (rects에 p.hudRects 전달)
	// viewport.x 값이 0.f 이하인 경우 또는 viewport.y 값이 0.f 이하인 경우 이 단계에서 반환한다. view.Set_SlotRect에 rect.id, rect.y, rect.height를 인자로 전달한다.
	static void Anchor(CUILayoutRuntime& view, const vector<RECT>& rects)
	{
		const auto viewport = CGameInstance::Get().Get_ViewportSize();

		if (viewport.x <= 0.f || viewport.y <= 0.f)
		{
			return;
		}

		const float xScale = (viewport.y / 720.f) * (1280.f / viewport.x);

		// 판단 1. rects에는 개별 적용 대상이 들어 있다. Set_SlotRect 호출은 그 목록에서 꺼낸 항목마다 수행한다.
		for (const auto& rect : rects)
		{
			view.Set_SlotRect(rect.id, 640.f + (rect.x - 640.f) * xScale, rect.y, rect.width * xScale, rect.height);
		}
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation
	// viewport.x 값이 0.f 이하인 경우 또는 viewport.y 값이 0.f 이하인 경우 이 단계에서 반환한다.
	void Update_Combat(const CClientReplication& replication)
	{
		combatText.clear();

		// 판단 1. combat의 멤버 Set_AllSlotsVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!combat)
		{
			return;
		}

		combat->Set_AllSlotsVisible(false);

		if (!showHud || !combatReady)
		{
			return;
		}

		const auto viewport = CGameInstance::Get().Get_ViewportSize();

		if (viewport.x <= 0.f || viewport.y <= 0.f)
		{
			return;
		}

		const float xScale = (viewport.y / 720.f) * (1280.f / viewport.x);

		for (const auto& rect : combatRects)
		{
			const bool left = rect.id.rfind("Left", 0) == 0;
			combat->Set_SlotRect(
				rect.id,
				left ? rect.x * xScale : 1280.f - (1280.f - rect.x) * xScale,
				rect.y,
				rect.width * xScale,
				rect.height);
		}

		vector<REPLICATED_PLAYER_VIEW> players;
		replication.Collect_PlayerViews(players);

		const float4_t white(1.f, 1.f, 1.f, 1.f), gold(1.f, .85f, .3f, 1.f);

		// 판단 2. combatText에 넣을 값은 state.Participants의 각 항목에서 가져온다.
		for (const auto& row : state.Participants)
		{
			if (!row.bParticipant || row.iTeam > 1u || row.iArrivalIndex >= MAX_COLOSSEUM_COMBAT_PLAYERS)
			{
				continue;
			}

			const string prefix =
				string(row.iTeam == 0u ? "Left" : "Right") + std::to_string(row.iArrivalIndex / 2u) + "_";
			const auto player = std::find_if(
				players.begin(),
				players.end(),
				[&](const auto& item)
				{
					return item.iPlayerId == row.iPlayerId && item.iNetEntityId == row.iNetEntityId;
				});
			const auto health = player != players.end() ? replication.Get_PlayerHealth().Find(row.iNetEntityId)
														: REPLICATED_PLAYER_HEALTH{};
			wstring name = L"...";

			// 판단 2-1. player가 players의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (player != players.end())
			{
				(void)CWorldPlayerNameplateView::Try_ConvertUtf8(player->strNickname, name);
			}

			for (const char* part : {"BG", "HP", "Frame"})
			{
				combat->Set_SlotVisible(prefix + part, true);
			}

			combat->Set_SlotFillRatio(prefix + "HP", std::clamp(health.Get_Ratio(), 0.f, 1.f));

			const bool local = player != players.end() && player->isLocal;
			combatText.push_back({prefix + "Name", name, 11.f, local ? gold : white});
			combatText.push_back({prefix + "Number", std::to_wstring(row.iArrivalIndex / 2u + 1u), 15.f, white});
			combatText.push_back({prefix + "Kills", std::to_wstring(row.iKills) + L"\xD0AC", 12.f, white});

			const wstring hp = !health.hasSnapshot ? L"..."
							   : health.iCurrentHp == 0u
								   ? L"\xC0AC\xB9DD"
								   : std::to_wstring(health.iCurrentHp) + L" / " + std::to_wstring(health.iMaximumHp);

			combatText.push_back({prefix + "Health", hp, 10.f, white});
		}

		size_t slot = 0u;

		for (auto it = state.RecentKills.rbegin(); it != state.RecentKills.rend() && slot < 3u; ++it)
		{
			const double age = serverTick - static_cast<double>(it->iServerTick);

			if (age < 0.0 || age >= 6.0 * TICKS_PER_SECOND)
			{
				continue;
			}

			const string prefix = "Feed" + std::to_string(slot++) + "_";
			const bool red = it->iKillerTeam == 0u;
			combat->Set_SlotVisible(prefix + "BG", true);
			combat->Set_SlotVisible(prefix + (red ? "Red" : "Blue"), true);
			combat->Set_SlotVisible(prefix + (red ? "RedIcon" : "BlueIcon"), true);
			wstring killer, victim;
			(void)CWorldPlayerNameplateView::Try_ConvertUtf8(it->strKillerNickname, killer);
			(void)CWorldPlayerNameplateView::Try_ConvertUtf8(it->strVictimNickname, victim);
			combatText.push_back({prefix + "Killer", killer, 12.f, white});
			combatText.push_back({prefix + "Victim", victim, 12.f, white});
		}
	}
	// 대표 호출 위치 · CColosseumMatchView::IMPLEMENTATION::End_Camera
	// 콜로세움 연출 배우의 포즈·애니메이션 덮어쓰기를 해제해 원래 표시 억제 상태로 돌리고 배우 목록을 비운다.
	void Clear_Actors()
	{
		for (auto& actor : actors)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const auto character = actor.character.lock())
			{
				character->Clear_CutscenePoseOverride();
				character->Clear_CutsceneAnimation();
				character->Set_CinematicPresentationSuppressed(actor.previouslySuppressed);
			}
		}

		actors.clear();
		showingActors = false;
	}
	// 대표 호출 위치 · CColosseumMatchView::Update
	// 승리 카메라의 연출 소유권과 배우 재생을 정리하고 시네마틱 플래그와 화면 레터박스를 해제한다.
	void End_Camera()
	{
		Clear_Actors();

		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto activeCamera = camera.lock())
		{
			(void)activeCamera->End_PresentationOverride(VICTORY_CAMERA_OWNER);
		}

		cinematic = false;

		if (bars)
		{
			bars->Set_AllSlotsVisible(false);
		}
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation
	// players에서 iNetEntityId 값이 participant.iNetEntityId와 일치하는 항목을 찾는다.
	void Build_Actors(const CClientReplication& replication)
	{
		vector<REPLICATED_PLAYER_VIEW> players;
		replication.Collect_PlayerViews(players);

		auto participants = state.Participants;
		std::erase_if(
			participants,
			[](const auto& row)
			{
				return !row.bParticipant || row.iTeam > 1u || row.iArrivalIndex >= MAX_COLOSSEUM_COMBAT_PLAYERS;
			});
		std::sort(
			participants.begin(),
			participants.end(),
			[](const auto& a, const auto& b)
			{
				return a.iArrivalIndex < b.iArrivalIndex;
			});
		size_t present = 0;
		bool changed = !showingActors;

		for (const auto& participant : participants)
		{
			const auto player = std::find_if(
				players.begin(),
				players.end(),
				[&](const auto& item)
				{
					return item.iNetEntityId == participant.iNetEntityId && item.iPlayerId == participant.iPlayerId;
				});

			if (player == players.end() || player->pCharacter.expired())
			{
				continue;
			}

			++present;

			const auto found = std::find_if(
				actors.begin(),
				actors.end(),
				[&](const auto& actor)
				{
					return actor.id == participant.iNetEntityId && actor.character.lock() == player->pCharacter.lock();
				});

			changed = changed || found == actors.end();
		}

		if (!changed && present == actors.size())
		{
			return;
		}

		Clear_Actors();

		// 판단 1. actors에 넣을 값은 participants의 각 항목에서 가져온다.
		for (const auto& participant : participants)
		{
			const auto it = std::find_if(
				players.begin(),
				players.end(),
				[&](const auto& player)
				{
					return player.iNetEntityId == participant.iNetEntityId && player.iPlayerId == participant.iPlayerId;
				});

			// 판단 1-1. players의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (it == players.end())
			{
				continue;
			}

			const auto character = it->pCharacter.lock();

			// 판단 1-2. character의 멤버 Is_CinematicPresentationSuppressed에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!character)
			{
				continue;
			}

			ACTOR actor;
			actor.character = character;
			actor.id = participant.iNetEntityId;
			actor.winner = participant.iTeam == state.iWinningTeam;
			actor.previouslySuppressed = character->Is_CinematicPresentationSuppressed();

			if (actor.winner)
			{
				actor.slot = participant.iArrivalIndex / 2u;
			}

			(void)CWorldPlayerNameplateView::Try_ConvertUtf8(it->strNickname, actor.name);
			actors.push_back(std::move(actor));
		}

		showingActors = true;
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation
	// actors의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
	bool Has_PresentWinner() const
	{
		return std::any_of(
			actors.begin(),
			actors.end(),
			[&](const auto& actor)
			{
				const auto character = actor.character.lock();

				return actor.winner && actor.slot < document.actors.size() && character && character->Get_Transform();
			});
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation (time에 p.sceneMs 전달)
	float Fade(float time) const
	{
		// 판단 1. time <= document.fade.front().first 조건이 맞는 경우 document.fade.front().second를 반환한다.
		if (time <= document.fade.front().first)
		{
			return document.fade.front().second;
		}

		for (size_t i = 1; i < document.fade.size(); ++i)
		{
			if (time <= document.fade[i].first)
			{
				const auto& a = document.fade[i - 1];
				const auto& b = document.fade[i];

				return a.second + (b.second - a.second) * ((time - a.first) / (b.first - a.first));
			}
		}

		return document.fade.back().second;
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation (time에 p.sceneMs 전달)
	// document.fovX를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
	void Apply_Camera(float time)
	{
		const auto activeCamera = camera.lock();

		// 판단 1. activeCamera의 멤버 Get_AspectRatio에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!activeCamera)
		{
			End_Camera();
			return;
		}

		const SHOT* shot = &document.shots.front();

		for (const auto& candidate : document.shots)
		{
			if (candidate.start <= time)
			{
				shot = &candidate;
			}
		}

		KEY key = shot->keys.front();

		for (size_t i = 1; i < shot->keys.size(); ++i)
		{
			const auto& b = shot->keys[i];

			if (time > b.time)
			{
				key = b;
				continue;
			}

			const auto& a = shot->keys[i - 1];
			const float ratio = std::clamp((time - a.time) / (b.time - a.time), 0.f, 1.f);
			key.eye = Lerp(a.eye, b.eye, ratio);
			key.forward = Lerp(a.forward, b.forward, ratio);
			break;
		}

		const auto look = float3_t(
			key.eye.x + key.forward.x * 10.f,
			key.eye.y + key.forward.y * 10.f,
			key.eye.z + key.forward.z * 10.f);
		const float aspect = (std::max)(.1f, activeCamera->Get_AspectRatio());
		const float fovY =
			XMConvertToDegrees(2.f * std::atan(std::tan(XMConvertToRadians(document.fovX) * .5f) / aspect));

		cinematic = activeCamera->Begin_PresentationOverride(
			VICTORY_CAMERA_OWNER,
			Engine::CCamera::PRESENTATION_PRIORITY::SERVER_CINEMATIC);

		if (cinematic)
		{
			(void)activeCamera->Apply_PresentationPose(VICTORY_CAMERA_OWNER, key.eye, look, fovY);
		}
	}
	// 호출 위치 · CColosseumMatchView::Sample_Presentation (letterbox에 p.cinematic 전달)
	// viewport.x 값이 0.f 이하인 경우 또는 viewport.y 값이 0.f 이하인 경우 이 단계에서 반환한다.
	void Overlay(bool letterbox, float fade)
	{
		// 판단 1. bars의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!bars)
		{
			return;
		}

		const auto viewport = CGameInstance::Get().Get_ViewportSize();

		if (viewport.x <= 0.f || viewport.y <= 0.f)
		{
			return;
		}

		const float height = 360.f * (1.f - (std::min)(1.f, (viewport.x / viewport.y) / document.aspect));
		bars->Set_SlotVisible("Intro_BarTop", letterbox && height > 0.f);
		bars->Set_SlotVisible("Intro_BarBottom", letterbox && height > 0.f);
		bars->Set_SlotRect("Intro_BarTop", 0.f, 0.f, 1280.f, height);
		bars->Set_SlotRect("Intro_BarBottom", 0.f, 720.f - height, 1280.f, height);
		bars->Set_SlotVisible("Intro_Fade", fade > .001f);
		bars->Set_SlotAlpha("Intro_Fade", std::clamp(fade, 0.f, 1.f));
	}
	// 호출 위치 · CColosseumMatchView::Render
	// 입력 id와 x, y를 view.Get_SlotRect에 전달한다. view가 해당 처리를 맡는다.
	void Slot_Text(
		CUILayoutRuntime& view, const char* id, const wstring& text, float pixels, const float4_t& color) const
	{
		float x, y, width, height;
		const auto viewport = CGameInstance::Get().Get_ViewportSize();

		if (viewport.x <= 0.f || viewport.y <= 0.f || !view.Get_SlotRect(id, x, y, width, height))
		{
			return;
		}

		Text(
			text,
			(x + width * .5f) * viewport.x / 1280.f,
			y * viewport.y / 720.f,
			pixels * viewport.y / 720.f,
			color,
			width * viewport.x / 1280.f);
	}
	// 호출 위치 · CColosseumMatchView::Render
	// UILabelFont::Resolve에 scale를 인자로 전달한다.
	void Return_ButtonText() const
	{
		float x, y, width, height;
		auto& game = CGameInstance::Get();

		const auto viewport = game.Get_ViewportSize();

		// 판단 1. Resolve 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (viewport.x <= 0.f || viewport.y <= 0.f || !result->Get_SlotRect("Result_Return", x, y, width, height))
		{
			return;
		}

		const float sx = viewport.x / 1280.f, sy = viewport.y / 720.f;

		// Match the Settings Confirm/Cancel family, 16px/36px ratio and text boost.
		float scale = 1.f;
		const auto font =
			UILabelFont::Resolve(TEXT("Font_YoonGasiIIM"), height * (16.f / 36.f) * 1.15f * (std::min)(sx, sy), scale);
		const wchar_t* text = L"\xBCA0\xB978\xC73C\xB85C \xB3CC\xC544\xAC00\xAE30";
		const auto measured = game.Measure_Text(font, text);
		const float2_t position(
			std::round((x + width * .5f) * sx - measured.x * scale * .5f),
			std::round((y + height * .5f) * sy - measured.y * scale * .5f));

		game.Draw_Text(
			font,
			text,
			{position.x + 1.f, position.y + 1.f},
			XMVectorSet(0.f, 0.f, 0.f, .75f),
			0.f,
			float2_t(),
			scale);

		const float tint = returnRequestCooldown > 0.f ? 120.f / 255.f : 1.f;
		game.Draw_Text(font, text, position, XMVectorSet(tint, tint, tint, 1.f), 0.f, float2_t(), scale);
	}
	// 대표 호출 위치 · CColosseumMatchView::Render
	float Banner_Duration() const
	{
		// 판단 1. 승리·패배 등 배너 ID를 장면 문서의 해당 표시 지속 시간에 대응시킨다. 미등록 배너는 0이다.
		if (bannerId == "Result_Victory")
		{
			return document.bannerDurations[0];
		}

		if (bannerId == "Result_Defeat")
		{
			return document.bannerDurations[1];
		}

		if (bannerId == "Result_Draw")
		{
			return document.bannerDurations[2];
		}

		return 0.f;
	}
	// 호출 위치 · CColosseumMatchView::Render
	// key.alpha 값이 0.f 이하인 경우 이 단계에서 반환한다.
	void Render_BannerTitle(const wstring& title)
	{
		if (!documentReady)
		{
			return;
		}

		const size_t index = bannerId == "Result_Victory" ? 0u : (bannerId == "Result_Defeat" ? 1u : 2u);
		const auto& keys = document.titles[index];
		const auto after = std::upper_bound(
			keys.begin(),
			keys.end(),
			resultMs,
			[](float time, const TITLE_KEY& key)
			{
				return time < key.time;
			});
		const auto& key = after == keys.begin() ? keys.front() : *(after - 1);

		// 판단 1. Get_ViewportSize 호출에 필요한 key의 조건을 먼저 확인한다. key.alpha <= 0.f인 경우에는 이 호출을 끝낸다.
		if (key.alpha <= 0.f)
		{
			return;
		}

		const auto viewport = CGameInstance::Get().Get_ViewportSize();

		if (viewport.x <= 0.f || viewport.y <= 0.f)
		{
			return;
		}

		const float4_t color = index == 1u ? float4_t(1.f, .5f, .4f, key.alpha) : float4_t(.45f, .85f, 1.f, key.alpha);

		Text(
			title,
			(key.x + key.width * .5f) * viewport.x / 1280.f,
			key.y * viewport.y / 720.f,
			30.f * viewport.y / 720.f,
			color);
	}
};

// 직접 호출 · CLevel_Development::Update_ColosseumMatch(Level_Development.cpp)
// 입력 replication와 true를 Sample_Presentation에 전달한다.
void CColosseumMatchView::Update(
	f32_t delta, const CClientReplication& replication, const S2C_COLOSSEUM_MATCH_STATE& state, const double serverTick)
{
	auto& p = *m_Impl;

	if (!std::isfinite(serverTick) || !std::isfinite(delta) || delta < 0.f || !state.iMatchId)
	{
		return;
	}
#ifdef _DEBUG
	// A real Server match always supersedes any presentation-only test.
	if (Is_DebugPreviewActive())
	{
		Stop_DebugPreview();
	}
#endif
	// 판단 1. 서버 매치 ID가 바뀌었다면 같은 경기의 다음 프레임으로 이어갈 수 없다. 경기 단위의 표현 상태부터 맞춘다.
	if (state.iMatchId != p.matchId)
	{
		p.End_Camera();
		p.matchId = state.iMatchId;
		p.returnIntent = false;
		p.returnRequestCooldown = 0.f;
	}

	p.returnRequestCooldown = (std::max)(0.f, p.returnRequestCooldown - delta);
	p.state = state;
	p.serverTick = serverTick;
	Sample_Presentation(replication, true);
}
// 호출 위치 · CColosseumMatchView::Update
// 경기 시간과 결과 상태에 맞춰 전투 HUD·배너·승리 배우·카메라와 복귀 버튼을 샘플링해 현재 화면을 구성한다.
void CColosseumMatchView::Sample_Presentation(const CClientReplication& replication, const bool allowReturn)
{
	auto& p = *m_Impl;
	const auto& state = p.state;
	p.showHud = state.ePhase == COLOSSEUM_MATCH_PHASE::PLAYING;
	p.hud->Set_AllSlotsVisible(p.showHud);
	p.Update_Combat(replication);
	IMPLEMENTATION::Anchor(*p.hud, p.hudRects);
	p.result->Set_AllSlotsVisible(false);
	p.showReturn = false;
	p.bannerId.clear();

	if (state.ePhase != COLOSSEUM_MATCH_PHASE::FINISHED)
	{
		p.End_Camera();
		return;
	}

	p.resultMs = static_cast<float>((std::max)(0.0, p.serverTick - state.iPhaseStartTick) * 1000.0 / TICKS_PER_SECOND);
	p.sceneMs = p.resultMs - p.document.bannerDuration;
	vector<REPLICATED_PLAYER_VIEW> players;
	replication.Collect_PlayerViews(players);
	p.localTeam = COLOSSEUM_DRAW_TEAM;

	for (const auto& player : players)
	{
		if (player.isLocal)
		{
			for (const auto& participant : state.Participants)
			{
				if (player.iPlayerId == participant.iPlayerId && player.iNetEntityId == participant.iNetEntityId)
				{
					p.localTeam = participant.iTeam;
				}
			}
		}
	}

	if (state.iWinningTeam != COLOSSEUM_DRAW_TEAM && (state.iWinningTeam > 1u || p.localTeam > 1u))
	{
		p.End_Camera();

		// A missing local identity is not evidence of a defeat. Retry the exact join next frame.
		const string failure = "Result waiting for the exact local player/team in the Server roster.";

		if (p.status != failure)
		{
			p.Diagnose(failure);
		}

		return;
	}

	p.bannerId = state.iWinningTeam == COLOSSEUM_DRAW_TEAM
					 ? "Result_Draw"
					 : (p.localTeam == state.iWinningTeam ? "Result_Victory" : "Result_Defeat");

	if (p.resultMs < p.document.bannerDuration)
	{
		if (p.resultMs < p.Banner_Duration())
		{
			p.result->Set_SlotVisible(p.bannerId, true);
			(void)p.result->Sample_KeyframeAnimation(p.bannerId, "start", p.resultMs / 1000.f);
		}

		return;
	}

	const bool winnerScene = p.documentReady && state.iWinningTeam != COLOSSEUM_DRAW_TEAM;

	if (winnerScene && p.sceneMs < p.document.duration)
	{
		p.Build_Actors(replication);

		if (!p.Has_PresentWinner())
		{
			// Retry real replicated bodies without moving the Server-owned result clock.
			p.End_Camera();
			return;
		}

		for (auto& actor : p.actors)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const auto character = actor.character.lock())
			{
				character->Set_CinematicPresentationSuppressed(!actor.winner);

				// 판단 1-1. actor.slot를 p.document.actors의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (!actor.winner || actor.slot >= p.document.actors.size())
				{
					continue;
				}

				const auto& slot = p.document.actors[actor.slot];
				character->Set_CutscenePoseOverride(slot.position, slot.yaw);

				if (p.sceneMs >= slot.clipStart && !actor.clipFailed &&
					!character->Sample_CutsceneAnimation(slot.clip, (p.sceneMs - slot.clipStart) / 1000.f, slot.loop))
				{
					actor.clipFailed = true;
					p.Diagnose(
						"winner body has no exact source clip: " + slot.clip + "; entity=" + std::to_string(actor.id));
				}
			}
		}

		p.Apply_Camera(p.sceneMs);
		p.Overlay(p.cinematic, p.Fade(p.sceneMs));
		return;
	}

	p.End_Camera();

	if (winnerScene && p.sceneMs < p.document.duration + p.document.returnFade)
	{
		p.cinematic = true;
		p.Overlay(false, 1.f - (p.sceneMs - p.document.duration) / p.document.returnFade);
		return;
	}

	// F1 tests must never expose or synthesize the Server-authorized return action.
	if (!allowReturn)
	{
		return;
	}

	p.showReturn = true;
	p.result->Set_SlotVisible("Result_Return", true);
	IMPLEMENTATION::Anchor(*p.result, p.resultRects);
	CUIPointerScope pointer(this, true);
	auto& router = CUIInputRouter::Get();

	float x, y, width, height;

	if (p.result->Get_SlotRect("Result_Return", x, y, width, height))
	{
		const bool enabled = p.returnRequestCooldown <= 0.f;
		const bool hovered = router.Is_Hovered(x, y, width, height, 1280.f, 720.f);
		p.result->Set_SlotTexture(
			"Result_Return",
			!enabled ? "UI/SystemOption/SystemOption_Btn_Disabled.png"
					 : (hovered ? (router.Is_LeftDown() ? "UI/SystemOption/SystemOption_Btn_Down.png"
														: "UI/SystemOption/SystemOption_Btn_Over.png")
								: "UI/SystemOption/SystemOption_Btn_Normal.png"));

		if (hovered)
		{
			router.Claim_Mouse_This_Frame();
		}

		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 p.returnIntent에 true 값을 저장한다.
		if (p.returnRequestCooldown <= 0.f && router.Is_Clicked(x, y, width, height, 1280.f, 720.f))
		{
			p.returnIntent = true;
			// Bound retries without trapping a rejected/failed transition in a disabled UI.
			p.returnRequestCooldown = 1.f;
		}
	}
}

// 직접 호출 · CLevel_Development::Render_ColosseumIntroControls(Level_Development.cpp)
// 입력 replication와 0.f를 Update_DebugPreview에 전달한다.
#ifdef _DEBUG
bool_t CColosseumMatchView::Play_DebugPreview(const DEBUG_PREVIEW preview, const CClientReplication& replication)
{
	auto& p = *m_Impl;

	// 판단 1. 서버가 실제 매치를 진행 중이면 디버그 미리보기가 같은 표현 상태를 가져갈 수 없다. 재생을 시작하기 전 현재 매치를 먼저 확인한다.
	if (replication.Get_ColosseumMatchState().iMatchId)
	{
		p.Diagnose("F1 preview is unavailable during a Server match; use Debug Lobby > Colosseum Preview.");
		return false;
	}

	if (preview != DEBUG_PREVIEW::VICTORY_CUTSCENE && preview != DEBUG_PREVIEW::SCORE_HUD &&
		preview != DEBUG_PREVIEW::VICTORY_UI && preview != DEBUG_PREVIEW::DEFEAT_UI)
	{
		p.Diagnose("Unknown Colosseum preview kind; previous presentation preserved.");
		return false;
	}

	if (!p.documentReady || !p.uiReady || !p.hud || !p.result || !p.bars)
	{
		p.Diagnose("Preview unavailable: required victory document or UI was not initialized.");
		return false;
	}

	vector<REPLICATED_PLAYER_VIEW> players;
	replication.Collect_PlayerViews(players);

	const auto local = std::find_if(
		players.begin(),
		players.end(),
		[](const auto& player)
		{
			return player.isLocal && !player.pCharacter.expired();
		});

	if (local == players.end() || (preview == DEBUG_PREVIEW::VICTORY_CUTSCENE && p.camera.expired()))
	{
		p.Diagnose("Preview waiting for the actual local character/camera; retry after entry finishes.");
		return false;
	}

	// This read-only view fixture has no match ID and is never stored in replication.
	S2C_COLOSSEUM_MATCH_STATE staged;
	staged.ePhase =
		preview == DEBUG_PREVIEW::SCORE_HUD ? COLOSSEUM_MATCH_PHASE::PLAYING : COLOSSEUM_MATCH_PHASE::FINISHED;
	staged.iPhaseEndTick = 120u * 30u;

	const bool defeat = preview == DEBUG_PREVIEW::DEFEAT_UI;
	staged.iLeftScore = defeat ? 1u : 3u;
	staged.iRightScore = defeat ? 3u : 1u;
	staged.iWinningTeam = defeat ? 1u : 0u;
	staged.iWinnerTeam = staged.iWinningTeam;
	COLOSSEUM_MATCH_PLAYER_STATE participant;
	participant.iPlayerId = local->iPlayerId;
	participant.iNetEntityId = local->iNetEntityId;
	participant.bReady = true;
	participant.bParticipant = true;
	participant.iTeam = 0u;
	participant.iArrivalIndex = 0u;
	staged.Participants.push_back(participant);
	Stop_DebugPreview();
	p.state = std::move(staged);
	p.debugPreview = preview;
	p.status.clear();
	Update_DebugPreview(0.f, replication);

	return true;
}

// 호출 위치 · CColosseumMatchView::Play_DebugPreview
// Is_DebugPreviewActive 검사를 통과하지 못한 경우 이 단계에서 반환한다. 입력 replication와 false를 Sample_Presentation에 전달한다.
void CColosseumMatchView::Update_DebugPreview(const f32_t delta, const CClientReplication& replication)
{
	auto& p = *m_Impl;

	if (!Is_DebugPreviewActive())
	{
		return;
	}

	if (replication.Get_ColosseumMatchState().iMatchId)
	{
		Stop_DebugPreview();
		return;
	}

	if (!std::isfinite(delta) || delta < 0.f)
	{
		return;
	}

	// 판단 1. 미리보기의 일시 정지는 화면 상태를 유지하되 재생 시각만 전진시키지 않아야 한다.
	if (!p.debugPaused)
	{
		p.debugClockMs += (std::min)(delta, .2f) * 1000.f;
	}

	const float duration =
		p.debugPreview == DEBUG_PREVIEW::VICTORY_UI
			? p.document.bannerDurations[0]
			: (p.debugPreview == DEBUG_PREVIEW::DEFEAT_UI
				   ? p.document.bannerDurations[1]
				   : (p.debugPreview == DEBUG_PREVIEW::VICTORY_CUTSCENE ? p.document.duration + p.document.returnFade
																		: 120000.f));

	if (p.debugPreview != DEBUG_PREVIEW::SCORE_HUD && p.debugClockMs >= duration)
	{
		Stop_DebugPreview();
		return;
	}

	p.debugClockMs = (std::min)(p.debugClockMs, duration);

	const float offset = p.debugPreview == DEBUG_PREVIEW::VICTORY_CUTSCENE ? p.document.bannerDuration : 0.f;
	p.serverTick = static_cast<double>(offset + p.debugClockMs) * TICKS_PER_SECOND / 1000.0;
	Sample_Presentation(replication, false);
}

// 콜로세움 디버그 미리보기를 중지하고 카메라·배우·표시 슬롯을 정리한 뒤 경기 ID와 연출 시간을 초기화한다.
void CColosseumMatchView::Stop_DebugPreview()
{
	auto& p = *m_Impl;
	p.End_Camera();

	for (auto* view : {p.hud.get(), p.result.get(), p.bars.get(), p.combat.get()})
	{
		if (view)
		{
			view->Set_AllSlotsVisible(false);
		}
	}

	p.debugPreview = DEBUG_PREVIEW::NONE;
	p.debugClockMs = 0.f;
	p.debugPaused = false;
	p.showHud = p.showReturn = p.returnIntent = false;
	p.state = {};
	p.matchId = 0u;
	p.resultMs = p.sceneMs = p.returnRequestCooldown = 0.f;
	p.bannerId.clear();
}

// m_Impl->debugPreview 값이 DEBUG_PREVIEW::NONE와 다른지 확인한다.
bool_t CColosseumMatchView::Is_DebugPreviewActive() const
{
	return m_Impl->debugPreview != DEBUG_PREVIEW::NONE;
}
// m_Impl->debugPaused에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
bool_t CColosseumMatchView::Is_DebugPreviewPaused() const
{
	return m_Impl->debugPaused;
}
// 직접 호출 · CLevel_Development::Render_ColosseumIntroControls(Level_Development.cpp)
// paused 입력으로 계산한 값을 m_Impl->debugPaused에 저장해 다음 처리에서 사용한다.
void CColosseumMatchView::Set_DebugPreviewPaused(const bool_t paused)
{
	m_Impl->debugPaused = paused;
}
// m_Impl->debugClockMs에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
f32_t CColosseumMatchView::Get_DebugPreviewClockMs() const
{
	return m_Impl->debugClockMs;
}
#endif

// p.Render_BannerTitle에 title를 인자로 전달한다.
void CColosseumMatchView::Render()
{
	auto& p = *m_Impl;

	// 판단 1. 시네마틱이 UI를 가리는 동안에는 일반 경기 HUD를 함께 표시하지 않는다. 같은 프레임의 표시 권한을 먼저 확인한다.
	if (p.showHud && !CUIInputRouter::Get().Is_CinematicSuppressed())
	{
		CUITextLayerScope scope(UI_TEXT_LAYER::HUD);

		for (const auto& text : p.combatText)
		{
			p.Slot_Text(*p.combat, text.slot.c_str(), text.text, text.pixels, text.color);
		}

		const auto remaining = static_cast<uint32_t>(
			std::ceil((std::max)(0.0, static_cast<double>(p.state.iPhaseEndTick) - p.serverTick) / TICKS_PER_SECOND));

		p.Slot_Text(*p.hud, "Score_Time", std::to_wstring(remaining), 20.f, {1.f, 1.f, 1.f, 1.f});
		p.Slot_Text(*p.hud, "Score_Left", std::to_wstring(p.state.iLeftScore), 22.f, {1.f, .3f, .15f, 1.f});
		p.Slot_Text(*p.hud, "Score_Right", std::to_wstring(p.state.iRightScore), 22.f, {.15f, .65f, 1.f, 1.f});
		p.Slot_Text(*p.hud, "Score_TimeLabel", L"TIME", 12.f, {.85f, .85f, .85f, 1.f});
	}

	if (p.state.ePhase == COLOSSEUM_MATCH_PHASE::FINISHED && !p.bannerId.empty() && p.resultMs < p.Banner_Duration())
	{
		CUITextLayerScope scope(UI_TEXT_LAYER::MODAL);
		const wstring title = p.state.iWinningTeam == COLOSSEUM_DRAW_TEAM
								  ? L"\xBB34\xC2B9\xBD80"
								  : (p.localTeam == p.state.iWinningTeam ? L"\xC2B9\xB9AC" : L"\xD328\xBC30");

		p.Render_BannerTitle(title);
	}

	if (p.showReturn)
	{
		CUITextLayerScope scope(UI_TEXT_LAYER::MODAL);
		const wstring title = p.state.iWinningTeam == COLOSSEUM_DRAW_TEAM
								  ? L"\xBB34\xC2B9\xBD80"
								  : (p.localTeam == p.state.iWinningTeam ? L"\xC2B9\xB9AC" : L"\xD328\xBC30");

		p.Slot_Text(
			*p.result,
			"Result_Title",
			title + L"  " + std::to_wstring(p.state.iLeftScore) + L" : " + std::to_wstring(p.state.iRightScore),
			26.f,
			{1.f, .9f, .65f, 1.f});
		p.Return_ButtonText();
	}
}

// m_Impl->cinematic에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
bool_t CColosseumMatchView::Is_CinematicActive() const
{
	return m_Impl->cinematic;
}
// 투기장 복귀 의사를 한 번 읽고 플래그를 내려 다음 프레임에 같은 복귀 요청이 반복되지 않게 한다.
bool_t CColosseumMatchView::Consume_ReturnIntent()
{
	const bool result = m_Impl->returnIntent;

	m_Impl->returnIntent = false;

	return result;
}
// 직접 호출 · CLevel_Development::Render_ColosseumIntroControls(Level_Development.cpp)
// m_Impl->status에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
const string& CColosseumMatchView::Get_Status() const
{
	return m_Impl->status;
}
// m_Impl에 IMPLEMENTATION 인스턴스를 생성해 두고 이후 호출이 같은 상태를 사용하게 한다.
// 생성 위치 · CLevel_Development::Initialize(Level_Development.cpp)에서 이 형식의 소유 객체를 생성한다.
CColosseumMatchView::CColosseumMatchView() : m_Impl(std::make_unique<IMPLEMENTATION>())
{
}
CColosseumMatchView::~CColosseumMatchView()
{
	m_Impl->End_Camera();

	for (auto* view : {m_Impl->hud.get(), m_Impl->result.get(), m_Impl->bars.get(), m_Impl->combat.get()})
	{
		if (view)
		{
			view->Release_Sprites();
		}
	}
}
// 경기 연출 문서와 HUD·결과 레이아웃을 읽고 필수 슬롯·배치·레이어를 준비한다. 문서와 UI가 모두 준비됐을 때 성공한다.
bool_t CColosseumMatchView::Initialize(
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	uint32_t level,
	const shared_ptr<CCamera_Free>& camera)
{
	auto& p = *m_Impl;
	p.camera = camera;
	p.documentReady = p.Load_Document();
	p.hud = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		level,
		L"Layer_ColosseumScore",
		L"UI/Colosseum/MatchHUD_Layout.json");
	p.result = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		level,
		L"Layer_ColosseumResult",
		L"UI/Colosseum/Result_Layout.json");
	p.bars = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		level,
		L"Layer_ColosseumVictoryBars",
		L"UI/Colosseum/IntroCutscene_Layout.json");
	p.hud->Set_UISortLayer(UI_TEXT_LAYER::HUD);
	p.combat = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		level,
		L"Layer_ColosseumCombat",
		L"UI/Colosseum/CombatHUD_Layout.json");
	p.combat->Set_UISortLayer(UI_TEXT_LAYER::HUD);
	p.combat->Set_AllSlotsVisible(false);
	p.combatRects = IMPLEMENTATION::Capture_Rects(*p.combat);
	p.combatReady = p.combatRects.size() == 49u;

	if (!p.combatReady)
	{
		p.Diagnose("team HP/kill feed layout is incomplete; other HUD remains available");
	}

	p.result->Set_UISortLayer(UI_TEXT_LAYER::MODAL);
	p.bars->Set_UISortLayer(UI_TEXT_LAYER::MODAL + 1);

	// 판단 1. { p.hud.get(), p.result.get(), p.bars.get() }에는 개별 적용 대상이 들어 있다. Set_AllSlotsVisible 호출은 그
	// 목록에서 꺼낸 항목마다 수행한다.
	for (auto* view : {p.hud.get(), p.result.get(), p.bars.get()})
	{
		view->Set_AllSlotsVisible(false);
	}

	for (const auto& id : p.result->Get_SlotIds())
	{
		p.result->Set_SlotCinematicOverlay(id, true);
	}

	for (const auto& id : p.bars->Get_SlotIds())
	{
		p.bars->Set_SlotCinematicOverlay(id, true);
	}

	p.hudRects = IMPLEMENTATION::Capture_Rects(*p.hud);
	p.resultRects = IMPLEMENTATION::Capture_Rects(*p.result);
	float x, y, width, height;
	p.uiReady = p.hud->Get_SlotRect("Score_Frame", x, y, width, height) &&
				p.result->Get_SlotRect("Result_Return", x, y, width, height);

	for (const char* id : {"Result_Victory", "Result_Defeat", "Result_Draw"})
	{
		p.uiReady = p.result->Get_SlotRect(id, x, y, width, height) && p.uiReady;
	}

	if (!p.uiReady)
	{
		p.Diagnose("match HUD/result layout or required image could not be loaded");
	}

	return p.uiReady && p.documentReady;
}
