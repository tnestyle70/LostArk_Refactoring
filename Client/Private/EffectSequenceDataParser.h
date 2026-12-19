#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// 시퀀스 파일, 트랙, 카메라의 필수 필드를 같은 단위와 한계로 읽는다.
// 기존 파일은 100.0처럼 값이 정수인 시간도 허용한다. 모든 필드가 유효해야 행을 교체한다.
class CEffectSequenceDataParser final
{
public:
	// 시퀀서와 카메라 편집기가 같은 문서를 열고 저장한다. 파일명은 등록된 이펙트 이름을 따르고 ID는 JSON에 남는다.
	static bool Resolve_Path(
		const string& sequenceId,
		std::filesystem::path& path,
		string& error,
		const std::filesystem::path* capturedAuthoredPath = nullptr);
	static string Recovery_IdFromFilename(const std::filesystem::path& filename);
	static bool Read_Bool(const DATA_JSON_VALUE& object, const char* key, bool& result);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence
	static bool Read_File(const std::filesystem::path& path, string& text, bool& exists, string& error);
	static bool Read_Number(const DATA_JSON_VALUE& object, const char* key, double& result);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence (result에 row.id 전달)
	static bool Read_Text(const DATA_JSON_VALUE& object, const char* key, string& result);
	static constexpr uint32_t MAX_DURATION_MS = 600000u;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	static bool Read_Unsigned(
		const DATA_JSON_VALUE& object, const char* key, uint32_t& value, uint32_t limit = MAX_DURATION_MS);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence (result에 row.offset 전달)
	static bool Read_Vector(const DATA_JSON_VALUE& object, const char* key, Engine::float3_t& result);
	static bool Read_Vector(const DATA_JSON_VALUE& object, const char* key, array<double, 3u>& result);
	static void Write_Vector(std::ostream& out, const Engine::float3_t& value);
};

NS_END
