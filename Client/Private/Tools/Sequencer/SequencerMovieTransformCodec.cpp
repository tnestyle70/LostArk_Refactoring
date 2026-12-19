#include "SequencerMovieTransformCodec.h"
#include "Client_StdDefines.h"
#include "DataJson.h"

NS_BEGIN(Client::SequencerMovieTransform)

static bool Is_FiniteCoordinate(double value)
{
	return std::isfinite(value);
}

static bool Is_BoundedTransform(span<const double> values, bool scale = false)
{
	// 판단 1. values의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const double value : values)
	{
		// 판단 1-1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(value) || std::abs(value) > 100000. || (scale && std::abs(value) < 0.000001))
		{
			return false;
		}
	}

	return true;
}

static bool Reject_Transform(string& status, const char* message)
{
	status = message;
	return false;
}

static Client::DATA_JSON_VALUE Write_TransformValues(span<const double> values)
{
	Client::DATA_JSON_VALUE::ARRAY result;

	// 판단 1. result에 넣을 값은 values의 각 항목에서 가져온다.
	for (const double value : values)
	{
		result.push_back(Client::DATA_JSON_VALUE::Number(value));
	}

	return Client::DATA_JSON_VALUE::Array(std::move(result));
}

// 원본 행은 const 참조로 읽고 수정 대상 key를 모두 검증한 뒤 out에 후보를 쓴다. 대상 key가 잘못되면 out과 원본을 바꾸지 않는다.
// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransformTools
bool EditMovieModelPosition(
	const Client::DATA_JSON_VALUE& row,
	const size_t keyIndex,
	const array<double, 3>& position,
	const bool translatePhase,
	Client::DATA_JSON_VALUE& out,
	string& status)
{
	using Json = Client::DATA_JSON_VALUE;
	const auto* source = row.Find("keys");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 source의 JSON 형식을 먼저 확인한다.
	if (!source || !source->Is_Array() || source->Get_Array().empty() ||
		(!translatePhase && keyIndex >= source->Get_Array().size()) ||
		!std::ranges::all_of(position, Is_FiniteCoordinate))
	{
		status = "The model position edit is invalid; the pending row was preserved.";
		return false;
	}

	auto keys = source->Get_Array();

	for (size_t i = 0u; i < keys.size(); ++i)
	{
		if (!translatePhase && i != keyIndex)
		{
			continue;
		}

		const auto* current = keys[i].Find("positionOffset");

		if (!current || !current->Is_Array() || current->Get_Array().size() != 3u)
		{
			status = "This model key has no editable position; the pending row was preserved.";
			return false;
		}

		Json::ARRAY values;

		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			const auto& component = current->Get_Array()[axis];

			if (!component.Is_Number())
			{
				status = "This model key has an invalid position; the pending row was preserved.";
				return false;
			}

			const double value = translatePhase ? component.Get_Number() + position[axis] : position[axis];

			// 판단 2. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(value) || std::abs(value) > 100000.)
			{
				status = "Model positions must be finite and within 100000 m; the pending row was preserved.";
				return false;
			}

			values.push_back(Json::Number(value));
		}

		auto fields = keys[i].Get_Object();
		fields["positionOffset"] = Json::Array(std::move(values));
		keys[i] = Json::Object(std::move(fields), keys[i].Get_ObjectInsertionOrder());
	}

	auto fields = row.Get_Object();
	fields["keys"] = Json::Array(std::move(keys));
	out = Json::Object(std::move(fields), row.Get_ObjectInsertionOrder());
	status = translatePhase
				 ? "This phase's model position offset is staged. Apply row previews it; Save movie keeps it."
				 : "Model key position staged. Apply row previews it; Save movie keeps it.";

	return true;
}

// 대표 호출 위치 · SequencerMovieTransform::EditMovieModelTransform
// JSON 항목에서 숫자 값을 읽어 out[i]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool Validation::Read_KeyNumbers(const DATA_JSON_VALUE& key, const char* name, span<double> out)
{
	const auto* field = key.Find(name);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
	if (!field || !field->Is_Array() || field->Get_Array().size() != out.size())
	{
		return false;
	}

	for (size_t i = 0u; i < out.size(); ++i)
	{
		const auto& value = field->Get_Array()[i];

		if (!value.Is_Number() || !std::isfinite(value.Get_Number()))
		{
			return false;
		}

		out[i] = value.Get_Number();
	}

	return true;
}

// 대표 호출 위치 · SequencerMovieTransform::EditMovieModelTransform
// lengthSquared에 NaN·무한대가 없는지 허용 범위와 함께 검사한다.
bool Validation::Is_NormalizedQuaternion(const array<double, 4>& value)
{
	double lengthSquared = 0.;

	for (const double component : value)
	{
		lengthSquared += component * component;
	}

	// 판단 1. 원본 WORLD 키는 q와 -q 모두 같은 회전이다. WorldSequence reader와 동일하게 길이를 검증하고, 새 회전을 쓸 때만 부호를 정렬한다.
	return std::isfinite(lengthSquared) && std::abs(std::sqrt(lengthSquared) - 1.) <= .001;
}

// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform
// key, "rotationQuaternion", rotation를 Validation::Read_KeyNumbers에 넘긴다.
bool ReadMovieModelTransform(const DATA_JSON_VALUE& key, MOVIE_MODEL_TRANSFORM_EDIT& edit, array<double, 4>& rotation)
{
	return Validation::Read_KeyNumbers(key, "positionOffset", edit.position) &&
		   Validation::Read_KeyNumbers(key, "scaleMultiplier", edit.scale) &&
		   Validation::Read_KeyNumbers(key, "rotationQuaternion", rotation) &&
		   Validation::Is_NormalizedQuaternion(rotation);
}

// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform
array<double, 3> MovieModelRotationDegrees(const array<double, 4>& value)
{
	// XMQuaternionRotationRollPitchYaw의 row-vector 역변환. double 정규화와 atan2를 사용하여
	// ±90도에 가까운 정상 회전을 넓은 singular 구간으로 근사하지 않는다. 실제 singular에서는 roll=0을 선택한다.
	const double inverseLength =
		1. / std::sqrt(value[0] * value[0] + value[1] * value[1] + value[2] * value[2] + value[3] * value[3]);
	const double x = value[0] * inverseLength, y = value[1] * inverseLength;
	const double z = value[2] * inverseLength, w = value[3] * inverseLength;
	const double m31 = 2. * (x * z + y * w), m33 = 1. - 2. * (x * x + y * y);
	const double cosine = std::hypot(m31, m33);
	const double pitch = std::atan2(2. * (x * w - y * z), cosine);
	const double yaw =
		cosine > 1.e-8 ? std::atan2(m31, m33) : std::atan2(2. * (y * w - x * z), 1. - 2. * (y * y + z * z));
	const double roll = cosine > 1.e-8 ? std::atan2(2. * (x * y + z * w), 1. - 2. * (x * x + z * z)) : 0.;
	constexpr double degrees = 180. / 3.14159265358979323846;

	return {pitch * degrees, yaw * degrees, roll * degrees};
}

// 대표 호출 위치 · SequencerMovieTransform::EditMovieModelTransform
// 무비 모델 편집기의 세 회전각을 도에서 라디안으로 바꿔 모델 변환에 쓸 쿼터니언을 만든다.
array<double, 4> MovieModelRotationQuaternion(const array<double, 3>& degrees)
{
	constexpr double radians = 3.14159265358979323846 / 180.;
	vector_t rotation = XMQuaternionNormalize(XMQuaternionRotationRollPitchYaw(
		static_cast<float>(degrees[0] * radians),
		static_cast<float>(degrees[1] * radians),
		static_cast<float>(degrees[2] * radians)));

	if (XMVectorGetW(rotation) < 0.f)
	{
		rotation = XMVectorNegate(rotation);
	}

	float4_t result{};

	XMStoreFloat4(&result, rotation);

	return {result.x, result.y, result.z, result.w};
}

// 선택 기준 key의 차이를 전체 phase에 합성한다. 위치는 공통 delta, 방향은 공통 회전,
// 크기는 축별 비율이므로 원본 key 간 motion 변화는 유지된다. 모든 후보를 검증한 뒤에만 out을 교체한다.
// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform
bool EditMovieModelTransform(
	const Client::DATA_JSON_VALUE& row,
	const size_t keyIndex,
	const MOVIE_MODEL_TRANSFORM_EDIT& edit,
	Client::DATA_JSON_VALUE& out,
	string& status)
{
	using Json = Client::DATA_JSON_VALUE;
	const auto* source = row.Find("keys");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 source의 JSON 형식을 먼저 확인한다.
	if (!source || !source->Is_Array() || keyIndex >= source->Get_Array().size())
	{
		return Reject_Transform(status, "The selected model key is unavailable; the pending row was preserved.");
	}

	if (!edit.positionChanged && !edit.rotationChanged && !edit.scaleChanged)
	{
		return Reject_Transform(status, "No model Transform field changed.");
	}

	if ((edit.positionChanged && !Is_BoundedTransform(edit.position)) ||
		(edit.rotationChanged && !Is_BoundedTransform(edit.rotationDegrees)) ||
		(edit.scaleChanged && !Is_BoundedTransform(edit.scale, true)))
	{
		return Reject_Transform(
			status,
			"Transform values must be finite and bounded; scale axes cannot be zero. Pending row preserved.");
	}

	const auto& reference = source->Get_Array()[keyIndex];
	array<double, 3> referencePosition{}, referenceScale{};
	array<double, 4> referenceRotation{};

	if ((edit.positionChanged && !Validation::Read_KeyNumbers(reference, "positionOffset", referencePosition)) ||
		(edit.scaleChanged && (!Validation::Read_KeyNumbers(reference, "scaleMultiplier", referenceScale) ||
							   !Is_BoundedTransform(referenceScale, true))) ||
		(edit.rotationChanged && (!Validation::Read_KeyNumbers(reference, "rotationQuaternion", referenceRotation) ||
								  !Validation::Is_NormalizedQuaternion(referenceRotation))))
	{
		return Reject_Transform(status, "The reference model key is invalid; the pending row was preserved.");
	}

	array<double, 4> targetRotation{};
	vector_t rotationDelta = XMQuaternionIdentity();

	if (edit.rotationChanged)
	{
		targetRotation = MovieModelRotationQuaternion(edit.rotationDegrees);

		const vector_t before = XMVectorSet(
			static_cast<float>(referenceRotation[0]),
			static_cast<float>(referenceRotation[1]),
			static_cast<float>(referenceRotation[2]),
			static_cast<float>(referenceRotation[3]));
		const vector_t after = XMVectorSet(
			static_cast<float>(targetRotation[0]),
			static_cast<float>(targetRotation[1]),
			static_cast<float>(targetRotation[2]),
			static_cast<float>(targetRotation[3]));

		// DirectX Multiply(Q1,Q2)는 row matrix의 R1*R2 순서다. Rref^-1*Rnew를 모든 key의 오른쪽에 합성한다.
		rotationDelta = XMQuaternionNormalize(XMQuaternionMultiply(XMQuaternionInverse(before), after));
	}

	auto keys = source->Get_Array();

	for (size_t i = 0u; i < keys.size(); ++i)
	{
		if (!edit.entirePhase && i != keyIndex)
		{
			continue;
		}

		if (!keys[i].Is_Object())
		{
			return Reject_Transform(status, "A model key is invalid; the pending row was preserved.");
		}

		auto fields = keys[i].Get_Object();

		if (edit.positionChanged)
		{
			array<double, 3> position{};

			if (!Validation::Read_KeyNumbers(keys[i], "positionOffset", position))
			{
				return Reject_Transform(status, "A model position key is invalid; the pending row was preserved.");
			}

			for (size_t axis = 0u; axis < position.size(); ++axis)
			{
				position[axis] = i == keyIndex || !edit.entirePhase
									 ? edit.position[axis]
									 : position[axis] + edit.position[axis] - referencePosition[axis];
			}

			if (!Is_BoundedTransform(position))
			{
				return Reject_Transform(
					status,
					"The phase position offset exceeds the allowed range; pending row preserved.");
			}

			fields["positionOffset"] = Write_TransformValues(position);
		}

		if (edit.rotationChanged)
		{
			array<double, 4> rotation = targetRotation;

			if (edit.entirePhase && i != keyIndex)
			{
				if (!Validation::Read_KeyNumbers(keys[i], "rotationQuaternion", rotation) ||
					!Validation::Is_NormalizedQuaternion(rotation))
				{
					return Reject_Transform(status, "A model rotation key is invalid; the pending row was preserved.");
				}

				const vector_t current = XMVectorSet(
					static_cast<float>(rotation[0]),
					static_cast<float>(rotation[1]),
					static_cast<float>(rotation[2]),
					static_cast<float>(rotation[3]));
				vector_t adjusted = XMQuaternionNormalize(XMQuaternionMultiply(current, rotationDelta));

				if (XMVectorGetW(adjusted) < 0.f)
				{
					adjusted = XMVectorNegate(adjusted);
				}

				float4_t value{};

				XMStoreFloat4(&value, adjusted);
				rotation = {value.x, value.y, value.z, value.w};
			}

			if (!Validation::Is_NormalizedQuaternion(rotation))
			{
				return Reject_Transform(status, "The phase rotation is invalid; pending row preserved.");
			}

			fields["rotationQuaternion"] = Write_TransformValues(rotation);
		}

		if (edit.scaleChanged)
		{
			array<double, 3> scale{};

			if (!Validation::Read_KeyNumbers(keys[i], "scaleMultiplier", scale) || !Is_BoundedTransform(scale, true))
			{
				return Reject_Transform(status, "A model scale key is invalid; the pending row was preserved.");
			}

			for (size_t axis = 0u; axis < scale.size(); ++axis)
			{
				scale[axis] = i == keyIndex || !edit.entirePhase
								  ? edit.scale[axis]
								  : scale[axis] * (edit.scale[axis] / referenceScale[axis]);
			}

			if (!Is_BoundedTransform(scale, true))
			{
				return Reject_Transform(
					status,
					"The phase scale ratio exceeds the allowed range; pending row preserved.");
			}

			fields["scaleMultiplier"] = Write_TransformValues(scale);
		}

		keys[i] = Json::Object(std::move(fields), keys[i].Get_ObjectInsertionOrder());
	}

	// 부호가 바뀌는 보간은 중간에 0 scale이 되므로 기존 WorldSequence track 계약과 동일하게 거절한다.
	if (edit.scaleChanged)
	{
		for (const auto& key : keys)
		{
			array<double, 3> scale{};

			if (!Validation::Read_KeyNumbers(key, "scaleMultiplier", scale) || !Is_BoundedTransform(scale, true))
			{
				return Reject_Transform(status, "A model scale key is invalid; pending row preserved.");
			}

			for (size_t axis = 0u; axis < scale.size(); ++axis)
			{
				if ((scale[axis] < 0.) != (edit.scale[axis] < 0.))
				{
					return Reject_Transform(
						status,
						"Scale sign must match every key. Use Entire phase to mirror this model; pending row preserved.");
				}
			}
		}
	}

	auto fields = row.Get_Object();
	fields["keys"] = Json::Array(std::move(keys));
	out = Json::Object(std::move(fields), row.Get_ObjectInsertionOrder());
	status.clear();

	return true;
}

NS_END
