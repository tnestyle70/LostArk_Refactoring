#pragma once

// Client의 공통 선언과 값 타입을 사용한다. 별도 GameObject나 Component를 생성하지 않는다.
#include "Client_Defines.h"
// 저장할 월드·본 행렬과 색의 실제 타입 정의가 필요하다.
#include "Engine_Defines.h"
// 시간순 잔상의 뒤에 새 자세를 넣고 앞에서 가장 오래된 자세를 제거한다.

// 표시 자원의 공유 참조와 모델 교체를 감지할 비소유 참조를 구분한다.

// 잔상마다 메시별 본 행렬을 값으로 복사한다.

// 헤더에서는 공유 포인터와 함수 인자로만 사용하므로 실제 구현은 CPP에서 포함한다.
NS_BEGIN(Engine)
class CModel;
class CShader;
NS_END

NS_BEGIN(Client)

// 발탄·쿠크 배우와 Effect_DocumentRenderer가 각자의 잔상 이력을 소유할 때 사용하는 Client 표현 상태다.
// 호출자가 이미 계산한 현재 자세를 저장하고, 기존 CModel을 과거 월드·본 행렬로 잠시 다시 그린다.
// 모델을 Clone하거나 애니메이션·이동·충돌을 별도로 진행하지 않아 원래 배우의 실행 상태와 잔상을 분리한다.
// Configure/Update/Render는 같은 인스턴스에 대해 직렬로 호출해야 한다. 내부 잠금은 제공하지 않는다.
class CSkeletalAfterimage final
{
public:
	// 어느 자원을 어떤 자세로 캡처할지 지정하는 입력이다. 잔상 생성 규칙인 SETTINGS와 구분한다.
	// Set_PresentationView/Capture_Initial이 값을 복사하며, shared_ptr는 선택 자원의 수명을 함께 유지한다.
	// Character.cpp의 CCharacter::Collect_PresentationAfterimageModels에서 지역 선언에 쓰고, Part_Body.h의 CPart_Body::Get_AfterimageView에서 매개변수로 받는다.
	struct MODEL_VIEW final
	{
		// 그릴 메시와 자세를 읽을 모델이 다를 수 있다. paletteModel이 없으면 model에서 본을 읽는다.
		shared_ptr<Engine::CModel> model, paletteModel;
		// 호출자가 Render에 넘길 셰이더의 공유 참조다. Render의 실제 바인딩 대상은 그 함수의 인자다.
		shared_ptr<Engine::CShader> shader;
		// 호출자가 부착·부모 변환까지 계산한 월드 행렬을 캡처 시점의 값으로 보관한다.
		float4x4_t world{};
		// 하위 32개 메시 중 숨길 비트를 지정한다. 메시 자원을 삭제하는 설정은 아니다.
		uint32_t hiddenMeshMask = 0u;
		// 본에 부착된 정적 메시라면 본 palette 대신 월드·법선 행렬과 정적 잔상 pass를 사용한다.
		bool socketed = false;
	};

	// 호출자가 만드는 잔상 생성·표현 설정이다. Configure가 검증한 뒤 m_Settings에 값으로 저장한다.
	// 실제 과거 자세는 SAMPLE에 따로 보관하고, 각 SAMPLE은 생성 당시의 SETTINGS도 함께 복사한다.
	// 이 구조체 전체를 GPU에 보내지 않는다. Render가 수명·색을 계산해 필요한 셰이더 입력만 전달한다.
	// Body_Valtan.cpp의 CBody_Valtan::Initialize에서 지역 선언에 쓰고, SkeletalAfterimage.cpp의 CSkeletalAfterimage::Configure에서 매개변수로 받는다.
	struct SETTINGS final
	{
		// 연속 생성의 대기 간격(초). Update는 한 호출에서 현재 자세 하나만 캡처한다.
		float sampleIntervalSeconds = .05f;
		// 생성한 자세가 남는 시간(초). 수명 비율과 제거 시점의 기준이다.
		float sampleLifetimeSeconds = .25f;
		// 보관할 자세 수의 상한. 새 자세 추가 후 넘치면 가장 오래된 자세부터 제거한다.
		uint32_t maxSamples = 6u;
		// 일반 모드의 시작 RGB·alpha. RGB는 HDR이므로 1을 넘을 수 있다.
		// sourceChannels 모드에서는 RGB를 rim 시작색으로 쓰며 alpha는 아래 전용 입력으로 계산한다.
		float4_t color{1.8f, 1.8f, 1.8f, .38f};
		// 위치 변화가 작아도 본 행렬이 달라졌다면 새 자세를 남길지 결정한다.
		bool capturePoseChanges = false;
		// 일반 모드에서 수명에 따라 color를 endColor로 보간한다. source 모드는 항상 보간한다.
		bool interpolateColor = false;
		// 원래 diffuse 텍스처 RGB에 곱할 배율. 0이면 해당 색 조회를 생략한다.
		float sourceColorIntensity = 0.f;
		// 일반 모드의 끝 RGB·alpha 또는 source 모드의 rim 끝 RGB다. source 모드에서는 w를 쓰지 않는다.
		float4_t endColor{1.f, 1.f, 1.f, 1.f};
		// 스키닝 잔상 pass에서 원본 TrailGhost의 rim·ambient·alpha 입력을 나누어 해석한다.
		// 원본 native 셰이더 자체를 실행하는 설정은 아니다. 정적 socketed pass에는 이 채널 분기가 없다.
		bool sourceChannels = false;
		// source 모드의 초기 alpha와 사용자가 정한 배율. 각각을 보관하되 곱은 1 이하로 검증한다.
		float sourceInitialAlpha = 1.f;
		float userAlphaScale = 1.f;
		// source alpha를 유지하는 시간(초). 이후 남은 수명의 제곱으로 감쇠하므로 전체 수명보다 짧아야 한다.
		float sourceAlphaHoldSeconds = 0.f;
		// source 모드에서 수명에 따라 보간해 더하는 RGB다. 현재 잔상 PS는 두 값의 w를 사용하지 않는다.
		float4_t ambientStart{0.f, 0.f, 0.f, 0.f};
		float4_t ambientEnd{0.f, 0.f, 0.f, 0.f};
	};

public:
	// 배우 초기화·표현 갱신과 모델 cue가 사용한다. 잘못된 후보는 false로 거절하고 기존 상태를 유지한다.
	// 동일한 설정도 성공이다. 변경 시 일반 전환은 Reset, source→source 전환은 기존 SAMPLE을 보존한다.
	// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Initialize
	bool Configure(const SETTINGS& settings);

	// 호출자가 갱신한 현재 자세를 소비한다. 먼저 기존 잔상을 노화·제거하고 emitting 중 새 자세를 캡처한다.
	// emitting=false여도 남은 잔상은 수명만큼 계속 사라진다. 잘못된 입력·모델 교체는 이력을 초기화한다.
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues (model에 resource.pModel 전달)
	// deltaSeconds는 이번 갱신에서 경과한 시간(초)이다.
	void Update(float deltaSeconds, bool emitting, const shared_ptr<Engine::CModel>& model, const float4x4_t& world);
	// 쿠크 카운터 등의 절대 표현 clock(초)에 맞춰 주기당 한 자세를 표시한다.
	// 연속 이력을 만드는 Update와 달리 한 자세를 교체하며, 시간 역행·모델 교체는 이전 이력을 버린다.
	// 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Update_Afterimages 내부 람다
	void Sample_Pulse(float elapsedSeconds, const shared_ptr<Engine::CModel>& model, const float4x4_t& world);
	// 배우 또는 모델 cue의 렌더 단계에서 각 SAMPLE의 과거 월드·본 행렬과 당시 색 설정으로 그린다.
	// 이력 draw를 시도한 뒤에는 실패해도 현재 월드·palette/법선 입력 복원을 시도한다.
	// 이력이 없거나 입력 검사에서 이력을 초기화한 경우에는 S_FALSE를 반환한다.
	// 대표 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Render_Afterimages (liveWorld에 weapon.BoneRoot 전달)
	HRESULT Render(
		const shared_ptr<Engine::CModel>& model,
		const shared_ptr<Engine::CShader>& shader,
		const float4x4_t& liveWorld);
	// 재생 종료·모델 교체 등에서 이력·clock·실패 억제를 비운다. 설정과 m_View의 공유 자원은 유지한다.
	// 대표 호출 위치 · SkeletalAfterimage.cpp의 CSkeletalAfterimage::Update
	void Reset();

public:
	// live owner의 몸체·장비별 표시 자원을 선택한다. 다음 대입 또는 객체 소멸 때 이전 공유 참조가 해제된다.
	// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues
	void Set_PresentationView(const MODEL_VIEW& view);
	// cue 시작 시 이미 계산한 첫 자세를 지정 나이(초)로 추가한다. 늦게 진입한 cue의 수명도 맞출 수 있다.
	// 입력 거절은 false다. 본 캡처 실패는 반복 표시 실패를 억제하고 이전 이력을 비울 수 있다.
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues
	bool Capture_Initial(const MODEL_VIEW& view, float ageSeconds);
	// 배우가 잔상이 남아 있는 동안 렌더 제출을 이어갈지 판단할 때 사용한다.
	// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Update_Late
	bool Has_Samples() const
	{
		return !m_Samples.empty();
	}

private:
	// 잔상 한 개의 캡처 결과다. 현재 배우가 이동·애니메이션을 진행해도 아래 값은 함께 바뀌지 않는다.
	// SkeletalAfterimage.cpp의 CSkeletalAfterimage::Update에서 지역 선언에 쓰고, CSkeletalAfterimage::Capture_Sample에서 매개변수로 받는다.
	struct SAMPLE final
	{
		float4x4_t world{};
		// 메시 인덱스별 본 행렬 목록. socketed 메시에서는 바깥쪽 메시 수만 유지한다.
		vector<vector<float4x4_t>> palettes;
		float ageSeconds = 0.f;
		uint32_t hiddenMeshMask = 0u;
		// 기존 잔상이 생성 당시 수명·색으로 마저 사라지도록 설정을 값 복사한다.
		SETTINGS settings;
	};

	// 현재 월드·설정·숨김 mask와 선택 모델의 본 palette를 출력 SAMPLE에 복사한다.
	// 호출자가 완성된 SAMPLE만 이력에 넣는다. 본 조회 실패는 표시 실패 억제 경로로 넘긴다.
	// 대표 호출 위치 · SkeletalAfterimage.cpp의 CSkeletalAfterimage::Update
	bool Capture_Sample(const shared_ptr<Engine::CModel>& model, const float4x4_t& world, SAMPLE& sample);
	// 캡처·렌더 실패 이력을 제거하고 반복 실패를 억제한다. 일반 Update의 emitting 해제 또는 Reset으로 풀린다.
	// 대표 호출 위치 · SkeletalAfterimage.cpp의 CSkeletalAfterimage::Render
	void Suppress_FailedPresentation();

private:
	// 표시 자원의 공유 소유와 캡처 규칙. Reset만으로는 둘을 폐기하지 않는다.
	MODEL_VIEW m_View;
	SETTINGS m_Settings;
	// 각 자세·palette·설정 사본의 소유자다. 개수 제한은 복사·보관·반복 draw의 증가도 제한한다.
	deque<SAMPLE> m_Samples;
	// 현재 이력을 만든 모델의 비소유 식별자. 모델 교체 시 다른 모델의 본 palette를 재사용하지 않게 한다.
	weak_ptr<Engine::CModel> m_Model;
	// 연속 생성에서 아직 소비하지 않은 시간(초). 주기를 넘긴 나머지를 다음 Update로 넘긴다.
	float m_Accumulator = 0.f;
	// 실패한 재생 구간에서 매 프레임 같은 표시 실패를 반복하지 않기 위한 상태다.
	bool m_SuppressedUntilDisabled = false;
	// source 재생 시작의 첫 자세를 간격 대기 없이 캡처할지 판단한다.
	bool m_WasEmitting = false;
	// 절대 clock의 역행과 주기 교체 감지용이다. -1은 아직 기록이 없음을 뜻한다.
	float m_PulseClockSeconds = -1.f;
	float m_PulseBirthSeconds = -1.f;
};

NS_END
