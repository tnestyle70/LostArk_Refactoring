#include "Model.h"
#include "Engine_StdDefines.h"
#include "ModelMaterialSource.h"
#include "SourceCharacterProgramRegistry.h"
#include "Material.h"
#include "Mesh.h"
#include "Shader.h"
#include "Assimp/scene.h"
#include "Profiler.h"
#include "GameInstance.h"
#include <cctype>
#include <new>

// 모델 재질을 준비해 mesh 슬롯에 바인딩한다. 일반 clone은 재질을 공유하고, 별도 variant는 원본 채널을 검증해 독립 재질을 만든다.

// 대표 호출 위치 · Model_Materials.cpp의 CModel::Override_SourceCharacterConstants
// 원본 머리 프로그램 번호와 base/light 상수를 읽어 이 재질에 추가 UV 채널이 필요한지 판정한다.
static bool NativeHairUsesExtraUV(const Engine::MODEL_SOURCE_CHARACTER_PARAMETERS& source)
{
	// Program 7의 UV1은 두 색 보간에만 쓰인다. UV0만 가진 일부 원본 머리 mesh는 해당 분기를 사용하지 않는다.
	return source.program == 7u && (source.baseConstants[16].x != 0.f || source.lightConstants[13].x != 0.f ||
									source.baseConstants[18].y == 0.f || source.baseConstants[18].w == 0.f ||
									source.lightConstants[15].y == 0.f || source.lightConstants[15].w == 0.f);
}

// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Render_Static
// 메시가 가리키는 재질과 요청한 텍스처 슬롯을 찾아 셰이더 상수에 연결한다. 잘못된 메시·재질은 그리기 전에 실패한다.

NS_BEGIN(Engine)
HRESULT CModel::Bind_Material(
	shared_ptr<class CShader> pShader,
	const char_t* pConstantName,
	uint32_t iMeshIndex,
	aiTextureType eType,
	uint32_t iTextureIndex)
{
	uint32_t iMaterialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	if (iMaterialIndex >= m_iNumMaterials)
	{
		return E_FAIL;
	}

	return m_Materials[iMaterialIndex]->Bind_Material(pShader, pConstantName, eType, iTextureIndex);
}

// 호출 위치 · Character.cpp의 CCharacter::Set_FaceIrisTexture
// 지정 재질·텍스처 슬롯에 대체 뷰를 적용해 이후 바인딩에 반영한다. 원본 텍스처와 실행 중 덮어쓰기 상태를 구분한다.
uint32_t CModel::Override_MaterialTexture(
	const char_t* pMaterialNameFragment,
	const aiTextureType eType,
	const uint32_t iTextureIndex,
	ComPtr<ID3D11ShaderResourceView> pTexture)
{
	// 판단 1. 지정 재질·텍스처 슬롯에 대체 뷰를 적용해 이후 바인딩에 반영한다.
	if (nullptr == pMaterialNameFragment || 0 == pMaterialNameFragment[0])
	{
		return 0u;
	}

	/* rig마다 원본 재질 이름의 대소문자가 달라 대소문자 구분 없이 비교한다. */
	string fragment = pMaterialNameFragment;

	transform(
		fragment.begin(),
		fragment.end(),
		fragment.begin(),
		[](unsigned char c)
		{
			return static_cast<char_t>(tolower(c));
		});

	uint32_t matched = 0u;

	for (auto& pMaterial : m_Materials)
	{
		if (nullptr == pMaterial)
		{
			continue;
		}

		string name = pMaterial->Get_Name();

		transform(
			name.begin(),
			name.end(),
			name.begin(),
			[](unsigned char c)
			{
				return static_cast<char_t>(tolower(c));
			});

		if (name.find(fragment) == string::npos)
		{
			continue;
		}

		pMaterial->Set_TextureOverride(eType, iTextureIndex, pTexture);
		++matched;
	}

	return matched;
}

// 호출 위치 · Character.cpp의 CCharacter::Set_DyeColor
// 지정한 재질의 염색 입력을 바꿔 모델 인스턴스의 다음 표면 바인딩에 사용할 색을 갱신한다.
uint32_t CModel::Override_MaterialDyeColor(
	const char_t* pMaterialNameFragment, const float4_t& vDiffuse, const float4_t& vRegionA)
{
	// 판단 1. 대상 재질 이름과 염색 지원 여부를 함께 확인한다. 이름이 비었거나 염색 슬롯이 없는 재질의 기본 색을 실수로 덮어쓰지 않는다.
	if (nullptr == pMaterialNameFragment || 0 == pMaterialNameFragment[0])
	{
		return 0u;
	}

	string fragment = pMaterialNameFragment;

	transform(
		fragment.begin(),
		fragment.end(),
		fragment.begin(),
		[](unsigned char c)
		{
			return static_cast<char_t>(tolower(c));
		});

	uint32_t matched = 0u;

	for (auto& pMaterial : m_Materials)
	{
		if (nullptr == pMaterial || !pMaterial->Has_DyeColor())
		{
			continue;
		}

		string name = pMaterial->Get_Name();

		transform(
			name.begin(),
			name.end(),
			name.begin(),
			[](unsigned char c)
			{
				return static_cast<char_t>(tolower(c));
			});

		if (name.find(fragment) == string::npos)
		{
			continue;
		}

		pMaterial->Set_DyeColorOverride(vDiffuse, vRegionA);
		++matched;
	}

	return matched;
}
NS_END

/* Override_*는 대소문자 구분 없는 재질 이름 부분 일치를 사용해 호출자가 rig의 재질 순서에 의존하지 않게 한다. */
// 대표 호출 위치 · Model_Materials.cpp의 CModel::Override_SourceCharacterConstants
static bool_t MaterialNameContains(const string& name, const string& fragment)
{
	string lowered = name;

	transform(
		lowered.begin(),
		lowered.end(),
		lowered.begin(),
		[](unsigned char c)
		{
			return static_cast<char_t>(tolower(c));
		});

	return lowered.find(fragment) != string::npos;
}

// 대표 호출 위치 · Model_Materials.cpp의 CModel::Override_SourceCharacterConstants
// 재질 이름의 검색 문자열을 같은 대소문자 기준으로 맞춰 표면 구분과 부분 문자열 비교에 사용한다.
static string LoweredFragment(const char_t* pMaterialNameFragment)
{
	// 판단 1. 재질 이름의 검색 문자열을 같은 대소문자 기준으로 맞춰 표면 구분과 부분 문자열 비교에 사용한다.
	string fragment = nullptr != pMaterialNameFragment ? pMaterialNameFragment : "";

	transform(
		fragment.begin(),
		fragment.end(),
		fragment.begin(),
		[](unsigned char c)
		{
			return static_cast<char_t>(tolower(c));
		});

	return fragment;
}

NS_BEGIN(Engine)
// 모델의 재질별 텍스처 대체 목록을 비워 다음 드로우에서 원래 슬롯을 해석하도록 한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CModel::Clear_MaterialTextureOverrides에 대한 명시적 호출식을 확인하지 못했다.
void CModel::Clear_MaterialTextureOverrides()
{
	// 판단 1. 모델의 재질별 텍스처 대체 목록을 비워 다음 드로우에서 원래 슬롯을 해석하도록 한다.
	for (auto& pMaterial : m_Materials)
	{
		if (nullptr != pMaterial)
		{
			pMaterial->Clear_TextureOverrides();
		}
	}
}

// 호출 위치 · Character.cpp의 CCharacter::Set_DyeColor
// 모델의 재질별 실행 중 염색색을 지우고 각 재질의 저작값을 다시 사용한다.
void CModel::Clear_MaterialDyeColorOverrides()
{
	// 판단 1. 모델의 재질별 실행 중 염색색을 지우고 각 재질의 저작값을 다시 사용한다.
	for (auto& pMaterial : m_Materials)
	{
		if (nullptr != pMaterial)
		{
			pMaterial->Clear_DyeColorOverride();
		}
	}
}

// 호출 위치 · Character.cpp의 CCharacter::Set_HairTwoTone
// 헤어 마스크 등 두 색을 사용하는 재질에 기준색과 보조 염색색을 전달한다.
uint32_t CModel::Override_MaterialDyeTwoTone(
	const char_t* pMaterialNameFragment, const f32_t fStrength, const f32_t fRange)
{
	// 판단 1. 요청한 이름 조각에 해당하는 재질 중 염색을 지원하는 것에만 투톤 변경을 시도한다. 일치 여부를 돌려 호출자가 적용 대상을 확인할 수 있다.
	if (nullptr == pMaterialNameFragment || 0 == pMaterialNameFragment[0])
	{
		return 0u;
	}

	string fragment = pMaterialNameFragment;

	transform(
		fragment.begin(),
		fragment.end(),
		fragment.begin(),
		[](unsigned char c)
		{
			return static_cast<char_t>(tolower(c));
		});

	uint32_t matched = 0u;

	for (auto& pMaterial : m_Materials)
	{
		if (nullptr == pMaterial || !pMaterial->Has_DyeColor())
		{
			continue;
		}

		string name = pMaterial->Get_Name();

		transform(
			name.begin(),
			name.end(),
			name.begin(),
			[](unsigned char c)
			{
				return static_cast<char_t>(tolower(c));
			});

		if (name.find(fragment) == string::npos)
		{
			continue;
		}

		pMaterial->Set_DyeTwoTone(fStrength, fRange);
		++matched;
	}

	return matched;
}

// 호출 위치 · Character.cpp의 CCharacter::Set_DyeColor
// 선택한 재질의 diffuse tint를 변경해 후속 표면 렌더가 새 색을 사용하도록 한다.
uint32_t CModel::Override_MaterialDiffuseTint(const char_t* pMaterialNameFragment, const float4_t& vTint)
{
	// 판단 1. 선택한 재질의 diffuse tint를 변경해 후속 표면 렌더가 새 색을 사용하도록 한다.
	if (nullptr == pMaterialNameFragment || 0 == pMaterialNameFragment[0])
	{
		return 0u;
	}

	string fragment = pMaterialNameFragment;

	transform(
		fragment.begin(),
		fragment.end(),
		fragment.begin(),
		[](unsigned char c)
		{
			return static_cast<char_t>(tolower(c));
		});

	uint32_t matched = 0u;

	for (auto& pMaterial : m_Materials)
	{
		if (nullptr == pMaterial)
		{
			continue;
		}

		string name = pMaterial->Get_Name();

		transform(
			name.begin(),
			name.end(),
			name.begin(),
			[](unsigned char c)
			{
				return static_cast<char_t>(tolower(c));
			});

		if (name.find(fragment) == string::npos)
		{
			continue;
		}

		pMaterial->Set_DiffuseTint(vTint);
		++matched;
	}

	return matched;
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Rebuild_PresentationOwnerControls
// 원본 캐릭터 프로그램용 상수 행을 지정 재질에 적용한다. 범위·재질이 맞지 않으면 실패를 반환한다.
uint32_t CModel::Override_SourceCharacterConstants(
	const char_t* pMaterialNameFragment, const MODEL_SOURCE_CHARACTER_PARAMETERS& parameters)
{
	const string fragment = LoweredFragment(pMaterialNameFragment);

	// 판단 1. 원본 캐릭터 프로그램용 상수 행을 지정 재질에 적용한다. 범위·재질이 맞지 않으면 실패를 반환한다.
	if (fragment.empty())
	{
		return 0u;
	}

	uint32_t matched = 0u;

	for (auto& pMaterial : m_Materials)
	{
		if (nullptr == pMaterial || !pMaterial->Has_SourceCharacterProgram() ||
			!MaterialNameContains(pMaterial->Get_Name(), fragment))
		{
			continue;
		}

		if (NativeHairUsesExtraUV(parameters) && m_pMaterialSource)
		{
			const size_t materialIndex = static_cast<size_t>(&pMaterial - m_Materials.data());

			if (any_of(
					m_pMaterialSource->meshes.begin(),
					m_pMaterialSource->meshes.end(),
					[&](const auto& mesh)
					{
						return mesh.materialIndex == materialIndex && !mesh.hasTexcoord1;
					}))
			{
				continue;
			}
		}

		if (pMaterial.use_count() > 1)
		{
			pMaterial = pMaterial->Clone_ForOverrides();
		}

		if (pMaterial->Set_SourceCharacterConstants(parameters))
		{
			++matched;
		}
	}

	return matched;
}

// 호출 위치 · Character.cpp의 CCharacter::Set_FaceStampTexture
// 원본 캐릭터 입력의 지정 텍스처를 해당 재질에서 교체한다. 이후 캐릭터 셰이더 입력이 이 덮어쓰기를 사용한다.
uint32_t CModel::Override_SourceCharacterTexture(
	const char_t* pMaterialNameFragment, const uint32_t iRegister, ComPtr<ID3D11ShaderResourceView> pTexture)
{
	const string fragment = LoweredFragment(pMaterialNameFragment);

	// 판단 1. 원본 캐릭터 입력의 지정 텍스처를 해당 재질에서 교체한다. 이후 캐릭터 셰이더 입력이 이 덮어쓰기를 사용한다.
	if (fragment.empty())
	{
		return 0u;
	}

	uint32_t matched = 0u;

	for (auto& pMaterial : m_Materials)
	{
		if (nullptr == pMaterial || !pMaterial->Has_SourceCharacterProgram() ||
			!MaterialNameContains(pMaterial->Get_Name(), fragment))
		{
			continue;
		}

		if (pMaterial.use_count() > 1)
		{
			pMaterial = pMaterial->Clone_ForOverrides();
		}

		if (pMaterial->Set_SourceCharacterTextureOverride(iRegister, pTexture))
		{
			++matched;
		}
	}

	return matched;
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Update_VehiclePresentationControls
// 해당 모델 재질의 캐릭터용 실행 중 입력을 정리해 다시 저작된 상수·텍스처로 바인딩하도록 한다.
void CModel::Clear_SourceCharacterOverrides()
{
	// 판단 1. 해당 모델 재질의 캐릭터용 실행 중 입력을 정리해 다시 저작된 상수·텍스처로 바인딩하도록 한다.
	for (auto& pMaterial : m_Materials)
	{
		if (nullptr != pMaterial && pMaterial->Has_SourceCharacterProgram())
		{
			if (pMaterial.use_count() > 1)
			{
				pMaterial = pMaterial->Clone_ForOverrides();
			}

			pMaterial->Clear_SourceCharacterOverrides();
		}
	}
}

// 요청한 재질의 현재 diffuse tint를 출력한다. 편집·비교 경로가 값을 읽는 동안 활성 재질의 색은 그대로다.
// 호출 위치 · DeferredMaterialRenderUtils.cpp의 Bind_DeferredMaterialInputs
const float4_t* CModel::Get_MaterialDiffuseTint(const uint32_t iMeshIndex) const
{
	// 판단 1. 요청한 재질의 현재 diffuse tint를 출력한다. 편집·비교 경로가 값을 읽는 동안 활성 재질의 색은 그대로다.
	if (iMeshIndex >= m_iNumMeshes)
	{
		return nullptr;
	}

	const uint32_t iMaterialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	if (iMaterialIndex >= m_iNumMaterials || nullptr == m_Materials[iMaterialIndex])
	{
		return nullptr;
	}

	return &m_Materials[iMaterialIndex]->Get_DiffuseTint();
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Uses_AttributeSensitiveLod
// 메시·재질에서 요청한 텍스처 종류와 슬롯이 실제로 준비됐는지 검사한다.
bool_t CModel::Has_MaterialTexture(uint32_t iMeshIndex, aiTextureType eType, uint32_t iTextureIndex) const
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return false;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	return materialIndex < m_Materials.size() && m_Materials[materialIndex]->Has_Texture(eType, iTextureIndex);
}

// 메시의 재질에 저장된 염색·기본 색 파라미터를 조회해 해당 패스의 색 입력에 사용한다.
// 호출 위치 · DeferredMaterialRenderUtils.cpp의 Bind_DeferredMaterialInputs
const MODEL_COLOR_TINT* CModel::Get_MaterialColorTint(uint32_t iMeshIndex) const
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return nullptr;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	if (materialIndex >= m_Materials.size())
	{
		return nullptr;
	}

	return &m_Materials[materialIndex]->Get_ColorTint();
}

// 선택한 메시에서 원본 특수 표면을 해석해 해당 셰이더 프로그램이 소비할 재질 입력을 연결한다.
// 호출 위치 · MapAssetRenderUtils.cpp의 CMapAssetRenderUtils::Bind_Material이 원본 특수 표면의 입력을 준비할 때 모델을 통해 호출한다.
HRESULT CModel::Bind_SourceSpecialSurface(shared_ptr<CShader> shader, uint32_t meshIndex)
{
	// 판단 1. 선택한 메시에서 원본 특수 표면을 해석해 해당 셰이더 프로그램이 소비할 재질 입력을 연결한다.
	if (meshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[meshIndex]->Get_MaterialIndex();

	if (materialIndex >= m_Materials.size())
	{
		return E_INVALIDARG;
	}

	return m_Materials[materialIndex]->Bind_SourceSpecialSurface(shader);
}

// 지형 재질의 원본 레이어·텍스처 입력을 메시의 draw에 맞춰 준비한다.
// 호출 위치 · MapAssetRenderUtils.cpp의 CMapAssetRenderUtils::Bind_Material이 원본 지형 재질을 그릴 때 모델과 메시 인덱스를 사용한다.
HRESULT CModel::Bind_SourceLandscapeSurface(shared_ptr<CShader> shader, uint32_t meshIndex)
{
	// 판단 1. 지형 재질의 원본 레이어·텍스처 입력을 메시의 draw에 맞춰 준비한다.
	if (!shader || meshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[meshIndex]->Get_MaterialIndex();

	if (materialIndex >= m_Materials.size() || !m_Materials[materialIndex])
	{
		return E_INVALIDARG;
	}

	return m_Materials[materialIndex]->Bind_SourceLandscapeSurface(shader);
}

// 호출 위치 · MapStaticProxyBaker.cpp의 CMapStaticProxyBaker::Bind_Replacement
// 메시의 재질에서 표면 조명 입력을 골라 shader에 전달하고 실제 바인딩 결과를 돌려준다.
HRESULT CModel::Bind_SurfaceLighting(shared_ptr<CShader> shader, uint32_t meshIndex)
{
	// 판단 1. 메시의 재질에서 표면 조명 입력을 골라 shader에 전달하고 실제 바인딩 결과를 돌려준다.
	if (meshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[meshIndex]->Get_MaterialIndex();

	if (materialIndex >= m_Materials.size())
	{
		return E_INVALIDARG;
	}

	return m_Materials[materialIndex]->Bind_SurfaceLighting(shader);
}

// 메시의 원본 캐릭터 재질을 찾아 프로그램·상수·텍스처를 셰이더에 연결한다.
// 호출 위치 · DeferredMaterialRenderUtils.cpp의 Bind_DeferredMaterialInputs.
HRESULT CModel::Bind_SourceCharacter(shared_ptr<CShader> shader, uint32_t meshIndex)
{
	// 판단 1. 메시의 원본 캐릭터 재질을 찾아 프로그램·상수·텍스처를 셰이더에 연결한다.
	if (meshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[meshIndex]->Get_MaterialIndex();

	if (materialIndex >= m_Materials.size() || !m_Materials[materialIndex])
	{
		return E_INVALIDARG;
	}

	return m_Materials[materialIndex]->Bind_SourceCharacter(shader);
}

// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Render_OpaqueGhost
// 현재 메시의 캐릭터 재질에서 전방 조명 계산에 필요한 원본 입력을 바인딩한다.
HRESULT CModel::Bind_SourceCharacterForwardLight(shared_ptr<CShader> shader, uint32_t meshIndex)
{
	// 판단 1. 현재 메시의 캐릭터 재질에서 전방 조명 계산에 필요한 원본 입력을 바인딩한다.
	if (meshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[meshIndex]->Get_MaterialIndex();

	if (materialIndex >= m_Materials.size() || !m_Materials[materialIndex])
	{
		return E_INVALIDARG;
	}

	return m_Materials[materialIndex]->Bind_SourceCharacterForwardLight(shader);
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Get_StaticMeshLodSupport
// 메시가 사용하는 재질의 표면 설정을 빌려 원본 프로그램 분기·렌더 정책을 판정할 수 있게 한다.
const MODEL_SURFACE_PARAMETERS* CModel::Get_MaterialSurface(uint32_t iMeshIndex) const
{
	// 판단 1. 메시가 사용하는 재질의 표면 설정을 빌려 원본 프로그램 분기·렌더 정책을 판정할 수 있게 한다.
	if (iMeshIndex >= m_Meshes.size())
	{
		return nullptr;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	return materialIndex < m_Materials.size() ? &m_Materials[materialIndex]->Get_Surface() : nullptr;
}

// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Try_GetStaticShadowRevision
// 현재 모델의 재질에 원래 텍스처와 다른 실행 중 바인딩이 있는지 확인해 공유·배칭 가능 여부를 판정한다.
bool_t CModel::Has_MaterialTextureOverrides(uint32_t iMeshIndex) const
{
	// 판단 1. 현재 모델의 재질에 원래 텍스처와 다른 실행 중 바인딩이 있는지 확인해 공유·배칭 가능 여부를 판정한다.
	if (iMeshIndex >= m_Meshes.size() || !m_Meshes[iMeshIndex])
	{
		return true;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	return materialIndex >= m_Materials.size() || !m_Materials[materialIndex] ||
		   m_Materials[materialIndex]->Has_TextureOverrides();
}

// 선택한 메시의 재질과 표면 슬롯에서 실제 사용할 텍스처 뷰를 해석해 shader 상수에 바인딩한다.
// 호출 위치 · MapAssetRenderUtils.cpp의 렌더 재질 준비 코드가 모델에 셰이더 변수명·메시 인덱스·Assimp 텍스처 종류를 지정해 호출한다.
HRESULT CModel::Bind_SurfaceTexture(
	shared_ptr<CShader> pShader, const char_t* pConstantName, uint32_t iMeshIndex, aiTextureType eType)
{
	// 판단 1. 호출자가 지정한 메시 번호 오류와 메시 내부의 잘못된 재질 번호는 원인이 다르다. 전자는 E_INVALIDARG, 후자는 E_FAIL로 바인딩 호출자에게 돌려준다.
	if (iMeshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	return materialIndex < m_Materials.size()
			   ? m_Materials[materialIndex]->Bind_SurfaceTexture(pShader, pConstantName, eType)
			   : E_FAIL;
}

// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh
// 런타임 메시로부터 원본 재질 인덱스를 확인해 출력한다. 대응되지 않으면 실패를 반환한다.
bool_t CModel::Try_GetSourceMaterialIndex(const uint32_t iMeshIndex, uint32_t& iOutMaterialIndex) const
{
	// 판단 1. 런타임 메시로부터 원본 재질 인덱스를 확인해 출력한다. 대응되지 않으면 실패를 반환한다.
	if (iMeshIndex >= m_Meshes.size() || nullptr == m_Meshes[iMeshIndex])
	{
		return false;
	}

	const uint32_t iMaterialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	if (iMaterialIndex >= m_Materials.size())
	{
		return false;
	}

	iOutMaterialIndex = iMaterialIndex;

	return true;
}
NS_END

// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Render
// 메시가 선택한 재질 이름을 반환한다. 범위를 벗어나면 빈 이름으로 조회 실패를 표현한다.
const string& CModel::Get_MaterialName(uint32_t iMeshIndex) const
{
	static const string Empty;

	// 판단 1. 메시가 선택한 재질 이름을 반환한다. 범위를 벗어나면 빈 이름으로 조회 실패를 표현한다.
	if (iMeshIndex >= m_Meshes.size())
	{
		return Empty;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	return materialIndex < m_Materials.size() ? m_Materials[materialIndex]->Get_Name() : Empty;
}

NS_BEGIN(Engine)
// 메시의 재질 이름에서 미리 계산한 해시를 조회해 반복되는 이름 비교에 사용한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CModel::Get_MaterialNameHash에 대한 명시적 호출식을 확인하지 못했다.
uint64_t CModel::Get_MaterialNameHash(uint32_t iMeshIndex) const
{
	// 판단 1. 메시의 재질 이름에서 미리 계산한 해시를 조회해 반복되는 이름 비교에 사용한다.
	if (iMeshIndex >= m_Meshes.size())
	{
		return 0u;
	}

	const uint32_t materialIndex = m_Meshes[iMeshIndex]->Get_MaterialIndex();

	return materialIndex < m_Materials.size() ? m_Materials[materialIndex]->Get_NameHash() : 0u;
}
NS_END

HRESULT MODEL_MATERIAL_SOURCE::Build_Materials(
	const MODEL_ASSET_LOAD_DESC& loadDesc, vector<MODEL_MATERIAL_DATA>& output) const
{
	/* 연결 검증을 먼저 끝내 잘못된 교체 입력이 공유 prototype·기존 재질을 바꾸지 않게 한다. */
	auto stagedMaterials = materials;
	vector<string> overriddenNames;

	for (const MODEL_MATERIAL_OVERRIDE& replacement : loadDesc.materialOverrides)
	{
		const auto failOverride = [&](const char* reason)
		{
			OutputDebugStringA(("[CModel] Material override rejected: " + loadDesc.meshPath.string() + " / " +
								replacement.materialName + " / " + reason + "\n")
								   .c_str());
			return E_INVALIDARG;
		};

		if (replacement.surface.renderMode > MODEL_SURFACE_RENDER_MODE::WATER ||
			replacement.surface.cullMode > MODEL_SURFACE_CULL_MODE::TWO_SIDED)
		{
			return failOverride("invalid material render or cull mode");
		}

		if (!replacement.surface.environmentLegacyEnabled && !replacement.surface.hasSourceIndirect)
		{
			return failOverride("disabled legacy environment requires source indirect inputs");
		}

		if (replacement.surface.hasSourceIndirect)
		{
			const auto& source = replacement.surface;

			if ((source.family != MODEL_SURFACE_FAMILY::PBR_OPAQUE &&
				 source.family != MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE) ||
				!source.hasEnvironmentCube || replacement.environmentCubePath.empty() ||
				replacement.environmentBRDFPath.empty() || replacement.sourceIndirectCubePath.empty() ||
				replacement.sourceIndirectBRDFPath.empty())
			{
				return failOverride("source indirect requires PBR environment inputs");
			}

			for (const float value :
				 {source.sourceIndirectColor.x,
				  source.sourceIndirectColor.y,
				  source.sourceIndirectColor.z,
				  source.sourceIndirectColor.w})
			{
				if (!std::isfinite(value) || value < 0.f)
				{
					return failOverride("invalid source indirect environment color");
				}
			}

			const auto& rotation = source.sourceIndirectRotation;

			if (!std::isfinite(rotation.x) || !std::isfinite(rotation.y) || std::abs(rotation.x) > 1.f ||
				std::abs(rotation.y) > 1.f ||
				std::abs(rotation.x * rotation.x + rotation.y * rotation.y - 1.f) > 0.0001f)
			{
				return failOverride("invalid source indirect rotation");
			}

			for (const auto& row : source.sourceIndirectSH)
			{
				for (const float value : {row.x, row.y, row.z, row.w})
				{
					if (!std::isfinite(value) || std::abs(value) > 64.f)
					{
						return failOverride("invalid source indirect SH component");
					}
				}
			}

			if (source.sourceIndirectSH[6].w != 1.f)
			{
				return failOverride("source indirect SH reserved w must be one");
			}

			const float nonnegative[] = {
				source.sourceUpperSkyColor.x,
				source.sourceUpperSkyColor.y,
				source.sourceUpperSkyColor.z,
				source.sourceLowerSkyColor.x,
				source.sourceLowerSkyColor.y,
				source.sourceLowerSkyColor.z,
				source.sourceAmbientAndSkyFactor.x,
				source.sourceAmbientAndSkyFactor.y,
				source.sourceAmbientAndSkyFactor.z};

			if (any_of(
					begin(nonnegative),
					end(nonnegative),
					[](float value)
					{
						return !std::isfinite(value) || value < 0.f || value > 64.f;
					}) ||
				!std::isfinite(source.sourceAmbientAndSkyFactor.w) || source.sourceAmbientAndSkyFactor.w < 0.f ||
				source.sourceAmbientAndSkyFactor.w > 4.f)
			{
				return failOverride("invalid source indirect sky or ambient factor");
			}
		}

		if (replacement.materialName.empty() ||
			find(overriddenNames.begin(), overriddenNames.end(), replacement.materialName) != overriddenNames.end())
		{
			return failOverride("empty or duplicate material name");
		}

		if (replacement.surface.hasStaticShadow)
		{
			const auto& transfer = replacement.surface.staticShadowTransfer;
			const auto root = loadDesc.assetRoot.lexically_normal();
			const auto& path = replacement.staticShadowPath;
			const auto relative = path.lexically_normal().lexically_relative(root);

			if (!replacement.surface.hasBakedLighting || replacement.surface.staticShadowChannel < 1u ||
				replacement.surface.staticShadowChannel > 15u || !root.is_absolute() || !path.is_absolute() ||
				relative.empty() || relative.is_absolute() ||
				any_of(
					relative.begin(),
					relative.end(),
					[](const filesystem::path& part)
					{
						return part == "..";
					}) ||
				!std::isfinite(transfer.x) || !std::isfinite(transfer.y) || !std::isfinite(transfer.z) ||
				transfer.y < 1.f || transfer.z <= 0.f || transfer.z > 128.f)
			{
				return failOverride("invalid source static shadow inputs");
			}
		}

		if (replacement.surface.sourceFoliageWind)
		{
			const auto& surface = replacement.surface;
			const bool nativeMap = surface.family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
								   surface.sourceCharacter.program >= 1100u && surface.sourceCharacter.program <= 1166u;

			if (!nativeMap && surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED)
			{
				return failOverride("unsupported wind family");
			}

			const auto finite = [](const float4_t& v)
			{
				return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w) &&
					   std::abs(v.x) <= 1e8f && std::abs(v.y) <= 1e8f && std::abs(v.z) <= 1e8f && std::abs(v.w) <= 1e8f;
			};
			const auto& b = surface.sourceFoliageWindLocalBounds;
			const auto& w = surface.sourceFoliageWindDirectionSpeed;

			if ((surface.sourceFoliageWindProgram == 1u && !nativeMap &&
				 surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED) ||
				!finite(b) || !finite(w) || !finite(surface.sourceFoliageWindLocalCenter) ||
				!finite(surface.sourceFoliageWindActorPosition) || !finite(surface.sourceFoliageWindPlayerPosition) ||
				surface.sourceFoliageWindLocalCenter.w != 1.f || surface.sourceFoliageWindActorPosition.w != 0.f ||
				b.x < 0.f || b.y < 0.f || b.z < 0.f || b.w <= 0.f || b.x > 1e5f || b.y > 1e5f || b.z > 1e5f ||
				b.w > 1e5f || w.w < 0.f || (w.x == 0.f && w.y == 0.f && w.z == 0.f) ||
				!surface.Has_ValidSourceFoliageWindProgramInputs() ||
				any_of(
					begin(surface.sourceFoliageWindScalars),
					end(surface.sourceFoliageWindScalars),
					[&](const float4_t& v)
					{
						return !finite(v);
					}))
			{
				return failOverride("invalid source foliage wind inputs");
			}
		}

		if (replacement.surface.family == MODEL_SURFACE_FAMILY::SOURCE_LANDSCAPE_OPAQUE)
		{
			const auto& surface = replacement.surface;
			const auto& source = surface.sourceLandscape;

			if (!source.Has_ValidInputs() || surface.hasEnvironmentCube || surface.hasSourceIndirect ||
				surface.hasEmissive ||
				(surface.renderMode != MODEL_SURFACE_RENDER_MODE::INHERIT &&
				 surface.renderMode != MODEL_SURFACE_RENDER_MODE::DEFERRED))
			{
				return failOverride("invalid source landscape parameters");
			}

			const auto root = loadDesc.assetRoot.lexically_normal();
			const auto validPath = [&](bool required, const filesystem::path& path)
			{
				if (!required)
				{
					return path.empty();
				}

				const auto relative = path.lexically_normal().lexically_relative(root);

				return root.is_absolute() && path.is_absolute() && path.extension() == L".dds" && !relative.empty() &&
					   !relative.is_absolute() &&
					   none_of(
						   relative.begin(),
						   relative.end(),
						   [](const filesystem::path& part)
						   {
							   return part == "..";
						   });
			};
			const auto& textures = replacement.sourceLandscapeTextures;

			for (uint32_t i = 0u; i < SOURCE_LANDSCAPE_LAYER_COUNT; ++i)
			{
				if (!validPath((source.layerMask & (1u << i)) != 0u, textures.diffuse[i]) ||
					!validPath((source.normalMask & (1u << i)) != 0u, textures.normal[i]))
				{
					return failOverride("source landscape layer texture mismatch or escape");
				}
			}

			for (uint32_t i = 0u; i < SOURCE_LANDSCAPE_WEIGHTMAP_COUNT; ++i)
			{
				if (!validPath(i < source.weightmapCount, textures.weightmaps[i]))
				{
					return failOverride("source landscape weight texture mismatch or escape");
				}
			}

			if (!validPath(true, textures.heightmap))
			{
				return failOverride("source landscape height texture missing or escape");
			}

			if (!validPath(surface.hasBakedLighting, replacement.bakedAveragePath) ||
				!validPath(surface.hasBakedLighting, replacement.bakedDirectionalPath) ||
				!validPath(surface.hasStaticShadow, replacement.staticShadowPath))
			{
				return failOverride("source landscape lighting texture mismatch or escape");
			}

			size_t matches = 0u;

			for (size_t materialIndex = 0u; materialIndex < stagedMaterials.size(); ++materialIndex)
			{
				auto& material = stagedMaterials[materialIndex];

				if (material.name != replacement.materialName)
				{
					continue;
				}

				if (any_of(
						meshes.begin(),
						meshes.end(),
						[&](const auto& mesh)
						{
							return mesh.materialIndex == materialIndex && mesh.vertexKind != MODEL_VERTEX_KIND::STATIC;
						}))
				{
					return failOverride("source landscape requires a static painted grid");
				}

				material.surface = surface;
				material.sourceLandscapeTextures = textures;
				// 지형 라이트맵 좌표는 페인팅에 사용한 격자의 UV0에서 가져온다.
				// 기존 배치의 scale과 bias에 원본 라이트맵의 패딩과 아틀라스 내 위치가 이미 반영되어 있다.
				material.bakedAveragePath = replacement.bakedAveragePath;
				material.bakedDirectionalPath = replacement.bakedDirectionalPath;
				material.staticShadowPath = replacement.staticShadowPath;
				++matches;
			}

			if (matches != 1u)
			{
				return failOverride("source landscape material name is absent or ambiguous");
			}

			overriddenNames.push_back(replacement.materialName);
			continue;
		}

		if (replacement.surface.family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
		{
			const auto& source = replacement.surface.sourceCharacter;
			const uint32_t mask = source.baseTextureMask | source.lightTextureMask;

			// 판단 1. 이 native program은 두 원본 pass 모두 상수만 사용한다.
			const bool textureless =
				source.program == 64u || source.program == 65u || source.program == 1510u || source.program == 1512u;

			if (!Is_SourceCharacterProgramSupported(source.program) || (mask == 0u && !textureless) ||
				(textureless && mask != 0u) || source.requiredExtraUVMask > 3u ||
				(mask >> SOURCE_CHARACTER_TEXTURE_COUNT) != 0u ||
				(replacement.surface.hasBakedLighting &&
				 !(source.program == 209u || source.program == 210u ||
				   (source.program >= 214u && source.program <= 234u) || source.program == 237u ||
				   (source.program >= 1100u && source.program <= 1166u) ||
				   (source.program >= 1400u && source.program <= 1413u) ||
				   (source.program >= 80u && source.program <= 83u) ||
				   (source.program >= 40u && source.program <= 63u && source.program != 47u && source.program != 53u &&
					source.program != 55u))) ||
				replacement.surface.hasEnvironmentCube)
			{
				return failOverride("invalid source character program or texture mask");
			}

			for (const auto* constants : {&source.baseConstants, &source.lightConstants})
			{
				for (const auto& value : *constants)
				{
					for (const float scalar : {value.x, value.y, value.z, value.w})
					{
						if (!std::isfinite(scalar) || std::abs(scalar) > 1000000.f)
						{
							return failOverride("invalid source character parameter");
						}
					}
				}
			}

			const auto root = loadDesc.assetRoot.lexically_normal();

			if (!root.is_absolute())
			{
				return failOverride("source character root is not absolute");
			}

			for (uint32_t index = 0u; index < SOURCE_CHARACTER_TEXTURE_COUNT; ++index)
			{
				const auto& path = replacement.sourceCharacterTextures[index].path;

				if ((mask & (1u << index)) == 0u)
				{
					if (!path.empty())
					{
						return failOverride("unused source character texture");
					}

					continue;
				}

				const auto relative = path.lexically_normal().lexically_relative(root);

				if (!path.is_absolute() || relative.empty() || relative.is_absolute() ||
					any_of(
						relative.begin(),
						relative.end(),
						[](const filesystem::path& part)
						{
							return part == "..";
						}))
				{
					return failOverride("source character texture escapes the resource root");
				}
			}

			if (replacement.surface.hasBakedLighting)
			{
				for (const auto& path : {replacement.bakedAveragePath, replacement.bakedDirectionalPath})
				{
					const auto relative = path.lexically_normal().lexically_relative(root);

					if (!path.is_absolute() || relative.empty() || relative.is_absolute() ||
						any_of(
							relative.begin(),
							relative.end(),
							[](const filesystem::path& part)
							{
								return part == "..";
							}))
					{
						return failOverride("source map monster lighting texture escapes the resource root");
					}
				}
			}

			size_t matches = 0u;

			for (auto& material : stagedMaterials)
			{
				if (material.name != replacement.materialName)
				{
					continue;
				}

				const size_t materialIndex = static_cast<size_t>(&material - stagedMaterials.data());

				if (any_of(
						meshes.begin(),
						meshes.end(),
						[&](const auto& mesh)
						{
							return mesh.materialIndex == materialIndex &&
								   (((source.requiredExtraUVMask & 1u) != 0u && !mesh.hasTexcoord1) ||
									((source.requiredExtraUVMask & 2u) != 0u && !mesh.hasTexcoord2));
						}))
				{
					return failOverride("source material requires preserved extra UV channels");
				}

				if ((source.program == 5u || NativeHairUsesExtraUV(source) || source.program == 18u ||
					 source.program == 19u) &&
					any_of(
						meshes.begin(),
						meshes.end(),
						[&](const auto& mesh)
						{
							return mesh.materialIndex == materialIndex &&
								   (!mesh.hasTexcoord1 || (source.program == 5u && !mesh.hasTexcoord2));
						}))
				{
					return failOverride("source character requires native extra UV channels");
				}

				if (replacement.surface.hasBakedLighting &&
					any_of(
						meshes.begin(),
						meshes.end(),
						[&](const auto& mesh)
						{
							return mesh.materialIndex == materialIndex &&
								   (!mesh.hasTexcoord1 || mesh.vertexKind != MODEL_VERTEX_KIND::STATIC);
						}))
				{
					return failOverride("source map lightmap requires native static UV1");
				}

				// 판단 2. 여러 부품의 슬롯에 같은 MIC가 반복될 수 있어 정확히 같은 원본 이름은 모두 교체한다.
				material.surface = replacement.surface;
				material.sourceCharacterTextures = replacement.sourceCharacterTextures;
				material.bakedAveragePath = replacement.bakedAveragePath;
				material.bakedDirectionalPath = replacement.bakedDirectionalPath;
				material.staticShadowPath = replacement.staticShadowPath;
				++matches;
			}

			if (matches == 0u)
			{
				return failOverride("source character material name is absent");
			}

			overriddenNames.push_back(replacement.materialName);
			continue;
		}

		size_t matches = 0u;

		for (auto match = stagedMaterials.begin(); match != stagedMaterials.end(); ++match)
		{
			if (match->name != replacement.materialName)
			{
				continue;
			}

			++matches;

			const auto& surface = replacement.surface;
			const bool sourceSpecial = surface.family >= MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE &&
									   surface.family <= MODEL_SURFACE_FAMILY::SOURCE_WET_OPAQUE;

			if (replacement.hasDiffuseAddressU)
			{
				if (surface.family != MODEL_SURFACE_FAMILY::LEGACY || match->diffusePath.empty())
				{
					return failOverride("diffuse sampler requires an existing legacy diffuse input");
				}

				match->diffuseMirrorU = replacement.diffuseMirrorU;
				continue;
			}

			if (surface.family != MODEL_SURFACE_FAMILY::SPECULAR_TEXTURE_REFLECTION &&
				surface.family != MODEL_SURFACE_FAMILY::DIFFUSE_SPECULAR_REFLECTION &&
				surface.family != MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::PBR_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_SPECULAR_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial)
			{
				return failOverride("unsupported surface family");
			}

			const f32_t scalars[] = {
				surface.diffuseBrightness,
				surface.family == MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED ? std::abs(surface.normalIntensity)
																				: surface.normalIntensity,
				surface.specularIntensity,
				surface.specularPower,
				surface.reflectionIntensity,
				surface.reflectionContrast,
				surface.reflectionTiling,
				surface.diffuseSaturation,
				surface.diffuseColor.x,
				surface.diffuseColor.y,
				surface.diffuseColor.z,
				surface.diffuseColor.w,
				surface.specularColor.x,
				surface.specularColor.y,
				surface.specularColor.z,
				surface.specularColor.w,
				surface.reflectionColor.x,
				surface.reflectionColor.y,
				surface.reflectionColor.z,
				surface.reflectionColor.w};

			if (any_of(
					begin(scalars),
					end(scalars),
					[](f32_t value)
					{
						return !std::isfinite(value) || value < 0.f;
					}) ||
				(surface.specularPower < 1.f && surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
				 surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
				 surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
				 surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial) ||
				surface.reflectionTiling <= 0.f)
			{
				return failOverride("invalid surface value");
			}

			const auto root = loadDesc.assetRoot.lexically_normal();
			const auto reflection = replacement.reflectionPath.lexically_normal();
			const auto relative = reflection.lexically_relative(root);

			if (surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial &&
				(!root.is_absolute() || !reflection.is_absolute() || relative.empty() || relative.is_absolute() ||
				 any_of(
					 relative.begin(),
					 relative.end(),
					 [](const filesystem::path& part)
					 {
						 return part == "..";
					 })))
			{
				return failOverride("reflection escapes the resource root");
			}

			if (surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
				surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial &&
				surface.family != MODEL_SURFACE_FAMILY::PBR_OPAQUE &&
				surface.family != MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE &&
				(match->diffusePath.empty() || match->normalPath.empty() ||
				 (surface.family == MODEL_SURFACE_FAMILY::SPECULAR_TEXTURE_REFLECTION && match->specularPath.empty())))
			{
				return failOverride("required material input is absent");
			}

			if (surface.family == MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE ||
				surface.family == MODEL_SURFACE_FAMILY::PBR_OPAQUE)
			{
				const f32_t pbr[] = {
					surface.uvTiling.x,
					surface.uvTiling.y,
					surface.detailNormalIntensity,
					surface.detailNormalTiling,
					surface.metallicIntensity,
					surface.metallicPower,
					surface.roughnessIntensity,
					surface.roughnessPower,
					surface.aoIntensity,
					surface.aoPower,
					surface.specularPBRIntensity,
					surface.nonmetallicBrightness,
					surface.metallicBrightness,
					surface.minimumRoughness,
					surface.vertexAlpha};

				if (any_of(
						begin(pbr),
						end(pbr),
						[](f32_t v)
						{
							return !std::isfinite(v) || v < 0.f;
						}) ||
					surface.uvTiling.x <= 0.f || surface.uvTiling.y <= 0.f || surface.detailNormalTiling <= 0.f ||
					surface.minimumRoughness <= 0.f || surface.minimumRoughness > 1.f || surface.vertexAlpha > 1.f ||
					!std::isfinite(surface.reflectionOriginOffset.x) ||
					!std::isfinite(surface.reflectionOriginOffset.y))
				{
					return failOverride("invalid PBR value");
				}

				const filesystem::path inputs[] = {
					replacement.surfaceDiffusePath,
					replacement.surfaceNormalPath,
					replacement.detailNormalPath,
					replacement.surfaceORMPath};

				for (const auto& path : inputs)
				{
					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("PBR texture escapes the resource root");
					}
				}

				match->surfaceDiffusePath = replacement.surfaceDiffusePath;
				match->surfaceNormalPath = replacement.surfaceNormalPath;
				match->detailNormalPath = replacement.detailNormalPath;
				match->surfaceORMPath = replacement.surfaceORMPath;
			}

			if (surface.family == MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED ||
				surface.family == MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED)
			{
				const uint32_t flags = surface.sourceFoliageFlags;
				const auto& transmission = surface.sourceFoliageTransmission;
				const float values[] = {transmission.x, transmission.y, transmission.z, transmission.w};

				if ((flags & ~127u) != 0u || ((flags & 8u) && !(flags & 4u)) || ((flags & 64u) && !(flags & 32u)) ||
					surface.hasEnvironmentCube || surface.hasEmissive != ((flags & 32u) != 0u) ||
					(surface.family == MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && (flags & (1u | 8u))) ||
					any_of(
						begin(values),
						end(values),
						[](float v)
						{
							return !std::isfinite(v) || v < 0.f;
						}))
				{
					return failOverride("invalid source foliage branch or parameter");
				}

				const pair<const filesystem::path*, filesystem::path*> inputs[] = {
					{&replacement.surfaceDiffusePath, &match->surfaceDiffusePath},
					{&replacement.surfaceNormalPath, &match->surfaceNormalPath},
					{&replacement.surfaceSpecularPath, &match->surfaceSpecularPath},
					{&replacement.sourceFoliageMaskPath, &match->sourceFoliageMaskPath}};
				const bool required[] = {
					true,
					(flags & 1u) != 0u,
					(flags & 8u) != 0u,
					surface.family == MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED};

				for (size_t i = 0; i < size(inputs); ++i)
				{
					const auto& path = *inputs[i].first;

					if (path.empty())
					{
						if (required[i])
						{
							return failOverride("source foliage selected input missing");
						}

						continue;
					}

					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!root.is_absolute() || !path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("source foliage texture escapes the resource root");
					}

					*inputs[i].second = path;
				}
			}

			if (sourceSpecial)
			{
				const auto& special = surface.sourceSpecial;
				const bool ice = surface.family == MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE;
				const bool blend = surface.family == MODEL_SURFACE_FAMILY::SOURCE_VERTEXBLEND_OPAQUE;

				if ((special.flags & ~3u) || (!ice && !blend && special.flags) || surface.hasEnvironmentCube ||
					surface.hasEmissive)
				{
					return failOverride("invalid source special branch");
				}

				for (const auto& value :
					 {special.iceCoreColor,
					  special.iceOuterColor,
					  special.iceBlend,
					  special.wetParameters,
					  surface.sourceBgRimlight})
				{
					for (float v : {value.x, value.y, value.z, value.w})
					{
						if (!std::isfinite(v) || v < 0.f)
						{
							return failOverride("invalid source special vector");
						}
					}
				}

				for (const auto* layers : {&special.blendDiffuse, &special.blendSpecular, &special.blendLayers})
				{
					for (const auto& value : *layers)
					{
						for (float v : {value.x, value.y, value.z, value.w})
						{
							if (!std::isfinite(v) || v < 0.f)
							{
								return failOverride("invalid source blend layer");
							}
						}
					}
				}

				for (float v :
					 {special.normalTiling,
					  special.wetSpecularPower,
					  special.blendSharpness,
					  surface.detailNormalIntensity,
					  surface.detailNormalTiling,
					  surface.uvTiling.x,
					  surface.uvTiling.y})
				{
					if (!std::isfinite(v) || v < 0.f)
					{
						return failOverride("invalid source special scalar");
					}
				}

				if (!std::isfinite(special.iceBumpOffset) || special.normalTiling <= 0.f || surface.uvTiling.x <= 0.f ||
					surface.uvTiling.y <= 0.f || surface.detailNormalTiling <= 0.f)
				{
					return failOverride("invalid source special UV or parallax");
				}

				if (blend)
				{
					for (size_t i = 0; i < 4; ++i)
					{
						if ((i < 2 || (special.flags & (1u << (i - 2)))) &&
							(special.blendLayers[i].x <= 0.f || special.blendLayers[i].y <= 0.f))
						{
							return failOverride("invalid source blend UV");
						}
					}
				}

				const pair<const filesystem::path*, filesystem::path*> inputs[] = {
					{&replacement.surfaceDiffusePath, &match->surfaceDiffusePath},
					{&replacement.surfaceNormalPath, &match->surfaceNormalPath},
					{&replacement.surfaceSpecularPath, &match->surfaceSpecularPath},
					{&replacement.reflectionPath, &match->reflectionPath},
					{&replacement.detailNormalPath, &match->detailNormalPath},
					{&replacement.overlayDiffusePath, &match->overlayDiffusePath},
					{&replacement.overlayNormalPath, &match->overlayNormalPath},
					{&replacement.sourceSpecialMaskPath, &match->sourceSpecialMaskPath},
					{&replacement.sourceBlendDiffuseGPath, &match->sourceBlendDiffuseGPath},
					{&replacement.sourceBlendNormalGPath, &match->sourceBlendNormalGPath},
					{&replacement.sourceBlendDiffuseBPath, &match->sourceBlendDiffuseBPath},
					{&replacement.sourceBlendNormalBPath, &match->sourceBlendNormalBPath}};
				const bool required[] = {
					true,
					true,
					!blend && (!ice || (special.flags & 2u)),
					!blend,
					blend || (ice && (special.flags & 1u)),
					blend,
					blend,
					ice,
					blend && (special.flags & 1u),
					blend && (special.flags & 1u),
					blend && (special.flags & 2u),
					blend && (special.flags & 2u)};

				for (size_t i = 0; i < size(inputs); ++i)
				{
					const auto& path = *inputs[i].first;

					if (path.empty())
					{
						if (required[i])
						{
							return failOverride("source special input missing");
						}

						continue;
					}

					if (!required[i])
					{
						return failOverride("source special inactive input supplied");
					}

					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!root.is_absolute() || !path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("source special texture escapes the resource root");
					}

					*inputs[i].second = path;
				}
			}

			if (surface.family == MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED)
			{
				const uint32_t flags = surface.sourceBgFlags;
				const float viewValues[] = {
					surface.sourceBgSubspecular.x,
					surface.sourceBgSubspecular.y,
					surface.sourceBgRimlight.x,
					surface.sourceBgRimlight.y,
					surface.sourceBgRimlight.z,
					surface.sourceBgRimlight.w,
					surface.sourceBgSpecularSaturation};

				if (any_of(
						begin(viewValues),
						end(viewValues),
						[](float v)
						{
							return !std::isfinite(v) || v < 0.f;
						}) ||
					!std::isfinite(surface.sourceBgPanning.x) || !std::isfinite(surface.sourceBgPanning.y))
				{
					return failOverride("invalid source BG view lighting or panning");
				}

				const float values[] = {
					surface.sourceBgBump.x,
					surface.sourceBgBump.y,
					surface.sourceBgBump.z,
					surface.sourceBgUV.x,
					surface.sourceBgUV.y,
					surface.sourceBgUV.z,
					surface.sourceBgUV.w,
					surface.uvTiling.x,
					surface.uvTiling.y,
					surface.reflectionOriginOffset.x,
					surface.reflectionOriginOffset.y};

				if ((flags & ~65535u) != 0u ||
					((flags & 8u) != 0u && (flags & 4u) == 0u && surface.sourceBgSubspecular.x <= 0.f) ||
					((flags & 32u) != 0u && (flags & 16u) == 0u) || surface.sourceBgFlicker > 2u ||
					surface.hasEnvironmentCube ||
					any_of(
						begin(values),
						end(values),
						[](float v)
						{
							return !std::isfinite(v);
						}) ||
					std::abs(
						surface.sourceBgUV.x * surface.sourceBgUV.x + surface.sourceBgUV.y * surface.sourceBgUV.y -
						1.f) > 0.0001f)
				{
					return failOverride("invalid source BG branch or parameter");
				}

				const pair<const filesystem::path*, filesystem::path*> inputs[] = {
					{&replacement.surfaceDiffusePath, &match->surfaceDiffusePath},
					{&replacement.surfaceNormalPath, &match->surfaceNormalPath},
					{&replacement.surfaceSpecularPath, &match->surfaceSpecularPath},
					{&replacement.reflectionPath, &match->reflectionPath}};
				const bool required[] = {true, (flags & 1u) != 0u, (flags & 8u) != 0u, (flags & 16u) != 0u};

				for (size_t i = 0; i < size(inputs); ++i)
				{
					const auto& path = *inputs[i].first;

					if (path.empty())
					{
						if (required[i])
						{
							return failOverride("source BG selected input missing");
						}

						continue;
					}

					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!root.is_absolute() || !path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("source BG texture escapes the resource root");
					}

					*inputs[i].second = path;
				}

				if ((flags & 32768u) != 0u)
				{
					const auto& path = replacement.detailNormalPath;
					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}) ||
						!std::isfinite(surface.detailNormalIntensity) || !std::isfinite(surface.detailNormalTiling))
					{
						return failOverride("invalid source detail normal");
					}

					match->detailNormalPath = path;
				}

				// 판단 3. 원본 diffuse와 함께 sampler identity도 유지하며 명시적 mirror 설정도 포함한다.
				match->diffuseMirrorU = replacement.diffuseMirrorU;
			}

			if (surface.family == MODEL_SURFACE_FAMILY::SOURCE_SPECULAR_OPAQUE)
			{
				if (!std::isfinite(surface.uvTiling.x) || !std::isfinite(surface.uvTiling.y) ||
					surface.uvTiling.x <= 0.f || surface.uvTiling.y <= 0.f ||
					!std::isfinite(surface.reflectionOriginOffset.x) ||
					!std::isfinite(surface.reflectionOriginOffset.y) || surface.hasEnvironmentCube)
				{
					return failOverride("invalid source specular UV or unsupported environment");
				}

				const pair<const filesystem::path*, filesystem::path*> inputs[] = {
					{&replacement.surfaceDiffusePath, &match->surfaceDiffusePath},
					{&replacement.surfaceNormalPath, &match->surfaceNormalPath},
					{&replacement.surfaceSpecularPath, &match->surfaceSpecularPath}};

				for (const auto& input : inputs)
				{
					const auto& path = *input.first;
					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("source specular texture escapes the resource root");
					}

					*input.second = path;
				}
			}

			if (surface.family == MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE)
			{
				const uint32_t materialIndex = static_cast<uint32_t>(distance(stagedMaterials.begin(), match));

				if (any_of(
						meshes.begin(),
						meshes.end(),
						[&](const auto& mesh)
						{
							return mesh.materialIndex == materialIndex &&
								   (mesh.vertexKind != MODEL_VERTEX_KIND::STATIC || !mesh.hasTangentHandedness);
						}))
				{
					return failOverride("source overlay requires preserved static geometry and tangent handedness");
				}

				const float values[] = {
					surface.overlayColor.x,
					surface.overlayColor.y,
					surface.overlayColor.z,
					surface.overlayColor.w,
					surface.overlayTiling,
					surface.overlayNormalIntensity,
					surface.overlaySharpness,
					surface.overlayBrightness,
					surface.overlaySaturation,
					surface.overlaySpecularIntensity,
					surface.uvTiling.x,
					surface.uvTiling.y,
					surface.detailNormalIntensity,
					surface.detailNormalTiling,
					surface.sourceBgSubspecular.x,
					surface.sourceBgSubspecular.y,
					surface.sourceBgSpecularSaturation};

				if (any_of(
						begin(values),
						end(values),
						[](float v)
						{
							return !std::isfinite(v) || v < 0.f;
						}) ||
					surface.sourceOverlayFlags > 2047u || surface.overlayTiling <= 0.f || surface.uvTiling.x <= 0.f ||
					surface.uvTiling.y <= 0.f || surface.hasEnvironmentCube || !replacement.reflectionPath.empty())
				{
					return failOverride("invalid source overlay surface");
				}

				const float signedValues[] = {
					surface.sourceOverlayDirection.x,
					surface.sourceOverlayDirection.y,
					surface.sourceOverlayDirection.z,
					surface.sourceOverlayDirection.w,
					surface.sourceBgUV.x,
					surface.sourceBgUV.y,
					surface.sourceBgUV.z,
					surface.sourceBgUV.w,
					surface.sourceBgBump.x,
					surface.sourceBgBump.y,
					surface.sourceBgBump.z,
					surface.sourceBgBump.w};

				if (any_of(
						begin(signedValues),
						end(signedValues),
						[](float v)
						{
							return !std::isfinite(v);
						}) ||
					(((surface.sourceOverlayFlags & 32u) != 0u) != !replacement.detailNormalPath.empty()))
				{
					return failOverride("invalid source overlay direction, UV or detail branch");
				}

				if (surface.hasEmissive && (surface.emissiveFlickerMinimum != 0.f ||
											surface.emissiveFlickerSpeed != 0.f || surface.emissivePhaseOffset != 0.f))
				{
					return failOverride("unsupported source overlay emissive flicker");
				}

				if (surface.overlaySeparateSpecular)
				{
					const auto path = replacement.surfaceSpecularPath.lexically_normal();
					const auto rel = path.lexically_relative(root);

					if (!root.is_absolute() || !path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("source overlay specular escapes the resource root");
					}

					match->surfaceSpecularPath = path;
				}

				const pair<const filesystem::path*, filesystem::path*> inputs[] = {
					{&replacement.surfaceDiffusePath, &match->surfaceDiffusePath},
					{&replacement.surfaceNormalPath, &match->surfaceNormalPath},
					{&replacement.overlayDiffusePath, &match->overlayDiffusePath},
					{&replacement.overlayNormalPath, &match->overlayNormalPath},
					{&replacement.detailNormalPath, &match->detailNormalPath}};

				for (const auto& input : inputs)
				{
					const auto& path = *input.first;

					if (path.empty() &&
						((input.first == &replacement.surfaceNormalPath && (surface.sourceOverlayFlags & 1u) == 0u) ||
						 (input.first == &replacement.overlayNormalPath && (surface.sourceOverlayFlags & 2u) == 0u) ||
						 (input.first == &replacement.detailNormalPath && (surface.sourceOverlayFlags & 32u) == 0u)))
					{
						continue;
					}

					const auto rel = path.lexically_normal().lexically_relative(root);

					if (!root.is_absolute() || !path.is_absolute() || rel.empty() || rel.is_absolute() ||
						any_of(
							rel.begin(),
							rel.end(),
							[](const filesystem::path& p)
							{
								return p == "..";
							}))
					{
						return failOverride("source overlay texture escapes the resource root");
					}

					*input.second = path;
				}
			}

			if (surface.hasBakedLighting)
			{
				const uint32_t materialIndex = static_cast<uint32_t>(distance(stagedMaterials.begin(), match));

				if (any_of(
						meshes.begin(),
						meshes.end(),
						[&](const auto& mesh)
						{
							return mesh.materialIndex == materialIndex &&
								   (!mesh.hasTexcoord1 || mesh.vertexKind != MODEL_VERTEX_KIND::STATIC);
						}))
				{
					return failOverride("baked lighting requires preserved static TEXCOORD1");
				}
			}

			const float environmentValues[] = {
				surface.environmentColor.x,
				surface.environmentColor.y,
				surface.environmentColor.z,
				surface.environmentColor.w,
				surface.environmentRotation.x,
				surface.environmentRotation.y};

			if (surface.hasEnvironmentCube &&
				(any_of(
					 begin(environmentValues),
					 end(environmentValues),
					 [](float v)
					 {
						 return !std::isfinite(v);
					 }) ||
				 surface.environmentColor.x < 0.f || surface.environmentColor.y < 0.f ||
				 surface.environmentColor.z < 0.f ||
				 std::abs(
					 surface.environmentRotation.x * surface.environmentRotation.x +
					 surface.environmentRotation.y * surface.environmentRotation.y - 1.f) > 0.0001f))
			{
				return failOverride("invalid environment color or rotation");
			}

			const pair<const filesystem::path*, filesystem::path*> lightingPaths[] = {
				{&replacement.bakedAveragePath, &match->bakedAveragePath},
				{&replacement.bakedDirectionalPath, &match->bakedDirectionalPath},
				{&replacement.staticShadowPath, &match->staticShadowPath},
				{&replacement.environmentCubePath, &match->environmentCubePath},
				{&replacement.environmentBRDFPath, &match->environmentBRDFPath},
				{&replacement.sourceIndirectCubePath, &match->sourceIndirectCubePath},
				{&replacement.sourceIndirectBRDFPath, &match->sourceIndirectBRDFPath}};

			if ((surface.hasBakedLighting &&
				 (replacement.bakedAveragePath.empty() || replacement.bakedDirectionalPath.empty())) ||
				(surface.hasEnvironmentCube &&
				 (replacement.environmentCubePath.empty() || replacement.environmentBRDFPath.empty())))
			{
				return failOverride("missing lighting texture");
			}

			for (const auto& path : lightingPaths)
			{
				if (path.first->empty())
				{
					continue;
				}

				const auto relative = path.first->lexically_normal().lexically_relative(root);

				if (!path.first->is_absolute() || relative.empty() || relative.is_absolute() ||
					any_of(
						relative.begin(),
						relative.end(),
						[](const filesystem::path& p)
						{
							return p == "..";
						}))
				{
					return failOverride("lighting texture escapes the resource root");
				}

				*path.second = *path.first;
			}

			if (surface.hasEmissive)
			{
				const f32_t emissionValues[] = {
					surface.emissiveColor.x,
					surface.emissiveColor.y,
					surface.emissiveColor.z,
					surface.emissiveColor.w,
					surface.emissiveIntensity,
					surface.emissiveUVTiling.x,
					surface.emissiveUVTiling.y,
					surface.emissiveFlickerMinimum,
					surface.emissiveFlickerSpeed};

				// 판단 3-1. 발광 덮어쓰기를 지원하는 재질인지 먼저 확인한다.
				// 강도 계열의 음수·비유한 값, 양수가 아닌 UV 반복, 해당 재질 범위 밖의 깜박임이나 비유한 위상이 있으면 경로 해석 전에 거절한다.
				if ((surface.family != MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE &&
					 surface.family != MODEL_SURFACE_FAMILY::PBR_OPAQUE &&
					 surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
					 surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
					 surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
					 surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial) ||
					any_of(
						begin(emissionValues),
						end(emissionValues),
						[](f32_t value)
						{
							return !std::isfinite(value) || value < 0.f;
						}) ||
					surface.emissiveUVTiling.x <= 0.f || surface.emissiveUVTiling.y <= 0.f ||
					(surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
					 surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
					 surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED &&
					 surface.emissiveFlickerMinimum > 1.f) ||
					!std::isfinite(surface.emissivePhaseOffset))
				{
					return failOverride("invalid PBR emissive value");
				}

				const auto emissive = replacement.surfaceEmissivePath.lexically_normal();
				const auto emissiveRelative = emissive.lexically_relative(root);

				if (!emissive.is_absolute() || emissiveRelative.empty() || emissiveRelative.is_absolute() ||
					any_of(
						emissiveRelative.begin(),
						emissiveRelative.end(),
						[](const filesystem::path& part)
						{
							return part == "..";
						}))
				{
					return failOverride("emissive texture escapes the resource root");
				}

				match->surfaceEmissivePath = emissive;
			}

			match->surface = surface;
			match->reflectionPath = reflection;
		}

		if (matches == 0u)
		{
			return failOverride("material name is absent");
		}

		overriddenNames.push_back(replacement.materialName);
	}

	output = std::move(stagedMaterials);

	return S_OK;
}

NS_BEGIN(Engine)
// 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 입력 모델의 재질을 CMaterial 객체로 준비해 메시가 사용하는 재질 인덱스와 같은 순서로 보관한다.
HRESULT CModel::Ready_Materials(const char_t* pModelFilePath)
{
	m_iNumMaterials = m_pAIScene->mNumMaterials;

	for (uint32_t i = 0; i < m_iNumMaterials; i++)
	{
		auto pMaterial = CMaterial::Create(m_pDevice, m_pContext, m_pAIScene->mMaterials[i], pModelFilePath);

		// 판단 1. 메시가 참조하는 재질 슬롯을 원본 순서대로 만들기 때문에 실패한 슬롯을 건너뛸 수 없다. 비어 있는 칸 다음의 재질 인덱스가 앞당겨지지 않도록 준비를 중단한다.
		if (nullptr == pMaterial)
		{
			return E_FAIL;
		}

		m_Materials.push_back(pMaterial);
	}

	return S_OK;
}

// 대표 호출 위치 · Model.cpp의 CModel::Ready_BinaryModel
// 입력 모델의 재질을 CMaterial 객체로 준비해 메시가 사용하는 재질 인덱스와 같은 순서로 보관한다.
HRESULT CModel::Ready_Materials(const MODEL_ASSET_DATA& asset)
{
	// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Model.Load.Materials");
	// 각 slot이 재질·device 전용 texture 준비를 소유한다. 모든 worker가 성공한 뒤 완성된 vector를 공개한다.
	vector<shared_ptr<CMaterial>> staged(asset.materials.size());
	static std::atomic_uint backgroundWorkers{0u};

	// Ready_Materials의 병렬 준비 동안 입력 재질과 출력 슬롯, D3D 장치를 차용한다. 각 작업이 맡은 슬롯에 재질을 만들고 합류 뒤 결과를 소비한다.
	// 사용 위치 · Model.cpp의 MATERIAL_PREPARATION::Work
	struct MATERIAL_PREPARATION final
	{
		// 판단 1. 재질 준비 작업자들이 공유 인덱스에서 다음 재질을 얻고 자기 출력 슬롯을 채운다. 실패 결과가 공유되면 추가 작업을 중단한다.
		// 호출 위치 · Model_Materials.cpp의 CModel::Ready_Materials 및 MATERIAL_PREPARATION::Work가 같은 배치에서 준비할 다음 재질을 처리한다.
		void Run() noexcept
		{
			try
			{
				// 판단 1. 재질 준비 작업자들이 공유 인덱스에서 다음 재질을 얻고 자기 출력 슬롯을 채운다. 실패 결과가 공유되면 추가 작업을 중단한다.
				while (SUCCEEDED(result.load(std::memory_order_relaxed)))
				{
					const size_t index = next.fetch_add(1u, std::memory_order_relaxed);

					if (index >= inputs.size())
					{
						return;
					}

					auto material = CMaterial::Create(device, context, inputs[index]);

					if (!material)
					{
						result.store(E_FAIL, std::memory_order_relaxed);
						return;
					}

					outputs[index] = std::move(material);
				}
			}
			catch (const std::bad_alloc&)
			{
				result.store(E_OUTOFMEMORY, std::memory_order_relaxed);
			}
			catch (...)
			{
				result.store(E_FAIL, std::memory_order_relaxed);
			}
		}
		const vector<MODEL_MATERIAL_DATA>& inputs;
		vector<shared_ptr<CMaterial>>& outputs;
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> context;
		std::atomic_uint& backgroundWorkers;
		std::atomic_size_t next{0u};
		atomic<HRESULT> result{S_OK};

		// 스레드풀 콜백이 전달받은 MATERIAL_PREPARATION을 차용해 작업을 실행한다. 워커의 COM 초기화 상태는 콜백 범위에서 정리한다.
		// 호출 위치 · Model.cpp의 CModel::Ready_Materials가 Windows 스레드풀 작업으로 등록한다. 운영체제 콜백이 MATERIAL_PREPARATION의 작업을 진행한다.
		static void CALLBACK Work(PTP_CALLBACK_INSTANCE, void* parameter, PTP_WORK)
		{
			auto& batch = *static_cast<MATERIAL_PREPARATION*>(parameter);
			const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

			if (SUCCEEDED(apartment) || apartment == RPC_E_CHANGED_MODE)
			{
				try
				{
					// Engine::CProfilerScope workerScope(CGameInstance::Get().Get_Profiler(), "Model.Load.MaterialWorker");
					batch.Run();
				}
				catch (const std::bad_alloc&)
				{
					batch.result.store(E_OUTOFMEMORY, std::memory_order_relaxed);
				}
				catch (...)
				{
					batch.result.store(E_FAIL, std::memory_order_relaxed);
				}
			}

			// 판단 1. 작업 스레드의 COM 초기화가 실패하면 이 작업을 소유한 로더가 같은 큐에서 남은 항목을 처리한다.
			if (SUCCEEDED(apartment))
			{
				CoUninitialize();
			}

			batch.backgroundWorkers.fetch_sub(1u, std::memory_order_relaxed);
		}
	} batch{asset.materials, staged, m_pDevice, m_pContext, backgroundWorkers};

	// 작은 정적 맵 재질은 순차 처리한다. 동시 모델 로드를 통틀어 Windows thread pool의 추가 worker를 최대 3개 사용한다.
	const unsigned processors = static_cast<unsigned>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
	const unsigned limit = processors > 2u ? (std::min)(3u, processors - 2u) : 0u;
	PTP_WORK work = asset.hasSkeleton && asset.materials.size() >= 3u && limit != 0u &&
							0u == (m_pDevice->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
						? CreateThreadpoolWork(&MATERIAL_PREPARATION::Work, &batch, nullptr)
						: nullptr;

	// 판단 2. Ready_Materials가 제출한 스레드풀 작업의 핸들을 맡는다. 함수가 빠져나가기 전에 콜백을 기다리고 닫아 지역 입력·출력 참조의 수명을 보장한다.
	// 사용 위치 · Model_Materials.cpp의 CModel::Ready_Materials.
	struct WORK_JOIN final
	{
		PTP_WORK work;
		// 지역 재질 준비 상태가 사라지기 전에 스레드풀 콜백을 기다리고 work 핸들을 닫는다.
		// 호출 위치 · Model.cpp의 CModel::Ready_Materials에서 생성한 지역 WORK_JOIN의 범위를 벗어나면 소멸자가 호출된다.
		~WORK_JOIN()
		{
			// 판단 1. 작업 핸들이 있을 때만 완료를 기다리고 닫는다. 함수가 예외로 끝나는 경우에도 재질 준비 콜백이 해제된 입력을 보지 않도록 한다.
			if (!work)
			{
				return;
			}

			WaitForThreadpoolWorkCallbacks(work, FALSE);
			CloseThreadpoolWork(work);
		}
	} join{work};

	if (work)
	{
		for (size_t index = 1u; index < asset.materials.size(); ++index)
		{
			unsigned active = backgroundWorkers.load(std::memory_order_relaxed);

			while (active < limit &&
				   !backgroundWorkers.compare_exchange_weak(active, active + 1u, std::memory_order_relaxed))
			{
			}

			if (active >= limit)
			{
				break;
			}

			SubmitThreadpoolWork(work);
		}
	}

	batch.Run();

	if (work)
	{
		// Engine::CProfilerScope waitScope(CGameInstance::Get().Get_Profiler(), "Model.Load.MaterialJoin");
		WaitForThreadpoolWorkCallbacks(work, FALSE);
		CloseThreadpoolWork(work);
		join.work = nullptr;
	}

	const HRESULT result = batch.result.load(std::memory_order_relaxed);

	if (FAILED(result))
	{
		return result;
	}

	if (std::any_of(
			staged.begin(),
			staged.end(),
			[](const auto& material)
			{
				return !material;
			}))
	{
		return E_FAIL;
	}

	m_iNumMaterials = static_cast<uint32_t>(staged.size());
	m_Materials = std::move(staged);

	return S_OK;
}

// 대표 호출 위치 · Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Clone_ModelCueResources
// 기존 모델 기하를 재사용하되 별도 재질 상태를 가진 인스턴스를 만들어 실행 중 재질 변경을 격리한다.
unique_ptr<CModel> CModel::Create_MaterialVariant(const CModel& prototype, const MODEL_ASSET_LOAD_DESC& loadDesc)
{
	// 판단 1. 기존 모델 기하를 재사용하되 별도 재질 상태를 가진 인스턴스를 만들어 실행 중 재질 변경을 격리한다.
	if (!prototype.m_pMaterialSource)
	{
		return nullptr;
	}

	const auto& identity = prototype.m_pMaterialSource->identity;

	if (identity.assetRoot.lexically_normal() != loadDesc.assetRoot.lexically_normal() ||
		identity.meshPath.lexically_normal() != loadDesc.meshPath.lexically_normal() ||
		identity.materialPath != loadDesc.materialPath || identity.skeletonPath != loadDesc.skeletonPath ||
		identity.animationPaths != loadDesc.animationPaths ||
		identity.fallbackDiffusePath != loadDesc.fallbackDiffusePath ||
		identity.defaultAnimationName != loadDesc.defaultAnimationName)
	{
		return nullptr;
	}

	auto instance = unique_ptr<CModel>(new CModel(prototype));
	MODEL_ASSET_DATA materialAsset;

	if (FAILED(prototype.m_pMaterialSource->Build_Materials(loadDesc, materialAsset.materials)))
	{
		return nullptr;
	}

	instance->m_Materials.clear();

	if (FAILED(instance->Ready_Materials(materialAsset)))
	{
		return nullptr;
	}

	return instance;
}
NS_END
