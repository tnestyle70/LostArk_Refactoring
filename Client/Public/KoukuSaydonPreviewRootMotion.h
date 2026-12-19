#pragma once

#include "Client_StdDefines.h"

// 쿠크 로컬 미리보기의 원본 루트 변위와 공중 이동을 시각별로 계산하는 상태·이벤트 자료형과 함수 계약을 선언한다.

#include "KoukuAnimationData.h"
#include "Model.h"

NS_BEGIN(Client)

struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;

// A source-clock evaluator for the existing local preview actors. It does not
// advance animation, own world transforms, or participate in Server gameplay.
class CKoukuSaydonPreviewRootMotion final
{
public:
	~CKoukuSaydonPreviewRootMotion();

public:
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
	static bool Allows_AutomaticMotion(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview (rows에 member.animations 전달)
	bool Prepare(
		const shared_ptr<Engine::CModel>& model,
		const vector<KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE>& rows,
		float verticalScale,
		string& status,
		float horizontalScale = 1.f);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
	bool Begin_Suppression();
	// Empty yaw span returns displacement in the model's actor frame. Otherwise
	// each row keeps the facing captured for its own stage, even after a seek.
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Sample_KoukuSaydonCompositionPreview
	bool Sample_Displacement(double clockMs, span<const float> rowYawDegrees, float3_t& outDisplacement) const;
	// KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Prepare_Airborne에서 지역 선언에 쓰는 형식이다.
	struct AIRBORNE_EVENT final
	{
		string occurrenceId, phase;
		string targetPositionPolicy = "APPEAR", selectedEffectGroupId;
		uint32_t clockMs = 0u, durationMs = 0u;
		double heightM = 0.0;
		float3_t destination{};
		// 로컬 Parent의 자식 경계만 사용하는 비저장 입력이다. yaw-only는 위치·추적 누적을 유지한다.
		bool previewChildReset = false, resetPosition = false;
		optional<float> resetYawDegrees;
		size_t windowIndex = SIZE_MAX;
		double sourceUp = 0.0, remainingMinimumUp = 0.0;
		vector<pair<double, double>> landingPrefixUp;
	};
	// 기존 teleport/Albion 표본에 로컬 자식 경계의 spawn reset을 더한다.
	// previewSpawnPosition은 호출 중만 차용하며 event가 값을 복사한다. 실패 시 기존 준비 상태를 유지한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
	bool Prepare_Airborne(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		string& status,
		const float3_t* previewSpawnPosition = nullptr);
	// 소유 객체의 m_AirborneEvents에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuSaydonPresentationPlayer::Begin_BundlePreview(KoukuSaydonPresentationPlayer.cpp)
	const vector<AIRBORNE_EVENT>& Airborne_Events() const
	{
		return m_AirborneEvents;
	}
	// Target positions are pinned by the presentation owner in event order;
	// APPEAR policy samples on appearance; SELECT policy reuses its captured ground point.
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreviewPose 내부 람다
	bool Sample_AirbornePosition(
		double clockMs,
		span<const float> rowYawDegrees,
		const float3_t& initialPosition,
		span<const float3_t> selectionPositions,
		float3_t& output) const;
	// 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::~CKoukuSaydonPreviewRootMotion
	void Reset();

private:
	// KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Prepare에서 지역 선언에 쓰고, CKoukuSaydonPreviewRootMotion::Sample_Window에서 매개변수로 받는다.
	struct WINDOW final
	{
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE row;
		double nativeMs = 0.0, sourceStart = 0.0, sourceEnd = 0.0, maxAgeMs = 0.0;
		float ticksPerSecond = 0.f, nativeTicks = 0.f;
		float3_t baseline{}, cycle{}, completed{};
		double albionTakeoffUp = 0.0;
		bool trackingOwnsHorizontal = false;
	};
	// 대표 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Prepare (ageMs에 window.maxAgeMs 전달)
	bool Sample_Window(const WINDOW& window, double ageMs, float3_t& output) const;
	// 대표 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Prepare_Airborne (output에 event.sourceUp 전달)
	bool Sample_AirborneUp(size_t windowIndex, double clockMs, double& output) const;
	vector<AIRBORNE_EVENT> m_AirborneEvents;
	weak_ptr<Engine::CModel> m_Model;
	vector<WINDOW> m_Windows;
	uint32_t m_RootIndex = UINT32_MAX;
	float m_VerticalScale = 1.f;
	float m_HorizontalScale = 1.f;
	Engine::CModel::ROOT_MOTION_SUPPRESSION_STATE m_PreviousSuppression;
	bool m_SuppressionActive = false;

};
NS_END
