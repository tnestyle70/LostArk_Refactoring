#pragma once

// 발탄 도구의 결합 뷰를 표시할 수 있는 상태와 저장·재생 등 변경을 허용할 상태를 구분한다.

#include "Engine_Defines.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)

/* One state model for every Tool view built from the joined Valtan Product.
   Display and mutation are deliberately different capabilities: a pinned
   last-good generation remains inspectable after reload failure, while every
   save/play/restart path requires a freshly ADMITTED generation. */
enum class VALTAN_VIEW_ADMISSION : uint8_t
{
	UNLOADED,
	ADMITTED,
	STALE_PRESERVED,
	REJECTED,
	END
};

// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload (반환값을 bHadDisplayableValtanView에 저장)
// 뷰가 승인되었거나 이전의 유효한 표시를 보존하는 상태이면 화면 조회를 허용한다.
inline constexpr bool_t Can_DisplayValtanView(const VALTAN_VIEW_ADMISSION eAdmission) noexcept
{
	return VALTAN_VIEW_ADMISSION::ADMITTED == eAdmission || VALTAN_VIEW_ADMISSION::STALE_PRESERVED == eAdmission;
}

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
// 현재 세대가 ADMITTED 상태일 때만 발탄 저작 뷰 변경을 허용한다.
inline constexpr bool_t Can_MutateValtanView(const VALTAN_VIEW_ADMISSION eAdmission) noexcept
{
	return VALTAN_VIEW_ADMISSION::ADMITTED == eAdmission;
}

NS_END
