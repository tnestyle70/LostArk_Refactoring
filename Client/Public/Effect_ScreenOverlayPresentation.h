#pragma once

#include "Client_Defines.h"
#include "PresentationProvider.h"

NS_BEGIN(Client)

class CEffectScreenOverlayPresentation final : public Engine::IPresentationProvider,
											   public enable_shared_from_this<CEffectScreenOverlayPresentation>
{
public:
	// Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Parse_SourceDocument에서 TextureAssetIds·strPresentationId 필드에 값을 기록한다.
	// Loading_EffectCatalog.cpp의 EffectCatalogSource::Stage_SourceScreenOverlayBinding에서 strPresentationId 값을 읽는다.
	struct SOURCE_DOCUMENT_MANIFEST final
	{
		string strPresentationId;
		vector<string> TextureAssetIds;
	};

	// 호출 위치 · Loading_EffectCatalog.cpp의 EffectCatalogSource::Stage_SourceScreenOverlayBinding
	// Staged의 값을 출력 참조 OutManifest로 옮긴다.
	static bool_t Parse_SourceDocument(
		string_view strUtf8Json, SOURCE_DOCUMENT_MANIFEST& OutManifest, string& strOutError);

	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Initialize
	shared_ptr<CEffectScreenOverlayPresentation> Clone_PlaybackInstance() const;

	// 호출 위치 · Effect_Presentation.cpp의 Prepare_ProductScreenOverlayTemplateFromBinding
	bool_t Stage_AndCommit(string_view strUtf8Json, string& strOutError);
	HRESULT Start();
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Reset
	HRESULT Seek(f32_t fElapsedSeconds);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Advance_Preview
	HRESULT Update(f32_t fDeltaSeconds);
	// 대표 호출 위치 · Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Update
	void Stop();
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_Visible
	void Cancel();
	HRESULT Queue_Frame();
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation
	// value 값을 m_fBloomIntensity에 보관한다.
	void Set_BloomIntensity(f32_t value);

	// 호출 위치 · Effect_Presentation.cpp의 Prepare_ProductScreenOverlayTemplateFromBinding
	// 이 객체에 저장된 m_iCommittedGeneration 값을 반환한다.
	uint64_t Get_CommittedGeneration() const
	{
		return m_iCommittedGeneration;
	}
	// 소유 객체의 m_strPresentationId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Prepare_ProductScreenOverlayTemplateFromBinding(Effect_Presentation.cpp)
	const string& Get_PresentationId() const
	{
		return m_strPresentationId;
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Begin_PresentationSubmission
	// m_PreparedOverlays의 원소 수를 반환한다.
	size_t Get_PreparedOverlayCount() const
	{
		return m_PreparedOverlays.size();
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation
	size_t Get_ActiveOverlayCount() const;
	// 이 객체에 저장된 m_fElapsedSeconds(초) 값을 반환한다.
	f32_t Get_ElapsedSeconds() const
	{
		return m_fElapsedSeconds;
	}
	// 대표 호출 위치 · Effect_Presentation.cpp의 Apply_ProductScreenOverlayReceipt
	// 이 객체에 저장된 m_fMaximumEndSeconds(초) 값을 반환한다.
	f32_t Get_MaximumEndSeconds() const
	{
		return m_fMaximumEndSeconds;
	}
	// 호출 위치 · Effect_Object.h의 CEffectObject::Is_Finished
	// 현재 m_bPlaying 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Playing() const
	{
		return m_bPlaying;
	}

	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Begin_PresentationSubmission
	void Begin_PresentationSubmission() override;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation (반환값을 hOverlayResult에 저장)
	HRESULT Submit_Presentation() override;
	// 화면 오버레이의 제출 실패를 해당 표현 단위로 격리할 수 있음을 관리자에 알린다.
	// 가상 호출 경로 · CEffectScreenOverlayPresentation::Is_PresentationFailureIsolated(Effect_ScreenOverlayPresentation.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	bool_t Is_PresentationFailureIsolated() const override
	{
		return true;
	}
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation
	// 이 객체에 저장된 m_eLastFailureScope 값을 반환한다.
	Engine::PRESENTATION_FAILURE_SCOPE Get_PresentationFailureScope() const override
	{
		return m_eLastFailureScope;
	}

private:
	// Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Stage_AndCommit에서 Desc·fAlphaEnd 필드에 값을 기록한다.
	// Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Submit_Presentation에서 Desc·fAlphaStart 값을 읽는다.
	struct PREPARED_OVERLAY final
	{
		string strOverlayId;
		f32_t fStartSeconds = 0.f;
		f32_t fLifetimeSeconds = 0.f;
		f32_t fAlphaStart = 1.f;
		f32_t fAlphaEnd = 0.f;
		Engine::PRESENTATION_SCREEN_OVERLAY_DESC Desc;
	};

	ComPtr<ID3D11Device> m_pDevice;
	vector<PREPARED_OVERLAY> m_PreparedOverlays;
	string m_strPresentationId;
	uint64_t m_iCommittedGeneration = 0u;
	f32_t m_fElapsedSeconds = 0.f;
	f32_t m_fBloomIntensity = 1.3f;
	f32_t m_fMaximumEndSeconds = 0.f;
	bool_t m_bPlaying = false;
	Engine::PRESENTATION_FAILURE_SCOPE m_eLastFailureScope = Engine::PRESENTATION_FAILURE_SCOPE::NONE;

public:
	explicit CEffectScreenOverlayPresentation(ComPtr<ID3D11Device> pDevice);
	// CEffectScreenOverlayPresentation의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~CEffectScreenOverlayPresentation() override = default;
	// 대표 호출 위치 · Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Clone_PlaybackInstance (반환값을 Instance에 저장)
	static shared_ptr<CEffectScreenOverlayPresentation> Create(ComPtr<ID3D11Device> pDevice);
};

NS_END
