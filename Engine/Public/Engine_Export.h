#pragma once

// Engine 자체는 기호를 내보내고 SDK 사용자는 import library를 통해 같은 기호를 가져온다.
#if defined(_MSC_VER) || defined(_WIN32)
#if defined(ENGINE_EXPORTS)
#define ENGINE_DLL _declspec(dllexport)
#else
#define ENGINE_DLL _declspec(dllimport)
#endif
#else
#define ENGINE_DLL
#endif

// JSON 변환기와 서버는 같은 DataParser.cpp를 실행 파일에 직접 링크한다.
// Engine.dll을 만드는 MSVC 구성만 클래스를 내보내고, 그 밖의 소비자는 일반 C++ 선언을 사용한다.
#if defined(_MSC_VER) && defined(ENGINE_EXPORTS)
#define ENGINE_DATA_PARSER_API ENGINE_DLL
#else
#define ENGINE_DATA_PARSER_API
#endif
