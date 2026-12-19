#include "DataJson.h"
#include "../Build/Tool_Defines.h"

#ifdef _DEBUG
#include <crtdbg.h>

#endif

using Client::CDataJson;
using Client::DATA_JSON_TYPE;
using Client::DATA_JSON_VALUE;

NS_BEGIN(ValueContractsDetail)
static unsigned g_Checks = 0;

// 호출 위치 · Parse, Check_ValueContracts. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(const bool result, const char* message)
{
	++g_Checks;

	if (!result)
	{
		throw runtime_error(message);
	}
}

// 호출 위치 · Check_ValueContracts, Check_StrongCopyAlias.
static bool Equal(const DATA_JSON_VALUE& left, const DATA_JSON_VALUE& right)
{
	// 판단 1. JSON 종류가 다르면 같은 비교 함수를 적용할 수 없으므로 곧바로 다른 값으로 판정한다.
	if (left.Get_Type() != right.Get_Type())
	{
		return false;
	}

	// 판단 2. 종류가 같아야 해당 값의 계약으로 비교한다. 숫자는 비트 표현과 토큰 종류를, 배열과 객체는 보관한 내용까지 대조한다.
	switch (left.Get_Type())
	{
	case DATA_JSON_TYPE::BOOLEAN:
		return left.Get_Boolean() == right.Get_Boolean();
	case DATA_JSON_TYPE::NUMBER:
		return std::bit_cast<uint64_t>(left.Get_Number()) == std::bit_cast<uint64_t>(right.Get_Number()) &&
			   left.Was_FloatingPointToken() == right.Was_FloatingPointToken();
	case DATA_JSON_TYPE::STRING:
		return left.Get_String() == right.Get_String();
	case DATA_JSON_TYPE::ARRAY:
	{
		const auto& a = left.Get_Array();
		const auto& b = right.Get_Array();

		// 판단 2-1. 배열 길이가 다르면 값이 같은 순서로 대응할 수 없으므로 원소 비교에 들어가지 않는다.
		if (a.size() != b.size())
		{
			return false;
		}

		// 판단 2-2. 배열 순서도 값의 일부다. 같은 인덱스끼리 중첩된 JSON 값까지 비교한다.
		for (size_t index = 0; index < a.size(); ++index)
		{
			// 판단 2-2-1. 한 자리에서 다르면 전체 배열도 다르므로 남은 원소를 검사하지 않는다.
			if (!Equal(a[index], b[index]))
			{
				return false;
			}
		}

		return true;
	}
	case DATA_JSON_TYPE::OBJECT:
	{
		const auto& a = left.Get_Object();
		const auto& b = right.Get_Object();

		// 판단 2-3. 객체는 키 수가 같아도 원래 넣은 순서가 다를 수 있다. 복사본의 삽입 순서까지 같아야 항목을 비교한다.
		if (a.size() != b.size() || left.Get_ObjectInsertionOrder() != right.Get_ObjectInsertionOrder())
		{
			return false;
		}

		auto other = b.begin();

		// 판단 2-4. 삽입 순서를 확인한 뒤에는 두 객체의 정렬된 키와 저장 값을 나란히 검사한다.
		for (const auto& [key, value] : a)
		{
			// 판단 2-4-1. 키가 다르거나 해당 키의 중첩 값이 다르면 같은 객체로 인정하지 않는다.
			if (key != other->first || !Equal(value, other->second))
			{
				return false;
			}

			++other;
		}

		return true;
	}
	default:
		return true;
	}
}

// 호출 위치 · Check_ValueContracts, Check_StrongCopyAlias. 검사 조건 중 CDataJson::Parse(text, value, error)가 참인지 확인해 이 경로의 회귀를 검출한다.
static DATA_JSON_VALUE Parse(const char* text)
{
	DATA_JSON_VALUE value;
	string error;

	Require(CDataJson::Parse(text, value, error), "fixture parse");

	return value;
}

// 호출 위치 · main. 검사 조건 중 ordered.Find("missing") == nullptr가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Check_ValueContracts()
{
	DATA_JSON_VALUE::OBJECT fields;
	fields.emplace("z", DATA_JSON_VALUE::Boolean(true));
	fields.emplace("a", DATA_JSON_VALUE::Number(-0.0, true));

	auto sorted = DATA_JSON_VALUE::Object(fields);

	Require(sorted.Get_ObjectInsertionOrder() == vector<string>({"a", "z"}), "factory fallback order");

	auto ordered = DATA_JSON_VALUE::Object(fields, {"z", "a"});

	Require(ordered.Get_ObjectInsertionOrder() == vector<string>({"z", "a"}), "factory explicit order");

	auto repaired = DATA_JSON_VALUE::Object(fields, {"z"});

	Require(Equal(repaired, sorted), "factory count mismatch order repair");
	Require(ordered.Find("missing") == nullptr, "missing object member");
	Require(ordered.Find("z")->Get_Boolean(), "factory object child");

	DATA_JSON_VALUE::ARRAY elements;
	elements.push_back(DATA_JSON_VALUE::Number(1));
	elements.push_back(DATA_JSON_VALUE::String(string("x\0y", 3)));

	const DATA_JSON_VALUE values[] = {
		DATA_JSON_VALUE::Null(),
		DATA_JSON_VALUE::Boolean(true),
		DATA_JSON_VALUE::Number(-0.0, true),
		DATA_JSON_VALUE::String(string("x\0y", 3)),
		DATA_JSON_VALUE::Array(std::move(elements)),
		ordered};

	// 판단 1. 각 JSON 형식에 다른 형식의 getter도 호출해 기본 반환값을 확인한다. 유효한 값만 읽은 검증으로 잘못된 형식 접근의 계약을 놓치지 않는다.
	for (const auto& value : values)
	{
		if (!value.Is_String())
		{
			Require(value.Get_String().empty(), "wrong string getter");
		}

		if (!value.Is_Array())
		{
			Require(value.Get_Array().empty(), "wrong array getter");
		}

		if (!value.Is_Object())
		{
			Require(value.Get_Object().empty(), "wrong object getter");
			Require(value.Get_ObjectInsertionOrder().empty(), "wrong order getter");
			Require(value.Find("z") == nullptr, "wrong type Find");
		}

		for (const auto& previous : values)
		{
			auto assigned = previous;
			assigned = value;
			Require(Equal(assigned, value), "copy assignment type transition");
			assigned = assigned;
			Require(Equal(assigned, value), "self copy");

			auto input = value;
			assigned = std::move(input);
			Require(Equal(assigned, value), "move assignment type transition");
			input = DATA_JSON_VALUE::Boolean(false);
			Require(input.Is_Boolean() && !input.Get_Boolean(), "moved source reuse");
		}

		auto selfMoved = value;
		selfMoved = std::move(selfMoved);
		// Self-move need not preserve content; the value must remain reusable.
		(void)selfMoved.Get_String();
		(void)selfMoved.Get_Array();
		(void)selfMoved.Get_Object();
		(void)selfMoved.Get_ObjectInsertionOrder();
		(void)selfMoved.Find("missing");
		selfMoved = value;
		Require(Equal(selfMoved, value), "self moved value reuse");
	}

	auto source = Parse(R"({"b":{"inner":[1,2,{"text":"long-owned-string-0123456789"}]},"a":true})");
	auto snapshot = source;
	auto destination = std::move(source);

	Require(Equal(destination, snapshot), "object move destination");
	Require(source.Is_Object(), "moved object type retained");
	Require(source.Get_Object().empty(), "moved object map empty");
	Require(source.Get_ObjectInsertionOrder().empty(), "moved object order empty");
	Require(source.Find("b") == nullptr, "moved object Find");

	auto emptyCopy = source;

	Require(emptyCopy.Is_Object() && emptyCopy.Get_Object().empty(), "moved object copy");

	auto assignedEmpty = DATA_JSON_VALUE::String("replace");
	assignedEmpty = source;
	Require(assignedEmpty.Is_Object() && assignedEmpty.Get_Object().empty(), "moved object assignment");
	source = snapshot;
	Require(Equal(source, snapshot), "moved object deep copy reuse");
	Require(source.Find("b") != snapshot.Find("b"), "deep copy node independence");
	Require(
		&source.Find("b")->Get_Object() != &snapshot.Find("b")->Get_Object(),
		"deep copy nested object independence");
	snapshot = DATA_JSON_VALUE::Null();
	Require(source.Find("b")->Find("inner")->Get_Array().size() == 3, "copy survives original replacement");
}

// 호출 위치 · main. 검사 조건 중 Equal(value, expected)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Check_StrongCopyAlias()
{
	auto value = Parse(R"({"nested":{"x":[1,{"y":"owned-text"}]},"other":false})");
	auto expected = *value.Find("nested");
	value = *value.Find("nested");
	Require(Equal(value, expected), "copy assignment from owned descendant");
}

#ifdef _DEBUG
long g_AllocationsUntilFailure = -1;
bool g_DeniedAllocation = false;

// CRT 할당 훅에서 지정한 순번의 할당을 거부해 복사 실패 경로를 재현한다.
int AllocationFailureHook(int kind, void*, size_t, int blockType, long, const unsigned char*, int)
{
	// 판단 1. 강제 실패가 켜진 동안 사용자가 요청한 할당만 센다. CRT 내부 관리용 할당을 포함하면 복사 연산의 실패 순번을 재현할 수 없다.
	if (kind == _HOOK_ALLOC && blockType != _CRT_BLOCK && g_AllocationsUntilFailure >= 0)
	{
		// 판단 1-1. 지정한 할당 순번에 도달하면 거부 사실을 남기고 CRT에 실패를 반환해 복사 중 예외 경로를 실행한다.
		if (g_AllocationsUntilFailure-- == 0)
		{
			g_DeniedAllocation = true;
			return FALSE;
		}
	}

	return TRUE;
}

class ScopedAllocationFailure final
{
private:
	_CRT_ALLOC_HOOK m_Previous = nullptr;

public:
	// 지정한 할당 순번으로 실패 조건을 설정하고 이전 CRT 할당 훅을 저장한다.
	explicit ScopedAllocationFailure(const long index)
	{
		g_AllocationsUntilFailure = index;
		g_DeniedAllocation = false;
		m_Previous = _CrtSetAllocHook(AllocationFailureHook);
	}
	// 테스트 범위가 끝나면 이전 할당 훅으로 복귀하고 실패 주입을 비활성화한다.
	~ScopedAllocationFailure()
	{
		_CrtSetAllocHook(m_Previous);
		g_AllocationsUntilFailure = -1;
	}
};

// 호출 위치 · main. 검사 조건 중 deniedCases != 0가 참인지 확인해 이 경로의 회귀를 검출한다.
unsigned CheckCopyFailureRollback()
{
	const auto source = Parse(R"({"z":[1,2,{"long":"abcdefghijklmnopqrstuvwxyz0123456789"}],"a":{"nested":true}})");
	const auto original = Parse(R"({"keep":{"saved":[false,99.0]},"name":"previous-value"})");
	unsigned deniedCases = 0;

	// 판단 1. 매번 목적지를 원래 값으로 새로 만들고 실패시킬 할당 한 곳만 바꾼다. 앞선 실패의 결과가 다음 순번 검사에 섞이지 않는다.
	for (long index = 0; index < 256; ++index)
	{
		auto target = original;
		bool threw = false;
		bool denied = false;
		{
			ScopedAllocationFailure failure(index);

			try
			{
				target = source;
			}
			catch (const bad_alloc&)
			{
				threw = true;
			}

			denied = g_DeniedAllocation;
		}

		// 판단 1-1. 더 이상 거부된 할당이 없으면 정상 복사 결과와 이전 실패 실험이 실제로 수행됐는지를 확인하고 검사를 끝낸다.
		if (!denied)
		{
			Require(!threw && Equal(target, source), "copy succeeds after failure sweep");
			Require(deniedCases != 0, "allocation fault injection exercised");
			return deniedCases;
		}

		Require(threw, "denied allocation throws bad_alloc");
		Require(Equal(target, original), "failed copy assignment preserves destination");
		++deniedCases;
	}

	throw runtime_error("allocation failure sweep did not reach success");
}
#endif
NS_END
using namespace ValueContractsDetail;

// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int main(int argc, char** argv)
{
	try
	{
		const bool requireStrongCopy = argc == 2 && string(argv[1]) == "--require-strong-copy";

		Check_ValueContracts();
		unsigned allocationFailures = 0;

		// 판단 1. 강한 복사를 요구한 실행에서만 별칭 복사와 할당 실패 복구를 별도로 실행해 원본과 대입 대상의 보존 여부를 확인한다.
		if (requireStrongCopy)
		{
			Check_StrongCopyAlias();
#ifdef _DEBUG
			allocationFailures = CheckCopyFailureRollback();
#endif
		}

		cout << "checks=" << g_Checks << " allocationFailures=" << allocationFailures
			 << " iteratorDebugLevel=" << _ITERATOR_DEBUG_LEVEL << " strongCopy=" << requireStrongCopy
			 << " failures=0\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "checks=" << g_Checks << " error=" << error.what() << '\n';
		return 1;
	}
}
