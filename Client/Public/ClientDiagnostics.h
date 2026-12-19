#pragma once

#include "Client_Defines.h"

struct ID3D11Device;

NS_BEGIN(Client)
// wWinMain이 엔진 생성 전에 한 번 호출한다. 로그 준비 실패는 게임 시작을 막지 않는다.
// 호출 위치 · Client.cpp의 wWinMain
void PrepareCrashReport() noexcept;

// 렌더 실패 단계와 장치 제거 사유를 세션 진단에 보탠다. 기록 실패는 원래 HRESULT에 영향을 주지 않는다.
// 대표 호출 위치 · MainApp.cpp의 CMainApp::Render_Begin
void RecordRenderFailure(const char* stage, HRESULT result, ID3D11Device* device) noexcept;
NS_END
