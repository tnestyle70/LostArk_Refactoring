#include "ScenePresentation.h"
#include "Client_StdDefines.h"
#include "AnimationTargetService.h"
#include "ArenaCameraProfile.h"
#include "Character.h"
#include "GameInstance.h"
#include "ArenaCameraProfile.h"
#include "Level_CharacterSelect.h"
#include "ILevelScenePresentation.h"
#include "Profiler.h"
#include "RenderingProfileService.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "WorldSequencePlayer.h"
#include "UITextOcclusion.h"
#include "UILabelFont.h"
#include "../UI/UITextConversion.h"
#ifdef _DEBUG
#include "ClientDeveloperTools.h"
#endif

// 처음 호출될 때 생성한 함수 지역 CScenePresentation 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CClientUIManager::Render_ProductText(ClientUIFrame.cpp)
CScenePresentation& CScenePresentation::Get()
{
	static CScenePresentation presentation;

	return presentation;
}

NS_BEGIN(Client)
// 생성/showcase 화면의 열림 상태로 어두운 무대 profile을 활성화하거나 이전 profile을 복원한다.
// 복원 실패는 로그로 남기고 보관 ID를 비우는 기존 정책을 유지한다.
void CScenePresentation::Update_CustomizingSceneProfile(CRenderingProfileService& profiles)
{
	// 캐릭터 생성·showcase 화면의 어두운 무대를 MainApp 소유 profile service로 전환한다.
	// 화면의 필요 상태와 보관된 이전 ID가 달라졌을 때만 활성화/복원을 시도한다.
	static constexpr const char_t* CUSTOMIZING_PROFILE_ID = "scene.character-select.customizing-dark.v1";
	auto* characterSelect = CLevel_CharacterSelect::Get_Active();
	const bool_t wantsDarkStage = nullptr != characterSelect &&
								  (characterSelect->Is_CustomizingOpen() || characterSelect->Is_ClassShowcaseOpen());
	const bool_t holdsDarkStage = !m_strSceneProfileBeforeCustomizing.empty();

	// 판단 1. m_strSceneProfileBeforeCustomizing.clear 호출에 필요한 wantsDarkStage의 조건을 먼저 확인한다. wantsDarkStage
	// == holdsDarkStage인 경우에는 이 호출을 끝낸다.
	if (wantsDarkStage == holdsDarkStage)
	{
		return;
	}

	string status;

	if (wantsDarkStage)
	{
		const string previous = profiles.Get_ActiveProfileId();

		if (!profiles.Activate_Profile(CUSTOMIZING_PROFILE_ID, status))
		{
			// profile 활성화 실패는 화면 전체 시작 실패로 확대하지 않고 이전 밝은 무대 상태와 진단을 유지한다.
			OutputDebugStringA(("[MainApp][SceneProfile] " + status + "\n").c_str());
			return;
		}

		m_strSceneProfileBeforeCustomizing = previous;
		return;
	}

	if (!profiles.Activate_Profile(m_strSceneProfileBeforeCustomizing, status))
	{
		OutputDebugStringA(("[MainApp][SceneProfile] " + status + "\n").c_str());
	}

	m_strSceneProfileBeforeCustomizing.clear();
}

// 월드와 preview 카메라 확정 후, HUD 투영보다 먼저 그 프레임의 광원·환경을 적용한다.
void CScenePresentation::Update_CameraEnvironment(
	f32_t fTimeDelta, CRenderingProfileService& profiles, bool_t characterSelectOpen)
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "MainApp.LevelAndEnvironment.Update");
	string environmentStatus;
	const auto* level = dynamic_cast<const ILevelScenePresentation*>(CGameInstance::Get().Get_CurrentLevel());

	const auto environment = level ? level->Read_CameraEnvironment() : LEVEL_CAMERA_ENVIRONMENT{};
	const auto* pShipFog = environment.shipFog;
	PRESENTATION_FOG_TUNING shipFogTuning{};
	const bool_t shipFogThinned = nullptr != pShipFog && !pShipFog->disable;

	if (shipFogThinned)
	{
		shipFogTuning.fDensityScale = pShipFog->densityScale;
		shipFogTuning.fStartDistanceMeters = pShipFog->startDistanceMeters;
		shipFogTuning.fMaximumOpacity = pShipFog->maximumOpacity;
	}

	const auto localCharacter = CAnimationTargetService::Resolve_SceneCharacter();
	float controlsBrightness = 1.f;
	float4_t controlsColor{};
	const auto selectedCharacter = CAnimationTargetService::Resolve_Character();

	if (!(selectedCharacter &&
		  selectedCharacter->Get_PresentationDirectionalControl(controlsBrightness, controlsColor)) &&
		localCharacter)
	{
		localCharacter->Get_PresentationDirectionalControl(controlsBrightness, controlsColor);
	}

	// 탈것 cue의 표시 조정과 별개로 현재 선택 캐릭터 또는 장면 캐릭터의 명시적인 방향광 조정만 사용한다.
	// 선택한 밝기는 아래에서 0~16 범위로 제한한다.
	controlsBrightness = std::clamp(controlsBrightness, 0.f, 16.f);

	// Lobby의 캐릭터 선택 창이 열리면 얼굴을 비추는 방향광 값을 이 프레임의 presentation override로 전달한다.
	// 저장된 Lobby profile의 조명값을 바꾸지는 않는다.
	LIGHT_DESC characterSelectLight{};
	const bool_t characterSelectLit = characterSelectOpen && environment.lightCharacterSelection;

	if (characterSelectLit)
	{
		characterSelectLight.eType = LIGHT::DIRECTIONAL;
		XMStoreFloat4(&characterSelectLight.vDirection, XMVector3Normalize(XMVectorSet(-0.35f, -0.6f, -0.72f, 0.f)));
		characterSelectLight.vDiffuse = float4_t(1.3f, 1.3f, 1.35f, 1.f);
		characterSelectLight.vAmbient = float4_t(0.53f, 0.53f, 0.55f, 1.f);
		characterSelectLight.vSpecular = float4_t(0.f, 0.f, 0.f, 1.f);
	}

	// 판단 1. 현재 카메라의 환경값을 반영하는 호출이 실패하면 이번 값을 적용한 상태로 처리할 수 없다. 실제 적용 결과를 확인한다.
	if (!profiles.Apply_CameraEnvironment(
			fTimeDelta,
			environmentStatus,
			environment.cinematic || nullptr != pShipFog,
			characterSelectLit ? &characterSelectLight : nullptr,
			controlsBrightness,
			&controlsColor,
			shipFogThinned ? &shipFogTuning : nullptr))
	{
		OutputDebugStringA((environmentStatus + "\n").c_str());
	}

	Update_ClassShowcaseShadowFocus();
}

void CScenePresentation::Render_Subtitles(const CKoukuSaydonPresentationPlayer* koukuPlayer) const
{
	const auto viewport = CGameInstance::Get().Get_ViewportSize();

	if (viewport.x <= 0.f || viewport.y <= 0.f)
	{
		return;
	}

	// CScenePresentation::Render_Subtitles의 lines에서 text, offset를 함께 보관한다.
	struct SUBTITLE_LINE
	{
		wstring text;
		float2_t offset{};
		f32_t scale = 1.f;
	};
	array<vector<SUBTITLE_LINE>, 2> lines;
	const auto splitLines = [](const string& utf8, vector<wstring>& target)
	{
		wstring text;

		if (!ConvertUtf8ToWide(utf8, text))
		{
			return;
		}

		size_t begin = 0u;

		while (begin < text.size())
		{
			const size_t end = text.find(L'\n', begin);
			auto line = text.substr(begin, end == wstring::npos ? end : end - begin);

			if (!line.empty() && line.back() == L'\r')
			{
				line.pop_back();
			}

			if (!line.empty())
			{
				target.push_back(std::move(line));
			}

			if (end == wstring::npos)
			{
				break;
			}

			begin = end + 1u;
		}
	};
	const auto appendLines =
		[&](const string& text, const bool upper, const float2_t offset = {}, const f32_t scale = 1.f)
	{
		if (!std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(scale) || scale <= 0.f)
		{
			return;
		}

		vector<wstring> parsed;

		splitLines(text, parsed);

		for (auto& line : parsed)
		{
			lines[upper ? 1u : 0u].push_back({std::move(line), offset, scale});
		}
	};

	if (koukuPlayer && dynamic_cast<const ILevelRaidPresentation*>(CGameInstance::Get().Get_CurrentLevel()))
	{
		for (const auto& subtitle : koukuPlayer->Collect_Subtitles())
		{
			appendLines(subtitle.strText, subtitle.bUpper, subtitle.vScreenOffset, subtitle.fTextScale);
		}
	}

	vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE> worldSubtitles;

	if (auto* level = dynamic_cast<const ILevelScenePresentation*>(CGameInstance::Get().Get_CurrentLevel()))
	{
		level->Collect_SourceCinematicSubtitles(worldSubtitles);
	}
#ifdef _DEBUG
	CClientDeveloperTools::Get().Collect_MapPreviewSubtitles(worldSubtitles);
#endif
	set<pair<string, string>> seen;
	vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE> balloons;

	// 판단 1. balloons에 넣을 값은 worldSubtitles의 각 항목에서 가져온다.
	for (const auto& subtitle : worldSubtitles)
	{
		// 판단 1-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!seen.emplace(subtitle.instanceId, subtitle.subtitleTrackId).second)
		{
			continue;
		}

		if (subtitle.position == "BALLOON")
		{
			balloons.push_back(subtitle);
		}
		// 저작된 쿠크 2관문 클리어 자막 배치와 같은 1080p 기준 단위를 사용한다.
		// 말풍선은 월드 기준점을 유지하며 별도 배치 계산을 사용한다.
		else
		{
			appendLines(subtitle.text, subtitle.position == "UPPER", float2_t(0.f, 90.f), 2.f);
		}
	}

	if (lines[0].empty() && lines[1].empty() && balloons.empty())
	{
		return;
	}

	const CUITextLayerScope subtitleLayer(UI_TEXT_LAYER::PAGE);
	const f32_t uiScale = viewport.y / 1080.f;
	const f32_t fontHeight = 26.f * uiScale;
	const f32_t lineStep = 34.f * uiScale;
	const f32_t shadow = std::max(1.f, std::round(2.f * uiScale));
	const auto drawLine = [&](const wstring& line, f32_t x, f32_t y, f32_t width, f32_t height)
	{
		UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			line.c_str(),
			x + shadow,
			y + shadow,
			height,
			XMVectorSet(0.f, 0.f, 0.f, 0.95f),
			width);
		UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			line.c_str(),
			x,
			y,
			height,
			XMVectorSet(1.f, 1.f, 1.f, 1.f),
			width);
	};

	for (size_t side = 0u; side < lines.size(); ++side)
	{
		f32_t blockHeight = 0.f;

		for (const auto& line : lines[side])
		{
			blockHeight += lineStep * line.scale;
		}

		f32_t y = side == 1u ? viewport.y * 0.10f : viewport.y * 0.90f - blockHeight;

		for (const auto& line : lines[side])
		{
			drawLine(
				line.text,
				viewport.x * 0.5f + line.offset.x * uiScale,
				y + line.offset.y * uiScale,
				viewport.x * 0.84f,
				fontHeight * line.scale);
			y += lineStep * line.scale;
		}
	}

	const matrix_t view = XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW));

	const matrix_t projection = XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ));

	for (const auto& subtitle : balloons)
	{
		const auto& anchor = subtitle.worldPosition;
		const vector_t point = XMVectorSet(anchor.x, anchor.y, anchor.z, 1.f);

		if (XMVectorGetW(XMVector4Transform(point, view * projection)) <= 0.f)
		{
			continue;
		}

		const vector_t projected =
			XMVector3Project(point, 0.f, 0.f, viewport.x, viewport.y, 0.f, 1.f, projection, view, XMMatrixIdentity());
		const f32_t x = XMVectorGetX(projected), y = XMVectorGetY(projected), z = XMVectorGetZ(projected);

		// 판단 2. x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || z < 0.f || z > 1.f || x < 0.f ||
			x > viewport.x || y < 0.f || y > viewport.y)
		{
			continue;
		}

		vector<wstring> bubbleLines;

		splitLines(subtitle.text, bubbleLines);
		f32_t textY = y - lineStep * static_cast<f32_t>(bubbleLines.size()) - 12.f * uiScale;

		for (const auto& line : bubbleLines)
		{
			drawLine(line, x, textY, viewport.x * 0.42f, fontHeight);
			textY += lineStep;
		}
	}
}

// showcase 대상의 월드 위치만큼 shadow의 eye와 at을 함께 이동해 기존 방향을 유지한다.
// 직전 소유 focus만 되돌리고 적용 실패는 추적 상태를 새 값으로 확정하지 않는다.
void CScenePresentation::Update_ClassShowcaseShadowFocus()
{
	auto& game = CGameInstance::Get();

	const auto original = game.Get_ShadowLightDesc();

	if (!original.Settings.bEnabled)
	{
		m_bClassShowcaseShadowFocusActive = false;
		return;
	}

	auto shadow = original;
	const auto samePoint = [](const float4_t& a, const float4_t& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
	};

	// 판단 1. 직전에 자신이 적용한 focus와 아직 같을 때만 그 이동을 되돌린다. 다른 profile/도구가 바꾼 focus는 덮어쓰지 않는다.
	if (m_bClassShowcaseShadowFocusActive && samePoint(shadow.vAt, m_vClassShowcaseShadowFocus))
	{
		const vector_t undo = XMLoadFloat4(&m_vShadowFocusBeforeClassShowcase) - XMLoadFloat4(&shadow.vAt);

		XMStoreFloat4(&shadow.vEye, XMLoadFloat4(&shadow.vEye) + undo);
		shadow.vAt = m_vShadowFocusBeforeClassShowcase;
	}

	const float4_t previousFocus = shadow.vAt;
	float3_t focus{};
	const auto* characterSelect = CLevel_CharacterSelect::Get_Active();
	const bool_t active = characterSelect && characterSelect->Try_GetClassShowcaseFocus(focus);

	if (active)
	{
		const float4_t target(focus.x, focus.y, focus.z, shadow.vAt.w);
		const vector_t offset = XMLoadFloat4(&target) - XMLoadFloat4(&shadow.vAt);

		XMStoreFloat4(&shadow.vEye, XMLoadFloat4(&shadow.vEye) + offset);
		shadow.vAt = target;
	}

	if ((!samePoint(shadow.vEye, original.vEye) || !samePoint(shadow.vAt, original.vAt)) &&
		FAILED(game.Apply_Shadow_Light(shadow)))
	{
		OutputDebugStringA("[MainApp][ClassShowcase] Shadow focus translation failed.\n");
		return;
	}

	m_bClassShowcaseShadowFocusActive = active;
	m_vShadowFocusBeforeClassShowcase = previousFocus;
	m_vClassShowcaseShadowFocus = shadow.vAt;
}

void CScenePresentation::Shutdown()
{
	// 새 앱이 이전 앱의 profile 복원이나 그림자 보정을 가져가지 않도록 이력만 폐기한다.
	m_strSceneProfileBeforeCustomizing.clear();
	m_bClassShowcaseShadowFocusActive = false;
	m_vShadowFocusBeforeClassShowcase = {};
	m_vClassShowcaseShadowFocus = {};
}
NS_END
