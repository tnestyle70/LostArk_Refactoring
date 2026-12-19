#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 제품은 게시할 때 확정한 실제 파일명과 원문 지문을 함께 읽는다.
// 발탄의 게시 수령 기록에는 파일명 변경 전의 논리 경로가 필요하다.
class CLoading_EffectIndex final
{
public:
	// 인덱스를 만들 때의 원본 해시와 바이트 수다. 경로가 같아도 파일 내용이 달라졌는지 검사할 수 있다.
	struct SOURCE final
	{
		array<unsigned char, 32> Hash{};
		std::uint32_t iBytes = 0;
	};

	// 저작 경로와 실제로 읽은 경로를 같은 원본 식별값에 연결한다. 재조회 시 경로 해석 결과와 파일 내용이 모두 맞는지 확인할 수 있다.
	struct ENTRY final
	{
		string strAuthoredPath;
		string strResolvedPath;
		SOURCE Source;
	};

	using ENTRIES = map<string, ENTRY, std::less<>>;

	bool Load(const std::filesystem::path& dataRoot, string& status);
	const ENTRIES& Get_Entries() const
	{
		return m_Entries;
	}
	const SOURCE& Get_CatalogSource() const
	{
		return m_Catalog;
	}

	static std::filesystem::path Get_BinaryPath(std::filesystem::path documentPath);

private:
	SOURCE m_Catalog;
	ENTRIES m_Entries;
};

NS_END
