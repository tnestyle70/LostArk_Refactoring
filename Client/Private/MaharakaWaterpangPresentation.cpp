#include "MaharakaWaterpangPresentation.h"
#include "Client_StdDefines.h"
#include "ValtanCinematicCameraController.h"
#include "ActorCatalog.h"
#include "Model.h"
#include <DirectXColors.h>
#include "Camera_Free.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include "Loading_EffectCatalog.h"
#include "EffectFailureDiagnostic.h"
#include "GameInstance.h"
#include "UILabelFont.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include <cstdio>

static constexpr uint64_t CAMERA_OWNER = 0x4d48505741544552ull;
static constexpr const char* AREA = "LV_OCN_EVENTIS_MHP";
static constexpr const char* INTRO = "cutscene.maharaka.waterpang.source.intro15";
// Intro instances hold the match pose; the attack instances borrow the same objects.
static constexpr const char* MOKOMOKO_HOLD = "world.sequence.instance.maharaka.waterpang.source.intro15.mokomoko";
static constexpr const char* CANNON_HOLD = "world.sequence.instance.maharaka.waterpang.source.intro15.cannon";
/* Stable instance IDs per Server phase. Everything these sequences show or
   play - clips, effects with their anchors and offsets, telegraphs, sounds - is
   authored data, edited in MapTool Camera under the attack preview cutscenes. */
static constexpr const char* MOKOMOKO_ATTACK = "world.sequence.instance.maharaka.waterpang.attack.mokomoko";
static constexpr const char* CANNON_START = "world.sequence.instance.maharaka.waterpang.attack.cannon.start";
static constexpr const char* CANNON_LOOP_CW = "world.sequence.instance.maharaka.waterpang.attack.cannon.loop.cw";
static constexpr const char* CANNON_LOOP_CCW = "world.sequence.instance.maharaka.waterpang.attack.cannon.loop.ccw";
static constexpr const char* CANNON_END = "world.sequence.instance.maharaka.waterpang.attack.cannon.end";
static constexpr const char* ATTACK_INSTANCES[] = {
	MOKOMOKO_ATTACK, CANNON_START, CANNON_LOOP_CW, CANNON_LOOP_CCW, CANNON_END};
// Heading of a direction mod 180: both branches of a line share one axis.
// 대표 호출 위치 · CMaharakaWaterpangPresentation::Trace_JetAxes
// degrees 값이 0.f 미만인 경우 degrees+180.f를 반환한다. 그 밖에는 degrees를 반환한다.
static float Line_Axis(DirectX::FXMVECTOR direction)
{
	const float degrees = std::fmod(
		DirectX::XMConvertToDegrees(std::atan2(DirectX::XMVectorGetX(direction), DirectX::XMVectorGetZ(direction))) +
			360.f,
		180.f);

	return degrees < 0.f ? degrees + 180.f : degrees;
}
// 호출 위치 · Text
// row에서 key 필드를 찾는다. 필수 필드가 빠지면 예외로 거부한다.
static const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& row, const char* key)
{
	const auto* value = row.Find(key);

	// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
	if (!value)
	{
		throw runtime_error(string("Missing camera field: ") + key);
	}

	return *value;
}
// 호출 위치 · CMaharakaWaterpangPresentation::Load_Camera
// key로 지정한 JSON 값을 문자열 형식으로 읽는다.
static string Text(const DATA_JSON_VALUE& row, const char* key)
{
	const auto& value = Field(row, key);

	if (!value.Is_String() || value.Get_String().empty())
	{
		throw runtime_error("Invalid camera string");
	}

	return value.Get_String();
}
// 대표 호출 위치 · Milliseconds
// key로 지정한 JSON 값을 숫자 형식으로 읽는다.
static double Number(const DATA_JSON_VALUE& row, const char* key, double lo, double hi)
{
	const auto& value = Field(row, key);

	if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < lo || value.Get_Number() > hi)
	{
		throw runtime_error(string("Invalid camera number: ") + key);
	}

	return value.Get_Number();
}
// 호출 위치 · CMaharakaWaterpangPresentation::Load_Camera (반환값을 duration에 저장)
static uint32_t Milliseconds(const DATA_JSON_VALUE& row, const char* key)
{
	// 판단 1. 입력 검사를 통과하지 못하면 runtime_error를 던진다. 해당 분기의 진단 문구는 “Non-integral camera clock”다.
	const double value = Number(row, key, 0, 600000);

	if (value != std::floor(value))
	{
		throw runtime_error("Non-integral camera clock");
	}

	return static_cast<uint32_t>(value);
}
// 호출 위치 · Vector
// key로 지정한 JSON 값을 배열 형식으로 읽는다.
static const DATA_JSON_VALUE::ARRAY& Array(const DATA_JSON_VALUE& row, const char* key)
{
	const auto& value = Field(row, key);

	if (!value.Is_Array())
	{
		throw runtime_error("Invalid camera array");
	}

	return value.Get_Array();
}
// 호출 위치 · CMaharakaWaterpangPresentation::Load_Camera
// 입력 JSON 값을 숫자 형식으로 읽는다.
static float3_t Vector(const DATA_JSON_VALUE& row, const char* key)
{
	const auto& a = Array(row, key);

	if (a.size() != 3)
	{
		throw runtime_error("Invalid camera vector");
	}

	// 판단 1. 세 좌표 모두 유한해야 위치로 사용할 수 있다. 배열 길이만 맞고 원소가 문자열이나 무한대인 경우도 배제한다.
	for (const auto& v : a)
	{
		if (!v.Is_Number() || !std::isfinite(v.Get_Number()) || std::abs(v.Get_Number()) > 100000)
		{
			throw runtime_error("Invalid camera coordinate");
		}
	}

	return {
		static_cast<float>(a[0].Get_Number()),
		static_cast<float>(a[1].Get_Number()),
		static_cast<float>(a[2].Get_Number())};
}

using namespace LostArk::Shared;

NS_BEGIN(Client)
CMaharakaWaterpangPresentation::~CMaharakaWaterpangPresentation()
{
	Stop();
}

// 호출 위치 · CCharacter::Apply_WaterGunPresentation(Character.cpp)
// 입력 status와 load를 CActorCatalog::Build_ModelLoadDescription에 전달한다.
HRESULT CMaharakaWaterpangPresentation::Ensure_WaterGunPrototype(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iLevelIndex, string& status)
{
	if (nullptr != CGameInstance::Get().Clone_Prototype(iLevelIndex, WATER_GUN_PROTOTYPE_TAG))
	{
		return S_FALSE;
	}

	Engine::MODEL_ASSET_LOAD_DESC load;

	// 판단 1. Engine::CModel::Create도 load를 사용하므로 먼저 Build_ModelLoadDescription의 결과를 확인한다. 이 경우에는 E_FAIL를
	// 반환한다.
	if (!CActorCatalog::Build_ModelLoadDescription(
			"Character/Maharaka/WaterGun/ITR_02164/ITR_02164.wmodel",
			load,
			status))
	{
		return E_FAIL;
	}

	/* Cooked in UE centimetres with axes (x, z, y). The prop bone frame is
		   (x, y, -z) and already carries the class cm-to-m basis. */
	auto model =
		Engine::CModel::Create(pDevice, pContext, MODEL::NONANIM, load, XMMatrixRotationX(XMConvertToRadians(-90.f)));

	if (!model || !model->Get_NumMeshes())
	{
		status = "water gun model failed to load";
		return E_FAIL;
	}

	vector<pair<wstring, unique_ptr<Engine::CPrototype>>> staged;
	staged.emplace_back(WATER_GUN_PROTOTYPE_TAG, std::move(model));

	if (FAILED(CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged))))
	{
		status = "water gun prototype commit failed";
		return E_FAIL;
	}

	return S_OK;
}

// false 값을 m_Forced에 기록한다. play.iStartTick 값을 m_ForcedStartTick에 대응시켜 기록한다.
void CMaharakaWaterpangPresentation::Accept(const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play)
{
	if (play.strSequenceInstanceId == MAHARAKA_WATERPANG_INTRO_INSTANCE &&
		play.eOperation == WORLD_SEQUENCE_OPERATION::STOP)
	{
		Stop();
		return;
	}

	MAHARAKA_WATERPANG_EVENT_KIND forcedKind{};

	if (m_Ready && play.eOperation == WORLD_SEQUENCE_OPERATION::PLAY && play.iStartTick &&
		Find_MaharakaWaterpangDebugKind(play.strSequenceInstanceId, forcedKind))
	{
		// Debug F1 forced event: a newer press replaces the running one (new occurrence).
		m_Forced = true;
		m_ForcedKind = forcedKind;
		m_ForcedStartTick = play.iStartTick;

		// 판단 1. 같은 연출 요청이라도 서버 틱 순서를 확인해야 늦게 도착한 패킷이 현재 워터팡 재생을 이전 시점으로 돌리지 않는다.
		if (!m_LastTick || static_cast<int32_t>(play.iServerTick - m_LastTick) > 0)
		{
			m_LastTick = play.iServerTick;
		}

		return;
	}

	if (!m_Ready || play.strSequenceInstanceId != MAHARAKA_WATERPANG_INTRO_INSTANCE ||
		play.eOperation != WORLD_SEQUENCE_OPERATION::PLAY || !play.iStartTick)
	{
		return;
	}

	if (m_Scheduled)
	{
		return; // Same room reservation must not restart on duplicate delivery.
	}

	// The reservation ends a Debug forced event on the Server; the intro poses the cast afresh.
	m_Forced = false;
	End_ForcedOnly();
	m_StartTick = play.iStartTick;
	m_LastTick = play.iServerTick;
	m_ClockMs =
		static_cast<float>(static_cast<int32_t>(play.iServerTick - m_StartTick)) * 1000.f / MAHARAKA_WATERPANG_TICK_HZ;
	m_Scheduled = true;
}

// m_ClockMs 값이 0 미만인 경우 이 단계에서 반환한다. 0.f 값을 m_ReadinessWait에 대응시켜 기록한다.
void CMaharakaWaterpangPresentation::Update(float delta, uint32_t serverTick, bool editing)
{
	if (!m_Ready || m_Failed || (!m_Scheduled && !m_Forced))
	{
		return;
	}

	if (static_cast<int32_t>(serverTick - m_LastTick) > 0)
	{
		m_LastTick = serverTick;
	}

	// A forced event past its end hands the cast back to the schedule (or to nothing).
	MAHARAKA_WATERPANG_EVENT_SAMPLE forcedSample{};

	if (m_Forced && static_cast<int32_t>(m_LastTick - m_ForcedStartTick) >= 0 &&
		!Sample_MaharakaWaterpangDebugEvent(m_ForcedKind, m_ForcedStartTick, m_LastTick, forcedSample))
	{
		m_Forced = false;
	}

	if (m_Scheduled)
	{
		m_ClockMs =
			static_cast<float>(static_cast<int32_t>(m_LastTick - m_StartTick)) * 1000.f / MAHARAKA_WATERPANG_TICK_HZ;
	}
	else
	{
		// No match: a forced event poses the held cast without countdown, intro camera or schedule.
		if (!m_Forced)
		{
			End_ForcedOnly();
			return;
		}

		if (!m_ForcedOnly)
		{
			m_ForcedOnly = true;
			m_ForcedOnlyBaseTick = m_LastTick;
		}

		m_ClockMs = static_cast<float>(m_DurationMs) +
					static_cast<float>(static_cast<int32_t>(m_LastTick - m_ForcedOnlyBaseTick)) * 1000.f /
						MAHARAKA_WATERPANG_TICK_HZ;
	}

	// A frozen/disconnected Server cannot locally advance the match to its start.
	m_Countdown = m_ClockMs < 0 ? static_cast<int>(std::ceil(-m_ClockMs / 1000.f)) : 0;

	// The Server applies the same shared schedule; the notice follows its clock.
	MAHARAKA_WATERPANG_EVENT_SAMPLE event{};
	const bool live = Sample_Now(event);

	m_Notice = live ? static_cast<int>(event.eKind) : -1;

	// Before the world samples this frame: RotY(-90) * RotY(object) * RotY(turn) == RotY(Server jet yaw).
	if (live && MAHARAKA_WATERPANG_EVENT_KIND::WATERFALL != event.eKind)
	{
		m_CannonTurn->yawDegrees = event.fCannonYawDegrees + 90.f - m_CannonObjectYawDegrees;
	}

	const auto camera = m_Camera.lock();

	if (editing)
	{
		Suspend_ForAuthoring();
		return;
	}

	if (m_ClockMs < 0)
	{
		return;
	}

	if (!m_Started && !Start_World(m_ClockMs))
	{
		m_ReadinessWait += delta;

		if (!m_Failed && m_ReadinessWait >= 5.f && !m_Scheduled)
		{
			// A forced event alone never disables the match presentation; drop just it.
			m_Forced = false;
			m_ReadinessWait = 0.f;
			m_Status = "Waterpang forced event dropped: NPC presentation not ready";
			OutputDebugStringA(("[Waterpang] " + m_Status + "\n").c_str());
			return;
		}

		if (!m_Failed && m_ReadinessWait >= 5.f)
		{
			m_Failed = true;
			m_Status = "Waterpang NPC presentation readiness timed out";
			OutputDebugStringA(("[Waterpang] " + m_Status + "\n").c_str());
		}

		return;
	}

	m_World.Update((std::max)(0.f, m_ClockMs - m_WorldClockMs) * .001f, m_Targets);
	m_WorldClockMs = m_ClockMs;
	Update_Attacks();
	Update_Collapse();

	// 판단 1. camera의 멤버 End_PresentationOverride에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		return;
	}

	if (m_ClockMs >= m_DurationMs)
	{
		camera->End_PresentationOverride(CAMERA_OWNER);
		return;
	}

	const CUT* cut = &m_Cuts.front();

	for (const auto& row : m_Cuts)
	{
		if (row.startMs <= m_ClockMs)
		{
			cut = &row;
		}
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose;

	if (CValtanCinematicCameraController::Sample_Cue(cut->cue, (m_ClockMs - cut->startMs) * .001f, pose) &&
		camera->Begin_PresentationOverride(CAMERA_OWNER, Engine::CCamera::PRESENTATION_PRIORITY::SERVER_CINEMATIC))
	{
		if (pose.hasUp)
		{
			camera->Apply_PresentationPoseWithUp(CAMERA_OWNER, pose.vEye, pose.vLookAt, pose.vUp, pose.fFovYDegrees);
		}
		else
		{
			camera->Apply_PresentationPose(CAMERA_OWNER, pose.vEye, pose.vLookAt, pose.fFovYDegrees);
		}
	}
}

// UILabelFont::Draw_Centered에 text.c_str(), DirectX::Colors::Yellow를 인자로 전달한다.
void CMaharakaWaterpangPresentation::Render() const
{
	const auto viewport = Engine::CGameInstance::Get().Get_ViewportSize();

	const float scale = (std::min)(viewport.x / 1280.f, viewport.y / 720.f);

	// EFTable_GameMsg se_announce_52 / 53 / 51, in MAHARAKA_WATERPANG_EVENT_KIND order.
	static const wchar_t* const NOTICES[] = {
		L"\uBAA8\uCF54\uBAA8\uCF54 \uC6CC\uD130\uCE90\uB17C\uC774 \uD68C\uC804\uD569\uB2C8\uB2E4.",
		L"\uBAA8\uCF54\uBAA8\uCF54 \uC6CC\uD130\uCE90\uB17C\uC774 \uBE60\uB974\uAC8C \uD68C\uC804\uD569\uB2C8\uB2E4.",
		L"\uBAA8\uCF54\uBAA8\uCF54 \uC5B4\uD2B8\uB809\uC158\uC5D0\uC11C \uBB3C\uBCBC\uB77D\uC774 \uC3DF\uC544\uC9D1\uB2C8\uB2E4."};

	if (m_Notice >= 0 && m_Notice < 3)
	{
		UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			NOTICES[m_Notice],
			viewport.x * .5f,
			viewport.y * .18f,
			22.f * scale,
			DirectX::Colors::White);
	}

	if (m_Scheduled && !m_Failed && m_LastTick)
	{
		const auto elapsed = static_cast<int32_t>(m_LastTick - m_StartTick);
		const auto begin = MAHARAKA_WATERPANG_FIRST_EVENT_SECONDS * MAHARAKA_WATERPANG_TICK_HZ;

		// 판단 1. 카운트다운은 예약 패킷이 도착한 때부터 세지 않는다. 현재 서버 틱에서 계산한 경과량이 구간 시작을 넘었을 때 표시한다.
		if (elapsed >= static_cast<int32_t>(begin))
		{
			const auto ticks = elapsed < static_cast<int32_t>(MAHARAKA_WATERPANG_MATCH_END_TICKS)
								   ? MAHARAKA_WATERPANG_MATCH_END_TICKS - static_cast<uint32_t>(elapsed)
								   : 0u;
			const auto seconds = (ticks + MAHARAKA_WATERPANG_TICK_HZ - 1u) / MAHARAKA_WATERPANG_TICK_HZ;
			wchar_t remaining[64]{};
			std::swprintf(remaining, 64, L"Waterpang  %02u:%02u", seconds / 60u, seconds % 60u);
			UILabelFont::Draw_Centered(
				TEXT("Font_YoonGasiIIM"),
				remaining,
				viewport.x * .5f,
				viewport.y * .11f,
				22.f * scale,
				DirectX::Colors::White);
		}
	}

	if (!m_Countdown || m_Failed)
	{
		return;
	}

	const wstring text = L"\uC6CC\uD130\uD321 \uC544\uB808\uB098\uAC00 " + std::to_wstring(m_Countdown) +
						 L"\uCD08 \uB4A4\uC5D0 \uC2DC\uC791\uD569\uB2C8\uB2E4";

	UILabelFont::Draw_Centered(
		TEXT("Font_YoonGasiIIM"),
		text.c_str(),
		viewport.x * .5f,
		viewport.y * .25f,
		26.f * scale,
		DirectX::Colors::Yellow);
}

// m_CollapseFailed를 false로 되돌린다.
void CMaharakaWaterpangPresentation::Stop()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto camera = m_Camera.lock())
	{
		camera->End_PresentationOverride(CAMERA_OWNER);
	}

	m_World.Stop_All(m_Targets, true);
	m_Scheduled = false;
	m_Started = false;
	m_Countdown = 0;
	m_Notice = -1;
	m_ActorInstances[0].clear();
	m_ActorInstances[1].clear();
	m_ActorOccurrences[0] = m_ActorOccurrences[1] = UINT32_MAX;
	m_Forced = m_ForcedOnly = false;
	m_CollapseStarted = m_CollapseFailed = false;
}

// false 값을 m_Started에 기록한다. camera->End_PresentationOverride에 CAMERA_OWNER를 인자로 전달한다.
void CMaharakaWaterpangPresentation::Suspend_ForAuthoring()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto camera = m_Camera.lock())
	{
		camera->End_PresentationOverride(CAMERA_OWNER);
	}

	if (m_Started)
	{
		m_World.Stop_All(m_Targets, true);
	}

	m_ActorInstances[0].clear();
	m_ActorInstances[1].clear();
	m_ActorOccurrences[0] = m_ActorOccurrences[1] = UINT32_MAX;
	m_Started = false;
	m_Countdown = 0;
	m_ReadinessWait = 0;
	m_CollapseStarted = m_CollapseFailed = false;
	// Keep the Server reservation. Closing the tool seeks to the current room
	// time (including HOLD after the intro), rather than replaying the event.
}

// path 경로를 바이너리 스트림 input으로 열어 읽는다. interpolation가 "LINEAR"인 분기에서는 cue.eInterpolation에 VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR를 기록한다.
bool CMaharakaWaterpangPresentation::Load_Camera()
{
	try
	{
		const auto path = CMapAssetCatalog::Get_MapDataRoot() / L"LV_OCN_EVENTIS_MHP.camerashots.json";
		DATA_JSON_PARSE_LIMITS limits;
		limits.iMaximumBytes = 2u * 1024u * 1024u;
		DATA_JSON_VALUE root;

		// 판단 1. Text도 root를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 호출자에게 예외를 전달한다.
		if (!CRuntimeDocument::Load_MapLayer(path, root, limits))
		{
			throw runtime_error(
				"Invalid Waterpang camera binary: " + CRuntimeDocument::Get_MapLayerPath(path).string());
		}

		if (Text(root, "schema") != "lostark.camera-shots" || Number(root, "formatVersion", 1, 1) != 1 ||
			Text(root, "areaId") != AREA)
		{
			throw runtime_error("Wrong Waterpang camera document");
		}

		const DATA_JSON_VALUE* scene = nullptr;
		set<string> seen;

		for (const auto& row : Array(root, "cutscenes"))
		{
			const auto id = Text(row, "cutsceneId");

			// 판단 2. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
			if (!seen.insert(id).second)
			{
				throw runtime_error("Duplicate cutscene");
			}

			if (id == INTRO)
			{
				scene = &row;
			}
		}

		if (!scene)
		{
			throw runtime_error("Waterpang intro15 is missing");
		}

		const uint32_t duration = Milliseconds(*scene, "durationMs");

		if (!duration)
		{
			throw runtime_error("Empty Waterpang intro");
		}

		vector<string> instances;
		seen.clear();

		// 판단 3. instances에 넣을 값은 Array(*scene,"worldInstanceIds")의 각 항목에서 가져온다.
		for (const auto& id : Array(*scene, "worldInstanceIds"))
		{
			// 판단 3-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
			if (!id.Is_String() || !seen.insert(id.Get_String()).second ||
				!m_World.Get_Document().Find_Instance(id.Get_String()))
			{
				throw runtime_error("Missing/duplicate Waterpang world instance");
			}

			instances.push_back(id.Get_String());
		}

		if (instances.empty())
		{
			throw runtime_error("Empty Waterpang cast");
		}

		map<string, const DATA_JSON_VALUE*> shots;

		for (const auto& row : Array(root, "shots"))
		{
			if (!shots.emplace(Text(row, "shotId"), &row).second)
			{
				throw runtime_error("Duplicate camera shot");
			}
		}

		vector<CUT> cuts;

		for (const auto& row : Array(*scene, "cameraCuts"))
		{
			CUT cut;
			cut.startMs = Milliseconds(row, "startMs");

			// 판단 4. cuts에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
			if (cut.startMs >= duration || (!cuts.empty() && cut.startMs <= cuts.back().startMs))
			{
				throw runtime_error("Camera cut order invalid");
			}

			auto shot = shots.find(Text(row, "shotId"));

			// 판단 5. shots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 예외로 전달한다.
			if (shot == shots.end())
			{
				throw runtime_error("Camera shot reference missing");
			}

			const auto& track = Field(*shot->second, "cameraTrack");
			auto& cue = cut.cue;
			cue.strCueId = shot->first;
			cue.iDurationMs = Milliseconds(track, "durationMs");

			if (!cue.iDurationMs)
			{
				throw runtime_error("Empty camera track");
			}

			const auto interpolation = Text(track, "interpolation"), easing = Text(track, "easing");

			if (interpolation == "LINEAR")
			{
				cue.eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR;
			}
			else if (interpolation == "CATMULL_ROM")
			{
				cue.eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
			}
			else
			{
				throw runtime_error("Unknown camera interpolation");
			}

			if (easing == "LINEAR")
			{
				cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
			}
			else if (easing == "SMOOTHSTEP")
			{
				cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
			}
			else if (easing == "HOLD")
			{
				cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::HOLD;
			}
			else
			{
				throw runtime_error("Unknown camera easing");
			}

			for (const auto& k : Array(track, "keyframes"))
			{
				VALTAN_CINEMATIC_CAMERA_KEYFRAME key;
				key.strSceneId = Text(k, "sceneId");
				key.iTimeMs = Milliseconds(k, "timeMs");

				if (key.iTimeMs > cue.iDurationMs ||
					(!cue.Keyframes.empty() && key.iTimeMs <= cue.Keyframes.back().iTimeMs))
				{
					throw runtime_error("Invalid camera key clock");
				}

				key.vEye = Vector(k, "eye");
				key.vLookAt = Vector(k, "lookAt");
				key.fFovYDegrees = static_cast<float>(Number(k, "fovYDegrees", 1, 179));

				if (k.Find("up"))
				{
					key.vUp = Vector(k, "up");
					key.hasUp = true;
				}

				cue.Keyframes.push_back(key);
			}

			if (cue.Keyframes.empty() || cue.Keyframes.size() > 512)
			{
				throw runtime_error("Camera key count invalid");
			}

			VALTAN_CINEMATIC_CAMERA_POSE pose;

			if (!CValtanCinematicCameraController::Sample_Cue(cue, 0, pose))
			{
				throw runtime_error("Camera sampler rejected cue");
			}

			cuts.push_back(std::move(cut));
		}

		if (cuts.empty() || cuts.front().startMs != 0)
		{
			throw runtime_error("Missing initial camera cut");
		}

		m_Cuts = std::move(cuts);
		m_Instances = std::move(instances);
		m_DurationMs = duration;
		return true;
	}
	catch (const exception& error)
	{
		m_Status = error.what();
		return false;
	}
}

// elapsedMs 값을 m_WorldClockMs에 기록한다. 입력 elapsedMs와 id, m_Targets를 m_World.Seek_InstanceToMs에 전달한다.
bool CMaharakaWaterpangPresentation::Start_World(float elapsedMs)
{
	// 비동기 준비 중인 NPC가 있으면 모든 대체 배치가 준비될 때까지 시작을 미룬다.
	for (const auto& id : m_Instances)
	{
		for (const auto& binding : m_World.Get_Document().Find_Instance(id)->bindings)
		{
			// 판단 1. 실행할 인스턴스에 NPC 배치가 지정돼 있으면 먼저 실제 타깃과 연결되어야 한다. 빈 바인딩은 별도 대상으로 취급한다.
			if (!binding.previewNpcPlacementId.empty() && !m_Targets.Resolve_PreviewNpc(binding.previewNpcPlacementId))
			{
				return false;
			}
		}
	}

	for (const auto& id : m_Instances)
	{
		if (!m_World.Play(id, m_Targets) || !m_World.Seek_InstanceToMs(id, elapsedMs, m_Targets, true))
		{
			m_Status = m_World.Get_Status();
			m_World.Stop_All(m_Targets, true);
			m_Failed = true;
			OutputDebugStringA(("[Waterpang] " + m_Status + "\n").c_str());
			return false;
		}
	}

	m_WorldClockMs = elapsedMs;
	m_Started = true;
	m_ActorInstances[0] = MOKOMOKO_HOLD;
	m_ActorInstances[1] = CANNON_HOLD;
	m_ActorOccurrences[0] = m_ActorOccurrences[1] = UINT32_MAX;

	return true;
}

// m_World.Prepare_InstanceResources에 id, m_Targets를 인자로 전달한다.
void CMaharakaWaterpangPresentation::Update_Attacks()
{
	// The intro owns both actors until its HOLD pose; the first event starts later.
	if (m_AttackDisabled || m_ClockMs < static_cast<float>(m_DurationMs))
	{
		return;
	}

	// 판단 1. 공격 시각에 도달했어도 인스턴스별 자원이 아직 준비되지 않았을 수 있다. 준비가 끝난 묶음에서만 재생을 시작한다.
	if (!m_AttackPrepared)
	{
		// Instance resources include their V1 effect tracks, which prepare asynchronously.
		m_AttackPrepared = true;

		for (const char* id : ATTACK_INSTANCES)
		{
			if (!m_World.Prepare_InstanceResources(id, m_Targets))
			{
				m_AttackPrepared = false;
				break;
			}
		}
	}

	MAHARAKA_WATERPANG_EVENT_SAMPLE event{};
	const bool live = Sample_Now(event);
	const bool waterfall = live && MAHARAKA_WATERPANG_EVENT_KIND::WATERFALL == event.eKind;
	const bool cannonEvent = live && !waterfall;
	const float tickMs = 1000.f / static_cast<float>(MAHARAKA_WATERPANG_TICK_HZ);
	const float eventMs = static_cast<float>(event.iElapsedTicks) * tickMs;
	const float telegraphMs = static_cast<float>(MAHARAKA_WATERPANG_CANNON_TELEGRAPH_TICKS) * tickMs;
	const float fireMs = cannonEvent ? static_cast<float>(
										   event.iDurationTicks - MAHARAKA_WATERPANG_CANNON_TELEGRAPH_TICKS -
										   MAHARAKA_WATERPANG_CANNON_END_TICKS) *
										   tickMs
									 : 0.f;
	const float holdMs = static_cast<float>(m_DurationMs);
	const char* mokoko = MOKOMOKO_HOLD;
	float mokokoMs = holdMs;
	const char* cannon = CANNON_HOLD;
	float cannonMs = holdMs;

	if (m_AttackPrepared)
	{
		if (waterfall)
		{
			mokoko = MOKOMOKO_ATTACK;
			mokokoMs = eventMs;
		}
		else if (cannonEvent && eventMs < telegraphMs)
		{
			cannon = CANNON_START;
			cannonMs = eventMs;
		}
		else if (cannonEvent && eventMs < telegraphMs + fireMs)
		{
			cannon = event.bClockwise ? CANNON_LOOP_CW : CANNON_LOOP_CCW;
			cannonMs = eventMs - telegraphMs;
		}
		else if (cannonEvent)
		{
			cannon = CANNON_END;
			cannonMs = eventMs - telegraphMs - fireMs;
		}
	}

	const uint32_t mokokoOccurrence = mokoko == MOKOMOKO_HOLD ? UINT32_MAX : event.iOccurrence;
	const uint32_t cannonOccurrence = cannon == CANNON_HOLD ? UINT32_MAX : event.iOccurrence;

	if (!Show_Actor(0, mokoko, mokokoMs, mokokoOccurrence) || !Show_Actor(1, cannon, cannonMs, cannonOccurrence))
	{
		// Fall back to the held intro pose and stop trying this session.
		m_AttackDisabled = true;
		(void)Show_Actor(0, MOKOMOKO_HOLD, holdMs, UINT32_MAX);
		(void)Show_Actor(1, CANNON_HOLD, holdMs, UINT32_MAX);
		return;
	}

	if (cannonEvent && event.bFiring && m_ClockMs - m_LastAxisTraceMs >= 1000.f)
	{
		Trace_JetAxes(event);
	}

	if (waterfall && event.iOccurrence != m_WaterfallTraceOccurrence &&
		event.iElapsedTicks >= MAHARAKA_WATERPANG_WATERFALL_HIT_TICK)
	{
		Trace_Waterfall(event);
	}
}

// true 값을 m_CollapseFailed에 기록한다. Write_EffectFailureDiagnostic에 "maharaka.waterpang.collapse", m_Status를 인자로 전달한다.
void CMaharakaWaterpangPresentation::Update_Collapse()
{
	const auto elapsed = static_cast<int32_t>(m_LastTick - m_StartTick);

	// 판단 1. 붕괴는 예약된 실행당 한 번만 시작한다. 이미 시작했거나 실패한 실행을 프레임마다 다시 만들지 않는다.
	if (!m_Scheduled || m_CollapseStarted || m_CollapseFailed ||
		elapsed < static_cast<int32_t>(MAHARAKA_WATERPANG_COLLAPSE_START_TICKS))
	{
		return;
	}

	const auto& document = m_World.Get_Document();
	const auto* stage = document.Find_Instance(MAHARAKA_WATERPANG_INTRO_INSTANCE);
	const auto* collapse = document.Find_Instance(MAHARAKA_WATERPANG_COLLAPSE_INSTANCE);
	const auto* sequence = collapse ? document.Find_Template(collapse->templateId) : nullptr;

	// Never replace the ring by a name/position guess, or consume a partial binding set.
	bool valid = stage && collapse && collapse->enabled && sequence &&
				 sequence->durationMs == MAHARAKA_WATERPANG_COLLAPSE_DURATION_MS && stage->bindings.size() == 18u &&
				 collapse->bindings.size() == stage->bindings.size();

	if (valid)
	{
		for (const auto& binding : collapse->bindings)
		{
			valid = valid && binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT &&
					std::any_of(
						stage->bindings.begin(),
						stage->bindings.end(),
						[&](const auto& original)
						{
							return original.slotId == binding.slotId && original.targetKind == binding.targetKind &&
								   original.targetId == binding.targetId;
						});
		}
	}

	if (!valid)
	{
		m_Status = "Waterpang collapse requires the original eighteen stage bindings and 5000 ms motion";
	}
	else if (!m_World.Prepare_InstanceResources(MAHARAKA_WATERPANG_COLLAPSE_INSTANCE, m_Targets))
	{
		m_Status = m_World.Get_Status();
	}
	else
	{
		// Hand back the intro's baseline before acquiring the same placements. Other actors keep playing.
		m_World.Stop_Instance(MAHARAKA_WATERPANG_INTRO_INSTANCE, m_Targets, true);

		const float offset =
			static_cast<float>(elapsed - MAHARAKA_WATERPANG_COLLAPSE_START_TICKS) * 1000.f / MAHARAKA_WATERPANG_TICK_HZ;

		if (m_World.Play(MAHARAKA_WATERPANG_COLLAPSE_INSTANCE, m_Targets) &&
			m_World.Seek_InstanceToMs(MAHARAKA_WATERPANG_COLLAPSE_INSTANCE, offset, m_Targets, true))
		{
			m_CollapseStarted = true;
			return;
		}

		m_Status = m_World.Get_Status();
		m_World.Stop_Instance(MAHARAKA_WATERPANG_COLLAPSE_INSTANCE, m_Targets, true);
	}

	m_CollapseFailed = true;
	Write_EffectFailureDiagnostic("maharaka.waterpang.collapse", m_Status);
}

// 입력 instanceId와 m_Targets를 m_World.Play에 전달한다.
bool CMaharakaWaterpangPresentation::Show_Actor(
	size_t actor, const char* instanceId, float offsetMs, uint32_t occurrence)
{
	string& current = m_ActorInstances[actor];

	// 판단 1. 같은 배우가 같은 인스턴스를 계속 재생한다면 매 프레임 처음부터 다시 시작하지 않는다. 기존 재생 occurrence와 함께 확인한다.
	if (current == instanceId && m_ActorOccurrences[actor] == occurrence)
	{
		return true;
	}

	if (!current.empty())
	{
		m_World.Stop_Instance(current, m_Targets, false);
	}

	current = instanceId;
	m_ActorOccurrences[actor] = occurrence;

	if (m_World.Play(instanceId, m_Targets) && m_World.Seek_InstanceToMs(instanceId, offsetMs, m_Targets, true))
	{
		return true;
	}

	m_Status = m_World.Get_Status();
	OutputDebugStringA(("[Waterpang] " + m_Status + "\n").c_str());

	return false;
}

// 입력 event와 m_StartTick를 Sample_MaharakaWaterpangEvent에 전달한다.
bool CMaharakaWaterpangPresentation::Sample_Now(LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& event) const
{
	if (m_Forced && Sample_MaharakaWaterpangDebugEvent(m_ForcedKind, m_ForcedStartTick, m_LastTick, event))
	{
		return true;
	}

	return m_Scheduled &&
		   Sample_MaharakaWaterpangEvent(static_cast<int32_t>(m_LastTick - m_StartTick), m_StartTick, event);
}

// false 값을 m_ForcedOnly에 기록한다. 0.f 값을 m_ReadinessWait에 대응시켜 기록한다.
void CMaharakaWaterpangPresentation::End_ForcedOnly()
{
	if (!m_ForcedOnly)
	{
		return;
	}

	m_ForcedOnly = false;

	if (m_Started)
	{
		m_World.Stop_All(m_Targets, true);
	}

	m_Started = false;
	m_Notice = -1;
	m_ReadinessWait = 0.f;
	m_ActorInstances[0].clear();
	m_ActorInstances[1].clear();
	m_ActorOccurrences[0] = m_ActorOccurrences[1] = UINT32_MAX;
}

// CEffectCatalog::Find_Loaded에 track.resourceId를 인자로 전달한다.
string CMaharakaWaterpangPresentation::Describe_EffectTracks(const string& instanceId, bool turned) const
{
	/* Each authored effect track of the instance: its line axis (mod 180) from the
       track yaw, the held object yaw when inherited, the effect turn when applied
       and the document's snapshot basis, i.e. the composition the World player
       and Effect_Playback use. Head followers ride the clip bone instead. */
	const auto* instance = m_World.Get_Document().Find_Instance(instanceId);
	const auto* sequence = instance ? m_World.Get_Document().Find_Template(instance->templateId) : nullptr;

	// 판단 1. sequence의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sequence)
	{
		return "none";
	}

	// The held object's authored yaw, which tracks inheriting its rotation take.
	float objectYaw = 0.f;

	if (!sequence->tracks.empty() && !sequence->tracks.front().keys.empty())
	{
		const auto& q = sequence->tracks.front().keys.front().rotationQuaternion;
		objectYaw = DirectX::XMConvertToDegrees(2.f * std::atan2(q.y, q.w));
	}

	string text;

	for (const auto& track : sequence->effectTracks)
	{
		const auto document = CEffectCatalog::Find_Loaded(track.resourceId);
		bool root = false, head = false;
		float basis = 0.f;

		if (document)
		{
			for (const auto& element : document->Elements)
			{
				const auto& attachment = element.ActionCueAttachment;

				if (attachment.bEnabled && attachment.bFollow)
				{
					head = true;
				}
				else if (!root)
				{
					root = true;
					basis = attachment.bEnabled ? attachment.fSnapshotRootSourceBasisYawDegrees : 0.f;
				}
			}
		}

		char row[160];

		if (!document)
		{
			std::snprintf(row, sizeof(row), "%s=unprepared ", track.effectTrackId.c_str());
		}
		else if (!root)
		{
			std::snprintf(row, sizeof(row), "%s=head ", track.effectTrackId.c_str());
		}
		else
		{
			const float yaw = basis + track.rotationDegrees.y + (track.inheritObjectRotation ? objectYaw : 0.f) +
							  (turned ? m_CannonTurn->yawDegrees : 0.f);

			std::snprintf(
				row,
				sizeof(row),
				"%s=%.2f%s ",
				track.effectTrackId.c_str(),
				Line_Axis(
					DirectX::XMVector3TransformNormal(
						DirectX::XMVectorSet(0.f, 0.f, 1.f, 0.f),
						DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(yaw)))),
				head ? "+head" : "");
		}

		text += row;
	}

	return text.empty() ? "none" : text;
}

// Write_EffectFailureDiagnostic에 "maharaka.waterpang.axis", line를 인자로 전달한다.
void CMaharakaWaterpangPresentation::Trace_JetAxes(const LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& event)
{
	/* Once a second while firing: the Server line and every loop effect track's
       line axis from the authored data in use, plus whether the body turns. */
	m_LastAxisTraceMs = m_ClockMs;

	const DirectX::XMVECTOR localZ = DirectX::XMVectorSet(0.f, 0.f, 1.f, 0.f);
	const bool loop = m_ActorInstances[1] == CANNON_LOOP_CW || m_ActorInstances[1] == CANNON_LOOP_CCW;
	float model = -1.f;
	float4x4_t pivot{};

	// The effect root is the held template pose (pure yaw); the model sample only
	// shows whether the cannon body itself turns.
	if (loop && m_World.Try_GetObjectPivot(m_ActorInstances[1], pivot))
	{
		model = Line_Axis(DirectX::XMVector3TransformNormal(localZ, DirectX::XMLoadFloat4x4(&pivot)));
	}

	// The head bone spins by its clip: att_battle_3_02 clockwise, 3_03 counter-clockwise.
	const char* headSpin =
		m_ActorInstances[1] == CANNON_LOOP_CW ? "cw" : (m_ActorInstances[1] == CANNON_LOOP_CCW ? "ccw" : "none");
	const string tracks = loop ? Describe_EffectTracks(m_ActorInstances[1], true) : string("none");
	char line[512];
	std::snprintf(
		line,
		sizeof(line),
		"occurrence=%u server=%.2f tracks=[%s] modelFacing=%.2f effectTurn=%.2f serverSpin=%s headSpin=%s instance=%s",
		event.iOccurrence,
		Line_Axis(
			DirectX::XMVector3TransformNormal(
				localZ,
				DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(event.fCannonYawDegrees)))),
		tracks.c_str(),
		model,
		m_CannonTurn->yawDegrees,
		event.bClockwise ? "cw" : "ccw",
		headSpin,
		loop ? "loop" : "none");
	Write_EffectFailureDiagnostic("maharaka.waterpang.axis", line);
}

// event.iOccurrence 값을 m_WaterfallTraceOccurrence에 대응시켜 기록한다.
void CMaharakaWaterpangPresentation::Trace_Waterfall(const LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& event)
{
	/* Once per cast at the first Server wave tick: the yellow-disc hit volume, the
       held mokoko object's facing (its +X carries the water columns) and the source
       wave origin 3.2 m ahead of it, every authored effect track (the yellow-disc
       telegraph and the ground splash stations) and the authored sound rows. */
	m_WaterfallTraceOccurrence = event.iOccurrence;

	const auto heading = [](DirectX::FXMVECTOR direction)
	{
		return DirectX::XMConvertToDegrees(
			std::atan2(DirectX::XMVectorGetX(direction), DirectX::XMVectorGetZ(direction)));
	};
	const float sectorDegrees = DirectX::XMConvertToDegrees(
		std::atan2(
			MAHARAKA_WATERPANG_CANNON_X - MAHARAKA_WATERPANG_MOKOMOKO_X,
			MAHARAKA_WATERPANG_CANNON_Z - MAHARAKA_WATERPANG_MOKOMOKO_Z));
	float facing = 0.f, originDistance = -1.f, originAngle = 0.f;
	float4x4_t pivot{};
	const bool posed = m_World.Try_GetObjectPivot(MOKOMOKO_ATTACK, pivot);

	if (posed)
	{
		const DirectX::XMVECTOR forward =
			DirectX::XMVector3Normalize(DirectX::XMVectorSet(pivot._11, 0.f, pivot._13, 0.f));

		facing = heading(forward);

		// Source wave origin (4225612 AreaOffsetX 320 cm) along the object +X.
		const float x = pivot._41 + DirectX::XMVectorGetX(forward) * MAHARAKA_WATERPANG_WATERFALL_ORIGIN_FORWARD_M -
						MAHARAKA_WATERPANG_MOKOMOKO_X;
		const float z = pivot._43 + DirectX::XMVectorGetZ(forward) * MAHARAKA_WATERPANG_WATERFALL_ORIGIN_FORWARD_M -
						MAHARAKA_WATERPANG_MOKOMOKO_Z;

		originDistance = std::sqrt(x * x + z * z);
		originAngle = DirectX::XMConvertToDegrees(std::atan2(x, z)) - sectorDegrees;
		originAngle = std::fmod(originAngle + 540.f, 360.f) - 180.f;
	}

	string sounds;
	const auto* instance = m_World.Get_Document().Find_Instance(MOKOMOKO_ATTACK);

	// 판단 1. 폭포 진단에서 사운드 트랙을 추적하려면 설치된 인스턴스가 실제 시퀀스를 참조해야 한다. 유효한 시퀀스에서만 트랙을 순회한다.
	if (const auto* sequence = instance ? m_World.Get_Document().Find_Template(instance->templateId) : nullptr)
	{
		for (const auto& row : sequence->soundTracks)
		{
			sounds += row.soundTrackId + "@" + std::to_string(row.startMs) + "+" + std::to_string(row.durationMs) +
					  "ms:" + row.assetId.substr(row.assetId.find_last_of('/') + 1u) + " ";
		}
	}

	const string tracks = Describe_EffectTracks(MOKOMOKO_ATTACK, false);
	char line[768];
	std::snprintf(
		line,
		sizeof(line),
		"occurrence=%u tick=%u hit=disc(r<=%.1fm,waves@%u/%u) facingToCentre=%.2f tracks=[%s] modelFacing=%s%.2f waveOrigin=%.2fm/%+.1f sounds=[%s] instance=%s",
		event.iOccurrence,
		event.iElapsedTicks,
		MAHARAKA_WATERPANG_WATERFALL_HIT_RADIUS_M,
		MAHARAKA_WATERPANG_WATERFALL_HIT_TICK,
		MAHARAKA_WATERPANG_WATERFALL_SECOND_HIT_TICK,
		sectorDegrees,
		tracks.c_str(),
		posed ? "" : "unposed:",
		facing,
		originDistance,
		originAngle,
		sounds.empty() ? "none" : sounds.c_str(),
		m_ActorInstances[0].c_str());
	Write_EffectFailureDiagnostic("maharaka.waterpang.waterfall", line);
}

// Load_Camera 검사를 통과하지 못한 경우 false를 반환한다. targets 값을 m_Targets에 기록한다. m_World.Prepare_InstanceResources에 id, m_Targets를 인자로 전달한다.
bool CMaharakaWaterpangPresentation::Initialize(
	const CWorldSequencePlayer::TARGET_SET& targets, shared_ptr<CCamera_Free> camera)
{
	m_Targets = targets;
	m_Camera = camera;
	m_Targets.objectPreparationOwner = &m_World;

	/* The loop sequences' effects (the bursts and the projectile jet tracks) sit
       on RotY(snapshot basis) * RotY(track yaw) * RotY(held object yaw). Turn only
       those effects (never the model: its head already spins in the clip) about
       the held pivot by the Server's turned angle, so they stay on the Server jet
       line. Their placement itself is the authored track data. */
	const auto previous = m_Targets.objectEffectPostTransform;

	m_Targets.objectEffectPostTransform =
		[previous, turn = m_CannonTurn](const string& instanceId, f32_t sourceMs, float4x4_t& out, string& status)
	{
		DirectX::XMStoreFloat4x4(&out, DirectX::XMMatrixIdentity());

		if (previous && !previous(instanceId, sourceMs, out, status))
		{
			return false;
		}

		if (instanceId != CANNON_LOOP_CW && instanceId != CANNON_LOOP_CCW)
		{
			return true;
		}

		const DirectX::XMMATRIX spin = DirectX::XMMatrixTranslation(-turn->pivotX, 0.f, -turn->pivotZ) *
									   DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(turn->yawDegrees)) *
									   DirectX::XMMatrixTranslation(turn->pivotX, 0.f, turn->pivotZ);

		DirectX::XMStoreFloat4x4(&out, DirectX::XMLoadFloat4x4(&out) * spin);
		return true;
	};

	// 판단 1. m_World.Prepare_InstanceResources도 m_Targets를 사용하므로 먼저 Load_PreparedArea의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!m_World.Load_PreparedArea(AREA, m_Targets))
	{
		m_Status = m_World.Get_Status();
		return false;
	}

	if (!Load_Camera())
	{
		return false;
	}

	for (const auto& id : m_Instances)
	{
		if (!m_World.Prepare_InstanceResources(id, m_Targets))
		{
			m_Status = m_World.Get_Status();
			return false;
		}
	}

	// Attack presentation is optional: a missing instance keeps the intro, the
	// notice and the Server hazards working.
	const auto casts = [this](const char* id)
	{
		return std::find(m_Instances.begin(), m_Instances.end(), id) != m_Instances.end();
	};

	m_AttackDisabled = !casts(MOKOMOKO_HOLD) || !casts(CANNON_HOLD);

	for (const char* id : ATTACK_INSTANCES)
	{
		if (!m_World.Get_Document().Find_Instance(id))
		{
			m_AttackDisabled = true;
		}
	}

	// Both loop templates must hold one pure-yaw cannon pose; the effect turn needs it.
	bool loopPoseRead = false;

	for (const char* id : {CANNON_LOOP_CW, CANNON_LOOP_CCW})
	{
		const auto* instance = m_World.Get_Document().Find_Instance(id);
		const auto* sequence = instance ? m_World.Get_Document().Find_Template(instance->templateId) : nullptr;

		// 판단 2. sequence의 멤버 tracks에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!sequence || sequence->tracks.empty() || sequence->tracks.front().keys.empty())
		{
			m_AttackDisabled = true;
			continue;
		}

		const auto& key = sequence->tracks.front().keys.front();
		const auto& q = key.rotationQuaternion;
		const float yaw = DirectX::XMConvertToDegrees(2.f * std::atan2(q.y, q.w));

		// 판단 3. 이번 순회의 키 기준은 m_CannonTurn이다. key.positionOffset.x 값이 다르면 이 항목을 건너뛴다.
		if (std::abs(q.x) > 1.e-4f || std::abs(q.z) > 1.e-4f ||
			(loopPoseRead &&
			 (std::abs(yaw - m_CannonObjectYawDegrees) > 1.e-3f || key.positionOffset.x != m_CannonTurn->pivotX ||
			  key.positionOffset.z != m_CannonTurn->pivotZ)))
		{
			m_AttackDisabled = true;
			continue;
		}

		m_CannonObjectYawDegrees = yaw;
		m_CannonTurn->pivotX = key.positionOffset.x;
		m_CannonTurn->pivotZ = key.positionOffset.z;
		loopPoseRead = true;
	}

	if (m_AttackDisabled)
	{
		OutputDebugStringA("[Waterpang] attack presentation instances are missing\n");
	}

	m_Ready = true;

	return true;
}
NS_END
