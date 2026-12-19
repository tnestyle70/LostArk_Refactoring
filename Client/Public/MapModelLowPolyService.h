#pragma once

#include "Client_Defines.h"

#ifdef _DEBUG
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

// 매 UI 프레임에 현재 catalog/선택에서 만든 값 복사다. worker는 owner나 CModel을 차용하지 않는다.
// WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails에서 areaId·assetId 필드에 값을 기록한다.
// MapModelLowPolyService.cpp의 SameSelection에서 areaId·assetId 값을 읽는다.
struct MAP_MODEL_LOW_POLY_SELECTION final
{
	string areaId, assetId;
	uint64_t placementId = 0u;
	// live host의 세대다. worker에는 값만 전달하며 다른 Level의 같은 ID를 재사용하지 않는다.
	uint64_t runtimeGeneration = 0u;
	uint32_t levelIndex = UINT32_MAX, meshIndex = UINT32_MAX;
	std::filesystem::path modelRelativePath, resolvedModelPath;
	uint64_t currentVertexCount = 0u, currentIndexCount = 0u;
	// 원본 native 재질/UV 소비 계약을 후보의 같은 material slot에 전달한다.
	vector<Engine::MODEL_MATERIAL_OVERRIDE> materialOverrides;
};

// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll에서 indexCount·materialIndex 필드에 값을 기록한다.
struct MAP_MODEL_LOW_POLY_ROW final
{
	uint32_t meshIndex = 0u, materialIndex = 0u;
	uint64_t sourceVertexCount = 0u, sourceIndexCount = 0u;
	uint64_t vertexCount = 0u, indexCount = 0u;
	bool targetReached = false;
	string status;
};

// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll에서 busy·hasCandidate 필드에 값을 기록한다.
// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll에서 lodDistanceMeters 값을 읽는다.
struct MAP_MODEL_LOW_POLY_STATE final
{
	bool busy = false, hasCandidate = false, saved = false;
	bool targetReached = false, reduced = false;
	uint64_t sourceVertexCount = 0u, sourceIndexCount = 0u;
	uint64_t vertexCount = 0u, indexCount = 0u;
	float targetRatio = .125f;
	float lodDistanceMeters = 50.f;
	string status, savedModelPath;
	vector<MAP_MODEL_LOW_POLY_ROW> meshes;
};

// 모델 파일 하나를 한 번 생성한다. 같은 geometry를 쓰는 placement/RNM material variant는
// 대상 목록에 남기고 생성·저장 횟수만 합친다. counts는 placement 배수를 곱하지 않은 파일 수치다.
// MapModelLowPolyService.cpp의 CMapModelLowPolyService::STATE::Refresh에서 failed·queued 필드에 값을 기록한다.
struct MAP_MODEL_LOW_POLY_MODEL_STATE final
{
	std::filesystem::path sourceModel;
	uint32_t targetCount = 0u;
	bool queued = false, failed = false;
	MAP_MODEL_LOW_POLY_STATE state;
};

// main thread에서만 차용·복사하는 비교 후보다. model은 후보 geometry를 소유하며 live 원본
// material/lighting/transform을 대체하지 않는다. runtime은 targets의 stable ID와 세대를 다시
// 확인하고 자기 preview lease가 이 shared 소유권을 잡은 뒤 기존 draw 경로로만 사용한다.
// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Get_WorldCandidates에서 candidateModel·distanceMeters 필드에 값을 기록한다.
// WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails에서 model·sourceGeometryMetadataIdentitySha256 값을 읽는다.
struct MAP_MODEL_LOW_POLY_WORLD_CANDIDATE final
{
	uint64_t generation = 0u;
	std::filesystem::path sourceModel, candidateModel;
	vector<MAP_MODEL_LOW_POLY_SELECTION> targets;
	shared_ptr<Engine::CModel> model;
	// 파일 freshness와 별도로 runtime에 이미 로드된 원본 geometry identity를 대조한다.
	// metadata가 없는 원본의 zero digest는 월드 비교만 거절하고 생성/저장은 유지한다.
	array<uint8_t, 32> sourceGeometryPayloadSha256{}, sourceGeometryMetadataIdentitySha256{};
	float distanceMeters = 50.f;
};

// MapTool/WorldSceneTool의 공용 저작 세션이다. CPU 생성 job과 저장 후보만 소유하며,
// 선택을 바꾸면 이전 job을 취소하고 결과를 폐기한다. 제품 모델의 수명은 기존 runtime이 소유한다.
class CMapModelLowPolyService final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapModelLowPolyService& operator=(const CMapModelLowPolyService&) = delete;
	CMapModelLowPolyService();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapModelLowPolyService(const CMapModelLowPolyService&) = delete;
	~CMapModelLowPolyService();

	void Select(const MAP_MODEL_LOW_POLY_SELECTION& selection);
	// 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Select
	void Select(span<const MAP_MODEL_LOW_POLY_SELECTION> selections);
	uint64_t Get_SelectionGeneration() const;
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Body
	bool Begin_Generate(float targetRatio);
	// 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Begin_Generate
	void Poll();
	// 대표 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Select
	void Cancel();
	const MAP_MODEL_LOW_POLY_STATE& Get_State() const;
	const vector<MAP_MODEL_LOW_POLY_MODEL_STATE>& Get_ModelStates() const;
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Models
	size_t Get_ActiveModel() const;
	const MAP_MODEL_LOW_POLY_SELECTION* Get_ActiveSelection() const;
	const string& Get_SelectionStatus() const;
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Body
	// m_State->GeometryBytes에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint64_t Get_GeometryBytes() const;
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Models
	void Set_ActiveModel(size_t index);
	// 대표 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Body
	// m_State->Busy에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_Busy() const;
	// 전체 선택의 후보가 준비된 뒤에만 output을 교체한다. 부분 실패/세대 변경은 기존 output 보존.
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Get_WorldCandidates
	bool Get_WorldCandidates(vector<MAP_MODEL_LOW_POLY_WORLD_CANDIDATE>& output, string& error) const;
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Body
	void Set_LodDistance(float metres);

	// 원본/후보는 별도 RT를 가진다. 동일 UI frame에서 두 SRV를 ImGui에 제출해도 덮어쓰지 않는다.
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Preview
	void Set_Preview(bool candidate);
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Preview
	ID3D11ShaderResourceView* Render_Preview(uint32_t width, uint32_t height);
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Preview
	void Orbit(float dx, float dy);
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Preview
	void Zoom(float wheelDelta);
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Render_Body
	bool Save_AndApply();

private:
	struct STATE;
	unique_ptr<STATE> m_State;

public:
	// 호출 위치 · MapModelLowPolyPanel.cpp의 CMapModelLowPolyPanel::Initialize
	HRESULT Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
};

NS_END
#endif
