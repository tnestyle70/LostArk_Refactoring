#include "UILabelFont.h"
#include "Client_StdDefines.h"
#include "RuntimeAssetRoot.h"

// MainApp이 첫 Loading에 진입하기 전에 호출한다. 태그와 파일은 게임 UI가 정하고,
// spritefont 생성과 소유는 GameInstance를 통해 엔진 CFont_Manager가 맡는다.
HRESULT Client::UILabelFont::Register_Fonts()
{
	const filesystem::path fontPath = CRuntimeAssetRoot::Resolve_Font(L"161ex.spritefont");

	if (fontPath.empty() || FAILED(CGameInstance::Get().Add_Font(TEXT("Font_Default"), fontPath.c_str())))
	{
		return E_FAIL;
	}

	// 원본 FontMap의 역할에 맞춘 spritefont 등록이다. 기존 Font 태그를 유지해 제품 텍스트 소비자가 같은 이름을 사용한다.
	struct SOURCE_FONT
	{
		const tchar_t* strTag;
		const wchar_t* strFile;
	};
	constexpr SOURCE_FONT sourceFonts[] = {
		{TEXT("Font_YG760"), L"YG760.spritefont"},
		{TEXT("Font_YG330"), L"YG330.spritefont"},
		{TEXT("Font_YoonGasiIIM"), L"YoonGasiIIM.spritefont"},
		// Font_159는 한글 없는 95자 ASCII 부분집합이다. 숫자와 X N처럼 ASCII만 필요한 보스 HP·줄 수에 사용한다.
		{TEXT("Font_159"), L"159.spritefont"},
		// 피해 숫자 태그는 원본 DamageTextCBT2의 YoonGasiIIM 계열에 대응한다.
		// eventDamageFont라는 이름의 별도 원본 토큰과 혼동하지 않도록 태그는 유지하고 실제 폰트는 YoonGasiIIM을 등록한다.
		{TEXT("Font_EventDamage"), L"YoonGasiIIM.spritefont"},
	};

	for (const SOURCE_FONT& sourceFont : sourceFonts)
	{
		const filesystem::path sourceFontPath = CRuntimeAssetRoot::Resolve_Font(sourceFont.strFile);

		if (sourceFontPath.empty() || FAILED(CGameInstance::Get().Add_Font(sourceFont.strTag, sourceFontPath.c_str())))
		{
			return E_FAIL;
		}
	}

	// 판단 1. 작은 라벨은 UILabelFont::BAKED_SIZES에 맞춘 별도 크기 파일을 선택적으로 등록한다.
	// 누락은 로그만 남기며 UILabelFont의 기존 큰 폰트 대체 경로를 사용한다.
	for (const wchar_t* pFamily : {L"YG760", L"YoonGasiIIM"})
	{
		for (const int32_t iSize : UILabelFont::BAKED_SIZES)
		{
			const wstring strTag = wstring(L"Font_") + pFamily + L"_" + std::to_wstring(iSize);
			const wstring strFile = wstring(L"UI/Fonts/") + pFamily + L"_" + std::to_wstring(iSize) + L".spritefont";
			const filesystem::path smallFontPath = CRuntimeAssetRoot::Resolve(strFile);

			if (smallFontPath.empty() || FAILED(CGameInstance::Get().Add_Font(strTag, smallFontPath.c_str())))
			{
				OutputDebugStringW((L"[Fonts] optional small label font missing: " + strFile + L"\n").c_str());
			}
		}
	}

	// 판단 2. 큰 Latin 표시는 별도 raster 크기를 등록한다. Resolve_LatinDisplay 소비용이며 일반 라벨 선택에는 쓰지 않는다.
	for (const int32_t iSize : UILabelFont::LATIN_DISPLAY_SIZES)
	{
		const wstring strTag = wstring(L"Font_YoonGasiIIM_Latin") + std::to_wstring(iSize);
		const wstring strFile = wstring(L"UI/Fonts/YoonGasiIIM_Latin") + std::to_wstring(iSize) + L".spritefont";
		const filesystem::path displayFontPath = CRuntimeAssetRoot::Resolve(strFile);

		if (displayFontPath.empty() || FAILED(CGameInstance::Get().Add_Font(strTag, displayFontPath.c_str())))
		{
			OutputDebugStringW((L"[Fonts] optional display font missing: " + strFile + L"\n").c_str());
		}
	}

	return S_OK;
}
