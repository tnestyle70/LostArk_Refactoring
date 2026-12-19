#pragma once

#include "Client_StdDefines.h"

// 기존 이펙트 복원 문서의 카메라 행만 편집하고 최신 저장본과 병합하는 저작 세션 계약을 정의한다.

#include "EffectRecoveryCamera.h"

NS_BEGIN(Client)

// Camera-only authoring transaction for the existing Product recovery document.
class CRecoveryCameraAuthoringSession final
{
public:
	// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Open_RecoveryCameraTool (effectId에 row.sourceEffectId 전달)
	bool Open(const string& effectId, string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Open_RecoveryCameraTool
	bool Apply(const EFFECT_CAMERA_ROW& row, string& status);
	// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_RecoveryCameraTool 내부 람다
	bool Save(string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Open_RecoveryCameraTool
	// 현재 m_Dirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Dirty() const
	{
		return m_Dirty;
	}
	// 소유 객체의 m_EffectId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Preview(EffectAuthoringSequencer.cpp)
	const string& EffectId() const
	{
		return m_EffectId;
	}
	// 소유 객체의 m_Rows에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Open_RecoveryCameraTool(EffectAuthoringSequencer_Camera.cpp)
	const vector<EFFECT_CAMERA_ROW>& Rows() const
	{
		return m_Rows;
	}
	// Pure staging and an explicit path allow sandbox contract tests to exercise
	// the same writer without replacing Product files.
	static bool Merge(
		const DATA_JSON_VALUE& baseline,
		const vector<EFFECT_CAMERA_ROW>& rows,
		const DATA_JSON_VALUE& current,
		DATA_JSON_VALUE& merged,
		string& status);
	static bool Save_File(
		const std::filesystem::path& path,
		const string& effectId,
		const DATA_JSON_VALUE& baseline,
		const vector<EFFECT_CAMERA_ROW>& rows,
		EFFECT_RECOVERY_CAMERA_DOCUMENT& saved,
		string& status);

private:
	string m_EffectId;
	DATA_JSON_VALUE m_Baseline;
	vector<EFFECT_CAMERA_ROW> m_Rows;
	bool m_Dirty = false;
};
NS_END
