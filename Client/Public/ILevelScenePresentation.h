#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)
struct ARENA_SHIP_FOG;
struct WORLD_SEQUENCE_SUBTITLE_SAMPLE;

// 현재 Level의 카메라가 소유한 효과만 한 프레임 동안 차용한다. 아무 Level도 제공하지 않으면 기본 카메라 환경을 쓴다.
// ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment에서 지역 선언에 쓰는 형식이다.
struct LEVEL_CAMERA_ENVIRONMENT
{
	bool cinematic = false;
	bool lightCharacterSelection = false;
	const ARENA_SHIP_FOG* shipFog = nullptr;
};

class ILevelScenePresentation
{
public:
	// ILevelScenePresentation의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	virtual ~ILevelScenePresentation() = default;
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment
	virtual LEVEL_CAMERA_ENVIRONMENT Read_CameraEnvironment() const = 0;
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Render_Subtitles
	// 원본 시네마틱 자막을 제공하지 않는 레벨의 기본 구현이다. 전달받은 프레임 자막 목록에 항목을 추가하지 않는다.
	virtual void Collect_SourceCinematicSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>&) const
	{
	}
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	// 기본 레벨은 레이드 재생기 유지를 요청하지 않는다. 월드 프레임은 레이드나 환경 연출이 쓰지 않는 재생기를 정리할 수 있다.
	virtual bool Keeps_RaidPlayer() const
	{
		return false;
	}
};

class CRenderingProfileService;
class CClientPresentationResources;
class ILevelSceneTools;

// 관문 연출을 실제로 재생하는 Level만 구현한다. 프레임 시작, 엔진 갱신 직후, 대상 수집 후 순서로 호출한다.
class ILevelRaidPresentation
{
public:
	// ILevelRaidPresentation의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	virtual ~ILevelRaidPresentation() = default;
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	virtual void Update_AdmittedPresentation() = 0;
	// 대표 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World (status에 resources.ProfileStatus 전달)
	virtual void Update_GateSceneProfile(CRenderingProfileService& profiles, string& status) = 0;
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	virtual void Consume_PlaybackReset(ILevelSceneTools& tools) = 0;
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	virtual void Update_ScenePresentation(
		float dt,
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		CClientPresentationResources& resources,
		ILevelSceneTools& tools) = 0;
};

NS_END
