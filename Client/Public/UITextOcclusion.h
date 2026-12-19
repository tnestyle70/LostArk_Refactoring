#pragma once

// Client 이름 공간과 기존 공통 선언을 사용한다.
#include "Client_Defines.h"
// 사각형의 f32_t와 NS_BEGIN 등 엔진 공통 타입·매크로를 사용한다.
#include "Engine_Defines.h"

// 가림 순서는 int32_t, 프레임의 사각형 목록은 vector 값으로 보관한다.

NS_BEGIN(Client)

// 참조로 슬롯 정보를 읽기 때문에 헤더에는 이름만 선언한다.
class CUILayoutRuntime;

// UI의 앞뒤 순서를 이미지와 글자가 공유한다. 숫자가 큰 표면이 낮은 layer의 글자를 가린다.
// 범위 밖의 글자는 WORLD로 처리해 모든 UI 표면 아래에 둔다.
NS_BEGIN(UI_TEXT_LAYER)
constexpr int32_t WORLD = 0;
constexpr int32_t HUD = 100;
constexpr int32_t WINDOW = 200;
constexpr int32_t MODAL = 300;
constexpr int32_t PAGE = 400;

// 각 창의 이미지·글자가 함께 사용하는 창 사이의 앞뒤 순서다.
constexpr int32_t WINDOW_INVENTORY = WINDOW + 0;
constexpr int32_t WINDOW_CHARACTER_INFO = WINDOW + 1;
constexpr int32_t WINDOW_AVATAR_BOOK = WINDOW + 2;
constexpr int32_t WINDOW_VEHICLE = WINDOW + 3;
constexpr int32_t WINDOW_HONOR_TITLE = WINDOW + 4;
constexpr int32_t WINDOW_WORLD_MAP = WINDOW + 5;
constexpr int32_t WINDOW_SYSTEM_OPTION = WINDOW + 6;
constexpr int32_t WINDOW_ITEM_UPGRADE = WINDOW + 7;
constexpr int32_t WINDOW_REPAIR = WINDOW + 8;
constexpr int32_t WINDOW_SHOP = WINDOW + 9;
NS_END

// 창 객체를 소유하지 않고 이번 프레임의 layer와 사각형 값만 모은다.
class CUITextOcclusion final
{
public:
	CUITextOcclusion() = default;
	// 텍스트를 가리는 사각형 등록과 같은 프레임의 가림 검사는 Get()의 한 목록을 공유한다.
	CUITextOcclusion(const CUITextOcclusion&) = delete;
	CUITextOcclusion& operator=(const CUITextOcclusion&) = delete;

public:
	// 함수 지역 static으로 보관하는 공용 객체를 차용한다.
	static CUITextOcclusion& Get();

	// MainApp::Update에서 창 영역을 다시 등록하기 전에 이전 목록을 비운다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Begin_InputFrame
	void Begin_Frame();
	// Client 영역 픽셀로 가릴 사각형을 등록한다. 폭·높이가 0 이하면 무시한다.
	// 대표 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders (iLayer에 UI_TEXT_LAYER::WINDOW_INVENTORY 전달)
	void Add_Occluder(int32_t iLayer, f32_t fX, f32_t fY, f32_t fWidth, f32_t fHeight);
	// 슬롯의 문서 기준 사각형을 현재 viewport 픽셀로 바꿔 등록한다.
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_EstherGauge (iLayer에 UI_TEXT_LAYER::HUD 전달)
	void Add_SlotOccluder(int32_t iLayer, const CUILayoutRuntime& View, const char* pSlotId);
	// 현재 글자보다 앞에 있는 표면으로 Engine의 글자 제외 영역을 다시 만든다.
	// 대표 호출 위치 · MainApp.cpp의 CMainApp::Render_Level (iTextLayer에 UI_TEXT_LAYER::WORLD 전달)
	void Apply(int32_t iTextLayer) const;

private:
	// Add_Occluder가 텍스트를 가리는 UI 사각형과 레이어를 저장한다. Apply가 겹침을 판정할 때 두 정보를 함께 읽는다.
	struct OCCLUDER
	{
		int32_t iLayer = 0;
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;
	};
	// Begin_Frame에서 비우고 열린 표면들이 다시 채우는 값 목록이다.
	vector<OCCLUDER> m_Occluders;

};

// 블록 안에는 지정 layer를 적용하고, 소멸 시 WORLD로 바꾼다. 이전 layer를 저장하지 않는다.
class CUITextLayerScope final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CUITextLayerScope& operator=(const CUITextLayerScope&) = delete;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CUITextLayerScope(const CUITextLayerScope&) = delete;

public:
	// 텍스트를 그리는 범위에 진입하면서 해당 레이어의 UI 가림 조건을 적용한다.
	explicit CUITextLayerScope(int32_t iLayer)
	{
		CUITextOcclusion::Get().Apply(iLayer);
	}
	// 텍스트 레이어 범위를 벗어날 때 가림 기준을 WORLD 레이어로 되돌린다.
	~CUITextLayerScope()
	{
		CUITextOcclusion::Get().Apply(UI_TEXT_LAYER::WORLD);
	}
};

NS_END
