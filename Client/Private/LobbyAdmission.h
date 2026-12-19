#pragma once

#include "Level_Lobby.h"
#include "Client_StdDefines.h"

// 이 Level에서 사용하는 로비 입장 승인 대기 시간과 진단용 직업 표시를 선언한다.
NS_BEGIN(Client::LobbyAdmission)
inline constexpr std::chrono::seconds LOCAL_DEBUG_SERVER_STARTUP_TIMEOUT{30};

inline constexpr std::chrono::milliseconds LOCAL_DEBUG_SERVER_RETRY_INTERVAL{250};

#ifdef _DEBUG

// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_LevelChangeRequest (characterClass에 identity.eCharacterClass 전달)
const char_t* Get_CharacterClassName(const LostArk::Shared::CHARACTER_CLASS_ID characterClass);

#endif
NS_END
