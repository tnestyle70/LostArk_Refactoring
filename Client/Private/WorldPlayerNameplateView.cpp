#include "WorldPlayerNameplateView.h"
#include "Client_StdDefines.h"
#include <DirectXColors.h>
#include "Character.h"
#include "GameInstance.h"
#include "HonorTitleCatalog.h"
#include "Model.h"
#include "Transform.h"
#include "UILabelFont.h"
#include "UserSettingsDocument.h"
#include <Windows.h>

/* Body-model eye bones (model space); the plate anchors on the head top, EYE_TO_CROWN metres
above them in world space. Characters without these bones use the fallback height. The bone
goes through the presentation root (class scale, facing, vehicle seat lift), so a mounted
character keeps the plate over the rider's head. */
static constexpr const char_t* EYE_BONE_NAMES[] = {"b_fc_l_eye_ani", "b_fc_r_eye_ani"};
static constexpr f32_t EYE_TO_CROWN = 0.16f;
static constexpr f32_t HEAD_HEIGHT_FALLBACK = 1.75f;
/* Layout-reference px (1280x720): retail $YG760 12 px scaled 1.2x on the user's call, one
line whose bottom sits NAME_BOTTOM_GAP above the head anchor. */
static constexpr f32_t REFERENCE_HEIGHT = 720.f;
static constexpr f32_t NAME_FONT_PX = 12.f * 1.2f;
static constexpr f32_t NAME_BOTTOM_GAP = 3.f;
static constexpr f32_t NAME_STACK_TOP = NAME_BOTTOM_GAP + NAME_FONT_PX + 2.f;
static const wstring_t FONT_YG760 = TEXT("Font_YG760");
/* Retail capture: the honor title reads as a saturated sky blue, the nickname after it as a
pale yellow. Both are estimates from the capture's glyph pixels; the host colour presets are
not in the extracted data. */
static const fvector_t COLOR_TITLE = XMVectorSet(58.f / 255.f, 175.f / 255.f, 255.f / 255.f, 1.f); // #3AAFFF
static const fvector_t COLOR_NAME = XMVectorSet(235.f / 255.f, 232.f / 255.f, 200.f / 255.f, 1.f); // #EBE8C8
/* An outline, not a single drop shadow: over the arena's bright floors and the book
   pages a 1 px shadow left the pale name almost unreadable. Eight strokes of near-black
   around the glyphs at one screen pixel (two at 1440p and up). */
static const fvector_t COLOR_OUTLINE = XMVectorSet(0.f, 0.f, 0.f, 0.9f);

// 두 축이 모두 유한해야 2차원 입력 위치를 사용할 수 있다.
static bool_t Is_Finite(const float2_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y);
}

// 세 축에 NaN이나 무한대가 없는지 확인해 3차원 값을 검증한다.
static bool_t Is_Finite(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// 호출 위치 · CWorldPlayerNameplateView::Render
// 입력 strFont와 strText.c_str(), vPosition를 gameInstance.Draw_Text에 전달한다. gameInstance가 해당 처리를 맡는다.
static void Draw_Outlined(
	CGameInstance& gameInstance,
	const wstring_t& strFont,
	const wstring& strText,
	const float2_t& vPosition,
	const fvector_t vColor,
	const f32_t fScale,
	const f32_t fRefToScreen)
{
	const f32_t fStroke = fRefToScreen >= 1.8f ? 2.f : 1.f;
	static constexpr f32_t OFFSETS[8][2] =
		{{-1.f, 0.f}, {1.f, 0.f}, {0.f, -1.f}, {0.f, 1.f}, {-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};

	// 판단 1. OFFSETS에는 개별 적용 대상이 들어 있다. Draw_Text 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& Offset : OFFSETS)
	{
		gameInstance.Draw_Text(
			strFont,
			strText.c_str(),
			float2_t(vPosition.x + Offset[0] * fStroke, vPosition.y + Offset[1] * fStroke),
			COLOR_OUTLINE,
			0.f,
			float2_t(0.f, 0.f),
			fScale);
	}

	gameInstance.Draw_Text(strFont, strText.c_str(), vPosition, vColor, 0.f, float2_t(0.f, 0.f), fScale);
}

NS_BEGIN(Client)
// 대표 호출 위치 · WorldHealthBarView.cpp의 CWorldHealthBarView::Update
// Is_Finite(viewPosition) 검사를 통과하지 못한 경우 또는 viewPosition.z 값이 0.f 이하인 경우 false를 반환한다.
bool_t CWorldPlayerNameplateView::Try_ProjectWorldPosition(
	const float3_t& vWorldPosition,
	const float4x4_t& ViewMatrix,
	const float4x4_t& ProjectionMatrix,
	const float2_t& vViewportSize,
	float2_t& vOutScreenPosition)
{
	vOutScreenPosition = {};

	// 판단 1. CStatusEffectTextView::Render에서 이 반환값을 받으면 현재 항목을 건너뛴다.
	if (!Is_Finite(vWorldPosition) || !Is_Finite(vViewportSize) || vViewportSize.x <= 0.f || vViewportSize.y <= 0.f)
	{
		return false;
	}

	const vector_t vViewPosition = XMVector3TransformCoord(XMLoadFloat3(&vWorldPosition), XMLoadFloat4x4(&ViewMatrix));
	float3_t viewPosition{};

	XMStoreFloat3(&viewPosition, vViewPosition);

	if (!Is_Finite(viewPosition) || viewPosition.z <= 0.f)
	{
		return false;
	}

	const vector_t vProjected = XMVector3TransformCoord(vViewPosition, XMLoadFloat4x4(&ProjectionMatrix));
	float3_t ndc{};

	XMStoreFloat3(&ndc, vProjected);

	if (!Is_Finite(ndc) || ndc.x < -1.f || ndc.x > 1.f || ndc.y < -1.f || ndc.y > 1.f || ndc.z < 0.f || ndc.z > 1.f)
	{
		return false;
	}

	vOutScreenPosition = float2_t((ndc.x * 0.5f + 0.5f) * vViewportSize.x, (0.5f - ndc.y * 0.5f) * vViewportSize.y);

	return Is_Finite(vOutScreenPosition);
}

// 대표 호출 위치 · CWorldPlayerNameplateView::Render
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다. 먼저 필요한 출력 길이를 구한 뒤 같은 변환기로 버퍼를 채운다.
bool_t CWorldPlayerNameplateView::Try_ConvertUtf8(const string_view Utf8, wstring& OutWide)
{
	OutWide.clear();

	// 판단 1. CWorldPlayerChatBubbleView::Render에서 이 반환값을 받으면 현재 항목을 건너뛴다.
	if (Utf8.empty() || Utf8.size() > static_cast<size_t>((numeric_limits<int>::max)()))
	{
		return false;
	}

	const int sourceLength = static_cast<int>(Utf8.size());
	const int requiredLength =
		MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Utf8.data(), sourceLength, nullptr, 0);

	if (requiredLength <= 0)
	{
		return false;
	}

	wstring staged(static_cast<size_t>(requiredLength), L'\0');

	if (requiredLength !=
		MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Utf8.data(), sourceLength, staged.data(), requiredLength))
	{
		return false;
	}

	OutWide = std::move(staged);

	return true;
}

// 대표 호출 위치 · InteractKeyPromptView.cpp의 CInteractKeyPromptView::Update
// Is_Finite(vWorld) 검사를 통과하지 못한 경우 false를 반환한다. pModel->Get_BoneMatrix에 pBoneName를 인자로 전달한다.
bool_t CWorldPlayerNameplateView::Try_GetHeadAnchor(const CCharacter& Character, float3_t& vOutWorldPosition)
{
	vOutWorldPosition = {};
	float4x4_t rootMatrix{};

	if (!Character.Try_Get_PresentationRootMatrix(&rootMatrix))
	{
		return false;
	}

	const matrix_t root = XMLoadFloat4x4(&rootMatrix);

	float3_t vLocal(0.f, HEAD_HEIGHT_FALLBACK, 0.f);
	f32_t fCrown = 0.f;

	if (const shared_ptr<Engine::CModel> pModel = Character.Get_BodyModel())
	{
		bool_t bFound = false;
		float3_t vEye{};

		for (const char_t* pBoneName : EYE_BONE_NAMES)
		{
			// 판단 1. Get_BoneMatrix 호출에 필요한 pModel의 조건을 먼저 확인한다. !pModel->Has_Bone(pBoneName)인 경우에는 다음 항목으로 넘어간다.
			if (!pModel->Has_Bone(pBoneName))
			{
				continue;
			}

			float3_t vBone{};

			XMStoreFloat3(&vBone, pModel->Get_BoneMatrix(pBoneName).r[3]);

			if (!Is_Finite(vBone) || vBone.y <= 0.f)
			{
				continue;
			}

			if (!bFound || vBone.y > vEye.y)
			{
				vEye = vBone;
			}

			bFound = true;
		}

		if (bFound)
		{
			vLocal = vEye;
			fCrown = EYE_TO_CROWN;
		}
	}

	float3_t vWorld{};

	XMStoreFloat3(&vWorld, XMVector3TransformCoord(XMLoadFloat3(&vLocal), root));

	if (!Is_Finite(vWorld))
	{
		return false;
	}

	vOutWorldPosition = float3_t(vWorld.x, vWorld.y + fCrown, vWorld.z);

	return true;
}

// 대표 호출 위치 · WorldHealthBarView.cpp의 CWorldHealthBarView::Update
// NAME_STACK_TOP 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
f32_t CWorldPlayerNameplateView::Stack_Top_RefPx()
{
	return NAME_STACK_TOP;
}

// 대표 호출 위치 · CWorldPlayerNameplateView::Render
// pPartyRoster의 GuideCompanion·Members 값을 입력으로 사용한다.
Client::PLAYER_RELATION CWorldPlayerNameplateView::Resolve_Relation(
	const REPLICATED_PLAYER_VIEW& Player, const LostArk::Shared::S2C_PARTY_ROSTER* pPartyRoster)
{
	if (Player.isLocal)
	{
		return PLAYER_RELATION::LOCAL;
	}

	// 판단 1. pPartyRoster의 참조를 얻은 경우에만 멤버 Members에 접근한다.
	if (nullptr != pPartyRoster)
	{
		for (const LostArk::Shared::PARTY_ROSTER_MEMBER& Member : pPartyRoster->Members)
		{
			if (Member.iNetEntityId == Player.iNetEntityId)
			{
				return PLAYER_RELATION::PARTY;
			}
		}
	}

	if (pPartyRoster && pPartyRoster->GuideCompanion &&
		pPartyRoster->GuideCompanion->iNetEntityId == Player.iNetEntityId)
	{
		return PLAYER_RELATION::PARTY;
	}

	return PLAYER_RELATION::OTHER;
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Render
// pMatch의 Players 값을 입력으로 사용한다.
void CWorldPlayerNameplateView::Render(
	const vector<REPLICATED_PLAYER_VIEW>& Players,
	const LostArk::Shared::S2C_PARTY_ROSTER* pPartyRoster,
	const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE* pMatch,
	const CReplicatedPlayerHealth* pHealth)
{
	CGameInstance& gameInstance = CGameInstance::Get();

	const float4x4_t* const pViewMatrix = gameInstance.Get_Transform(D3DTS::VIEW);
	const float4x4_t* const pProjectionMatrix = gameInstance.Get_Transform(D3DTS::PROJ);
	const float2_t vViewportSize = gameInstance.Get_ViewportSize();

	if (nullptr == pViewMatrix || nullptr == pProjectionMatrix || vViewportSize.x <= 0.f || vViewportSize.y <= 0.f)
	{
		return;
	}

	/* Reference px -> screen px follows the viewport height, like the layout runtime. */
	const f32_t fRefToScreen = vViewportSize.y / REFERENCE_HEIGHT;

	for (const REPLICATED_PLAYER_VIEW& player : Players)
	{
		if (LostArk::Shared::INVALID_PLAYER_ID == player.iPlayerId ||
			LostArk::Shared::INVALID_NET_ENTITY_ID == player.iNetEntityId || player.strNickname.empty())
		{
			continue;
		}

		const shared_ptr<CCharacter> pCharacter = player.pCharacter.lock();

		// 판단 1. pCharacter의 멤버 Is_ShipPresentation에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pCharacter)
		{
			continue;
		}

		/* A ship sails without its rider on screen, so no name floats over the empty deck. */
		if (pCharacter->Is_ShipPresentation())
		{
			continue;
		}

		float3_t vHeadPosition{};

		// 판단 2. Try_ProjectWorldPosition도 vHeadPosition를 사용하므로 먼저 Try_GetHeadAnchor의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Try_GetHeadAnchor(*pCharacter, vHeadPosition))
		{
			continue;
		}

		float2_t vScreenPosition{};

		if (!Try_ProjectWorldPosition(vHeadPosition, *pViewMatrix, *pProjectionMatrix, vViewportSize, vScreenPosition))
		{
			continue;
		}

		if (pMatch && pHealth)
		{
			const auto combatant = std::find_if(
				pMatch->Players.begin(),
				pMatch->Players.end(),
				[&](const auto& row)
				{
					return row.iNetEntityId == player.iNetEntityId;
				});
			const auto health = pHealth->Find(player.iNetEntityId);

			if (combatant != pMatch->Players.end() && combatant->bParticipant && health.hasSnapshot &&
				health.iMaximumHp)
			{
				const auto lines = static_cast<uint32_t>(
					(static_cast<uint64_t>(health.iCurrentHp) * 20u + health.iMaximumHp - 1u) / health.iMaximumHp);
				const wstring text = L"HP " + std::to_wstring(health.iCurrentHp) + L" / " +
									 std::to_wstring(health.iMaximumHp) + L"  x" + std::to_wstring(lines);
				f32_t hpScale = 1.f;
				const auto hpFont = UILabelFont::Resolve(FONT_YG760, 11.f * fRefToScreen, hpScale);
				const auto size = gameInstance.Measure_Text(hpFont, text.c_str());

				Draw_Outlined(
					gameInstance,
					hpFont,
					text,
					float2_t(
						std::round(vScreenPosition.x - size.x * hpScale * .5f),
						std::round(vScreenPosition.y - (NAME_STACK_TOP + 26.f) * fRefToScreen)),
					COLOR_NAME,
					hpScale,
					fRefToScreen);
			}
		}

		/* System option nametag rows, per relation: no name, no plate at all. */
		const PLAYER_RELATION eRelation = Resolve_Relation(player, pPartyRoster);

		if (!CUserSettings::Get().Is_NametagShown(eRelation, false))
		{
			continue;
		}

		wstring nickname;

		if (!Try_ConvertUtf8(player.strNickname, nickname))
		{
			continue;
		}

		/* BaseHeadStatus.updateTitle: title + " " + name on the one line; the title keeps its
		own colour, so the two halves are measured together and drawn apart. */
		wstring titleWithSpace;

		if (CUserSettings::Get().Is_NametagShown(eRelation, true))
		{
			if (const wstring* pTitle = CHonorTitleCatalog::Find_Name(player.iHonorTitleId))
			{
				titleWithSpace = *pTitle + L" ";
			}
		}

		f32_t fScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(FONT_YG760, NAME_FONT_PX * fRefToScreen, fScale);
		const float2_t vNameSize = gameInstance.Measure_Text(strFont, nickname.c_str());

		/* SpriteFont::MeasureString leaves a trailing space out of the width, so "title " measured
		   as just "title" and the name touched it. The space's own advance is the difference of a
		   pair with and without it, added back explicitly. */
		f32_t fTitleWidth = 0.f;

		if (!titleWithSpace.empty())
		{
			const f32_t fSpace =
				gameInstance.Measure_Text(strFont, L"a a").x - gameInstance.Measure_Text(strFont, L"aa").x;

			fTitleWidth =
				(gameInstance.Measure_Text(strFont, titleWithSpace.c_str()).x + (std::max)(fSpace, 0.f)) * fScale;
		}

		const f32_t fTotalWidth = fTitleWidth + vNameSize.x * fScale;
		const float2_t vPosition(
			std::round(vScreenPosition.x - fTotalWidth * 0.5f),
			std::round(vScreenPosition.y - NAME_BOTTOM_GAP * fRefToScreen - vNameSize.y * fScale));

		if (!titleWithSpace.empty())
		{
			Draw_Outlined(gameInstance, strFont, titleWithSpace, vPosition, COLOR_TITLE, fScale, fRefToScreen);
		}

		Draw_Outlined(
			gameInstance,
			strFont,
			nickname,
			float2_t(std::round(vPosition.x + fTitleWidth), vPosition.y),
			COLOR_NAME,
			fScale,
			fRefToScreen);
	}
}
NS_END
