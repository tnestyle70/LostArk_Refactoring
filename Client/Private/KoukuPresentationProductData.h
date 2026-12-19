#pragma once

#include "DataJson.h"
#include "Client_StdDefines.h"
#include "KoukuPresentationData.h"

NS_BEGIN(Client)
struct KOUKU_SAYDON_COMPOSITION_PATTERN;
NS_END

// Server 게시 표현 문서의 필드·시간창을 읽는다. 필수 형식이 어긋나면 호출자가 후보 문서 전체를 폐기한다.
NS_BEGIN(Client::KoukuPresentation)
using RESOURCE = KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE;

using OCCURRENCE = KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE;

using KIND = KOUKU_SAYDON_PRESENTATION_KIND;

inline constexpr uint32_t MAX_TIMELINE_MS = 600000u;

const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& row, const char* key);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot
string Text(const DATA_JSON_VALUE& row, const char* key, bool allowEmpty = false);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
double Number(const DATA_JSON_VALUE& row, const char* key, double low, double high);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot (high에 item.durationMs 전달)
uint32_t UInt(const DATA_JSON_VALUE& row, const char* key, uint32_t low, uint32_t high);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot
array<double, 3u> Vector(const DATA_JSON_VALUE& row, const char* key, double low, double high);

KIND Read_Kind(const string& kind);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot (반환값을 resource에 저장)
RESOURCE Read_Resource(const DATA_JSON_VALUE& row);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot (kind에 resource.eKind 전달)
OCCURRENCE Read_Occurrence(const DATA_JSON_VALUE& row, uint32_t durationMs, KIND kind);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reload_Product (반환값을 root에 저장)
DATA_JSON_VALUE Read_ProductPresentationRoot(const string* supplied = nullptr);

// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot에서 참조하는 자료형이다.
struct PRESENTATION_WINDOW final
{
	KIND kind;
	int64_t startSubtick = 0, endSubtick = 0;
	string owner;
};

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot (kind에 resource.eKind 전달)
bool Admit_PresentationWindow(
	vector<PRESENTATION_WINDOW>& windows, KIND kind, double startMs, double endMs, const string& owner);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_Preview (반환값을 duration에 저장)
uint32_t Pattern_Duration(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
NS_END
