#pragma once

#include "Client_StdDefines.h"

// 이펙트 편집 세션에 통합 리소스·모델·월드 소품·시간축 미리보기를 연결하는 Workbench 상태와 계약을 정의한다.

#include "EffectEditingSession.h"
#include "EffectCompositionModelPreview.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "EffectCompositionWorldResource.h"

NS_BEGIN(Client)

class CEffect_Tool_V2;
class CEffectCompositionWorkbench final
{
public:
	CEffectCompositionWorkbench(
		ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, CEffect_Tool_V2& resourceEditor);
	~CEffectCompositionWorkbench();

public:
	// 이펙트 합성 워크벤치를 열린 상태로 설정해 다음 Render에서 창을 표시하게 한다.
	void Open();
	// 현재 m_Open 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Open() const
	{
		return m_Open;
	}
	void Render();
	void Update(float dt, bool active);
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render
	void Deactivate();
	// 지정한 플레이어를 합성 워크벤치의 모델에 전달해 재생 대상을 연결한다.
	void Set_Player(CKoukuSaydonPresentationPlayer* player);
	// 보류된 상호작용 요청을 읽고 플래그를 해제한다. 같은 요청을 두 번 소비하지 않는다.
	bool Consume_InteractionRequest();

private:
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	void Refresh_Inventory();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Resources
	void Load_WorldObjects();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render
	void Render_Toolbar();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render
	void Render_Resources();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render
	void Render_Detail();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Detail
	void Render_ModelResources();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render
	void Render_Timeline();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Update
	bool Play(bool reset);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Sample
	void Stop();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Update
	void Sample(bool seek);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play (pivot에 playback.PivotWorld 전달)
	bool Resolve_Anchor(float4x4_t& pivot);
	bool Sample_Anchor(float seconds, float4x4_t& pivot, string& error) const;
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play
	void Record_Anchor();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play
	void Reset_AnchorHistory();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Detail
	void Edited();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	void Capture_Context();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	void Restore_Context();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Update
	uint32_t DurationMs() const;
	ComPtr<ID3D11Device> m_Device;
	ComPtr<ID3D11DeviceContext> m_Context;
	CEffect_Tool_V2& m_ResourceEditor;
	CEffectEditingSession m_Edit;
	CEffectCompositionModelPreview m_Model;
	vector<EFFECT_V2_RESOURCE_SUMMARY> m_Inventory;
	vector<EFFECT_COMPOSITION_WORLD_RESOURCE> m_WorldObjects;
	uint32_t m_WorldRevision = 0;
	string m_Status, m_WorldStatus, m_AnchorMember, m_InventorySelection;
	string m_DragChild;
	set<string> m_Muted;
	string m_Solo;
	shared_ptr<EFFECT_V2_PIVOT_HISTORY> m_AnchorHistory = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
	float m_LastRecordedSeconds = -1.f;
	float4x4_t m_LastRecordedPivot{};
	float4x4_t m_WorldPivot{};
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> m_PlaySnapshot;
	uint32_t m_Handle = 0, m_DragStart = 0, m_DragDuration = 0;
	int m_DragKind = 0;
	float m_DragX = 0.f;
	double m_ClockMs = 0.0;
	float m_Zoom = 80.f;
	int m_CreateType = 2;
	int m_AnchorKind = 0;
	char m_Name[256] = {}, m_Filter[192] = {};
	bool m_Open = false, m_Interaction = false, m_InventoryLoaded = false, m_WorldLoaded = false;
	bool m_Playing = false, m_Paused = false, m_Loop = false, m_PreviewDirty = false;

};
NS_END
