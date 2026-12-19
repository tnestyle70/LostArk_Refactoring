#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"
#include "MovieDataFormat.h"

NS_BEGIN(Client)

class CMovieDataParser final
{
public:
	// 파일 로드와 편집 초안이 같은 검사를 거친다. 실패하면 호출자가 보유한 장면을 유지한다.
	static bool Load(
		const std::filesystem::path& path, const string& areaId, vector<MovieData::SCENE>& scenes, string& error);
	static bool Parse(
		const DATA_JSON_VALUE& root, const string& areaId, vector<MovieData::SCENE>& scenes, string& error);
	static bool Is_ValidBackgroundArea(const string& areaId);
};
NS_END
