#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Loading_CharacterFaceSlider.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

/* Applies the retail face customizing sliders to a character's skeleton. Each
slider is an additive pose with three keys (extreme / neutral / extreme); the
slider weight 0..1 walks those keys, so 0.5 is the untouched face. The result
is written through CModel::Set_BoneLocalMatrix after the animation posed the
skeleton, the same secondary-motion seam the bone chains use.

Bone locals are composed as delta * base, where base is the local matrix the
animation (or the rest pose, for bones no body clip keys) produced this frame.
The base is re-read whenever the bone's local differs from what this class wrote
last, so a facial clip that keys the same bone still drives it. */
class CFaceCustomizeApplier final
{
public:
	// 대표 호출 위치 · Character.h의 CCharacter::Has_FaceSliders
	// m_Sliders의 원소 수를 반환한다.
	size_t Get_SliderCount() const
	{
		return m_Sliders.size();
	}
	const string& Get_SliderId(size_t iSlider) const;
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_FaceTab
	f32_t Get_Weight(size_t iSlider) const;
	// 호출 위치 · Character.h의 CCharacter::Set_FaceSliderWeight
	bool_t Set_Weight(size_t iSlider, f32_t fWeight);
	// 호출 위치 · Character.h의 CCharacter::Reset_FaceSliders
	void Reset_Weights();

	/* Call once per frame after the animation update and before anything
	reads bone matrices for skinning. Refreshes the combined matrices itself.
	Does nothing until Initialize succeeded. */
	// 호출 위치 · Character.cpp의 CCharacter::Apply_FaceAndBoneChains
	void Apply(const shared_ptr<Engine::CModel>& pModel);

private:
	// 얼굴 슬라이더를 적용할 본의 기준 행렬과 마지막으로 쓴 행렬을 보관한다. hasLastWritten으로 이전 적용 결과가 있는지 구분한다.
	struct BONE_STATE
	{
		uint32_t iBoneIndex = 0u;
		float4x4_t Base{};
		float4x4_t LastWritten{};
		bool_t hasLastWritten = false;
	};
	// CFaceCustomizeApplier::SLIDER가 Bones의 원소로 보관한다. 한 원소에는 iBoneState, Keys 값이 함께 들어간다.
	struct SLIDER_BONE
	{
		size_t iBoneState = 0u;
		array<FACE_SLIDER_KEY, FACE_SLIDER_KEY_COUNT> Keys{};
	};
	// 얼굴 사용자 설정의 슬라이더 ID에 영향을 받는 본 목록과 현재 가중치를 묶는다. 초기화 이후 가중치를 다시 설정할 수 있다.
	struct SLIDER
	{
		string strId;
		vector<SLIDER_BONE> Bones;
		f32_t fWeight = 0.5f;
	};

	size_t Find_Or_Add_BoneState(uint32_t iBoneIndex);
	static matrix_t Evaluate_Delta(const array<FACE_SLIDER_KEY, FACE_SLIDER_KEY_COUNT>& Keys, f32_t fWeight);

private:
	vector<SLIDER> m_Sliders;
	vector<BONE_STATE> m_BoneStates;
	/* Per-frame scratch: accumulated delta per bone state, reused to avoid
	allocating in the update loop. */
	vector<float4x4_t> m_AccumulatedDeltas;
	vector<bool_t> m_AccumulatedTouched;

public:
	/* Resolves every bone name against the model. A slider whose bones are all
	missing is dropped; a missing bone inside an otherwise valid slider is
	skipped. Returns false when no slider survived. */
	// 호출 위치 · Character.cpp의 CCharacter::Load_FaceSliders
	bool_t Initialize(const shared_ptr<Engine::CModel>& pModel, const FACE_SLIDER_DOCUMENT& Document);
};

NS_END
