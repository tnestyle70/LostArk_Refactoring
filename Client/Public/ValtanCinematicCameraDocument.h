#pragma once

// 발탄 패턴·사망 연출의 카메라 keyframe·추적 정책과 문서 검증·편집·직렬화 인터페이스를 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CinematicCameraTypes.h"

NS_BEGIN(Client)

class CEncounterPatternReference;

class CValtanCinematicCameraDocument final
{
public:
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	bool_t Load(const std::filesystem::path& path, const CEncounterPatternReference& encounter, string& outStatus);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	static bool_t Parse_Text(
		string_view text,
		const CEncounterPatternReference& encounter,
		CValtanCinematicCameraDocument& outDocument,
		string& outStatus);
	/* Authoring and runtime share this exact camera-only v6 document. The Tool
	   stages the camera/death rows into a copy and reparses the serialized text
	   through Parse_Text before commit. World Effects are authored separately. */
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Validate_Draft
	bool_t Stage_CameraDraft(
		const vector<VALTAN_CINEMATIC_CAMERA_CUE>& cues,
		bool_t hasDeathCue,
		const VALTAN_CINEMATIC_CAMERA_CUE& deathCue,
		const CEncounterPatternReference& encounter,
		CValtanCinematicCameraDocument& outDocument,
		string& outText,
		string& outStatus) const;
	// 호출 위치 · ValtanPresentationContractTests.cpp의 VerifyValtanCinematicTracking
	bool_t Serialize_Text(string& outText, string& outStatus) const;
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Ready_CinematicCamera
	void Clear();

	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Validate_Draft
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 소유 객체의 m_strEncounterId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 검증 코드 호출 위치 · VerifyValtanCinematicTracking(ValtanPresentationContractTests.cpp).
	const string& Get_EncounterId() const
	{
		return m_strEncounterId;
	}
	// 소유 객체의 m_Cues에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCameraTool::Commit_LoadedDocument(CameraTool.cpp)
	const vector<VALTAN_CINEMATIC_CAMERA_CUE>& Get_Cues() const
	{
		return m_Cues;
	}
	// 호출 위치 · ValtanPresentationContractTests.cpp의 VerifyValtanCinematicTracking
	const VALTAN_CINEMATIC_CAMERA_CUE* Find_Cue(
		string_view patternId, uint32_t stageIndex, string_view stageActionId) const;
	/* The clear shot has no pattern to key on, so it is looked up by the boss
	   death action instead. Null when the encounter authors none. */
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	// 문서가 사망 카메라 큐를 가지고 있을 때만 내부 큐를 빌려주고 없으면 nullptr를 돌려준다.
	const VALTAN_CINEMATIC_CAMERA_CUE* Find_DeathCue() const
	{
		return m_hasDeathCue ? &m_DeathCue : nullptr;
	}
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	// 현재 m_hasDeathCue 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Has_DeathCue() const
	{
		return m_hasDeathCue;
	}

private:
	string m_strEncounterId;
	vector<VALTAN_CINEMATIC_CAMERA_CUE> m_Cues;
	VALTAN_CINEMATIC_CAMERA_CUE m_DeathCue;
	bool_t m_hasDeathCue = false;
	bool_t m_isReady = false;
};

NS_END
