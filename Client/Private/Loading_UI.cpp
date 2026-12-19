#include "Loading_UI.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "Texture.h"
#include "UI_Sprite.h"

NS_BEGIN(Client)

// CMainApp이 장치와 컨텍스트를 소유한다. 등록에 실패하면 앱 종료 시 STATIC의 원형도 함께 정리한다.
HRESULT CLoading_UI::Ready_Prototypes(const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext)
{
	// 판단 1. Prototype_GameObject_UI_Sprite은 이후 Clone이 찾는 등록 키다. 등록 실패를 준비 단계에서 반환한다.
	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_GameObject_UI_Sprite"),
				CUI_Sprite::Create(pDevice, pContext))))
	{
		return E_FAIL;
	}

	// 선택 문서가 없거나 슬롯을 읽을 수 없으면 배경도 생략하고 공용 스프라이트만 유지한다.
	const filesystem::path layoutPath = CProjectDataRoot::Resolve(L"UI/Loading/LoadingLayout.json");
	ifstream stream(layoutPath);

	// 판단 2. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!stream.is_open())
	{
		return S_OK;
	}

	const string text((istreambuf_iterator<char>(stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE root;
	string error;

	if (!CDataJson::Parse(text, root, error))
	{
		return S_OK;
	}

	const DATA_JSON_VALUE* pSlots = root.Find("slots");

	if (nullptr == pSlots || !pSlots->Is_Array())
	{
		return S_OK;
	}

	// 판단 3. Ready_LayoutTextures의 성공을 전제로 Ready_Backgrounds이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_LayoutTextures(pDevice, pContext, *pSlots)))
	{
		return E_FAIL;
	}

	return Ready_Backgrounds(pDevice, pContext);
}

// 여러 슬롯이 같은 이미지를 써도 원형은 문서에서 처음 나온 순서대로 한 번만 등록한다.
HRESULT CLoading_UI::Ready_LayoutTextures(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const Engine::DATA_JSON_VALUE& slots)
{
	vector<wstring_t> registeredPaths;

	// 판단 1. registeredPaths에 넣을 값은 slots.Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& slot : slots.Get_Array())
	{
		const DATA_JSON_VALUE* pLayers = slot.Find("layers");

		// 판단 1-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pLayers의 JSON 형식을 먼저 확인한다.
		if (nullptr == pLayers || !pLayers->Is_Array())
		{
			continue;
		}

		// 판단 1-2. registeredPaths에 넣을 값은 pLayers->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& layer : pLayers->Get_Array())
		{
			const DATA_JSON_VALUE* pPath = layer.Find("path");

			// 판단 1-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pPath의 JSON 형식을 먼저 확인한다.
			if (nullptr == pPath || !pPath->Is_String() || pPath->Get_String().empty())
			{
				continue;
			}

			// 로딩 화면은 ASCII 상대 경로를 그대로 확장한 문자열을 텍스처 키로 쓴다.
			const string& narrowPath = pPath->Get_String();
			const wstring_t widePath(narrowPath.begin(), narrowPath.end());

			if (registeredPaths.end() != find(registeredPaths.begin(), registeredPaths.end(), widePath))
			{
				continue;
			}

			registeredPaths.push_back(widePath);

			if (FAILED(Ready_Texture(pDevice, pContext, widePath)))
			{
				return E_FAIL;
			}
		}
	}

	return S_OK;
}

// 레벨이 기본 배경을 교체할 때 쓰는 이미지는 레이아웃의 레이어 목록 밖에 있다.
HRESULT CLoading_UI::Ready_Backgrounds(const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext)
{
	for (const wchar_t* pBackground :
		 {L"UI/Loading/Loading_Background_Valtan.png",
		  L"UI/Loading/Loading_Background_Kouku.png",
		  L"UI/Loading/Loading_Background_Prologue.png",
		  L"UI/Loading/Loading_Background_Maharaka.png",
		  L"UI/Loading/Loading_Background_Sea_0.png",
		  L"UI/Loading/Loading_Background_Colosseum.png"})
	{
		if (FAILED(Ready_Texture(pDevice, pContext, pBackground)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 설치 루트에서 해석할 수 없는 경로는 건너뛴다. 경로가 유효한데 원형 등록이 실패하면 초기화를 중단한다.
HRESULT CLoading_UI::Ready_Texture(
	const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext, const wstring_t& relativePath)
{
	const filesystem::path resolvedPath = CRuntimeAssetRoot::Resolve(relativePath);

	if (resolvedPath.empty())
	{
		return S_OK;
	}

	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				relativePath,
				CTexture::Create(pDevice, pContext, resolvedPath.c_str(), 1))))
	{
		return E_FAIL;
	}

	return S_OK;
}

NS_END
