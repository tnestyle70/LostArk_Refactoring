#include "FaceCustomizeApplier.h"
#include "Client_StdDefines.h"
#include "Model.h"

static constexpr f32_t NEUTRAL_WEIGHT = 0.5f;
static constexpr f32_t WEIGHT_EPSILON = 1e-4f;
static constexpr f32_t MATRIX_EPSILON = 1e-5f;

// 호출 위치 · CFaceCustomizeApplier::Apply
// 두 4×4 행렬의 대응 성분을 순회해 같은 얼굴 본 변환인지 검사한다.
static bool_t Is_Same_Matrix(const float4x4_t& A, const float4x4_t& B)
{
	const f32_t* pA = &A._11;
	const f32_t* pB = &B._11;

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0; i < 16; ++i)
	{
		// 판단 1-1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (std::fabs(pA[i] - pB[i]) > MATRIX_EPSILON)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CFaceCustomizeApplier::Apply
// DirectX 행렬을 4×4 저장형으로 옮겨 모든 성분이 유한한지 확인한다.
static bool_t Is_Finite(fmatrix_t M)
{
	float4x4_t Stored;

	XMStoreFloat4x4(&Stored, M);

	const f32_t* pValues = &Stored._11;

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0; i < 16; ++i)
	{
		if (!std::isfinite(pValues[i]))
		{
			return false;
		}
	}

	return true;
}

NS_BEGIN(Client)
// 호출 위치 · CFaceCustomizeApplier::Initialize
// state를 m_BoneStates의 끝에 추가한다.
size_t CFaceCustomizeApplier::Find_Or_Add_BoneState(const uint32_t iBoneIndex)
{
	// 판단 1. state 항목을 m_BoneStates 끝에 추가해 수집한 순서를 보존한다.
	for (size_t i = 0; i < m_BoneStates.size(); ++i)
	{
		if (m_BoneStates[i].iBoneIndex == iBoneIndex)
		{
			return i;
		}
	}

	BONE_STATE state;
	state.iBoneIndex = iBoneIndex;
	m_BoneStates.push_back(state);

	return m_BoneStates.size() - 1;
}

// 직접 호출 · CCustomizingView::Apply_Appearance(CustomizingView.cpp)
// iSlider 값이 m_Sliders.size() 미만인 경우 m_Sliders[iSlider].strId를 반환한다. 그 밖에는 Empty를 반환한다.
const string& CFaceCustomizeApplier::Get_SliderId(const size_t iSlider) const
{
	static const string Empty;

	return iSlider < m_Sliders.size() ? m_Sliders[iSlider].strId : Empty;
}

// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_FaceTab
// iSlider 값이 m_Sliders.size() 미만인 경우 m_Sliders[iSlider].fWeight를 반환한다. 그 밖에는 NEUTRAL_WEIGHT를 반환한다.
f32_t CFaceCustomizeApplier::Get_Weight(const size_t iSlider) const
{
	return iSlider < m_Sliders.size() ? m_Sliders[iSlider].fWeight : NEUTRAL_WEIGHT;
}

// 유효한 슬라이더 인덱스와 유한한 가중치만 허용한다. 실제 저장할 가중치는 0~1로 제한한다.
// 직접 호출 위치 · CCharacter::Set_FaceSliderWeight(Character.h).
bool_t CFaceCustomizeApplier::Set_Weight(const size_t iSlider, const f32_t fWeight)
{
	// 판단 1. fWeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (iSlider >= m_Sliders.size() || !std::isfinite(fWeight))
	{
		return false;
	}

	m_Sliders[iSlider].fWeight = std::clamp(fWeight, 0.f, 1.f);

	return true;
}

// 모든 얼굴 슬라이더의 가중치를 같은 중립값으로 되돌린다.
void CFaceCustomizeApplier::Reset_Weights()
{
	// 판단 1. m_Sliders에는 개별 적용 대상이 들어 있다. slider.fWeight 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (SLIDER& slider : m_Sliders)
	{
		slider.fWeight = NEUTRAL_WEIGHT;
	}
}

// 호출 위치 · Character.cpp의 CCharacter::Apply_FaceAndBoneChains
// Evaluate_Delta에 target.Keys, slider.fWeight를 인자로 전달한다.
void CFaceCustomizeApplier::Apply(const shared_ptr<Engine::CModel>& pModel)
{
	if (nullptr == pModel || m_Sliders.empty() || m_BoneStates.empty())
	{
		return;
	}

	std::fill(m_AccumulatedTouched.begin(), m_AccumulatedTouched.end(), false);

	for (const SLIDER& slider : m_Sliders)
	{
		// 판단 1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (std::fabs(slider.fWeight - NEUTRAL_WEIGHT) <= WEIGHT_EPSILON)
		{
			continue;
		}

		for (const SLIDER_BONE& target : slider.Bones)
		{
			const matrix_t Delta = Evaluate_Delta(target.Keys, slider.fWeight);
			float4x4_t& Accumulated = m_AccumulatedDeltas[target.iBoneState];

			if (m_AccumulatedTouched[target.iBoneState])
			{
				XMStoreFloat4x4(&Accumulated, Delta * XMLoadFloat4x4(&Accumulated));
			}
			else
			{
				XMStoreFloat4x4(&Accumulated, Delta);
			}

			m_AccumulatedTouched[target.iBoneState] = true;
		}
	}

	bool_t isWritten = false;

	for (size_t i = 0; i < m_BoneStates.size(); ++i)
	{
		BONE_STATE& state = m_BoneStates[i];
		matrix_t Current;

		if (!pModel->Get_BoneLocalMatrix(state.iBoneIndex, Current))
		{
			continue;
		}

		float4x4_t CurrentStored;

		XMStoreFloat4x4(&CurrentStored, Current);

		/* The animation rewrote this bone since our last write (or this is the
		first frame): what it produced is the new base. Otherwise the current value
		is our own previous composite and the stored base still applies. */
		if (!state.hasLastWritten || !Is_Same_Matrix(CurrentStored, state.LastWritten))
		{
			state.Base = CurrentStored;
		}

		matrix_t Result = XMLoadFloat4x4(&state.Base);

		if (m_AccumulatedTouched[i])
		{
			Result = XMLoadFloat4x4(&m_AccumulatedDeltas[i]) * Result;
		}

		if (!Is_Finite(Result))
		{
			continue;
		}

		XMStoreFloat4x4(&state.LastWritten, Result);
		state.hasLastWritten = true;

		if (!Is_Same_Matrix(state.LastWritten, CurrentStored))
		{
			pModel->Set_BoneLocalMatrix(state.iBoneIndex, Result);
			isWritten = true;
		}
	}

	if (isWritten)
	{
		pModel->Refresh_BoneCombinedMatrices();
	}
}

// 호출 위치 · CFaceCustomizeApplier::Apply
// 회전 쿼터니언을 행렬로 변환한다. 계산 입력은 vRotation이다.
matrix_t CFaceCustomizeApplier::Evaluate_Delta(
	const array<FACE_SLIDER_KEY, FACE_SLIDER_KEY_COUNT>& Keys, const f32_t fWeight)
{
	/* Weight 0..1 maps onto keys 0..2 with key 1 (neutral) at 0.5. */
	const f32_t fTrack = std::clamp(fWeight, 0.f, 1.f) * static_cast<f32_t>(FACE_SLIDER_KEY_COUNT - 1);
	const size_t iFrom = (fTrack < 1.f) ? 0u : 1u;
	const size_t iTo = iFrom + 1u;
	const f32_t fBlend = fTrack - static_cast<f32_t>(iFrom);

	const vector_t vPositionFrom = XMLoadFloat3(&Keys[iFrom].vPosition);
	const vector_t vPositionTo = XMLoadFloat3(&Keys[iTo].vPosition);
	const vector_t vRotationFrom = XMQuaternionNormalize(XMLoadFloat4(&Keys[iFrom].vRotation));
	const vector_t vRotationTo = XMQuaternionNormalize(XMLoadFloat4(&Keys[iTo].vRotation));

	const vector_t vPosition = XMVectorLerp(vPositionFrom, vPositionTo, fBlend);
	const vector_t vRotation = XMQuaternionSlerp(vRotationFrom, vRotationTo, fBlend);

	return XMMatrixRotationQuaternion(vRotation) * XMMatrixTranslationFromVector(vPosition);
}
// 호출 위치 · Character.cpp의 CCharacter::Load_FaceSliders
// pModel가 null인 경우 false를 반환한다. m_Sliders에 보관한 항목을 비운다. slider 항목을 m_Sliders 끝에 추가해 수집한 순서를 보존한다.
bool_t CFaceCustomizeApplier::Initialize(const shared_ptr<Engine::CModel>& pModel, const FACE_SLIDER_DOCUMENT& Document)
{
	m_Sliders.clear();
	m_BoneStates.clear();
	m_AccumulatedDeltas.clear();
	m_AccumulatedTouched.clear();

	// 판단 1. pModel의 멤버 Find_BoneIndex에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return false;
	}

	// 판단 2. slider.Bones에 넣을 값은 Document.Sliders의 각 항목에서 가져온다.
	for (const FACE_SLIDER& Source : Document.Sliders)
	{
		SLIDER slider;
		slider.strId = Source.strId;

		// 판단 2-1. slider.Bones에 넣을 값은 Source.Bones의 각 항목에서 가져온다.
		for (const FACE_SLIDER_BONE& Bone : Source.Bones)
		{
			const int32_t iBoneIndex = pModel->Find_BoneIndex(Bone.strBoneName.c_str());

			if (iBoneIndex < 0)
			{
				OutputDebugStringA(
					("[FaceCustomize] slider " + Source.strId + " skips missing bone " + Bone.strBoneName + "\n")
						.c_str());
				continue;
			}

			SLIDER_BONE target;
			target.iBoneState = Find_Or_Add_BoneState(static_cast<uint32_t>(iBoneIndex));
			target.Keys = Bone.Keys;
			slider.Bones.push_back(std::move(target));
		}

		// 판단 2-2. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (slider.Bones.empty())
		{
			OutputDebugStringA(
				("[FaceCustomize] slider " + Source.strId + " dropped: none of its bones exist on the model\n")
					.c_str());
			continue;
		}

		m_Sliders.push_back(std::move(slider));
	}

	m_AccumulatedDeltas.resize(m_BoneStates.size());
	m_AccumulatedTouched.resize(m_BoneStates.size(), false);

	return !m_Sliders.empty();
}
NS_END
