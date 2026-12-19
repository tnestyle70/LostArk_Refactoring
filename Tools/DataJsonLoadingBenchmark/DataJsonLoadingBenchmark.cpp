#include "../Build/Tool_Defines.h"
#include "DataJson.h"
#include <Psapi.h>

using Clock = chrono::steady_clock;
using Client::CDataJson;
using Client::DATA_JSON_VALUE;
using Client::DATA_JSON_TYPE;
using Client::DATA_JSON_PARSE_LIMITS;
// 호출 위치 · main. 호출자에게 돌려주는 결과는 std::chrono::duration<double, std::milli>(b-a).count()이다.
static double Ms(Clock::time_point a, Clock::time_point b)
{
	return chrono::duration<double, milli>(b - a).count();
}
static atomic<bool> trackAlloc{false};
static atomic<uint64_t> allocations{0}, allocationBytes{0};
#ifdef _DEBUG
// 호출자에게 돌려주는 결과는 TRUE이다.
static int AllocHook(int kind, void*, size_t size, int, long, const unsigned char*, int)
{
	// 판단 1. 측정 구간의 할당만 횟수와 바이트에 더한다. 파일 준비나 결과 출력에 사용한 할당이 파서 비용에 섞이지 않게 한다.
	if (kind == _HOOK_ALLOC && trackAlloc.load(std::memory_order_relaxed))
	{
		allocations.fetch_add(1, std::memory_order_relaxed);
		allocationBytes.fetch_add(size, std::memory_order_relaxed);
	}

	return TRUE;
}
#endif
// 검사 코드의 Contracts, main에서 같은 값으로 묶이는 hash를 이 형식으로 전달한다.
struct Digest
{
	// 호출 위치 · U64, Text.
	void Byte(uint8_t b)
	{
		hash = (hash ^ b) * 1099511628211ull;
	}
	// 호출 위치 · Text, Value.
	void U64(uint64_t n)
	{ /* 판단 1. 64비트 값의 낮은 바이트부터 같은 순서로 해시에 넣어 메모리 배치에 기대지 않고 수치의 지문을 만든다. */
		for (int i = 0; i < 8; i++)
		{
			Byte(static_cast<uint8_t>(n >> (i * 8)));
		}
	}
	// 호출 위치 · Value.
	void Text(string_view s)
	{
		U64(s.size()); /* 판단 1. 문자열 길이를 먼저 해시에 넣고 원본 바이트를 이어 붙인다. 두 문자열의 경계가 달라도 같은 바이트열처럼 보이는 경우를 구별한다. */
		for (unsigned char c : s)
		{
			Byte(c);
		}
	}
	// JSON 트리를 순회하며 방문 노드 수와 타입·값 해시를 누적해 로드 방식별 결과를 대조한다.
	void Value(const DATA_JSON_VALUE& v)
	{
		++nodes;
		Byte(static_cast<uint8_t>(v.Get_Type()));

		// 판단 1. JSON 형식에 맞는 값을 해시에 넣어 배열의 순서와 중첩 객체의 실제 내용까지 파서 결과 비교에 반영한다.
		switch (v.Get_Type())
		{
		case DATA_JSON_TYPE::BOOLEAN:
			Byte(v.Get_Boolean());
			break;
		case DATA_JSON_TYPE::NUMBER:
			U64(std::bit_cast<uint64_t>(v.Get_Number()));
			Byte(v.Was_FloatingPointToken());
			break;
		case DATA_JSON_TYPE::STRING:
			Text(v.Get_String());
			break;
		case DATA_JSON_TYPE::ARRAY:
			U64(v.Get_Array().size());
			for (const auto& x : v.Get_Array())
			{
				Value(x);
			}
			break;
		case DATA_JSON_TYPE::OBJECT:
			U64(v.Get_Object().size());
			for (const auto& [k, x] : v.Get_Object())
			{
				Text(k);
				Value(x);
			}
			U64(v.Get_ObjectInsertionOrder().size());
			for (const auto& k : v.Get_ObjectInsertionOrder())
			{
				Text(k);
			}
			break;
		default:
			break;
		}
	}
	uint64_t hash = 14695981039346656037ull, nodes = 0;
};
// 호출 위치 · main. 호출자에게 돌려주는 결과는 s.str()이다.
static string Hex(uint64_t v)
{
	ostringstream s;
	s << hex << setw(16) << setfill('0') << v;

	return s.str();
}
// 호출 위치 · main.
static string Quote(string_view v)
{
	return "\"" + CDataJson::Escape(v) + "\"";
}
// 검사 코드의 main에서 같은 값으로 묶이는 id를 이 형식으로 전달한다.
// 파일 본문을 측정 전에 소유하여 읽기 시간을 파싱 시간에서 분리한다. 결과 행의 id와 같은 입력을 찾아 실패한 원문을 확인한다.
struct Input
{
	string id, path, text;
};
// 검사 코드의 main에서 같은 값으로 묶이는 ok, error, hash를 이 형식으로 전달한다.
// 입력 파일 하나의 파싱·해시 순회·소멸 시간을 각각 남긴다. 같은 작업을 여러 스레드로 돌려도 같은 입력 인덱스에서 결과와 해시를 비교할 수 있다.
struct Row
{
	bool ok = false;
	string error;
	uint64_t hash = 0, nodes = 0;
	double parseMs = 0, digestMs = 0, destroyMs = 0;
};
// 호출 위치 · UsageNow. 호출자에게 돌려주는 결과는 (uint64_t(v.dwHighDateTime)<<32)|v.dwLowDateTime이다.
static uint64_t FT(FILETIME v)
{
	return (uint64_t(v.dwHighDateTime) << 32) | v.dwLowDateTime;
}
// 검사 코드의 main에서 같은 값으로 묶이는 idle를 이 형식으로 전달한다.
struct Usage
{
	uint64_t idle = 0, kernel = 0, user = 0, process = 0;
};
// 호출 위치 · main.
static Usage UsageNow()
{
	FILETIME i{}, k{}, u{}, c{}, e{}, pk{}, pu{};

	GetSystemTimes(&i, &k, &u);
	GetProcessTimes(GetCurrentProcess(), &c, &e, &pk, &pu);

	return {FT(i), FT(k), FT(u), FT(pk) + FT(pu)};
}
// 호출 위치 · Contracts, main. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(bool yes, const char* message)
{
	if (!yes)
	{
		throw runtime_error(message);
	}
}
// 호출 위치 · main. 검사 조건 중 CDataJson::Parse(good,v,e)가 참인지 확인해 이 경로의 회귀를 검출한다.
static unsigned Contracts()
{
	unsigned n = 0;
	string e;
	DATA_JSON_VALUE v;
	const string good = R"({"z":[null,true,false,1,1.0,-0,2e1,"a\n\uD83D\uDE00"],"a":{"q":2}})";

	Require(CDataJson::Parse(good, v, e), "valid mixed input");
	++n;
	Digest d;
	d.Value(v);
	Require(v.Get_ObjectInsertionOrder() == vector<string>({"z", "a"}), "insertion order");
	++n;
	Require(v.Get_Object().begin()->first == "a", "sorted object keys");
	++n;
	Require(
		!v.Find("z")->Get_Array()[3].Was_FloatingPointToken() && v.Find("z")->Get_Array()[4].Was_FloatingPointToken(),
		"numeric token flags");
	++n;

	auto copy = v;
	Digest dc;
	dc.Value(copy);
	Require(dc.hash == d.hash, "copy value");
	++n;
	Require(
		&copy.Get_Object() != &v.Get_Object() && &copy.Find("z")->Get_Array() != &v.Find("z")->Get_Array(),
		"deep copy owns subtree");
	++n;

	auto moved = std::move(copy);
	Digest dm;
	dm.Value(moved);
	Require(dm.hash == d.hash, "move destination");
	++n;
	moved = moved;
	Digest ds;
	ds.Value(moved);
	Require(ds.hash == d.hash, "self-copy assignment");
	++n;

	// 판단 1. 잘린 문서·중복 키·잘못된 수치 및 유니코드를 각각 기존 값에 읽혀 거절 여부와 실패 후 결과 보존을 함께 검증한다.
	for (const string bad :
		 {"", "{", "[1,]", "{\"a\":1,\"a\":2}", "[01]", "[1e]", "[NaN]", "true false", "\"\\uD800\"", "\"\\uDC00\""})
	{
		auto keep = v;

		Require(!CDataJson::Parse(bad, keep, e), "malformed input accepted");
		Digest k;
		k.Value(keep);
		Require(k.hash == d.hash, "failure changed output");
		++n;
	}

	DATA_JSON_PARSE_LIMITS l;
	l.iMaximumBytes = 2;
	Require(CDataJson::Parse("[]", v, e, l), "byte boundary");
	++n;
	Require(!CDataJson::Parse("[0]", v, e, l), "byte limit");
	++n;
	l = {};
	l.iMaximumValues = 2;
	Require(CDataJson::Parse("[0]", v, e, l), "value boundary");
	++n;
	Require(!CDataJson::Parse("[0,1]", v, e, l), "value limit");
	++n;
	l = {};
	l.iMaximumDepth = 1;
	Require(CDataJson::Parse("[0]", v, e, l), "depth boundary");
	++n;
	Require(!CDataJson::Parse("[[0]]", v, e, l), "depth limit");
	++n;
	l = {};
	l.iMaximumValues = 0;
	Require(!CDataJson::Parse("null", v, e, l), "zero limits");
	++n;

	return n;
}
// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int main(int argc, char** argv)
{
	try
	{
		if (argc < 4)
		{
			throw runtime_error("usage: exe corpus.tsv workers output.json [alloc]");
		}

		const size_t workers = std::stoull(argv[2]);

		Require(workers == 1 || workers == 3, "workers must be 1 or 3");

		const bool allocationRun = argc > 4 && string(argv[4]) == "alloc";

		Require(!allocationRun || workers == 1, "allocation pass must have one worker");

		const auto contracts = Contracts();
		vector<Input> inputs;
		uint64_t bytes = 0;
		ifstream list(argv[1]);
		string line;

		// 판단 1. 작업 목록은 줄마다 한 입력을 지정한다. CRLF의 마지막 CR과 빈 행을 제외해 작업자 수에 무관하게 같은 파일 집합을 측정한다.
		while (std::getline(list, line))
		{
			if (!line.empty() && line.back() == '\r')
			{
				line.pop_back();
			}

			if (line.empty())
			{
				continue;
			}

			const auto tab = line.find('\t');

			Require(tab != string::npos, "invalid corpus row");
			Input in{line.substr(0, tab), line.substr(tab + 1), {}};
			ifstream f(in.path, ios::binary);

			Require(bool(f), "missing corpus file");
			in.text.assign(istreambuf_iterator<char>(f), {});
			Require(!f.bad(), "read failed");
			bytes += in.text.size();
			inputs.push_back(std::move(in));
		}

		Require(!inputs.empty(), "empty corpus");

		// 결과는 파일 수만큼 미리 할당해 작업자가 서로 다른 칸을 채운다. 파싱 트리는 작업자 슬롯마다 하나만 소유하고 소멸 단계에서 해제한 뒤 다음 묶음으로 넘어간다.
		vector<Row> rows(inputs.size());
		vector<unique_ptr<DATA_JSON_VALUE>> roots(workers);
		barrier gate(static_cast<ptrdiff_t>(workers + 1));
		atomic<int> phase{0};
		size_t wave = 0;
		DATA_JSON_PARSE_LIMITS limits;
		limits.iMaximumBytes = 64u * 1024u * 1024u;
		limits.iMaximumDepth = 64;
		limits.iMaximumValues = 3'000'000;
		vector<thread> threads;

		for (size_t slot = 0; slot < workers; slot++)
		{
			threads.emplace_back(
				[&, slot]
				{
					for (;;)
					{
						gate.arrive_and_wait();

						const int p = phase.load();

						if (p == 4)
						{
							gate.arrive_and_wait();
							break;
						}

						const size_t index = wave + slot;

						if (index < inputs.size())
						{
							Row& r = rows[index];
							auto a = Clock::now();

							if (p == 1)
							{
								roots[slot] = std::make_unique<DATA_JSON_VALUE>();
								r.ok = CDataJson::Parse(inputs[index].text, *roots[slot], r.error, limits);
								r.parseMs = Ms(a, Clock::now());
							}

							if (p == 2)
							{
								Digest d;

								if (r.ok)
								{
									d.Value(*roots[slot]);
								}

								r.hash = d.hash;
								r.nodes = d.nodes;
								r.digestMs = Ms(a, Clock::now());
							}

							if (p == 3)
							{
								roots[slot].reset();
								r.destroyMs = Ms(a, Clock::now());
							}
						}

						gate.arrive_and_wait();
					}
				});
		}
#ifdef _DEBUG
		const auto previousHook = allocationRun ? _CrtSetAllocHook(AllocHook) : nullptr;
#endif
		const Usage u0 = UsageNow();
		const auto totalStart = Clock::now();
		double parseWall = 0, digestWall = 0, destroyWall = 0;

		for (wave = 0; wave < inputs.size(); wave += workers)
		{
			for (int p = 1; p <= 3; p++)
			{
				phase.store(p);
				trackAlloc.store(allocationRun && p == 1);

				const auto a = Clock::now();
				gate.arrive_and_wait();
				gate.arrive_and_wait();

				const auto elapsed = Ms(a, Clock::now());
				trackAlloc.store(false);

				if (p == 1)
				{
					parseWall += elapsed;
				}

				if (p == 2)
				{
					digestWall += elapsed;
				}

				if (p == 3)
				{
					destroyWall += elapsed;
				}
			}
		}

		const auto totalEnd = Clock::now();
		const Usage u1 = UsageNow();
		phase.store(4);
		gate.arrive_and_wait();
		gate.arrive_and_wait();

		for (auto& t : threads)
		{
			t.join();
		}
#ifdef _DEBUG
		if (allocationRun)
		{
			_CrtSetAllocHook(previousHook);
		}
#endif
		PROCESS_MEMORY_COUNTERS_EX memory{};

		GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
		uint64_t nodes = 0, failed = 0;
		Digest aggregate;
		double parseSum = 0, destroySum = 0;

		for (size_t i = 0; i < rows.size(); i++)
		{
			nodes += rows[i].nodes;
			failed += !rows[i].ok;
			aggregate.Text(inputs[i].id);
			aggregate.U64(rows[i].hash);
			parseSum += rows[i].parseMs;
			destroySum += rows[i].destroyMs;
		}

		const double busy = double((u1.kernel - u0.kernel) + (u1.user - u0.user) - (u1.idle - u0.idle));
		const double all = double((u1.kernel - u0.kernel) + (u1.user - u0.user));
		ofstream out(argv[3]);
		out << setprecision(12) << "{\n\"workers\":" << workers
			<< ",\n\"allocationInstrumentation\":" << (allocationRun ? "true" : "false") << ",\n\"debug\":"
#ifdef _DEBUG
			<< "true"
#else
			<< "false"
#endif
			<< ",\n\"iteratorDebugLevel\":" << _ITERATOR_DEBUG_LEVEL << ",\n\"sizeofValue\":" << sizeof(DATA_JSON_VALUE)
			<< ",\n\"contractCases\":" << contracts << ",\n\"fileCount\":" << inputs.size()
			<< ",\n\"inputBytes\":" << bytes << ",\n\"nodes\":" << nodes << ",\n\"failed\":" << failed
			<< ",\n\"semanticDigestFnv1a64\":" << Quote(Hex(aggregate.hash)) << ",\n\"parseWallMs\":" << parseWall
			<< ",\n\"digestWallMs\":" << digestWall << ",\n\"destructionWallMs\":" << destroyWall
			<< ",\n\"totalWallMs\":" << Ms(totalStart, totalEnd) << ",\n\"parseSummedWorkerMs\":" << parseSum
			<< ",\n\"destructionSummedWorkerMs\":" << destroySum
			<< ",\n\"processCpuMs\":" << double(u1.process - u0.process) / 10000.
			<< ",\n\"systemCpuBusyPercent\":" << (all ? busy / all * 100. : 0.)
			<< ",\n\"peakWorkingSetBytes\":" << memory.PeakWorkingSetSize
			<< ",\n\"privateBytesAtEnd\":" << memory.PrivateUsage << ",\n\"parseAllocations\":" << allocations.load()
			<< ",\n\"parseAllocatedBytes\":" << allocationBytes.load()
			<< ",\n\"boundary\":\"Preloaded memory; actual unmodified CDataJson parser and Engine headers; no codec, GPU, Client or UI. Phases measured in waves; worker sums are not wall time. FNV semantic traversal is outside parse timing. Allocation passes are excluded from speed comparisons.\",\n\"files\":[\n";

		for (size_t i = 0; i < rows.size(); i++)
		{
			const auto& r = rows[i];

			if (i)
			{
				out << ",\n";
			}

			out << "{\"id\":" << Quote(inputs[i].id) << ",\"bytes\":" << inputs[i].text.size()
				<< ",\"ok\":" << (r.ok ? "true" : "false") << ",\"error\":" << Quote(r.error)
				<< ",\"nodes\":" << r.nodes << ",\"digest\":" << Quote(Hex(r.hash)) << ",\"parseMs\":" << r.parseMs
				<< ",\"digestMs\":" << r.digestMs << ",\"destroyMs\":" << r.destroyMs << "}";
		}

		out << "\n]}\n";
		out.close();
		cout << "files=" << inputs.size() << " failed=" << failed << " parse_ms=" << parseWall
			 << " destroy_ms=" << destroyWall << " total_ms=" << Ms(totalStart, totalEnd)
			 << " digest=" << Hex(aggregate.hash) << "\n";
		return failed ? 2 : 0;
	}
	catch (const exception& e)
	{
		cerr << e.what() << "\n";
		return 1;
	}
}
