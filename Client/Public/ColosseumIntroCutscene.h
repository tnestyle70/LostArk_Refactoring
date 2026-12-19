#pragma once

#include "Client_Defines.h"
#include "Camera_Free.h"
#include "Character.h"
#include "ClientReplication.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include "Transform.h"
#include "UILabelFont.h"
#include "UILayoutRuntime.h"
#include "UITextOcclusion.h"
#include "WorldPlayerNameplateView.h"

NS_BEGIN(Client)

/* Colosseum match intro, restored from the retail LV_PVP_COLOSSEUM_SCENE01A Matinee
   (Data/Camera/ColosseumIntro.cutscene.json): fade in, an aerial shot of the arena, a cut to the
   lineup shot with both teams facing each other and VS, without job or nickname labels, then
   fade to black. Afterwards the Level's own follow camera and the Server's pen
   positions are back, so each team waits in its holding pen.

	   The Server owns the match clock and roster. The players are the real replicated Characters: while the
   cutscene plays each one is shown at its lineup slot through Character::Set_CutscenePoseOverride
   (presentation transform only), and the pen position from the snapshot returns the moment the
   override is cleared. Input is blocked for the whole time through Is_Active(); the Level gates
   its PlayerController with it and MainApp hides the HUD with it. A missing or invalid document
   only skips the cutscene. */
class CColosseumIntroCutscene final
{
public:

	/* True from level entry until the closing fade has finished: input and HUD stay blocked. */
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CColosseumIntroCutscene& operator=(const CColosseumIntroCutscene&) = delete;
	// CColosseumIntroCutscene의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CLevel_Development::Initialize(Level_Development.cpp)에서 이 형식의 소유 객체를 생성한다.
	CColosseumIntroCutscene() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CColosseumIntroCutscene(const CColosseumIntroCutscene&) = delete;

	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	// PHASE::WAITING 값이 m_ePhase와 같은 경우 또는 PHASE::PLAYING 값이 m_ePhase와 같은 경우 또는 PHASE::RETURN 값이 m_ePhase와 같은 경우 true를 반환한다.
	bool_t Is_Active() const
	{
		return PHASE::WAITING == m_ePhase || PHASE::PLAYING == m_ePhase || PHASE::RETURN == m_ePhase;
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_Development::Render_ColosseumIntroControls(Level_Development.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}

	/* F1 replay controls. Restart re-reads Data/Camera/ColosseumIntro.cutscene.json, so an edited
	   camera/FOV/timing document is picked up without a rebuild. It also recovers from a document
	   that was rejected at level entry. */
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// m_pCamera.lock()가 null인 경우 false를 반환한다. false 값을 m_bPaused에 기록한다. 0.f 값을 m_fClockMs에 대응시켜 기록한다.
	bool_t Restart()
	{
		Stop();
		if (nullptr == m_pCamera.lock())
		{
			m_strStatus = "no gameplay camera to drive";
			m_ePhase = PHASE::FAILED;
			return false;
		}
		// 판단 1. m_strStatus.clear 호출은 Load_Document 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!Load_Document() || !Create_View())
		{
			m_ePhase = PHASE::FAILED;
			return false;
		}
		m_strStatus.clear();
		m_bPaused = false;
		m_fClockMs = 0.f;
		Show_Overlay(false, 1.f);
		m_ePhase = PHASE::WAITING;
		return true;
	}
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	// m_fClockMs를 0.f로 되돌린다.
	void Stop()
	{
		Release();
		m_bPaused = false;
		m_fClockMs = 0.f;
		m_ePhase = PHASE::DONE;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// bPaused 입력으로 계산한 값을 m_bPaused에 저장해 다음 처리에서 사용한다.
	void Set_Paused(const bool_t bPaused)
	{
		if (PHASE::PLAYING == m_ePhase)
		{
			m_bPaused = bPaused;
		}
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	void Seek(const f32_t fMs)
	{
		// 판단 1. fMs 값을 0.f~m_Doc.fDurationMs - 1.f 범위로 제한해 계산한다.
		if (PHASE::PLAYING == m_ePhase && std::isfinite(fMs))
		{
			m_fClockMs = std::clamp(fMs, 0.f, m_Doc.fDurationMs - 1.f);
		}
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 현재 m_bPaused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Paused() const
	{
		return m_bPaused;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// m_ePhase가 PHASE::PLAYING 상태인지 확인한다.
	bool_t Is_Playing() const
	{
		return PHASE::PLAYING == m_ePhase;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 이 객체에 저장된 m_fClockMs(밀리초) 값을 반환한다.
	f32_t Get_ClockMs() const
	{
		return m_fClockMs;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 이 객체에 저장된 m_Doc.fDurationMs(밀리초) 값을 반환한다.
	f32_t Get_DurationMs() const
	{
		return m_Doc.fDurationMs;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// 이 객체에 저장된 m_Doc.fFovXDegrees(도) 값을 반환한다.
	f32_t Get_FovXDegrees() const
	{
		return m_Doc.fFovXDegrees;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// m_Actors의 원소 수를 반환한다.
	size_t Get_ActorCount() const
	{
		return m_Actors.size();
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render_ColosseumIntroControls
	// m_ePhase의 PHASE::WAITING 분기는 "waiting for the local character"로 대응한다.
	const char* Get_PhaseLabel() const
	{
		// 판단 1. 별도 분기가 없는 값은 "stopped"를 반환한다.
		switch (m_ePhase)
		{
		case PHASE::WAITING:
			return "waiting for the local character";
		case PHASE::PLAYING:
			return m_bPaused ? "paused" : "playing";
		case PHASE::RETURN:
			return "closing fade";
		case PHASE::FAILED:
			return "failed";
		default:
			return "stopped";
		}
	}

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	// Is_Active 검사를 통과하지 못한 경우 이 단계에서 반환한다. 0.f 값을 m_fClockMs에 대응시켜 기록한다.
	void Update(const f32_t fTimeDelta, const CClientReplication& replication)
	{
		const auto& match = replication.Get_ColosseumMatchState();
		if (match.iMatchId)
		{
			Update_ServerTimeline(replication, match, replication.Get_ColosseumServerTick());
			return;
		}
		if (!Is_Active())
		{
			return;
		}
		const shared_ptr<CCamera_Free> pCamera = m_pCamera.lock();
		// 판단 1. fTimeDelta가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr == pCamera || !std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
		{
			Release();
			m_ePhase = PHASE::DONE;
			return;
		}
		/* Level activation blocks the frame that first runs this cutscene for seconds. That hitch is
		   load time, not cutscene time: it once skipped the whole 3 s aerial shot. No single frame
		   may advance the clock by more than MAX_STEP_MS, and the frame that starts playback adds
		   nothing. */
		const f32_t fDeltaMs = (std::min)(fTimeDelta * 1000.f, MAX_STEP_MS);
		f32_t fPlayStepMs = fDeltaMs;

		if (PHASE::WAITING == m_ePhase)
		{
			m_fClockMs += fDeltaMs;
			const shared_ptr<CCharacter> pLocal = replication.Get_LocalCharacter();
			LostArk::Shared::PLAYER_ACTION_STATE eAction{};
			if (nullptr != pLocal && nullptr != pLocal->Get_Transform() && pLocal->Try_Get_NetworkActionState(eAction))
			{
				Build_Actors(replication);
				m_fClockMs = 0.f;
				fPlayStepMs = 0.f;
				m_ePhase = PHASE::PLAYING;
			}
			else if (m_fClockMs >= m_Doc.fWaitTimeoutMs)
			{
				m_strStatus = "local character never became ready; cutscene skipped";
				OutputDebugStringA("[Colosseum.Intro] local character never became ready; cutscene skipped\n");
				m_fClockMs = 0.f;
				m_ePhase = PHASE::RETURN;
			}
			else
			{
				Show_Overlay(false, 1.f);
				return;
			}
		}

		if (PHASE::PLAYING == m_ePhase)
		{
			if (!m_bPaused)
			{
				m_fClockMs += fPlayStepMs;
			}
			if (m_fClockMs >= m_Doc.fDurationMs)
			{
				Clear_Actors();
				(void)pCamera->End_PresentationOverride(CAMERA_OWNER);
				m_fClockMs = 0.f;
				m_ePhase = PHASE::RETURN;
			}
			else
			{
				for (const ACTOR& actor : m_Actors)
				{
					// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
					if (const shared_ptr<CCharacter> pCharacter = actor.pCharacter.lock())
					{
						pCharacter->Set_CutscenePoseOverride(actor.vPosition, actor.fYawDegrees);
					}
				}
				Apply_Camera(*pCamera);
				Show_Overlay(true, Sample_Fade(m_fClockMs));
				Update_Vs();
				return;
			}
		}

		// RETURN: the follow camera and the pen positions are already back; reveal them.
		m_fClockMs += fDeltaMs;
		const f32_t fRatio = m_Doc.fReturnFadeMs > 0.f ? m_fClockMs / m_Doc.fReturnFadeMs : 1.f;
		if (fRatio >= 1.f)
		{
			Release();
			m_ePhase = PHASE::DONE;
			return;
		}
		Show_Overlay(false, 1.f - fRatio);
	}

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
	// 가상 렌더 단계에 별도 그리기 명령을 제출하지 않는다.
	void Render()
	{
		// The lineup camera owns the screen: do not draw job or nickname labels over its actors.
	}

private:
	// 호출 위치 · CColosseumIntroCutscene::Update
	// match.ePhase 값이 P::INTRO와 다른 경우 m_ePhase에 PHASE::DONE 열거값을 기록한다.
	void Update_ServerTimeline(
		const CClientReplication& replication,
		const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& match,
		const double serverTick)
	{
		using P = LostArk::Shared::COLOSSEUM_MATCH_PHASE;
		const auto camera = m_pCamera.lock();
		if (!camera || !m_pView || m_ePhase == PHASE::FAILED)
		{
			return;
		}
		if (match.ePhase == P::LOADING || (match.ePhase == P::INTRO && serverTick < match.iPhaseStartTick))
		{
			m_ePhase = PHASE::WAITING;
			Show_Overlay(false, 0.f); // The shared loading view owns this entire interval.
			return;
		}
		if (match.ePhase != P::INTRO)
		{
			if (m_ePhase != PHASE::DONE)
			{
				Clear_Actors();
				(void)camera->End_PresentationOverride(CAMERA_OWNER);
				Show_Overlay(false, 0.f);
				m_ePhase = PHASE::DONE;
			}
			return;
		}
		const f32_t elapsedMs =
			static_cast<f32_t>((std::max)(0.0, serverTick - match.iPhaseStartTick) * (1000.0 / 30.0));
		if (elapsedMs < m_Doc.fDurationMs)
		{
			m_ePhase = PHASE::PLAYING;
			m_fClockMs = elapsedMs;
			// Reconcile actual stable IDs each frame: a departed participant is removed,
			// and a late presentation may never be permanently lost from the lineup.
			Clear_Actors();
			Build_Actors(replication);
			for (const auto& actor : m_Actors)
			{
				// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (const auto character = actor.pCharacter.lock())
				{
					character->Set_CutscenePoseOverride(actor.vPosition, actor.fYawDegrees);
				}
			}
			Apply_Camera(*camera);
			Show_Overlay(true, Sample_Fade(m_fClockMs));
			Update_Vs();
		}
		else
		{
			Clear_Actors();
			(void)camera->End_PresentationOverride(CAMERA_OWNER);
			m_ePhase = PHASE::RETURN;
			m_fClockMs = elapsedMs - m_Doc.fDurationMs;
			Show_Overlay(false, 1.f - std::clamp(m_fClockMs / (std::max)(1.f, m_Doc.fReturnFadeMs), 0.f, 1.f));
		}
	}

	enum class PHASE
	{
		WAITING,
		PLAYING,
		RETURN,
		DONE,
		FAILED
	};

	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Apply_Camera에서 fTimeMs·vEye 값을 읽는다.
	struct SHOT_KEY
	{
		f32_t fTimeMs = 0.f;
		float3_t vEye = {};
	};
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Load_Document에서 fEndMs·fStartMs 필드에 값을 기록한다.
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Apply_Camera에서 Keys 값을 읽는다.
	struct SHOT
	{
		f32_t fStartMs = 0.f, fEndMs = 0.f;
		vector<SHOT_KEY> Keys;
		float3_t vForward = {};
	};
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Load_Document에서 fHideMs·fShowMs 필드에 값을 기록한다.
	struct ROW_TIMING
	{
		f32_t fShowMs = 0.f, fHideMs = 0.f;
	};
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Load_Document에서 fX·fYawDegrees 필드에 값을 기록한다.
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Build_Actors에서 fYawDegrees·iRow 값을 읽는다.
	struct LINEUP_SLOT
	{
		f32_t fX = 0.f, fZ = 0.f, fYawDegrees = 0.f;
		uint32_t iRow = 0u;
	};
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Load_Document에서 fArenaCenterX·fDurationMs 필드에 값을 기록한다.
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Seek에서 fDurationMs 값을 읽는다.
	struct DOCUMENT
	{
		f32_t fDurationMs = 0.f, fReturnFadeMs = 0.f, fWaitTimeoutMs = 0.f;
		f32_t fFloorY = 0.f, fArenaCenterX = 0.f, fFovXDegrees = 75.f, fLetterboxAspect = 2.35f;
		vector<pair<f32_t, f32_t>> Fade;
		vector<SHOT> Shots;
		f32_t fVsShowMs = 0.f, fVsHideMs = 0.f;
		ROW_TIMING Rows[4];
		vector<LINEUP_SLOT> Teams[2];
	};
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Build_Actors에서 fYawDegrees·iRow 필드에 값을 기록한다.
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Update에서 pCharacter 값을 읽는다.
	struct ACTOR
	{
		weak_ptr<CCharacter> pCharacter;
		wstring strJob, strName;
		float3_t vPosition = {};
		f32_t fYawDegrees = 0.f;
		uint32_t iRow = 0u;
	};
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Create_View에서 strId 필드에 값을 기록한다.
	// ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Update_Vs에서 fH·fW 값을 읽는다.
	struct VS_SLOT
	{
		string strId;
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
	};

	// ---- overlay view ------------------------------------------------------------------
	// 대표 호출 위치 · CColosseumIntroCutscene::Restart
	// m_VsSlots에 보관한 항목을 비운다. slot 항목을 m_VsSlots 끝에 추가해 수집한 순서를 보존한다.
	bool_t Create_View()
	{
		m_pView = std::make_unique<CUILayoutRuntime>(
			m_pDevice,
			m_pContext,
			m_iLevelIndex,
			TEXT("Layer_ColosseumIntro"),
			L"UI/Colosseum/IntroCutscene_Layout.json");
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect("Intro_Fade", fX, fY, fW, fH) ||
			!m_pView->Get_SlotRect("Intro_BarTop", fX, fY, fW, fH) ||
			!m_pView->Get_SlotRect("Intro_BarBottom", fX, fY, fW, fH))
		{
			m_strStatus = "IntroCutscene_Layout.json is missing its bar/fade slots";
			Release();
			return false;
		}
		m_pView->Set_UISortLayer(UI_TEXT_LAYER::MODAL);
		m_VsSlots.clear();
		// 판단 2. m_VsSlots에 넣을 값은 VS_SLOTS의 각 항목에서 가져온다.
		for (const char* pId : VS_SLOTS)
		{
			VS_SLOT slot;
			slot.strId = pId;
			if (m_pView->Get_SlotRect(pId, slot.fX, slot.fY, slot.fW, slot.fH))
			{
				m_VsSlots.push_back(std::move(slot));
			}
		}
		/* While this cutscene runs the UI router is in cinematic suppression, which hides every
		   sprite that is not flagged as a cinematic overlay -- the bars, the fade plate and the VS
		   art were all invisible in the first playtest. */
		for (const string& strId : m_pView->Get_SlotIds())
		{
			m_pView->Set_SlotCinematicOverlay(strId, true);
		}
		return true;
	}

	// ---- document ----------------------------------------------------------------------
	// 호출 위치 · CColosseumIntroCutscene::Number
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
	// 호출 위치 · CColosseumIntroCutscene::Load_Document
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
	// 호출 위치 · CColosseumIntroCutscene::Vector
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
	// 호출 위치 · CColosseumIntroCutscene::Load_Document
	// 입력 JSON 값을 숫자 형식으로 읽는다.
	static float3_t Vector(const DATA_JSON_VALUE& row, const char* pKey)
	{
		const DATA_JSON_VALUE::ARRAY& values = Array(row, pKey);
		if (3u != values.size())
		{
			throw runtime_error(string("invalid vector: ") + pKey);
		}
		float3_t out{};
		f32_t* const pOut[3] = {&out.x, &out.y, &out.z};
		for (size_t i = 0; i < values.size(); ++i)
		{
			// 판단 1. 3차원 좌표는 세 성분 모두 유한해야 한다. 형식이나 수치가 잘못된 축을 나머지 두 축과 섞어 장면에 적용하지 않는다.
			if (!values[i].Is_Number() || !std::isfinite(values[i].Get_Number()) ||
				std::abs(values[i].Get_Number()) > 100000.0)
			{
				throw runtime_error(string("invalid coordinate: ") + pKey);
			}
			*pOut[i] = static_cast<f32_t>(values[i].Get_Number());
		}
		return out;
	}

	// 대표 호출 위치 · CColosseumIntroCutscene::Restart
	// path 경로를 바이너리 스트림 input으로 열어 읽는다.
	bool_t Load_Document()
	{
		try
		{
			const std::filesystem::path path = CProjectDataRoot::Resolve(L"Camera/ColosseumIntro.cutscene.json");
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
			if (!schema.Is_String() || "lostark.colosseum-intro" != schema.Get_String() ||
				1.f != Number(root, "formatVersion", 1, 1))
			{
				throw runtime_error("wrong schema");
			}

			DOCUMENT doc;
			doc.fDurationMs = Number(root, "durationMs", 1000, 60000);
			doc.fReturnFadeMs = Number(root, "returnFadeMs", 0, 5000);
			doc.fWaitTimeoutMs = Number(root, "waitForCharacterTimeoutMs", 500, 60000);
			doc.fFloorY = Number(root, "floorY", -1000, 1000);
			doc.fArenaCenterX = Number(root, "arenaCenterX", -1000, 1000);
			doc.fFovXDegrees = Number(root, "fovXDegrees", 20, 150);
			doc.fLetterboxAspect = Number(root, "letterboxAspect", 1, 4);
			// 판단 1. doc.Fade에 넣을 값은 Array(root, "fade")의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& key : Array(root, "fade"))
			{
				doc.Fade.emplace_back(Number(key, "timeMs", 0, 60000), Number(key, "value", 0, 1));
			}
			if (doc.Fade.empty())
			{
				throw runtime_error("empty fade");
			}
			for (const DATA_JSON_VALUE& shotRow : Array(root, "shots"))
			{
				SHOT shot;
				shot.fStartMs = Number(shotRow, "startMs", 0, 60000);
				shot.fEndMs = Number(shotRow, "endMs", 0, 60000);
				shot.vForward = Vector(shotRow, "forward");
				for (const DATA_JSON_VALUE& keyRow : Array(shotRow, "keys"))
				{
					shot.Keys.push_back({Number(keyRow, "timeMs", 0, 60000), Vector(keyRow, "eye")});
				}
				if (shot.Keys.empty() || shot.fEndMs <= shot.fStartMs ||
					(!doc.Shots.empty() && shot.fStartMs < doc.Shots.back().fEndMs))
				{
					throw runtime_error("invalid shot order");
				}
				doc.Shots.push_back(std::move(shot));
			}
			if (doc.Shots.empty() || 0.f != doc.Shots.front().fStartMs)
			{
				throw runtime_error("cutscene must start with a shot at 0");
			}
			const DATA_JSON_VALUE& vs = Field(root, "vs");
			doc.fVsShowMs = Number(vs, "showMs", 0, 60000);
			doc.fVsHideMs = Number(vs, "hideMs", 0, 60000);
			const DATA_JSON_VALUE::ARRAY& rows = Array(root, "rows");
			if (4u != rows.size())
			{
				throw runtime_error("expected four name rows");
			}
			for (size_t i = 0; i < 4u; ++i)
			{
				doc.Rows[i].fShowMs = Number(rows[i], "showMs", 0, 60000);
				doc.Rows[i].fHideMs = Number(rows[i], "hideMs", 0, 60000);
			}
			const DATA_JSON_VALUE& teams = Field(root, "teams");
			const char* const pTeamKeys[2] = {"A", "B"};
			for (size_t t = 0; t < 2u; ++t)
			{
				for (const DATA_JSON_VALUE& slotRow : Array(teams, pTeamKeys[t]))
				{
					LINEUP_SLOT slot;
					slot.fX = Number(slotRow, "x", -1000, 1000);
					slot.fZ = Number(slotRow, "z", -1000, 1000);
					slot.fYawDegrees = Number(slotRow, "yawDegrees", -720, 720);
					slot.iRow = static_cast<uint32_t>(Number(slotRow, "row", 0, 3));
					doc.Teams[t].push_back(slot);
				}
				if (doc.Teams[t].size() != 4u)
				{
					throw runtime_error("expected four lineup slots per team");
				}
			}
			m_Doc = std::move(doc);
			return true;
		}
		catch (const exception& e)
		{
			m_strStatus = string("Colosseum intro document rejected: ") + e.what();
			OutputDebugStringA(("[Colosseum.Intro] " + m_strStatus + "\n").c_str());
			return false;
		}
	}

	// ---- actors ------------------------------------------------------------------------
	// 호출 위치 · CColosseumIntroCutscene::Build_Actors (eClass에 player.eCharacterClass 전달)
	// 캐릭터 직업 식별자를 UI에 표시할 직업명으로 바꾼다.
	static const wchar_t* Job_Name(const CHARACTER_CLASS_ID eClass)
	{
		switch (eClass)
		{
		case CHARACTER_CLASS_ID::WARLORD:
			return L"\xC6CC\xB85C\xB4DC";
		case CHARACTER_CLASS_ID::LANCE_MASTER:
			return L"\xCC3D\xC220\xC0AC";
		case CHARACTER_CLASS_ID::ARTIST:
			return L"\xB3C4\xD654\xAC00";
		case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
			return L"\xAC00\xB514\xC5B8\xB098\xC774\xD2B8";
		case CHARACTER_CLASS_ID::DIMENSIONMASTER:
			return L"\xCC28\xC6D0\xC220\xC0AC";
		case CHARACTER_CLASS_ID::SLAYER:
			return L"\xC2AC\xB808\xC774\xC5B4";
		case CHARACTER_CLASS_ID::GUNSLINGER:
			return L"\xAC74\xC2AC\xB9C1\xC5B4";
		default:
			return L"";
		}
	}

	/* The actual server roster is the only team/slot authority, not world X or entity order. */
	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	// m_Actors에 보관한 항목을 비운다. teams[t] 항목을 first 값의 오름차순으로 정렬한다.
	void Build_Actors(const CClientReplication& replication)
	{
		vector<REPLICATED_PLAYER_VIEW> players;
		replication.Collect_PlayerViews(players);
		const auto& match = replication.Get_ColosseumMatchState();
		vector<pair<LostArk::Shared::NET_ENTITY_ID, ACTOR>> teams[2];
		for (const REPLICATED_PLAYER_VIEW& player : players)
		{
			const shared_ptr<CCharacter> pCharacter = player.pCharacter.lock();
			if (nullptr == pCharacter || nullptr == pCharacter->Get_Transform() || pCharacter->Is_ShipPresentation())
			{
				continue;
			}
			ACTOR actor;
			actor.pCharacter = pCharacter;
			actor.strJob = Job_Name(player.eCharacterClass);
			(void)CWorldPlayerNameplateView::Try_ConvertUtf8(player.strNickname, actor.strName);
			const auto row = std::find_if(
				match.Participants.begin(),
				match.Participants.end(),
				[&](const auto& entry)
				{
					return entry.iNetEntityId == player.iNetEntityId && entry.iPlayerId == player.iPlayerId;
				});
			if (row != match.Participants.end() && row->bParticipant && row->iTeam < 2u &&
				row->iArrivalIndex < LostArk::Shared::MAX_COLOSSEUM_COMBAT_PLAYERS)
			{
				teams[row->iTeam].emplace_back(row->iArrivalIndex, std::move(actor));
			}
			else if (!match.iMatchId && player.isLocal) // Explicit no-match F1 camera preview only.
			{
				teams[0].emplace_back(0u, std::move(actor));
			}
		}
		m_Actors.clear();
		for (size_t t = 0; t < 2u; ++t)
		{
			std::sort(
				teams[t].begin(),
				teams[t].end(),
				[](const auto& a, const auto& b)
				{
					return a.first < b.first;
				});
			// 판단 1. m_Actors에 넣을 값은 teams[t]의 각 항목에서 가져온다.
			for (auto& participant : teams[t])
			{
				const auto slotIndex = participant.first / 2u;
				// 판단 1-1. slotIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
				if (slotIndex >= m_Doc.Teams[t].size())
				{
					continue;
				}
				ACTOR actor = std::move(participant.second);
				const LINEUP_SLOT& slot = m_Doc.Teams[t][slotIndex];
				actor.vPosition = float3_t(slot.fX, m_Doc.fFloorY, slot.fZ);
				actor.fYawDegrees = slot.fYawDegrees;
				actor.iRow = slot.iRow;
				m_Actors.push_back(std::move(actor));
			}
		}
	}

	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	// m_Actors에 보관한 항목을 비운다.
	void Clear_Actors()
	{
		for (const ACTOR& actor : m_Actors)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const shared_ptr<CCharacter> pCharacter = actor.pCharacter.lock())
			{
				pCharacter->Clear_CutscenePoseOverride();
			}
		}
		m_Actors.clear();
	}

	// ---- camera / overlay --------------------------------------------------------------
	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	f32_t Sample_Fade(const f32_t fMs) const
	{
		const auto& keys = m_Doc.Fade;
		// 판단 1. fMs <= keys.front().first 조건이 맞는 경우 keys.front().second를 반환한다.
		if (fMs <= keys.front().first)
		{
			return keys.front().second;
		}
		for (size_t i = 1; i < keys.size(); ++i)
		{
			if (fMs <= keys[i].first)
			{
				const f32_t fSpan = keys[i].first - keys[i - 1].first;
				const f32_t fRatio = fSpan > 0.f ? (fMs - keys[i - 1].first) / fSpan : 1.f;
				return keys[i - 1].second + (keys[i].second - keys[i - 1].second) * fRatio;
			}
		}
		return keys.back().second;
	}

	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	// m_Doc.fFovXDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
	void Apply_Camera(CCamera_Free& camera)
	{
		const SHOT* pShot = &m_Doc.Shots.front();
		for (const SHOT& shot : m_Doc.Shots)
		{
			// 판단 1. 현재 시각에 이미 시작한 샷에서 카메라 키를 평가한다. 아직 시작하지 않은 다음 샷이 현재 자세를 덮지 않게 한다.
			if (shot.fStartMs <= m_fClockMs)
			{
				pShot = &shot;
			}
		}
		float3_t vEye = pShot->Keys.front().vEye;
		for (size_t i = 1; i < pShot->Keys.size(); ++i)
		{
			if (m_fClockMs > pShot->Keys[i].fTimeMs)
			{
				vEye = pShot->Keys[i].vEye;
				continue;
			}
			const SHOT_KEY& a = pShot->Keys[i - 1];
			const SHOT_KEY& b = pShot->Keys[i];
			const f32_t fSpan = b.fTimeMs - a.fTimeMs;
			const f32_t fRatio = fSpan > 0.f ? std::clamp((m_fClockMs - a.fTimeMs) / fSpan, 0.f, 1.f) : 1.f;
			vEye = float3_t(
				a.vEye.x + (b.vEye.x - a.vEye.x) * fRatio,
				a.vEye.y + (b.vEye.y - a.vEye.y) * fRatio,
				a.vEye.z + (b.vEye.z - a.vEye.z) * fRatio);
			break;
		}
		const float3_t vLook(
			vEye.x + pShot->vForward.x * 10.f,
			vEye.y + pShot->vForward.y * 10.f,
			vEye.z + pShot->vForward.z * 10.f);
		/* The retail FOV is horizontal for the letterboxed frame; keep that horizontal angle at any
		   window aspect and let the bars cut the vertical range. */
		const f32_t fAspect = camera.Get_AspectRatio() > 0.1f ? camera.Get_AspectRatio() : 16.f / 9.f;
		const f32_t fHalfX = XMConvertToRadians(m_Doc.fFovXDegrees) * 0.5f;
		const f32_t fFovY = XMConvertToDegrees(2.f * std::atan(std::tan(fHalfX) / fAspect));
		if (camera.Begin_PresentationOverride(CAMERA_OWNER, Engine::CCamera::PRESENTATION_PRIORITY::SERVER_CINEMATIC))
		{
			(void)camera.Apply_PresentationPose(CAMERA_OWNER, vEye, vLook, fFovY);
		}
	}

	static f32_t Ramp(const f32_t fMs, const f32_t fShowMs, const f32_t fHideMs, const f32_t fRampMs)
	{
		// 판단 1. 현재 시각이 표시 구간 밖이면 0이다. 표시 시작과 종료에는 지정한 밀리초 구간에 걸쳐 불투명도를 선형으로 올리고 내린다.
		if (fMs < fShowMs || fMs >= fHideMs + fRampMs)
		{
			return 0.f;
		}
		if (fMs < fShowMs + fRampMs)
		{
			return (fMs - fShowMs) / fRampMs;
		}
		if (fMs < fHideMs)
		{
			return 1.f;
		}
		return 1.f - (fMs - fHideMs) / fRampMs;
	}

	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	// m_pView가 null인 경우 이 단계에서 반환한다.
	void Show_Overlay(const bool_t bBars, const f32_t fFadeAlpha)
	{
		// 판단 1. m_pView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == m_pView)
		{
			return;
		}
		const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();
		f32_t fBarRef = 0.f;
		if (vViewport.x > 0.f && vViewport.y > 0.f)
		{
			const f32_t fVisible = (std::min)(1.f, (vViewport.x / vViewport.y) / m_Doc.fLetterboxAspect);
			fBarRef = 720.f * (1.f - fVisible) * 0.5f;
		}
		m_pView->Set_SlotVisible("Intro_BarTop", bBars && fBarRef > 0.f);
		m_pView->Set_SlotVisible("Intro_BarBottom", bBars && fBarRef > 0.f);
		if (bBars && fBarRef > 0.f)
		{
			m_pView->Set_SlotRect("Intro_BarTop", 0.f, 0.f, 1280.f, fBarRef);
			m_pView->Set_SlotRect("Intro_BarBottom", 0.f, 720.f - fBarRef, 1280.f, fBarRef);
		}
		m_pView->Set_SlotVisible("Intro_Fade", fFadeAlpha > 0.001f);
		m_pView->Set_SlotTintMultiplier("Intro_Fade", float4_t(1.f, 1.f, 1.f, std::clamp(fFadeAlpha, 0.f, 1.f)));
		if (!bBars)
		{
			for (const VS_SLOT& slot : m_VsSlots)
			{
				m_pView->Set_SlotVisible(slot.strId, false);
			}
		}
	}

	// 대표 호출 위치 · CColosseumIntroCutscene::Update
	// 콜로세움 인트로 시계가 VS 표식의 등장·유지·퇴장 구간 중 어디에 있는지 계산해 슬롯 가시성·크기·투명도를 맞춘다.
	void Update_Vs()
	{
		const f32_t fShow = m_Doc.fVsShowMs;
		f32_t fAlpha = 0.f, fScale = 1.f;
		if (m_fClockMs >= fShow && m_fClockMs < m_Doc.fVsHideMs + VS_RAMP_OUT_MS)
		{
			if (m_fClockMs < fShow + VS_RAMP_IN_MS)
			{
				const f32_t fRatio = (m_fClockMs - fShow) / VS_RAMP_IN_MS;
				fAlpha = fRatio;
				fScale = 1.f + 0.35f * (1.f - fRatio);
			}
			else if (m_fClockMs < m_Doc.fVsHideMs)
			{
				fAlpha = 1.f;
			}
			else
			{
				fAlpha = 1.f - (m_fClockMs - m_Doc.fVsHideMs) / VS_RAMP_OUT_MS;
			}
		}
		// 판단 1. m_VsSlots에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
		for (const VS_SLOT& slot : m_VsSlots)
		{
			m_pView->Set_SlotVisible(slot.strId, fAlpha > 0.001f);
			if (fAlpha <= 0.001f)
			{
				continue;
			}
			const f32_t fCenterX = slot.fX + slot.fW * 0.5f, fCenterY = slot.fY + slot.fH * 0.5f;
			m_pView->Set_SlotRect(
				slot.strId,
				fCenterX - slot.fW * fScale * 0.5f,
				fCenterY - slot.fH * fScale * 0.5f,
				slot.fW * fScale,
				slot.fH * fScale);
			m_pView->Set_SlotTintMultiplier(slot.strId, float4_t(1.f, 1.f, 1.f, std::clamp(fAlpha, 0.f, 1.f)));
		}
	}

	// 빈 문구를 건너뛰고 실제 표시할 텍스트의 크기·색을 준비해 투기장 도입 연출의 한 줄을 그린다.
	static void Draw_Line(
		CGameInstance& gameInstance,
		const wstring& strText,
		const f32_t fCenterX,
		const f32_t fTop,
		const f32_t fPx,
		const fvector_t vColor,
		const f32_t fAlpha,
		const f32_t fRefToScreen)
	{
		// 판단 1. Resolve 호출에 필요한 strText의 조건을 먼저 확인한다. strText.empty()인 경우에는 이 호출을 끝낸다.
		if (strText.empty())
		{
			return;
		}
		f32_t fScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(TEXT("Font_YG760"), fPx, fScale);
		const float2_t vSize = gameInstance.Measure_Text(strFont, strText.c_str());
		const float2_t vPosition(std::round(fCenterX - vSize.x * fScale * 0.5f), std::round(fTop));
		const f32_t fStroke = fRefToScreen >= 1.8f ? 2.f : 1.f;
		static constexpr f32_t OFFSETS[8][2] =
			{{-1.f, 0.f}, {1.f, 0.f}, {0.f, -1.f}, {0.f, 1.f}, {-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
		const fvector_t vOutline = XMVectorSet(0.f, 0.f, 0.f, 0.9f * fAlpha);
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
		gameInstance.Draw_Text(strFont, strText.c_str(), vPosition, vColor, 0.f, float2_t(0.f, 0.f), fScale);
	}

	static constexpr uint64_t CAMERA_OWNER = 0x434f4c4f494e5452ull;
	static constexpr f32_t MAX_STEP_MS = 200.f;
	static constexpr f32_t VS_RAMP_IN_MS = 220.f, VS_RAMP_OUT_MS = 150.f, LABEL_RAMP_MS = 150.f;
	static constexpr f32_t JOB_FONT_REF = 13.f, NAME_FONT_REF = 15.f;
	static constexpr f32_t JOB_OFFSET_REF = 10.f, NAME_OFFSET_REF = 28.f;
	static constexpr const char* VS_SLOTS[] = {
		"Intro_VS_Glow",
		"Intro_VS_Beam",
		"Intro_VS_SparksA",
		"Intro_VS_SparksB",
		"Intro_VS_Flare",
		"Intro_VS_V",
		"Intro_VS_S"};

private:
	PHASE m_ePhase = PHASE::DONE;
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	uint32_t m_iLevelIndex = 0u;
	bool_t m_bPaused = false;
	weak_ptr<CCamera_Free> m_pCamera;
	DOCUMENT m_Doc;
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<VS_SLOT> m_VsSlots;
	vector<ACTOR> m_Actors;
	f32_t m_fClockMs = 0.f;
	string m_strStatus;

public:
	// 투기장 도입 연출이 사라질 때 Release를 호출해 해당 연출의 표시 자원을 정리한다.
	~CColosseumIntroCutscene()
	{
		Release();
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	// pDevice의 내용을 m_pDevice로 이동해 보관한다. Show_Overlay에 false, 1.f를 인자로 전달한다.
	bool_t Initialize(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const uint32_t iLevelIndex,
		const shared_ptr<CCamera_Free>& pCamera)
	{
		m_pDevice = std::move(pDevice);
		m_pContext = std::move(pContext);
		m_iLevelIndex = iLevelIndex;
		m_pCamera = pCamera;
		// 판단 1. Show_Overlay 호출은 Load_Document 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (nullptr == pCamera || !Load_Document() || !Create_View())
		{
			m_ePhase = PHASE::FAILED;
			return false;
		}
		Show_Overlay(false, 1.f);
		m_ePhase = PHASE::WAITING;
		return true;
	}

private:
	// 대표 호출 위치 · CColosseumIntroCutscene::Stop
	// m_VsSlots에 보관한 항목을 비운다. m_pView의 참조를 해제한다.
	void Release()
	{
		Clear_Actors();
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<CCamera_Free> pCamera = m_pCamera.lock())
		{
			(void)pCamera->End_PresentationOverride(CAMERA_OWNER);
		}
		if (m_pView)
		{
			m_pView->Set_AllSlotsVisible(false);
			m_pView->Release_Sprites();
			m_pView.reset();
		}
		m_VsSlots.clear();
	}
};

NS_END
