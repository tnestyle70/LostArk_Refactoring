#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 게시된 Effect ID와 과거 카탈로그 경로를 유지하면서 저작 파일과 같은 이름의 시간축을 찾는다.
// 제품 등록 권한과 문서 ID 검증은 기존 catalog와 codec이 소유한다.
class CEffectAuthoringPaths final
{
public:
	// Authored 또는 Sequences 아래 한 파일의 원래 경로 또는 현재 경로를 받는다.
	// 인덱스를 읽을 수 없으면 빈 경로를 반환해 다른 파일에 쓰는 동작을 차단한다.
	static std::filesystem::path Resolve(const std::filesystem::path& path);

	// 디렉터리 열거로 얻은 실제 파일 이름에서 배포된 문서 ID를 복원한다.
	static string Get_AssetId(const std::filesystem::path& path);
};
NS_END
