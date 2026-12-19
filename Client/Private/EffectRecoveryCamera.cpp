#include "EffectRecoveryCamera.h"
#include "Client_StdDefines.h"
#include "ValtanCinematicCameraController.h"
#include "EffectV2_Document.h"
#include "ProjectDataRoot.h"
#include "EffectSequenceDataParser.h"

NS_BEGIN(Client)
static constexpr uint32_t MAX_CAMERA_MS = 600000u;
// 대표 호출 위치 · CEffectRecoveryCamera::Parse
// key로 지정한 JSON 값을 문자열 형식으로 읽는다. 해석된 결과는 out에 기록한다.
static bool Camera_Text(const DATA_JSON_VALUE& object, const char* key, string& out)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_String())
	{
		return false;
	}

	out = value->Get_String();

	return true;
}
// 대표 호출 위치 · Camera_Ms
// key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 out에 기록한다.
static bool Camera_Number(const DATA_JSON_VALUE& object, const char* key, double& out)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	out = value->Get_Number();

	return true;
}
// 대표 호출 위치 · CEffectRecoveryCamera::Parse
// 성공 경로에서 out에 static_cast<std::uint32_t>(value)를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
static bool Camera_Ms(const DATA_JSON_VALUE& object, const char* key, uint32_t& out)
{
	double value = 0;

	if (!Camera_Number(object, key, value) || value < 0 || value > MAX_CAMERA_MS || std::floor(value) != value)
	{
		return false;
	}

	out = static_cast<uint32_t>(value);

	return true;
}
// 대표 호출 위치 · CEffectRecoveryCamera::Parse
// key로 지정한 JSON 값을 숫자 형식으로 읽는다.
static bool Camera_Vector(const DATA_JSON_VALUE& object, const char* key, float3_t& out)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Array() || value->Get_Array().size() != 3u)
	{
		return false;
	}

	float* parts[] = {&out.x, &out.y, &out.z};

	for (size_t i = 0; i < 3u; ++i)
	{
		const auto& part = value->Get_Array()[i];

		if (!part.Is_Number() || !std::isfinite(part.Get_Number()) || std::abs(part.Get_Number()) > 100000.0)
		{
			return false;
		}

		*parts[i] = static_cast<float>(part.Get_Number());
	}

	return true;
}
// 대표 호출 위치 · CEffectRecoveryCamera::Sample
// 두 방향의 외적을 구한다. 계산 입력은 XMVector3Normalize(XMLoadFloat3(&up)), XMVector3Normalize(direction)이다.
static bool Camera_ValidUp(const float3_t& eye, const float3_t& target, const float3_t& up)
{
	const float values[] = {up.x, up.y, up.z};

	// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (std::any_of(
			std::begin(values),
			std::end(values),
			[](float value)
			{
				return !std::isfinite(value) || std::abs(value) > 100000.f;
			}))
	{
		return false;
	}

	const auto direction = XMLoadFloat3(&target) - XMLoadFloat3(&eye);
	const float directionSq = XMVectorGetX(XMVector3LengthSq(direction));
	const float upSq = XMVectorGetX(XMVector3LengthSq(XMLoadFloat3(&up)));

	if (!std::isfinite(directionSq) || directionSq <= .000001f || !std::isfinite(upSq) || upSq <= .000001f)
	{
		return false;
	}

	const float crossSq = XMVectorGetX(
		XMVector3LengthSq(XMVector3Cross(XMVector3Normalize(XMLoadFloat3(&up)), XMVector3Normalize(direction))));

	return std::isfinite(crossSq) && crossSq > .000001f;
}
// 호출 위치 · CEffectRecoveryCamera::Sample
// fov를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
static bool Camera_ConvertFov(float& fov, const float aspect, const bool toHorizontal)
{
	// 판단 1. fov가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fov) || fov <= 1.f || fov >= 179.f || !std::isfinite(aspect) || aspect <= 0.f)
	{
		return false;
	}

	const float tangent = std::tan(XMConvertToRadians(fov) * .5f);
	const float converted = XMConvertToDegrees(2.f * std::atan(toHorizontal ? tangent * aspect : tangent / aspect));

	if (!std::isfinite(converted) || converted <= 1.f || converted >= 179.f)
	{
		return false;
	}

	fov = converted;

	return true;
}
// 호출 위치 · CEffectRecoveryCamera::Sample
// cue.Keyframes가 비어 있는 경우 또는 ups.size() 값이 cue.Keyframes.size()와 다른 경우 false를 반환한다. ups의 front 결과를 out에 기록한다.
static bool Camera_SampleUp(
	const VALTAN_CINEMATIC_CAMERA_CUE& cue, const vector<float3_t>& ups, const float elapsedSeconds, float3_t& out)
{
	if (cue.Keyframes.empty() || ups.size() != cue.Keyframes.size())
	{
		return false;
	}

	// Match Sample_Cue's time, segment, easing and control-point selection.
	const float elapsedMs = elapsedSeconds * 1000.f;
	const auto upper = std::upper_bound(
		cue.Keyframes.begin(),
		cue.Keyframes.end(),
		elapsedMs,
		[](float value, const auto& key)
		{
			return value < static_cast<float>(key.iTimeMs);
		});

	if (upper == cue.Keyframes.begin())
	{
		out = ups.front();
		return true;
	}

	// 판단 1. cue.Keyframes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 out에 ups.back() 값을 저장한다.
	if (upper == cue.Keyframes.end())
	{
		out = ups.back();
		return true;
	}

	const auto right = static_cast<size_t>(upper - cue.Keyframes.begin()), left = right - 1u;

	if (cue.Keyframes[right].cutBefore)
	{
		out = ups[left];
		return true;
	}

	float alpha = (std::clamp)((elapsedMs - cue.Keyframes[left].iTimeMs) /
								   static_cast<float>(cue.Keyframes[right].iTimeMs - cue.Keyframes[left].iTimeMs),
							   0.f,
							   1.f);

	if (cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP)
	{
		alpha = alpha * alpha * (3.f - 2.f * alpha);
	}
	else if (cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::HOLD)
	{
		alpha = 0.f;
	}
	else if (cue.eEasing != VALTAN_CINEMATIC_CAMERA_EASING::LINEAR)
	{
		return false;
	}

	// 판단 2. VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR 상태에 들어온 경우의 동작은 XMStoreFloat3 호출로 처리한다.
	if (cue.eInterpolation == VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR)
	{
		XMStoreFloat3(&out, XMVectorLerp(XMLoadFloat3(&ups[left]), XMLoadFloat3(&ups[right]), alpha));
	}
	else if (cue.eInterpolation == VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM)
	{
		XMStoreFloat3(
			&out,
			XMVectorCatmullRom(
				XMLoadFloat3(&ups[left && !cue.Keyframes[left].cutBefore ? left - 1u : left]),
				XMLoadFloat3(&ups[left]),
				XMLoadFloat3(&ups[right]),
				XMLoadFloat3(
					&ups[right + 1u < ups.size() && !cue.Keyframes[right + 1u].cutBefore ? right + 1u : right]),
				alpha));
	}
	else
	{
		return false;
	}

	return true;
}

// 대표 호출 위치 · Effect_Presentation.cpp의 Stage_ProductCamera
// path 경로를 바이너리 스트림 input으로 열어 읽는다. 읽은 데이터를 out에 기록한다.
bool CEffectRecoveryCamera::Load(
	const string& effectId,
	EFFECT_RECOVERY_CAMERA_DOCUMENT& out,
	string& error,
	const std::filesystem::path* capturedAuthoredPath)
{
	if (!CEffectV2Document::Is_ValidEffectId(effectId) || !effectId.ends_with(".restore"))
	{
		error = "Invalid recovery Effect identity.";
		return false;
	}

	std::filesystem::path path;

	// 판단 1. std::filesystem::exists도 path를 사용하므로 먼저 Resolve_Path의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectSequenceDataParser::Resolve_Path(effectId, path, error, capturedAuthoredPath))
	{
		return false;
	}

	error_code ec;
	const bool exists = std::filesystem::exists(path, ec);

	if (ec)
	{
		error = "Cannot inspect recovery camera sequence: " + ec.message();
		return false;
	}

	if (!exists)
	{
		out = {};
		return true;
	}

	const auto bytes = std::filesystem::file_size(path, ec);

	if (ec || bytes > 1024u * 1024u)
	{
		error = "Recovery camera sequence exceeds 1 MiB or is unreadable.";
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		error = "Cannot read recovery camera sequence.";
		return false;
	}

	const string text(std::istreambuf_iterator<char>(input), {});
	DATA_JSON_VALUE document;

	if (input.bad() || !CDataJson::Parse(text, document, error))
	{
		return false;
	}

	return Parse_Document(effectId, document, out, error);
}

// staged에 준비한다. 검증에 성공했을 때 완성한 값을 out로 옮긴다.
bool CEffectRecoveryCamera::Read_Inventory(vector<EFFECT_RECOVERY_CAMERA_RESOURCE>& out, string& error)
{
	const auto root = CProjectDataRoot::Resolve("Effects/Sequences");

	if (root.empty())
	{
		error = "Camera sequence root is unavailable.";
		return false;
	}

	error_code ec;
	vector<EFFECT_RECOVERY_CAMERA_RESOURCE> staged;
	std::filesystem::directory_iterator it(root, ec), end;

	for (; !ec && it != end; it.increment(ec))
	{
		// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (!it->is_regular_file(ec))
		{
			continue;
		}

		const auto effectId = CEffectSequenceDataParser::Recovery_IdFromFilename(it->path());

		// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (effectId.empty())
		{
			continue;
		}

		EFFECT_RECOVERY_CAMERA_DOCUMENT document;

		// 판단 3. staged.push_back도 effectId를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Load(effectId, document, error))
		{
			error = effectId + ": " + error;
			return false;
		}

		// 판단 4. staged에 넣을 값은 document.rows의 각 항목에서 가져온다.
		for (auto& camera : document.rows)
		{
			camera.sourceEffectId = effectId;
			camera.sourceCameraId = camera.id;
			camera.sourceClockAtStartMs = camera.startMs;
			camera.sourcePlayRate = 1.f;
			staged.push_back({effectId, document.asset, document.sequence, std::move(camera)});
		}
	}

	if (ec)
	{
		error = "Cannot enumerate camera sources: " + ec.message();
		return false;
	}

	std::stable_sort(
		staged.begin(),
		staged.end(),
		[](const auto& a, const auto& b)
		{
			if (a.assetName != b.assetName)
			{
				return a.assetName < b.assetName;
			}

			if (a.effectId != b.effectId)
			{
				return a.effectId < b.effectId;
			}

			return a.camera.id < b.camera.id;
		});
	out = std::move(staged);
	error.clear();

	return true;
}

// 입력 effectId로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 out로 옮긴다.
bool CEffectRecoveryCamera::Load_Resource(
	const string& effectId, const string& cameraId, EFFECT_CAMERA_ROW& out, string& error)
{
	EFFECT_RECOVERY_CAMERA_DOCUMENT document;

	// 판단 1. std::find_if도 document를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Load(effectId, document, error))
	{
		return false;
	}

	const auto found = std::find_if(
		document.rows.begin(),
		document.rows.end(),
		[&](const auto& row)
		{
			return row.id == cameraId;
		});

	// 판단 2. document.rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == document.rows.end())
	{
		error = "The original camera cut no longer exists.";
		return false;
	}

	auto staged = *found;
	staged.sourceEffectId = effectId;
	staged.sourceCameraId = cameraId;
	staged.sourceClockAtStartMs = staged.startMs;
	staged.sourcePlayRate = 1.f;
	out = std::move(staged);
	error.clear();

	return true;
}

// Native Boss 카메라는 WORLD/vertical-FOV 키를 저장한다. 원본의 각 key 시각을 기존
// recovery sampler로 한 번만 변환하며 원본 key 시각·cut·보간을 보존한다.
// 변환 결과는 새 native owner의 사본이다. 원본 recovery 문서에는 아무것도 쓰지 않는다.
// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Import_RecoveryCameraToStage
bool CEffectRecoveryCamera::Build_WorldCue(
	const EFFECT_CAMERA_ROW& row,
	const float4x4_t& root,
	const float aspect,
	VALTAN_CINEMATIC_CAMERA_CUE& out,
	string& error)
{
	if (!Validate({row}, error))
	{
		return false;
	}

	auto source = row;
	source.startMs = 0u;
	source.muted = false;
	// 마지막 duration 위치의 key도 Sample의 반열린 재생 구간 안에서 읽는다.
	++source.cue.iDurationMs;

	auto cue = row.cue;
	cue.strCueId = row.id;
	cue.eTrackingMode = VALTAN_CINEMATIC_TRACKING_MODE::WORLD;
	cue.vTrackingOrigin = {};

	for (auto& key : cue.Keyframes)
	{
		VALTAN_CINEMATIC_CAMERA_POSE pose;
		float3_t up;

		if (!Sample(source, key.iTimeMs, root, aspect, pose, up, error))
		{
			return false;
		}

		key.vEye = pose.vEye;
		key.vLookAt = pose.vLookAt;
		key.vUp = up;
		key.hasUp = true;
		key.fFovYDegrees = pose.fFovYDegrees;
	}

	// 판단 1. Native cue의 마지막 key는 duration과 일치해야 한다. 부족한 hold 끝점만 사본에
	// 보충하며 원본 key를 줄이지 않는다. 4096 한도를 넘으면 이전 draft를 보존한다.
	if (cue.Keyframes.back().iTimeMs < cue.iDurationMs)
	{
		if (cue.Keyframes.size() >= 4096u)
		{
			error = "A native Camera endpoint would exceed the 4096-key limit.";
			return false;
		}

		auto endpoint = cue.Keyframes.back();
		endpoint.iTimeMs = cue.iDurationMs;
		endpoint.cutBefore = false;
		uint32_t ordinal = 1u;

		do
		{
			endpoint.strSceneId = "camera.import.endpoint." + std::to_string(ordinal++);
		} while (std::any_of(
			cue.Keyframes.begin(),
			cue.Keyframes.end(),
			[&](const auto& key)
			{
				return key.strSceneId == endpoint.strSceneId;
			}));

		cue.Keyframes.push_back(std::move(endpoint));
	}

	out = std::move(cue);
	error.clear();

	return true;
}

// 대표 호출 위치 · CEffectRecoveryCamera::Load
// effectId에서 model, effects, muted 등의 값을 staged에 준비한다. 검증에 성공했을 때 완성한 값을 out로 옮긴다.
bool CEffectRecoveryCamera::Parse_Document(
	const string& effectId, const DATA_JSON_VALUE& document, EFFECT_RECOVERY_CAMERA_DOCUMENT& out, string& error)
{
	EFFECT_RECOVERY_CAMERA_DOCUMENT staged;
	string schema, id;
	staged.document = document;

	const auto& root = staged.document;

	if (!CEffectV2Document::Is_ValidEffectId(effectId) || !effectId.ends_with(".restore") ||
		!Camera_Text(root, "schema", schema) || schema != "lostark.effect-authoring-sequence" ||
		!Camera_Ms(root, "formatVersion", staged.version) || (staged.version != 3u && staged.version != 4u) ||
		!Camera_Text(root, "sequenceId", id) || id != effectId)
	{
		error = "Invalid recovery camera sequence header; previous preview preserved.";
		return false;
	}

	const auto* model = root.Find("model");
	const auto* effects = root.Find("effects");
	string kind, member, anchorMode;
	float3_t world;

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 effects의 JSON 형식을 먼저 확인한다.
	if (!model || !Camera_Text(*model, "kind", kind) || kind != "MODEL_SEQUENCE" ||
		!Camera_Text(*model, "assetName", staged.asset) || staged.asset.empty() ||
		!Camera_Text(*model, "sequenceId", staged.sequence) || staged.sequence.empty() ||
		!Camera_Text(*model, "anchorMemberId", member) || !member.empty() ||
		!Camera_Text(root, "anchorMode", anchorMode) || anchorMode != "MODEL_ROOT" ||
		!Camera_Vector(root, "worldPosition", world) || world.x != 0.f || world.y != 0.f || world.z != 0.f ||
		!effects || !effects->Is_Array() || effects->Get_Array().size() != 1u)
	{
		error = "Recovery camera preset must identify its character, skill and single root Effect.";
		return false;
	}

	const auto& occurrence = effects->Get_Array().front();
	string effect, owner, occurrenceId, anchor;
	float3_t offset;
	uint32_t start = 0u;
	const auto* muted = occurrence.Find("muted");

	if (!Camera_Text(occurrence, "effectId", effect) || effect != effectId ||
		!Camera_Text(occurrence, "owner", owner) || owner != "V1_DOCUMENT" ||
		!Camera_Text(occurrence, "occurrenceId", occurrenceId) || !CEffectV2Document::Is_ValidEffectId(occurrenceId) ||
		!Camera_Text(occurrence, "anchorSlotId", anchor) || anchor != "root" ||
		!Camera_Ms(occurrence, "startMs", start) || start != 0u ||
		!Camera_Ms(occurrence, "durationMs", staged.durationMs) || !staged.durationMs ||
		!Camera_Vector(occurrence, "offset", offset) || offset.x != 0.f || offset.y != 0.f || offset.z != 0.f ||
		!muted || !muted->Is_Boolean() || muted->Get_Boolean())
	{
		error = "Recovery camera preset has incompatible Effect timing, anchor or offset.";
		return false;
	}

	if (const auto* local = root.Find("localOnlyElementIds"))
	{
		if (!local->Is_Array() || local->Get_Array().size() > 4096u)
		{
			error = "Recovery local-only elements must be an array of stable IDs.";
			return false;
		}

		set<string> ids;

		// 판단 2. staged.localOnlyElementIds에 넣을 값은 local->Get_Array()의 각 항목에서 가져온다.
		for (const auto& id : local->Get_Array())
		{
			// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 id의 JSON 형식을 먼저 확인한다.
			if (!id.Is_String() || !CEffectV2Document::Is_ValidEffectId(id.Get_String()) ||
				!ids.insert(id.Get_String()).second)
			{
				error = "Recovery local-only element IDs must be valid and unique.";
				return false;
			}

			staged.localOnlyElementIds.push_back(id.Get_String());
		}

		std::sort(staged.localOnlyElementIds.begin(), staged.localOnlyElementIds.end());
	}

	if (!Parse(root, true, staged.rows, error))
	{
		return false;
	}

	for (const auto& row : staged.rows)
	{
		if (row.startMs + row.cue.iDurationMs > staged.durationMs)
		{
			error = "Recovery camera extends beyond its Effect occurrence.";
			return false;
		}
	}

	staged.exists = true;
	out = std::move(staged);
	error.clear();

	return true;
}

// 대표 호출 위치 · RecoveryCameraAuthoringSession.cpp의 CRecoveryCameraAuthoringSession::Apply
// old에서 "keyId" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
DATA_JSON_VALUE CEffectRecoveryCamera::Write_Row(
	const EFFECT_CAMERA_ROW& row, const DATA_JSON_VALUE* baseline, const bool authoringProvenance)
{
	using J = DATA_JSON_VALUE;
	auto fields = baseline && baseline->Is_Object() ? baseline->Get_Object() : J::OBJECT{};
	const auto Make_VectorValue = [](const float3_t& value)
	{
		return J::Array({J::Number(value.x), J::Number(value.y), J::Number(value.z)});
	};
	const auto keepFloat = [](const J* old, const J& value, const auto& self) -> J
	{
		if (old && old->Is_Number() && value.Is_Number() &&
			static_cast<float>(old->Get_Number()) == static_cast<float>(value.Get_Number()))
		{
			return *old;
		}

		// 판단 1. old의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
		if (old && old->Is_Array() && value.Is_Array() && old->Get_Array().size() == value.Get_Array().size())
		{
			J::ARRAY items;

			for (size_t i = 0; i < value.Get_Array().size(); ++i)
			{
				items.push_back(self(&old->Get_Array()[i], value.Get_Array()[i], self));
			}

			return J::Array(std::move(items));
		}

		return value;
	};

	fields["cameraId"] = J::String(row.id);
	fields["displayName"] = J::String(row.label);
	fields["source"] = J::String(row.source);
	fields["space"] = J::String(row.modelRelative ? "MODEL_ROOT" : "WORLD");
	fields["startMs"] = J::Number(row.startMs);
	fields["durationMs"] = J::Number(row.cue.iDurationMs);
	fields["muted"] = J::Boolean(row.muted);
	fields["interpolation"] = J::String(
		row.cue.eInterpolation == VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM ? "CATMULL_ROM" : "LINEAR");
	fields["easing"] = J::String(
		row.cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::HOLD         ? "HOLD"
		: row.cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP ? "SMOOTHSTEP"
																		: "LINEAR");

	const bool legacy = baseline && !baseline->Find("fovAxis") && !row.horizontalFov;

	if (!legacy)
	{
		fields["fovAxis"] = J::String(row.horizontalFov ? "HORIZONTAL" : "VERTICAL");
	}

	const auto* oldKeys = baseline ? baseline->Find("keys") : nullptr;
	unordered_map<string, const J*> originalKeys;

	if (oldKeys && oldKeys->Is_Array())
	{
		originalKeys.reserve(oldKeys->Get_Array().size());

		for (const auto& old : oldKeys->Get_Array())
		{
			if (const auto* id = old.Find("keyId"); id && id->Is_String())
			{
				originalKeys.emplace(id->Get_String(), &old);
			}
		}
	}

	J::ARRAY keys;
	keys.reserve(row.cue.Keyframes.size());

	for (size_t i = 0; i < row.cue.Keyframes.size(); ++i)
	{
		const auto& key = row.cue.Keyframes[i];
		const J* original = nullptr;

		if (const auto found = originalKeys.find(key.strSceneId); found != originalKeys.end())
		{
			original = found->second;
		}

		auto values = original ? original->Get_Object() : J::OBJECT{};
		values["keyId"] = J::String(key.strSceneId);
		values["timeMs"] = J::Number(key.iTimeMs);

		for (const auto& [name, value] : J::OBJECT{
				 {"eye", Make_VectorValue(key.vEye)},
				 {"lookAt", Make_VectorValue(key.vLookAt)},
				 {"up", Make_VectorValue(i < row.upVectors.size() ? row.upVectors[i] : float3_t{0.f, 1.f, 0.f})},
				 {legacy ? "fovYDegrees" : "fovDegrees", J::Number(key.fFovYDegrees)}})
		{
			values[name] = keepFloat(original ? original->Find(name) : nullptr, value, keepFloat);
		}

		if (!legacy)
		{
			values.erase("fovYDegrees");
		}

		if (key.cutBefore || (original && original->Find("cutBefore")))
		{
			values["cutBefore"] = J::Boolean(key.cutBefore);
		}

		keys.push_back(
			J::Object(std::move(values), original ? original->Get_ObjectInsertionOrder() : vector<string>{}));
	}

	fields["keys"] = J::Array(std::move(keys));

	if (authoringProvenance && !row.sourceEffectId.empty())
	{
		fields["sourceCamera"] = J::Object(
			{{"effectId", J::String(row.sourceEffectId)},
			 {"cameraId", J::String(row.sourceCameraId)},
			 {"clockAtStartMs", J::Number(row.sourceClockAtStartMs)},
			 {"playRate", J::Number(row.sourcePlayRate)}});
	}

	return J::Object(std::move(fields), baseline ? baseline->Get_ObjectInsertionOrder() : vector<string>{});
}

// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
void CEffectRecoveryCamera::Restore_AuthoringProvenance(
	vector<EFFECT_CAMERA_ROW>& rows, const vector<EFFECT_CAMERA_ROW>& admitted)
{
	const auto sameVector = [](const float3_t& a, const float3_t& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	};
	const auto same = [&](const EFFECT_CAMERA_ROW& a, const EFFECT_CAMERA_ROW& b)
	{
		if (a.startMs != b.startMs || a.cue.iDurationMs != b.cue.iDurationMs || a.modelRelative != b.modelRelative ||
			a.horizontalFov != b.horizontalFov || a.cue.eInterpolation != b.cue.eInterpolation ||
			a.cue.eEasing != b.cue.eEasing || a.cue.Keyframes.size() != b.cue.Keyframes.size() ||
			a.upVectors.size() != b.upVectors.size())
		{
			return false;
		}

		for (size_t i = 0; i < a.cue.Keyframes.size(); ++i)
		{
			const auto& x = a.cue.Keyframes[i];
			const auto& y = b.cue.Keyframes[i];

			if (x.iTimeMs != y.iTimeMs || x.fFovYDegrees != y.fFovYDegrees || x.cutBefore != y.cutBefore ||
				!sameVector(x.vEye, y.vEye) || !sameVector(x.vLookAt, y.vLookAt) ||
				!sameVector(a.upVectors[i], b.upVectors[i]))
			{
				return false;
			}
		}

		return true;
	};

	// 판단 1. 수치·벡터가 일치하는지 대조해 이펙트 요소가 가진 저작 출처 정보를 복원한다.
	for (auto& row : rows)
	{
		if (!row.sourceEffectId.empty())
		{
			continue;
		}

		const EFFECT_CAMERA_ROW* unique = nullptr;
		bool ambiguous = false;

		for (const auto& source : admitted)
		{
			if (!source.sourceEffectId.empty() && same(row, source))
			{
				if (unique)
				{
					ambiguous = true;
					break;
				}

				unique = &source;
			}
		}

		if (unique && !ambiguous)
		{
			row.sourceEffectId = unique->sourceEffectId;
			row.sourceCameraId = unique->sourceCameraId;
			row.sourceClockAtStartMs = unique->sourceClockAtStartMs;
			row.sourcePlayRate = unique->sourcePlayRate;
		}
	}
}

// 대표 호출 위치 · ClassSelectionPresentation.cpp의 ParsePhase
// document의 "cameras" 필드를 읽는다. 해석된 값은 out에 기록한다.
bool CEffectRecoveryCamera::Parse(
	const DATA_JSON_VALUE& document, const bool required, vector<EFFECT_CAMERA_ROW>& out, string& error)
{
	const auto* cameras = document.Find("cameras");

	// 판단 1. cameras의 멤버 Is_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!cameras && !required)
	{
		out.clear();
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 cameras의 JSON 형식을 먼저 확인한다.
	if (!cameras || !cameras->Is_Array() || cameras->Get_Array().size() > 64u)
	{
		error = "Sequence cameras must be an array with at most 64 rows.";
		return false;
	}

	vector<EFFECT_CAMERA_ROW> staged;
	staged.reserve(cameras->Get_Array().size());

	// 판단 3. cameras->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& value : cameras->Get_Array())
	{
		EFFECT_CAMERA_ROW row;
		string space, interpolation, easing;
		const auto* axis = value.Find("fovAxis");

		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 axis의 JSON 형식을 먼저 확인한다.
		if (axis && (!axis->Is_String() || (axis->Get_String() != "HORIZONTAL" && axis->Get_String() != "VERTICAL")))
		{
			error = "Unknown camera FOV axis.";
			return false;
		}

		row.horizontalFov = axis && axis->Get_String() == "HORIZONTAL";

		const auto* muted = value.Find("muted");
		const auto* keys = value.Find("keys");

		if (!Camera_Text(value, "cameraId", row.id) || !Camera_Text(value, "displayName", row.label) ||
			!Camera_Text(value, "source", row.source) || !Camera_Text(value, "space", space) ||
			!Camera_Text(value, "interpolation", interpolation) || !Camera_Text(value, "easing", easing) ||
			!Camera_Ms(value, "startMs", row.startMs) || !Camera_Ms(value, "durationMs", row.cue.iDurationMs) ||
			!muted || !muted->Is_Boolean() || !keys || !keys->Is_Array() || keys->Get_Array().size() > 4096u)
		{
			error = "Malformed camera row; the current sequence is preserved.";
			return false;
		}

		if (space != "WORLD" && space != "MODEL_ROOT")
		{
			error = "Unknown camera coordinate space.";
			return false;
		}

		row.modelRelative = space == "MODEL_ROOT";
		row.muted = muted->Get_Boolean();
		row.cue.strCueId = row.id;

		if (interpolation == "LINEAR")
		{
			row.cue.eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR;
		}
		else if (interpolation == "CATMULL_ROM")
		{
			row.cue.eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
		}
		else
		{
			error = "Unknown camera interpolation.";
			return false;
		}

		if (easing == "LINEAR")
		{
			row.cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
		}
		else if (easing == "SMOOTHSTEP")
		{
			row.cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
		}
		else if (easing == "HOLD")
		{
			row.cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::HOLD;
		}
		else
		{
			error = "Unknown camera easing.";
			return false;
		}

		if (const auto* origin = value.Find("sourceCamera"))
		{
			double rate = 0.;

			// 판단 3-2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!origin->Is_Object() || !Camera_Text(*origin, "effectId", row.sourceEffectId) ||
				!Camera_Text(*origin, "cameraId", row.sourceCameraId) ||
				!Camera_Ms(*origin, "clockAtStartMs", row.sourceClockAtStartMs) ||
				!Camera_Number(*origin, "playRate", rate) || row.sourceEffectId.empty() || row.sourceCameraId.empty())
			{
				error = "Malformed original camera authoring reference.";
				return false;
			}

			row.sourcePlayRate = static_cast<float>(rate);
		}

		row.cue.Keyframes.reserve(keys->Get_Array().size());
		row.upVectors.reserve(keys->Get_Array().size());

		// 판단 3-3. row.cue.Keyframes에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
		for (const auto& entry : keys->Get_Array())
		{
			VALTAN_CINEMATIC_CAMERA_KEYFRAME key;
			double fov = 0;
			float3_t up{0.f, 1.f, 0.f};
			const bool legacyFov = !axis && !entry.Find("fovDegrees");

			if (!Camera_Text(entry, "keyId", key.strSceneId) || !Camera_Ms(entry, "timeMs", key.iTimeMs) ||
				!Camera_Vector(entry, "eye", key.vEye) || !Camera_Vector(entry, "lookAt", key.vLookAt) ||
				(legacyFov ? !Camera_Number(entry, "fovYDegrees", fov)
						   : (!axis || entry.Find("fovYDegrees") || !Camera_Number(entry, "fovDegrees", fov))) ||
				((axis || entry.Find("up")) && !Camera_Vector(entry, "up", up)))
			{
				error = "Malformed camera key; the current sequence is preserved.";
				return false;
			}

			if (const auto* cut = entry.Find("cutBefore"))
			{
				if (!cut->Is_Boolean())
				{
					error = "Camera cutBefore must be boolean.";
					return false;
				}

				key.cutBefore = cut->Get_Boolean();
			}

			key.fFovYDegrees = static_cast<float>(fov);
			row.cue.Keyframes.push_back(std::move(key));
			row.upVectors.push_back(up);
		}

		staged.push_back(std::move(row));
	}

	if (!Validate(staged, error))
	{
		return false;
	}

	out = std::move(staged);

	return true;
}

// 대표 호출 위치 · CEffectRecoveryCamera::Parse
// rows.size() 값이 64u 초과인 경우 false를 반환한다. spans 항목을 정렬해 후속 작업에 넘긴다.
bool CEffectRecoveryCamera::Validate(const vector<EFFECT_CAMERA_ROW>& rows, string& error)
{
	if (rows.size() > 64u)
	{
		error = "A sequence supports at most 64 camera rows.";
		return false;
	}

	set<string> ids;
	vector<pair<uint32_t, uint32_t>> spans;

	for (const auto& row : rows)
	{
		// 판단 1. row.sourcePlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if ((!row.sourceEffectId.empty() || !row.sourceCameraId.empty()) &&
			(!CEffectV2Document::Is_ValidEffectId(row.sourceEffectId) || !row.sourceEffectId.ends_with(".restore") ||
			 !CEffectV2Document::Is_ValidEffectId(row.sourceCameraId) || row.sourceClockAtStartMs > MAX_CAMERA_MS ||
			 !std::isfinite(row.sourcePlayRate) || row.sourcePlayRate <= 0.f || row.sourcePlayRate > 10000.f))
		{
			error = "Invalid original camera authoring reference.";
			return false;
		}

		// 판단 2. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!CEffectV2Document::Is_ValidEffectId(row.id) || !ids.insert(row.id).second || row.label.size() > 512u ||
			row.source.size() > 2048u || !row.cue.iDurationMs || row.cue.iDurationMs > MAX_CAMERA_MS ||
			row.startMs > MAX_CAMERA_MS - row.cue.iDurationMs || row.upVectors.size() != row.cue.Keyframes.size() ||
			row.cue.Keyframes.empty() || row.cue.Keyframes.size() > 4096u || row.cue.Keyframes.front().iTimeMs != 0u ||
			(row.cue.eInterpolation != VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR &&
			 row.cue.eInterpolation != VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM) ||
			(row.cue.eEasing != VALTAN_CINEMATIC_CAMERA_EASING::LINEAR &&
			 row.cue.eEasing != VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP &&
			 row.cue.eEasing != VALTAN_CINEMATIC_CAMERA_EASING::HOLD))
		{
			error = "Invalid camera row identity, duration or interpolation.";
			return false;
		}

		set<string> keyIds;
		uint32_t previous = 0u;

		for (size_t i = 0; i < row.cue.Keyframes.size(); ++i)
		{
			const auto& key = row.cue.Keyframes[i];

			if (!CEffectV2Document::Is_ValidEffectId(key.strSceneId) || !keyIds.insert(key.strSceneId).second ||
				key.iTimeMs > row.cue.iDurationMs || (i && key.iTimeMs <= previous))
			{
				error = "Camera keys need unique IDs and increasing times inside their row.";
				return false;
			}

			previous = key.iTimeMs;

			const float values[] = {key.vEye.x, key.vEye.y, key.vEye.z, key.vLookAt.x, key.vLookAt.y, key.vLookAt.z};

			if (std::any_of(
					std::begin(values),
					std::end(values),
					[](float value)
					{
						return !std::isfinite(value) || std::abs(value) > 100000.f;
					}))
			{
				error = "Camera coordinates must be finite and within 100000 m.";
				return false;
			}

			VALTAN_CINEMATIC_CAMERA_POSE pose;

			if (!CValtanCinematicCameraController::Sample_Keyframe(key, pose) ||
				!Camera_ValidUp(key.vEye, key.vLookAt, row.upVectors[i]))
			{
				error = "Camera key has an invalid eye, target, up vector or FOV.";
				return false;
			}
		}

		if (!row.muted)
		{
			spans.emplace_back(row.startMs, row.startMs + row.cue.iDurationMs);
		}
	}

	std::sort(spans.begin(), spans.end());

	for (size_t i = 1; i < spans.size(); ++i)
	{
		if (spans[i].first < spans[i - 1u].second)
		{
			error = "Unmuted camera rows overlap. Move or mute one row before playback.";
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · SequenceCameraEditor.cpp의 CSequenceCameraEditor::Add_Key
// 위치 벡터를 입력 행렬 기준으로 변환한다. 계산 입력은 XMLoadFloat3(&pose.vEye), XMLoadFloat4x4(&root)이다.
bool CEffectRecoveryCamera::Sample(
	const EFFECT_CAMERA_ROW& row,
	const uint32_t clockMs,
	const float4x4_t& root,
	const float aspect,
	VALTAN_CINEMATIC_CAMERA_POSE& pose,
	float3_t& up,
	string& error)
{
	if (clockMs < row.startMs || clockMs >= row.startMs + row.cue.iDurationMs || row.muted)
	{
		error = "Camera row is inactive at this clock.";
		return false;
	}

	const float seconds = (clockMs - row.startMs) * .001f;

	if (!CValtanCinematicCameraController::Sample_Cue(row.cue, seconds, pose) ||
		!Camera_SampleUp(row.cue, row.upVectors, seconds, up))
	{
		error = "The shared camera sampler rejected the current row.";
		return false;
	}

	// 판단 1. 모델 상대 카메라 포즈만 기준 모델의 월드 좌표로 옮긴다. 변환 후 시선과 위쪽 벡터가 유효해야 그 시각의 카메라로 쓸 수 있다.
	if (row.modelRelative)
	{
		XMStoreFloat3(&pose.vEye, XMVector3TransformCoord(XMLoadFloat3(&pose.vEye), XMLoadFloat4x4(&root)));
		XMStoreFloat3(&pose.vLookAt, XMVector3TransformCoord(XMLoadFloat3(&pose.vLookAt), XMLoadFloat4x4(&root)));
		XMStoreFloat3(&up, XMVector3TransformNormal(XMLoadFloat3(&up), XMLoadFloat4x4(&root)));
	}

	if (!Camera_ValidUp(pose.vEye, pose.vLookAt, up) ||
		(row.horizontalFov && !Camera_ConvertFov(pose.fFovYDegrees, aspect, false)))
	{
		error = "Camera up vector or projection FOV is invalid; the prior pose is preserved.";
		return false;
	}

	return true;
}
NS_END
