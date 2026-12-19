#pragma once

#include "Client_Defines.h"

// 이 Level에서 사용하는 로딩 진행률과 실패 메시지, 로딩 화면 표시값을 선언한다.
NS_BEGIN(Client::LoadingPresentation)
/* A worker phase without a denominator creeps toward this share of its slice on elapsed
	time (tau in ms) so the bar keeps moving without ever running ahead of the next phase. */
inline constexpr f32_t OPAQUE_PHASE_CAP = 0.85f;

inline constexpr f32_t OPAQUE_PHASE_TAU_MS = 2500.f;

/* Share of the bar the Effect lanes (document staging, then Product target settling) own
	when the target Level uses them; the Level worker owns the rest. */
inline constexpr f32_t EFFECT_LANE_SHARE = 0.25f;

/* How far across its own art the mark's anchor sits. Retail places the mark's registration
	point on the reveal edge and draws the comet at (-293,-25) from it, so 293 of the art's 356
	px lie behind that edge and only its short bright end pokes past. */
inline constexpr f32_t GLOW_ANCHOR_RATIO = 293.f / 356.f;

/* The movie is authored on a 1920x1080 stage; this layout's reference is 1280x720. */
inline constexpr f32_t GFX_TO_REF = 2.f / 3.f;

/* Em sizes off each line's own text field: nameTF 36, TitleTip 26, tipTF 18. */
inline constexpr f32_t TITLE_TEXT_SIZE = 36.f * GFX_TO_REF;

inline constexpr f32_t SCENARIO_TEXT_SIZE = 26.f * GFX_TO_REF;

/* The tip line reads too small at its authored size on this screen, so the user asked for
	1.3x. The other two lines stay at the size their fields carry. */
inline constexpr f32_t TIP_TEXT_SIZE = 18.f * GFX_TO_REF * 1.3f;

/* A text field's height is its em size plus the font's ascent/descent overshoot, which the
	sprite fonts bake into their line spacing. The exact ratio is not recoverable from either
	side, so this is the one approximated number here. */
inline constexpr f32_t EM_TO_LINE_SPACING = 1.25f;

/* TitleTip's markup colour, #ffdd8a. */
inline const XMVECTORF32 SCENARIO_TEXT_COLOR = {{{1.f, 0.867f, 0.541f, 1.f}}};
NS_END
