// Headless bundled ImGui A/B: this fixture creates no native window or Client.

#include "imgui.h"
#include "../../Build/Tool_Defines.h"
#include "SequencerDocument.h"
#include "CompositionEditing.h"
#include "CompositionTimeline.h"

// 테스트용 ImGui 단언 실패를 조건식·파일·행 정보가 포함된 예외로 변환한다.
void TestImGuiAssert(const char* condition, const char* file, int line)
{
	throw runtime_error(string(condition) + " at " + file + ":" + to_string(line));
}
NS_BEGIN(Client)
// 검사 코드의 content에서 지역 값 또는 입출력 형식으로 사용한다.
struct Transfer final : COMPOSITION_TRANSFER_SNAPSHOT
{
	// 드래그 수신 측이 이 하네스의 소환 데이터 형식을 구별할 수 있도록 고정 형식 ID를 돌려준다.
	string_view Type() const noexcept override
	{
		return "test.summon";
	}

public:
	// 드래그 시나리오에서 사용할 기본 표시 이름을 지정한다.
	Transfer()
	{
		label = "summon";
	}
};
void Offer_CompositionResourceDrag(const char*, const function<COMPOSITION_TRANSFER()>&);
NS_END
using namespace Client;
// @PRODUCTION_DRAG@
array<char, 160> m_SummonResourceSearch{};
string m_strStatus;
ImVec2 searchPosition, copyPosition;
bool textActive = false;
// 호출 위치 · frame.
void content(bool original, bool logic = false)
{
	ImGui::SetNextWindowPos({0, 0});
	ImGui::SetNextWindowSize({650, 400});
	ImGui::Begin("Summon resource fixture", nullptr, ImGuiWindowFlags_NoSavedSettings);
	ImGui::SetNextItemWidth(-1.f);
	// @PRODUCTION_SEARCH@
	textActive = ImGui::IsItemActive();
	searchPosition = {ImGui::GetItemRectMin().x + 15.f, ImGui::GetItemRectMin().y + 5.f};

	// 이 테스트가 제품 타입 대신 구성하는 Object 값이다. strCombatObjectArchetypeId, iSpawnValue 필드가 시나리오의 입력 상태를 보관한다.
	struct Object
	{
		string strCombatObjectArchetypeId = "combat.valtan.ground-roar.rock";
		unsigned iSpawnValue = 4, iLifetimeMs = 1000;
	} object;
	const auto capture = [&](string&)
	{
		return std::make_shared<Transfer>();
	};

	ImGui::PushID(object.strCombatObjectArchetypeId.c_str());

	// 판단 1. 검색 입력이 사라지던 원래 표시 경로와 수정 경로를 같은 프레임 함수로 그린다. 복사 버튼 클릭이 텍스트 입력 소유권에 미치는 영향을 비교한다.
	if (original)
	{
		ImGui::TextDisabled("Spawn count %u | lifetime %u ms", object.iSpawnValue, object.iLifetimeMs);
		Offer_CompositionResourceDrag(
			object.strCombatObjectArchetypeId.c_str(),
			[&]()
			{
				return capture(m_strStatus);
			});

		if (ImGui::SmallButton("Copy Resource"))
		{
			CCompositionClipboard::Get().Write(capture(m_strStatus));
		}
	}
	else if (logic)
	{
		// 이 테스트가 제품 타입 대신 구성하는 Action 값이다. strKind 필드가 시나리오의 입력 상태를 보관한다.
		struct Action
		{
			string strKind = "SET_FLAG", strTargetId = "fixture", strTrigger = "ENTER";
		} action;
		const string key = "logic.fixture";
		// @PRODUCTION_LOGIC_ROWS@
	}
	else
	{
		// @PRODUCTION_ROWS@
	}

	ImGui::PopID();
	ImGui::End();
}
// 호출 위치 · main.
void setup()
{
	ImGui::CreateContext();
	auto& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.LogFilename = nullptr;
	io.DisplaySize = {800, 600};
	io.DeltaTime = 1.f / 60.f;
	unsigned char* pixels;
	int width, height;
	io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
}
// 호출 위치 · main.
void frame(bool original, bool logic = false)
{
	ImGui::NewFrame();
	content(original, logic);
	ImGui::Render();
}
// 도메인 enum으로 박스를 선택했을 때 다른 트랙·문서·stage의 동명 행이 선택되지 않는지 확인한다.
// 읽기 view는 원본 vector만 조회하고, 선택 키를 다시 사용할 때는 현재 저장된 행을 다시 찾는다.
// 호출 위치 · main. 이 단계에서 rows에서 대상 원소를 제거한다.
void TestTimelineBoxSelectionView()
{
	enum class Track
	{
		ANIMATION,
		SOUND
	};
	// 검사 코드의 TestTimelineBoxSelectionView에서 같은 값으로 묶이는 id, durationMs를 이 형식으로 전달한다.
	struct Row
	{
		string id;
		int durationMs;
	};
	vector<Row> rows{{"before", 40}, {"same", 70}};
	using View = Client::SEQUENCER_BOX_VIEW<Track>;
	const View focus{Track::SOUND, "same", "pattern-A", "stage-A"};

	// 판단 1. 트랙이 다르더라도 같은 occurrence 이름을 쓸 수 있다. 사운드 박스를 선택했을 때 애니메이션의 동명 행이 세부 편집 대상으로 잡히면 실패다.
	if (!focus.Has_Box() || !focus.Matches(Track::SOUND, "same") || focus.Matches(Track::ANIMATION, "same") ||
		focus == View{Track::SOUND, "same", "pattern-B", "stage-A"} ||
		focus == View{Track::SOUND, "same", "pattern-A", "stage-B"} ||
		View{Track::SOUND, {}, "pattern-A", "stage-A"}.Has_Box())
	{
		throw runtime_error("Selected box identity changed");
	}

	auto row = focus.Find_Row(rows, &Row::id);

	if (row != rows.begin() + 1 || row->durationMs != 70)
	{
		throw runtime_error("Box detail did not resolve the selected row");
	}

	rows.erase(row);

	if (focus.Find_Row(rows, &Row::id) != rows.end())
	{
		throw runtime_error("Removed selection resolved an unrelated row");
	}
}
// 같은 박스 입력으로 문서 적용 전에 그릴 ms 구간과 다중 선택 결과를 고정한다.
// 호출 위치 · main.
void TestTimelineBoxEdits()
{
	using namespace Client::CompositionTimeline;
	// 검사 코드의 TestTimelineBoxEdits에서 같은 값으로 묶이는 gesture, policy, delta를 이 형식으로 전달한다.
	struct Case
	{
		BoxGesture gesture;
		BOX_TIME_POLICY policy;
		int64_t delta;
		BOX_TIME_WINDOW expected;
	};
	const Case cases[] = {
		{BoxGesture::MOVE, BOX_TIME_POLICY::CONTAINED, -90, {0, 30}},
		{BoxGesture::MOVE, BOX_TIME_POLICY::CONTAINED, 90, {70, 30}},
		{BoxGesture::TRIM_START, BOX_TIME_POLICY::CONTAINED, -90, {0, 50}},
		{BoxGesture::TRIM_START, BOX_TIME_POLICY::CONTAINED, 90, {49, 1}},
		{BoxGesture::TRIM_END, BOX_TIME_POLICY::CONTAINED, 90, {20, 80}},
		{BoxGesture::TRIM_END, BOX_TIME_POLICY::CONTAINED, -90, {20, 1}},
		{BoxGesture::MOVE, BOX_TIME_POLICY::WORLD_TAIL, 90, {100, 30}},
		{BoxGesture::TRIM_END, BOX_TIME_POLICY::WORLD_TAIL, 90, {20, 120}},
		{BoxGesture::MOVE, BOX_TIME_POLICY::FREE_PREVIEW, -90, {-70, 30}},
		{BoxGesture::TRIM_START, BOX_TIME_POLICY::TRIM_SOURCE_IN, 10, {20, 20}},
		{BoxGesture::TRIM_END, BOX_TIME_POLICY::TRIM_SOURCE_IN, 10, {20, 40}},
	};

	// 판단 1. 같은 타임라인 행에 서로 다른 드래그 동작을 적용해 예상 시작 시각과 길이를 비교한다. 시작점만 맞고 끝점이 밀리는 경우도 검사한다.
	for (const auto& row : cases)
	{
		auto preview = Update_BoxWindow(row.gesture, {20, 30}, row.delta, row.policy, 100);

		if (preview.startMs != row.expected.startMs || preview.durationMs != row.expected.durationMs)
		{
			throw runtime_error("Timeline window changed");
		}
	}

	const auto selection = BOX_RECT::From_Corners({12, 30}, {2, 0});
	const BOX_RECT partial{{8, 12}, {18, 18}}, full{{4, 6}, {8, 20}};

	if (selection.Hits_Box(partial, MARQUEE_HIT::WHOLE_TIME_RANGE) ||
		!selection.Hits_Box(partial, MARQUEE_HIT::INTERSECTION) ||
		!selection.Hits_Box(full, MARQUEE_HIT::WHOLE_TIME_RANGE) || !Keep_BoxSelection(false, true, 2, true) ||
		Keep_BoxSelection(true, true, 2, true) || Keep_BoxSelection(false, false, 2, true))
	{
		throw runtime_error("Marquee or group selection changed");
	}
}
// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int main()
{
	TestTimelineBoxSelectionView();
	TestTimelineBoxEdits();
	setup();
	frame(true);
	auto& beforeIo = ImGui::GetIO();
	beforeIo.AddMousePosEvent(searchPosition.x, searchPosition.y);
	beforeIo.AddMouseButtonEvent(0, true);
	bool reproduced = false;

	try
	{
		frame(true);
	}
	catch (const exception& e)
	{
		reproduced = true;
		cout << "BASELINE " << e.what() << '\n';
	}

	ImGui::
		DestroyContext(); /* 판단 1. 원래 표본에서 검색 클릭 유실이 재현돼야 수정 표본과 차이를 비교할 수 있다. 재현에 실패한 실행은 회귀 부재로 판정하지 않는다. */
	if (!reproduced)
	{
		cerr << "baseline search click failed to reproduce\n";
		return 1;
	}

	for (bool logic : {false, true})
	{
		m_SummonResourceSearch.fill(0);
		CCompositionClipboard::Get().Begin_Drag({});
		setup();
		frame(false, logic);
		auto& io = ImGui::GetIO();
		io.AddMousePosEvent(searchPosition.x, searchPosition.y);
		io.AddMouseButtonEvent(0, true);
		frame(false, logic);

		if (!textActive)
		{
			cerr << "candidate search was not activated\n";
			return 2;
		}

		io.AddMouseButtonEvent(0, false);
		frame(false, logic);
		io.AddInputCharactersUTF8("ground-roar.rock");
		frame(false, logic);

		if (string(m_SummonResourceSearch.data()) != "ground-roar.rock")
		{
			cerr << "candidate input was not retained\n";
			return 3;
		}

		io.AddMousePosEvent(copyPosition.x, copyPosition.y);
		io.AddMouseButtonEvent(0, true);
		frame(false, logic);
		io.AddMousePosEvent(copyPosition.x + 30.f, copyPosition.y + 10.f);
		frame(false, logic);

		const auto* payload = ImGui::GetDragDropPayload();

		if (!payload || !payload->IsDataType(COMPOSITION_RESOURCE_DRAG_PAYLOAD))
		{
			cerr << "candidate resource button drag did not yield payload\n";
			return 4;
		}

		ImGui::DestroyContext();
	}

	cout
		<< "PASS real ImGui Summon/Logic search click, text input and resource drag; original null-ID assertion reproduced\n";
}
