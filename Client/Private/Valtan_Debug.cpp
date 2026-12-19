#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

static constexpr f32_t METERS_TO_UNITS = 100.f;

static int32_t To_HitAreaUnits(f32_t fMeters)
{
	return static_cast<int32_t>(fMeters * METERS_TO_UNITS + 0.5f);
}

// 패턴의 전방·우측 오프셋은 배우 기준이다. 타격 범위의 회전만 독립적으로 적용한다.
static void Draw_HitArea(
	const vector_t& vPosition,
	const vector_t& vLook,
	const vector_t& vBaseRight,
	const f32_t fYawOffsetDegrees,
	const f32_t fForwardOffsetM,
	const f32_t fRightOffsetM,
	const HIT_AREA_SHAPE& Shape,
	const uint32_t iColor)
{
	const vector_t vRotatedLook = XMVector3Rotate(
		vLook,
		XMQuaternionRotationAxis(XMVectorSet(0.f, 1.f, 0.f, 0.f), XMConvertToRadians(fYawOffsetDegrees)));
	const vector_t vRight = XMVector3Normalize(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), vRotatedLook));
	const vector_t vRootPosition =
		vPosition + vLook * (fForwardOffsetM * METERS_TO_UNITS) + vBaseRight * (fRightOffsetM * METERS_TO_UNITS);
	float4x4_t Root{};

	XMStoreFloat4x4(
		&Root,
		XMMatrixSet(
			XMVectorGetX(vRight),
			0.f,
			XMVectorGetZ(vRight),
			0.f,
			0.f,
			1.f,
			0.f,
			0.f,
			XMVectorGetX(vRotatedLook),
			0.f,
			XMVectorGetZ(vRotatedLook),
			0.f,
			XMVectorGetX(vRootPosition),
			XMVectorGetY(vRootPosition),
			XMVectorGetZ(vRootPosition),
			1.f));
	CHitAreaWire::Draw(Root, Shape, iColor);
}

#ifdef _DEBUG
atomic_bool g_bPatternEffectV1TestEnabled = false;
#endif

// bEnabled 값을 g_bPatternEffectV1TestEnabled에 원자적으로 기록한다. 이 플래그의 쓰기에는 memory_order_relaxed를 사용한다.
#ifdef _DEBUG
void CValtan::Set_PatternEffectV1TestEnabled(const bool_t bEnabled)
{
	g_bPatternEffectV1TestEnabled.store(bEnabled, memory_order_relaxed);
}

// memory_order_relaxed를 g_bPatternEffectV1TestEnabled의 load에 넘겨 그 결과를 반환한다.
bool_t CValtan::Is_PatternEffectV1TestEnabled()
{
	return g_bPatternEffectV1TestEnabled.load(memory_order_relaxed);
}
#endif

// 직접 호출 · CAnimation_Tool::Update_ValtanPatternHitAreaPreview(Animation_Tool_ValtanPlayback.cpp)
void CValtan::Set_PatternHitAreaPreview(const string& stageActionId, const f32_t fStageAgeSeconds)
{
	/* Development의 프리뷰 보스는 Initialize에서 서버용 판정
	   정의를 읽지 않는다. 표시 사본은 여기서 처음 필요할 때 준비한다. */
	if (!m_bLocalPatternAuthoringPreview && !m_isPatternHitAreaDebugLoadAttempted)
	{
		Load_PatternHitAreaDebug();
	}

	m_strPreviewHitActionId = stageActionId;
	m_fPreviewHitAgeSeconds = fStageAgeSeconds;
}

// 이전 패턴의 범위 미리보기와 표시 상태를 지운다.
void CValtan::Clear_PatternHitAreaPreview()
{
	m_strPreviewHitActionId.clear();
	m_fPreviewHitAgeSeconds = 0.f;
}

void CValtan::Load_PatternHitAreaDebug()
{
	// 판단 1. 패턴의 공격 범위를 디버그로 표시하는 데 필요한 정의를 읽는다.
	m_isPatternHitAreaDebugLoadAttempted = true;
	m_PatternHitAreaByActionId.clear();
	CEncounterPatternReference encounter;
	string status;

	if (!encounter.Load(
			CProjectDataRoot::Resolve(filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
			status))
	{
		OutputDebugStringA(("[Client][Valtan] pattern hit area debug isolated: " + status + "\n").c_str());
		return;
	}

	for (const ENCOUNTER_PATTERN_REFERENCE& pattern : encounter.Get_Patterns())
	{
		for (const ENCOUNTER_STAGE_REFERENCE& stage : pattern.stages)
		{
			const bool_t bHasStageHit = !stage.hitShape.empty() && "NONE" != stage.hitShape &&
										(0u != stage.iHitCount || stage.bHasHitActivation);

			if (stage.actionId.empty() || (!bHasStageHit && !stage.bHasCounterProxy))
			{
				continue;
			}

			PATTERN_HIT_AREA_DEBUG area{};

			if (bHasStageHit)
			{
				area.strHitShape = stage.hitShape;
				area.fOuterRadius = stage.fHitOuterRadius;
				area.fInnerRadius = stage.fHitInnerRadius;
				area.fAngleDegrees = stage.fHitAngleDegrees;
				area.fLength = stage.fHitLength;
				area.fHalfWidth = stage.fHitHalfWidth;
				area.iHitCount = stage.iHitCount;
				area.iHitIntervalMs = stage.iHitIntervalMs;
				area.iHitDelayMs = stage.iHitDelayMs;
				area.HitOffsetsMs = stage.hitOffsetsMs;
				area.AttackContacts = stage.AttackContacts;
				area.bContactAnchorSupported = !stage.bHasHitAnchor || stage.hitAnchorKind == "BOSS_CURRENT";
				area.fContactAnchorForwardM = stage.fHitAnchorForwardOffsetM;
				area.fContactAnchorRightM = stage.fHitAnchorRightOffsetM;
				area.fContactAnchorYawDegrees = stage.fHitAnchorYawOffsetDegrees;
				area.iStageDurationMs = stage.iDurationMs;
				area.bHasActivation = stage.bHasHitActivation;
				area.iActivationStartMs = stage.iHitActivationStartMs;
				area.iActivationLifetimeMs = stage.iHitActivationLifetimeMs;
			}

			area.bHasCounterProxy = stage.bHasCounterProxy;
			area.strCounterProxyKind = stage.counterProxyKind;
			area.fCounterProxyForwardOffsetM = stage.fCounterProxyForwardOffsetM;
			area.fCounterProxyRightOffsetM = stage.fCounterProxyRightOffsetM;
			area.fCounterProxyRadiusM = stage.fCounterProxyRadiusM;
			area.fCounterProxyArcDegrees = stage.fCounterProxyArcDegrees;
			m_PatternHitAreaByActionId.emplace(stage.actionId, move(area));
		}
	}
}

void CValtan::Draw_PatternHitAreaDebug() const
{
	/* 도구 프리뷰에서는 서버 스냅샷 시계 대신 도구의 시각을 쓴다. 아레나와
	   Animation Tool이 같은 판정 도형 표시 경로를 사용할 수 있다. */
	const bool_t isPreviewDriven = !m_strPreviewHitActionId.empty();
	const string& strActionId = isPreviewDriven ? m_strPreviewHitActionId : m_strServerActionId;

	if (nullptr == m_pTransformCom || strActionId.empty())
	{
		return;
	}

	if (isPreviewDriven && m_bLocalPatternAuthoringPreview)
	{
		const auto start = m_LocalPreviewStageStartMsByActionId.find(strActionId);

		// 판단 1. start가 m_LocalPreviewStageStartMsByActionId의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (start != m_LocalPreviewStageStartMsByActionId.end())
		{
			const double clock = start->second + m_fPreviewHitAgeSeconds * 1000.0;

			for (const auto& instance : m_LocalPreviewCombatObjectInstances)
			{
				const auto& object = instance.Template;
				const double age = clock - object.iOwnerStageStartMs - object.iFirstSpawnOffsetMs;

				if (age < 0.0 || age > object.iLifetimeMs)
				{
					continue;
				}

				float4x4_t root;

				XMStoreFloat4x4(
					&root,
					XMMatrixTranslation(instance.vPosition.x, instance.vPosition.y + .05f, instance.vPosition.z));

				for (const auto& hit : object.Hits)
				{
					if (hit.strHitShape != "CIRCLE" && hit.strHitShape != "RING")
					{
						continue;
					}

					bool pulse = false;

					if (object.bOwnerHitChain)
					{
						pulse = instance.fChainExplosionPatternMs >= 0.0 &&
								clock >= instance.fChainExplosionPatternMs &&
								clock <= instance.fChainExplosionPatternMs + 300.0;
					}
					else
					{
						for (uint32_t repeat = 0u; repeat < hit.iRepeatCount; ++repeat)
						{
							const double at = hit.iAtMs + double(repeat) * hit.iRepeatIntervalMs;
							pulse |= age >= at && age <= at + 300.0;
						}
					}

					HIT_AREA_SHAPE shape{};
					shape.iAreaType = 1;
					shape.iAreaRange = static_cast<int32_t>(hit.fOuterRadiusM * 100.f + .5f);
					shape.iAreaInner = static_cast<int32_t>(hit.fInnerRadiusM * 100.f + .5f);
					CHitAreaWire::Draw(root, shape, pulse ? 0xffff3cffu : 0xd228b9ffu);
				}
			}
		}
	}

	const auto& HitAreas = isPreviewDriven && m_bLocalPatternAuthoringPreview ? m_LocalPreviewHitAreaByActionId
																			  : m_PatternHitAreaByActionId;
	const auto iter = HitAreas.find(strActionId);

	if (HitAreas.end() == iter)
	{
		return;
	}

	const PATTERN_HIT_AREA_DEBUG& area = iter->second;

	/* 서버 타격 시계와 같은 기준으로 표시한다. ACTIVE_WINDOW는
	   [시작, 시작+수명)이고, 간격이 다른 타격은
	   Stage 기준 오프셋 목록을 순서대로 쓴다. 목록이
	   비면 기존 지연+k×간격을 따른다. */
	constexpr f32_t MIN_VISIBLE_HIT_WINDOW_MS = 300.f;
	const f32_t fAgeMs = (isPreviewDriven ? m_fPreviewHitAgeSeconds : m_fServerActionAgeSeconds) * 1000.f;
	bool_t isHitWindow = false;

	if (area.bHasActivation)
	{
		const uint64_t iActivationEndMs = static_cast<uint64_t>(area.iActivationStartMs) + area.iActivationLifetimeMs;

		if (fAgeMs >= static_cast<f32_t>(area.iActivationStartMs) && fAgeMs < static_cast<f32_t>(iActivationEndMs))
		{
			isHitWindow = true;
		}
	}
	else
	{
		for (uint32_t iTick = 0u; iTick < area.iHitCount; ++iTick)
		{
			const uint64_t iTickMs = area.HitOffsetsMs.empty() ? static_cast<uint64_t>(area.iHitDelayMs) +
																	 static_cast<uint64_t>(iTick) * area.iHitIntervalMs
															   : area.HitOffsetsMs[iTick];
			const f32_t fTickMs = static_cast<f32_t>(iTickMs);

			if (fAgeMs >= fTickMs && fAgeMs <= fTickMs + MIN_VISIBLE_HIT_WINDOW_MS)
			{
				isHitWindow = true;
				break;
			}
		}
	}

	/* 로컬 저작 중에는 Stage 내내 서버 판정 도형을
	   살펴볼 수 있다. 실제 전투에서는 펄스·Stage 고정
	   도형·카운터 표시를 각각 켜고 끈다. 이 선들은
	   클라이언트 명중 판정에 쓰지 않는다. */
	const bool_t isAuthoringGeometryWindow =
		isPreviewDriven && fAgeMs >= 0.f && fAgeMs <= static_cast<f32_t>(area.iStageDurationMs);
	const bool_t isLiveStageGeometryWindow = !isPreviewDriven && m_isPatternStageGeometryDebugVisible &&
											 fAgeMs >= 0.f && fAgeMs < static_cast<f32_t>(area.iStageDurationMs);
	const bool_t bDrawHitPulse = isHitWindow && (isPreviewDriven || m_isPatternHitPulseDebugVisible);
	const bool_t bDrawStageGeometry = isAuthoringGeometryWindow || isLiveStageGeometryWindow;
	const bool_t bDrawCounterProxy = area.bHasCounterProxy && (isPreviewDriven || m_isCounterProxyDebugVisible);

	if (!bDrawHitPulse && !bDrawStageGeometry && !bDrawCounterProxy)
	{
		return;
	}

	constexpr uint32_t PATTERN_HIT_COLOR_RGBA = 255u | (60u << 8) | (200u << 16) | (255u << 24);
	constexpr uint32_t PATTERN_AUTHORING_GEOMETRY_COLOR_RGBA = 255u | (185u << 8) | (40u << 16) | (210u << 24);
	constexpr uint32_t COUNTER_PROXY_COLOR_RGBA = 60u | (180u << 8) | (255u << 16) | (255u << 24);

	const matrix_t World = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
	const vector_t vPosition = World.r[3];
	const vector_t vLook = XMVector3Normalize(XMVectorSetY(World.r[2], 0.f));

	const vector_t vBaseRight = XMVector3Normalize(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), vLook));

	HIT_AREA_SHAPE Shape{};
	const bool_t bDrawHitGeometry = area.AttackContacts.empty() && (bDrawHitPulse || bDrawStageGeometry);
	const uint32_t iHitGeometryColor = bDrawHitPulse ? PATTERN_HIT_COLOR_RGBA : PATTERN_AUTHORING_GEOMETRY_COLOR_RGBA;

	if (bDrawHitGeometry && ("CIRCLE" == area.strHitShape || "RING" == area.strHitShape))
	{
		Shape.iAreaType = 1;
		Shape.iAreaRange = To_HitAreaUnits(area.fOuterRadius);
		Shape.iAreaInner = To_HitAreaUnits(area.fInnerRadius);
		Draw_HitArea(vPosition, vLook, vBaseRight, 0.f, 0.f, 0.f, Shape, iHitGeometryColor);
	}
	else if (bDrawHitGeometry && "CONE" == area.strHitShape)
	{
		Shape.iAreaType = 3;
		Shape.iAreaRange = To_HitAreaUnits(area.fLength);
		Shape.iAreaAngle = static_cast<int32_t>(area.fAngleDegrees + 0.5f);
		Draw_HitArea(vPosition, vLook, vBaseRight, 0.f, 0.f, 0.f, Shape, iHitGeometryColor);
	}
	else if (bDrawHitGeometry && "BOX" == area.strHitShape)
	{
		Shape.iAreaType = 2;
		Shape.iAreaRange = To_HitAreaUnits(area.fLength);
		Shape.iAreaAngle = To_HitAreaUnits(area.fHalfWidth * 2.f);
		Draw_HitArea(vPosition, vLook, vBaseRight, 0.f, 0.f, 0.f, Shape, iHitGeometryColor);
	}
	else if (bDrawHitGeometry && ("CROSS" == area.strHitShape || "SIX_DIRECTIONS" == area.strHitShape))
	{
		/* 서버의 띠 판정은 축 방향으로 중심에서 양쪽 length, 옆으로
		   양쪽 halfWidth다. CROSS는 전방과 우측,
		   SIX_DIRECTIONS는 전방과 좌우 60도 대각선을 쓴다. */
		Shape.iAreaType = 2;
		Shape.iAreaOffsetX = -To_HitAreaUnits(area.fLength);
		Shape.iAreaRange = To_HitAreaUnits(area.fLength * 2.f);
		Shape.iAreaAngle = To_HitAreaUnits(area.fHalfWidth * 2.f);
		Draw_HitArea(vPosition, vLook, vBaseRight, 0.f, 0.f, 0.f, Shape, iHitGeometryColor);

		if ("CROSS" == area.strHitShape)
		{
			Draw_HitArea(vPosition, vLook, vBaseRight, 90.f, 0.f, 0.f, Shape, iHitGeometryColor);
		}
		else
		{
			Draw_HitArea(vPosition, vLook, vBaseRight, 60.f, 0.f, 0.f, Shape, iHitGeometryColor);
			Draw_HitArea(vPosition, vLook, vBaseRight, -60.f, 0.f, 0.f, Shape, iHitGeometryColor);
		}
	}

	// 판단 2. 타격별 도형이 있으면 기존 공통 도형보다 우선한다. 서버의 Stage
	// 시작 변환이 복제되지 않은 경우 프리뷰에서 그 기준점을 추정하지 않는다.
	if (area.bContactAnchorSupported)
	{
		const f32_t anchorYaw = XMConvertToRadians(area.fContactAnchorYawDegrees);

		for (const auto& contact : area.AttackContacts)
		{
			const bool pulse = fAgeMs >= static_cast<f32_t>(contact.iAtMs) &&
							   fAgeMs <= static_cast<f32_t>(contact.iAtMs) + MIN_VISIBLE_HIT_WINDOW_MS &&
							   (isPreviewDriven || m_isPatternHitPulseDebugVisible);

			if (!pulse && !bDrawStageGeometry)
			{
				continue;
			}

			HIT_AREA_SHAPE contactShape{};

			if (contact.strShape == "CIRCLE" || contact.strShape == "RING")
			{
				contactShape.iAreaType = 1;
				contactShape.iAreaRange = To_HitAreaUnits(static_cast<f32_t>(contact.fRadiusM));
				contactShape.iAreaInner = To_HitAreaUnits(static_cast<f32_t>(contact.fInnerRadiusM));
			}
			else if (contact.strShape == "CONE")
			{
				contactShape.iAreaType = 3;
				contactShape.iAreaRange = To_HitAreaUnits(static_cast<f32_t>(contact.fLengthM));
				contactShape.iAreaInner = To_HitAreaUnits(static_cast<f32_t>(contact.fInnerRadiusM));
				contactShape.iAreaAngle = static_cast<int32_t>(contact.fAngleDegrees + 0.5);
			}
			else if (contact.strShape == "BOX")
			{
				contactShape.iAreaType = 2;
				contactShape.iAreaRange = To_HitAreaUnits(static_cast<f32_t>(contact.fLengthM));
				contactShape.iAreaAngle = To_HitAreaUnits(static_cast<f32_t>(contact.fHalfWidthM * 2.0));
			}
			else
			{
				continue;
			}

			const f32_t forward =
				area.fContactAnchorForwardM +
				static_cast<f32_t>(contact.fOffsetForwardM * cos(anchorYaw) - contact.fOffsetRightM * sin(anchorYaw));
			const f32_t right =
				area.fContactAnchorRightM +
				static_cast<f32_t>(contact.fOffsetForwardM * sin(anchorYaw) + contact.fOffsetRightM * cos(anchorYaw));

			Draw_HitArea(
				vPosition,
				vLook,
				vBaseRight,
				area.fContactAnchorYawDegrees + static_cast<f32_t>(contact.fYawOffsetDegrees),
				forward / METERS_TO_UNITS,
				right / METERS_TO_UNITS,
				contactShape,
				pulse ? PATTERN_HIT_COLOR_RGBA : PATTERN_AUTHORING_GEOMETRY_COLOR_RGBA);
		}
	}

	if (bDrawCounterProxy)
	{
		HIT_AREA_SHAPE CounterShape{};

		if ("BOSS_FORWARD_ARC" == area.strCounterProxyKind)
		{
			CounterShape.iAreaType = 3;
			CounterShape.iAreaAngle = static_cast<int32_t>(area.fCounterProxyArcDegrees + 0.5f);
		}
		else
		{
			CounterShape.iAreaType = 1;
		}

		CounterShape.iAreaRange = To_HitAreaUnits(area.fCounterProxyRadiusM);
		Draw_HitArea(
			vPosition,
			vLook,
			vBaseRight,
			0.f,
			area.fCounterProxyForwardOffsetM,
			area.fCounterProxyRightOffsetM,
			CounterShape,
			COUNTER_PROXY_COLOR_RGBA);
	}
}

NS_END
