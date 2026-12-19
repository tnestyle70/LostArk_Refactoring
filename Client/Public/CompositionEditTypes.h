#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

struct COMPOSITION_ANIMATION_RESOURCE;
struct COMPOSITION_TRANSFER_SNAPSHOT;

// 한 편집 명령은 clipboard가 소유한 불변 값의 수명을 제출이 끝날 때까지 공유한다.
using COMPOSITION_TRANSFER = shared_ptr<const COMPOSITION_TRANSFER_SNAPSHOT>;
enum class COMPOSITION_EDIT_COMMAND : uint8_t
{
	COPY,
	PASTE,
	DUPLICATE_SELECTION
};
NS_END
