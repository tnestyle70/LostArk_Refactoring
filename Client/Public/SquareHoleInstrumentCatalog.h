#pragma once

#include "Client_Defines.h"
#include "DataJsonFwd.h"
#include "Engine_Defines.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

/* The instrument a class plays while the Server holds SQUAREHOLE_SONG. Retail equips one
IT_<class>_<name>_00 item for the whole clip and unequips it on the musicend stage; the socket it
rides is the body mesh's `sc_prop3_01`, which names the bone `bip001-prop3` and adds no offset.
The offsets below start at zero and are tuned in Data/Actors/SquareHoleInstruments.json, which is
read once per Client start. */
// Character.cpp의 CCharacter::Ready_PartObjects에서 strSocketBone 값을 읽는다.
struct SQUAREHOLE_INSTRUMENT
{
	string strModelAssetId;
	string strSocketBone;
	float3_t vPositionMeters{};
	float3_t vRotationDegrees{};
};

class CSquareHoleInstrumentCatalog final
{
public:
	/* nullopt when the class has no entry or the document is unreadable. The document is parsed
	on first use and never again, so a failure is reported once and leaves every class without
	an instrument instead of failing a Character. */
	// 대표 호출 위치 · Character.cpp의 CCharacter::Ready_PartObjects (반환값을 instrument에 저장)
	static optional<SQUAREHOLE_INSTRUMENT> Find(CHARACTER_CLASS_ID eCharacterClass);

	/* Prototype tag of the class's instrument model in a level's prototype registry. */
	// 대표 호출 위치 · Character.cpp의 CCharacter::Ready_PartObjects
	static wstring Get_ModelTag(CHARACTER_CLASS_ID eCharacterClass);
	/* The part key the Character files the instrument under; its visibility is owned by the
	song action, not by the weapon or identity rules the other equipment follows. */
	static constexpr const tchar_t* PART_TAG = TEXT("Part_95_SquareHoleInstrument");

private:
	// Find가 잠금을 잡은 동안 최초 한 번만 읽는다. 읽기 실패도 시도로 기록해 같은 오류를 반복하지 않는다.
	static void Load_Locked();
	static bool Read_Float3(const DATA_JSON_VALUE& row, const char* pKey, float limit, float3_t& out);

	// 문서의 모든 행을 검증한 뒤 보관한다. Find는 캐릭터 에셋 ID에 대응하는 악기 정보를 복사해 반환한다.
	struct ENTRY
	{
		string strCharacterAssetId;
		SQUAREHOLE_INSTRUMENT Instrument;
	};

	// 프로세스의 모든 캐릭터가 같은 목록을 조회한다. 로드 시도 여부와 목록은 같은 잠금으로 보호한다.
	static mutex m_Mutex;
	static bool m_bLoadAttempted;
	static vector<ENTRY> m_Entries;
};

NS_END
