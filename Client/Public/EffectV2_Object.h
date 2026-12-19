#pragma once

#include "Client_Defines.h"
#include "EffectV2_Target.h"
#include "GameObject.h"
#include "Presentation_Manager.h"
#include "VIBuffer_DynamicTrail.h"
#include "VIBuffer_ParticleRect.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
class CVIBuffer_Rect;
NS_END

NS_BEGIN(Client)

class CActorObject;
class CValtan;

class CEffectV2Object final : public CGameObject, public Engine::IPresentationProvider
{
public:
	enum class PIVOT_ROTATION : int32_t
	{
		BONE,
		TARGET_YAW,
		WORLD,
		END
	};

	enum class SHAPE : int32_t
	{
		MESH,
		SPRITE,
		PARTICLE,
		DECAL,
		TRAIL,
		SCREEN_POST,
		END
	};

	enum class SCREEN_POST_PROFILE : int32_t
	{
		ZOOM_BLUR,
		RGB_NOISE,
		FILM_NOISE,
		CHROMATIC_ABERRATION,
		TEXTURED_OVERLAY,
		END
	};

	enum class BLEND_MODE : int32_t
	{
		ALPHA,
		ADDITIVE,
		SOLID,
		MULTIPLY,
		END
	};

	enum class TEXTURE_INPUT : int32_t
	{
		BASE,
		NOISE,
		MASK,
		EMISSIVE,
		DISSOLVE,
		END
	};

	enum class COLOR_CLIP_CHANNEL : int32_t
	{
		RGB,
		ALPHA,
		END
	};

	enum class PARTICLE_SPAWN_SHAPE : int32_t
	{
		POINT,
		SPHERE,
		RING,
		BOX,
		END
	};

	enum class PARTICLE_VELOCITY_MODE : int32_t
	{
		FIXED,
		OUTWARD,
		CONE,
		END
	};

	enum class PARTICLE_ALIGNMENT : int32_t
	{
		CAMERA,
		VELOCITY,
		HORIZONTAL,
		END
	};

	enum class TRAIL_EDGE_MODE : int32_t
	{
		CENTERLINE_CAMERA,
		CENTERLINE_UP,
		LOCAL_OFFSET,
		END
	};

	// Effect_Tool_V2.cpp의 Draw_LerpTrack의 매개변수 형식으로 쓰인다.
	struct LERP_FLOAT3 final
	{
		// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update (반환값을 vVelocity에 저장)
		float3_t Evaluate(f32_t fLifeRatio) const;
		float3_t vStart = {0.f, 0.f, 0.f};
		float3_t vEnd = {0.f, 0.f, 0.f};
		bool_t bLerp = false;
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Spawn_Particle에서 지역 선언에 쓰는 형식이다.
	struct PARTICLE_PARAMS final
	{
		uint32_t iMaxParticles = 256u;
		f32_t fSpawnRate = 20.f;
		uint32_t iBurstCount = 0u;
		float2_t vLifetime = {0.5f, 1.f};
		PARTICLE_SPAWN_SHAPE eSpawnShape = PARTICLE_SPAWN_SHAPE::POINT;
		f32_t fSpawnRadius = 0.5f;
		f32_t fSpawnInnerRadius = 0.f;
		float3_t vSpawnExtents = {0.5f, 0.5f, 0.5f};
		f32_t fSpawnArcDegrees = 360.f;
		PARTICLE_VELOCITY_MODE eVelocityMode = PARTICLE_VELOCITY_MODE::CONE;
		float3_t vVelocityMin = {-0.5f, 1.f, -0.5f};
		float3_t vVelocityMax = {0.5f, 2.f, 0.5f};
		float2_t vSpeedRange = {1.f, 2.f};
		f32_t fConeAngleDegrees = 30.f;
		float3_t vAcceleration = {0.f, -1.f, 0.f};
		f32_t fDrag = 0.f;
		float2_t vSizeStart = {0.2f, 0.2f};
		float2_t vSizeEnd = {0.f, 0.f};
		float2_t vRotationRange = {0.f, 0.f};
		float2_t vSpinRange = {0.f, 0.f};
		float2_t vHueShiftRange = {0.f, 0.f};
		float4_t vColorStart = {1.f, 1.f, 1.f, 1.f};
		float4_t vColorEnd = {1.f, 1.f, 1.f, 0.f};
		PARTICLE_ALIGNMENT eAlignment = PARTICLE_ALIGNMENT::CAMERA;
		bool_t bLocalSpace = true;
		uint32_t iTileColumns = 1u;
		uint32_t iTileRows = 1u;
		bool_t bSubUVOverLife = true;
		uint32_t iRandomSeed = 1u;
		/* Mesh particles only (slots.mesh set on a Particle effect): random
		   per-axis start rotation and spin in degrees / degrees per second.
		   vSizeStart.x/vSizeEnd.x become the uniform scale over life. */
		float3_t vMeshRotationMin = {0.f, 0.f, 0.f};
		float3_t vMeshRotationMax = {0.f, 0.f, 0.f};
		float3_t vMeshSpinMin = {0.f, 0.f, 0.f};
		float3_t vMeshSpinMax = {0.f, 0.f, 0.f};
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Render_Decal에서 지역 선언에 쓰는 형식이다.
	struct DECAL_PARAMS final
	{
		float2_t vSize = {1.f, 1.f};
		f32_t fDepth = 0.5f;
		f32_t fEdgeFade = 0.f;
		f32_t fNormalCutoff = 0.5f;
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Update_Trail에서 지역 선언에 쓰는 형식이다.
	struct TRAIL_PARAMS final
	{
		uint32_t iMaxPoints = 64u;
		f32_t fPointLifetime = 0.35f;
		f32_t fSampleInterval = 1.f / 60.f;
		f32_t fMinDistance = 0.01f;
		f32_t fStartWidth = 0.2f;
		f32_t fEndWidth = 0.f;
		f32_t fTilingDistance = 0.f;
		TRAIL_EDGE_MODE eEdgeMode = TRAIL_EDGE_MODE::CENTERLINE_CAMERA;
		float3_t vEdgeOffset = {0.f, 1.f, 0.f};
		bool_t bFadeWithAge = true;
	};

	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail에서 지역 선언에 쓰는 형식이다.
	struct SCREEN_POST_PARAMS final
	{
		// CEffectV2Object::SCREEN_POST_PARAMS::Evaluate_Intensity에서 지역 선언에 쓰는 형식이다.
		struct INTENSITY_KEY final
		{
			f32_t fTimeSeconds = 0.f;
			f32_t fIntensity = 0.f;
		};

		// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::ScreenPost_Intensity
		// fTimeSeconds <= IntensityKeys.front().fTimeSeconds 조건이 맞는 경우 IntensityKeys.front().fIntensity를 반환한다.
		f32_t Evaluate_Intensity(const f32_t fTimeSeconds, const f32_t fLifeRatio) const
		{
			// 판단 1. IntensityKeys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (IntensityKeys.empty())
			{
				return (std::max)(0.f,
								  bIntensityLerp ? fIntensityStart + (fIntensityEnd - fIntensityStart) * fLifeRatio
												 : fIntensityStart);
			}
			if (fTimeSeconds <= IntensityKeys.front().fTimeSeconds)
			{
				return IntensityKeys.front().fIntensity;
			}
			for (size_t i = 1u; i < IntensityKeys.size(); ++i)
			{
				const INTENSITY_KEY& To = IntensityKeys[i];
				if (fTimeSeconds > To.fTimeSeconds)
				{
					continue;
				}
				const INTENSITY_KEY& From = IntensityKeys[i - 1u];
				f32_t fRatio = (fTimeSeconds - From.fTimeSeconds) / (To.fTimeSeconds - From.fTimeSeconds);
				if (bIntensitySmoothstep)
				{
					fRatio = fRatio * fRatio * (3.f - 2.f * fRatio);
				}
				return From.fIntensity + (To.fIntensity - From.fIntensity) * fRatio;
			}
			return IntensityKeys.back().fIntensity;
		}

		// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Submit_Presentation
		// fLifeRatio 값이 0.f 이하인 경우 vOverlayPositionStart를 반환한다.
		float2_t Evaluate_OverlayPosition(const f32_t fLifeRatio) const
		{
			if (fLifeRatio <= 0.f)
			{
				return vOverlayPositionStart;
			}
			if (fLifeRatio >= 1.f)
			{
				return vOverlayPositionEnd;
			}
			const float2_t* pFrom = &vOverlayPositionHold;
			const float2_t* pTo = &vOverlayPositionHold;
			f32_t fRatio = 0.f;
			if (fLifeRatio < fOverlayEnterEnd && fOverlayEnterEnd > 0.f)
			{
				pFrom = &vOverlayPositionStart;
				fRatio = fLifeRatio / fOverlayEnterEnd;
			}
			else if (fLifeRatio > fOverlayExitStart && fOverlayExitStart < 1.f)
			{
				pTo = &vOverlayPositionEnd;
				fRatio = (fLifeRatio - fOverlayExitStart) / (1.f - fOverlayExitStart);
			}
			return {pFrom->x + (pTo->x - pFrom->x) * fRatio, pFrom->y + (pTo->y - pFrom->y) * fRatio};
		}
		SCREEN_POST_PROFILE eProfile = SCREEN_POST_PROFILE::ZOOM_BLUR;
		f32_t fIntensityStart = 2.f;
		f32_t fIntensityEnd = 0.f;
		bool_t bIntensityLerp = true;
		vector<INTENSITY_KEY> IntensityKeys;
		bool_t bIntensitySmoothstep = false;
		f32_t fSecondaryIntensity = 0.f;
		f32_t fFrequency = 1.f;
		float4_t vTint = {1.f, 1.f, 1.f, 1.f};
		uint32_t iRandomSeed = 1u;
		float2_t vOverlayPositionStart = {0.5f, 0.5f};
		float2_t vOverlayPositionHold = {0.5f, 0.5f};
		float2_t vOverlayPositionEnd = {0.5f, 0.5f};
		float2_t vOverlayScale = {1.f, 1.f};
		f32_t fOverlayEnterEnd = 0.25f;
		f32_t fOverlayExitStart = 0.75f;
		f32_t fOverlayRotationDegrees = 0.f;
		bool_t bDisplaySpace = false; // Composite after scene tone mapping.
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Bind_ShaderResources에서 지역 선언에 쓰고, Effect_Tool_V2.cpp의 Draw_ColorTracks에서 매개변수로 받는다.
	struct PARAMS final
	{
		LERP_FLOAT3 Position;
		LERP_FLOAT3 Rotation;
		LERP_FLOAT3 Scale = {{1.f, 1.f, 1.f}, {1.f, 1.f, 1.f}, false};
		LERP_FLOAT3 Velocity;
		f32_t fOrbitRadius = 0.f;
		f32_t fOrbitDegreesPerSecond = 0.f;
		f32_t fOrbitStartDegrees = 0.f;
		float4_t vColorOffset = {0.f, 0.f, 0.f, 0.f};
		float4_t vColorOffsetEnd = {0.f, 0.f, 0.f, 0.f};
		bool_t bColorOffsetLerp = false;
		float4_t vColorMul = {1.f, 1.f, 1.f, 1.f};
		float4_t vColorMulEnd = {1.f, 1.f, 1.f, 0.f};
		bool_t bColorMulLerp = false;
		COLOR_CLIP_CHANNEL eColorClipChannel = COLOR_CLIP_CHANNEL::ALPHA;
		f32_t fColorClip = 0.f;
		f32_t fSectorStartDegrees = 0.f;
		f32_t fSectorDegrees = 0.f;
		f32_t fSectorSoftness = 0.f;
		float4_t vRimColor = {1.f, 1.f, 1.f, 1.f};
		f32_t fRimPower = 3.f;
		f32_t fRimIntensity = 0.f;
		f32_t fGhostAlpha = 0.f;
		f32_t fOutlineWidth = 0.f;
		float4_t vOutlineColor = {1.f, 1.f, 1.f, 1.f};
		f32_t fBloomIntensity = 1.f;
		// Independent of emissive texture gain; scales this surface's bloom RGB.
		f32_t fSceneBloomScale = 1.f;
		f32_t fDistortionIntensity = 0.f;
		float2_t vUVStart = {0.f, 0.f};
		float2_t vUVSpeed = {0.f, 0.f};
		float2_t vUVTileCount = {1.f, 1.f};
		f32_t fNoiseStrength = 0.f;
		f32_t fNoiseScale = 1.f;
		float2_t vNoisePan = {0.f, 0.f};
		f32_t fDissolveStart = 0.f;
		f32_t fDissolveInEnd = 0.f;
		f32_t fDissolveSoftness = 0.1f;
		bool_t bDissolveWarp = false;
		bool_t bMaskWarp = false;
		f32_t fAlphaInEnd = 0.f;
		f32_t fAlphaOutStart = 1.f;
		f32_t fScaleInEnd = 0.f;
		f32_t fScaleOutStart = 1.f;
		BLEND_MODE eBlend = BLEND_MODE::ADDITIVE;
		bool_t bBillboard = true;
		bool_t bDepthTest = true;
		f32_t fSoftFadeDistance = 0.f;
		f32_t fLifetime = 0.f;
		bool_t bLoop = true;
		f32_t fPlayRate = 1.f;
		f32_t fMeshPreScale = 0.01f;
		uint32_t iAnimationIndex = 0u;
		bool_t bAnimationLoop = true;
		bool_t bColorTexturesSRGB = true;
		PARTICLE_PARAMS Particle;
		DECAL_PARAMS Decal;
		TRAIL_PARAMS Trail;
		SCREEN_POST_PARAMS ScreenPost;
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Set_PartBase에서 지역 선언에 쓰는 형식이다.
	struct PART final
	{
		bool_t bVisible = true;
		string strBaseAssetId;
		ComPtr<ID3D11ShaderResourceView> pBaseView;
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Initialize에서 지역 선언에 쓰고, CEffectV2Object::Prewarm에서 매개변수로 받는다.
	struct DESC final : public GAMEOBJECT_DESC
	{
		// Process-local failure identity; not part of the authored document schema.
		string strDiagnosticEffectId;
		string strDiagnosticGroupId;
		SHAPE eShape = SHAPE::SPRITE;
		string strMeshAssetId;
		array<string, static_cast<size_t>(TEXTURE_INPUT::END)> TextureAssetIds;
		float4x4_t PivotWorld = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
		PARAMS Params;
		bool_t bParamsAuthored = false;
	};

private:
	// EffectV2_Object.cpp의 CEffectV2Object::Spawn_Particle에서 지역 선언에 쓰고, CEffectV2Object::Advance_ParticleClock에서 매개변수로 받는다.
	struct PARTICLE final
	{
		float3_t vPosition = {0.f, 0.f, 0.f};
		float3_t vVelocity = {0.f, 0.f, 0.f};
		double dAge = 0.0;
		f32_t fLifetime = 1.f;
		f32_t fRotationDegrees = 0.f;
		f32_t fSpinDegrees = 0.f;
		f32_t fHueShiftDegrees = 0.f;
		float3_t vMeshRotationDegrees = {0.f, 0.f, 0.f};
		float3_t vMeshSpinDegrees = {0.f, 0.f, 0.f};
	};

	// EffectV2_Object.cpp의 CEffectV2Object::Update_Trail에서 지역 선언에 쓰는 형식이다.
	struct TRAIL_POINT final
	{
		float3_t vCenter = {0.f, 0.f, 0.f};
		float3_t vEdge = {0.f, 0.f, 0.f};
		f32_t fAge = 0.f;
		f32_t fCumulativeDistance = 0.f;
	};

private:
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Clone
	CEffectV2Object(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CEffectV2Object();

public:
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Sample_ElapsedSeconds
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	virtual HRESULT Render() override;
	virtual HRESULT Submit_Presentation() override;
	// 이 V2 표현의 제출 실패를 해당 이펙트 단위로 격리할 수 있음을 표현 관리자에 알린다.
	// 가상 호출 경로 · CEffectV2Object::Is_PresentationFailureIsolated(EffectV2_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	virtual bool_t Is_PresentationFailureIsolated() const override
	{
		return true;
	}
	// 이 객체에 저장된 m_ePresentationFailureScope 값을 반환한다.
	// 가상 호출 경로 · CEffectV2Object::Get_PresentationFailureScope(EffectV2_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	virtual Engine::PRESENTATION_FAILURE_SCOPE Get_PresentationFailureScope() const override
	{
		return m_ePresentationFailureScope;
	}
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail
	f32_t ScreenPost_Intensity() const;

	/* Birth-time pivot in real seconds since this emitter began. It must
	   describe recorded/authored history, never the latest frame as a fallback. */
	using PIVOT_SAMPLER = function<bool_t(f32_t, float4x4_t&, string&)>;
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	// Sampler의 내용을 m_PivotSampler로 이동해 보관한다.
	void Set_PivotSampler(PIVOT_SAMPLER Sampler);
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	// 현재 m_bPivotSampleFailed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Has_PivotSampleFailure() const
	{
		return m_bPivotSampleFailed;
	}
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	bool_t Sample_ElapsedSeconds(f32_t fElapsedSeconds);
	// 소유 객체의 m_Params에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · Apply_ChildScale(EffectV2_Runtime.cpp)
	PARAMS& Params()
	{
		return m_Params;
	}
	// 소유 객체의 m_CreationDesc에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool_V2::Capture_PreviewDocument(Effect_Tool_V2.cpp)
	const DESC& Creation_Desc() const
	{
		return m_CreationDesc;
	}
	// 소유 객체의 m_PivotWorld에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CEffectV2Runtime::Update_Group(EffectV2_Runtime.cpp)
	float4x4_t& PivotWorld();
	// 호출 위치 · EffectV2_Runtime.cpp의 CEffectV2Runtime::Set_GroupPivot
	// Pivot 값을 m_PivotWorld에 기록한다.
	void Set_PivotWorld(const float4x4_t& Pivot);
	/* Parent occurrence scale only; authored Group child scale stays in Params/Local. */
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	void Set_OccurrenceScale(const float3_t& Scale);
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Advance_FreeGroupLanes(EffectV2_Runtime.cpp)
	const string& Status() const
	{
		return m_strStatus;
	}
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_TuningPanel
	// m_eShape에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	SHAPE Shape() const
	{
		return m_eShape;
	}
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail
	// m_fTime에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	f32_t Time() const
	{
		return m_fTime;
	}
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Retire_StageLane
	// m_dElapsedSeconds에서 얻은 값을 f32_t 형으로 변환해 반환한다.
	f32_t Elapsed_Seconds() const
	{
		return static_cast<f32_t>(m_dElapsedSeconds);
	}
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	f32_t Life_Ratio() const;
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Bind_ShaderResources (반환값을 fDissolveAmount에 저장)
	f32_t Dissolve_Amount() const;
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Bind_ShaderResources
	f32_t Alpha_Envelope() const;
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Spawn_Particle (반환값을 Envelope에 저장)
	f32_t Scale_Envelope() const;
	// 호출 위치 · EffectV2_Runtime.cpp의 Spawn (fDurationSeconds에 pPlayback->fEnvelopeDurationSeconds 전달)
	// fSourceStartSeconds 값을 m_fFadeSourceStartSeconds에 기록한다.
	void Set_OccurrenceFadeClock(
		f32_t fSourceStartSeconds, f32_t fDurationSeconds, bool_t bOverrideIn, bool_t bOverrideOut);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Ready_Textures (eInput에 TEXTURE_INPUT::BASE 전달)
	// eInput에 대응하는 텍스처 슬롯에 객체가 연결돼 있는지 반환한다. 호출부는 배열에 들어가는 유효한 입력 슬롯을 넘긴다.
	bool_t Has_Texture(const TEXTURE_INPUT eInput) const
	{
		return nullptr != m_Textures[static_cast<size_t>(eInput)];
	}
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	// m_Parts.size에서 얻은 값을 uint32_t 형으로 변환해 반환한다.
	uint32_t Part_Count() const
	{
		return static_cast<uint32_t>(m_Parts.size());
	}
	const string& Part_Name(uint32_t iIndex) const;
	// 직접 호출 · Spawn(EffectV2_Runtime.cpp)
	// iIndex로 지정한 파트의 표시 플래그를 읽는다. 호출부는 현재 파트 배열 범위 안의 인덱스를 넘긴다.
	bool_t& Part_Visible(const uint32_t iIndex);
	// 직접 호출 · CEffect_Tool_V2::Capture_PreviewDocument(Effect_Tool_V2.cpp)
	// iIndex에 해당하는 파트의 기본 에셋 ID를 읽는다. 호출부는 파트 배열의 현재 인덱스를 사용한다.
	const string& Part_BaseAssetId(const uint32_t iIndex) const
	{
		return m_Parts[iIndex].strBaseAssetId;
	}
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail (strAssetId에 std::string() 전달)
	HRESULT Set_PartBase(uint32_t iIndex, const string& strAssetId);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail
	HRESULT Reload_ColorTextures();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail
	// 현재 m_bSkinned 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Skinned() const
	{
		return m_bSkinned;
	}
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Render
	// SHAPE::PARTICLE 값이 m_eShape와 같은 경우 그리고 m_pModel가 유효한 경우 true를 반환한다.
	bool_t Is_MeshParticle() const
	{
		return SHAPE::PARTICLE == m_eShape && nullptr != m_pModel;
	}
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	uint32_t Animation_Count() const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail (iIndex에 P.iAnimationIndex 전달)
	const char_t* Animation_Name(uint32_t iIndex) const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail (iIndex에 P.iAnimationIndex 전달)
	f32_t Animation_DurationSeconds(uint32_t iIndex) const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_DraftDetail
	bool_t Animation_Progress(f32_t& fOutSeconds, f32_t& fOutDurationSeconds) const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_TuningPanel
	// m_Particles.size에서 얻은 값을 uint32_t 형으로 변환해 반환한다.
	uint32_t Particle_Count() const
	{
		return static_cast<uint32_t>(m_Particles.size());
	}
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_TuningPanel
	// m_TrailPoints.size에서 얻은 값을 uint32_t 형으로 변환해 반환한다.
	uint32_t Trail_PointCount() const
	{
		return static_cast<uint32_t>(m_TrailPoints.size());
	}
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Prune_List
	// 현재 m_bFinished 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Finished() const
	{
		return m_bFinished;
	}
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	// true 값을 m_bFinished에 기록한다.
	void Finish();
	/* Deactivate: particle/trail stop spawning and finish when their last
	   element dies; every other shape has nothing to drain and finishes now. */
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	void Stop_Emission();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	// 현재 m_bHidden 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Hidden() const
	{
		return m_bHidden;
	}
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	// bHidden 값을 m_bHidden에 보관한다.
	void Set_Hidden(const bool_t bHidden);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	void Restart();
	/* Deterministic late-occurrence seek used by owner-linked free groups. The
	   argument is real elapsed time; Params().fPlayRate remains authoritative. */
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	void Seek_ElapsedSeconds(f32_t fElapsedSeconds);
	// Local timeline pause freezes age while a following pivot still updates.
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	// bPaused를 m_bPlaybackPaused에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Set_PlaybackPaused(bool_t bPaused);
	/* Occurrence-only envelope. The authored Params/document stays unchanged. */
	// 호출 위치 · EffectV2_Runtime.cpp의 Spawn (fStart에 pPlayback->fDissolveOutStart 전달)
	// fStart 값을 m_fOccurrenceDissolveStart에 기록한다.
	void Set_DissolveOutRange(f32_t fStart, f32_t fEnd);
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 CEffectV2Runtime::Prewarm_Group
	static HRESULT Prewarm(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		const DESC& Desc,
		string& strOutError);
	// 호출 위치 · EffectV2_Runtime.cpp의 CEffectV2Runtime::Release_Resources
	static void Clear_ResourceCache();
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	void Set_FollowTarget(const EFFECT_V2_TARGET& Target, string strBone, PIVOT_ROTATION eRotation);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	void Clear_FollowTarget();
	/* Applied as Local x bone pivot every frame while following, so a group
	   child keeps its offset/yaw on a moving bone. Identity by default. */
	// 호출 위치 · EffectV2_Runtime.cpp의 Spawn
	// Local 값을 m_FollowLocal에 보관한다.
	void Set_FollowLocal(const float4x4_t& Local);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	// 현재 m_bFollowTarget 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Has_FollowTarget() const
	{
		return m_bFollowTarget;
	}
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 CEffectV2Runtime::Tick
	static bool_t Resolve_TargetView(const EFFECT_V2_TARGET& Target, EFFECT_V2_TARGET_VIEW& OutView);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	static bool_t Resolve_TargetPivot(
		const EFFECT_V2_TARGET_VIEW& View, const string& strBone, PIVOT_ROTATION eRotation, float4x4_t& OutPivot);
	// 호출 위치 · CEffect_Tool_V2::Spawn_Preview(Effect_Tool_V2.cpp)
	// s_strLastError에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	static const string& Last_Error()
	{
		return s_strLastError;
	}

private:
	// 인스턴스 생성 시 형상과 정점 형식을 먼저 결정한 뒤 셰이더와 텍스처를 준비한다.
	HRESULT Ready_Components(const DESC& Desc);
	HRESULT Ready_Geometry(const DESC& Desc);
	HRESULT Ready_Textures(const DESC& Desc);
	HRESULT Fail_Initialize(string strReason);

	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Reload_ColorTextures (strAssetId에 Part.strBaseAssetId 전달)
	// Acquire_Texture에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	HRESULT Load_Texture(const string& strAssetId, bool_t bColorTexture, ComPtr<ID3D11ShaderResourceView>& OutView);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Prewarm
	// TEXTURE_INPUT::BASE 값이 eInput와 같은 경우 또는 TEXTURE_INPUT::EMISSIVE 값이 eInput와 같은 경우 true를 반환한다.
	static bool_t Is_ColorInput(TEXTURE_INPUT eInput)
	{
		return TEXTURE_INPUT::BASE == eInput || TEXTURE_INPUT::EMISSIVE == eInput;
	}
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Prewarm (strAssetId에 Desc.strMeshAssetId 전달)
	static HRESULT Acquire_Model(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		const string& strAssetId,
		shared_ptr<Engine::CModel>& OutModel,
		bool_t& bOutSkinned,
		string& strOutError);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Acquire_ShapeShader
	static HRESULT Acquire_Shader(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		const wstring_t& strFilePath,
		const D3D11_INPUT_ELEMENT_DESC* pElements,
		uint32_t iNumElements,
		shared_ptr<Engine::CShader>& OutShader);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Prewarm
	static HRESULT Acquire_ShapeShader(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		SHAPE eShape,
		bool_t bSkinned,
		bool_t bMeshParticle,
		shared_ptr<Engine::CShader>& OutShader,
		string& strOutError);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Prewarm
	static HRESULT Acquire_Texture(
		const ComPtr<ID3D11Device>& pDevice,
		const string& strAssetId,
		bool_t bSRGB,
		ComPtr<ID3D11ShaderResourceView>& OutView);
	/* Sprite and Decal draw the same unit quad, so one process-global
	   CVIBuffer_Rect is shared by every instance instead of a CreateBuffer
	   pair per spawn. Rendering never mutates the rect. */
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Ready_Geometry
	static HRESULT Acquire_SharedRect(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		shared_ptr<Engine::CVIBuffer_Rect>& OutRect);
	/* Sprite-particle instance buffers are checked out of a capacity-bucket
	   free list and returned by the destructor. A checked-out buffer is owned
	   by exactly one CEffectV2Object; Update_Instances rewrites it every frame
	   with WRITE_DISCARD so no stale instance data survives a reuse. */
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Ready_Geometry
	// Buffer의 값을 출력 참조 OutBuffer로 옮긴다.
	static HRESULT Acquire_ParticleBuffer(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		uint32_t iRequiredCapacity,
		shared_ptr<Engine::CVIBuffer_ParticleRect>& OutBuffer);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::~CEffectV2Object
	static void Release_ParticleBuffer(shared_ptr<Engine::CVIBuffer_ParticleRect>& Buffer);
	// 일시 정지 중에도 부착점은 갱신하고, 재생 중인 동안에만 변위와 모델 시간을 누적한다.
	void Update_FollowPivot();
	void Advance_Motion(f32_t fStep);
	void Apply_Transform();
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	void Sync_Animation(bool_t bRestart);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Render
	HRESULT Bind_ShaderResources();
	uint32_t Resolve_RenderPass() const;
	HRESULT Render_Mesh(uint32_t iPass);
	HRESULT Render_Sprite(uint32_t iPass);
	HRESULT Render_Particles(uint32_t iPass);
	HRESULT Render_Trail(uint32_t iPass);
	HRESULT Fail_Render(const char* reason);

	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	void Advance_Lifetime(f32_t fStep);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Random_Range
	f32_t Random_01();
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Spawn_Particle (fMaximum에 P.fSpawnArcDegrees 전달)
	f32_t Random_Range(f32_t fMinimum, f32_t fMaximum);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update_Particles
	void Spawn_Particle(f32_t fBirthElapsedSeconds, f32_t fBirthLocalSeconds);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update_Particles
	void Advance_ParticleBodies(f32_t fStep);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	void Advance_ParticleClock(f32_t fStep, bool_t bFlushRemainder = false);
	// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	void Update_Particles(f32_t fStep);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Render_Particles
	HRESULT Build_ParticleInstances();
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Build_ParticleInstances
	HRESULT Upload_MeshParticleInstances();
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Update
	void Update_Trail(f32_t fStep);
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Render_Trail (반환값을 hGeometry에 저장)
	HRESULT Build_TrailGeometry();
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Render
	HRESULT Render_Decal(uint32_t iPass);

private:
	SHAPE m_eShape = SHAPE::SPRITE;
	PARAMS m_Params;
	DESC m_CreationDesc;
	float4x4_t m_PivotWorld;
	float3_t m_vDisplacement = {0.f, 0.f, 0.f};
	uint32_t m_iAppliedAnimationIndex = UINT32_MAX;
	vector<PART> m_Parts;
	bool_t m_bFollowTarget = false;
	EFFECT_V2_TARGET m_FollowTarget;
	string m_strFollowBone;
	PIVOT_ROTATION m_eFollowRotation = PIVOT_ROTATION::TARGET_YAW;
	float4x4_t m_FollowLocal = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
	f32_t m_fTime = 0.f;
	bool_t m_bFinished = false;
	bool_t m_bFirstUpdatePending = true;
	bool_t m_bPlaybackPaused = false;
	f32_t m_fFadeSourceStartSeconds = 0.f;
	f32_t m_fFadeDurationSeconds = 0.f;
	bool_t m_bOccurrenceFadeIn = false;
	bool_t m_bOccurrenceFadeOut = false;
	f32_t m_fOccurrenceDissolveStart = -1.f;
	f32_t m_fOccurrenceDissolveEnd = -1.f;
	bool_t m_bEmissionStopped = false;
	bool_t m_bHidden = false;
	bool_t m_bSkinned = false;
	string m_strStatus;
	Engine::PRESENTATION_FAILURE_SCOPE m_ePresentationFailureScope = Engine::PRESENTATION_FAILURE_SCOPE::NONE;

	vector<PARTICLE> m_Particles;
	vector<Engine::VTXEFFECT_PARTICLE> m_ParticleInstances;
	PIVOT_SAMPLER m_PivotSampler;
	float3_t m_vOccurrenceScale = {1.f, 1.f, 1.f};
	bool_t m_bPivotSampleFailed = false;
	double m_dElapsedSeconds = 0.0;
	double m_dParticleSeconds = 0.0;
	double m_dParticleCycleSeconds = 0.0;
	double m_dParticleRemainder = 0.0;
	double m_dSpawnAccumulator = 0.0;
	bool_t m_bBurstPending = true;
	uint32_t m_iRandomState = 1u;
	ComPtr<ID3D11Buffer> m_pMeshInstanceBuffer;
	uint32_t m_iMeshInstanceCapacity = 0u;

	vector<TRAIL_POINT> m_TrailPoints;
	vector<Engine::VTXEFFECT_TRAIL> m_TrailVertices;
	vector<uint32_t> m_TrailIndices;
	f32_t m_fTrailSampleAccumulator = 0.f;
	f32_t m_fTrailCumulativeDistance = 0.f;
	uint32_t m_iTrailBufferPoints = 0u;

	shared_ptr<Engine::CShader> m_pShader;
	shared_ptr<Engine::CModel> m_pModel;
	shared_ptr<Engine::CVIBuffer_Rect> m_pRect;
	shared_ptr<Engine::CVIBuffer_ParticleRect> m_pParticleBuffer;
	shared_ptr<Engine::CVIBuffer_DynamicTrail> m_pTrailBuffer;
	array<ComPtr<ID3D11ShaderResourceView>, static_cast<size_t>(TEXTURE_INPUT::END)> m_Textures;
	static string s_strLastError;

public:
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Preview (반환값을 pPrototype에 저장)
	static unique_ptr<CEffectV2Object> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
