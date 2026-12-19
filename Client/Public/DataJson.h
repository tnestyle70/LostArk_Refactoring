#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "DataParser.h"

NS_BEGIN(Client)
// 기존 도메인 reader·도구가 동일한 Engine 값과 파서를 사용한다.
using Engine::DATA_JSON_PARSE_LIMITS;
using Engine::DATA_JSON_TYPE;
using Engine::DATA_JSON_VALUE;
using CDataJson = Engine::CDataParser;
NS_END
