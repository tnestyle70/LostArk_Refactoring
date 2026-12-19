#pragma once
#include "Client_Defines.h"
#include "WorldSequencePlayer.h"
#include "ValtanCinematicCameraController.h"
#include "Network/PacketMessages.h"
#include "Gameplay/MaharakaWaterpangContract.h"

NS_BEGIN(Client)
class CCamera_Free;
// Level-owned presentation only. A Server reservation is the sole start authority.
class CMaharakaWaterpangPresentation final
{
public:
	~CMaharakaWaterpangPresentation();

public:
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_Maharaka
	static HRESULT Ensure_WaterGunPrototype(
		ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, uint32_t levelIndex, string& status);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_WaterpangPresentation
	void Accept(const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_WaterpangPresentation
	void Update(float delta, uint32_t serverTick, bool editing);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
	void Render() const;
	// 대표 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Accept
	void Stop();
	// 대표 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update
	void Suspend_ForAuthoring();
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_Development::Initialize(Level_Development.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	static constexpr const wchar_t* WATER_GUN_PROTOTYPE_TAG = L"Prototype_Component_Model_MaharakaWaterGun";

private:
	// MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Load_Camera에서 startMs 필드에 값을 기록한다.
	// MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Load_Camera에서 cue 값을 읽는다.
	struct CUT
	{
		uint32_t startMs = 0;
		VALTAN_CINEMATIC_CAMERA_CUE cue;
	};
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Initialize
	bool Load_Camera();
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update
	bool Start_World(float elapsedMs);
	// Match hazards: the authored attack sequence of each Server phase.
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update
	void Update_Attacks();
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update
	void Update_Collapse(); // Original ring motion, independent of the alternating attack phase.
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update_Attacks
	bool Show_Actor(size_t actor, const char* instanceId, float offsetMs, uint32_t occurrence);
	// The running Debug forced event first, else the match schedule (the Server samples the same way).
	// 대표 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update (반환값을 live에 저장)
	bool Sample_Now(LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& event) const;
	// Returns the cast to its placements after a forced event that ran without a match.
	// 대표 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Accept
	void End_ForcedOnly();
	// 대표 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Trace_JetAxes
	string Describe_EffectTracks(const string& instanceId, bool turned) const;
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update_Attacks
	void Trace_JetAxes(const LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& event);
	// 호출 위치 · MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Update_Attacks
	void Trace_Waterfall(const LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& event);
	CWorldSequencePlayer::TARGET_SET m_Targets;
	CWorldSequencePlayer m_World;
	weak_ptr<CCamera_Free> m_Camera;
	vector<CUT> m_Cuts;
	vector<string> m_Instances;
	uint32_t m_DurationMs = 0, m_StartTick = 0, m_LastTick = 0;
	float m_ClockMs = 0.f;
	float m_ReadinessWait = 0.f;
	float m_WorldClockMs = 0.f;
	int m_Countdown = 0;
	int m_Notice = -1;          // MAHARAKA_WATERPANG_EVENT_KIND of the running match event
	string m_ActorInstances[2]; // instance currently posing the mokoko / cannon
	uint32_t m_ActorOccurrences[2] = {UINT32_MAX, UINT32_MAX}; // event occurrence each instance plays
	// Debug F1 forced event from the Server; m_ForcedOnly = the cast was posed for it without a match.
	bool m_Forced = false, m_ForcedOnly = false;
	LostArk::Shared::MAHARAKA_WATERPANG_EVENT_KIND m_ForcedKind =
		LostArk::Shared::MAHARAKA_WATERPANG_EVENT_KIND::CANNON;
	uint32_t m_ForcedStartTick = 0, m_ForcedOnlyBaseTick = 0;
	bool m_AttackPrepared = false, m_AttackDisabled = false;
	bool m_CollapseStarted = false, m_CollapseFailed = false;
	// Effect-only turn that puts the loop instance's bursts and jet on the Server
	// jet line, about the held cannon pivot. Shared so effect providers never
	// borrow this object.
	// MaharakaWaterpangPresentation.cpp의 CMaharakaWaterpangPresentation::Initialize에서 pivotX·pivotZ 필드에 값을 기록한다.
	struct CANNON_TURN
	{
		float yawDegrees = 0.f;
		float pivotX = 0.f, pivotZ = 0.f;
	};
	shared_ptr<CANNON_TURN> m_CannonTurn = std::make_shared<CANNON_TURN>();
	float m_CannonObjectYawDegrees = 0.f; // held cannon object yaw of the loop templates
	float m_LastAxisTraceMs = -1.e9f;
	uint32_t m_WaterfallTraceOccurrence = UINT32_MAX;
	bool m_Ready = false, m_Scheduled = false, m_Started = false, m_Failed = false;
	string m_Status;

public:
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	bool Initialize(const CWorldSequencePlayer::TARGET_SET& targets, shared_ptr<CCamera_Free> camera);
};
NS_END
