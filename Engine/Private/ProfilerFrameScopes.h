#pragma once
#include "Profiler.h"
#include "Engine_StdDefines.h"

// CPU scope를 기록하는 스레드의 열린 구간과 main pass에 남겨둘 프레임 예산이다.
NS_BEGIN(Engine::ProfilerFrameScopes)
inline constexpr size_t MAX_SCOPES_PER_FRAME = 8192;
// 자식 sample이 먼저 끝나므로 상세 sample 예산이 소진되어도 주 스레드의 pass·root sample 공간을 남긴다.
inline constexpr size_t MAIN_PASS_SCOPE_RESERVE = 1024;
inline constexpr size_t MAIN_ROOT_SCOPE_RESERVE = 128;
inline constexpr size_t MAX_OPEN_SCOPES_PER_THREAD = 64;

// 주요 사용 위치 · Profiler.cpp의 CProfiler::Begin_Scope
// 열린 CPU 구간의 이름·깊이·시작 tick과 캡처 세대를 스레드 스택에 보관한다. 끝날 때 시작 기록을 찾아 같은 세대의 샘플을 만든다.
struct FOpenScope final
{
	uint32_t NameId;
	uint32_t Depth;
	uint64_t BeginTick;
	uint64_t CaptureEpoch;
};

/* 중첩 stack은 thread별 고정 배열이며 token은 시작한 thread의 index다. 동적 TLS 컨테이너를 피해 외부 worker의 종료 시 heap 수명에 의존하지 않는다. */
// 주요 사용 위치 · Profiler.cpp의 ProfilerFrameScopes::Current_ThreadStack
struct FOpenScopeStack final
{
	FOpenScope Scopes[MAX_OPEN_SCOPES_PER_THREAD];
	uint32_t Count;
};
// 토큰이 가리키는 stack은 시작·종료를 호출한 스레드에만 존재한다.
FOpenScopeStack& Current_ThreadStack() noexcept;
uint64_t Allocate_InstanceId();
FProfilerDrawStats Draw_Difference(const FProfilerDrawStats& end, const FProfilerDrawStats& begin);
void Add_DrawStats(FProfilerDrawStats& total, const FProfilerDrawStats& value);
NS_END
