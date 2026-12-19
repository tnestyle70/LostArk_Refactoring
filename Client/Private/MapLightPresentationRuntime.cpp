#include "MapLightPresentationRuntime.h"
#include "Engine_RenderTypes.h"
#include "Effect_LightPresentation.h"
#include "Loading_MapCatalog.h"
#include "Presentation_Manager.h"
#include "GameInstance.h"

NS_BEGIN(Client)
// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
// staged의 내용을 m_Document로 이동해 보관한다. 입력 path와 expectedAreaId, status를 staged.Load에 전달한다.
bool_t CMapLightPresentationRuntime::Load(const std::filesystem::path& path, const string& expectedAreaId)
{
	CMapLightDocument staged;
	string status;

	// 판단 1. m_Document 갱신에 필요한 staged의 조건을 먼저 확인한다. !staged.Load(path, expectedAreaId, status)인 경우에는
	// false를 반환한다.
	if (!staged.Load(path, expectedAreaId, status))
	{
		m_Status = status;
		return false;
	}

	m_Document = std::move(staged);
	m_FrameWorldOffset = {};
	m_Status = status;

	return true;
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
// 편집 화면의 Load와 별도로 레벨은 게시된 조명만 적용한다.
bool_t CMapLightPresentationRuntime::Load_Runtime(const string& areaId)
{
	// 판단 1. 빈 구역 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (areaId.empty())
	{
		m_Status = "Map light runtime Area is empty";
		return false;
	}

	const auto path = CMapAssetCatalog::Get_MapDataRoot() / (areaId + ".maplights.json");

	if (!m_Document.Load_Product(path, areaId, m_Status))
	{
		return false;
	}

	m_FrameWorldOffset = {};

	return true;
}

// 대표 호출 위치 · AreaLightAuthoringSession.cpp의 CAreaLightAuthoringSession::Open
// document가 준비되지 않은 경우 false를 반환한다. document 값을 m_Document에 기록한다.
bool_t CMapLightPresentationRuntime::Replace_Document(const CMapLightDocument& document)
{
	// 판단 1. m_Document 갱신에 필요한 document의 조건을 먼저 확인한다. !document.Is_Ready()인 경우에는 false를 반환한다.
	if (!document.Is_Ready())
	{
		m_Status = "Cannot preview an unready light document.";
		return false;
	}

	m_Document = document;
	m_FrameWorldOffset = {};
	m_Status = "Map light authoring preview ready.";

	return true;
}

// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
// m_Document가 준비되지 않은 경우 false를 반환한다. worldOffset 값을 m_FrameWorldOffset에 기록한다.
bool_t CMapLightPresentationRuntime::Submit_Frame(const float3_t& worldOffset)
{
	// 판단 1. worldOffset.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(worldOffset.x) || !std::isfinite(worldOffset.y) || !std::isfinite(worldOffset.z))
	{
		m_Status = "Map light presentation offset is not finite";
		return false;
	}

	if (!m_Document.Is_Ready())
	{
		m_Status = "Map light presentation is not ready";
		return false;
	}

	const shared_ptr<CMapLightPresentationRuntime> self = weak_from_this().lock();

	if (nullptr == self)
	{
		m_Status = "Map light presentation requires shared ownership";
		return false;
	}

	const HRESULT result = CPresentation_Manager::Get().Add_FrameProvider(self);

	if (FAILED(result))
	{
		m_Status = "Map light frame provider registration failed";
		return false;
	}

	m_FrameWorldOffset = worldOffset;

	return true;
}

// 준비된 맵 조명 문서에서 프레임 조명을 제출한다. 절두체 밖으로 제외된 조명 수를 상태에 기록한다.
// 가상 호출 경로 · CMapLightPresentationRuntime::Submit_Presentation(MapLightPresentationRuntime.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
HRESULT CMapLightPresentationRuntime::Submit_Presentation()
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_Document.Is_Ready())
	{
		m_Status = "Map light presentation is not ready during submit";
		return E_FAIL;
	}

	CPresentation_Manager& presentation = CPresentation_Manager::Get();

	vector<LIGHT_DESC> lights;
	size_t outsideFrustum = 0u;

	for (const MAP_POINT_LIGHT_RECORD& record : m_Document.Get_Lights())
	{
		if (!record.enabled || record.brightness == 0.f || s_fSceneIntensityMultiplier == 0.f)
		{
			continue;
		}

		float3_t worldPosition = record.position;

		if (record.kind == LIGHT::POINT || record.kind == LIGHT::SPOT)
		{
			worldPosition.x += m_FrameWorldOffset.x;
			worldPosition.y += m_FrameWorldOffset.y;
			worldPosition.z += m_FrameWorldOffset.z;
		}

		if (record.kind != LIGHT::DIRECTIONAL &&
			!CGameInstance::Get().isIn_Frustum_InWorldSpace(XMLoadFloat3(&worldPosition), record.radiusMeters))
		{
			++outsideFrustum;
			continue;
		}

		const f32_t brightness = record.brightness * s_fSceneIntensityMultiplier;
		EFFECT_EVALUATED_LIGHT evaluated{};
		evaluated.vWorldPosition = worldPosition;
		evaluated.fRange = record.radiusMeters;
		evaluated.fIntensity = brightness;
		evaluated.vColor = record.color;
		evaluated.vAmbient = {0.f, 0.f, 0.f, 0.f};
		evaluated.fFalloffExponent = record.falloffExponent;

		LIGHT_DESC light{};

		if (!Try_BuildEffectPointLightDesc(evaluated, light))
		{
			if (record.kind == LIGHT::DIRECTIONAL)
			{
				light = {};
			}
			else
			{
				m_Status = "Map point light mapping failed: " + record.lightId;
				return E_FAIL;
			}
		}

		light.eType = record.kind;
		light.eReceiver = record.receiver;
		light.staticShadowChannel = record.staticShadowChannel;

		if (record.kind == LIGHT::SPOT || record.kind == LIGHT::DIRECTIONAL)
		{
			const auto& r = record.rotationDegrees;
			const matrix_t rotation =
				XMMatrixRotationRollPitchYaw(XMConvertToRadians(r.x), XMConvertToRadians(r.y), XMConvertToRadians(r.z));

			XMStoreFloat4(&light.vDirection, XMVectorSetW(XMVector3Normalize(rotation.r[2]), 0.f));
			light.fSpotInnerCos = std::cos(XMConvertToRadians(record.innerConeDegrees));
			light.fSpotOuterCos = std::cos(XMConvertToRadians(record.outerConeDegrees));
			light.vDiffuse =
				{record.color.x * brightness, record.color.y * brightness, record.color.z * brightness, 1.f};
			light.vAmbient = {0, 0, 0, 0};
			light.vSpecular = {0, 0, 0, 0};
		}

		lights.push_back(light);
	}

	const auto* camera = CGameInstance::Get().Get_CamPosition();
	std::stable_sort(
		lights.begin(),
		lights.end(),
		[camera](const LIGHT_DESC& a, const LIGHT_DESC& b)
		{
			const auto distance = [camera](const LIGHT_DESC& light)
			{
				// 판단 2. LIGHT::DIRECTIONAL 상태에서는 호출자에게 -1.f를 반환한다.
				if (light.eType == LIGHT::DIRECTIONAL)
				{
					return -1.f;
				}

				const float x = light.vPosition.x - camera->x, y = light.vPosition.y - camera->y,
							z = light.vPosition.z - camera->z;

				return x * x + y * y + z * z;
			};

			return distance(a) < distance(b);
		});

	// Valid visible lights are rendered in bounded GPU batches without truncating the frame.
	const size_t count = lights.size();
	presentation.Register_ProviderSubmissionExpectation(count, count, 0u, 0u);

	for (size_t i = 0; i < count; ++i)
	{
		const LIGHT_DESC& light = lights[i];
		const HRESULT result = presentation.Add_TransientLight(light);

		if (FAILED(result))
		{
			m_Status = "Map light submission failed.";
			return E_FAIL;
		}
	}

	m_Status = "Map light presentation submitted: " + std::to_string(count) +
			   " lights; outside frustum: " + std::to_string(outsideFrustum);

	return S_OK;
}

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
// m_FrameWorldOffset를 {}로 되돌린다.
void CMapLightPresentationRuntime::Clear()
{
	m_Document.Clear();
	m_FrameWorldOffset = {};
	m_Status = "Map light presentation is not loaded";
}
NS_END
