#include "Effect_DocumentRenderer_Internal.h"
#include "Client_StdDefines.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Render_OutputContract.h"
#include "Shader.h"
#include "VIBuffer_DynamicTrail.h"
#include "VIBuffer_ParticleRect.h"
#include <d3d11sdklayers.h>
#include <bit>
#include <cctype>
#include <cstring>
#include "Model.h"
#include "Engine_RenderTypes.h"
#include "VIBuffer_Rect.h"

using namespace DirectX;

NS_BEGIN(Client)
// 호출 위치 · CEffectDocumentRenderer::Apply_StartingCaptureCameraFraming
// Transform.vRotationDegrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool CEffectDocumentRenderer::Try_ProjectCaptureTargetBounds(
	const EFFECT_EVALUATED_FRAME& Frame,
	const string& cueId,
	const f32_t targetTimeSeconds,
	float2_t& centerUV,
	float2_t& sizeUV) const
{
	// 판단 1. targetTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (cueId.empty() || !std::isfinite(targetTimeSeconds))
	{
		return false;
	}

	const auto& Document = Get_StagedDocument();
	const auto Cue = std::find_if(
		Document.ModelCues.begin(),
		Document.ModelCues.end(),
		[&cueId](const auto& value)
		{
			return value.strCueId == cueId;
		});

	if (Cue == Document.ModelCues.end() || !Cue->bVisible || !std::isfinite(Cue->fStartDelaySeconds) ||
		std::abs(targetTimeSeconds - Cue->fStartDelaySeconds) > 1e-4f)
	{
		return false;
	}

	const auto Resource = m_ModelCueResources.find(cueId);
	float3_t Minimum, Maximum;

	// 판단 2. m_ModelCueResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Resource == m_ModelCueResources.end() || !Resource->second.pModel ||
		!Resource->second.pModel->Try_GetBindGeometryBounds(Minimum, Maximum) ||
		!(Maximum.x > Minimum.x && Maximum.y > Minimum.y && Maximum.z > Minimum.z))
	{
		return false;
	}

	const auto* View = Engine::CGameInstance::Get().Get_Transform(Engine::D3DTS::VIEW);

	const auto* Projection = Engine::CGameInstance::Get().Get_Transform(Engine::D3DTS::PROJ);

	if (!View || !Projection)
	{
		return false;
	}

	const auto Finite = [](const float4x4_t& value)
	{
		for (const auto& row : value.m)
		{
			for (const f32_t component : row)
			{
				if (!std::isfinite(component))
				{
					return false;
				}
			}
		}

		return true;
	};

	if (!Finite(*View) || !Finite(*Projection) || !Finite(Frame.RootWorld))
	{
		return false;
	}

	const matrix_t ViewMatrix = XMLoadFloat4x4(View), ProjectionMatrix = XMLoadFloat4x4(Projection);
	const auto ViewDeterminant = XMVectorGetX(XMMatrixDeterminant(ViewMatrix));
	const auto ProjectionDeterminant = XMVectorGetX(XMMatrixDeterminant(ProjectionMatrix));

	if (!std::isfinite(ViewDeterminant) || std::abs(ViewDeterminant) < 1e-12f ||
		!std::isfinite(ProjectionDeterminant) || std::abs(ProjectionDeterminant) < 1e-12f)
	{
		return false;
	}

	// This endpoint is the cue's first pose. The installed reference vertices
	// already contain asset pretransform; do not rescale or seek the live clone.
	const auto& Transform = Cue->LocalTransform;
	const matrix_t Local = XMMatrixScaling(Transform.vScale.x, Transform.vScale.y, Transform.vScale.z) *
						   XMMatrixRotationRollPitchYaw(
							   XMConvertToRadians(Transform.vRotationDegrees.x),
							   XMConvertToRadians(Transform.vRotationDegrees.y),
							   XMConvertToRadians(Transform.vRotationDegrees.z)) *
						   XMMatrixTranslation(Transform.vPosition.x, Transform.vPosition.y, Transform.vPosition.z);
	matrix_t World = Local * XMLoadFloat4x4(&Frame.RootWorld);

	if (const auto* control = Find_StartingCaptureControl(Document, cueId))
	{
		float4x4_t rig;

		// 판단 3. XMLoadFloat4x4도 rig를 사용하므로 먼저 Build_StartingCaptureRig의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Build_StartingCaptureRig(control->Detail, Frame.RootWorld, *View, *Projection, false, rig))
		{
			return false;
		}

		World = World * XMLoadFloat4x4(&rig);
	}

	const matrix_t WorldViewProjection = World * ViewMatrix * ProjectionMatrix;
	float2_t Lower{FLT_MAX, FLT_MAX}, Upper{-FLT_MAX, -FLT_MAX};

	for (uint32_t i = 0u; i < 8u; ++i)
	{
		float4_t Clip;

		XMStoreFloat4(
			&Clip,
			XMVector4Transform(
				XMVectorSet(
					(i & 1u) ? Maximum.x : Minimum.x,
					(i & 2u) ? Maximum.y : Minimum.y,
					(i & 4u) ? Maximum.z : Minimum.z,
					1.f),
				WorldViewProjection));

		if (!std::isfinite(Clip.x) || !std::isfinite(Clip.y) || !std::isfinite(Clip.z) || !std::isfinite(Clip.w) ||
			Clip.w <= 1e-5f || Clip.z < 0.f)
		{
			return false;
		}

		const float2_t UV{.5f + .5f * Clip.x / Clip.w, .5f - .5f * Clip.y / Clip.w};

		if (!std::isfinite(UV.x) || !std::isfinite(UV.y))
		{
			return false;
		}

		Lower.x = (std::min)(Lower.x, UV.x);
		Lower.y = (std::min)(Lower.y, UV.y);
		Upper.x = (std::max)(Upper.x, UV.x);
		Upper.y = (std::max)(Upper.y, UV.y);
	}

	const float2_t Center{(Lower.x + Upper.x) * .5f, (Lower.y + Upper.y) * .5f};
	const float2_t Size{Upper.x - Lower.x, Upper.y - Lower.y};

	if (!std::isfinite(Center.x) || !std::isfinite(Center.y) || !std::isfinite(Size.x) || !std::isfinite(Size.y) ||
		Size.x <= 0.f || Size.y <= 0.f)
	{
		return false;
	}

	centerUV = Center;
	sizeUV = Size;

	return true;
}

// Is_StartingSceneCaptureCameraEmitter(*Particle.pElement) 검사를 통과하지 못한 경우 이 단계에서 반환한다. 입력 Particle와 Document, Model를 EffectDocumentRendererDetail::Apply_StartingCaptureCameraFraming에 전달한다.
void CEffectDocumentRenderer::Apply_StartingCaptureCameraFraming(
	const EFFECT_EVALUATED_FRAME& Frame,
	const EFFECT_EVALUATED_PARTICLE& Particle,
	const Engine::CModel& Model,
	float4x4_t& World)
{
	if (!Particle.pElement)
	{
		return;
	}

	const auto& Document = Get_StagedDocument();

	if (Is_StartingCaptureFrameEmitter(*Particle.pElement))
	{
		const auto row = std::find_if(
			Document.Elements.begin(),
			Document.Elements.end(),
			[](const auto& element)
			{
				return element.bVisible && element.Detail.ScreenPost.bEnabled &&
					   element.Detail.ScreenPost.eProfile == EFFECT_SCREEN_POST_PROFILE::SCENE_CAPTURE_CUBE_V1 &&
					   element.Detail.ScreenPost.strCaptureTargetModelCueId == "altv.source.notify036.cube";
			});

		// 판단 1. 캡처 프레임을 맞출 요소와 모델의 로컬 경계가 모두 있어야 화면 영역을 계산할 수 있다. 입력이 빠지면 현재 월드 변환을 그대로 남긴다.
		if (row == Document.Elements.end() || !Model.Has_LocalBounds())
		{
			return;
		}

		const auto& timing = row->Detail.Timing;
		const auto& post = row->Detail.ScreenPost;
		const float end = timing.fStartDelaySeconds + timing.fLifeTimeSeconds;

		if (Frame.fSampleTimeSeconds < timing.fStartDelaySeconds || Frame.fSampleTimeSeconds >= end)
		{
			return;
		}

		float2_t center{}, size{};

		if (!Try_ProjectCaptureTargetBounds(Frame, post.strCaptureTargetModelCueId, end, center, size))
		{
			return;
		}

		const auto* view = CGameInstance::Get().Get_Transform(D3DTS::VIEW);

		const auto* projection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

		ComPtr<ID3D11Resource> resource;
		ComPtr<ID3D11Texture2D> texture;

		if (!view || !projection || !m_pStartingSceneCapture)
		{
			return;
		}

		m_pStartingSceneCapture->GetResource(resource.GetAddressOf());

		if (!resource || FAILED(resource.As(&texture)))
		{
			return;
		}

		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);

		if (!desc.Width || !desc.Height)
		{
			return;
		}

		// The target bounds already contain the common camera-space anchor,
		// endpoint TRS and UV offset. Do not replace them with a second centre.
		if (post.bCaptureSquare)
		{
			const float side = (std::min)(size.x * desc.Width, size.y * desc.Height);
			size = {side / desc.Width, side / desc.Height};
		}

		const float duration = post.fCaptureShrinkSeconds > 0.f ? post.fCaptureShrinkSeconds : timing.fLifeTimeSeconds;
		const float t = std::clamp((Frame.fSampleTimeSeconds - timing.fStartDelaySeconds) / duration, 0.f, 1.f);
		const float progress = t * t * (3.f - 2.f * t);
		const auto edge = [&](float speed)
		{
			return std::pow(progress, 1.f / speed);
		};
		const float left = (center.x - size.x * .5f) * edge(post.vCaptureEdgeSpeed.x);
		const float right = 1.f + (center.x + size.x * .5f - 1.f) * edge(post.vCaptureEdgeSpeed.y);
		const float top = (center.y - size.y * .5f) * edge(post.vCaptureEdgeSpeed.z);
		const float bottom = 1.f + (center.y + size.y * .5f - 1.f) * edge(post.vCaptureEdgeSpeed.w);

		if (right <= left || bottom <= top)
		{
			return;
		}

		const auto minimum = Model.Get_LocalBoundsMin(), maximum = Model.Get_LocalBoundsMax();
		const float3_t extent{maximum.x - minimum.x, maximum.y - minimum.y, maximum.z - minimum.z};

		if (extent.x <= 1e-6f || extent.y <= 1e-6f || extent.z <= 1e-6f)
		{
			return;
		}

		const auto viewMatrix = XMLoadFloat4x4(view);
		const float depth = (std::max)(.2f, XMVectorGetZ((XMLoadFloat4x4(&World) * viewMatrix).r[3]));
		const float width = 2.f * depth * (right - left) / projection->_11;
		const float height = 2.f * depth * (bottom - top) / projection->_22;

		// A narrow source box preserves its native edge shader while sharing the
		// authored screen plane. Capture stays in the existing ScreenPost path.
		const auto fitted =
			XMMatrixTranslation(
				-(minimum.x + maximum.x) * .5f,
				-(minimum.y + maximum.y) * .5f,
				-(minimum.z + maximum.z) * .5f) *
			XMMatrixScaling(width / extent.x, height / extent.y, .002f * depth / extent.z) *
			XMMatrixRotationZ(
				-XMConvertToRadians(
					post.fCaptureRotationDegrees + StartingCaptureEndpointTransform(row->Detail).vRotationDegrees.z) *
				progress) *
			XMMatrixTranslation(
				(left + right - 1.f) * depth / projection->_11,
				(1.f - top - bottom) * depth / projection->_22,
				depth) *
			XMMatrixInverse(nullptr, viewMatrix);
		float4x4_t candidate;

		XMStoreFloat4x4(&candidate, fitted);

		for (const auto& values : candidate.m)
		{
			for (float value : values)
			{
				if (!std::isfinite(value))
				{
					return;
				}
			}
		}

		World = candidate;
		return;
	}

	if (!Is_StartingSceneCaptureCameraEmitter(*Particle.pElement))
	{
		return;
	}

	const auto Cue = std::find_if(
		Document.ModelCues.begin(),
		Document.ModelCues.end(),
		[](const auto& Value)
		{
			return Value.bVisible && Value.strCueId == "altv.source.notify036.cube" &&
				   Has_DimensionMasterALTVModelCueMaterialContract(Value);
		});
	float4x4_t Landing;
	bool HasLanding = false;

	if (Cue != Document.ModelCues.end() && Model.Has_LocalBounds())
	{
		const auto Resource = m_ModelCueResources.find(Cue->strCueId);
		float3_t CubeMin, CubeMax;

		if (Resource != m_ModelCueResources.end() && Resource->second.pModel &&
			Resource->second.pModel->Try_GetBindGeometryBounds(CubeMin, CubeMax))
		{
			float4x4_t CubeWorld;
			string Error;

			// Before the cue begins, its clock clamps to the first pose; an overlapping tail
			// samples the same current clock as ModelCue rendering and never rewinds it.
			// The installed cube's bind bounds match its first pose within 0.00005 metres.
			if (Sample_ModelCuePose(
					*Cue,
					Resource->second,
					Frame.fSampleTimeSeconds,
					Frame.RootWorld,
					CubeWorld,
					Error))
			{
				HasLanding = Build_StartingCaptureCubeLandingWorld(
					Model.Get_LocalBoundsMin(),
					Model.Get_LocalBoundsMax(),
					CubeMin,
					CubeMax,
					CubeWorld,
					Landing);
			}
		}
	}

	EffectDocumentRendererDetail::Apply_StartingCaptureCameraFraming(
		Document,
		Particle,
		Model,
		Frame.fSampleTimeSeconds,
		World,
		HasLanding ? &Landing : nullptr);
}

// 호출 위치 · CEffectDocumentRenderer::Render_Particles
// D3D 장치에서 GPU 버퍼를 만들고 결과를 Staged에 보관한다. 생성 설명에는 Desc를 사용한다.
HRESULT CEffectDocumentRenderer::Try_RenderNativeMeshParticles(
	const EFFECT_EVALUATED_FRAME& Frame,
	const span<const EFFECT_EVALUATED_PARTICLE> Particles,
	const ELEMENT_RESOURCE& Resource,
	bool_t& bOutHandled)
{
	bOutHandled = false;

	const EFFECT_SHADER_PROGRAM_DESC* pProgram = nullptr;
	const auto Shader = Resolve_DrawShader(Resource, EFFECT_SHADER_CARRIER::MESH, pProgram);

	if (nullptr == Shader || nullptr == pProgram || pProgram->eFamily == EFFECT_SHADER_FAMILY::GENERIC ||
		nullptr == Resource.pModel || Resource.pModel->Is_Skinned() || !Resource.SourceMaterialSlots.empty() ||
		nullptr != Resource.pMaterialProgramBinding || Resource.pModel->Get_NumMeshes() == 0u)
	{
		return S_FALSE;
	}

	const EFFECT_ELEMENT_DESC* pSource = nullptr;

	for (const auto& Particle : Particles)
	{
		if (nullptr == Particle.pElement)
		{
			continue;
		}

		if (nullptr == pSource)
		{
			pSource = Particle.pElement;
		}
		else if (Particle.pElement != pSource)
		{
			return S_FALSE;
		}
	}

	// 판단 1. pSource의 멤버 Material에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSource)
	{
		return S_FALSE;
	}

	const uint32_t iNominalPass = Select_Pass(pSource->Material.eRenderProfile);

	if (iNominalPass == UINT32_MAX)
	{
		return S_FALSE;
	}

	uint32_t iOrderedGeometryHandle = UINT32_MAX;

	if (Resource.pModel->Get_NumMeshes() > 1u)
	{
		// Native families sample SourceTextures, never the slot-specific g_BaseTexture.
		// With no per-slot overrides their effective material is identical. Joining
		// original vertex/index sequences preserves p0m0,p0m1,p1m0,p1m1 blend order.
		const HRESULT hPrepared = Resource.pModel->Prepare_OrderedStaticGeometry(
			0u,
			Resource.pModel->Get_NumMeshes(),
			iOrderedGeometryHandle);

		if (hPrepared == S_FALSE)
		{
			return S_FALSE;
		}

		if (FAILED(hPrepared))
		{
			return Fail_RenderOperation("Native mesh ordered geometry preparation failed.", hPrepared, true);
		}
	}

	bOutHandled = true;

	const auto& Profile = pSource->Material.SourceMaterial.strRuntimeShaderProfileId;
	const bool_t bMirrorAware = Find_ArtistProgram(Profile) || Find_WarlordNativeProgram(Profile) ||
								Find_LanceMasterVAProgram(Profile) || Resource.iSourceMaterialProfile == 42u ||
								Resource.iSourceMaterialProfile == 50u || Resource.iSourceMaterialProfile == 60u ||
								Resource.iSourceMaterialProfile == 66u || Resource.iSourceMaterialProfile == 70u;
	const bool_t bLockedAxisMeshFacing = Uses_SourceLockedAxisMeshFacing(*pSource);
	const SOURCE_SUBUV_LAYOUT SubUVLayout = Resolve_SourceSubUVLayout(*pSource);
	auto& Instances = m_NativeMeshInstanceScratch;
	auto& Passes = m_NativeMeshPassScratch;
	Instances.clear();
	Passes.clear();
	Instances.reserve(Particles.size());
	Passes.reserve(Particles.size());
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Mesh.InstanceBuild");
		for (const auto& Particle : Particles)
		{
			if (nullptr == Particle.pElement)
			{
				continue;
			}

			const EFFECT_SUBUV_FRAME_DESC SourceSubUV = Resolve_SubUVFrames(Particle, SubUVLayout);
			EFFECT_SUBUV_FRAME_DESC SubUV;

			if (!CEffectPlayback::Resolve_ParticleSpriteSubUV(Particle, SourceSubUV, SubUV))
			{
				return Fail_RenderOperation("Mesh particle source SubUV contract is invalid.", E_INVALIDARG, true);
			}

			EFFECT_NATIVE_MESH_INSTANCE Instance{};
			Instance.World = Apply_ParticleCameraOffset(Particle);

			if (bLockedAxisMeshFacing && !Make_SourceLockedAxisMeshWorld(Particle, Instance.World))
			{
				return Fail_RenderOperation("Source locked-axis mesh facing is invalid.", E_INVALIDARG, true);
			}

			Apply_StartingCaptureCameraFraming(Frame, Particle, *Resource.pModel, Instance.World);

			const matrix_t World = XMLoadFloat4x4(&Instance.World);
			const f32_t fDeterminant = XMVectorGetX(XMMatrixDeterminant(World));

			if (!std::isfinite(fDeterminant))
			{
				return Fail_RenderOperation("Mesh world determinant is non-finite.", E_INVALIDARG, true);
			}

			// Match Render_Mesh's valid zero-size suppression before inverting.
			// 판단 2. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
			if (std::abs(fDeterminant) <= numeric_limits<f32_t>::epsilon())
			{
				continue;
			}

			XMStoreFloat4x4(&Instance.NormalMatrix, XMMatrixTranspose(XMMatrixInverse(nullptr, World)));
			Instance.Color = Particle.Color;
			Instance.DynamicParameter = Particle.vDynamicParameter;
			Instance.SubUVCurrent = SubUV.Current;
			Instance.SubUVNext = SubUV.Next;
			// Native mesh VS does not consume the sprite atlas unless StandardColorV1
			// is explicitly selected. Keep that same gate and its zero blend value.
			Instance.LifeBlend = {
				Particle.fNormalizedLife,
				Resource.iStandardColorV1Enabled != 0u ? SubUV.fBlend : 0.f};
			uint32_t iPass = iNominalPass;

			if (bMirrorAware && fDeterminant < 0.f)
			{
				if (iPass == 3u)
				{
					iPass = 5u;
				}
				else if (iPass == 4u)
				{
					iPass = 6u;
				}
			}

			Instances.push_back(Instance);
			Passes.push_back(iPass);
		}
	}

	// 판단 3. Instances에서 처리할 원소가 하나도 없을 때 반환할 값은 S_FALSE이다. 이 경우 순회를 시작할 필요가 없다.
	if (Instances.empty())
	{
		return S_FALSE;
	}

	if (Instances.size() > UINT32_MAX / sizeof(EFFECT_NATIVE_MESH_INSTANCE))
	{
		return Fail_RenderOperation("Native mesh instance upload is too large.", E_INVALIDARG, true);
	}

	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Mesh.InstanceUpload");
		if (Instances.size() > m_iNativeMeshInstanceCapacity)
		{
			const uint32_t Capacity =
				(std::min)(std::bit_ceil((std::max)(256u, static_cast<uint32_t>(Instances.size()))),
						   static_cast<uint32_t>(UINT32_MAX / sizeof(EFFECT_NATIVE_MESH_INSTANCE)));
			D3D11_BUFFER_DESC Desc{};
			Desc.ByteWidth = Capacity * sizeof(EFFECT_NATIVE_MESH_INSTANCE);
			Desc.Usage = D3D11_USAGE_DYNAMIC;
			Desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			Desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			ComPtr<ID3D11Buffer> Staged;
			const HRESULT Result = m_pDevice->CreateBuffer(&Desc, nullptr, &Staged);

			if (FAILED(Result))
			{
				return Fail_RenderOperation("Native mesh instance buffer creation failed.", Result);
			}

			m_pNativeMeshInstanceBuffer = std::move(Staged);
			m_iNativeMeshInstanceCapacity = Capacity;
		}

		D3D11_MAPPED_SUBRESOURCE Mapped{};
		const HRESULT hMapped =
			m_pContext->Map(m_pNativeMeshInstanceBuffer.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &Mapped);

		if (FAILED(hMapped))
		{
			return Fail_RenderOperation("Native mesh instance upload failed.", hMapped);
		}

		std::memcpy(Mapped.pData, Instances.data(), Instances.size() * sizeof(EFFECT_NATIVE_MESH_INSTANCE));
		m_pContext->Unmap(m_pNativeMeshInstanceBuffer.Get(), 0u);
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
		Record_TestGeometryUpload();
#endif
	}
	bool_t bSubmitted = false;

	for (size_t Begin = 0u; Begin < Instances.size();)
	{
		size_t End = Begin + 1u;

		while (End < Instances.size() && Passes[End] == Passes[Begin])
		{
			++End;
		}

		const auto& First = Instances[Begin];
		EFFECT_EVALUATED_ELEMENT Element;
		Element.pElement = pSource;
		Element.World = First.World;
		Element.Color = Evaluate_CommonColor(*pSource, First.LifeBlend.x);
		Element.Color.vColorMultiply = First.Color;
		Element.fLocalTimeSeconds =
			(std::max)(0.f, Frame.fSampleTimeSeconds - pSource->Detail.Timing.fStartDelaySeconds);
		Element.fNormalizedLife = First.LifeBlend.x;
		EFFECT_SUBUV_FRAME_DESC SubUV;
		SubUV.Current = First.SubUVCurrent;
		SubUV.Next = First.SubUVNext;
		SubUV.fBlend = First.LifeBlend.y;

		const HRESULT Result = Render_Mesh(
			Element,
			Resource,
			1.f,
			nullptr,
			&First.DynamicParameter,
			&SubUV,
			nullptr,
			UINT32_MAX,
			span<const EFFECT_NATIVE_MESH_INSTANCE>(Instances).subspan(Begin, End - Begin),
			static_cast<uint32_t>(Begin * sizeof(EFFECT_NATIVE_MESH_INSTANCE)),
			iOrderedGeometryHandle);

		if (FAILED(Result))
		{
			return Result;
		}

		bSubmitted |= Result == S_OK;
		Begin = End;
	}

	return bSubmitted ? S_OK : S_FALSE;
}

// 직접 호출 · CEffectDocumentRenderer::Render_CompositionPhase(Effect_DocumentRenderer_Rendering.cpp)
// bSubmitted 조건이 켜진 경우 S_OK를 반환한다. 그 밖에는 S_FALSE를 반환한다.
HRESULT CEffectDocumentRenderer::Render_AfterImages(
	const EFFECT_EVALUATED_FRAME& Frame, const span<const EFFECT_EVALUATED_AFTERIMAGE> AfterImages)
{
	bool_t bSubmitted = false;

	for (const EFFECT_EVALUATED_AFTERIMAGE& AfterImage : AfterImages)
	{
		// 판단 1. AfterImage.pElement의 멤버 strElementId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == AfterImage.pElement)
		{
			return Fail_RenderOperation("Afterimage element contract is missing.", E_INVALIDARG, true);
		}

		if (!std::isfinite(AfterImage.fAlpha) || AfterImage.fAlpha < 0.f || AfterImage.fAlpha > 1.f)
		{
			return Fail_RenderOperation("Afterimage alpha contract is invalid.", E_INVALIDARG, true);
		}

		const ELEMENT_RESOURCE* pResource = Find_Resource(AfterImage.pElement->strElementId);

		if (nullptr == pResource)
		{
			return Fail_RenderOperation("Afterimage resource contract is missing.", E_FAIL, true);
		}

		if (pResource->bSourceMaterialFallbackBlocked || pResource->bOccurrenceVisualSuppressed)
		{
			continue;
		}

		EFFECT_EVALUATED_ELEMENT Element;
		Element.pElement = AfterImage.pElement;
		Element.World = AfterImage.World;
		Element.Color = AfterImage.pElement->Detail.Color;
		Element.fLocalTimeSeconds =
			(std::max)(0.f, Frame.fSampleTimeSeconds - AfterImage.pElement->Detail.Timing.fStartDelaySeconds);
		Element.fNormalizedLife = 1.f - AfterImage.fAlpha;
		HRESULT Result = E_INVALIDARG;

		switch (Element.pElement->eKind)
		{
		case EFFECT_ELEMENT_KIND::MESH:
			Result = Render_Mesh(Element, *pResource, AfterImage.fAlpha, &AfterImage.World);
			break;
		case EFFECT_ELEMENT_KIND::SPRITE:
			Result = Render_Rect(Element, *pResource, AfterImage.fAlpha, &AfterImage.World);
			break;
		default:
			return Fail_RenderOperation("Afterimage renderer kind is not Mesh or Sprite.", E_INVALIDARG, true);
		}

		if (FAILED(Result))
		{
			return Result;
		}

		if (S_OK == Result)
		{
			bSubmitted = true;
		}
	}

	return bSubmitted ? S_OK : S_FALSE;
}
NS_END

// Effect origin, not each sprite centre. SourceEmitterWorld is identity for
// world-space sprites and therefore cannot represent this authored mask frame.
// 호출 위치 · CEffectDocumentRenderer::Render_Particles
// ParticleSystem.fYawOffsetDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
static bool Build_EffectOwnerRadialMaskInverse(
	const float4x4_t& RootWorld, const Client::EFFECT_PARTICLE_SYSTEM_DESC& ParticleSystem, float4x4_t& Inverse)
{
	const auto Finite = [](const float4x4_t& Value)
	{
		const f32_t* Data = &Value._11;

		return std::all_of(
			Data,
			Data + 16u,
			[](f32_t V)
			{
				return std::isfinite(V);
			});
	};

	// 판단 1. ParticleSystem.fUniformScaleMultiplier가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Finite(RootWorld) || !std::isfinite(ParticleSystem.fUniformScaleMultiplier) ||
		ParticleSystem.fUniformScaleMultiplier <= 0.f || !std::isfinite(ParticleSystem.fYawOffsetDegrees) ||
		RootWorld._14 != 0.f || RootWorld._24 != 0.f || RootWorld._34 != 0.f || RootWorld._44 != 1.f)
	{
		return false;
	}

	const f32_t Scale = ParticleSystem.fUniformScaleMultiplier;
	const matrix_t MaskWorld = XMMatrixScaling(Scale, Scale, Scale) *
							   XMMatrixRotationY(XMConvertToRadians(ParticleSystem.fYawOffsetDegrees)) *
							   XMLoadFloat4x4(&RootWorld);
	const f32_t Determinant = XMVectorGetX(XMMatrixDeterminant(MaskWorld));

	if (!std::isfinite(Determinant) || Determinant == 0.f)
	{
		return false;
	}

	XMStoreFloat4x4(&Inverse, XMMatrixInverse(nullptr, MaskWorld));

	return Finite(Inverse);
}

NS_BEGIN(Client)
// 직접 호출 · CEffectDocumentRenderer::Render_CompositionPhase(Effect_DocumentRenderer_Rendering.cpp)
HRESULT CEffectDocumentRenderer::Render_Particles(
	const EFFECT_EVALUATED_FRAME& Frame, const span<const EFFECT_EVALUATED_PARTICLE> Particles)
{
	const EFFECT_ELEMENT_DESC* pSource = nullptr;

	for (const EFFECT_EVALUATED_PARTICLE& Particle : Particles)
	{
		if (nullptr != Particle.pElement)
		{
			pSource = Particle.pElement;
			break;
		}
	}

	// 판단 1. pSource의 멤버 Detail에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSource)
	{
		return S_FALSE;
	}

	// 판단 2. Offset/Emissive는 기존 shader의 draw 상수다. 수명이 다른 입자를 같은 상수로
	//묶지 않고 기존 draw 경로에 같은 수명 구간만 넘겨 per-particle Lerp를 보존한다.
	//Multiply는 이미 instance color에 있으므로 이 분할 조건에 포함하지 않는다.
	if (Particles.size() > 1u &&
		(pSource->Detail.LinearLerp.bColorOffset || pSource->Detail.LinearLerp.bEmissiveIntensity))
	{
		const f32_t fFirstLife = Particles.front().fNormalizedLife;
		const bool_t bDifferentAges = std::any_of(
			Particles.begin(),
			Particles.end(),
			[fFirstLife](const EFFECT_EVALUATED_PARTICLE& Particle)
			{
				return Particle.fNormalizedLife != fFirstLife;
			});

		if (bDifferentAges)
		{
			bool_t bSubmitted = false;

			for (size_t iBegin = 0u; iBegin < Particles.size();)
			{
				size_t iEnd = iBegin + 1u;

				while (iEnd < Particles.size() && Particles[iEnd].fNormalizedLife == Particles[iBegin].fNormalizedLife)
				{
					++iEnd;
				}

				const HRESULT hResult = Render_Particles(Frame, Particles.subspan(iBegin, iEnd - iBegin));

				if (FAILED(hResult))
				{
					return hResult;
				}

				bSubmitted |= hResult == S_OK;
				iBegin = iEnd;
			}

			return bSubmitted ? S_OK : S_FALSE;
		}
	}

	// Engine::CProfilerScope particleRenderProfile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Particle.Render");
	const ELEMENT_RESOURCE* pResource = Find_Resource(pSource->strElementId);

	if (nullptr == pResource)
	{
		return Fail_RenderOperation("Particle resource contract is missing.", E_FAIL, true);
	}

	if (pResource->bSourceMaterialFallbackBlocked || pResource->bOccurrenceVisualSuppressed)
	{
		return S_FALSE;
	}

	const bool_t bTypedDirectSmoke =
		0u != pResource->iRuntimeMaterialV2Enabled && 10u == pResource->iRuntimeMaterialV2Opcode &&
		pResource->iRuntimeMaterialV2TextureLaneCount == 1u && pResource->iRuntimeMaterialV2TextureMask == 0x01u;

	if (pSource->Material.strTemplateId == EFFECT_SOURCE_MATERIAL_TEMPLATE_ID &&
		!pSource->Material.SourceMaterial.bEnabled && !bTypedDirectSmoke)
	{
		// Version 10 and older source-material documents are intentionally
		// fail-closed.  They remain loadable for migration, but must not turn
		// into a white fallback particle after the v11 renderer is enabled.
		return S_FALSE;
	}

	const SOURCE_SUBUV_LAYOUT SubUVLayout = Resolve_SourceSubUVLayout(*pSource);

	if (nullptr != pResource->pModel)
	{
		bool_t bNativeBatchHandled = false;
		const HRESULT hNativeBatch = Try_RenderNativeMeshParticles(Frame, Particles, *pResource, bNativeBatchHandled);

		if (FAILED(hNativeBatch) || bNativeBatchHandled)
		{
			return hNativeBatch;
		}

		const bool_t bLockedAxisMeshFacing = Uses_SourceLockedAxisMeshFacing(*pSource);
		bool_t bSubmitted = false;

		for (const EFFECT_EVALUATED_PARTICLE& Particle : Particles)
		{
			if (nullptr == Particle.pElement)
			{
				continue;
			}

			EFFECT_EVALUATED_ELEMENT MeshParticle;
			MeshParticle.pElement = Particle.pElement;
			MeshParticle.World = Apply_ParticleCameraOffset(Particle);

			if (bLockedAxisMeshFacing && !Make_SourceLockedAxisMeshWorld(Particle, MeshParticle.World))
			{
				return Fail_RenderOperation("Source locked-axis mesh facing is invalid.", E_INVALIDARG, true);
			}

			Apply_StartingCaptureCameraFraming(Frame, Particle, *pResource->pModel, MeshParticle.World);
			//Offset와 Emissive도 Multiply와 동일한 particle 수명에서 평가한다.
			MeshParticle.Color = Evaluate_CommonColor(*Particle.pElement, Particle.fNormalizedLife);
			MeshParticle.Color.vColorMultiply = Particle.Color;
			MeshParticle.fLocalTimeSeconds =
				(std::max)(0.f, Frame.fSampleTimeSeconds - Particle.pElement->Detail.Timing.fStartDelaySeconds);
			MeshParticle.fNormalizedLife = Particle.fNormalizedLife;

			const EFFECT_SUBUV_FRAME_DESC SourceSubUV = Resolve_SubUVFrames(Particle, SubUVLayout);
			EFFECT_SUBUV_FRAME_DESC SubUV;

			if (!CEffectPlayback::Resolve_ParticleSpriteSubUV(Particle, SourceSubUV, SubUV))
			{
				return Fail_RenderOperation("Mesh particle source SubUV contract is invalid.", E_INVALIDARG, true);
			}

			const HRESULT Result =
				Render_Mesh(MeshParticle, *pResource, 1.f, nullptr, &Particle.vDynamicParameter, &SubUV);

			if (FAILED(Result))
			{
				return Result;
			}

			bSubmitted = bSubmitted || S_OK == Result;
		}

		return bSubmitted ? S_OK : S_FALSE;
	}

	const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram = nullptr;
	const shared_ptr<Engine::CShader> pDrawShader =
		Resolve_DrawShader(*pResource, EFFECT_SHADER_CARRIER::PARTICLE, pShaderProgram);

	if (nullptr == pDrawShader)
	{
		return Fail_RenderOperation("Prepared particle shader family is unavailable.", E_FAIL, true);
	}

	// These admitted native programs use the unexpanded four-vertex rect in
	// Shader_EffectParticleFamilyCarrier, with GeometryShader = NULL.
	// Use the selected executable identity; authored native flags are insufficient.
	PARTICLE_CLIP_CONTEXT ClipContext;

	if (nullptr != pShaderProgram && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE &&
		pShaderProgram->eFamily == EFFECT_SHADER_FAMILY::ARTIST &&
		pShaderProgram == Get_EffectShaderProgram(pResource->iShaderProgramIndex) &&
		pResource->iShaderProgramIndex < m_ShaderPrograms.size() &&
		pDrawShader == m_ShaderPrograms[pResource->iShaderProgramIndex] &&
		pResource->iSourceMaterialProfile >= pShaderProgram->iFirstProfile &&
		pResource->iSourceMaterialProfile <= pShaderProgram->iLastProfile)
	{
		const float4x4_t* View = CGameInstance::Get().Get_Transform(D3DTS::VIEW);

		const float4x4_t* Projection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

		if (nullptr != View && nullptr != Projection)
		{
			ClipContext.View = XMLoadFloat4x4(View);
			ClipContext.Projection = XMLoadFloat4x4(Projection);
			matrix_t MagnitudeView, MagnitudeProjection;

			for (uint32_t Row = 0u; Row < 4u; ++Row)
			{
				MagnitudeView.r[Row] = XMVectorAbs(ClipContext.View.r[Row]);
				MagnitudeProjection.r[Row] = XMVectorAbs(ClipContext.Projection.r[Row]);
			}

			ClipContext.MagnitudeViewProjection = MagnitudeView * MagnitudeProjection;
			ClipContext.bEnabled = true;
		}
	}

	vector<SOURCE_SPRITE_DEPTH_ORDER> SourceDepthOrder;
	const bool_t bSortSourceDepth = Requires_SourceSpriteDepthSort(*pSource);

	if (bSortSourceDepth)
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Sprite.DepthSort");
		const float4x4_t* pView = CGameInstance::Get().Get_Transform(D3DTS::VIEW);

		const float4x4_t* pProjection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

		if (nullptr == pView || nullptr == pProjection)
		{
			return Fail_RenderOperation("Source sprite depth sort camera matrices are unavailable.", E_FAIL, true);
		}

		string SortError;

		if (!Build_SourceSpriteDepthOrder(Particles, *pSource, *pView, *pProjection, SourceDepthOrder, SortError))
		{
			return Fail_RenderOperation(std::move(SortError), E_INVALIDARG, true);
		}
	}

	vector<Engine::VTXEFFECT_PARTICLE>& Instances = m_ParticleInstanceScratch;
	Instances.clear();

	if (Instances.capacity() < Particles.size())
	{
		Instances.reserve(Particles.size());
	}

	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Sprite.InstanceBuild");
		PARTICLE_SPRITE_WORLD_CONTEXT SpriteWorldContext;

		for (size_t iParticle = 0u; iParticle < Particles.size(); ++iParticle)
		{
			const EFFECT_EVALUATED_PARTICLE& Particle =
				bSortSourceDepth ? *SourceDepthOrder[iParticle].pParticle : Particles[iParticle];

			// 판단 3. Particle.pElement의 멤버 Detail에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == Particle.pElement)
			{
				continue;
			}

			if (0u != pResource->iRuntimeMaterialV2Enabled && 4u == pResource->iRuntimeMaterialV2Opcode)
			{
				const float4_t& Color = Particle.Color;
				const float4_t& Dynamic = Particle.vDynamicParameter;

				if (!std::isfinite(Color.x) || !std::isfinite(Color.y) || !std::isfinite(Color.z) ||
					!std::isfinite(Color.w) || !std::isfinite(Dynamic.x) || !std::isfinite(Dynamic.y) ||
					!std::isfinite(Dynamic.z) || !std::isfinite(Dynamic.w))
				{
					return Fail_RenderOperation(
						"Particle RuntimeMaterialV2 color/dynamic input is non-finite.",
						E_INVALIDARG,
						true);
				}

				// active016's bounded opacity is the product of the exact named
				// alpha-dissolve lane and the particle alpha carrier.  Suppress the
				// deterministic zero envelope before issuing a zero-pixel draw.
				if (Color.w <= 0.f || Dynamic.x <= 0.f)
				{
					continue;
				}
			}

			pSource = Particle.pElement;
			float4x4_t World = Particle.World;

			if (Particle.pElement->Detail.Particle.bBillboard &&
				!Make_ParticleSpriteWorld(Particle, World, pResource->iSourceMaterialProfile, SpriteWorldContext))
			{
				return Fail_RenderOperation("Particle billboard world reconstruction failed.", E_INVALIDARG, true);
			}

			const EFFECT_SUBUV_FRAME_DESC SourceSubUV = Resolve_SubUVFrames(Particle, SubUVLayout);
			EFFECT_SUBUV_FRAME_DESC SubUV;

			if (!CEffectPlayback::Resolve_ParticleSpriteSubUV(Particle, SourceSubUV, SubUV))
			{
				return Fail_RenderOperation("Particle source image-flip contract is invalid.", E_INVALIDARG, true);
			}

			// Keep source/UV validation above even for an offscreen quad. Camera
			// facing is already final; no color/opacity/size heuristic participates.
			if (Is_ParticleQuadOutsideViewXY(World, ClipContext))
			{
				continue;
			}

			Instances.push_back(
				{World,
				 Particle.Color,
				 Particle.vDynamicParameter,
				 SubUV.Current,
				 SubUV.Next,
				 {Particle.fNormalizedLife, SubUV.fBlend}});
		}
	}

	if (nullptr == pSource || Instances.empty())
	{
		return S_FALSE;
	}

	const EFFECT_ELEMENT_DESC& Source = *pSource;
	HRESULT hResult;
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Sprite.InstanceUpload");
		hResult = m_pParticleBuffer->Update_Instances(
			span<const Engine::VTXEFFECT_PARTICLE>(Instances.data(), Instances.size()));
	}

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Particle instance-buffer update failed.", hResult);
	}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	Record_TestGeometryUpload();
#endif
	// Playback's scoped missed-burst batch contains one live substep snapshot.
	// Color/life/dynamic inputs and common material time must describe that step.
	const f32_t MaterialSampleTime = Particles.front().fMaterialSampleTimeSeconds >= 0.f
										 ? Particles.front().fMaterialSampleTimeSeconds
										 : Frame.fSampleTimeSeconds;
	const f32_t LocalTime = (std::max)(0.f, MaterialSampleTime - Source.Detail.Timing.fStartDelaySeconds);
	const f32_t Normalized = std::clamp(LocalTime / Source.Detail.Timing.fLifeTimeSeconds, 0.f, 1.f);
	EFFECT_COLOR_DESC CommonColor = Evaluate_CommonColor(Source, Particles.front().fNormalizedLife);
	CommonColor.vColorMultiply = float4_t(1.f, 1.f, 1.f, 1.f);

	const shared_ptr<const EFFECT_RESOLVED_MATERIAL_PROGRAM_BINDING>& pMaterialProgramBinding =
		pResource->pMaterialProgramBinding;
	uint32_t iPass = UINT32_MAX;

	if (Source.Detail.Sprite.bTwoSided && nullptr != pMaterialProgramBinding)
	{
		return Fail_RenderOperation(
			"Compiled Sprite adapters do not support a native culling override.",
			E_INVALIDARG,
			true);
	}

	// 판단 4. pMaterialProgramBinding의 참조를 얻은 경우에만 멤버 Adapter에 접근한다.
	if (nullptr != pMaterialProgramBinding)
	{
		const EFFECT_COMPILED_MATERIAL_ADAPTER_DESC& Adapter = pMaterialProgramBinding->Adapter;
		const EFFECT_MATERIAL_EXECUTION_DESC& BoundExecution = pMaterialProgramBinding->Execution;
		const bool_t bBoundStandardColor =
			BoundExecution.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::STANDARD_COLOR_V1 &&
			pResource->iStandardColorV1Enabled == 1u && pResource->StandardColorV1Header[0u] == 1u &&
			pResource->StandardColorV1Header[1u] == BoundExecution.iOpcode &&
			pResource->StandardColorV1Header[2u] == BoundExecution.iTextureLaneCount;
		const bool_t bBoundRuntimeMaterial =
			BoundExecution.eBackend != EFFECT_MATERIAL_EXECUTION_BACKEND::STANDARD_COLOR_V1 &&
			0u != pResource->iRuntimeMaterialV2Enabled && pResource->iRuntimeMaterialV2Opcode == BoundExecution.iOpcode;

		// 판단 4-1. 입자도 준비한 재질 레지스트리의 리비전·세대와 지금의 바인딩이 같아야 한다.
		// 선택 패스와 색상/왜곡 출력 설정까지 확인한 뒤 Sprite draw를 허용한다.
		if (nullptr == m_pPreparedDocument || nullptr == m_pPreparedDocument->pMaterialProgramRegistry ||
			m_pPreparedDocument->pMaterialProgramRegistry->Get_CatalogRevision() !=
				pMaterialProgramBinding->iCatalogRevision ||
			m_pPreparedDocument->iMaterialProgramRegistryGeneration != pMaterialProgramBinding->iRegistryGenerationId ||
			m_pPreparedDocument->pMaterialProgramRegistry
					->Resolve(Get_StagedDocument().strEffectAssetId, Source.strElementId)
					.get() != pMaterialProgramBinding.get() ||
			pMaterialProgramBinding->eInlineMirrorPolicy !=
				EFFECT_MATERIAL_INLINE_MIRROR_POLICY::INLINE_MIRROR_REQUIRED ||
			!Is_CompiledMaterialAdapter(Adapter) ||
			Adapter.eCarrier != EFFECT_COMPILED_MATERIAL_CARRIER::SPRITE_PARTICLE ||
			Source.eKind != EFFECT_ELEMENT_KIND::PARTICLE || !Source.SourceRecipe.bEnabled ||
			Source.SourceRecipe.strRendererShape != "sprite" ||
			nullptr != Find_Binding(Source, EFFECT_RESOURCE_SLOT::MESH_MODEL) || nullptr != pResource->pModel ||
			nullptr == pDrawShader || nullptr == m_pParticleBuffer ||
			Source.Material.eRenderProfile != Adapter.eRenderProfile ||
			(!bBoundStandardColor && !bBoundRuntimeMaterial) ||
			Select_Pass(Source.Material.eRenderProfile) != Adapter.iPassIndex ||
			Engine::CRenderOutputContract::Get_Active() !=
				Engine::RENDER_OUTPUT_CONTRACT::SCENE_HDR_RT0_SCENE_COLOR_RT1_DISTORTION)
		{
			return Fail_RenderOperation("Bound Sprite material adapter draw contract changed.", E_FAIL, true);
		}

		iPass = Adapter.iPassIndex;
	}

	const bool_t bArtistWorldToLocal =
		2349u == pResource->iSourceMaterialProfile || 2874u == pResource->iSourceMaterialProfile ||
		3316u == pResource->iSourceMaterialProfile || 4057u == pResource->iSourceMaterialProfile ||
		4268u == pResource->iSourceMaterialProfile;

	if (341u == pResource->iSourceMaterialProfile || 361u == pResource->iSourceMaterialProfile || bArtistWorldToLocal)
	{
		// Native FMaterialShaderParameters binds BatchElement.WorldToLocal.
		// The batch uses emitter space only for local-space particles; Playback
		// carries that exact transform separately from the billboard instance.
		const matrix_t EmitterWorld = XMLoadFloat4x4(&Particles.front().SourceEmitterWorld);
		const f32_t Determinant = XMVectorGetX(XMMatrixDeterminant(EmitterWorld));

		if (!std::isfinite(Determinant) || std::abs(Determinant) <= 0.00000001f)
		{
			return Fail_RenderOperation("Native particle emitter transform is singular.", E_INVALIDARG, true);
		}

		const matrix_t ClientToSource = XMMatrixRotationX(XM_PIDIV2);
		float4x4_t SourceInverse{};

		XMStoreFloat4x4(
			&SourceInverse,
			XMMatrixTranspose(ClientToSource) * XMMatrixInverse(nullptr, EmitterWorld) * ClientToSource);

		const f32_t* Values = &SourceInverse._11;

		if (!std::all_of(
				Values,
				Values + 12u,
				[](f32_t Value)
				{
					return std::isfinite(Value);
				}))
		{
			return Fail_RenderOperation("Native particle inverse is non-finite.", E_INVALIDARG, true);
		}

		const char* const WorldToLocalUniform =
			bArtistWorldToLocal ? "g_ArtistSourceWorldToLocal" : "g_SDSourceWorldToLocal";

		hResult = pDrawShader->Bind_RawValue(WorldToLocalUniform, Values, sizeof(float4_t) * 3u);

		if (FAILED(hResult))
		{
			return Fail_RenderOperation("Native particle WorldToLocal binding failed.", hResult, true);
		}
	}

	if (2360u == pResource->iSourceMaterialProfile || 2873u == pResource->iSourceMaterialProfile ||
		4275u == pResource->iSourceMaterialProfile)
	{
		// ParticleMacroUV is centred on the source ParticleSystem occurrence,
		// even when its already-spawned particles simulate in world space.
		const auto& Macro = Particles.front();
		const auto* View = CGameInstance::Get().Get_Transform(D3DTS::VIEW);

		const auto* Projection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

		if (!Macro.bSourceMacroUV || !View || !Projection || !std::isfinite(Macro.fSourceMacroUVWorldRadius) ||
			Macro.fSourceMacroUVWorldRadius <= 0.f)
		{
			return Fail_RenderOperation("Source ParticleMacroUV occurrence input is unavailable.", E_INVALIDARG, true);
		}

		const vector_t Centre = XMVectorSet(
			Macro.vSourceMacroUVWorldCenter.x,
			Macro.vSourceMacroUVWorldCenter.y,
			Macro.vSourceMacroUVWorldCenter.z,
			1.f);
		const vector_t ViewCentre = XMVector4Transform(Centre, XMLoadFloat4x4(View));
		const matrix_t Project = XMLoadFloat4x4(Projection);
		const vector_t Clip = XMVector4Transform(ViewCentre, Project);
		const vector_t Right =
			XMVector4Transform(ViewCentre + XMVectorSet(Macro.fSourceMacroUVWorldRadius, 0.f, 0.f, 0.f), Project);
		const vector_t Up =
			XMVector4Transform(ViewCentre + XMVectorSet(0.f, Macro.fSourceMacroUVWorldRadius, 0.f, 0.f), Project);
		const f32_t W = XMVectorGetW(Clip), RightW = XMVectorGetW(Right), UpW = XMVectorGetW(Up);

		if (!std::isfinite(W) || !std::isfinite(RightW) || !std::isfinite(UpW))
		{
			return Fail_RenderOperation("Source ParticleMacroUV projection is non-finite.", E_INVALIDARG, true);
		}

		// A centre on the camera plane has no finite screen-space UV frame.
		// Skip this draw until it projects; do not poison the remaining Effect.
		// 판단 5. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (std::abs(W) < 0.000001f || std::abs(RightW) < 0.000001f || std::abs(UpW) < 0.000001f)
		{
			return S_FALSE;
		}

		const f32_t X = XMVectorGetX(Clip) / W, Y = XMVectorGetY(Clip) / W;
		const f32_t RadiusX = std::abs(XMVectorGetX(Right) / RightW - X);
		const f32_t RadiusY = std::abs(XMVectorGetY(Up) / UpW - Y);

		if (!std::isfinite(RadiusX) || !std::isfinite(RadiusY) || RadiusX < 0.000001f || RadiusY < 0.000001f)
		{
			return Fail_RenderOperation("Source ParticleMacroUV projected radius is invalid.", E_INVALIDARG, true);
		}

		// Native PS adds 0.5 after this scale. NDC is +Y up; texture V is down.
		const float4_t MacroUV = {X, Y, 0.5f / RadiusX, -0.5f / RadiusY};
		hResult = pDrawShader->Bind_RawValue("g_ArtistSourceMacroUV", &MacroUV, sizeof(MacroUV));

		if (FAILED(hResult))
		{
			return Fail_RenderOperation("Source ParticleMacroUV binding failed.", hResult, true);
		}
	}

	hResult =
		Bind_Common(pDrawShader, Source, CommonColor, LocalTime, Normalized, *pResource, 1.f, nullptr, pShaderProgram);

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Particle common/material shader bind failed.", hResult);
	}

	// Only this already-existing native particle shader group admits the mask.
	// Reset on every draw in the group so an unmasked neighbour cannot inherit it.
	const bool_t bOwnerMaskShader = pShaderProgram && pShaderProgram->eFamily == EFFECT_SHADER_FAMILY::ARTIST &&
									pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE &&
									pShaderProgram->iFirstProfile == 3136u;
	const auto& OwnerMask = Source.Detail.Sprite.OwnerRadialMask;

	if (OwnerMask.bEnabled && (!bOwnerMaskShader || !OwnerMask.Is_Valid() || !Is_EffectOwnerRadialMaskCarrier(Source)))
	{
		return Fail_RenderOperation("Particle radial mask carrier is invalid.", E_INVALIDARG, true);
	}

	if (bOwnerMaskShader)
	{
		const uint32_t Enabled = OwnerMask.bEnabled ? 1u : 0u;
		float4x4_t WorldToMask{};

		XMStoreFloat4x4(&WorldToMask, XMMatrixIdentity());

		if (Enabled &&
			!Build_EffectOwnerRadialMaskInverse(Frame.RootWorld, Get_StagedDocument().ParticleSystem, WorldToMask))
		{
			return Fail_RenderOperation("Particle radial mask transform is invalid.", E_INVALIDARG, true);
		}

		const float4_t Mask = {OwnerMask.vCenterXZ.x, OwnerMask.vCenterXZ.y, OwnerMask.fRadius, OwnerMask.fFeather};

		if (FAILED(pDrawShader->Bind_RawValue("g_EffectOwnerRadialMaskEnabled", &Enabled, sizeof(Enabled))) ||
			FAILED(pDrawShader->Bind_Matrix("g_EffectWorldToOwnerMask", &WorldToMask)) ||
			FAILED(pDrawShader->Bind_RawValue("g_EffectOwnerRadialMask", &Mask, sizeof(Mask))))
		{
			return Fail_RenderOperation("Particle radial mask binding failed.", E_FAIL, true);
		}
	}

	ComPtr<ID3D11ShaderResourceView> SourceSceneDepth;

	if (pResource->bSourceRequiresSceneDepth ||
		(pResource->iSourceMaterialProfile >= 320u && pResource->iSourceMaterialProfile <= 323u) ||
		43u == pResource->iSourceMaterialProfile ||
		(pResource->iSourceMaterialProfile >= 44u && pResource->iSourceMaterialProfile <= 76u) ||
		(pResource->iSourceMaterialProfile >= 80u && pResource->iSourceMaterialProfile <= 205u) ||
		(pResource->iSourceMaterialProfile >= 208u && pResource->iSourceMaterialProfile <= 263u ||
		 (pResource->iSourceMaterialProfile >= 277u && pResource->iSourceMaterialProfile <= 280u)))
	{
		SourceSceneDepth = CGameInstance::Get().Get_RT_SRV(TEXT("Target_Depth"));

		if (nullptr == SourceSceneDepth)
		{
			return Fail_RenderOperation("Slice scene-depth input is unavailable.", E_FAIL, true);
		}
	}

	ComPtr<ID3D11ShaderResourceView> SourceSceneColor;

	if (69u == pResource->iSourceMaterialProfile || pResource->bSourceRequiresSceneColor)
	{
		SourceSceneColor = CGameInstance::Get().Get_RT_SRV(TEXT("Target_EffectSceneColor"));

		if (nullptr == SourceSceneColor)
		{
			return Fail_RenderOperation("Native V sprite scene-color input is unavailable.", E_FAIL, true);
		}
	}

	hResult = pDrawShader->Bind_Texture("g_EffectSceneColorTexture", SourceSceneColor);

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Native V sprite scene-color binding failed.", hResult, true);
	}

	const auto SourceSceneBloom =
		SourceSceneColor ? CGameInstance::Get().Get_RT_SRV(TEXT("Target_EffectSceneBloom")) : nullptr;

	if ((SourceSceneColor && !SourceSceneBloom) ||
		FAILED(pDrawShader->Bind_Texture("g_EffectSceneBloomTexture", SourceSceneBloom)))
	{
		return Fail_RenderOperation("Native sprite scene bloom binding failed.", E_FAIL, true);
	}

	// Clear the FX resource on other sprite families as well.
	hResult = pDrawShader->Bind_Texture("g_EffectSceneDepthTexture", SourceSceneDepth);

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Slice scene-depth shader binding failed.", hResult, true);
	}

	if (nullptr == pMaterialProgramBinding)
	{
		iPass = Select_Pass(Resolve_ArtistSpriteRenderProfile(Source));
	}

	if (UINT32_MAX == iPass)
	{
		return Fail_RenderOperation("Particle render-profile pass is invalid.", E_INVALIDARG, true);
	}

	hResult = pDrawShader->Begin(iPass);

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Particle shader pass apply failed.", hResult);
	}

	if (nullptr != pMaterialProgramBinding)
	{
#if defined(_DEBUG) || defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
		if (!Validate_ActualMaterialAdapterPipeline(m_pContext.Get(), pMaterialProgramBinding->Adapter, iPass))
		{
			return Fail_RenderOperation("Bound Sprite material adapter actual pass/state/MRT changed.", E_FAIL, true);
		}
#endif
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
		Record_TestCompiledAdapterPipelineValidation();
#endif
	}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	Record_TestShaderPassApplication();
#endif
	PIXEL_SHADER_SAMPLER_SCOPE SamplerScope(m_pContext.Get());

	if ((0u != pResource->iRuntimeMaterialV2Enabled && 0u != pResource->iRuntimeMaterialV2TextureLaneCount) ||
		0u != pResource->iArtistVisualV4Opcode || 0u != pResource->iStandardColorV1Enabled)
	{
		const size_t iSamplerCount = static_cast<size_t>(
			0u != pResource->iStandardColorV1Enabled
				? pResource->StandardColorV1Header[2u]
				: (0u != pResource->iRuntimeMaterialV2Enabled ? pResource->iRuntimeMaterialV2TextureLaneCount
															  : std::popcount(pResource->iArtistVisualV4TextureMask)));

		if (iSamplerCount > pResource->RuntimeMaterialV2Samplers.size() ||
			!SamplerScope.Apply(
				span<const ComPtr<ID3D11SamplerState>>(pResource->RuntimeMaterialV2Samplers.data(), iSamplerCount)))
		{
			return Fail_RenderOperation(
				"Particle typed material sampler apply failed.",
				E_FAIL,
				SamplerScope.Was_LastFailureContractInvalid());
		}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
		Record_TestSamplerBinding();
#endif
	}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	Record_TestDrawSelection(EFFECT_GPU_RENDER_CARRIER::SPRITE_INSTANCE, iPass);
#endif
	optional<CReconstructedPipelineStateGuard> NativeOneLayerGuard;

	if (nullptr != pResource->pNativeOneLayerBlend)
	{
		NativeOneLayerGuard.emplace(m_pContext.Get());

		const FLOAT BlendFactor[4]{};

		m_pContext->OMSetBlendState(pResource->pNativeOneLayerBlend.Get(), BlendFactor, 0xffffffffu);
	}

	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Sprite.DrawSubmission");
		hResult = m_pParticleBuffer->Render();
	}

	if (S_OK != hResult)
	{
		return Fail_RenderOperation("Particle instance-buffer draw failed.", hResult);
	}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	Record_TestVIBufferBinding();
	Record_TestIssuedDraw(span<const Engine::VTXEFFECT_PARTICLE>(Instances.data(), Instances.size()));
#endif
	return S_OK;
}
NS_END

NS_BEGIN(EffectDocumentRendererParticlesPrivate)
// Effect_DocumentRenderer_Particles.cpp의 Native_RibbonCurveSettings에서 enabled·maxSubdivisions 필드에 값을 기록한다.
// Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Trails에서 enabled·sheetCount 값을 읽는다.
struct NATIVE_RIBBON_CURVE_SETTINGS final
{
	bool enabled = false;
	uint32_t maxSubdivisions = 25u;
	uint32_t sheetCount = 1u;
	float tangentTessellationScalar = 0.f;
};

// 호출 위치 · CEffectDocumentRenderer::Render_Trails
// result에 enabled, sheetCount, maxSubdivisions 값을 모아 결과로 반환한다.
NATIVE_RIBBON_CURVE_SETTINGS Native_RibbonCurveSettings(const Client::EFFECT_ELEMENT_DESC& element)
{
	NATIVE_RIBBON_CURVE_SETTINGS result;

	if (!element.SourceRecipe.bEnabled)
	{
		return result;
	}

	for (const auto& module : element.SourceRecipe.Modules)
	{
		// 판단 1. 이번 순회의 ID 기준은 element이다. module.strStableId 값이 다르면 이 항목을 건너뛴다.
		if (module.strStableId != element.RuntimeCarrier.strTypeDataModuleStableId ||
			module.strClassName != "particlemoduletypedataribbon")
		{
			continue;
		}

		if (std::any_of(
				module.Literals.begin(),
				module.Literals.end(),
				[](const auto& literal)
				{
					return literal.strPropertyPath == "benabled" &&
						   literal.eKind == Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN && !literal.bBoolean;
				}))
		{
			return result;
		}

		for (const auto& literal : module.Literals)
		{
			if (literal.eKind == Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN &&
				(literal.strPropertyPath == "btangentrecalculationeveryframe" ||
				 literal.strPropertyPath == "benableprevioustangentrecalculation"))
			{
				result.enabled = result.enabled || literal.bBoolean;
			}

			// 판단 2. literal.fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (literal.eKind != Client::EFFECT_SOURCE_LITERAL_KIND::NUMBER || !std::isfinite(literal.fNumber))
			{
				continue;
			}

			if (literal.strPropertyPath == "sheetspertrail")
			{
				result.sheetCount = static_cast<uint32_t>(std::clamp(literal.fNumber, 1.0, 8.0));
			}

			if (literal.strPropertyPath == "maxtessellationbetweenparticles")
			{
				result.maxSubdivisions = static_cast<uint32_t>(std::clamp(literal.fNumber, 1.0, 25.0));
			}

			if (literal.strPropertyPath == "tangenttessellationscalar")
			{
				result.tangentTessellationScalar = static_cast<float>(std::clamp(literal.fNumber, 0.0, 25.0));
			}
		}

		break;
	}

	return result;
}

// Project interpolation of admitted source tangent flags, not recovered UE CPU code.
// Chord-length-limited Hermite tangents keep Bezier controls inside the segment's
// longitudinal slab, with lateral deviation bounded by one third of its length.
// A span larger than the existing tessellation budget stays linear; it cannot
// drag a neighbour's tangent across an unsampled loop seam or teleport.
// 호출 위치 · CEffectDocumentRenderer::Render_Trails
// chord 값을 인자 endTangent에 기록한다.
void Native_RibbonSegmentTangents(
	const span<const Client::EFFECT_EVALUATED_TRAIL_POINT> points,
	const size_t nextIndex,
	const float maxSampledSpan,
	DirectX::XMVECTOR& startTangent,
	DirectX::XMVECTOR& endTangent)
{
	const auto start = XMLoadFloat3(&points[nextIndex - 1u].vWorldPosition);
	const auto end = XMLoadFloat3(&points[nextIndex].vWorldPosition);
	const auto chord = end - start;
	startTangent = endTangent = chord;

	const float length = XMVectorGetX(XMVector3Length(chord));

	if (!std::isfinite(length) || length <= 1e-6f || length > maxSampledSpan)
	{
		return;
	}

	const auto direction = chord / length;
	const auto average = [direction, length, maxSampledSpan, chord](const XMVECTOR adjacent)
	{
		const float adjacentLength = XMVectorGetX(XMVector3Length(adjacent));

		// 판단 1. adjacentLength가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(adjacentLength) || adjacentLength <= 1e-6f || adjacentLength > maxSampledSpan)
		{
			return chord;
		}

		return (direction + adjacent / adjacentLength) * (0.5f * (std::min)(length, adjacentLength));
	};

	if (nextIndex >= 2u)
	{
		startTangent = average(start - XMLoadFloat3(&points[nextIndex - 2u].vWorldPosition));
	}

	// 판단 2. 1u를 points의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (nextIndex + 1u < points.size())
	{
		endTangent = average(XMLoadFloat3(&points[nextIndex + 1u].vWorldPosition) - end);
	}
}

// Keep one orientation along a centerline strip. Independently choosing the
// camera-facing cross product can exchange its two edges at a turn or when
// the camera crosses the tangent, creating a bow-tie between adjacent pairs.
// 호출 위치 · CEffectDocumentRenderer::Render_Trails
// 두 방향의 외적을 구한다. 계산 입력은 reference, tangent이다.
bool Resolve_TrailStripSide(
	const DirectX::XMVECTOR position,
	const DirectX::XMVECTOR previous,
	const DirectX::XMVECTOR next,
	const DirectX::XMVECTOR cameraPosition,
	const bool faceCamera,
	const bool hasPreviousSide,
	const DirectX::XMVECTOR previousSide,
	DirectX::XMVECTOR& side)
{
	XMVECTOR tangent;

	// 판단 1. XMVector3Cross도 tangent를 사용하므로 먼저 Normalize_Safe의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Normalize_Safe(next - previous, tangent) && !Normalize_Safe(next - position, tangent) &&
		!Normalize_Safe(position - previous, tangent))
	{
		return false;
	}

	const auto up = XMVectorSet(0.f, 1.f, 0.f, 0.f);
	const auto reference = faceCamera ? cameraPosition - position : up;

	if (!Normalize_Safe(XMVector3Cross(reference, tangent), side))
	{
		// At the view/tangent singularity keep the preceding strip plane when
		// possible, then use a finite perpendicular axis for the first pair.
		if (!hasPreviousSide ||
			!Normalize_Safe(previousSide - tangent * XMVectorGetX(XMVector3Dot(previousSide, tangent)), side))
		{
			if (!Normalize_Safe(XMVector3Cross(up, tangent), side) &&
				!Normalize_Safe(XMVector3Cross(XMVectorSet(1.f, 0.f, 0.f, 0.f), tangent), side))
			{
				return false;
			}
		}
	}

	if (hasPreviousSide && XMVectorGetX(XMVector3Dot(side, previousSide)) < 0.f)
	{
		side = -side;
	}

	return true;
}

// Stabilized UV edges can invert a triangle at a reversal. Keep the existing
// clockwise front-face convention for one-sided camera-facing materials.
// 호출 위치 · CEffectDocumentRenderer::Render_Trails
// 두 방향의 내적을 구한다. 계산 입력은 XMVector3Cross(b - a, c - a), cameraPosition - a이다.
bool Trail_TriangleNeedsWindingFlip(
	const DirectX::XMVECTOR a,
	const DirectX::XMVECTOR b,
	const DirectX::XMVECTOR c,
	const DirectX::XMVECTOR cameraPosition)
{
	return XMVectorGetX(XMVector3Dot(XMVector3Cross(b - a, c - a), cameraPosition - a)) > 0.f;
}

NS_END

using namespace EffectDocumentRendererParticlesPrivate;

NS_BEGIN(Client)
// 직접 호출 · CEffectDocumentRenderer::Render_CompositionPhase(Effect_DocumentRenderer_Rendering.cpp)
// 셰이더의 "g_CameraPosition", "g_TrailSourceUVTransform", "g_WorldMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다. TrailCameraPosition는 "g_CameraPosition"에 전달한다.
HRESULT CEffectDocumentRenderer::Render_Trails(
	const EFFECT_EVALUATED_FRAME& Frame, const span<const EFFECT_EVALUATED_TRAIL> Trails)
{
	// 판단 1. Trails에서 처리할 원소가 하나도 없을 때 반환할 값은 S_FALSE이다. 이 경우 순회를 시작할 필요가 없다.
	if (Trails.empty())
	{
		return S_FALSE;
	}

	// Engine::CProfilerScope trailRenderProfile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Trail.Render");
	bool_t bSubmitted = false;
	const vector_t CameraPosition = XMLoadFloat4(CGameInstance::Get().Get_CamPosition());

	for (const EFFECT_EVALUATED_TRAIL& Trail : Trails)
	{
		const bool_t bBakedEdgeHistory = Trail.EdgePairs.size() >= 2u;

		// 판단 2. Trail.pElement의 멤버 strElementId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == Trail.pElement || (!bBakedEdgeHistory && Trail.Points.size() < 2u))
		{
			continue;
		}

		if (bBakedEdgeHistory && !Trail.Points.empty())
		{
			return Fail_RenderOperation("Trail carries both centerline and baked-edge geometry.", E_INVALIDARG, true);
		}

		const ELEMENT_RESOURCE* pResource = Find_Resource(Trail.pElement->strElementId);

		// 판단 3. pResource의 멤버 bSourceMaterialFallbackBlocked에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pResource)
		{
			return Fail_RenderOperation("Trail resource contract is missing.", E_FAIL, true);
		}

		if (pResource->bSourceMaterialFallbackBlocked || pResource->bOccurrenceVisualSuppressed)
		{
			continue;
		}

		const bool_t bRuntimeMaterialV2Ribbon =
			0u != pResource->iRuntimeMaterialV2Enabled &&
			(9u == pResource->iRuntimeMaterialV2Opcode || 20u == pResource->iRuntimeMaterialV2Opcode);
		const bool_t bRibbonLiquid01ParentDefault =
			bRuntimeMaterialV2Ribbon && 20u == pResource->iRuntimeMaterialV2Opcode;
		const bool_t bStandardColorV1 = 0u != pResource->iStandardColorV1Enabled;
		const bool_t bTypedArtistRibbon = bRuntimeMaterialV2Ribbon && !bBakedEdgeHistory;
		const bool_t bFlowRibbon01 = 35u == pResource->iSourceMaterialProfile && !bBakedEdgeHistory;
		const auto* SourceTrailProgram =
			Find_ArtistProgram(Trail.pElement->Material.SourceMaterial.strRuntimeShaderProfileId);
		const bool_t bSourceBeam =
			SourceTrailProgram && SourceTrailProgram->strRendererShape == "beam" &&
			Trail.pElement->RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1;
		const bool_t bKoukuNativeRibbon =
			!bBakedEdgeHistory &&
			(bSourceBeam ||
			 (SourceTrailProgram && SourceTrailProgram->strRendererShape == "ribbon" &&
			  Trail.pElement->RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1));
		const bool_t bTypedSourceRibbon = bTypedArtistRibbon || bFlowRibbon01 || bKoukuNativeRibbon;
		const auto Curve = bKoukuNativeRibbon && !bSourceBeam && SourceTrailProgram &&
								   SourceTrailProgram->iProfileIndex == pResource->iSourceMaterialProfile &&
								   SourceTrailProgram->iProfileIndex >= 2304u
							   ? Native_RibbonCurveSettings(*Trail.pElement)
							   : NATIVE_RIBBON_CURVE_SETTINGS{};

		if (Curve.enabled && Trail.Points.size() > 512u)
		{
			return Fail_RenderOperation("Native Ribbon exceeds its control-point limit.", E_INVALIDARG, true);
		}

		if (35u == pResource->iSourceMaterialProfile && bBakedEdgeHistory)
		{
			return Fail_RenderOperation(
				"FlowRibbon01 cannot consume baked-edge AnimationTrail geometry.",
				E_INVALIDARG,
				true);
		}

		if (0u != pResource->iRuntimeMaterialV2Enabled && !bRuntimeMaterialV2Ribbon)
		{
			return Fail_RenderOperation("Trail RuntimeMaterialV2 opcode is invalid.", E_INVALIDARG, true);
		}

		const f32_t fTilingDistance = Trail.pElement->Detail.Trail.fTilingDistanceWorldUnits;
		const f32_t fTessellationStep = Trail.pElement->Detail.Trail.fDistanceTessellationStepWorldUnits;
		constexpr f32_t ARTIST_RIBBON_TILING_DISTANCE = 6.f;
		constexpr f32_t RIBBON_LIQUID_TILING_DISTANCE = 3.f;
		constexpr f32_t ARTIST_RIBBON_TESSELLATION_STEP = 0.05f;
		constexpr uint32_t ARTIST_RIBBON_MAX_SUBDIVISIONS = 25u;
		const f32_t fExpectedTypedTilingDistance =
			bRibbonLiquid01ParentDefault ? RIBBON_LIQUID_TILING_DISTANCE : ARTIST_RIBBON_TILING_DISTANCE;

		if (bTypedArtistRibbon && (!std::isfinite(fTilingDistance) || !std::isfinite(fTessellationStep) ||
								   std::abs(fTilingDistance - fExpectedTypedTilingDistance) > 1e-6f ||
								   std::abs(fTessellationStep - ARTIST_RIBBON_TESSELLATION_STEP) > 1e-6f))
		{
			return Fail_RenderOperation("Trail typed tiling/tessellation contract is invalid.", E_INVALIDARG, true);
		}

		if (!bSourceBeam && (bFlowRibbon01 || bKoukuNativeRibbon) &&
			(!std::isfinite(fTilingDistance) || fTilingDistance < 0.f || !std::isfinite(fTessellationStep) ||
			 fTessellationStep < 0.f))
		{
			return Fail_RenderOperation("FlowRibbon01 tiling/tessellation contract is invalid.", E_INVALIDARG, true);
		}

		vector<EFFECT_EVALUATED_TRAIL_POINT>& TessellatedPoints = m_TrailPointScratch;
		TessellatedPoints.clear();
		span<const EFFECT_EVALUATED_TRAIL_POINT> RenderPoints(Trail.Points.data(), Trail.Points.size());

		if (bTypedSourceRibbon)
		{
			const auto ValidatePoint =
				[pResource, &Trail, bFlowRibbon01, bKoukuNativeRibbon, bRibbonLiquid01ParentDefault](
					const EFFECT_EVALUATED_TRAIL_POINT& Point)
			{
				const uint32_t iColorMask = Point.iSourceColorComponentMask & 0x0fu;
				const uint32_t iDynamicMask = Point.iDynamicParameterComponentMask & 0x0fu;
				const bool_t bArtistCarrierContract =
					Trail.pElement->SourceRecipe.bEnabled && !bRibbonLiquid01ParentDefault
						? (iColorMask == 0x08u && iDynamicMask == 0x0fu)
						: ((iColorMask & pResource->iRuntimeMaterialV2ParticleColorConsumedMask) ==
							   pResource->iRuntimeMaterialV2ParticleColorConsumedMask &&
						   (iDynamicMask & pResource->iRuntimeMaterialV2DynamicConsumedMask) ==
							   pResource->iRuntimeMaterialV2DynamicConsumedMask);
				const bool_t bKoukuCarrierContract = iColorMask == 0x0fu && iDynamicMask == 0x0fu &&
													 std::isfinite(Point.fSourceWidth) && Point.fSourceWidth >= 0.f;
				const bool_t bFlowCarrierContract = iColorMask == 0x0fu && iDynamicMask == 0x0fu &&
													std::abs(Point.vSourceColor.x - Point.vSourceColor.y) <= 1e-4f &&
													std::abs(Point.vSourceColor.x - Point.vSourceColor.z) <= 1e-4f &&
													std::abs(Point.vDynamicParameter.x - 0.02f) <= 1e-5f &&
													std::abs(Point.vDynamicParameter.y - 1.f) <= 1e-5f &&
													std::isfinite(Point.fSourceWidth) && Point.fSourceWidth >= 0.f;

				return (bKoukuNativeRibbon ? bKoukuCarrierContract
						: bFlowRibbon01    ? bFlowCarrierContract
										   : bArtistCarrierContract) &&
					   std::isfinite(Point.vWorldPosition.x) && std::isfinite(Point.vWorldPosition.y) &&
					   std::isfinite(Point.vWorldPosition.z) && std::isfinite(Point.fNormalizedAge) &&
					   Point.fNormalizedAge >= 0.f && Point.fNormalizedAge < 1.f &&
					   std::isfinite(Point.fCumulativeDistance) && Point.fCumulativeDistance >= 0.f &&
					   std::isfinite(Point.vSourceColor.x) && std::isfinite(Point.vSourceColor.y) &&
					   std::isfinite(Point.vSourceColor.z) && std::isfinite(Point.vSourceColor.w) &&
					   std::isfinite(Point.vDynamicParameter.x) && std::isfinite(Point.vDynamicParameter.y) &&
					   std::isfinite(Point.vDynamicParameter.z) && std::isfinite(Point.vDynamicParameter.w);
			};

			if (!std::all_of(Trail.Points.begin(), Trail.Points.end(), ValidatePoint))
			{
				return Fail_RenderOperation("Trail typed point payload is invalid.", E_INVALIDARG, true);
			}
		}

		// Baked edge histories already own their geometry and carry no centerline.
		const bool_t bDistanceTessellated =
			!bBakedEdgeHistory && ((!bSourceBeam && bTypedSourceRibbon && fTessellationStep > 0.f) ||
								   (std::isfinite(fTilingDistance) && fTilingDistance > 0.f &&
									std::isfinite(fTessellationStep) && fTessellationStep > 0.f));

		if (bDistanceTessellated)
		{
			TessellatedPoints.reserve(1u + (Trail.Points.size() - 1u) * ARTIST_RIBBON_MAX_SUBDIVISIONS);
			TessellatedPoints.push_back(Trail.Points.front());

			for (size_t iPoint = 1u; iPoint < Trail.Points.size(); ++iPoint)
			{
				const EFFECT_EVALUATED_TRAIL_POINT& PreviousPoint = Trail.Points[iPoint - 1u];
				const EFFECT_EVALUATED_TRAIL_POINT& NextPoint = Trail.Points[iPoint];

				if (NextPoint.fCumulativeDistance + 1e-6f < PreviousPoint.fCumulativeDistance)
				{
					return Fail_RenderOperation("Trail cumulative distance is not monotonic.", E_INVALIDARG, true);
				}

				const vector_t PreviousPosition = XMLoadFloat3(&PreviousPoint.vWorldPosition);
				const vector_t NextPosition = XMLoadFloat3(&NextPoint.vWorldPosition);
				const f32_t fSegmentDistance = XMVectorGetX(XMVector3Length(NextPosition - PreviousPosition));

				if (!std::isfinite(fSegmentDistance))
				{
					return Fail_RenderOperation("Trail segment distance is non-finite.", E_INVALIDARG, true);
				}

				const uint32_t maxSubdivisions = Curve.enabled ? Curve.maxSubdivisions : ARTIST_RIBBON_MAX_SUBDIVISIONS;
				vector_t startTangent = NextPosition - PreviousPosition;
				vector_t endTangent = startTangent;
				f32_t tangentSubdivisions = 1.f;

				if (Curve.enabled)
				{
					Native_RibbonSegmentTangents(
						Trail.Points,
						iPoint,
						fTessellationStep * maxSubdivisions,
						startTangent,
						endTangent);

					const float bend = fSegmentDistance > 1e-6f
										   ? XMVectorGetX(XMVector3Length(startTangent - endTangent)) / fSegmentDistance
										   : 0.f;

					tangentSubdivisions += std::ceil(bend * Curve.tangentTessellationScalar);
				}

				const f32_t fSubdivisionCount = std::clamp(
					(std::max)(tangentSubdivisions,
							   static_cast<f32_t>(std::ceil(fSegmentDistance / fTessellationStep))),
					1.f,
					static_cast<f32_t>(maxSubdivisions));
				const uint32_t iSubdivisions = static_cast<uint32_t>(fSubdivisionCount);

				for (uint32_t iSubdivision = 1u; iSubdivision <= iSubdivisions; ++iSubdivision)
				{
					const f32_t fRatio = static_cast<f32_t>(iSubdivision) / static_cast<f32_t>(iSubdivisions);
					EFFECT_EVALUATED_TRAIL_POINT Point;

					// Preserve exact control points and their longitudinal UV distance.
					// Width, age, colour and dynamic lanes retain the existing interpolation.
					XMStoreFloat3(
						&Point.vWorldPosition,
						Curve.enabled
							? (iSubdivision == iSubdivisions
								   ? NextPosition
								   : XMVectorHermite(PreviousPosition, startTangent, NextPosition, endTangent, fRatio))
							: XMVectorLerp(PreviousPosition, NextPosition, fRatio));
					Point.fNormalizedAge = PreviousPoint.fNormalizedAge +
										   (NextPoint.fNormalizedAge - PreviousPoint.fNormalizedAge) * fRatio;
					Point.fCumulativeDistance =
						PreviousPoint.fCumulativeDistance +
						(NextPoint.fCumulativeDistance - PreviousPoint.fCumulativeDistance) * fRatio;
					Point.fSourceWidth =
						PreviousPoint.fSourceWidth + (NextPoint.fSourceWidth - PreviousPoint.fSourceWidth) * fRatio;
					XMStoreFloat4(
						&Point.vSourceColor,
						XMVectorLerp(
							XMLoadFloat4(&PreviousPoint.vSourceColor),
							XMLoadFloat4(&NextPoint.vSourceColor),
							fRatio));
					XMStoreFloat4(
						&Point.vDynamicParameter,
						XMVectorLerp(
							XMLoadFloat4(&PreviousPoint.vDynamicParameter),
							XMLoadFloat4(&NextPoint.vDynamicParameter),
							fRatio));
					Point.iSourceColorComponentMask =
						PreviousPoint.iSourceColorComponentMask & NextPoint.iSourceColorComponentMask;
					Point.iDynamicParameterComponentMask =
						PreviousPoint.iDynamicParameterComponentMask & NextPoint.iDynamicParameterComponentMask;
					TessellatedPoints.push_back(Point);
				}
			}

			RenderPoints = span<const EFFECT_EVALUATED_TRAIL_POINT>(TessellatedPoints.data(), TessellatedPoints.size());
		}

		// Submit each source sheet through the existing bounded trail buffer.
		for (uint32_t iSheet = 0u; iSheet < Curve.sheetCount; ++iSheet)
		{
			vector<Engine::VTXEFFECT_TRAIL>& Vertices = m_TrailVertexScratch;
			vector<uint32_t>& Indices = m_TrailIndexScratch;
			Vertices.clear();
			Indices.clear();

			const size_t iGeometryPointCount = bBakedEdgeHistory ? Trail.EdgePairs.size() : RenderPoints.size();

			if (Vertices.capacity() < iGeometryPointCount * 2u)
			{
				Vertices.reserve(iGeometryPointCount * 2u);
			}

			if (Indices.capacity() < (iGeometryPointCount - 1u) * 6u)
			{
				Indices.reserve((iGeometryPointCount - 1u) * 6u);
			}

			if (bBakedEdgeHistory)
			{
				for (size_t iPair = 0u; iPair < Trail.EdgePairs.size(); ++iPair)
				{
					const EFFECT_EVALUATED_TRAIL_EDGE_PAIR& Pair = Trail.EdgePairs[iPair];
					const EFFECT_EVALUATED_TRAIL_POINT& Point = Pair.Payload;
					const auto IsFinite3 = [](const float3_t& Value)
					{
						return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
					};

					if (!IsFinite3(Pair.vFirstEdgeWorld) || !IsFinite3(Pair.vControlPointWorld) ||
						!IsFinite3(Pair.vSecondEdgeWorld) || !std::isfinite(Point.fNormalizedAge) ||
						Point.fNormalizedAge < 0.f || Point.fNormalizedAge >= 1.f ||
						!std::isfinite(Point.fCumulativeDistance) || Point.fCumulativeDistance < 0.f)
					{
						return Fail_RenderOperation(
							"Baked-edge AnimationTrail geometry is invalid.",
							E_INVALIDARG,
							true);
					}

					if (bRuntimeMaterialV2Ribbon)
					{
						const uint32_t iColorMask = Point.iSourceColorComponentMask & 0x0fu;
						const uint32_t iDynamicMask = Point.iDynamicParameterComponentMask & 0x0fu;

						if ((iColorMask & pResource->iRuntimeMaterialV2ParticleColorConsumedMask) !=
								pResource->iRuntimeMaterialV2ParticleColorConsumedMask ||
							(iDynamicMask & pResource->iRuntimeMaterialV2DynamicConsumedMask) !=
								pResource->iRuntimeMaterialV2DynamicConsumedMask)
						{
							return Fail_RenderOperation(
								"Baked-edge AnimationTrail material carrier is incomplete.",
								E_INVALIDARG,
								true);
						}
					}

					const f32_t U =
						fTilingDistance > 0.f ? Point.fCumulativeDistance / fTilingDistance : static_cast<f32_t>(iPair);
					const bool bKoukuNativeTrail =
						SourceTrailProgram && SourceTrailProgram->iProfileIndex == pResource->iSourceMaterialProfile &&
						SourceTrailProgram->iProfileIndex >= 2304u;

					if (bKoukuNativeTrail && Point.iSourceColorComponentMask != 0x0fu)
					{
						return Fail_RenderOperation(
							"Kouku source trail color payload is incomplete.",
							E_INVALIDARG,
							true);
					}

					const float4_t Color = bKoukuNativeTrail ? Point.vSourceColor
										   : bRuntimeMaterialV2Ribbon
											   ? float4_t(1.f, 1.f, 1.f, Point.vSourceColor.w)
											   : float4_t(1.f, 1.f, 1.f, 1.f - Point.fNormalizedAge);

					Vertices.push_back({Pair.vFirstEdgeWorld, float2_t(U, 0.f), Color, Point.vDynamicParameter});
					Vertices.push_back({Pair.vSecondEdgeWorld, float2_t(U, 1.f), Color, Point.vDynamicParameter});
				}
			}

			const bool bStabilizeStrip = !bBakedEdgeHistory && !bSourceBeam && Trail.pElement->Detail.Trail.bFaceCamera;
			bool bPreviousCenterlinePair = false;
			vector_t PreviousSide = XMVectorZero();

			if (!bBakedEdgeHistory)
			{
				for (size_t iPoint = 0u; iPoint < RenderPoints.size(); ++iPoint)
				{
					const EFFECT_EVALUATED_TRAIL_POINT& Point = RenderPoints[iPoint];

					if (bTypedSourceRibbon)
					{
						const uint32_t iColorMask = Point.iSourceColorComponentMask & 0x0fu;
						const uint32_t iDynamicMask = Point.iDynamicParameterComponentMask & 0x0fu;
						const bool_t bArtistCarrierContract =
							Trail.pElement->SourceRecipe.bEnabled && !bRibbonLiquid01ParentDefault
								? (iColorMask == 0x08u && iDynamicMask == 0x0fu)
								: ((iColorMask & pResource->iRuntimeMaterialV2ParticleColorConsumedMask) ==
									   pResource->iRuntimeMaterialV2ParticleColorConsumedMask &&
								   (iDynamicMask & pResource->iRuntimeMaterialV2DynamicConsumedMask) ==
									   pResource->iRuntimeMaterialV2DynamicConsumedMask);
						const bool_t bKoukuCarrierContract = iColorMask == 0x0fu && iDynamicMask == 0x0fu &&
															 std::isfinite(Point.fSourceWidth) &&
															 Point.fSourceWidth >= 0.f;
						const bool_t bFlowCarrierContract =
							iColorMask == 0x0fu && iDynamicMask == 0x0fu && std::isfinite(Point.fSourceWidth) &&
							Point.fSourceWidth >= 0.f &&
							std::abs(Point.vSourceColor.x - Point.vSourceColor.y) <= 1e-4f &&
							std::abs(Point.vSourceColor.x - Point.vSourceColor.z) <= 1e-4f &&
							std::abs(Point.vDynamicParameter.x - 0.02f) <= 1e-5f &&
							std::abs(Point.vDynamicParameter.y - 1.f) <= 1e-5f;

						if (!(bKoukuNativeRibbon ? bKoukuCarrierContract
							  : bFlowRibbon01    ? bFlowCarrierContract
												 : bArtistCarrierContract) ||
							!std::isfinite(Point.fCumulativeDistance) || Point.fCumulativeDistance < 0.f ||
							!std::isfinite(Point.vSourceColor.w) || !std::isfinite(Point.vDynamicParameter.x) ||
							!std::isfinite(Point.vDynamicParameter.y) || !std::isfinite(Point.vDynamicParameter.z) ||
							!std::isfinite(Point.vDynamicParameter.w))
						{
							return Fail_RenderOperation(
								"Trail tessellated point payload is invalid.",
								E_INVALIDARG,
								true);
						}
					}

					const vector_t Position = XMLoadFloat3(&Point.vWorldPosition);
					const vector_t Previous =
						XMLoadFloat3(&RenderPoints[iPoint > 0u ? iPoint - 1u : iPoint].vWorldPosition);
					const vector_t Next = XMLoadFloat3(
						&RenderPoints[iPoint + 1u < RenderPoints.size() ? iPoint + 1u : iPoint].vWorldPosition);
					vector_t Side;
					bool bSideResolved = false;

					if (bStabilizeStrip)
					{
						bSideResolved = Resolve_TrailStripSide(
							Position,
							Previous,
							Next,
							CameraPosition,
							true,
							bPreviousCenterlinePair,
							PreviousSide,
							Side);
					}
					else
					{
						// Beams and authored ground-facing strips keep their original plane.
						vector_t Tangent;

						if (Normalize_Safe(Next - Previous, Tangent))
						{
							if (Trail.pElement->Detail.Trail.bFaceCamera)
							{
								bSideResolved =
									Normalize_Safe(XMVector3Cross(CameraPosition - Position, Tangent), Side);
							}
							else
							{
								bSideResolved =
									Normalize_Safe(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), Tangent), Side) ||
									Normalize_Safe(XMVector3Cross(XMVectorSet(1.f, 0.f, 0.f, 0.f), Tangent), Side);
							}
						}
					}

					if (!bSideResolved)
					{
						// Do not bridge an omitted degenerate interval with a large quad.
						bPreviousCenterlinePair = false;
						continue;
					}

					const f32_t Age = Point.fNormalizedAge;
					const f32_t Width =
						(bFlowRibbon01 || bKoukuNativeRibbon)
							? Point.fSourceWidth
							: Trail.pElement->Detail.Trail.fStartWidth +
								  (Trail.pElement->Detail.Trail.fEndWidth - Trail.pElement->Detail.Trail.fStartWidth) *
									  Age;
					vector_t SheetAxis = XMVectorZero();

					// 판단 4. XMQuaternionRotationNormal도 SheetAxis를 사용하므로 먼저 Normalize_Safe의 결과를 확인한다. 이 항목은 건너뛴다.
					if (Curve.sheetCount > 1u && !Normalize_Safe(Next - Previous, SheetAxis))
					{
						bPreviousCenterlinePair = false;
						continue;
					}

					const f32_t U = fTilingDistance > 0.f ? Point.fCumulativeDistance / fTilingDistance
														  : static_cast<f32_t>(iPoint);
					const float4_t Color = bKoukuNativeRibbon ? Point.vSourceColor
										   : bFlowRibbon01
											   ? float4_t(
													 Point.vSourceColor.x,
													 Point.vDynamicParameter.z,
													 Point.vDynamicParameter.w,
													 Point.vSourceColor.w)
											   : (bTypedArtistRibbon ? float4_t(1.f, 1.f, 1.f, Point.vSourceColor.w)
																	 : float4_t(1.f, 1.f, 1.f, 1.f - Age));
					// A strip repeats after pi radians; each sheet keeps its own indices.
					{
						const uint32_t sheet = iSheet;
						const vector_t SheetSide =
							sheet == 0u
								? Side
								: XMVector3Rotate(
									  Side,
									  XMQuaternionRotationNormal(
										  SheetAxis,
										  XM_PI * static_cast<float>(sheet) / static_cast<float>(Curve.sheetCount)));
						const vector_t HalfSide = SheetSide * (Width * 0.5f);
						const uint32_t Current = static_cast<uint32_t>(Vertices.size());
						Vertices.push_back(
							{To_Float3(Position - HalfSide), float2_t(U, 0.f), Color, Point.vDynamicParameter});
						Vertices.push_back(
							{To_Float3(Position + HalfSide), float2_t(U, 1.f), Color, Point.vDynamicParameter});

						if (bPreviousCenterlinePair)
						{
							const uint32_t PreviousPair = Current - 2u;
							Indices.insert(
								Indices.end(),
								{PreviousPair, PreviousPair + 1u, Current, PreviousPair + 1u, Current + 1u, Current});
						}
					}
					PreviousSide = Side;
					bPreviousCenterlinePair = true;
				}
			}

			if (Vertices.size() < 4u)
			{
				continue;
			}

			const uint32_t iPairs = static_cast<uint32_t>(Vertices.size() / 2u);

			if (bBakedEdgeHistory)
			{
				for (uint32_t iPair = 0u; iPair + 1u < iPairs; ++iPair)
				{
					const uint32_t Base = iPair * 2u;
					Indices.insert(Indices.end(), {Base, Base + 1u, Base + 2u, Base + 1u, Base + 3u, Base + 2u});
				}
			}

			if (Indices.empty())
			{
				continue;
			}

			if (bStabilizeStrip &&
				(Trail.pElement->Material.eRenderProfile == EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ ||
				 Trail.pElement->Material.eRenderProfile == EFFECT_RENDER_PROFILE::ADDITIVE_ONE_SIDED_DEPTH_READ))
			{
				for (size_t iTriangle = 0u; iTriangle < Indices.size(); iTriangle += 3u)
				{
					if (Trail_TriangleNeedsWindingFlip(
							XMLoadFloat3(&Vertices[Indices[iTriangle]].vPosition),
							XMLoadFloat3(&Vertices[Indices[iTriangle + 1u]].vPosition),
							XMLoadFloat3(&Vertices[Indices[iTriangle + 2u]].vPosition),
							CameraPosition))
					{
						std::swap(Indices[iTriangle + 1u], Indices[iTriangle + 2u]);
					}
				}
			}

			HRESULT hResult = m_pTrailBuffer->Update_Geometry(
				span<const Engine::VTXEFFECT_TRAIL>(Vertices.data(), Vertices.size()),
				span<const uint32_t>(Indices.data(), Indices.size()));

			if (FAILED(hResult))
			{
				return Fail_RenderOperation("Trail geometry-buffer update failed.", hResult);
			}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
			Record_TestTrailGeometryUpload(span<const Engine::VTXEFFECT_TRAIL>(Vertices.data(), Vertices.size()));
#endif
			// Build separate finite coverage and distance-detail coordinates from
			// the final uploaded strip. Reviewed Guardian zero-tiling trails also
			// require normalized coverage; other zero-tiling programs keep their ABI.
			// Bind every draw so a different material cannot inherit this contract.
			float4_t SourceUVTransform{1.f, 0.f, 0.f, 0.f};
			const uint32_t sourceProfile = pResource->iSourceMaterialProfile;
			const bool guardianCoverage = sourceProfile == 3968u || sourceProfile == 3969u || sourceProfile == 4027u ||
										  sourceProfile == 4058u || sourceProfile == 4059u || sourceProfile == 4177u ||
										  sourceProfile == 4178u || sourceProfile == 4203u || sourceProfile == 4256u;

			if (guardianCoverage ||
				(fTilingDistance > 0.f && (sourceProfile == 2346u || sourceProfile == 2379u || sourceProfile == 2410u ||
										   sourceProfile == 2836u || sourceProfile == 3007u)))
			{
				const f32_t firstU = Vertices.front().vTexcoord.x;
				const f32_t spanU = Vertices.back().vTexcoord.x - firstU;

				if (!std::isfinite(firstU) || !std::isfinite(spanU) || spanU < 0.f)
				{
					return Fail_RenderOperation("Source Trail UV span is invalid.", E_INVALIDARG, true);
				}

				const f32_t inverseSpan = spanU > 1.e-6f ? 1.f / spanU : 0.f;
				SourceUVTransform = {inverseSpan, -firstU * inverseSpan, 1.f, 0.f};
			}

			const float4_t TrailCameraPosition = *CGameInstance::Get().Get_CamPosition();
			hResult =
				m_pTrailShader->Bind_RawValue("g_CameraPosition", &TrailCameraPosition, sizeof(TrailCameraPosition));

			if (FAILED(hResult))
			{
				return Fail_RenderOperation("Trail camera-position shader binding failed.", hResult);
			}

			hResult = m_pTrailShader->Bind_RawValue(
				"g_TrailSourceUVTransform",
				&SourceUVTransform,
				sizeof(SourceUVTransform));

			if (FAILED(hResult))
			{
				return Fail_RenderOperation("Trail source UV shader binding failed.", hResult);
			}

			const f32_t LocalTime =
				(std::max)(0.f, Frame.fSampleTimeSeconds - Trail.pElement->Detail.Timing.fStartDelaySeconds);
			const f32_t Normalized = std::clamp(LocalTime / Trail.pElement->Detail.Timing.fLifeTimeSeconds, 0.f, 1.f);
			float4x4_t Identity{};

			XMStoreFloat4x4(&Identity, XMMatrixIdentity());

			const EFFECT_COLOR_DESC CommonColor = Evaluate_CommonColor(*Trail.pElement, Normalized);
			hResult = m_pTrailShader->Bind_Matrix("g_WorldMatrix", &Identity);

			if (FAILED(hResult))
			{
				return Fail_RenderOperation("Trail shader bind failed: g_WorldMatrix.", hResult);
			}

			hResult = Bind_Common(m_pTrailShader, *Trail.pElement, CommonColor, LocalTime, Normalized, *pResource);

			if (FAILED(hResult))
			{
				return Fail_RenderOperation("Trail common/material shader bind failed.", hResult);
			}

			const uint32_t iPass = Select_Pass(Trail.pElement->Material.eRenderProfile);

			if (UINT32_MAX == iPass)
			{
				return Fail_RenderOperation("Trail render-profile pass is invalid.", E_INVALIDARG, true);
			}

			hResult = m_pTrailShader->Begin(iPass);

			if (FAILED(hResult))
			{
				return Fail_RenderOperation("Trail shader pass apply failed.", hResult);
			}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
			Record_TestShaderPassApplication();
#endif
			PIXEL_SHADER_SAMPLER_SCOPE SamplerScope(m_pContext.Get());

			if (bTypedArtistRibbon || bStandardColorV1)
			{
				const size_t iSamplerCount = static_cast<size_t>(
					bStandardColorV1 ? pResource->StandardColorV1Header[2u]
									 : pResource->iRuntimeMaterialV2TextureLaneCount);
				const size_t iExpectedRuntimeSamplerCount = bRibbonLiquid01ParentDefault ? 4u : 2u;

				if ((!bStandardColorV1 && iSamplerCount != iExpectedRuntimeSamplerCount) || iSamplerCount == 0u ||
					iSamplerCount > pResource->RuntimeMaterialV2Samplers.size() ||
					!SamplerScope.Apply(
						span<const ComPtr<ID3D11SamplerState>>(
							pResource->RuntimeMaterialV2Samplers.data(),
							iSamplerCount)))
				{
					return Fail_RenderOperation(
						"Trail typed material sampler apply failed.",
						E_FAIL,
						SamplerScope.Was_LastFailureContractInvalid());
				}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
				Record_TestSamplerBinding();
#endif
			}

			hResult = m_pTrailBuffer->Bind_Resources();

			if (S_OK != hResult)
			{
				return Fail_RenderOperation("Trail geometry-buffer bind failed.", hResult, true);
			}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
			Record_TestVIBufferBinding();
			Record_TestDrawSelection(EFFECT_GPU_RENDER_CARRIER::RIBBON_DYNAMIC_TRAIL, iPass);
#endif
			hResult = m_pTrailBuffer->Render();

			if (S_OK != hResult)
			{
				return Fail_RenderOperation("Trail geometry-buffer draw failed.", hResult);
			}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
			Record_TestIssuedDraw(span<const Engine::VTXEFFECT_TRAIL>(Vertices.data(), Vertices.size()));
#endif
			bSubmitted = true;
		}
	}

	return bSubmitted ? S_OK : S_FALSE;
}
NS_END
