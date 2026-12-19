// 베른 전체 저작의 순차 CPU 진입점이다. 제품 생성기와 실제 Store만 호출하며 GPU/Client를 만들지 않는다.
#include "Client_Defines.h"
#include "../Build/Tool_Defines.h"
#include "Engine_Defines.h"
#include "DataJson.h"
#include "StaticModelLowPoly.h"
#include "BinaryAsset/BinaryReader.h"

// Release Engine ABI는 유지하고 Client Store의 저작용 선언만 노출한다.
#define _DEBUG
#include "Loading_MapLowPoly.h"

#undef _DEBUG

NS_BEGIN(BernModelLowPolyBakeDetail)
namespace fs = filesystem;
static atomic_bool Cancelled = false;
// Windows가 콘솔 제어 이벤트 때 호출한다. Ctrl+C·중단·창 종료 요청을 취소 플래그로 전달해 베이크 작업이 정리할 수 있게 한다.
static BOOL WINAPI HandleConsole(DWORD kind)
{
	// 판단 1. 콘솔을 닫거나 작업을 중단한 이벤트만 취소 요청으로 남긴다. 베이크 루프가 안전한 지점에서 현재 작업을 끝낼 수 있다.
	if (kind == CTRL_C_EVENT || kind == CTRL_BREAK_EVENT || kind == CTRL_CLOSE_EVENT)
	{
		Cancelled.store(true);
		return TRUE;
	}

	return FALSE;
}
// 호출 위치 · wmain.
static string Utf8(const fs::path& path)
{
	const auto bytes = path.generic_u8string();

	return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
// 호출 위치 · wmain. 호출자에게 돌려주는 결과는 fs::path(std::u8string(value.begin(), value.end()))이다.
static fs::path From_Utf8(const string& value)
{
	return fs::path(u8string(value.begin(), value.end()));
}
// 호출 위치 · Report_Geometry, wmain.
static string Quote(const string& value)
{
	return '"' + Client::CDataJson::Escape(value) + '"';
}
// 호출 위치 · wmain.
static string Field(const Client::DATA_JSON_VALUE& row, const char* name, bool required = true)
{
	const auto* value = row.Find(name);

	// 판단 1. 선택 필드가 없으면 빈 값을 허용한다. 필수 경로는 값 누락과 빈 문자열을 구분해 실제 입력 행의 오류로 돌려준다.
	if (!value && !required)
	{
		return {};
	}

	if (!value || !value->Is_String() || (required && value->Get_String().empty()))
	{
		throw runtime_error(string("Missing/non-string input field: ") + name);
	}

	return value->Get_String();
}
// 호출 위치 · Parse, wmain.
static bool Inside(const fs::path& root, const fs::path& value)
{
	const auto relative = fs::weakly_canonical(value).lexically_relative(fs::weakly_canonical(root));

	return !relative.empty() && !relative.is_absolute() && *relative.begin() != L"..";
}
// 호출 위치 · Require_QualityGuard, Parse. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(bool pass, const string& message)
{
	if (!pass)
	{
		throw runtime_error(message);
	}
}
// 새 tool과 오래된 Engine DLL을 섞어도 파일 생성/recipe 게시 전에 멈춘다.
// 각 mesh의 prefix는 실제 Build producer가 품질 검사 또는 원본 보존을 마친 증거다.
// 기존 policy 읽기는 Build를 통과하지 않으므로 이 확인을 대신한 것으로 기록하지 않는다.
// 호출 위치 · wmain. 검사 조건 중 !report.meshes.empty()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Require_QualityGuard(const Engine::STATIC_MODEL_LOW_POLY_REPORT& report)
{
	Require(
		!report.meshes.empty(),
		"quality-guard: Build returned no mesh reports; a current quality-v1 producer is required.");

	// 판단 1. 모든 메시가 같은 품질 판정 버전을 기록해야 새 도구와 오래된 DLL의 조합을 걸러낼 수 있다. 한 메시라도 근거가 없으면 설치 전에 실패한다.
	for (const auto& mesh : report.meshes)
	{
		Require(
			mesh.status.starts_with("quality-v1:"),
			"quality-guard: mesh " + to_string(mesh.meshIndex) +
				" did not report quality-v1; rebuild the matching Engine and tool before installation.");
	}
}

// 검사 코드의 Parse에서 같은 값으로 묶이는 resources, options, distance를 이 형식으로 전달한다.
struct Settings
{
	fs::path resources, input, report;
	Engine::STATIC_MODEL_LOW_POLY_OPTIONS options;
	float distance = 50.f;
	bool install = false;
};
// 호출 위치 · wmain. 검사 조건 중 i + 1 < argc가 참인지 확인해 이 경로의 회귀를 검출한다.
static Settings Parse(int argc, wchar_t** argv)
{
	Settings settings;

	for (int i = 1; i < argc; ++i)
	{
		const wstring key = argv[i];

		// 판단 1. 설치는 인자를 소비하지 않는 스위치다. 설치 의사만 기록한 뒤 다음 옵션으로 넘어가 입력 경로나 수치 인자를 잘못 건너뛰지 않는다.
		if (key == L"--install")
		{
			settings.install = true;
			continue;
		}

		Require(i + 1 < argc, "Missing command-line value.");

		const wstring value = argv[++i];

		if (key == L"--resources")
		{
			settings.resources = fs::absolute(value).lexically_normal();
		}
		else if (key == L"--input")
		{
			settings.input = fs::absolute(value).lexically_normal();
		}
		else if (key == L"--report")
		{
			settings.report = fs::absolute(value).lexically_normal();
		}
		else if (key == L"--ratio")
		{
			settings.options.targetRatio = std::stof(value);
		}
		else if (key == L"--error")
		{
			settings.options.maxRelativeError = std::stof(value);
		}
		else if (key == L"--distance")
		{
			settings.distance = std::stof(value);
		}
		else
		{
			throw runtime_error("Unknown command-line option.");
		}
	}

	Require(
		!settings.resources.empty() && fs::is_directory(settings.resources) && !settings.input.empty() &&
			!settings.report.empty(),
		"--resources, --input and --report are required.");
	Require(
		settings.input != settings.report && !Inside(settings.resources, settings.report),
		"Report must be separate from input and outside Resources.");
	Require(
		std::isfinite(settings.options.targetRatio) && settings.options.targetRatio > 0.f &&
			settings.options.targetRatio < 1.f && std::isfinite(settings.options.maxRelativeError) &&
			settings.options.maxRelativeError >= 0.f && settings.options.maxRelativeError <= 1.f &&
			std::isfinite(settings.distance) && settings.distance >= 1.f && settings.distance <= 1000.f,
		"Invalid ratio/error/distance.");

	return settings;
}
// 호출 위치 · wmain.
static void Report_Geometry(ostream& stream, const Engine::STATIC_MODEL_LOW_POLY_REPORT& report)
{
	// 판단 1. 목표 인덱스 수에 도달했는지는 실제로 줄어들었는지와 독립된 결과다. 보고서에 두 값을 따로 저장해 일부 감소만 일어난 경우도 확인할 수 있다.
	stream << ",\"sourceSha256\":" << Quote(report.sourceSha256) << ",\"outputSha256\":" << Quote(report.outputSha256)
		   << ",\"sourceVertexCount\":" << report.sourceVertexCount
		   << ",\"sourceIndexCount\":" << report.sourceIndexCount << ",\"vertexCount\":" << report.vertexCount
		   << ",\"indexCount\":" << report.indexCount << ",\"targetIndexCount\":" << report.targetIndexCount
		   << ",\"targetReached\":" << (report.targetReached ? "true" : "false")
		   << ",\"reduced\":" << (report.reduced ? "true" : "false")
		   << ",\"vertexChannelsPreserved\":" << (report.vertexChannelsPreserved ? "true" : "false")
		   << ",\"materialSectionPreserved\":" << (report.materialSectionPreserved ? "true" : "false")
		   << ",\"meshes\":[";
	bool first = true;

	for (const auto& mesh : report.meshes)
	{
		if (!first)
		{
			stream << ',';
		}

		first = false;
		stream << "{\"meshIndex\":" << mesh.meshIndex << ",\"materialIndex\":" << mesh.materialIndex
			   << ",\"sourceVertexCount\":" << mesh.sourceVertexCount
			   << ",\"sourceIndexCount\":" << mesh.sourceIndexCount << ",\"vertexCount\":" << mesh.vertexCount
			   << ",\"indexCount\":" << mesh.indexCount << ",\"targetIndexCount\":" << mesh.targetIndexCount
			   << ",\"relativeError\":" << mesh.relativeError
			   << ",\"targetReached\":" << (mesh.targetReached ? "true" : "false")
			   << ",\"status\":" << Quote(mesh.status) << '}';
	}

	stream << ']';
}
NS_END
using namespace BernModelLowPolyBakeDetail;

// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int wmain(int argc, wchar_t** argv)
{
	try
	{
		const auto settings = Parse(argc, argv);

		Require(
			SetEnvironmentVariableW(L"LOSTARK_RESOURCE_ROOT", settings.resources.c_str()) != FALSE,
			"Could not set process-local Resources root.");
		SetConsoleCtrlHandler(HandleConsole, TRUE);
		ifstream input(Engine::CBinaryReader::Win32IoPath(settings.input), ios::binary);

		Require(bool(input), "Could not open JSONL input.");
		fs::create_directories(settings.report.parent_path());

		// 각 모델 뒤 flush하므로 중단 후에도 완료 행을 재개 근거로 사용할 수 있다.
		ofstream output(Engine::CBinaryReader::Win32IoPath(settings.report), ios::binary | ios::trunc);

		Require(bool(output), "Could not open JSONL report.");
		output << setprecision(9);
		bool allPassed = true;
		size_t lineNumber = 0u;
		string line;

		while (std::getline(input, line))
		{
			++lineNumber;

			// 판단 1. 입력은 한 줄에 모델 하나인 목록이다. 첫 줄에만 붙을 수 있는 UTF-8 BOM을 제거해 첫 모델 경로가 달라지지 않게 한다.
			if (lineNumber == 1u && line.starts_with("\xef\xbb\xbf"))
			{
				line.erase(0u, 3u);
			}

			if (line.find_first_not_of(" \t\r") == string::npos)
			{
				continue;
			}

			if (Cancelled.load())
			{
				break;
			}

			const auto started = chrono::steady_clock::now();
			fs::path source, candidate;
			string status, failure, error;
			Engine::STATIC_MODEL_LOW_POLY_RESULT built;
			bool installed = false, existingPolicy = false, policyReadVerified = false;
			bool qualityGuardRechecked = false;

			try
			{
				Client::DATA_JSON_VALUE row;
				const bool parsed = Client::CDataJson::Parse(line, row, error);

				Require(parsed && row.Is_Object(), "Invalid input JSON: " + error);
				source = From_Utf8(Field(row, "source"));

				if (!source.is_absolute())
				{
					source = settings.resources / source;
				}

				source = source.lexically_normal();
				Require(Inside(settings.resources, source), "Source must stay inside Resources.");

				const auto expected = Field(row, "expectedSourceSha256", false);

				// 원본/정책의 변경 여부를 생성 시작 시 고정한다. Store가 저장 직전 CAS와 SHA를 다시 검사한다.
				string baseline;
				bool exists = false;
				const HRESULT baselineResult =
					Client::CMapModelLowPolyStore::Read_Baseline(source, baseline, exists, error);

				Require(SUCCEEDED(baselineResult), "baseline: " + error);

				// 판단 2. 이미 정책 파일이 있으면 그것을 읽고 저다각형 모델의 기존 설정을 기준으로 검사한다. 기존 파일을 해석하지 못하는 경우와 처음 작성하는 경우를 구별한다.
				if (exists)
				{
					Client::MAP_MODEL_LOW_POLY_POLICY policy;
					const HRESULT readResult = Client::CMapModelLowPolyStore::Read(source, policy, error);

					Require(readResult == S_OK, "existing-policy: " + error);
					Require(
						expected.empty() || expected == policy.sourceSha256,
						"Existing policy source differs from inventory SHA.");
					candidate = policy.lowPolyModel;
					built.report.sourceSha256 = policy.sourceSha256;
					built.report.outputSha256 = policy.lowPolySha256;
					status = "existing-policy-preserved";
					existingPolicy = true;
					policyReadVerified = true;
				}
				else
				{
					Engine::MODEL_ASSET_LOAD_DESC desc;
					desc.assetRoot = settings.resources;
					desc.meshPath = source;

					const HRESULT buildResult =
						Engine::CStaticModelLowPoly::Build(desc, settings.options, &Cancelled, built, error);

					Require(SUCCEEDED(buildResult), "build: " + error);
					Require_QualityGuard(built.report);
					qualityGuardRechecked = true;
					Require(
						expected.empty() || expected == built.report.sourceSha256,
						"Source changed since inventory.");
					candidate =
						source.parent_path() /
						(L"lowpoly." + wstring(built.report.outputSha256.begin(), built.report.outputSha256.end()) +
						 L".lowpolybin");
					status = built.report.reduced ? "prepared" : "original-retained";

					if (settings.install && built.report.reduced)
					{
						Require(!Cancelled.load(), "Cancelled before candidate installation.");

						// Engine Save의 decoder 왕복·불변 파일 검사 뒤에만 실제 Store가 recipe를 게시한다.
						const HRESULT candidateResult = Engine::CStaticModelLowPoly::Save(built, candidate, error);

						Require(SUCCEEDED(candidateResult), "candidate-save: " + error);
						Require(
							!Cancelled.load(),
							"Cancelled before recipe installation; immutable candidate may remain.");

						const HRESULT saveResult = Client::CMapModelLowPolyStore::Save(
							source,
							candidate,
							built.report,
							settings.distance,
							baseline,
							exists,
							error);

						Require(SUCCEEDED(saveResult), "recipe-save: " + error);
						installed = true;
						Client::MAP_MODEL_LOW_POLY_POLICY policy;
						const HRESULT readResult = Client::CMapModelLowPolyStore::Read(source, policy, error);

						Require(
							readResult == S_OK && policy.sourceSha256 == built.report.sourceSha256 &&
								policy.lowPolySha256 == built.report.outputSha256 &&
								policy.distanceMeters == settings.distance,
							"recipe-readback: " + error);
						status = "installed-verified";
						policyReadVerified = true;
					}
				}
			}
			catch (const exception& ex)
			{
				failure = ex.what();
				status = Cancelled.load() ? "cancelled" : "failed";
				allPassed = false;
			}

			const double milliseconds = chrono::duration<double, milli>(chrono::steady_clock::now() - started).count();
			output << "{\"schema\":\"lostark.bern-model-lowpoly-row.v1\",\"line\":" << lineNumber
				   << ",\"source\":" << Quote(Utf8(source)) << ",\"candidate\":" << Quote(Utf8(candidate))
				   << ",\"status\":" << Quote(status) << ",\"error\":" << Quote(failure)
				   << ",\"success\":" << (failure.empty() ? "true" : "false")
				   << ",\"installed\":" << (installed ? "true" : "false")
				   << ",\"savedPath\":" << Quote(installed || existingPolicy ? Utf8(candidate) : "")
				   << ",\"policyReadVerified\":" << (policyReadVerified ? "true" : "false")
				   << ",\"existingPolicyPreserved\":" << (existingPolicy ? "true" : "false")
				   << ",\"qualityGuardRechecked\":" << (qualityGuardRechecked ? "true" : "false")
				   << ",\"targetRatio\":" << settings.options.targetRatio
				   << ",\"maxRelativeError\":" << settings.options.maxRelativeError
				   << ",\"distanceMeters\":" << settings.distance << ",\"milliseconds\":" << milliseconds
				   << ",\"gpuDeviceCreated\":false,\"runtimeAttachValidated\":false";
			Report_Geometry(output, built.report);
			output << "}\n";
			output.flush();
			Require(bool(output), "Could not flush model report; stopped before next source.");
			cout << lineNumber << ' ' << status << ' ' << Utf8(source.filename()) << ' ' << failure << endl;
		}

		return Cancelled.load() ? 3 : allPassed ? 0 : 1;
	}
	catch (const exception& error)
	{
		cerr << "{\"schema\":\"lostark.bern-model-lowpoly-error.v1\",\"error\":" << Quote(error.what()) << "}\n";
		return 2;
	}
}
