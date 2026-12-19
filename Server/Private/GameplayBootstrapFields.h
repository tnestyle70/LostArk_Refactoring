#pragma once

#include "Server_Defines.h"
#include "GameplayCatalog.h"
#include <charconv>

// 게시자와 같은 상한에서 탭으로 나뉜 한 행의 숫자, ID와 플레이어용 enum을 해석한다.
NS_BEGIN(LostArk::Server::GameplayBootstrap)

/* publisher의 maximumDamageRatePercent와 같은 상한을 사용해 검증·로드의 허용 범위를 맞춘다. */
inline constexpr uint32_t MAXIMUM_DAMAGE_RATE_PERCENT = 100000u;
// 게임플레이 문서 전체에 적용하는 행 수 상한은 게시기와 같은 GAMEPLAY_BOOTSTRAP_MAX_ROWS를 사용한다.
inline constexpr uint32_t MAXIMUM_GAMEPLAY_BOOTSTRAP_ROWS = LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_ROWS;
/* snapshot은 bit마다 한 plate를 나타내므로 전송 가능한 bit 수 안으로 부위 개수를 제한한다. */
inline constexpr size_t MAXIMUM_BOSS_ARMOR_PLATES = LostArk::Shared::MAX_WORLD_ENTITY_ARMOR_PLATES;

// 게시 행을 읽는 각 필드 파서가 토큰 전체를 숫자로 해석할 때 호출한다. T는 해당 필드의 정수·실수 저장형이다.
template <typename T> bool ParseNumber(const std::string_view value, T& output)
{
	const auto result = std::from_chars(value.data(), value.data() + value.size(), output);
	return std::errc{} == result.ec && result.ptr == value.data() + value.size();
}

bool Calculate_GameplayDataRevision(const std::string_view payload, LostArk::Shared::GameplayDataRevision& outRevision);
std::filesystem::path Resolve_DataRoot();
std::vector<std::string_view> SplitTabs(const std::string& line);
void StripCarriageReturn(std::string& line);
bool IsStableId(const std::string_view value);
bool ParseSkillKind(const std::string_view value, LostArk::Shared::PLAYER_SKILL_KIND& output);
bool ParseCharacterClass(const std::string_view value, LostArk::Shared::CHARACTER_CLASS_ID& output);
bool ParseStance(const std::string_view value, LostArk::Shared::PLAYER_STANCE_ID& output);
NS_END
