#pragma once

#include "Client_StdDefines.h"

#ifdef _DEBUG

NS_BEGIN(Client)

// 빙고 세이튼 placement의 원본 JSON에서 yaw와 revision만 교체한다.
class CKoukuEncorePlacementFile final
{
public:
	// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_EncoreRotation 내부 람다
	static bool Load_Rotation(const std::filesystem::path& path, float& savedYaw, string& status);
	// 비교·검증·교체가 모두 성공할 때만 새 각도를 돌려줘 편집 중 기준값이 유지된다.
	// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_EncoreRotation
	static bool Save_Rotation(
		const std::filesystem::path& path, float baselineYaw, float targetYaw, float& savedYaw, string& status);

private:
	static bool Read_Contents(const std::filesystem::path& path, string& text);
	static bool Commit_Files(
		const array<std::filesystem::path, 1>& paths,
		const array<string, 1>& expected,
		const array<string, 1>& replacements,
		string& status);
	static bool Patch_Number(string& text, string_view anchor, string_view key, double value);
	static constexpr const char* AreaId = "LV_LUT_MIDNIGHTC_ED";
	static constexpr const char* PlacementId = "boss.koukusaydon.bingo.saydon";
};
NS_END
#endif
