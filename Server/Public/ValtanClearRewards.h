#pragma once

#include "Server_Defines.h"

// 발탄 클리어 때 사용할 직업별 보상 아이템 목록의 게시 데이터 로드·조회 인터페이스를 선언한다.

#include "Network/PacketType.h"

NS_BEGIN(LostArk::Server)

using LostArk::Shared::CHARACTER_CLASS_ID;

// GameRoom이 발탄 클리어 때 읽을 직업별 보상 item ID 목록이다. Data/Valtan/Valtan.clearrewards.json의 게시 결과를 사용한다.
// 실제 reader 입력은 DataFiles/Valtan/ClearRewards.bootstrap이며 이 클래스는 JSON을 직접 읽거나 아이템을 지급하지 않는다.
// 목록 순서는 지급 순서로 유지한다. 주 발탄의 DEAD/중복 지급 방지와 실제 지급 성공 여부는 GameRoom이 담당한다.
class CValtanClearRewards final
{
public:
	// GameRoom 초기화에서 호출한다. false 반환이면 이전 직업별 목록을 복원하고 상태 문자열에는 실패 이유를 남긴다.
	// item ID 형식만 검증하며 ItemCatalog에 실제 존재하는지 또는 지급 가능한지까지 여기서 확인하지 않는다.
	bool Load();

	// GameRoom_WorldEntitySimulation.cpp의 Grant_ValtanRaidClearRewards가 목록을 차용한다. 잘못된 직업은 정적인 빈 목록을 반환한다.
	// 유효 직업 목록의 참조는 이 객체가 소유하며 성공한 재로드/파괴 뒤에는 재사용하지 않는다.
	const vector<string>& Get_ItemIds(CHARACTER_CLASS_ID characterClass) const;

	// 최근 로드 결과의 차용 참조다. 다음 Load가 내용을 갱신할 수 있다.
	// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}

private:
	// 게시 보상표의 경로와 열을 해석한다. 값 검증이 끝난 목록만 Load가 방에 공개한다.
	static std::filesystem::path Resolve_DataRoot();
	static vector<string_view> SplitTabs(const string& line);
	static void StripCarriageReturn(string& line);
	static bool ParseNumber(const string_view value, uint32_t& output);
	static bool ParseClass(const string_view value, CHARACTER_CLASS_ID& output);
	static bool IsStableId(const string_view value);

	// 알려진 직업 enum을 배열 index로 사용하고 각 vector가 item ID 문자열을 소유한다. 현재 player의 인벤토리는 저장하지 않는다.
	using CLASS_ITEM_IDS = array<vector<string>, static_cast<size_t>(CHARACTER_CLASS_ID::END)>;
	CLASS_ITEM_IDS m_ItemIds;
	string m_strStatus;

private:
	// ValtanClearRewards.cpp
	static bool Is_Value(const unsigned char character);
};

NS_END
