#include "SkeletalAfterimage.h"
#include "Client_StdDefines.h"
// 현재 카메라 View/Projection·위치를 셰이더에 전달한다.
#include "GameInstance.h"
// mesh 수·본 palette 캡처·원래 재질과 mesh draw를 사용한다.
#include "Model.h"
// 저장한 월드·본 행렬·색을 바인딩하고 잔상 pass를 시작한다.
#include "Shader.h"
// 수명 비율 제한·설정 최대값·만료 sample 삭제에 사용한다.

// 유한성·주기 나머지·본 변화 비교와 색 보간에 사용한다.
#include <cmath>
// 캡처를 마친 sample의 palette 소유권을 이력으로 이동한다.

NS_BEGIN(Client)

// 기존 skinned 잔상 pass가 프로젝트 cue와 source TrailGhost 입력을 함께 소비한다.
// 원본 native material/fade를 그대로 실행하는 것이 아니라 현재 셰이더에 맞춰 표현한다.
static constexpr uint32_t AFTERIMAGE_PASS = 14u;

// Configure 전용 검사. 보관 개수와 초 단위 시간을 검증하고 객체 상태는 변경하지 않는다.
// 호출 위치 · CSkeletalAfterimage::Configure
static bool_t Validate_SamplingSettings(const CSkeletalAfterimage::SETTINGS& settings)
{
	// 판단 1. 생성 주기가 너무 짧거나 길어지는 입력을 기존 초 단위 범위로 제한한다.
	if (!std::isfinite(settings.sampleIntervalSeconds) || settings.sampleIntervalSeconds < .005f ||
		settings.sampleIntervalSeconds > 2.f)
	{
		return false;
	}

	// 판단 2. 잔상 노화와 색 보간에 쓸 수명이 유효한 양수 범위인지 확인한다.
	if (!std::isfinite(settings.sampleLifetimeSeconds) || settings.sampleLifetimeSeconds < .005f ||
		settings.sampleLifetimeSeconds > 2.f)
	{
		return false;
	}

	// 이력에 적어도 하나는 보관하되 mesh별 palette 사본의 수를 제한한다.
	if (!settings.maxSamples || settings.maxSamples > 64u)
	{
		return false;
	}

	return true;
}

// 시작 RGB는 HDR 값을 허용하고 시작 alpha만 0~1로 제한한다.
// 끝색은 기존 계약대로 네 성분 모두 음수·비유한 값만 거부하며 w의 상한도 새로 두지 않는다.
// 호출 위치 · CSkeletalAfterimage::Configure
static bool_t Validate_ColorSettings(const CSkeletalAfterimage::SETTINGS& settings)
{
	// 판단 1. settings.color.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(settings.color.x) || !std::isfinite(settings.color.y) || !std::isfinite(settings.color.z) ||
		!std::isfinite(settings.color.w) || settings.color.x < 0.f || settings.color.y < 0.f ||
		settings.color.z < 0.f || settings.color.w < 0.f || settings.color.w > 1.f)
	{
		return false;
	}

	if (!std::isfinite(settings.sourceColorIntensity) || settings.sourceColorIntensity < 0.f ||
		settings.sourceColorIntensity > 100.f)
	{
		return false;
	}

	for (const float value : {settings.endColor.x, settings.endColor.y, settings.endColor.z, settings.endColor.w})
	{
		if (!std::isfinite(value) || value < 0.f)
		{
			return false;
		}
	}

	return true;
}

// source alpha 원본과 사용자 배율은 따로 보존하되 최종 초기 alpha의 곱은 1 이하로 제한한다.
// 유지 시간이 수명보다 짧아야 Render의 남은 시간 나눗셈에 0인 분모가 들어가지 않는다.
// 호출 위치 · CSkeletalAfterimage::Configure
static bool_t Validate_SourceAlphaSettings(const CSkeletalAfterimage::SETTINGS& settings)
{
	// 원본 초기 alpha는 정규화된 불투명도 입력으로 보관한다.
	// 판단 1. settings.sourceInitialAlpha가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(settings.sourceInitialAlpha) || settings.sourceInitialAlpha < 0.f ||
		settings.sourceInitialAlpha > 1.f)
	{
		return false;
	}

	// 판단 2. 사용자 배율 자체는 1을 넘어도 되지만 음수나 비유한 값은 받지 않는다.
	if (!std::isfinite(settings.userAlphaScale) || settings.userAlphaScale < 0.f)
	{
		return false;
	}

	// 판단 3. 실제 초기 alpha가 되는 곱에만 상한을 적용한다.
	if (settings.sourceInitialAlpha * settings.userAlphaScale > 1.f)
	{
		return false;
	}

	// 판단 4. 유지 구간 뒤에 양수 길이의 소멸 구간이 남도록 한다.
	if (!std::isfinite(settings.sourceAlphaHoldSeconds) || settings.sourceAlphaHoldSeconds < 0.f ||
		settings.sourceAlphaHoldSeconds >= settings.sampleLifetimeSeconds)
	{
		return false;
	}

	return true;
}

// 현재 shader는 ambient RGB만 사용하지만 저장 입력의 w까지 기존 0~1 검증을 유지한다.
// 호출 위치 · CSkeletalAfterimage::Configure
static bool_t Validate_AmbientSettings(const CSkeletalAfterimage::SETTINGS& settings)
{
	for (const auto& color : {settings.ambientStart, settings.ambientEnd})
	{
		for (const float value : {color.x, color.y, color.z, color.w})
		{
			// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(value) || value < 0.f || value > 1.f)
			{
				return false;
			}
		}
	}

	return true;
}

// 설정 변경 여부는 원래처럼 성분별 정확 비교다. epsilon 비교로 작은 편집을 생략하지 않는다.
// 호출 위치 · EqualsSettings (a에 a.color 전달)
static bool_t SameColor(const float4_t& a, const float4_t& b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

// 호출 위치 · CSkeletalAfterimage::Configure
// sampleIntervalSeconds, sampleLifetimeSeconds, maxSamples, capturePoseChanges 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool_t EqualsSettings(const CSkeletalAfterimage::SETTINGS& a, const CSkeletalAfterimage::SETTINGS& b)
{
	return a.sampleIntervalSeconds == b.sampleIntervalSeconds && a.sampleLifetimeSeconds == b.sampleLifetimeSeconds &&
		   a.maxSamples == b.maxSamples && SameColor(a.color, b.color) && SameColor(a.endColor, b.endColor) &&
		   a.capturePoseChanges == b.capturePoseChanges && a.interpolateColor == b.interpolateColor &&
		   a.sourceColorIntensity == b.sourceColorIntensity && a.sourceChannels == b.sourceChannels &&
		   a.sourceInitialAlpha == b.sourceInitialAlpha && a.userAlphaScale == b.userAlphaScale &&
		   a.sourceAlphaHoldSeconds == b.sourceAlphaHoldSeconds && SameColor(a.ambientStart, b.ambientStart) &&
		   SameColor(a.ambientEnd, b.ambientEnd);
}

// 현재 또는 저장할 World에 NaN·무한값이 있는지 검사한다.
// 대표 호출 위치 · CSkeletalAfterimage::Capture_Initial (value에 view.world 전달)
static bool Finite(const float4x4_t& value)
{
	for (const auto& row : value.m)
	{
		for (const float component : row)
		{
			// 판단 1. component가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(component))
			{
				return false;
			}
		}
	}

	return true;
}

// 행벡터 World의 이동 성분만 비교한다. 회전·본 자세 변화는 Update에서 별도로 판정한다.
// 대표 호출 위치 · CSkeletalAfterimage::Update
static float DistanceSquared(const float4x4_t& a, const float4x4_t& b)
{
	const float x = a._41 - b._41;
	const float y = a._42 - b._42;
	const float z = a._43 - b._43;

	return x * x + y * y + z * z;
}

// 보스 표현과 Effect Model Cue 호출자가 고른 생성·표현 설정을 다음 캡처의 기준으로 보관한다.
// 모든 검증을 먼저 끝내므로 실패 시 현재 설정·sample·clock·실패 억제 상태를 모두 유지한다.

bool CSkeletalAfterimage::Configure(const SETTINGS& settings)
{
	// 판단 1. EqualsSettings도 settings를 사용하므로 먼저 ValidateSamplingSettings의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_SamplingSettings(settings) || !Validate_ColorSettings(settings) ||
		!Validate_SourceAlphaSettings(settings) || !Validate_AmbientSettings(settings))
	{
		return false;
	}

	// Effect Model Cue는 각 렌더 평가에서 SETTINGS를 다시 만들어 Configure를 호출한다.
	// 같은 값에는 상태를 건드리지 않아 매 프레임 Reset되어 자세 이력이 사라지는 일을 막는다.
	const bool changed = !EqualsSettings(settings, m_Settings);

	if (changed)
	{
		// 판단 2. source→source는 발생 당시 설정을 소유한 기존 sample이 자기 수명을 마치게 둔다.
		// 다음 Update는 새 source 구간의 첫 자세를 바로 캡처하도록 생성 상태만 다시 시작한다.
		// 일반 모드가 섞인 전환은 이전 표현 이력을 Reset으로 분리한다.
		if (!settings.sourceChannels || !m_Settings.sourceChannels)
		{
			Reset();
		}
		else
		{
			m_Accumulator = 0.f;
			m_WasEmitting = false;
		}

		m_Settings = settings;
	}

	return true;
}

// 보스·Effect Model Cue가 이미 계산한 현재 model 자세와 World를 받아 이력을 노화·추가한다.
// 애니메이션을 직접 진행하지 않으며 emitting=false도 기존 sample의 자연 소멸은 계속 처리한다.
// 잘못된 입력·모델 교체는 Reset하고, palette 캡처 실패는 잔상만 격리한다.
// 직접 호출 · CBody_Valtan::Update_Late(Body_Valtan.cpp)
void CSkeletalAfterimage::Update(
	const float deltaSeconds, const bool emitting, const shared_ptr<Engine::CModel>& model, const float4x4_t& world)
{
	// 판단 1. deltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!model || (!model->Is_Skinned() && !m_View.socketed) || !Finite(world) || !std::isfinite(deltaSeconds) ||
		deltaSeconds < 0.f)
	{
		Reset();
		return;
	}

	// 판단 2. 다른 모델에 이전 모델의 palette를 적용하지 않도록 weak 식별과 이력을 함께 교체한다.
	if (m_Model.lock() != model)
	{
		Reset();
		m_Model = model;
	}

	if (deltaSeconds == 0.f)
	{
		return;
	}

	// source 전환 뒤에는 현재 설정보다 오래 사는 sample도 남을 수 있다.
	// 현재·기존 최대 수명보다 큰 시간 도약 또는 거리 제곱 100 초과 이동은 이력을 끊는다.
	float longestLifetime = m_Settings.sampleLifetimeSeconds;

	for (const auto& sample : m_Samples)
	{
		longestLifetime = (std::max)(longestLifetime, sample.settings.sampleLifetimeSeconds);
	}

	if (deltaSeconds > longestLifetime ||
		(!m_Samples.empty() && DistanceSquared(m_Samples.back().world, world) > 100.f))
	{
		m_Samples.clear();
		m_Accumulator = 0.f;
		m_WasEmitting = false;
	}

	// 각 sample은 태어난 당시 수명을 기준으로 만료된다. 새 설정으로 기존 수명을 덮지 않는다.
	for (auto& sample : m_Samples)
	{
		sample.ageSeconds += deltaSeconds;
	}

	std::erase_if(
		m_Samples,
		[](const SAMPLE& sample)
		{
			return sample.ageSeconds >= sample.settings.sampleLifetimeSeconds;
		});

	if (!emitting)
	{
		m_Accumulator = 0.f;
		m_SuppressedUntilDisabled = false;
		m_WasEmitting = false;
		return;
	}

	if (m_SuppressedUntilDisabled)
	{
		return;
	}

	// source 구간의 첫 자세는 interval을 기다리지 않는다. 이후에는 남은 시간만 이월한다.
	const bool initialSourcePose = m_Settings.sourceChannels && !m_WasEmitting;

	m_WasEmitting = true;
	m_Accumulator += deltaSeconds;

	if (!initialSourcePose && m_Accumulator < m_Settings.sampleIntervalSeconds)
	{
		return;
	}

	m_Accumulator = initialSourcePose ? 0.f : std::fmod(m_Accumulator, m_Settings.sampleIntervalSeconds);

	// 호출당 실제 자세 하나만 캡처하며 누락한 프레임의 중간 자세를 만들지 않는다.
	// 정지 기준은 이동 거리 제곱 0.0016 미만이며, 본 변화 캡처를 허용한 경우에만 더 조사한다.
	const bool stationary =
		!initialSourcePose && !m_Samples.empty() && DistanceSquared(m_Samples.back().world, world) < .0016f;

	if (stationary && !m_Settings.capturePoseChanges)
	{
		return;
	}

	SAMPLE staged;

	if (!Capture_Sample(model, world, staged))
	{
		return;
	}

	if (staged.palettes.empty())
	{
		return;
	}

	// 판단 3. 위치가 같아도 자세가 변한 경우만 추가한다. 원래의 mesh→bone→행→열 비교 순서를 유지한다.
	if (stationary && m_Settings.capturePoseChanges)
	{
		bool changed = staged.palettes.size() != m_Samples.back().palettes.size();

		for (size_t mesh = 0u; !changed && mesh < staged.palettes.size(); ++mesh)
		{
			const auto& before = m_Samples.back().palettes[mesh];
			const auto& after = staged.palettes[mesh];
			changed = before.size() != after.size();

			for (size_t bone = 0u; !changed && bone < after.size(); ++bone)
			{
				for (size_t row = 0u; !changed && row < 4u; ++row)
				{
					for (size_t column = 0u; column < 4u; ++column)
					{
						// 판단 3-1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
						if (std::abs(before[bone].m[row][column] - after[bone].m[row][column]) > 1e-5f)
						{
							changed = true;
							break;
						}
					}
				}
			}
		}

		if (!changed)
		{
			return;
		}
	}

	// 완성한 값 사본만 등록하고 현재 개수 제한을 넘으면 가장 오래된 sample부터 제거한다.
	m_Samples.push_back(std::move(staged));

	while (m_Samples.size() > m_Settings.maxSamples)
	{
		m_Samples.pop_front();
	}
}

// NPC 카운터 등의 호출자가 전달한 절대 표현 시각(초)으로 주기당 한 자세만 유지한다.
// Update의 누적 delta 경로와 달리 같은 시각을 반복 조회해도 나이가 중복 증가하지 않는다.
// 시간 역행·모델 교체·큰 이동은 이력을 초기화하고, 수명보다 긴 주기의 빈 구간은 숨긴다.
// 직접 호출 위치 · CBody_KoukuSaydon::Update_Afterimages(Body_KoukuSaydon.cpp).
void CSkeletalAfterimage::Sample_Pulse(
	const float elapsedSeconds, const shared_ptr<Engine::CModel>& model, const float4x4_t& world)
{
	// 판단 1. elapsedSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!model || !model->Is_Skinned() || !Finite(world) || !std::isfinite(elapsedSeconds) || elapsedSeconds < 0.f)
	{
		Reset();
		return;
	}

	if (m_Model.lock() != model || elapsedSeconds < m_PulseClockSeconds ||
		(!m_Samples.empty() && DistanceSquared(m_Samples.front().world, world) > 100.f))
	{
		Reset();
		m_Model = model;
	}

	m_PulseClockSeconds = elapsedSeconds;

	if (m_SuppressedUntilDisabled)
	{
		return;
	}

	// phase는 이번 주기 안에서 지난 초, birth는 그 주기의 시작 시각이다.
	const float phase = std::fmod(elapsedSeconds, m_Settings.sampleIntervalSeconds);
	const float birth = elapsedSeconds - phase;

	if (phase >= m_Settings.sampleLifetimeSeconds)
	{
		m_Samples.clear();
		return;
	}

	if (m_Samples.empty() || std::abs(birth - m_PulseBirthSeconds) > .0001f)
	{
		SAMPLE sample;

		if (!Capture_Sample(model, world, sample))
		{
			return;
		}

		m_Samples.clear();
		m_Samples.push_back(std::move(sample));
		m_PulseBirthSeconds = birth;
	}

	// 같은 주기에서는 저장한 자세를 유지하고 절대 시각으로부터 구한 나이만 반영한다.
	m_Samples.front().ageSeconds = phase;
}

// 보스·Effect Model Cue의 렌더 호출에서 현재 model 자원에 sample의 과거 World/palette를 바인딩한다.
// sample마다 당시 설정으로 색을 계산하며 Model의 현재 pose나 animation cursor는 변경하지 않는다.
// draw 실패 뒤에도 liveWorld와 현재 palette/법선 입력 복원을 시도한 후 잔상 실패를 격리한다.
HRESULT CSkeletalAfterimage::Render(
	const shared_ptr<Engine::CModel>& model, const shared_ptr<Engine::CShader>& shader, const float4x4_t& liveWorld)
{
	// 판단 1. m_Samples에서 처리할 원소가 하나도 없을 때 반환할 값은 S_FALSE이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_Samples.empty())
	{
		return S_FALSE;
	}

	// 판단 2. model의 멤버 Get_NumMeshes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || !shader || m_Model.lock() != model || !Finite(liveWorld))
	{
		Reset();
		return S_FALSE;
	}

	// 카메라는 이번 렌더의 입력을 공유한다. 실패하면 sample draw를 생략하고 아래 복원으로 간다.
	const bool socketed = m_View.model == model && m_View.socketed;
	auto& game = Engine::CGameInstance::Get();

	HRESULT result = game.Bind_Transform(shader, "g_ViewMatrix", Engine::D3DTS::VIEW);

	if (SUCCEEDED(result))
	{
		result = game.Bind_Transform(shader, "g_ProjMatrix", Engine::D3DTS::PROJ);
	}

	const auto* camera = game.Get_CamPosition();

	if (SUCCEEDED(result))
	{
		result = camera ? shader->Bind_RawValue("g_vCamPosition", camera, sizeof(float4_t)) : E_FAIL;
	}

	for (const auto& sample : m_Samples)
	{
		if (FAILED(result))
		{
			break;
		}

		if (sample.palettes.size() != model->Get_NumMeshes())
		{
			result = E_FAIL;
			break;
		}

		// life는 남은 수명 비율, blend는 시작색에서 끝색까지 진행한 비율이다.
		// 현재 m_Settings 대신 발생 당시 sample.settings를 읽어 설정 전환 뒤에도 같은 궤적을 유지한다.
		const auto& settings = sample.settings;
		const float life = std::clamp(1.f - sample.ageSeconds / settings.sampleLifetimeSeconds, 0.f, 1.f);
		const float blend = settings.sourceChannels || settings.interpolateColor ? 1.f - life : 0.f;

		// PROJECT_RECONSTRUCTED: source alpha는 유지 시간 동안 초기값의 곱을 유지한 뒤
		// 남은 수명 비율의 제곱으로 감소한다. 일반 모드는 color/endColor alpha와 life 제곱을 사용한다.
		const float heldLife = std::clamp(
			1.f - (std::max)(0.f, sample.ageSeconds - settings.sourceAlphaHoldSeconds) /
					  (settings.sampleLifetimeSeconds - settings.sourceAlphaHoldSeconds),
			0.f,
			1.f);
		const float opacity = settings.sourceChannels
								  ? settings.sourceInitialAlpha * settings.userAlphaScale * heldLife * heldLife
								  : std::lerp(settings.color.w, settings.endColor.w, blend) * life * life;
		const float4_t color{
			std::lerp(settings.color.x, settings.endColor.x, blend),
			std::lerp(settings.color.y, settings.endColor.y, blend),
			std::lerp(settings.color.z, settings.endColor.z, blend),
			opacity};
		const float4_t ambient{
			std::lerp(settings.ambientStart.x, settings.ambientEnd.x, blend),
			std::lerp(settings.ambientStart.y, settings.ambientEnd.y, blend),
			std::lerp(settings.ambientStart.z, settings.ambientEnd.z, blend),
			std::lerp(settings.ambientStart.w, settings.ambientEnd.w, blend)};

		// sample 공통 입력을 먼저 바인딩한다. skinned source 모드의 color.rgb는 rim 색이고
		// ambient는 가산 RGB다. socketed 장비 shader에는 source/ambient 분기가 없다.
		result = shader->Bind_Matrix("g_WorldMatrix", &sample.world);

		if (SUCCEEDED(result))
		{
			result = shader->Bind_RawValue("g_ChargeAfterimageColor", &color, sizeof(color));
		}

		if (!socketed && SUCCEEDED(result))
		{
			const int sourceChannels = settings.sourceChannels ? 1 : 0;
			result = shader->Bind_RawValue("g_ChargeAfterimageSourceChannels", &sourceChannels, sizeof(sourceChannels));

			if (SUCCEEDED(result))
			{
				result = shader->Bind_RawValue("g_ChargeAfterimageAmbientColor", &ambient, sizeof(ambient));
			}
		}

		for (uint32_t mesh = 0u; SUCCEEDED(result) && mesh < model->Get_NumMeshes(); ++mesh)
		{
			if (mesh < 32u && (sample.hiddenMeshMask & (1u << mesh)))
			{
				continue;
			}

			// skinned mesh는 복사한 본 배열, socketed 정적 mesh는 저장 World의 법선 변환을 사용한다.
			const auto& palette = sample.palettes[mesh];

			if (!socketed)
			{
				result = shader->Bind_Matrices("g_BoneMatrices", palette.data(), static_cast<uint32_t>(palette.size()));
			}

			if (socketed)
			{
				auto normal = XMLoadFloat4x4(&sample.world);
				normal.r[3] = XMVectorSet(0, 0, 0, 1);
				float4x4_t inverse;

				XMStoreFloat4x4(&inverse, XMMatrixTranspose(XMMatrixInverse(nullptr, normal)));
				result = shader->Bind_Matrix("g_WorldInvTransposeMatrix", &inverse);
			}

			// 원본 diffuse RGB를 더하는 배율은 두 모드가 공유한다. 0이면 texture 조회도 생략한다.
			if (SUCCEEDED(result))
			{
				result = shader->Bind_RawValue(
					"g_ChargeAfterimageSourceIntensity",
					&settings.sourceColorIntensity,
					sizeof(float));
			}

			if (SUCCEEDED(result) && settings.sourceColorIntensity > 0.f)
			{
				result = model->Bind_Material(shader, "g_DiffuseTexture", mesh, aiTextureType_DIFFUSE, 0);
			}

			// 판단 3. 입력 준비가 모두 성공한 mesh만 기존 잔상 pass로 그린다.
			if (SUCCEEDED(result))
			{
				result = shader->Begin(socketed ? 23u : AFTERIMAGE_PASS);
			}

			// 판단 4. result의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 result에 model->Render(mesh) 값을 저장한다.
			if (SUCCEEDED(result))
			{
				result = model->Render(mesh);
			}
		}
	}

	// 과거 palette는 GPU에만 전달했다. 실패 여부와 무관하게 현재 World를 먼저 복원하고
	// 기존 선택 규칙대로 live palette 또는 socketed 법선 행렬의 복원도 시도한다.
	const HRESULT worldResult = shader->Bind_Matrix("g_WorldMatrix", &liveWorld);
	const auto livePalette = m_View.model == model && m_View.paletteModel ? m_View.paletteModel : model;
	HRESULT poseResult = !socketed && livePalette->Get_NumMeshes() > 0u
							 ? livePalette->Bind_BoneMatrices(
								   shader,
								   "g_BoneMatrices",
								   livePalette == model ? model->Get_NumMeshes() - 1u : 0u)
							 : S_OK;

	if (socketed)
	{
		auto normal = XMLoadFloat4x4(&liveWorld);
		normal.r[3] = XMVectorSet(0, 0, 0, 1);
		float4x4_t inverse;

		XMStoreFloat4x4(&inverse, XMMatrixTranspose(XMMatrixInverse(nullptr, normal)));
		poseResult = shader->Bind_Matrix("g_WorldInvTransposeMatrix", &inverse);
	}

	if (FAILED(result) || FAILED(worldResult) || FAILED(poseResult))
	{
		Suppress_FailedPresentation();
		return FAILED(result) ? result : E_FAIL;
	}

	return S_OK;
}

// 호출자의 표현 종료·재시작 또는 내부 입력 검증 실패에서 시간 이력과 실패 억제를 해제한다.
// 설정은 다음 생성에도 쓰고 m_View의 shared 자원 참조는 다음 view 대입까지 유지한다.
void CSkeletalAfterimage::Reset()
{
	m_Samples.clear();
	m_Model.reset();
	m_Accumulator = 0.f;
	m_PulseBirthSeconds = -1.f;
	m_PulseClockSeconds = -1.f;
	m_SuppressedUntilDisabled = false;
	m_WasEmitting = false;
}

void CSkeletalAfterimage::Set_PresentationView(const MODEL_VIEW& view)
{
	m_View = view;
}

// Effect Model Cue 호출자가 이미 샘플링한 첫 자세를 지정한 나이(초)로 이력에 추가한다.
// 입력 오류는 기존 이력을 보존하고, 모델 교체는 Reset한 뒤 새 view를 채택한다.
// palette 캡처 실패는 Capture_Sample의 격리 규칙을 따르며 완성되지 않은 sample은 등록하지 않는다.
// 직접 호출 · CEffectDocumentRenderer::Render_ModelCues(Effect_DocumentRenderer_Rendering.cpp)
bool CSkeletalAfterimage::Capture_Initial(const MODEL_VIEW& view, const float ageSeconds)
{
	// 판단 1. ageSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!view.model || !Finite(view.world) || !std::isfinite(ageSeconds) || ageSeconds < 0.f ||
		ageSeconds >= m_Settings.sampleLifetimeSeconds)
	{
		return false;
	}

	if (m_Model.lock() != view.model)
	{
		Reset();
	}

	m_View = view;
	m_Model = view.model;
	SAMPLE sample;

	if (!Capture_Sample(view.model, view.world, sample))
	{
		return false;
	}

	sample.ageSeconds = ageSeconds;
	m_Samples.push_back(std::move(sample));
	m_WasEmitting = true;

	while (m_Samples.size() > m_Settings.maxSamples)
	{
		m_Samples.pop_front();
	}

	return true;
}

// Update·Sample_Pulse·Capture_Initial이 공유하는 자세 복사 단계다.
// model 자체를 Clone하지 않고 World·설정·mesh별 본 행렬을 sample의 값으로 소유하게 한다.
// 반환 true만 호출자가 이력에 넣으며, 본 캡처 실패는 기존 잔상도 비우고 재시도를 억제한다.
bool CSkeletalAfterimage::Capture_Sample(
	const shared_ptr<Engine::CModel>& model, const float4x4_t& world, SAMPLE& sample)
{
	sample.world = world;
	sample.settings = m_Settings;

	const bool supplied = m_View.model == model;
	sample.hiddenMeshMask = supplied ? m_View.hiddenMeshMask : 0u;
	sample.palettes.resize(model->Get_NumMeshes());

	// 판단 1. socketed mesh는 본 없이 World로 배치되지만 Render의 mesh 개수 검사에 맞는 배열은 유지한다.
	if (supplied && m_View.socketed)
	{
		return !sample.palettes.empty();
	}

	// 표시 model과 다른 paletteModel을 선택하면 그 모델의 0번 palette를 각 표시 mesh에 복사한다.
	// 지역 shared 참조는 복사 작업 동안 원본 palette 모델의 수명을 유지한다.
	const auto palette = supplied && m_View.paletteModel ? m_View.paletteModel : model;

	for (uint32_t mesh = 0u; mesh < model->Get_NumMeshes(); ++mesh)
	{
		if (!palette->Capture_BoneMatrices(palette == model ? mesh : 0u, sample.palettes[mesh]))
		{
			Suppress_FailedPresentation();
			return false;
		}
	}

	return !sample.palettes.empty();
}

// 실제 모델의 pose/animation은 건드리지 않는다. 일반 Update의 emitting 해제 또는 Reset이 억제를 푼다.
void CSkeletalAfterimage::Suppress_FailedPresentation()
{
	// 판단 1. 캡처·draw·복원 실패에서 잔상 이력만 폐기하고 같은 활성 구간의 반복 실패를 억제한다.
	m_Samples.clear();
	m_Accumulator = 0.f;

	if (!m_SuppressedUntilDisabled)
	{
		OutputDebugStringA("[Client][Afterimage] Pose history isolated; live actor presentation is preserved.\n");
	}

	m_SuppressedUntilDisabled = true;
}

NS_END
