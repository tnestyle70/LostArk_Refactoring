// 시퀀서의 소리·콜라이더 행을 검증·추가하고 시간에 맞는 소리 재생과 콜라이더 미리보기를 처리한다.

#include "EffectAuthoringSequencer.h"
#include "Client_StdDefines.h"
#include "Timeline_Playback.h"
#include "GameInstance.h"
#include "HitAreaWire.h"
#include "RuntimeAssetRoot.h"
#include <cctype>

NS_BEGIN(Client)

bool CEffectAuthoringSequencer::Presentation_Text(const string& text, size_t maximum, bool empty)
{
	return (empty || !text.empty()) && text.size() <= maximum && text.find('\0') == string::npos;
}

// 지속 시간이 0보다 크고 시작·끝이 최대 시퀀스 시간 범위에 들어오는지 확인한다.
bool CEffectAuthoringSequencer::Presentation_Time(uint32_t start, uint32_t duration)
{
	return duration > 0u && duration <= MAX_SEQUENCE_MS && start <= MAX_SEQUENCE_MS - duration;
}

// 표현 위치 벡터의 각 축이 유한하고 허용하는 공간 범위 안에 있는지 검사한다.
bool CEffectAuthoringSequencer::Presentation_Vector(const float3_t& value, float minimum, float maximum)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && value.x >= minimum &&
		   value.x <= maximum && value.y >= minimum && value.y <= maximum && value.z >= minimum && value.z <= maximum;
}

// dot 값이 std::string::npos와 같은 경우 빈 값을 반환한다. CRuntimeAssetRoot::Resolve에 relative를 인자로 전달한다.
std::filesystem::path CEffectAuthoringSequencer::Sound_Path(const string& assetId)
{
	if (!Presentation_Text(assetId, 1024u) || !assetId.starts_with("Sound/") || assetId.find(':') != string::npos ||
		assetId.find('\\') != string::npos)
	{
		return {};
	}

	const auto relative = std::filesystem::path(std::u8string(assetId.begin(), assetId.end()));

	if (relative.is_absolute() || relative.has_root_path() || (std::ranges::find(relative, "..") != relative.end()))
	{
		return {};
	}

	const auto dot = assetId.find_last_of('.');

	if (dot == string::npos)
	{
		return {};
	}

	auto extension = assetId.substr(dot);

	for (char& value : extension)
	{
		value = static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
	}

	// 판단 1. 경로가 Sound 아래의 상대 자산인지 확인한 다음 확장자로 재생 가능한 형식을 제한한다. 디렉터리나 임의 파일을 사운드 행에 연결하지 않는다.
	if (extension != ".wav" && extension != ".ogg" && extension != ".mp3")
	{
		return {};
	}

	const auto path = CRuntimeAssetRoot::Resolve(relative);
	error_code error;

	return !path.empty() && std::filesystem::is_regular_file(path, error) && !error ? path : std::filesystem::path{};
}

// resource.Collider.HalfExtents의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
bool CEffectAuthoringSequencer::Collider_Resource(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource)
{
	// 판단 1. resource.Collider.fRadiusM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 1-1. 충돌체에는 상자·부채꼴·역부채꼴 등 지원 종류만 사용할 수 있다.
	// 부채꼴 각도까지 해당 형상의 범위에서 해석할 수 있어야 시퀀스 리소스로 인정한다.
	if (resource.eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER || resource.Collider.strColliderKind != "GEOMETRY" ||
		!resource.strAssetId.empty() || !CEffectV2Document::Is_ValidEffectId(resource.strResourceId) ||
		!Presentation_Text(resource.strDisplayName, 512u) || !Presentation_Text(resource.strResourceKind, 128u, true) ||
		!Presentation_Text(resource.strDefaultAnchorKind, 128u, true) ||
		(resource.Collider.strShape != "BOX" && resource.Collider.strShape != "CIRCLE" &&
		 resource.Collider.strShape != "SECTOR" && resource.Collider.strShape != "REVERSE_SECTOR") ||
		!Presentation_Time(0u, resource.iDurationMs) || !std::isfinite(resource.Collider.fRadiusM) ||
		resource.Collider.fRadiusM < .001 || resource.Collider.fRadiusM > 10000.0 ||
		!std::isfinite(resource.Collider.fHalfAngleDegrees) ||
		(resource.Collider.strShape == "REVERSE_SECTOR" ? resource.Collider.fHalfAngleDegrees < 0.0
														: resource.Collider.fHalfAngleDegrees < .001) ||
		resource.Collider.fHalfAngleDegrees > 180.0)
	{
		return false;
	}

	for (const double extent : resource.Collider.HalfExtents)
	{
		if (!std::isfinite(extent) || extent < .001 || extent > 10000.0)
		{
			return false;
		}
	}

	return true;
}

HIT_AREA_SHAPE CEffectAuthoringSequencer::Collider_Wire(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource, const float3_t& scale)
{
	HIT_AREA_SHAPE shape;

	// 판단 1. Composition 플레이어의 형상 변환을 유지한다. 미터를 기존
	// 히트 영역 와이어의 센티미터로 바꾸며 BOX 높이는 표현용 부피로 유지한다.
	if (resource.Collider.strShape == "BOX")
	{
		const double halfWidth = resource.Collider.HalfExtents[0] * scale.x;
		const double halfLength = resource.Collider.HalfExtents[2] * scale.z;
		shape.fBoxHalfHeightM = static_cast<float>(resource.Collider.HalfExtents[1] * scale.y);
		shape.iAreaType = 2;
		shape.iAreaRange = static_cast<int32_t>((std::min)(halfLength * 200.0, 1000000000.0));
		shape.iAreaAngle = static_cast<int32_t>((std::min)(halfWidth * 200.0, 1000000000.0));
		shape.iAreaOffsetX = -shape.iAreaRange / 2;
	}
	else
	{
		shape.iAreaType = resource.Collider.strShape == "CIRCLE" ? 1 : 3;
		shape.iAreaRange = static_cast<int32_t>(
			(std::min)(resource.Collider.fRadiusM * (std::max)(scale.x, scale.z) * 100.0, 1000000000.0));
		shape.iAreaAngle = static_cast<int32_t>(resource.Collider.fHalfAngleDegrees * 2.0);

		if (shape.iAreaType == 3)
		{
			shape.fSectorRadiusXM = static_cast<float>(resource.Collider.fRadiusM * scale.x);
			shape.fSectorRadiusZM = static_cast<float>(resource.Collider.fRadiusM * scale.z);
			shape.fSectorAngleDegrees = static_cast<float>(resource.Collider.fHalfAngleDegrees * 2.0);
			shape.bReverseSector = resource.Collider.strShape == "REVERSE_SECTOR";
		}
	}

	return shape;
}

// rows.size() 값이 MAX_TRACK_ROWS 초과인 경우 false를 반환한다.
bool CEffectAuthoringSequencer::Validate_SoundRows(const vector<SOUND_ROW>& rows)
{
	if (rows.size() > MAX_TRACK_ROWS)
	{
		m_Status = "A sequence supports at most 256 Sound occurrences.";
		return false;
	}

	set<string> ids;

	for (const auto& row : rows)
	{
		// 판단 1. row.volume가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!CEffectV2Document::Is_ValidEffectId(row.id) || !ids.insert(row.id).second ||
			!Presentation_Text(row.label, 512u, true) || !Presentation_Time(row.startMs, row.durationMs) ||
			row.sourceStartMs > MAX_SEQUENCE_MS - row.durationMs || !std::isfinite(row.volume) || row.volume < 0.f ||
			row.volume > 4.f)
		{
			m_Status = "Invalid Sound identity, timing, source trim or volume: " + row.id;
			return false;
		}

		const auto path = Sound_Path(row.assetId);
		uint32_t sourceDuration = 0u;

		if (path.empty() || !CGameInstance::Get().Get_SoundDurationMs(path.wstring(), sourceDuration))
		{
			m_Status = "Sound asset is missing, unsafe or cannot be decoded: " + row.assetId;
			return false;
		}

		if (row.sourceStartMs >= sourceDuration)
		{
			m_Status = "Sound source trim starts at or beyond its natural end: " + row.id;
			return false;
		}
	}

	return true;
}

bool CEffectAuthoringSequencer::Validate_ColliderRows(const vector<COLLIDER_ROW>& rows)
{
	if (rows.size() > MAX_TRACK_ROWS)
	{
		m_Status = "A sequence supports at most 256 Collider occurrences.";
		return false;
	}

	set<string> ids;

	for (const auto& row : rows)
	{
		// 판단 1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!CEffectV2Document::Is_ValidEffectId(row.id) || !ids.insert(row.id).second ||
			!Presentation_Text(row.label, 512u, true) || !Collider_Resource(row.resource) ||
			!Presentation_Time(row.startMs, row.durationMs) || !Presentation_Vector(row.offset, -100000.f, 100000.f) ||
			!Presentation_Vector(row.rotation, -100000.f, 100000.f) ||
			!Presentation_Vector(row.scale, .001f, 10000.f) || !Presentation_Text(row.anchorSlotId, 128u))
		{
			m_Status = "Invalid geometry Collider resource, transform, timing or anchor: " + row.id;
			return false;
		}
	}

	// Load는 준비 중인 모델을 대상으로 이름이 있는 기준점을
	// 검사한다. 이 구조 검사가 이전 선택 모델을 읽지 않게 한다.
	return true;
}

// Validate_SoundRows(staged) 검사를 통과하지 못한 경우 false를 반환한다. row를 m_Sounds의 끝에 추가한다. row 항목을 m_Sounds 끝에 추가해 수집한 순서를 보존한다.
bool CEffectAuthoringSequencer::Append_Sound(const string& assetId, uint32_t durationMs)
{
	TIMELINE_EDIT edit(*this);
	SOUND_ROW row;
	uint32_t ordinal = 1u;

	do
	{
		row.id = "sound.occurrence." + std::to_string(ordinal++);
	} while ((Find_TimelineRow(m_Sounds, row.id) != m_Sounds.end()));

	row.assetId = assetId;
	row.label = assetId.substr(assetId.find_last_of('/') + 1u);
	row.startMs = ClockMs();

	if (!durationMs)
	{
		const auto path = Sound_Path(assetId);

		if (path.empty() || !CGameInstance::Get().Get_SoundDurationMs(path.wstring(), durationMs))
		{
			m_Status = "Sound source duration is unavailable: " + assetId;
			return false;
		}
	}

	row.durationMs = durationMs;

	auto staged = m_Sounds;
	staged.push_back(row);

	if (!Validate_SoundRows(staged))
	{
		return false;
	}

	auto& sound = CGameInstance::Get();

	if (m_Active)
	{
		const auto path = Sound_Path(assetId);

		// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (path.empty())
		{
			m_Status = "Sound source preparation failed; the current timeline is preserved.";
			return false;
		}

		row.handle = sound.Play_SoundCue(path.wstring(), row.volume, row.sourceStartMs, true);

		if (!row.handle)
		{
			m_Status = "Sound channel preparation failed; the current timeline is preserved.";
			return false;
		}

		row.sampledAge = row.sourceStartMs;
	}

	if (!Commit_TransientPreview())
	{
		if (row.handle)
		{
			sound.Stop_SoundCue(row.handle);
		}

		return false;
	}

	m_Sounds.push_back(std::move(row));

	if (m_Sounds.back().handle)
	{
		sound.Pause_SoundCue(m_Sounds.back().handle, m_Paused);
	}

	Select_TimelineRow(TRACK_KIND::SOUND, m_Sounds.back().id);
	m_Dirty = true;
	Preserve_ClockDuringAuthoring();
	m_Status = "Appended Sound at " + std::to_string(ClockMs()) + " ms.";

	return true;
}

// Validate_ColliderRows(staged) 검사를 통과하지 못한 경우 또는 Validate_Anchor(row.anchorSlotId, m_ModelRoot, m_UseKouku) 검사를 통과하지 못한 경우 false를 반환한다. row를 m_Colliders의 끝에 추가한다. row 항목을 m_Colliders 끝에 추가해 수집한 순서를 보존한다.
bool CEffectAuthoringSequencer::Append_Collider(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource)
{
	TIMELINE_EDIT edit(*this);
	COLLIDER_ROW row;
	uint32_t ordinal = 1u;

	do
	{
		row.id = "collider.occurrence." + std::to_string(ordinal++);
	} while ((Find_TimelineRow(m_Colliders, row.id) != m_Colliders.end()));

	row.resource = resource;
	row.label = resource.strDisplayName;
	row.startMs = ClockMs();
	row.durationMs = resource.iDurationMs;
	row.anchorSlotId = m_DefaultAnchorSlotId;

	auto staged = m_Colliders;
	staged.push_back(row);

	// 판단 1. 충돌 행을 임시 목록에 추가한 뒤 행의 값과 앵커가 함께 유효한지 확인한다. 잘못된 앵커 때문에 현재 미리보기를 먼저 교체하지 않는다.
	if (!Validate_ColliderRows(staged) || !Validate_Anchor(row.anchorSlotId, m_ModelRoot, m_UseKouku))
	{
		return false;
	}

	if (!Commit_TransientPreview())
	{
		return false;
	}

	m_Colliders.push_back(std::move(row));
	Select_TimelineRow(TRACK_KIND::COLLIDER, m_Colliders.back().id);
	m_Dirty = true;
	Preserve_ClockDuringAuthoring();
	m_Status = "Appended Collider at " + std::to_string(ClockMs()) + " ms.";

	return true;
}

bool CEffectAuthoringSequencer::Sample_Sounds(bool forceSeek)
{
	if (!m_Active || m_Transient)
	{
		Stop_Sounds();
		return true;
	}

	const auto clock = ClockMs();
	auto& sound = CGameInstance::Get();

	for (auto& row : m_Sounds)
	{
		if (row.muted || !CTimeline_Playback::Is_Active(clock, row.startMs, row.durationMs))
		{
			if (row.handle)
			{
				sound.Stop_SoundCue(row.handle);
			}

			row.handle = 0u;
			row.sampledAge = -1;
			continue;
		}

		const auto sourceAge = row.sourceStartMs + (clock - row.startMs);
		const bool reposition = forceSeek || (row.sampledAge >= 0 && sourceAge < row.sampledAge);

		if (row.sampledAge >= 0 && !reposition)
		{
			// 판단 1. 자연 종료한 FMOD 채널은 틱마다 다시 만들지 않는다. 새 재생
			// 구간·Restart·Loop 또는 명시적 Seek에서만 다시 생성할 수 있다.
			if (row.handle)
			{
				sound.Pause_SoundCue(row.handle, m_Paused);
			}

			row.sampledAge = sourceAge;
			continue;
		}

		const auto path = Sound_Path(row.assetId);
		uint32_t sourceDuration = 0u;

		if (path.empty() || !sound.Get_SoundDurationMs(path.wstring(), sourceDuration))
		{
			m_Status = "Sound occurrence cannot resolve its source: " + row.id;
			return false;
		}

		if (sourceAge >= sourceDuration)
		{
			if (row.handle)
			{
				sound.Stop_SoundCue(row.handle);
			}

			row.handle = 0u;
			row.sampledAge = sourceAge;
			continue;
		}

		if (row.handle && sound.Is_SoundCueActive(row.handle))
		{
			sound.Pause_SoundCue(row.handle, true);
			sound.Seek_SoundCue(row.handle, sourceAge);
			sound.Pause_SoundCue(row.handle, m_Paused);
		}
		else
		{
			if (row.handle)
			{
				sound.Stop_SoundCue(row.handle);
			}

			row.handle = sound.Play_SoundCue(path.wstring(), row.volume, sourceAge, m_Paused);

			if (!row.handle)
			{
				m_Status = "Sound occurrence could not start: " + row.id;
				return false;
			}
		}

		row.sampledAge = sourceAge;
	}

	return true;
}

// CGameInstance::Get().Stop_SoundCue에 row.handle를 전달해 해당 음향 재생을 중지한다.
void CEffectAuthoringSequencer::Stop_Sounds()
{
	for (auto& row : m_Sounds)
	{
		if (row.handle)
		{
			CGameInstance::Get().Stop_SoundCue(row.handle);
		}

		row.handle = 0u;
		row.sampledAge = -1;
	}
}

void CEffectAuthoringSequencer::Render_Colliders()
{
#ifdef _DEBUG
	// 판단 1. Release AW의 Effect·Sound 재생은 유지하고 collider 관측 도형만 Debug에 한정한다.
	if (!m_Active || m_Transient)
	{
		return;
	}
	float4x4_t root;
	if (!Resolve_Root(root))
	{
		return;
	}
	const auto clock = ClockMs();
	for (const auto& row : m_Colliders)
	{
		if (row.muted || !row.debugRender || !CTimeline_Playback::Is_Active(clock, row.startMs, row.durationMs))
		{
			continue;
		}

		EFFECT_ROW anchorRow;
		anchorRow.anchorSlotId = row.anchorSlotId;
		float4x4_t anchor;

		// 판단 2. XMLoadFloat4x4도 anchor를 사용하므로 먼저 Resolve_RowPivot의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Resolve_RowPivot(anchorRow, root, anchor))
		{
			continue;
		}

		matrix_t basis = XMLoadFloat4x4(&anchor);
		bool valid = !XMMatrixIsNaN(basis) && !XMMatrixIsInfinite(basis);

		for (size_t axis = 0; valid && axis < 3u; ++axis)
		{
			const auto length = XMVectorGetX(XMVector3LengthSq(basis.r[axis]));
			valid = std::isfinite(length) && length >= .000001f;

			if (valid)
			{
				basis.r[axis] = XMVectorSetW(XMVector3Normalize(basis.r[axis]), 0.f);
			}
		}

		if (!valid)
		{
			m_Status = "Collider anchor has a singular transform: " + row.id;
			continue;
		}

		// 배율은 이미 Collider_Wire에 반영됐다. occurrence의
		// 회전·오프셋과 샘플한 기준점은 유지하고 형상 치수를 다시 확대하지 않는다.
		const matrix_t placed = XMMatrixRotationRollPitchYaw(
									XMConvertToRadians(row.rotation.x),
									XMConvertToRadians(row.rotation.y),
									XMConvertToRadians(row.rotation.z)) *
								XMMatrixTranslation(row.offset.x, row.offset.y, row.offset.z) * basis;

		// 판단 3. 이번 순회의 ID 기준은 "BOX"이다. row.resource.Collider.strShape 값이 다르면 이 항목을 건너뛴다.
		if (row.resource.Collider.strShape != "BOX" &&
			XMVectorGetX(XMVector3LengthSq(XMVectorSetY(placed.r[2], 0.f))) < 1e-12f)
		{
			m_Status = "Collider footprint needs a nonvertical forward axis: " + row.id;
			continue;
		}

		float4x4_t world;

		XMStoreFloat4x4(&world, placed);
		// 표시할 미리보기 형상만 만든다. 충돌 오브젝트·피해 판정·서버 상태는 생성하지 않는다.
		CHitAreaWire::Draw(
			world,
			row.productShape ? *row.productShape : Collider_Wire(row.resource, row.scale),
			0xff40dfff);
	}
#endif
}

NS_END
