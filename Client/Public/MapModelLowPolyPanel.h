#pragma once

// 두 맵 저작 창이 같은 선택 DTO와 생성·저장 서비스를 사용한다.
// 실제 모델 데이터와 worker 수명은 service가 소유하고 이 패널은 ImGui 입력만 전달한다.
#include "Client_Defines.h"

#ifdef _DEBUG
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CMapModelLowPolyService;
struct MAP_MODEL_LOW_POLY_SELECTION;
struct MAP_MODEL_LOW_POLY_WORLD_CANDIDATE;

// Panel은 저작 명령만 발행한다. WorldScene owner가 현재 host/세대를 확인해 runtime lease로 전달한다.
enum class MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND : uint8_t
{
	ORIGINAL,
	CANDIDATE,
	RESTORE,
	REVIEW_HLOD,
};

class CMapModelLowPolyPanel final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapModelLowPolyPanel& operator=(const CMapModelLowPolyPanel&) = delete;
	CMapModelLowPolyPanel();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapModelLowPolyPanel(const CMapModelLowPolyPanel&) = delete;
	~CMapModelLowPolyPanel();

	// 메인 스레드의 최신 stable 선택값만 전달받는다. DTO에 borrowed runtime 포인터는 없다.
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ModelLowPolyPanel
	void Render(const MAP_MODEL_LOW_POLY_SELECTION& selection);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	void Render(span<const MAP_MODEL_LOW_POLY_SELECTION> selections, bool worldAvailable);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	bool Consume_WorldRequest(MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND& output);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	bool Get_WorldCandidates(vector<MAP_MODEL_LOW_POLY_WORLD_CANDIDATE>& output, string& error) const;
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	void Set_WorldStatus(string status);
	// 창이 숨겨진 동안에도 완료된 worker 결과를 받아 다음 열기에서 상태가 뒤처지지 않게 한다.
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Poll();
	// 호출 위치 · MapTool.cpp의 CMapTool::Needs_AuthoringFrame
	bool Has_PendingJob() const;
	// 사용자가 명시한 생성 취소다. 원본 모델이나 저장된 후보 파일은 지우지 않는다.
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	void Cancel();

private:
	void Render_Preview();
	void Render_Models();
	void Render_Body(const MAP_MODEL_LOW_POLY_SELECTION& selection, bool worldAvailable);

	// service는 이 패널과 함께 살며 UI 객체 주소를 worker로 전달하지 않는다.
	unique_ptr<CMapModelLowPolyService> m_Service;
	int m_RatioChoice = 2;
	bool m_HasWorldRequest = false;
	MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND m_WorldRequest = MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::RESTORE;
	string m_WorldStatus;

public:
	// MapTool/WorldSceneTool이 자기 초기화 중 호출한다. 실패하면 기존 service를 교체하지 않는다.
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Initialize
	HRESULT Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
};

NS_END
#endif
