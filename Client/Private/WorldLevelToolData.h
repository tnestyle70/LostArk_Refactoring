#pragma once
#include "Client_StdDefines.h"

#ifdef _DEBUG
#include "DataJson.h"
#include "KoukuSaydonCompositionDocument.h"

// 데이터 파일에서 표시용 문자열·시간·월드 좌표를 읽는다. 각 함수는 현재 읽기 호출의 입력과 출력만 사용한다.
NS_BEGIN(Client::WorldLevelToolData)
// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
string ReadString(const DATA_JSON_VALUE& value, const char* key);

// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
uint32_t ReadTime(const DATA_JSON_VALUE& value, const char* key);

// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
bool ReadPosition(const DATA_JSON_VALUE& value, const char* key, float3_t& position);

// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh (path에 area.sequences 전달)
bool ReadJson(const std::filesystem::path& path, DATA_JSON_VALUE& root, string& status);

// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Load_Areas (result에 area.catalog 전달)
bool SourcePath(const DATA_JSON_VALUE& row, const char* key, std::filesystem::path& result);

// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Row_Matches
string Lower(string text);

// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Append_CompositionRows (value에 box.Transform.PositionOffset 전달)
float3_t Position(const array<double, 3u>& value);

// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Append_CompositionRows (kind에 resource->eKind 전달)
const char* PresentationName(KOUKU_SAYDON_PRESENTATION_KIND kind);
NS_END
#endif
