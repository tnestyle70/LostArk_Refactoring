#pragma once

#include "Client_Defines.h"
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Engine)
class CModel;
struct STATIC_MODEL_LOW_POLY_REPORT;
NS_END

NS_BEGIN(Client)

// 원본 옆 Resources 파생 모델의 연결 정보다. placement/catalog/TRS/재질 저작 데이터는 바꾸지 않는다.
struct MAP_MODEL_LOW_POLY_POLICY final
{
	std::filesystem::path sourceModel, lowPolyModel;
	string sourceSha256, lowPolySha256;
	float distanceMeters = 50.f;
};

class CMapModelLowPolyStore final
{
public:
	// Loader와 MapTool prototype 준비가 호출한다. 저장된 정책이 있으면 두 CModel을
	// 맵 로딩 중 준비한다. 누락/변조/준비 실패는 원본을 유지하고 진단을 출력한다.
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Admit_AuthoringPrototype (반환값을 model에 저장)
	static unique_ptr<Engine::CModel> Create_Model(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		const Engine::MODEL_ASSET_LOAD_DESC& source,
		fmatrix_t preTransform);

	// source는 Resources 내부의 실제 원본 절대 경로다. 문서가 없으면 S_FALSE이며
	// 기존 policy는 보존한다. 잘못된 문서와 원본 hash 불일치는 실패다.
	static HRESULT Read(const std::filesystem::path& source, MAP_MODEL_LOW_POLY_POLICY& policy, string& error);

#ifdef _DEBUG
	// GPU 준비 전후와 명시적인 월드 비교 입력에서만 호출한다. 생성 때 캡처한 파일 identity와
	// 현재 Resources 파일을 대조하며, 정책 저장은 여전히 Save의 별도 revision CAS를 따른다.
	// 대표 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Get_WorldCandidates (source에 job.ready->source.meshPath 전달)
	static HRESULT Check_CandidateIdentity(
		const std::filesystem::path& source,
		const std::filesystem::path& lowPoly,
		const string& sourceSha256,
		const string& lowPolySha256,
		string& error);
	// Generate 시 저장 기준을 값으로 캡처한다. bytes는 worker에 넘길 수 있고 파일 핸들은 보유하지 않는다.
	// 대표 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Save_AndApply (source에 ready.source.meshPath 전달)
	static HRESULT Read_Baseline(const std::filesystem::path& source, string& bytes, bool& exists, string& error);
	// 후보 검증 뒤 마지막 저장 단계다. 최신 bytes가 baseline과 다르면 무변경 실패한다.
	// 새 WModel은 불변이며 이 함수는 원본과 그 재질을 쓰지 않는다. 변경 전 recipe를 백업하고 원자 교체한다.
	// 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Save_AndApply (source에 ready.source.meshPath 전달)
	static HRESULT Save(
		const std::filesystem::path& source,
		const std::filesystem::path& lowPoly,
		const Engine::STATIC_MODEL_LOW_POLY_REPORT& report,
		float distanceMeters,
		const string& baseline,
		bool baselineExists,
		string& error);
#endif
};

NS_END
