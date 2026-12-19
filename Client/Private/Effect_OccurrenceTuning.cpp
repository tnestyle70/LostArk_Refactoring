#include "Effect_OccurrenceTuning.h"
#include "Client_StdDefines.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_VisualProgramCorpus.h"
#include <cfloat>

NS_BEGIN(EffectOccurrenceTuningPrivate)

constexpr string_view TUNING_SCHEMA = "lostark.effect-occurrence-tuning";
constexpr string_view SOURCE_OVERLAY_SCHEMA = "lostark.effect-source-authoring-overlay";
constexpr size_t MAXIMUM_TUNING_BYTES = 8u * 1024u * 1024u;

// 대표 호출 위치 · Parse_Value
// Value가 유효한 경우 그리고 Value->Get_Type() 값이 eType와 같은 경우 Value를 반환한다. 그 밖에는 nullptr를 반환한다.
const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& Object, const string_view Name, const DATA_JSON_TYPE eType)
{
	const DATA_JSON_VALUE* Value = Object.Find(Name);

	return nullptr != Value && Value->Get_Type() == eType ? Value : nullptr;
}

// 대표 호출 위치 · Parse_Value
// Key를 키로 Object.Get_Object()에서 존재 여부를 확인한다.
bool_t Has_ExactOrderedKeys(const DATA_JSON_VALUE& Object, const initializer_list<string_view> Keys)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 Object의 JSON 형식을 먼저 확인한다.
	if (!Object.Is_Object() || Object.Get_Object().size() != Keys.size() ||
		Object.Get_ObjectInsertionOrder().size() != Keys.size())
	{
		return false;
	}

	size_t Index = 0u;

	// 판단 2. Keys의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const string_view Key : Keys)
	{
		if (!Object.Get_Object().contains(Key) || Object.Get_ObjectInsertionOrder()[Index++] != Key)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CEffectOccurrenceTuningCodec::Parse_RuntimePayload
// SHA-256 문자열이 64자리인지 확인하고 각 문자가 허용된 16진수 표기인지 검사한다.
bool_t Is_LowerHexSha256(const string_view Value)
{
	return Value.size() == 64u && std::all_of(
									  Value.begin(),
									  Value.end(),
									  [](const char Character)
									  {
										  return (Character >= '0' && Character <= '9') ||
												 (Character >= 'a' && Character <= 'f');
									  });
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Validate
// Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_StableEffectAssetId(const string_view Value)
{
	return !Value.empty() && Value.size() <= 256u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const char Character)
			   {
				   return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
						  (Character >= '0' && Character <= '9') || Character == '_' || Character == '-' ||
						  Character == '.';
			   });
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Validate
// Value의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
bool_t Is_RuntimeOccurrenceId(const string_view Value)
{
	return !Value.empty() && Value.size() <= 1024u &&
		   std::none_of(
			   Value.begin(),
			   Value.end(),
			   [](const unsigned char Character)
			   {
				   return Character < 0x20u || Character == 0x7fu;
			   });
}

// 대표 호출 위치 · Parse_Value
// Object에서 Name로 지정한 필드를 배열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool_t Read_Float3(const DATA_JSON_VALUE& Object, const string_view Name, float3_t& OutValue)
{
	const DATA_JSON_VALUE* Value = Required(Object, Name, DATA_JSON_TYPE::ARRAY);

	// 판단 1. Value의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Value || Value->Get_Array().size() != 3u)
	{
		return false;
	}

	float Values[3]{};

	for (size_t Index = 0u; Index < 3u; ++Index)
	{
		const DATA_JSON_VALUE& Component = Value->Get_Array()[Index];

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 Component의 JSON 형식을 먼저 확인한다.
		if (!Component.Is_Number() || !std::isfinite(Component.Get_Number()) ||
			Component.Get_Number() < -static_cast<double>(FLT_MAX) ||
			Component.Get_Number() > static_cast<double>(FLT_MAX))
		{
			return false;
		}

		Values[Index] = static_cast<float>(Component.Get_Number());
	}

	OutValue = {Values[0], Values[1], Values[2]};

	return true;
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Parse_RuntimePayload
// Root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "effectAssetId", "entries"도 각 필드 형식에 맞춰 읽는다.
bool_t Parse_Value(const DATA_JSON_VALUE& Root, EFFECT_OCCURRENCE_TUNING_DOCUMENT& OutDocument, string& strOutError)
{
	if (!Has_ExactOrderedKeys(Root, {"schema", "formatVersion", "effectAssetId", "entries"}))
	{
		strOutError = "Occurrence tuning root fields or order are invalid.";
		return false;
	}

	const DATA_JSON_VALUE* Schema = Required(Root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* Version = Required(Root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* EffectId = Required(Root, "effectAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* Entries = Required(Root, "entries", DATA_JSON_TYPE::ARRAY);

	if (nullptr == Schema || Schema->Get_String() != TUNING_SCHEMA || nullptr == Version ||
		Version->Was_FloatingPointToken() ||
		Version->Get_Number() != static_cast<double>(EFFECT_OCCURRENCE_TUNING_FORMAT_VERSION) || nullptr == EffectId ||
		nullptr == Entries || Entries->Get_Array().size() > 4096u)
	{
		strOutError = "Occurrence tuning root identity is invalid.";
		return false;
	}

	EFFECT_OCCURRENCE_TUNING_DOCUMENT Staged;
	Staged.iFormatVersion = EFFECT_OCCURRENCE_TUNING_FORMAT_VERSION;
	Staged.strEffectAssetId = EffectId->Get_String();
	Staged.Entries.reserve(Entries->Get_Array().size());

	for (size_t Index = 0u; Index < Entries->Get_Array().size(); ++Index)
	{
		const DATA_JSON_VALUE& Row = Entries->Get_Array()[Index];

		if (!Has_ExactOrderedKeys(
				Row,
				{"occurrenceId", "sourceOccurrenceRowSha256", "provenance", "effectiveLocalTransform"}))
		{
			strOutError = "Occurrence tuning entry fields or order are invalid.";
			return false;
		}

		const DATA_JSON_VALUE* OccurrenceId = Required(Row, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* RowSha = Required(Row, "sourceOccurrenceRowSha256", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* Provenance = Required(Row, "provenance", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* Transform = Required(Row, "effectiveLocalTransform", DATA_JSON_TYPE::OBJECT);

		// 판단 1. OccurrenceId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == OccurrenceId || nullptr == RowSha || nullptr == Provenance || nullptr == Transform ||
			!Has_ExactOrderedKeys(*Transform, {"position", "rotationDegrees", "scale"}))
		{
			strOutError = "Occurrence tuning entry identity is invalid.";
			return false;
		}

		EFFECT_OCCURRENCE_TUNING_ENTRY Parsed;
		Parsed.strOccurrenceId = OccurrenceId->Get_String();
		Parsed.strSourceOccurrenceRowSha256 = RowSha->Get_String();
		Parsed.strProvenance = Provenance->Get_String();

		if (!Read_Float3(*Transform, "position", Parsed.EffectiveLocalTransform.vPosition) ||
			!Read_Float3(*Transform, "rotationDegrees", Parsed.EffectiveLocalTransform.vRotationDegrees) ||
			!Read_Float3(*Transform, "scale", Parsed.EffectiveLocalTransform.vScale))
		{
			strOutError = "Occurrence tuning transform is invalid.";
			return false;
		}

		Staged.Entries.push_back(std::move(Parsed));
	}

	if (!CEffectOccurrenceTuningCodec::Validate(Staged, strOutError))
	{
		return false;
	}

	OutDocument = std::move(Staged);
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectSourceAuthoringOverlayCodec::Parse
// Root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "effectAssetId", "sourceProgramSha256"도 각 필드 형식에 맞춰 읽는다.
bool_t Parse_SourceOverlayValue(
	const DATA_JSON_VALUE& Root, EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutDocument, string& strOutError)
{
	const DATA_JSON_VALUE* Schema = Required(Root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* Version = Required(Root, "formatVersion", DATA_JSON_TYPE::NUMBER);

	if (nullptr == Schema || Schema->Get_String() != SOURCE_OVERLAY_SCHEMA || nullptr == Version ||
		Version->Was_FloatingPointToken() ||
		(Version->Get_Number() != 1.0 &&
		 Version->Get_Number() != static_cast<double>(EFFECT_SOURCE_AUTHORING_OVERLAY_FORMAT_VERSION)))
	{
		strOutError = "Source authoring overlay root identity is invalid.";
		return false;
	}

	const bool_t bLegacyV1 = Version->Get_Number() == 1.0;

	if (!(bLegacyV1 ? Has_ExactOrderedKeys(
						  Root,
						  {"schema", "formatVersion", "effectAssetId", "sourceProgramSha256", "entries"})
					: Has_ExactOrderedKeys(
						  Root,
						  {"schema",
						   "formatVersion",
						   "effectAssetId",
						   "sourceProgramSha256",
						   "entries",
						   "supplementalDocument"})))
	{
		strOutError = "Source authoring overlay root fields or order are invalid.";
		return false;
	}

	const DATA_JSON_VALUE* EffectId = Required(Root, "effectAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* ProgramSha = Required(Root, "sourceProgramSha256", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* Entries = Required(Root, "entries", DATA_JSON_TYPE::ARRAY);

	// 판단 1. EffectId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == EffectId || nullptr == ProgramSha || nullptr == Entries || Entries->Get_Array().size() > 4096u)
	{
		strOutError = "Source authoring overlay root identity is invalid.";
		return false;
	}

	EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT Staged;
	Staged.iFormatVersion = EFFECT_SOURCE_AUTHORING_OVERLAY_FORMAT_VERSION;
	Staged.strEffectAssetId = EffectId->Get_String();
	Staged.strSourceProgramSha256 = ProgramSha->Get_String();
	Staged.SupplementalDocument =
		CEffectSourceAuthoringOverlayCodec::Create_EmptySupplementalDocument(Staged.strEffectAssetId);
	Staged.Entries.reserve(Entries->Get_Array().size());

	// 판단 2. Entries->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Row : Entries->Get_Array())
	{
		const bool_t bEntryFieldsValid = bLegacyV1 ? Has_ExactOrderedKeys(
														 Row,
														 {"occurrenceId",
														  "sourceOccurrenceRowSha256",
														  "sourceElementId",
														  "provenance",
														  "effectiveLocalTransform"})
												   : Has_ExactOrderedKeys(
														 Row,
														 {"occurrenceId",
														  "sourceOccurrenceRowSha256",
														  "sourceElementId",
														  "provenance",
														  "visible",
														  "effectiveLocalTransform"});

		if (!bEntryFieldsValid)
		{
			strOutError = "Source authoring overlay entry fields or order are invalid.";
			return false;
		}

		const DATA_JSON_VALUE* OccurrenceId = Required(Row, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* RowSha = Required(Row, "sourceOccurrenceRowSha256", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* SourceElementId = Required(Row, "sourceElementId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* Provenance = Required(Row, "provenance", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* Visible = bLegacyV1 ? nullptr : Required(Row, "visible", DATA_JSON_TYPE::BOOLEAN);
		const DATA_JSON_VALUE* Transform = Required(Row, "effectiveLocalTransform", DATA_JSON_TYPE::OBJECT);

		// 판단 2-1. OccurrenceId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == OccurrenceId || nullptr == RowSha || nullptr == SourceElementId || nullptr == Provenance ||
			(!bLegacyV1 && nullptr == Visible) || nullptr == Transform ||
			!Has_ExactOrderedKeys(*Transform, {"position", "rotationDegrees", "scale"}))
		{
			strOutError = "Source authoring overlay entry identity is invalid.";
			return false;
		}

		EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY Parsed;
		Parsed.strOccurrenceId = OccurrenceId->Get_String();
		Parsed.strSourceOccurrenceRowSha256 = RowSha->Get_String();
		Parsed.strSourceElementId = SourceElementId->Get_String();
		Parsed.strProvenance = Provenance->Get_String();
		Parsed.bVisible = bLegacyV1 ? true : Visible->Get_Boolean();

		if (!Read_Float3(*Transform, "position", Parsed.EffectiveLocalTransform.vPosition) ||
			!Read_Float3(*Transform, "rotationDegrees", Parsed.EffectiveLocalTransform.vRotationDegrees) ||
			!Read_Float3(*Transform, "scale", Parsed.EffectiveLocalTransform.vScale))
		{
			strOutError = "Source authoring overlay transform is invalid.";
			return false;
		}

		Staged.Entries.push_back(std::move(Parsed));
	}

	if (!bLegacyV1)
	{
		const DATA_JSON_VALUE* Supplemental = Required(Root, "supplementalDocument", DATA_JSON_TYPE::OBJECT);

		if (nullptr == Supplemental ||
			!CEffectDocumentCodec::Parse_Value(*Supplemental, Staged.SupplementalDocument, strOutError))
		{
			if (strOutError.empty())
			{
				strOutError = "Source authoring overlay supplemental document is invalid.";
			}

			return false;
		}
	}

	if (!CEffectSourceAuthoringOverlayCodec::Validate(Staged, strOutError))
	{
		return false;
	}

	OutDocument = std::move(Staged);
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Validate
// Value.x, Value.y, Value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_FiniteBounded3(const float3_t& Value, const float Minimum, const float Maximum)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z) && Value.x >= Minimum &&
		   Value.x <= Maximum && Value.y >= Minimum && Value.y <= Maximum && Value.z >= Minimum && Value.z <= Maximum;
}

// 호출 위치 · Write_Float3
// Value 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
void Write_Float(std::ostream& Output, const float Value)
{
	Output << std::setprecision(numeric_limits<float>::max_digits10) << Value;

	if (std::floor(Value) == Value)
	{
		Output << ".0";
	}
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Serialize
// 입력 Output와 Value.x를 Write_Float에 전달한다.
void Write_Float3(std::ostream& Output, const float3_t& Value)
{
	Output << '[';
	Write_Float(Output, Value.x);
	Output << ", ";
	Write_Float(Output, Value.y);
	Output << ", ";
	Write_Float(Output, Value.z);
	Output << ']';
}

// 호출 위치 · CEffectSourceAuthoringOverlayCodec::Serialize
// Indent 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
void Write_IndentedJson(std::ostream& Output, const string_view Json, const size_t iIndent)
{
	const string Indent(iIndent, ' ');
	size_t iLineStart = 0u;

	while (iLineStart < Json.size())
	{
		const size_t iLineEnd = Json.find('\n', iLineStart);
		const size_t iCount = string_view::npos == iLineEnd ? Json.size() - iLineStart : iLineEnd - iLineStart;
		Output << Indent << Json.substr(iLineStart, iCount);

		if (string_view::npos == iLineEnd)
		{
			break;
		}

		Output << '\n';
		iLineStart = iLineEnd + 1u;
	}
}

// 호출 위치 · Save_AtomicValidated
// 프로세스 안의 원자 카운터로 파일 교체 시도마다 서로 다른 트랜잭션 경로를 만든다.
std::filesystem::path Make_TransactionPath(const std::filesystem::path& Destination, const wstring_view Role)
{
	static std::atomic_uint64_t Counter = 0u;
	const uint64_t Index = Counter.fetch_add(1u, std::memory_order_relaxed);
	const auto Clock = std::chrono::steady_clock::now().time_since_epoch().count();

	return Destination.wstring() + L"." + wstring(Role) + L"." + std::to_wstring(Clock) + L"." + std::to_wstring(Index);
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument
// 원본 프로그램 벡터 성분이 유한하고 float로 표현 가능한 범위인지 확인한 뒤 세 성분에 대입한다.
bool_t Assign_ProgramFloat3(const array<double, 3u>& Source, float3_t& OutValue)
{
	for (const double Component : Source)
	{
		// 판단 1. Component가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(Component) || Component < -static_cast<double>(FLT_MAX) ||
			Component > static_cast<double>(FLT_MAX))
		{
			return false;
		}
	}

	OutValue = {static_cast<float>(Source[0]), static_cast<float>(Source[1]), static_cast<float>(Source[2])};

	return true;
}

// 호출 위치 · CEffectOccurrenceTuningCodec::Save_AtomicIfUnchanged
// ValidateDocument에서 Document, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
template <typename ValidateFn>
bool_t Save_AtomicValidated(
	const std::filesystem::path& Path,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
	const string_view strExpectedCanonicalDocument,
	ValidateFn&& ValidateDocument,
	string& strOutError)
{
	// 판단 1. CEffectOccurrenceTuningCodec::Serialize도 Document를 사용하므로 먼저 ValidateDocument의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!ValidateDocument(Document, strOutError))
	{
		return false;
	}

	error_code Error;
	std::filesystem::create_directories(Path.parent_path(), Error);

	if (Error)
	{
		strOutError = "Occurrence tuning authoring directory creation failed.";
		return false;
	}

	const std::filesystem::path Temporary = Make_TransactionPath(Path, L"tmp");
	const std::filesystem::path Backup = Make_TransactionPath(Path, L"bak");
	const string Json = CEffectOccurrenceTuningCodec::Serialize(Document);
	{
		ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
		Output.write(Json.data(), static_cast<std::streamsize>(Json.size()));
		Output.flush();

		if (!Output)
		{
			strOutError = "Occurrence tuning temporary write failed.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}
	EFFECT_OCCURRENCE_TUNING_DOCUMENT RoundTrip;

	if (!CEffectOccurrenceTuningCodec::Load(Temporary, RoundTrip, strOutError) ||
		!ValidateDocument(RoundTrip, strOutError) || CEffectOccurrenceTuningCodec::Serialize(RoundTrip) != Json)
	{
		if (strOutError.empty())
		{
			strOutError = "Occurrence tuning temporary round-trip changed data.";
		}

		std::filesystem::remove(Temporary, Error);
		return false;
	}

	Error.clear();

	const bool_t bDestinationExists = std::filesystem::exists(Path, Error);

	if (Error)
	{
		strOutError = "Occurrence tuning destination state could not be checked.";
		std::filesystem::remove(Temporary, Error);
		return false;
	}

	if (strExpectedCanonicalDocument.empty())
	{
		if (bDestinationExists)
		{
			strOutError = "Occurrence tuning appeared after this session began; reload before saving.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}
	else
	{
		EFFECT_OCCURRENCE_TUNING_DOCUMENT Current;
		string CurrentError;

		if (!bDestinationExists || !CEffectOccurrenceTuningCodec::Load(Path, Current, CurrentError) ||
			CEffectOccurrenceTuningCodec::Serialize(Current) != strExpectedCanonicalDocument)
		{
			strOutError = "Occurrence tuning changed on disk; reload before saving.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}

	if (bDestinationExists)
	{
		Error.clear();
		std::filesystem::rename(Path, Backup, Error);

		if (Error)
		{
			strOutError = "Occurrence tuning destination backup failed.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}

	Error.clear();
	std::filesystem::rename(Temporary, Path, Error);

	if (Error)
	{
		error_code RestoreError;

		if (bDestinationExists)
		{
			std::filesystem::rename(Backup, Path, RestoreError);
		}

		std::filesystem::remove(Temporary, RestoreError);
		strOutError =
			RestoreError ? "Occurrence tuning promote and rollback failed." : "Occurrence tuning promote failed.";
		return false;
	}

	std::filesystem::remove(Backup, Error);
	strOutError.clear();

	return true;
}

// Collect_VisualTuningTargets가 원본 행 해시와 투영된 요소 ID를 짝짓는다. 검증·적용 단계는 같은 요소에 변환 조정이 허용되는지 함께 확인한다.
struct VISUAL_TUNING_TARGET final
{
	string strRowSha256;
	string strTargetElementId;
	bool_t bTuningEligibleTransform = false;
};

// 호출 위치 · CEffectOccurrenceTuningCodec::Validate_AgainstProjection
bool_t Collect_VisualTuningTargets(
	const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& Projection,
	map<string, VISUAL_TUNING_TARGET, std::less<>>& OutTargets,
	string& strOutError)
{
	OutTargets.clear();

	// 판단 1. 허용된 시각 프로그램 행의 occurrence ID에 해당 대상·해시 정보를 연결한다. 대상 식별자가 빠졌거나 중복되면 오류를 반환한다.
	for (const EFFECT_VISUAL_PROGRAM_ROW& Row : Projection.Get_AdmittedRows())
	{
		if (!Row.TargetIdentity.has_value() || !OutTargets
													.emplace(
														Row.Selector.strOccurrenceId,
														VISUAL_TUNING_TARGET{
															Row.strRowSha256,
															Row.TargetIdentity->strTargetElementId,
															Row.bTuningEligibleTransform})
													.second)
		{
			strOutError = "Visual projection contains a malformed or duplicate occurrence.";
			return false;
		}
	}

	for (const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Row : Projection.Get_AdmittedSupplementalElements())
	{
		if (Row.TargetIdentity.strTargetElementId.empty() || !OutTargets
																  .emplace(
																	  Row.Selector.strOccurrenceId,
																	  VISUAL_TUNING_TARGET{
																		  Row.strRowSha256,
																		  Row.TargetIdentity.strTargetElementId,
																		  Row.bTuningEligibleTransform})
																  .second)
		{
			strOutError = "Visual projection contains a malformed or duplicate supplemental occurrence.";
			return false;
		}
	}

	return true;
}
NS_END

using namespace EffectOccurrenceTuningPrivate;

NS_BEGIN(Client)
// 호출 위치 · CEffectOccurrenceTuningCodec::Load
// Utf8Json를 JSON 값 Root으로 해석한다. 해석 오류는 strOutError에 전달한다.
bool_t CEffectOccurrenceTuningCodec::Parse(
	const string_view Utf8Json, EFFECT_OCCURRENCE_TUNING_DOCUMENT& OutDocument, string& strOutError)
{
	if (Utf8Json.size() > MAXIMUM_TUNING_BYTES)
	{
		strOutError = "Occurrence tuning exceeds its byte limit.";
		return false;
	}

	if (Utf8Json.size() >= 3u && static_cast<unsigned char>(Utf8Json[0]) == 0xefu &&
		static_cast<unsigned char>(Utf8Json[1]) == 0xbbu && static_cast<unsigned char>(Utf8Json[2]) == 0xbfu)
	{
		strOutError = "Occurrence tuning UTF-8 BOM is forbidden.";
		return false;
	}

	if (Utf8Json.find('\r') != string_view::npos)
	{
		strOutError = "Occurrence tuning must use LF-only newlines.";
		return false;
	}

	DATA_JSON_PARSE_LIMITS Limits;
	Limits.iMaximumBytes = MAXIMUM_TUNING_BYTES;
	Limits.iMaximumDepth = 16u;
	Limits.iMaximumValues = 100'000u;
	DATA_JSON_VALUE Root;

	// 판단 1. Parse_Value도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(Utf8Json, Root, strOutError, Limits))
	{
		return false;
	}

	return Parse_Value(Root, OutDocument, strOutError);
}

// 기대 정본 SHA-256과 실제 런타임 페이로드를 확인한 뒤 검증한 발생별 조정 문서를 읽기 전용 객체로 반환한다.
bool_t CEffectOccurrenceTuningCodec::Parse_RuntimePayload(
	const DATA_JSON_VALUE& Value,
	const string_view strExpectedCanonicalSha256,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	shared_ptr<const EFFECT_OCCURRENCE_TUNING_DOCUMENT>& OutDocument,
	string& strOutError)
{
	if (!Is_LowerHexSha256(strExpectedCanonicalSha256) ||
		CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(CEffectRuntimeAuthorityCodec::Serialize_CanonicalJson(Value)) !=
			strExpectedCanonicalSha256)
	{
		strOutError = "Occurrence tuning canonical SHA-256 binding is invalid.";
		return false;
	}

	EFFECT_OCCURRENCE_TUNING_DOCUMENT Staged;

	if (!Parse_Value(Value, Staged, strOutError) || !Validate_AgainstProgram(Staged, Program, strOutError))
	{
		return false;
	}

	OutDocument = std::make_shared<const EFFECT_OCCURRENCE_TUNING_DOCUMENT>(std::move(Staged));

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
// Path 경로를 바이너리 스트림 Input으로 열어 읽는다.
bool_t CEffectOccurrenceTuningCodec::Load(
	const std::filesystem::path& Path, EFFECT_OCCURRENCE_TUNING_DOCUMENT& OutDocument, string& strOutError)
{
	error_code SizeError;
	const uintmax_t iFileBytes = std::filesystem::file_size(Path, SizeError);

	// 판단 1. 발생 설정 파일은 크기 한도를 먼저 확인하고 완전히 읽은 텍스트만 파싱한다. 읽기 도중의 오류를 정상 EOF로 취급하지 않는다.
	if (SizeError || iFileBytes > MAXIMUM_TUNING_BYTES)
	{
		strOutError = SizeError ? "Occurrence tuning document size could not be read."
								: "Occurrence tuning exceeds its byte limit.";
		return false;
	}

	ifstream Input(Path, std::ios::binary);

	if (!Input)
	{
		strOutError = "Occurrence tuning document could not be opened.";
		return false;
	}

	ostringstream Buffer;
	Buffer << Input.rdbuf();

	if (!Input.eof() && Input.fail())
	{
		strOutError = "Occurrence tuning document read failed.";
		return false;
	}

	return Parse(Buffer.str(), OutDocument, strOutError);
}

// 대표 호출 위치 · Parse_Value
// 해당 검증에서 처리를 중단할 때 strOutError에 “Occurrence tuning document identity is invalid.”를 기록하고 해당 요청을 종료한다.
bool_t CEffectOccurrenceTuningCodec::Validate(const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document, string& strOutError)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (Document.iFormatVersion != EFFECT_OCCURRENCE_TUNING_FORMAT_VERSION ||
		!Is_StableEffectAssetId(Document.strEffectAssetId) || Document.Entries.size() > 4096u)
	{
		strOutError = "Occurrence tuning document identity is invalid.";
		return false;
	}

	set<string, std::less<>> OccurrenceIds;
	string PreviousId;

	for (const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry : Document.Entries)
	{
		// 판단 2. OccurrenceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-1. 발생 ID·원본 행 해시가 맞고 PROJECT_TUNED 표식을 가진 보정만 받는다.
		// ID 중복·순서 역전이나 범위를 벗어난 위치·회전·배율이 있으면 보정 목록 전체의 검증을 실패시킨다.
		if (!Is_RuntimeOccurrenceId(Entry.strOccurrenceId) || !Is_LowerHexSha256(Entry.strSourceOccurrenceRowSha256) ||
			Entry.strProvenance != "PROJECT_TUNED" || !OccurrenceIds.emplace(Entry.strOccurrenceId).second ||
			(!PreviousId.empty() && PreviousId >= Entry.strOccurrenceId) ||
			!Is_FiniteBounded3(Entry.EffectiveLocalTransform.vPosition, -1000.f, 1000.f) ||
			!Is_FiniteBounded3(Entry.EffectiveLocalTransform.vRotationDegrees, -360.f, 360.f) ||
			!Is_FiniteBounded3(Entry.EffectiveLocalTransform.vScale, 0.001f, 100.f))
		{
			strOutError = "Occurrence tuning entry is invalid, duplicated, or not sorted.";
			return false;
		}

		PreviousId = Entry.strOccurrenceId;
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
// Validate에서 Document, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectOccurrenceTuningCodec::Validate_AgainstProgram(
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	string& strOutError)
{
	if (!Validate(Document, strOutError))
	{
		return false;
	}

	if (Document.strEffectAssetId != Program.strRuntimeCatalogAssetId)
	{
		strOutError = "Occurrence tuning effect/program identity mismatch.";
		return false;
	}

	map<string, const EFFECT_RUNTIME_PROGRAM_EMITTER*, std::less<>> Emitters;

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		// 판단 1. Emitters의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Emitters.emplace(Emitter.Row.strId, &Emitter).second)
		{
			strOutError = "Runtime program contains duplicate occurrence IDs.";
			return false;
		}
	}

	for (const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry : Document.Entries)
	{
		const auto Found = Emitters.find(Entry.strOccurrenceId);

		// 판단 2. Emitters의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Found == Emitters.end())
		{
			strOutError = "Occurrence tuning references an unknown runtime occurrence.";
			return false;
		}

		if (Found->second->Row.strRowSha256 != Entry.strSourceOccurrenceRowSha256)
		{
			strOutError = "Occurrence tuning source row SHA-256 is stale.";
			return false;
		}
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
// Validate에서 Document, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectOccurrenceTuningCodec::Validate_AgainstProjection(
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
	const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& Projection,
	string& strOutError)
{
	if (!Validate(Document, strOutError))
	{
		return false;
	}

	if (!Projection.Is_Valid() || Document.strEffectAssetId != Projection.Get_EffectAssetId() ||
		Projection.Get_Document().strEffectAssetId != Projection.Get_EffectAssetId())
	{
		strOutError = "Occurrence tuning visual projection identity mismatch.";
		return false;
	}

	map<string, VISUAL_TUNING_TARGET, std::less<>> Targets;

	if (!Collect_VisualTuningTargets(Projection, Targets, strOutError))
	{
		return false;
	}

	set<string, std::less<>> ElementIds;

	for (const EFFECT_ELEMENT_DESC& Element : Projection.Get_Document().Elements)
	{
		// 판단 1. ElementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!ElementIds.emplace(Element.strElementId).second)
		{
			strOutError = "Visual projection contains duplicate Element IDs.";
			return false;
		}
	}

	for (const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry : Document.Entries)
	{
		const auto Found = Targets.find(Entry.strOccurrenceId);

		// 판단 2. Targets의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Found == Targets.end())
		{
			strOutError = "Occurrence tuning references an unknown visual occurrence.";
			return false;
		}

		const VISUAL_TUNING_TARGET& Target = Found->second;

		if (!Target.bTuningEligibleTransform || Target.strTargetElementId.empty())
		{
			strOutError = "Visual occurrence is not admitted for Transform tuning.";
			return false;
		}

		if (Target.strRowSha256 != Entry.strSourceOccurrenceRowSha256)
		{
			strOutError = "Occurrence tuning source row SHA-256 is stale.";
			return false;
		}

		if (!ElementIds.contains(Target.strTargetElementId))
		{
			strOutError = "Visual occurrence target Element is missing from its projection.";
			return false;
		}
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
// 출력 문서에 schema, formatVersion, effectAssetId 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
string CEffectOccurrenceTuningCodec::Serialize(const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document)
{
	ostringstream Output;
	Output << "{\n"
		   << "  \"schema\": \"" << TUNING_SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << EFFECT_OCCURRENCE_TUNING_FORMAT_VERSION << ",\n"
		   << "  \"effectAssetId\": \"" << CDataJson::Escape(Document.strEffectAssetId) << "\",\n"
		   << "  \"entries\": [";

	for (size_t Index = 0u; Index < Document.Entries.size(); ++Index)
	{
		const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry = Document.Entries[Index];
		Output << (Index == 0u ? "\n" : ",\n") << "    {\n"
			   << "      \"occurrenceId\": \"" << CDataJson::Escape(Entry.strOccurrenceId) << "\",\n"
			   << "      \"sourceOccurrenceRowSha256\": \"" << Entry.strSourceOccurrenceRowSha256 << "\",\n"
			   << "      \"provenance\": \"PROJECT_TUNED\",\n"
			   << "      \"effectiveLocalTransform\": {\n"
			   << "        \"position\": ";
		Write_Float3(Output, Entry.EffectiveLocalTransform.vPosition);
		Output << ",\n        \"rotationDegrees\": ";
		Write_Float3(Output, Entry.EffectiveLocalTransform.vRotationDegrees);
		Output << ",\n        \"scale\": ";
		Write_Float3(Output, Entry.EffectiveLocalTransform.vScale);
		Output << "\n      }\n    }";
	}

	Output << (Document.Entries.empty() ? "]\n" : "\n  ]\n") << "}\n";

	return Output.str();
}

// Save_AtomicValidated에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CEffectOccurrenceTuningCodec::Save_AtomicIfUnchanged(
	const std::filesystem::path& Path,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	const string_view strExpectedCanonicalDocument,
	string& strOutError)
{
	return Save_AtomicValidated(
		Path,
		Document,
		strExpectedCanonicalDocument,
		[&Program](const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Candidate, string& Error)
		{
			return Validate_AgainstProgram(Candidate, Program, Error);
		},
		strOutError);
}

// Save_AtomicValidated에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CEffectOccurrenceTuningCodec::Save_AtomicIfUnchanged(
	const std::filesystem::path& Path,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
	const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& Projection,
	const string_view strExpectedCanonicalDocument,
	string& strOutError)
{
	return Save_AtomicValidated(
		Path,
		Document,
		strExpectedCanonicalDocument,
		[&Projection](const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Candidate, string& Error)
		{
			return Validate_AgainstProjection(Candidate, Projection, Error);
		},
		strOutError);
}

// StagedDocument의 내용을 InOutDocument로 이동해 보관한다.
bool_t CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument(
	EFFECT_DOCUMENT_DESC& InOutDocument,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning,
	string& strOutError)
{
	if (!Validate_AgainstProgram(Tuning, Program, strOutError) ||
		InOutDocument.strEffectAssetId != Program.strRuntimeCatalogAssetId)
	{
		if (strOutError.empty())
		{
			strOutError = "Projected occurrence tuning identity mismatch.";
		}

		return false;
	}

	EFFECT_DOCUMENT_DESC StagedDocument = InOutDocument;
	map<string, EFFECT_ELEMENT_DESC*, std::less<>> Elements;

	for (EFFECT_ELEMENT_DESC& Element : StagedDocument.Elements)
	{
		// 판단 1. Elements의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Elements.emplace(Element.strElementId, &Element).second)
		{
			strOutError = "Projected document contains duplicate Element IDs.";
			return false;
		}
	}

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		const auto Found = Elements.find(Emitter.strSourceElementId);

		// 판단 2. Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Found == Elements.end())
		{
			strOutError = "Projected document is missing a runtime occurrence Element.";
			return false;
		}

		EFFECT_TRANSFORM_DESC& Transform = Found->second->Detail.Transform;

		/* Build_Document projects the immutable cue-local transform into the
		   Element P/R/S.  DetailTransform is identity for the admitted format-13
		   Artist source and is not the reset baseline. */
		if (!Assign_ProgramFloat3(Emitter.CueLocalTransform.vPosition, Transform.vPosition) ||
			!Assign_ProgramFloat3(Emitter.CueLocalTransform.vRotationDegrees, Transform.vRotationDegrees) ||
			!Assign_ProgramFloat3(Emitter.CueLocalTransform.vScale, Transform.vScale))
		{
			strOutError = "Runtime occurrence source transform is non-finite.";
			return false;
		}
	}

	for (const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry : Tuning.Entries)
	{
		const auto Emitter = std::find_if(
			Program.Emitters.begin(),
			Program.Emitters.end(),
			[&Entry](const EFFECT_RUNTIME_PROGRAM_EMITTER& Candidate)
			{
				return Candidate.Row.strId == Entry.strOccurrenceId;
			});

		if (Emitter == Program.Emitters.end())
		{
			strOutError = "Occurrence tuning join changed after validation.";
			return false;
		}

		const auto Element = Elements.find(Emitter->strSourceElementId);

		if (Element == Elements.end())
		{
			strOutError = "Occurrence tuning projected Element join is missing.";
			return false;
		}

		Element->second->Detail.Transform.vPosition = Entry.EffectiveLocalTransform.vPosition;
		Element->second->Detail.Transform.vRotationDegrees = Entry.EffectiveLocalTransform.vRotationDegrees;
		Element->second->Detail.Transform.vScale = Entry.EffectiveLocalTransform.vScale;
	}

	InOutDocument = std::move(StagedDocument);
	strOutError.clear();

	return true;
}

// CEffectDocumentCodec::Validate(StagedDocument, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. StagedDocument의 내용을 InOutDocument로 이동해 보관한다.
bool_t CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument(
	EFFECT_DOCUMENT_DESC& InOutDocument,
	const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& SourceProjection,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning,
	string& strOutError)
{
	// 판단 1. Collect_VisualTuningTargets도 SourceProjection를 사용하므로 먼저 Validate_AgainstProjection의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (InOutDocument.strEffectAssetId != SourceProjection.Get_EffectAssetId() ||
		!Validate_AgainstProjection(Tuning, SourceProjection, strOutError))
	{
		if (strOutError.empty())
		{
			strOutError = "Projected occurrence tuning identity mismatch.";
		}

		return false;
	}

	EFFECT_DOCUMENT_DESC StagedDocument = SourceProjection.Get_Document();
	map<string, VISUAL_TUNING_TARGET, std::less<>> Targets;

	if (!Collect_VisualTuningTargets(SourceProjection, Targets, strOutError))
	{
		return false;
	}

	map<string, EFFECT_ELEMENT_DESC*, std::less<>> Elements;

	for (EFFECT_ELEMENT_DESC& Element : StagedDocument.Elements)
	{
		// 판단 2. Elements의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Elements.emplace(Element.strElementId, &Element).second)
		{
			strOutError = "Visual projection contains duplicate Element IDs.";
			return false;
		}
	}

	for (const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry : Tuning.Entries)
	{
		const auto Target = Targets.find(Entry.strOccurrenceId);

		// 판단 3. Targets의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Target == Targets.end() || !Target->second.bTuningEligibleTransform)
		{
			strOutError = "Occurrence tuning visual join changed after validation.";
			return false;
		}

		const auto Element = Elements.find(Target->second.strTargetElementId);

		// 판단 4. Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Element == Elements.end())
		{
			strOutError = "Occurrence tuning projected Element join is missing.";
			return false;
		}

		Element->second->Detail.Transform.vPosition = Entry.EffectiveLocalTransform.vPosition;
		Element->second->Detail.Transform.vRotationDegrees = Entry.EffectiveLocalTransform.vRotationDegrees;
		Element->second->Detail.Transform.vScale = Entry.EffectiveLocalTransform.vScale;
	}

	if (!CEffectDocumentCodec::Validate(StagedDocument, strOutError))
	{
		return false;
	}

	InOutDocument = std::move(StagedDocument);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
// 정렬된 발생 조정 항목을 lower_bound로 찾아 occurrence ID가 정확히 일치하는 항목만 돌려준다.
const Client::EFFECT_OCCURRENCE_TUNING_ENTRY* CEffectOccurrenceTuningCodec::Find_Entry(
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document, const string_view strOccurrenceId)
{
	const auto Found = std::lower_bound(
		Document.Entries.begin(),
		Document.Entries.end(),
		strOccurrenceId,
		[](const EFFECT_OCCURRENCE_TUNING_ENTRY& Entry, const string_view Id)
		{
			return Entry.strOccurrenceId < Id;
		});

	return Found != Document.Entries.end() && Found->strOccurrenceId == strOccurrenceId ? &*Found : nullptr;
}

// 대표 호출 위치 · Parse_SourceOverlayValue
// 반환할 Document의 iFormatVersion에 EFFECT_AUTHORING_FORMAT_VERSION를 기록한다. iLoadedFormatVersion에는 EFFECT_AUTHORING_FORMAT_VERSION를 대응시킨다.
EFFECT_DOCUMENT_DESC CEffectSourceAuthoringOverlayCodec::Create_EmptySupplementalDocument(
	const string_view strEffectAssetId)
{
	EFFECT_DOCUMENT_DESC Document;
	Document.iFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	Document.iLoadedFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	Document.bSourceContract = false;
	Document.strEffectAssetId = strEffectAssetId;
	Document.strDisplayName = "Artist F Authored Decals";

	return Document;
}

// 호출 위치 · CEffectSourceAuthoringOverlayCodec::Load
// Utf8Json를 JSON 값 Root으로 해석한다. 해석 오류는 strOutError에 전달한다.
bool_t CEffectSourceAuthoringOverlayCodec::Parse(
	const string_view Utf8Json, EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutDocument, string& strOutError)
{
	if (Utf8Json.size() > MAXIMUM_TUNING_BYTES)
	{
		strOutError = "Source authoring overlay exceeds its byte limit.";
		return false;
	}

	if (Utf8Json.size() >= 3u && static_cast<unsigned char>(Utf8Json[0]) == 0xefu &&
		static_cast<unsigned char>(Utf8Json[1]) == 0xbbu && static_cast<unsigned char>(Utf8Json[2]) == 0xbfu)
	{
		strOutError = "Source authoring overlay UTF-8 BOM is forbidden.";
		return false;
	}

	if (Utf8Json.find('\r') != string_view::npos)
	{
		strOutError = "Source authoring overlay must use LF-only newlines.";
		return false;
	}

	DATA_JSON_PARSE_LIMITS Limits;
	Limits.iMaximumBytes = MAXIMUM_TUNING_BYTES;
	Limits.iMaximumDepth = 16u;
	Limits.iMaximumValues = 100'000u;
	DATA_JSON_VALUE Root;

	// 판단 1. Parse_SourceOverlayValue도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(Utf8Json, Root, strOutError, Limits))
	{
		return false;
	}

	return Parse_SourceOverlayValue(Root, OutDocument, strOutError);
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
// Path 경로를 바이너리 스트림 Input으로 열어 읽는다.
bool_t CEffectSourceAuthoringOverlayCodec::Load(
	const std::filesystem::path& Path, EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutDocument, string& strOutError)
{
	error_code SizeError;
	const uintmax_t iFileBytes = std::filesystem::file_size(Path, SizeError);

	if (SizeError || iFileBytes > MAXIMUM_TUNING_BYTES)
	{
		strOutError = SizeError ? "Source authoring overlay size could not be read."
								: "Source authoring overlay exceeds its byte limit.";
		return false;
	}

	ifstream Input(Path, std::ios::binary);

	if (!Input)
	{
		strOutError = "Source authoring overlay could not be opened.";
		return false;
	}

	ostringstream Buffer;
	Buffer << Input.rdbuf();

	// 판단 1. 보조 설정 파일을 읽다 실패한 경우와 마지막 바이트까지 읽고 EOF에 닿은 경우를 나눈다. 전자의 일부 텍스트는 파서에 전달하지 않는다.
	if (!Input.eof() && Input.fail())
	{
		strOutError = "Source authoring overlay read failed.";
		return false;
	}

	return Parse(Buffer.str(), OutDocument, strOutError);
}

// 호출 위치 · CEffectSourceAuthoringOverlayCodec::Validate
// CEffectDocumentCodec::Validate_Drawable(EmptyTarget, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. 입력 strOutError와 EmptyTarget를 CEffectDocumentCodec::Validate_Drawable에 전달한다.
bool_t CEffectSourceAuthoringOverlayCodec::Validate_SupplementalDocument(
	const EFFECT_DOCUMENT_DESC& Document, const string_view strExpectedEffectAssetId, string& strOutError)
{
	// 판단 1. 도화가의 보조 데칼 문서는 직접 저작한 문서 형식과 지정한 이펙트 ID를 전제로 한다. 원본 계약 문서나 다른 이펙트를 같은 보정 대상으로 처리하지 않는다.
	// 판단 1-1. 보충 데칼 문서는 지정 버전·자산 ID와 기대한 기본 입자 설정을 가진 독립 문서다.
	// 다른 모델 큐나 예상 밖의 요소가 섞였으면 해당 문서로 취급하지 않는다.
	if (Document.iFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION ||
		Document.iLoadedFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION || Document.bSourceContract ||
		Document.strEffectAssetId != strExpectedEffectAssetId ||
		Document.strDisplayName != "Artist F Authored Decals" ||
		Document.ParticleSystem.fUniformScaleMultiplier != 1.f || Document.ParticleSystem.fYawOffsetDegrees != 0.f ||
		Document.ParticleSystem.fDirectionYawDegrees != 0.f || Document.ParticleSystem.fInitialSpeedMultiplier != 1.f ||
		!Document.ModelCues.empty() || Document.Elements.size() > 64u)
	{
		strOutError = "Artist F supplemental Decal document shell is invalid.";
		return false;
	}

	string PreviousId;

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Element.eKind != EFFECT_ELEMENT_KIND::DECAL || Element.Renderer.eType != EFFECT_RENDERER_TYPE::END ||
			Element.Renderer.eSourceSpace != EFFECT_SOURCE_SPACE::END ||
			(!PreviousId.empty() && PreviousId >= Element.strElementId))
		{
			strOutError = "Artist F supplemental Elements must be sorted generic local Decals.";
			return false;
		}

		PreviousId = Element.strElementId;

		EFFECT_DOCUMENT_DESC OriginalProbe = Document;
		OriginalProbe.Elements.assign(1u, Element);
		EFFECT_DOCUMENT_DESC ClearedProbe = OriginalProbe;
		EFFECT_ELEMENT_DESC& Cleared = ClearedProbe.Elements.front();
		Cleared.strSourceNode.clear();
		Cleared.Renderer = {};
		Cleared.Material.strSourceMaterialPath.clear();
		Cleared.Material.SourceMaterial = {};
		Cleared.ActionCueAttachment = {};
		Cleared.TransformInheritance = {};
		Cleared.SourceRecipe = {};
		Cleared.SourcePresentation = {};
		Cleared.Detail.Mesh.vSourceTypeDataRotationDegrees = {};

		if (CEffectDocumentCodec::Serialize(OriginalProbe) != CEffectDocumentCodec::Serialize(ClearedProbe))
		{
			strOutError = "Artist F supplemental Decal carries source or native provenance.";
			return false;
		}
	}

	EFFECT_DOCUMENT_DESC EmptyTarget = Document;
	EmptyTarget.Elements.clear();

	if (!CEffectDocumentCodec::Validate_Drawable(EmptyTarget, strOutError))
	{
		return false;
	}

	if (Document.Elements.empty())
	{
		strOutError.clear();
		return true;
	}

	EFFECT_DOCUMENT_DESC RoundTrip;

	if (!CEffectDocumentCodec::Merge_GenericAuthoredElements(EmptyTarget, Document.Elements, RoundTrip, strOutError) ||
		CEffectDocumentCodec::Serialize(RoundTrip) != CEffectDocumentCodec::Serialize(Document))
	{
		if (strOutError.empty())
		{
			strOutError = "Artist F supplemental Decal document changed during validation.";
		}

		return false;
	}

	strOutError.clear();

	return true;
}

// 호출 위치 · Parse_SourceOverlayValue
// 입력 strOutError와 Document.SupplementalDocument, Document.strEffectAssetId를 Validate_SupplementalDocument에 전달한다.
bool_t CEffectSourceAuthoringOverlayCodec::Validate(
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, string& strOutError)
{
	strOutError.clear();

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (Document.iFormatVersion != EFFECT_SOURCE_AUTHORING_OVERLAY_FORMAT_VERSION ||
		!Is_StableEffectAssetId(Document.strEffectAssetId) || !Is_LowerHexSha256(Document.strSourceProgramSha256) ||
		Document.Entries.size() > 4096u ||
		!Validate_SupplementalDocument(Document.SupplementalDocument, Document.strEffectAssetId, strOutError))
	{
		if (strOutError.empty())
		{
			strOutError = "Source authoring overlay identity is invalid.";
		}

		return false;
	}

	set<string, std::less<>> OccurrenceIds;
	string PreviousId;

	for (const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY& Entry : Document.Entries)
	{
		// 판단 2. OccurrenceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-1. 저작 오버레이는 원본 발생·요소를 식별하며 정렬된 ID마다 한 번만 보정한다.
		// 출처 또는 변환 범위가 잘못되면 원본에 병합할 수 없다.
		if (!Is_RuntimeOccurrenceId(Entry.strOccurrenceId) || !Is_LowerHexSha256(Entry.strSourceOccurrenceRowSha256) ||
			!Is_RuntimeOccurrenceId(Entry.strSourceElementId) || Entry.strProvenance != "PROJECT_TUNED" ||
			!OccurrenceIds.emplace(Entry.strOccurrenceId).second ||
			(!PreviousId.empty() && PreviousId >= Entry.strOccurrenceId) ||
			!Is_FiniteBounded3(Entry.EffectiveLocalTransform.vPosition, -1000.f, 1000.f) ||
			!Is_FiniteBounded3(Entry.EffectiveLocalTransform.vRotationDegrees, -360.f, 360.f) ||
			!Is_FiniteBounded3(Entry.EffectiveLocalTransform.vScale, 0.001f, 100.f))
		{
			strOutError = "Source authoring overlay entry is invalid, duplicated, or not sorted.";
			return false;
		}

		PreviousId = Entry.strOccurrenceId;
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
// Validate에서 Document, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectSourceAuthoringOverlayCodec::Validate_AgainstProgram(
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	string& strOutError)
{
	if (!Validate(Document, strOutError))
	{
		return false;
	}

	if (Document.strEffectAssetId != Program.strRuntimeCatalogAssetId)
	{
		strOutError = "Source authoring overlay effect/Program identity mismatch.";
		return false;
	}

	if (Document.strSourceProgramSha256 != Program.Identity.strProgramSha256)
	{
		strOutError = "Source authoring overlay Program SHA-256 is stale.";
		return false;
	}

	map<string, const EFFECT_RUNTIME_PROGRAM_EMITTER*, std::less<>> Emitters;

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		// 판단 1. Emitters의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Emitters.emplace(Emitter.Row.strId, &Emitter).second)
		{
			strOutError = "Runtime Program contains duplicate occurrence IDs.";
			return false;
		}
	}

	for (const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY& Entry : Document.Entries)
	{
		const auto Found = Emitters.find(Entry.strOccurrenceId);

		// 판단 2. Emitters의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Found == Emitters.end())
		{
			strOutError = "Source authoring overlay references an unknown occurrence.";
			return false;
		}

		if (Found->second->Row.strRowSha256 != Entry.strSourceOccurrenceRowSha256)
		{
			strOutError = "Source authoring overlay row SHA-256 is stale.";
			return false;
		}

		if (Found->second->strSourceElementId != Entry.strSourceElementId)
		{
			strOutError = "Source authoring overlay Element identity is stale.";
			return false;
		}

		if (Entry.bVisible && !Found->second->bVisible)
		{
			strOutError = "Source authoring overlay cannot enable a deferred Light/Post row.";
			return false;
		}
	}

	set<string, std::less<>> SourceElementIds;

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		SourceElementIds.emplace(Emitter.strSourceElementId);
	}

	for (const EFFECT_ELEMENT_DESC& Element : Document.SupplementalDocument.Elements)
	{
		if (SourceElementIds.contains(Element.strElementId))
		{
			strOutError = "Artist F supplemental Decal collides with a source Element ID.";
			return false;
		}
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence
// 출력 문서에 schema, formatVersion, effectAssetId 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
string CEffectSourceAuthoringOverlayCodec::Serialize(const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document)
{
	ostringstream Output;
	Output << "{\n"
		   << "  \"schema\": \"" << SOURCE_OVERLAY_SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << EFFECT_SOURCE_AUTHORING_OVERLAY_FORMAT_VERSION << ",\n"
		   << "  \"effectAssetId\": \"" << CDataJson::Escape(Document.strEffectAssetId) << "\",\n"
		   << "  \"sourceProgramSha256\": \"" << Document.strSourceProgramSha256 << "\",\n"
		   << "  \"entries\": [";

	for (size_t Index = 0u; Index < Document.Entries.size(); ++Index)
	{
		const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY& Entry = Document.Entries[Index];
		Output << (Index == 0u ? "\n" : ",\n") << "    {\n"
			   << "      \"occurrenceId\": \"" << CDataJson::Escape(Entry.strOccurrenceId) << "\",\n"
			   << "      \"sourceOccurrenceRowSha256\": \"" << Entry.strSourceOccurrenceRowSha256 << "\",\n"
			   << "      \"sourceElementId\": \"" << CDataJson::Escape(Entry.strSourceElementId) << "\",\n"
			   << "      \"provenance\": \"PROJECT_TUNED\",\n"
			   << "      \"visible\": " << (Entry.bVisible ? "true" : "false") << ",\n"
			   << "      \"effectiveLocalTransform\": {\n"
			   << "        \"position\": ";
		Write_Float3(Output, Entry.EffectiveLocalTransform.vPosition);
		Output << ",\n        \"rotationDegrees\": ";
		Write_Float3(Output, Entry.EffectiveLocalTransform.vRotationDegrees);
		Output << ",\n        \"scale\": ";
		Write_Float3(Output, Entry.EffectiveLocalTransform.vScale);
		Output << "\n      }\n    }";
	}

	Output << (Document.Entries.empty() ? "],\n" : "\n  ],\n") << "  \"supplementalDocument\":\n";
	Write_IndentedJson(Output, CEffectDocumentCodec::Serialize(Document.SupplementalDocument), 2u);
	Output << "}\n";

	return Output.str();
}

// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SaveRuntimeOccurrenceTuning
// Validate_AgainstProgram에서 Document, Program, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectSourceAuthoringOverlayCodec::Save_AtomicIfUnchanged(
	const std::filesystem::path& Path,
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	const string_view strExpectedCanonicalDocument,
	string& strOutError)
{
	// 판단 1. Serialize도 Document를 사용하므로 먼저 Validate_AgainstProgram의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_AgainstProgram(Document, Program, strOutError))
	{
		return false;
	}

	error_code Error;
	std::filesystem::create_directories(Path.parent_path(), Error);

	if (Error)
	{
		strOutError = "Source authoring overlay directory creation failed.";
		return false;
	}

	const std::filesystem::path Temporary = Make_TransactionPath(Path, L"source-overlay-tmp");
	const std::filesystem::path Backup = Make_TransactionPath(Path, L"source-overlay-bak");
	const string Json = Serialize(Document);
	{
		ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
		Output.write(Json.data(), static_cast<std::streamsize>(Json.size()));
		Output.flush();

		if (!Output)
		{
			strOutError = "Source authoring overlay temporary write failed.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}
	EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT RoundTrip;

	if (!Load(Temporary, RoundTrip, strOutError) || !Validate_AgainstProgram(RoundTrip, Program, strOutError) ||
		Serialize(RoundTrip) != Json)
	{
		if (strOutError.empty())
		{
			strOutError = "Source authoring overlay round-trip changed data.";
		}

		std::filesystem::remove(Temporary, Error);
		return false;
	}

	Error.clear();

	const bool_t bDestinationExists = std::filesystem::exists(Path, Error);

	if (Error)
	{
		strOutError = "Source authoring overlay destination check failed.";
		std::filesystem::remove(Temporary, Error);
		return false;
	}

	if (strExpectedCanonicalDocument.empty())
	{
		if (bDestinationExists)
		{
			strOutError = "Source authoring overlay appeared on disk; reload before saving.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}
	else
	{
		EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT Current;
		string CurrentError;

		if (!bDestinationExists || !Load(Path, Current, CurrentError) ||
			Serialize(Current) != strExpectedCanonicalDocument)
		{
			strOutError = "Source authoring overlay changed on disk; reload before saving.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}

	if (bDestinationExists)
	{
		Error.clear();
		std::filesystem::rename(Path, Backup, Error);

		if (Error)
		{
			strOutError = "Source authoring overlay backup failed.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}

	Error.clear();
	std::filesystem::rename(Temporary, Path, Error);

	if (Error)
	{
		error_code RestoreError;

		if (bDestinationExists)
		{
			std::filesystem::rename(Backup, Path, RestoreError);
		}

		std::filesystem::remove(Temporary, RestoreError);
		strOutError = RestoreError ? "Source authoring overlay promote and rollback failed."
								   : "Source authoring overlay promote failed.";
		return false;
	}

	std::filesystem::remove(Backup, Error);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
// Validate_AgainstProgram에서 Overlay, Program, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectSourceAuthoringOverlayCodec::Apply_ToProjectedDocument(
	EFFECT_DOCUMENT_DESC& InOutDocument,
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Overlay,
	string& strOutError)
{
	// 판단 1. TransformTuning.Entries.reserve도 Overlay를 사용하므로 먼저 Validate_AgainstProgram의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Validate_AgainstProgram(Overlay, Program, strOutError))
	{
		return false;
	}

	EFFECT_OCCURRENCE_TUNING_DOCUMENT TransformTuning;
	TransformTuning.strEffectAssetId = Overlay.strEffectAssetId;
	TransformTuning.Entries.reserve(Overlay.Entries.size());

	// 판단 2. TransformTuning.Entries에 넣을 값은 Overlay.Entries의 각 항목에서 가져온다.
	for (const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY& Entry : Overlay.Entries)
	{
		EFFECT_OCCURRENCE_TUNING_ENTRY TransformEntry;
		TransformEntry.strOccurrenceId = Entry.strOccurrenceId;
		TransformEntry.strSourceOccurrenceRowSha256 = Entry.strSourceOccurrenceRowSha256;
		TransformEntry.strProvenance = Entry.strProvenance;
		TransformEntry.EffectiveLocalTransform = Entry.EffectiveLocalTransform;
		TransformTuning.Entries.push_back(std::move(TransformEntry));
	}

	EFFECT_DOCUMENT_DESC StagedDocument = InOutDocument;
	set<string, std::less<>> SourceElementIds;

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		SourceElementIds.emplace(Emitter.strSourceElementId);
	}

	std::erase_if(
		StagedDocument.Elements,
		[&SourceElementIds](const EFFECT_ELEMENT_DESC& Element)
		{
			return !SourceElementIds.contains(Element.strElementId);
		});

	if (!CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument(StagedDocument, Program, TransformTuning, strOutError))
	{
		return false;
	}

	map<string, EFFECT_ELEMENT_DESC*, std::less<>> Elements;

	for (EFFECT_ELEMENT_DESC& Element : StagedDocument.Elements)
	{
		Elements.emplace(Element.strElementId, &Element);
	}

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		const auto Element = Elements.find(Emitter.strSourceElementId);

		// 판단 3. Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Element == Elements.end())
		{
			strOutError = "Source authoring overlay projected source Element is missing.";
			return false;
		}

		Element->second->bVisible = Emitter.bVisible;
	}

	for (const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY& Entry : Overlay.Entries)
	{
		const auto Element = Elements.find(Entry.strSourceElementId);

		if (Element == Elements.end())
		{
			strOutError = "Source authoring overlay visibility join changed after validation.";
			return false;
		}

		Element->second->bVisible = Entry.bVisible;
	}

	StagedDocument.Elements.insert(
		StagedDocument.Elements.end(),
		Overlay.SupplementalDocument.Elements.begin(),
		Overlay.SupplementalDocument.Elements.end());
	InOutDocument = std::move(StagedDocument);
	strOutError.clear();

	return true;
}

// Validate_AgainstProgram(Staged, Program, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. Staged의 내용을 OutOverlay로 이동해 보관한다. 입력 LegacyTuning와 Program, strOutError를 CEffectOccurrenceTuningCodec::Validate_AgainstProgram에 전달한다.
bool_t CEffectSourceAuthoringOverlayCodec::Migrate_FromOccurrenceTuning(
	const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& LegacyTuning,
	EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutOverlay,
	string& strOutError)
{
	// 판단 1. Create_EmptySupplementalDocument도 LegacyTuning를 사용하므로 먼저 Validate_AgainstProgram의 결과를 확인한다.
	// 이 경우에는 false를 반환한다.
	if (!CEffectOccurrenceTuningCodec::Validate_AgainstProgram(LegacyTuning, Program, strOutError) ||
		!Is_LowerHexSha256(Program.Identity.strProgramSha256))
	{
		if (strOutError.empty())
		{
			strOutError = "Legacy tuning Program identity is invalid.";
		}

		return false;
	}

	map<string, const EFFECT_RUNTIME_PROGRAM_EMITTER*, std::less<>> Emitters;

	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program.Emitters)
	{
		// 판단 2. Emitters의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Emitters.emplace(Emitter.Row.strId, &Emitter).second)
		{
			strOutError = "Runtime Program contains duplicate migration occurrences.";
			return false;
		}
	}

	EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT Staged;
	Staged.strEffectAssetId = LegacyTuning.strEffectAssetId;
	Staged.strSourceProgramSha256 = Program.Identity.strProgramSha256;
	Staged.SupplementalDocument = Create_EmptySupplementalDocument(LegacyTuning.strEffectAssetId);
	Staged.Entries.reserve(LegacyTuning.Entries.size());

	// 판단 3. Staged.Entries에 넣을 값은 LegacyTuning.Entries의 각 항목에서 가져온다.
	for (const EFFECT_OCCURRENCE_TUNING_ENTRY& Legacy : LegacyTuning.Entries)
	{
		const auto Found = Emitters.find(Legacy.strOccurrenceId);

		// 판단 3-1. Emitters의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Found == Emitters.end())
		{
			strOutError = "Legacy tuning migration join changed after validation.";
			return false;
		}

		EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY Entry;
		Entry.strOccurrenceId = Legacy.strOccurrenceId;
		Entry.strSourceOccurrenceRowSha256 = Legacy.strSourceOccurrenceRowSha256;
		Entry.strSourceElementId = Found->second->strSourceElementId;
		Entry.strProvenance = Legacy.strProvenance;
		Entry.bVisible = Found->second->bVisible;
		Entry.EffectiveLocalTransform = Legacy.EffectiveLocalTransform;
		Staged.Entries.push_back(std::move(Entry));
	}

	if (!Validate_AgainstProgram(Staged, Program, strOutError))
	{
		return false;
	}

	OutOverlay = std::move(Staged);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence
// 읽기 전용 문서에서도 정렬된 발생 ID를 조회해 정확히 일치하는 조정 항목만 반환한다.
const Client::EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY* CEffectSourceAuthoringOverlayCodec::Find_Entry(
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, const string_view strOccurrenceId)
{
	const auto Found = std::lower_bound(
		Document.Entries.begin(),
		Document.Entries.end(),
		strOccurrenceId,
		[](const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY& Entry, const string_view Id)
		{
			return Entry.strOccurrenceId < Id;
		});

	return Found != Document.Entries.end() && Found->strOccurrenceId == strOccurrenceId ? &*Found : nullptr;
}

// 정렬된 보조 데칼 목록에서 요소 ID를 lower_bound로 찾는다. 찾은 ID까지 일치할 때만 해당 항목의 주소를 반환한다.
const Client::EFFECT_ELEMENT_DESC* CEffectSourceAuthoringOverlayCodec::Find_SupplementalDecal(
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, const string_view strElementId)
{
	const auto Found = std::lower_bound(
		Document.SupplementalDocument.Elements.begin(),
		Document.SupplementalDocument.Elements.end(),
		strElementId,
		[](const EFFECT_ELEMENT_DESC& Element, const string_view Id)
		{
			return Element.strElementId < Id;
		});

	return Found != Document.SupplementalDocument.Elements.end() && Found->strElementId == strElementId ? &*Found
																										: nullptr;
}
NS_END
