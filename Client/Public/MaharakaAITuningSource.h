#pragma once

#include "Network/PacketMessages.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)
// 워터팡 편집기가 연 로컬 Data 파일과 그때 읽은 값만 보관한다. 룸 revision은 네트워크 도구가 관리한다.
class CMaharakaAITuningSource final
{
public:
	LostArk::Shared::MAHARAKA_AI_TUNING Load(const std::filesystem::path& path);
	LostArk::Shared::MAHARAKA_AI_TUNING Save(const LostArk::Shared::MAHARAKA_AI_TUNING& draft);
	bool Is_Loaded() const
	{
		return !m_path.empty();
	}

private:
	std::filesystem::path m_path;
	LostArk::Shared::MAHARAKA_AI_TUNING m_baseline{};
};
NS_END
