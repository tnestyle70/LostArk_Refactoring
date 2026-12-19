#include "Loading.h"
#include "Engine_VertexTypes.h"
#include "GameInstance.h"
#include "Shader.h"
#include "Loading_UIPresentation.h"
#include "UILabelFont.h"

NS_BEGIN(Client)

// 로비와 맵의 정적 모델이 같은 정점 형식으로 그려지도록 레벨에 원형을 등록한다.
HRESULT CLoading::Ready_StaticMeshShader(const uint32_t iLevelIndex)
{
	return CGameInstance::Get().Add_Prototype(
		iLevelIndex,
		TEXT("Prototype_Component_Shader_VtxMeshBinary"),
		CShader::Create(
			m_pDevice,
			m_pContext,
			TEXT("../Bin/ShaderFiles/Shader_VtxMeshBinary.hlsl"),
			VTXMESH::Elements,
			VTXMESH::iNumElements));
}

// 캐릭터와 소환 NPC는 같은 정점 형식을 사용하지만 재질 패스가 달라 두 원형을 준비한다.
HRESULT CLoading::Ready_AnimatedMeshShader(const uint32_t iLevelIndex)
{
	// 판단 1. Prototype_Component_Shader_VtxAnimMeshBinary은 이후 Clone이 찾는 등록 키다. 등록 실패를 준비 단계에서 반환한다.
	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_Component_Shader_VtxAnimMeshBinary"),
				CShader::Create(
					m_pDevice,
					m_pContext,
					TEXT("../Bin/ShaderFiles/Shader_VtxAnimMeshBinary.hlsl"),
					VTXANIMMESH::Elements,
					VTXANIMMESH::iNumElements))))
	{
		return E_FAIL;
	}

	return CGameInstance::Get().Add_Prototype(
		iLevelIndex,
		TEXT("Prototype_Component_Shader_VtxEstherNpc"),
		CShader::Create(
			m_pDevice,
			m_pContext,
			TEXT("../Bin/ShaderFiles/Shader_VtxEstherNpc.hlsl"),
			VTXANIMMESH::Elements,
			VTXANIMMESH::iNumElements));
}

// 제목과 팁은 레이아웃의 윗변 중앙을 기준으로 확대한다.
void CLoading::Draw_LoadingLine(
	const wstring_t& strFamily,
	const wchar_t* pText,
	const float2_t& vTopCenter,
	f32_t fEmSize,
	const fvector_t& vColor,
	const float2_t& viewportScale)
{
	if (!pText || L'\0' == pText[0])
	{
		return;
	}

	const f32_t fHeight =
		fEmSize * LoadingPresentation::EM_TO_LINE_SPACING * (std::min)(viewportScale.x, viewportScale.y);
	f32_t fScale = 1.f;
	const wstring_t strFont = UILabelFont::Resolve(strFamily, fHeight, fScale);
	const float2_t vPosition{vTopCenter.x * viewportScale.x, vTopCenter.y * viewportScale.y};
	CGameInstance::Get().Draw_Text(strFont, pText, vPosition, vColor, 0.f, float2_t(0.5f, 0.f), fScale);
}

// 복구 문구는 클릭 판정과 같은 사각형의 중앙에 맞춘다.
void CLoading::Draw_RecoveryText(
	const RECOVERY_RECT& Rect, const char_t* pText, f32_t fTargetHeight, const float2_t& viewportScale)
{
	const wstring_t wide(pText, pText + std::char_traits<char_t>::length(pText));
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), wide.c_str());

	if (vMeasured.y <= 0.f)
	{
		return;
	}

	const f32_t fScale = (fTargetHeight / vMeasured.y) * (std::min)(viewportScale.x, viewportScale.y);
	const float2_t vCenter{
		(Rect.fX + Rect.fWidth * 0.5f) * viewportScale.x,
		(Rect.fY + Rect.fHeight * 0.5f) * viewportScale.y};

	CGameInstance::Get()
		.Draw_Text(TEXT("Font_YG330"), wide.c_str(), vCenter, Colors::White, 0.f, float2_t(0.5f, 0.5f), fScale);
}

NS_END
