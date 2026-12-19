#pragma once

#include "ProfilerCaptureIO.h"
#include "Client_StdDefines.h"

// 저장기와 비교 reader가 같은 counter 순서와 유효성 검사를 사용해야 JSON 왕복 시 표본 의미가 보존된다.
NS_BEGIN(Client::ProfilerCaptureJson)
// 대표 호출 위치 · ProfilerCaptureIO_Comparison.cpp의 CProfilerCaptureIO::Build_Comparison
span<const char* const> Counter_Names() noexcept;
// 대표 호출 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::WriteMovement
bool Validate_MovementSample(const FProfilerMovementSample& sample) noexcept;
// 호출 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::Validate_MovementSample (position에 sample.Before 전달)
bool Is_FinitePosition(const array<float, 3>& position) noexcept;
// 호출 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::SaveJsonImpl (status에 Frame.GpuStatus 전달)
const char* GpuStatusName(Engine::EProfilerGpuFrameStatus status);
// 호출 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::SaveJsonImpl
bool ValidMemory(const Engine::FProfilerMemoryStats& memory, uint64_t frameNumber, uint64_t frameEndTick);
// 대표 호출 위치 · ProfilerCaptureIO_Cutscene.inl의 WriteCutsceneMap
void SetError(string* error, const string& message);
NS_END
