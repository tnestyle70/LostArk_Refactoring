#pragma once

#include "Client_Defines.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "MapAssetManager.h"
#include "Network/PacketMessages.h"
#include "ProjectDataRoot.h"
#include "UILabelFont.h"
#include "UILayoutRuntime.h"
#include "UITextOcclusion.h"
#include "WorldPlayerNameplateView.h"

NS_BEGIN(Client)

/* The Colosseum "match starts" beat that follows the intro cutscene, restored from the retail
   in-match HUD (EFUI_COLOSSEUM colosseumplaying_loc_int) and the retail arena
   (Data/Camera/ColosseumMatchStart.json):

     - a top banner "Colosseum / N seconds left until the match" with a draining amber bar,
     - the red announce "N seconds until the match starts" (3, 2, 1) on its blood splash,
     - "Match start!" on the same splash when the count reaches zero,
     - the wooden gate leaves (ARENADOOR01) in front of both holding pens sinking into the floor
       a moment after the start text.

	Presentation only: the Server match state gates movement/combat and supplies this clock. The
   gate leaves are ordinary map placements; their pose is written through
   CMapAssetManager::Apply_PlacementTransform (the same path a sequence or the Map Editor
   uses), and the placed pose, the closed gate, is restored by Reset(). A missing or invalid
   document only skips the beat. */
class CColosseumMatchStart final
{
public:

	/* F1 replay: re-reads the document, closes the gate and starts the count from 3. */
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CColosseumMatchStart& operator=(const CColosseumMatchStart&) = delete;
	// CColosseumMatchStart의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CLevel_Development::Initialize(Level_Development.cpp)에서 이 형식의 소유 객체를 생성한다.
	CColosseumMatchStart() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CColosseumMatchStart(const CColosseumMatchStart&) = delete;

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// Load_All 검사를 통과하지 못한 경우 false를 반환한다.
	bool_t Restart()
	{
		Reset();
		// 판단 1. Begin 호출은 Load_All 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!Load_All())
		{
			return false;
		}
		Begin();
		return true;
	}

	/* Hides the banner and the announce and puts the gate leaves back at the placed (closed) pose. */
	// 대표 호출 위치 · CColosseumMatchStart::Begin
	// m_fClockMs를 0.f로 되돌린다.
	void Reset()
	{
		m_bRunning = false;
		m_bPaused = false;
		m_fClockMs = 0.f;
		Show_View(false, false);
		Apply_Gate(0.f);
	}

	/* Starts the count now. The first frame after Begin adds nothing to the clock. */
	// 대표 호출 위치 · CColosseumMatchStart::Restart
	void Begin()
	{
		// 판단 1. m_bReady 조건이 꺼진 경우 이 단계에서 반환한다. true 값을 m_bRunning에 기록한다.
		if (!m_bReady)
		{
			return;
		}
		Reset();
		m_bRunning = true;
		m_bSkipStep = true;
	}

	// Server already admitted combat; show its start beat without inventing a second countdown.
	// 승인된 경기는 연출을 시작한 뒤 문서의 총 지속 시간 위치로 이동해 승인 완료 상태를 반영한다.
	void Begin_ApprovedMatch()
	{
		Begin();
		Seek(m_Doc.fTotalMs);
	}

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// bPaused 입력으로 계산한 값을 m_bPaused에 저장해 다음 처리에서 사용한다.
	void Set_Paused(const bool_t bPaused)
	{
		if (m_bRunning)
		{
			m_bPaused = bPaused;
		}
	}
	// 대표 호출 위치 · CColosseumMatchStart::Begin_ApprovedMatch (fMs에 m_Doc.fTotalMs 전달)
	void Seek(const f32_t fMs)
	{
		// 판단 1. fMs 값을 0.f~Get_TimelineMs() 범위로 제한해 계산한다.
		if (m_bRunning && std::isfinite(fMs))
		{
			m_fClockMs = std::clamp(fMs, 0.f, Get_TimelineMs());
		}
	}
	// 현재 m_bReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_bReady;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 현재 m_bRunning 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Running() const
	{
		return m_bRunning;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 현재 m_bPaused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Paused() const
	{
		return m_bPaused;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 이 객체에 저장된 m_fClockMs(밀리초) 값을 반환한다.
	f32_t Get_ClockMs() const
	{
		return m_fClockMs;
	}
	// 대표 호출 위치 · CColosseumMatchStart::Seek
	// 시작 안내와 문 연출 등 병행 트랙의 마지막 종료 시각을 비교해 경기 시작 타임라인의 전체 길이를 구한다.
	f32_t Get_TimelineMs() const
	{
		return (std::max)(m_Doc.fTotalMs + m_Doc.fStartHoldMs + m_Doc.fStartFadeMs,
						  m_Doc.fTotalMs + m_Doc.fGateDelayMs + m_Doc.fGateDurationMs);
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// m_Gates의 원소 수를 반환한다.
	size_t Get_GateCount() const
	{
		return m_Gates.size();
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 이 객체에 저장된 m_fAppliedSink 값을 반환한다.
	f32_t Get_GateSinkMeters() const
	{
		return m_fAppliedSink;
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_Development::Render_ColosseumIntroControls(Level_Development.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	const char* Get_PhaseLabel() const
	{
		// 판단 1. m_bReady 조건이 꺼진 경우 "not loaded"를 반환한다.
		if (!m_bReady)
		{
			return "not loaded";
		}
		if (!m_bRunning)
		{
			return "waiting for the intro";
		}
		if (m_bPaused)
		{
			return "paused";
		}
		if (m_fClockMs < m_Doc.fTotalMs)
		{
			return "counting down";
		}
		return m_fClockMs < Get_TimelineMs() ? "match start" : "finished";
	}
	/* Whole seconds still to count, 3 -> 1 during the count and 0 afterwards. */
	// 대표 호출 위치 · CColosseumMatchStart::Render
	// m_fClockMs 값이 m_Doc.fTotalMs 이상인 경우 0을 반환한다.
	uint32_t Get_CountDigit() const
	{
		if (m_fClockMs >= m_Doc.fTotalMs)
		{
			return 0u;
		}
		return static_cast<uint32_t>(std::ceil((m_Doc.fTotalMs - m_fClockMs) / 1000.f));
	}

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	void Update_ServerTimeline(const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& state, const double tick)
	{
		using P = LostArk::Shared::COLOSSEUM_MATCH_PHASE;
		// 판단 1. m_bReady 조건이 꺼진 경우 이 단계에서 반환한다. true 값을 m_bRunning에 기록한다.
		if (!m_bReady)
		{
			return;
		}
		if (state.ePhase == P::LOADING || state.ePhase == P::RECRUITING || state.ePhase == P::ENTRY_COUNTDOWN ||
			state.ePhase == P::INTRO)
		{
			if (m_bRunning)
			{
				Reset();
			}
			return;
		}
		if (state.ePhase != P::COUNTDOWN && state.ePhase != P::PLAYING && state.ePhase != P::FINISHED)
		{
			return;
		}
		m_bRunning = true;
		m_bPaused = false;
		m_bSkipStep = true;
		m_bServerClock = true;
		if (state.ePhase == P::COUNTDOWN)
		{
			m_Doc.fTotalMs = static_cast<f32_t>(state.iPhaseEndTick - state.iPhaseStartTick) * (1000.f / 30.f);
			m_fClockMs = static_cast<f32_t>((std::max)(0.0, tick - state.iPhaseStartTick) * (1000.0 / 30.0));
		}
		else if (state.ePhase == P::PLAYING)
		{
			m_fClockMs =
				m_Doc.fTotalMs + static_cast<f32_t>((std::max)(0.0, tick - state.iPhaseStartTick) * (1000.0 / 30.0));
		}
		else
		{
			m_fClockMs = Get_TimelineMs();
		}
		m_fClockMs = (std::min)(m_fClockMs, Get_TimelineMs());
		Update(0.f);
	}

	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	void Update(const f32_t fTimeDelta)
	{
		// 판단 1. m_bReady 조건이 꺼진 경우 또는 m_bRunning 조건이 꺼진 경우 이 단계에서 반환한다. Apply_Gate에 fSink를 인자로 전달한다.
		if (!m_bReady || !m_bRunning)
		{
			return;
		}
		/* A level-entry hitch is load time, not match time. */
		if (m_bSkipStep)
		{
			m_bSkipStep = false;
		}
		else if (!m_bPaused && std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
		{
			m_fClockMs = (std::min)(m_fClockMs + (std::min)(fTimeDelta * 1000.f, MAX_STEP_MS), Get_TimelineMs());
		}

		const bool_t bBanner = m_fClockMs < m_Doc.fTotalMs;
		const f32_t fAnnounceEnd = m_Doc.fTotalMs + m_Doc.fStartHoldMs + m_Doc.fStartFadeMs;
		Show_View(bBanner, m_fClockMs < fAnnounceEnd);
		Place_Slots();
		if (bBanner)
		{
			Update_Bar();
		}
		Update_Announce_Alpha();

		const f32_t fSink = Compute_GateSink();
		if (std::abs(fSink - m_fAppliedSink) > 0.0001f)
		{
			Apply_Gate(fSink);
		}
	}

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
	void Render()
	{
		// 판단 1. m_bReady 조건이 꺼진 경우 또는 m_bRunning 조건이 꺼진 경우 이 단계에서 반환한다. Draw_Line에 gameInstance, m_Doc.strTitle, fCenterX를 인자로 전달한다.
		if (!m_bReady || !m_bRunning)
		{
			return;
		}
		const f32_t fAnnounceEnd = m_Doc.fTotalMs + m_Doc.fStartHoldMs + m_Doc.fStartFadeMs;
		const bool_t bBanner = m_fClockMs < m_Doc.fTotalMs;
		if (!bBanner && m_fClockMs >= fAnnounceEnd)
		{
			return;
		}
		CGameInstance& gameInstance = CGameInstance::Get();
		const float2_t vViewport = gameInstance.Get_ViewportSize();
		if (vViewport.x <= 0.f || vViewport.y <= 0.f)
		{
			return;
		}
		const f32_t fScale = vViewport.y / STAGE_H;
		const f32_t fCenterX = vViewport.x * 0.5f;
		Refit_Fonts(gameInstance, vViewport.y);

		CUITextLayerScope textScope(UI_TEXT_LAYER::HUD);
		if (bBanner)
		{
			const wstring strDigits = Two_Digits(Get_CountDigit());
			Draw_Line(
				gameInstance,
				m_Doc.strTitle,
				fCenterX,
				m_Doc.fTitleCenterY * fScale,
				m_fTitlePx,
				m_Doc.Title,
				m_Doc.Shadow,
				1.f,
				fScale,
				0.f);
			Draw_Line(
				gameInstance,
				Fill_Number(m_Doc.strRemainLine, strDigits),
				fCenterX,
				m_Doc.fRemainCenterY * fScale,
				m_fRemainPx,
				m_Doc.Remain,
				m_Doc.Shadow,
				1.f,
				fScale,
				0.f);
		}
		const f32_t fAlpha = Announce_Alpha();
		if (fAlpha > 0.001f)
		{
			const wstring strLine =
				bBanner ? Fill_Number(m_Doc.strAnnounceLine, std::to_wstring(Get_CountDigit())) : m_Doc.strStartText;
			Draw_Line(
				gameInstance,
				strLine,
				fCenterX,
				m_Doc.fAnnounceCenterY * fScale,
				m_fAnnouncePx,
				m_Doc.Announce,
				m_Doc.AnnounceGlow,
				fAlpha,
				fScale,
				1.6f);
		}
	}

private:
	enum class CURVE
	{
		LINEAR,
		OUT_CUBIC,
		IN_CUBIC,
		SMOOTH
	};
	// ColosseumMatchStart.h의 CColosseumMatchStart::Sample_Bar에서 fFraction·fRemainingMs 값을 읽는다.
	struct BAR_KEY
	{
		f32_t fRemainingMs = 0.f, fFraction = 0.f;
	};
	// ColosseumMatchStart.h의 CColosseumMatchStart::Rect에서 fDx·fH 필드에 값을 기록한다.
	struct STAGE_RECT
	{
		f32_t fDx = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
	};
	// ColosseumMatchStart.h의 CColosseumMatchStart::Load_Document에서 Announce·AnnounceBg 필드에 값을 기록한다.
	// ColosseumMatchStart.h의 CColosseumMatchStart::Render에서 fStartFadeMs·fStartHoldMs 값을 읽는다.
	struct DOCUMENT
	{
		f32_t fTotalMs = 3000.f, fStartHoldMs = 0.f, fStartFadeMs = 0.f;
		wstring strTitle, strRemainLine, strAnnounceLine, strStartText;
		vector<BAR_KEY> Bar;
		f32_t fTitleCenterY = 0.f, fRemainCenterY = 0.f, fAnnounceCenterY = 0.f;
		f32_t fTitleWidth = 1.f, fRemainWidth = 1.f, fAnnounceWidth = 1.f;
		STAGE_RECT Gradient, BarFrame, BarFill, AnnounceBg;
		float4_t Title = {}, Remain = {}, Announce = {}, AnnounceGlow = {}, Shadow = {};
		f32_t fGateDelayMs = 0.f, fGateDurationMs = 1.f, fGateSinkMeters = 0.f;
		CURVE eGateCurve = CURVE::OUT_CUBIC;
		vector<string> GatePlacements;
	};
	// ColosseumMatchStart.h의 CColosseumMatchStart::Bind_Gates에서 Base·iPlacementId 필드에 값을 기록한다.
	// ColosseumMatchStart.h의 CColosseumMatchStart::Apply_Gate에서 Base 값을 읽는다.
	struct GATE
	{
		uint64_t iPlacementId = 0u;
		MAP_PLACEMENT_RECORD Base;
	};

	// ---- document ----------------------------------------------------------------------
	// 호출 위치 · CColosseumMatchStart::Number
	// row에서 pKey 필드를 찾는다. 필수 필드가 빠지면 예외로 거부한다.
	static const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& row, const char* pKey)
	{
		const DATA_JSON_VALUE* pValue = row.Find(pKey);
		// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
		if (nullptr == pValue)
		{
			throw runtime_error(string("missing field: ") + pKey);
		}
		return *pValue;
	}
	// 대표 호출 위치 · CColosseumMatchStart::Rect
	// pKey로 지정한 JSON 값을 숫자 형식으로 읽는다.
	static f32_t Number(const DATA_JSON_VALUE& row, const char* pKey, double lo, double hi)
	{
		const DATA_JSON_VALUE& value = Field(row, pKey);
		if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < lo ||
			value.Get_Number() > hi)
		{
			throw runtime_error(string("invalid number: ") + pKey);
		}
		return static_cast<f32_t>(value.Get_Number());
	}
	// 호출 위치 · CColosseumMatchStart::Color
	// pKey로 지정한 JSON 값을 배열 형식으로 읽는다.
	static const DATA_JSON_VALUE::ARRAY& Array(const DATA_JSON_VALUE& row, const char* pKey)
	{
		const DATA_JSON_VALUE& value = Field(row, pKey);
		if (!value.Is_Array())
		{
			throw runtime_error(string("invalid array: ") + pKey);
		}
		return value.Get_Array();
	}
	// 호출 위치 · CColosseumMatchStart::Load_Document
	// pKey로 지정한 JSON 값을 문자열 형식으로 읽는다.
	static wstring Text(const DATA_JSON_VALUE& row, const char* pKey)
	{
		const DATA_JSON_VALUE& value = Field(row, pKey);
		wstring strOut;
		if (!value.Is_String() || !CWorldPlayerNameplateView::Try_ConvertUtf8(value.Get_String(), strOut) ||
			strOut.empty())
		{
			throw runtime_error(string("invalid text: ") + pKey);
		}
		return strOut;
	}
	// 호출 위치 · CColosseumMatchStart::Load_Document
	// rect의 "w" 필드를 0.5에 대응시켜 읽는다. 함께 확인하는 필드는 "dx", "y", "h"이다.
	static STAGE_RECT Rect(const DATA_JSON_VALUE& row, const char* pKey)
	{
		const DATA_JSON_VALUE& rect = Field(row, pKey);
		STAGE_RECT out;
		out.fDx = Number(rect, "dx", -5000, 5000);
		out.fY = Number(rect, "y", -5000, 5000);
		out.fW = Number(rect, "w", 0.5, 5000);
		out.fH = Number(rect, "h", 0.5, 5000);
		return out;
	}
	// 호출 위치 · CColosseumMatchStart::Load_Document
	// 입력 JSON 값을 숫자 형식으로 읽는다.
	static float4_t Color(const DATA_JSON_VALUE& row, const char* pKey)
	{
		const DATA_JSON_VALUE::ARRAY& values = Array(row, pKey);
		if (4u != values.size())
		{
			throw runtime_error(string("invalid colour: ") + pKey);
		}
		f32_t fRgba[4] = {};
		for (size_t i = 0; i < 4u; ++i)
		{
			// 판단 1. 색은 네 채널을 함께 사용한다. 채널 수가 맞은 뒤에도 각 값이 유한한 숫자인지 확인해 렌더 입력에 잘못된 색이 들어가지 않게 한다.
			if (!values[i].Is_Number() || !std::isfinite(values[i].Get_Number()) || values[i].Get_Number() < 0.0 ||
				values[i].Get_Number() > 1.0)
			{
				throw runtime_error(string("invalid colour value: ") + pKey);
			}
			fRgba[i] = static_cast<f32_t>(values[i].Get_Number());
		}
		return float4_t(fRgba[0], fRgba[1], fRgba[2], fRgba[3]);
	}

	// 호출 위치 · CColosseumMatchStart::Load_All
	// path 경로를 바이너리 스트림 input으로 열어 읽는다. curve.Get_String가 "LINEAR"인 분기에서는 doc.eGateCurve에 CURVE::LINEAR를 기록한다.
	bool_t Load_Document()
	{
		try
		{
			const std::filesystem::path path = CProjectDataRoot::Resolve(L"Camera/ColosseumMatchStart.json");
			if (std::filesystem::file_size(path) > 1048576u)
			{
				throw runtime_error("document exceeds 1 MiB");
			}
			ifstream input(path, std::ios::binary);
			ostringstream bytes;
			bytes << input.rdbuf();
			DATA_JSON_VALUE root;
			string error;
			if (!input || !CDataJson::Parse(bytes.str(), root, error))
			{
				throw runtime_error("parse failed: " + error);
			}
			const DATA_JSON_VALUE& schema = Field(root, "schema");
			// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!schema.Is_String() || "lostark.colosseum-match-start" != schema.Get_String() ||
				1.f != Number(root, "formatVersion", 1, 1))
			{
				throw runtime_error("wrong schema");
			}

			DOCUMENT doc;
			const DATA_JSON_VALUE& count = Field(root, "countdown");
			doc.fTotalMs = Number(count, "totalMs", 1000, 30000);
			doc.fStartHoldMs = Number(count, "startTextHoldMs", 0, 30000);
			doc.fStartFadeMs = Number(count, "startTextFadeMs", 0, 30000);
			doc.strTitle = Text(count, "titleText");
			doc.strRemainLine = Text(count, "remainLine");
			doc.strAnnounceLine = Text(count, "announceLine");
			doc.strStartText = Text(count, "startText");
			// 판단 2. doc.Bar에 넣을 값은 Array(count, "bar")의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& key : Array(count, "bar"))
			{
				doc.Bar.push_back({Number(key, "remainingMs", 0, 60000), Number(key, "fraction", 0, 1)});
			}
			if (doc.Bar.size() < 2u)
			{
				throw runtime_error("the bar needs at least two keys");
			}
			for (size_t i = 1; i < doc.Bar.size(); ++i)
			{
				if (doc.Bar[i].fRemainingMs >= doc.Bar[i - 1].fRemainingMs)
				{
					throw runtime_error("bar keys must run from the largest remainingMs down");
				}
			}
			const DATA_JSON_VALUE& layout = Field(count, "layout");
			doc.fTitleCenterY = Number(layout, "titleCenterY", -1000, 2000);
			doc.fRemainCenterY = Number(layout, "remainCenterY", -1000, 2000);
			doc.fAnnounceCenterY = Number(layout, "announceCenterY", -1000, 2000);
			doc.fTitleWidth = Number(layout, "titleWidth", 1, 4000);
			doc.fRemainWidth = Number(layout, "remainWidth", 1, 4000);
			doc.fAnnounceWidth = Number(layout, "announceWidth", 1, 4000);
			const DATA_JSON_VALUE& banner = Field(layout, "banner");
			doc.Gradient = Rect(banner, "gradient");
			doc.BarFrame = Rect(banner, "barFrame");
			doc.BarFill = Rect(banner, "barFill");
			doc.AnnounceBg = Rect(layout, "announceBg");
			const DATA_JSON_VALUE& colors = Field(count, "colors");
			doc.Title = Color(colors, "title");
			doc.Remain = Color(colors, "remainLine");
			doc.Announce = Color(colors, "announce");
			doc.AnnounceGlow = Color(colors, "announceGlow");
			doc.Shadow = Color(colors, "shadow");

			const DATA_JSON_VALUE& gate = Field(root, "gate");
			doc.fGateDelayMs = Number(gate, "delayAfterStartMs", 0, 30000);
			doc.fGateDurationMs = Number(gate, "durationMs", 1, 30000);
			doc.fGateSinkMeters = Number(gate, "sinkMeters", 0, 50);
			const DATA_JSON_VALUE& curve = Field(gate, "curve");
			if (!curve.Is_String())
			{
				throw runtime_error("invalid gate curve");
			}
			if ("LINEAR" == curve.Get_String())
			{
				doc.eGateCurve = CURVE::LINEAR;
			}
			else if ("OUT_CUBIC" == curve.Get_String())
			{
				doc.eGateCurve = CURVE::OUT_CUBIC;
			}
			else if ("IN_CUBIC" == curve.Get_String())
			{
				doc.eGateCurve = CURVE::IN_CUBIC;
			}
			else if ("SMOOTH" == curve.Get_String())
			{
				doc.eGateCurve = CURVE::SMOOTH;
			}
			else
			{
				throw runtime_error("unknown gate curve");
			}
			for (const DATA_JSON_VALUE& id : Array(gate, "placements"))
			{
				if (!id.Is_String() || id.Get_String().empty())
				{
					throw runtime_error("invalid gate placement id");
				}
				doc.GatePlacements.push_back(id.Get_String());
			}
			m_Doc = std::move(doc);
			return true;
		}
		catch (const exception& e)
		{
			m_strStatus = string("Colosseum match-start document rejected: ") + e.what();
			OutputDebugStringA(("[Colosseum.MatchStart] " + m_strStatus + "\n").c_str());
			return false;
		}
	}

	// ---- load --------------------------------------------------------------------------
	// 대표 호출 위치 · CColosseumMatchStart::Restart
	// false 값을 m_bReady에 기록한다. Show_View에 false를 인자로 전달한다.
	bool_t Load_All()
	{
		Release();
		m_bReady = false;
		// 판단 1. Bind_Gates 호출은 Load_Document 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (nullptr == m_pMap || !Load_Document() || !Create_View())
		{
			return false;
		}
		Bind_Gates();
		m_strStatus.clear();
		if (m_Gates.size() != m_Doc.GatePlacements.size())
		{
			m_strStatus = "gate: " + std::to_string(m_Doc.GatePlacements.size() - m_Gates.size()) + " of " +
						  std::to_string(m_Doc.GatePlacements.size()) + " placements were not found in this map";
		}
		m_bReady = true;
		Show_View(false, false);
		return true;
	}

	// 호출 위치 · CColosseumMatchStart::Load_All
	// 경기 시작 카운트다운 UI를 만들고 필수 슬롯이 모두 있는지 확인한다. 누락 시 스프라이트와 뷰를 정리하고 성공하면 HUD 레이어에 배치한다.
	bool_t Create_View()
	{
		m_pView = std::make_unique<CUILayoutRuntime>(
			m_pDevice,
			m_pContext,
			m_iLevelIndex,
			TEXT("Layer_ColosseumMatchStart"),
			L"UI/Colosseum/MatchCountdown_Layout.json");
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
		for (const char* pId : SLOT_IDS)
		{
			// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
			if (!m_pView->Get_SlotRect(pId, fX, fY, fW, fH))
			{
				m_strStatus = string("MatchCountdown_Layout.json is missing slot ") + pId;
				OutputDebugStringA(("[Colosseum.MatchStart] " + m_strStatus + "\n").c_str());
				m_pView->Release_Sprites();
				m_pView.reset();
				return false;
			}
		}
		m_pView->Set_UISortLayer(UI_TEXT_LAYER::HUD);
		return true;
	}

	// 호출 위치 · CColosseumMatchStart::Load_All
	// m_Gates에 보관한 항목을 비운다. 0.f 값을 m_fAppliedSink에 대응시켜 기록한다.
	void Bind_Gates()
	{
		m_Gates.clear();
		m_fAppliedSink = 0.f;
		// 판단 1. m_Gates에 넣을 값은 m_Doc.GatePlacements의 각 항목에서 가져온다.
		for (const string& strSourceId : m_Doc.GatePlacements)
		{
			// 판단 1-1. m_Gates에 넣을 값은 m_pMap->Get_MutablePlacements()의 각 항목에서 가져온다.
			for (const MAP_RUNTIME_PLACED_ENTRY& entry : m_pMap->Get_MutablePlacements())
			{
				// 판단 1-1-1. 이번 순회의 ID 기준은 strSourceId이다. entry.record.sourcePlacementId 값이 다르면 이 항목을 건너뛴다.
				if (entry.record.sourcePlacementId != strSourceId)
				{
					continue;
				}
				GATE gate;
				gate.iPlacementId = entry.record.placementId;
				gate.Base = entry.record;
				m_Gates.push_back(std::move(gate));
				break;
			}
		}
	}

	// ---- gate --------------------------------------------------------------------------
	// 호출 위치 · CColosseumMatchStart::Update (반환값을 fSink에 저장)
	// m_Doc.fGateSinkMeters와 fEased의 곱을 반환한다.
	f32_t Compute_GateSink() const
	{
		const f32_t fStart = m_Doc.fTotalMs + m_Doc.fGateDelayMs;
		const f32_t fRatio = std::clamp((m_fClockMs - fStart) / m_Doc.fGateDurationMs, 0.f, 1.f);
		f32_t fEased = fRatio;
		switch (m_Doc.eGateCurve)
		{
		case CURVE::OUT_CUBIC:
			fEased = 1.f - (1.f - fRatio) * (1.f - fRatio) * (1.f - fRatio);
			break;
		case CURVE::IN_CUBIC:
			fEased = fRatio * fRatio * fRatio;
			break;
		case CURVE::SMOOTH:
			fEased = fRatio * fRatio * (3.f - 2.f * fRatio);
			break;
		default:
			break;
		}
		return m_Doc.fGateSinkMeters * fEased;
	}

	/* Writes every gate leaf at its placed pose lowered by fSink metres. 0 is the placed pose. */
	// 대표 호출 위치 · CColosseumMatchStart::Reset
	// m_pMap가 null인 경우 또는 m_Gates가 비어 있는 경우 이 단계에서 반환한다. fSink 값을 m_fAppliedSink에 기록한다. CMapAssetManager::Apply_PlacementTransform에 대상 Level과 catalog, 현재 배치, 이번 자세를 전달한다.
	void Apply_Gate(const f32_t fSink)
	{
		if (nullptr == m_pMap || m_Gates.empty())
		{
			m_fAppliedSink = fSink;
			return;
		}
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements = m_pMap->Get_MutablePlacements();
		// 판단 1. m_Gates에는 개별 적용 대상이 들어 있다. staged.position.y 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
		for (const GATE& gate : m_Gates)
		{
			MAP_RUNTIME_PLACED_ENTRY* pEntry = nullptr;
			for (MAP_RUNTIME_PLACED_ENTRY& entry : placements)
			{
				if (entry.record.placementId == gate.iPlacementId)
				{
					pEntry = &entry;
					break;
				}
			}
			// 판단 1-1. staged.position.y 갱신에 필요한 pEntry의 조건을 먼저 확인한다. nullptr == pEntry인 경우에는 다음 항목으로 넘어간다.
			if (nullptr == pEntry)
			{
				continue;
			}
			MAP_PLACEMENT_RECORD staged = gate.Base;
			staged.position.y -= fSink;
			string strStatus;
			if (CMapAssetManager::PLACEMENT_TRANSFORM_RESULT::APPLIED != CMapAssetManager::Apply_PlacementTransform(
																			 m_iLevelIndex,
																			 m_pMap->Get_Catalog(),
																			 *pEntry,
																			 staged,
																			 strStatus))
			{
				m_strStatus = "gate leaf could not move: " + strStatus;
			}
		}
		/* A failed leaf is reported in the status line; retrying every frame would only repeat it. */
		m_fAppliedSink = fSink;
	}

	// ---- view --------------------------------------------------------------------------
	// 대표 호출 위치 · CColosseumMatchStart::Reset
	// m_pView가 null인 경우 이 단계에서 반환한다. 입력 bBanner와 "Count_TopGradient"를 m_pView->Set_SlotVisible에 전달한다.
	void Show_View(const bool_t bBanner, const bool_t bAnnounce)
	{
		// 판단 1. m_pView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == m_pView)
		{
			return;
		}
		m_pView->Set_SlotVisible("Count_TopGradient", bBanner);
		m_pView->Set_SlotVisible("Count_BarFrame", bBanner);
		m_pView->Set_SlotVisible("Count_BarFill", bBanner);
		m_pView->Set_SlotVisible("Count_AnnounceBg", bAnnounce);
	}

	/* The layout document only carries the 16:9 default. Every slot is re-placed in stage space
	   (1920 x 1080, x from the screen centre, uniform scale by height) so a wider window keeps the
	   art's proportions; CUILayoutRuntime maps its reference rect to the viewport per axis, so the
	   rect is converted back through that mapping. */
	// 호출 위치 · CColosseumMatchStart::Place_Slots (rect에 m_Doc.Gradient 전달)
	// 뷰포트 높이와 가로 중심을 기준으로 연출 사각형을 1280×720 UI 좌표에 맞춰 지정 슬롯에 배치한다.
	void Place(const char* pId, const STAGE_RECT& rect)
	{
		const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();
		if (nullptr == m_pView || vViewport.x <= 0.f || vViewport.y <= 0.f)
		{
			return;
		}
		const f32_t fScale = vViewport.y / STAGE_H;
		const f32_t fToRefX = 1280.f / vViewport.x, fToRefY = 720.f / vViewport.y;
		m_pView->Set_SlotRect(
			pId,
			(vViewport.x * 0.5f + rect.fDx * fScale) * fToRefX,
			rect.fY * fScale * fToRefY,
			rect.fW * fScale * fToRefX,
			rect.fH * fScale * fToRefY);
	}

	// 호출 위치 · CColosseumMatchStart::Update
	// 카운트다운 그라데이션·바·프레임 등 시작 UI 슬롯에 문서가 지정한 배치값을 적용한다.
	void Place_Slots()
	{
		Place("Count_TopGradient", m_Doc.Gradient);
		Place("Count_BarFrame", m_Doc.BarFrame);
		Place("Count_BarFill", m_Doc.BarFill);
		Place("Count_AnnounceBg", m_Doc.AnnounceBg);
	}

	// 호출 위치 · CColosseumMatchStart::Update_Bar
	f32_t Sample_Bar(const f32_t fRemainingMs) const
	{
		const vector<BAR_KEY>& keys = m_Doc.Bar;
		// 판단 1. fRemainingMs >= keys.front().fRemainingMs 조건이 맞는 경우 keys.front().fFraction를 반환한다.
		if (fRemainingMs >= keys.front().fRemainingMs)
		{
			return keys.front().fFraction;
		}
		for (size_t i = 1; i < keys.size(); ++i)
		{
			if (fRemainingMs >= keys[i].fRemainingMs)
			{
				const f32_t fSpan = keys[i - 1].fRemainingMs - keys[i].fRemainingMs;
				const f32_t fRatio = fSpan > 0.f ? (fRemainingMs - keys[i].fRemainingMs) / fSpan : 1.f;
				return keys[i].fFraction + (keys[i - 1].fFraction - keys[i].fFraction) * fRatio;
			}
		}
		return keys.back().fFraction;
	}

	// 호출 위치 · CColosseumMatchStart::Update
	// m_pView가 null인 경우 이 단계에서 반환한다. m_pView->Set_SlotVisible에 "Count_BarFill"를 인자로 전달한다.
	void Update_Bar()
	{
		// 판단 1. m_pView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == m_pView)
		{
			return;
		}
		const f32_t fFraction = std::clamp(
			m_bServerClock ? (m_Doc.fTotalMs - m_fClockMs) / (std::max)(1.f, m_Doc.fTotalMs)
						   : Sample_Bar((std::max)(0.f, m_Doc.fTotalMs - m_fClockMs)),
			0.f,
			1.f);
		m_pView->Set_SlotVisible("Count_BarFill", fFraction > 0.001f);
		m_pView->Set_SlotFillRatio("Count_BarFill", fFraction);
	}

	/* The announce (count digits and then the start text) holds, then fades after the start. */
	// 대표 호출 위치 · CColosseumMatchStart::Render (반환값을 fAlpha에 저장)
	// m_Doc.fStartFadeMs 값이 0.f 이하인 경우 0을 반환한다.
	f32_t Announce_Alpha() const
	{
		const f32_t fHoldEnd = m_Doc.fTotalMs + m_Doc.fStartHoldMs;
		if (m_fClockMs < fHoldEnd)
		{
			return 1.f;
		}
		// 판단 1. m_Doc.fStartFadeMs는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (m_Doc.fStartFadeMs <= 0.f)
		{
			return 0.f;
		}
		return std::clamp(1.f - (m_fClockMs - fHoldEnd) / m_Doc.fStartFadeMs, 0.f, 1.f);
	}

	// 호출 위치 · CColosseumMatchStart::Update
	// m_pView->Set_SlotTintMultiplier에 "Count_AnnounceBg"를 인자로 전달한다.
	void Update_Announce_Alpha()
	{
		if (m_pView)
		{
			m_pView->Set_SlotTintMultiplier("Count_AnnounceBg", float4_t(1.f, 1.f, 1.f, Announce_Alpha()));
		}
	}

	// ---- text --------------------------------------------------------------------------
	// 대표 호출 위치 · CColosseumMatchStart::Render (strTemplate에 m_Doc.strRemainLine 전달)
	// 표시 문자열 템플릿에서 {0} 자리를 해당 숫자로 치환한다.
	static wstring Fill_Number(wstring strTemplate, const wstring& strNumber)
	{
		const wstring strToken = L"{0}";
		const size_t iAt = strTemplate.find(strToken);
		if (wstring::npos != iAt)
		{
			strTemplate.replace(iAt, strToken.size(), strNumber);
		}
		return strTemplate;
	}
	// 호출 위치 · CColosseumMatchStart::Render (반환값을 strDigits에 저장)
	// (iValue < 10u 조건을 만족하는 경우 L"0" : L"") + std:를 반환한다. 그 밖에는 to_wstring(iValue)를 반환한다.
	static wstring Two_Digits(const uint32_t iValue)
	{
		return (iValue < 10u ? L"0" : L"") + std::to_wstring(iValue);
	}

	/* Font sizes follow the measured retail text widths (stage px) instead of a guessed point size,
	   so the lines keep their proportions whatever font atlas is picked for the window size. */
	// 호출 위치 · CColosseumMatchStart::Refit_Fonts (strReference에 m_Doc.strTitle 전달)
	// UILabelFont::Resolve에 FONT_PROBE_PX, fScale를 인자로 전달한다.
	f32_t Fit_Px(
		CGameInstance& gameInstance,
		const wstring& strReference,
		const f32_t fTargetStagePx,
		const f32_t fViewportHeight) const
	{
		f32_t fScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(TEXT("Font_YG760"), FONT_PROBE_PX, fScale);
		const float2_t vSize = gameInstance.Measure_Text(strFont, strReference.c_str());
		const f32_t fMeasured = vSize.x * fScale;
		const f32_t fTarget = fTargetStagePx * fViewportHeight / STAGE_H;
		return fMeasured > 0.001f ? FONT_PROBE_PX * fTarget / fMeasured : FONT_PROBE_PX;
	}

	// 호출 위치 · CColosseumMatchStart::Render (fViewportHeight에 vViewport.y 전달)
	// fViewportHeight 값을 m_fFittedViewportH에 기록한다.
	void Refit_Fonts(CGameInstance& gameInstance, const f32_t fViewportHeight)
	{
		if (std::abs(fViewportHeight - m_fFittedViewportH) < 0.5f)
		{
			return;
		}
		m_fFittedViewportH = fViewportHeight;
		m_fTitlePx = Fit_Px(gameInstance, m_Doc.strTitle, m_Doc.fTitleWidth, fViewportHeight);
		m_fRemainPx =
			Fit_Px(gameInstance, Fill_Number(m_Doc.strRemainLine, L"03"), m_Doc.fRemainWidth, fViewportHeight);
		m_fAnnouncePx =
			Fit_Px(gameInstance, Fill_Number(m_Doc.strAnnounceLine, L"2"), m_Doc.fAnnounceWidth, fViewportHeight);
	}

	// 호출 위치 · CColosseumMatchStart::Render (strText에 m_Doc.strTitle 전달)
	// strText가 비어 있는 경우 또는 fPx 값이 0.f 이하인 경우 이 단계에서 반환한다. 입력 fPx와 fScale를 UILabelFont::Resolve에 전달한다.
	static void Draw_Line(
		CGameInstance& gameInstance,
		const wstring& strText,
		const f32_t fCenterX,
		const f32_t fCenterY,
		const f32_t fPx,
		const float4_t& color,
		const float4_t& outline,
		const f32_t fAlpha,
		const f32_t fStageScale,
		const f32_t fStrokeStage)
	{
		// 판단 1. Resolve 호출에 필요한 strText의 조건을 먼저 확인한다. strText.empty() || fPx <= 0.f인 경우에는 이 호출을 끝낸다.
		if (strText.empty() || fPx <= 0.f)
		{
			return;
		}
		f32_t fScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(TEXT("Font_YG760"), fPx, fScale);
		const float2_t vSize = gameInstance.Measure_Text(strFont, strText.c_str());
		const float2_t vPosition(
			std::round(fCenterX - vSize.x * fScale * 0.5f),
			std::round(fCenterY - vSize.y * fScale * 0.5f));
		/* A soft dark edge: the retail glyphs carry a shadow (banner) or a red glow (announce). */
		const f32_t fStroke = (std::max)(1.f, fStrokeStage > 0.f ? fStrokeStage * fStageScale : fStageScale);
		static constexpr f32_t OFFSETS[8][2] =
			{{-1.f, 0.f}, {1.f, 0.f}, {0.f, -1.f}, {0.f, 1.f}, {-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
		const fvector_t vOutline = XMVectorSet(outline.x, outline.y, outline.z, outline.w * fAlpha);
		// 판단 2. OFFSETS에는 개별 적용 대상이 들어 있다. Draw_Text 호출은 그 목록에서 꺼낸 항목마다 수행한다.
		for (const auto& offset : OFFSETS)
		{
			gameInstance.Draw_Text(
				strFont,
				strText.c_str(),
				float2_t(vPosition.x + offset[0] * fStroke, vPosition.y + offset[1] * fStroke),
				vOutline,
				0.f,
				float2_t(0.f, 0.f),
				fScale);
		}
		const fvector_t vColor = XMVectorSet(color.x, color.y, color.z, color.w * fAlpha);
		gameInstance.Draw_Text(strFont, strText.c_str(), vPosition, vColor, 0.f, float2_t(0.f, 0.f), fScale);
	}

	static constexpr f32_t STAGE_H = 1080.f;
	static constexpr f32_t MAX_STEP_MS = 200.f;
	static constexpr f32_t FONT_PROBE_PX = 20.f;

private:
	static constexpr const char* SLOT_IDS[] = {
		"Count_TopGradient", "Count_BarFrame", "Count_BarFill", "Count_AnnounceBg"};

	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	uint32_t m_iLevelIndex = 0u;
	CMapAssetManager* m_pMap = nullptr;
	DOCUMENT m_Doc;
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<GATE> m_Gates;
	bool_t m_bReady = false;
	bool_t m_bRunning = false;
	bool_t m_bPaused = false;
	bool_t m_bSkipStep = false;
	bool_t m_bServerClock = false;
	f32_t m_fClockMs = 0.f;
	f32_t m_fAppliedSink = 0.f;
	f32_t m_fFittedViewportH = 0.f;
	f32_t m_fTitlePx = 0.f, m_fRemainPx = 0.f, m_fAnnouncePx = 0.f;
	string m_strStatus;

public:
	// 매치 시작 연출의 수명이 끝나면 Release 경로로 표시 자원을 정리한다.
	~CColosseumMatchStart()
	{
		Release();
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	// pDevice의 내용을 m_pDevice로 이동해 보관한다. Load_All의 처리 결과를 호출자가 받는 반환값으로 전달한다.
	bool_t Initialize(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const uint32_t iLevelIndex,
		CMapAssetManager* pMap)
	{
		m_pDevice = std::move(pDevice);
		m_pContext = std::move(pContext);
		m_iLevelIndex = iLevelIndex;
		m_pMap = pMap;
		return Load_All();
	}

private:
	// 대표 호출 위치 · CColosseumMatchStart::Load_All
	// m_Gates에 보관한 항목을 비운다.
	void Release()
	{
		// 판단 1. m_pView의 참조를 해제한다.
		if (m_pView)
		{
			m_pView->Set_AllSlotsVisible(false);
			m_pView->Release_Sprites();
			m_pView.reset();
		}
		m_Gates.clear();
		m_fAppliedSink = 0.f;
		m_fFittedViewportH = 0.f;
	}
};

NS_END
