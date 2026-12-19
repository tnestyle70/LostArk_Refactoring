// 전체 맵 orchestrator가 모델 하나씩 실행하는 CPU 전용 bake 진입점이다.
// 제품 decoder와 CMesh 전처리를 사용하며 window/device/texture를 만들지 않는다.
#include "Model.h"
#include "../Build/Tool_Defines.h"
#include "MeshLod.h"
#include "BinaryAsset/ModelAssetData.h"
#include <bcrypt.h>

NS_BEGIN(BernStaticLodBakeDetail)
// 보고서는 GPU 화면 판정이 아니라 같은 원본에서 생성한 각 IB의 정량 근거다.
// 수치가 비정상이면 JSON의 NaN으로 숨기지 않고 모델 bake 전체를 실패시킨다.
// 호출 위치 · Write_Metrics.
static void MetricFloat(ostream& output, float value)
{
	// 판단 1. LOD 오차와 길이 지표는 유한한 음이 아닌 값이어야 비교할 수 있다. 측정 실패를 유효한 숫자로 보고서에 싣지 않는다.
	if (!std::isfinite(value) || value < 0.f)
	{
		throw runtime_error("Non-finite/negative LOD metric");
	}

	output << value;
}

// 호출 위치 · wmain.
static void Write_Metrics(ostream& output, const Engine::MESH_LOD_PREVIEW_METRICS& value)
{
	output << "{\"targetIndexCount\":" << value.targetIndexCount << ",\"actualIndexCount\":" << value.actualIndexCount
		   << ",\"referencedVertexCount\":" << value.referencedVertexCount
		   << ",\"triangleCount\":" << value.triangleCount
		   << ",\"geometricDegenerateTriangles\":" << value.geometricDegenerateTriangles
		   << ",\"normalFlipTriangles\":" << value.normalFlipTriangles << ",\"uvDegenerateTriangles\":[";

	// 판단 1. UV가 무너진 삼각형 수는 채널별이다. 채널 순서대로 기록해 어느 텍스처 좌표 집합에서 문제가 생겼는지 추적할 수 있다.
	for (size_t channel = 0u; channel < value.uvDegenerateTriangles.size(); ++channel)
	{
		if (channel != 0u)
		{
			output << ',';
		}

		output << value.uvDegenerateTriangles[channel];
	}

	output << "],\"maximumUvDensityRatio\":[";

	for (size_t channel = 0u; channel < value.maximumUvDensityRatio.size(); ++channel)
	{
		if (channel != 0u)
		{
			output << ',';
		}

		MetricFloat(output, value.maximumUvDensityRatio[channel]);
	}

	output << "],\"localError\":";
	MetricFloat(output, value.localError);
	output << ",\"flags\":" << value.flags << ",\"activeUvMask\":" << value.activeUvMask << ",\"totalSurfaceArea\":";
	MetricFloat(output, value.totalSurfaceArea);
	output << ",\"normalFlippedAreaFraction\":";
	MetricFloat(output, value.normalFlippedAreaFraction);
	output << ",\"uvDegenerateAreaFractions\":[";

	for (size_t channel = 0u; channel < value.uvDegenerateAreaFractions.size(); ++channel)
	{
		if (channel != 0u)
		{
			output << ',';
		}

		MetricFloat(output, value.uvDegenerateAreaFractions[channel]);
	}

	output << "]}";
}

// 호출 위치 · wmain.
static string Utf8(const filesystem::path& value)
{
	const auto bytes = value.generic_u8string();

	return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
// 호출 위치 · wmain. 호출자에게 돌려주는 결과는 output.str()이다.
static string Quote(const string& value)
{
	ostringstream output;
	output << '"';

	for (unsigned char c : value)
	{
		// 판단 1. 파일명이 따옴표나 역슬래시를 포함해도 하나의 JSON 문자열로 읽히도록 해당 문자 앞에 이스케이프를 넣는다.
		if (c == '"' || c == '\\')
		{
			output << '\\' << static_cast<char>(c);
		}
		else if (c < 32u)
		{
			output << "\\u" << hex << setw(4) << setfill('0') << unsigned(c) << dec;
		}
		else
		{
			output << static_cast<char>(c);
		}
	}

	output << '"';

	return output.str();
}
// 호출 위치 · wmain. 호출자에게 돌려주는 결과는 text.str()이다.
static string HashFile(const filesystem::path& path)
{
	// 이 하네스가 사용하는 HashOwner의 테스트 동작을 묶는다. ~HashOwner에서 접근할 수 있다.
	struct HashOwner
	{
		BCRYPT_ALG_HANDLE algorithm = nullptr;
		BCRYPT_HASH_HANDLE hash = nullptr;
		// 해시 계산 범위가 끝나면 BCrypt 해시 핸들, 이어서 알고리즘 공급자 핸들을 각각 해제한다.
		~HashOwner()
		{
			if (hash)
			{
				BCryptDestroyHash(hash);
			}

			if (algorithm)
			{
				BCryptCloseAlgorithmProvider(algorithm, 0u);
			}
		}
	} owner;

	// 판단 1. 다이제스트를 만들 수 없으면 입력 모델과 산출물의 대응을 검증할 수 없다. 해시 공급자나 해시 객체 생성에 실패한 실행은 보고서까지 진행하지 않는다.
	if (BCryptOpenAlgorithmProvider(&owner.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) < 0 ||
		BCryptCreateHash(owner.algorithm, &owner.hash, nullptr, 0u, nullptr, 0u, 0u) < 0)
	{
		throw runtime_error("SHA256 initialization failed");
	}

	ifstream stream(path, ios::binary);

	if (!stream)
	{
		throw runtime_error("Hash input missing");
	}

	array<char, 65536> block{};

	while (stream)
	{
		stream.read(block.data(), block.size());

		const auto count = stream.gcount();

		if (count > 0 &&
			BCryptHashData(owner.hash, reinterpret_cast<PUCHAR>(block.data()), static_cast<ULONG>(count), 0u) < 0)
		{
			throw runtime_error("SHA256 update failed");
		}
	}

	if (!stream.eof())
	{
		throw runtime_error("Hash read failed");
	}

	array<uint8_t, 32> digest{};

	if (BCryptFinishHash(owner.hash, digest.data(), static_cast<ULONG>(digest.size()), 0u) < 0)
	{
		throw runtime_error("SHA256 finish failed");
	}

	ostringstream text;

	for (uint8_t byte : digest)
	{
		text << hex << setw(2) << setfill('0') << unsigned(byte);
	}

	return text.str();
}
NS_END
using namespace BernStaticLodBakeDetail;

// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int wmain(int argc, wchar_t** argv)
{
	// 판단 1. 리소스 루트와 모델·배율·스테이징·보고서 경로가 모두 있어야 원본과 산출물을 구별할 수 있다. 빠진 인자는 사용 오류로 반환한다.
	if (argc != 6)
	{
		cerr
			<< "Usage: BernStaticLodBake <ResourcesRoot> <absoluteWModelPath> <uniformPreScale> <stagingPackageRoot> <perModelReportJson>\n";
		return 2;
	}

	try
	{
		const filesystem::path resources(argv[1]), model(argv[2]), outputRoot(argv[4]), reportPath(argv[5]);
		wchar_t* tail = nullptr;
		const float scale = std::wcstof(argv[3], &tail);

		// 판단 2. 작업 디렉터리에 따라 대상이 달라지지 않도록 절대 경로를 요구하고, 양의 유한 배율과 512 MiB 입력 상한을 확인한 후 굽기를 시작한다.
		if (!resources.is_absolute() || !model.is_absolute() || !outputRoot.is_absolute() ||
			!reportPath.is_absolute() || !tail || *tail || !std::isfinite(scale) || scale <= 0.f ||
			filesystem::file_size(model) > 512ull * 1024ull * 1024ull)
		{
			throw runtime_error("Invalid path/scale or model exceeds 512 MiB bound");
		}

		const string before = HashFile(model);
		Engine::MODEL_ASSET_LOAD_DESC source;
		source.assetRoot = resources;
		source.meshPath = model;
		vector<Engine::CModel::STATIC_LOD_BAKE_MESH> rows;
		string error;
		const HRESULT result = Engine::CModel::Bake_StaticMeshLodPackage(
			source,
			DirectX::XMMatrixScaling(scale, scale, scale),
			outputRoot,
			rows,
			error);
		const string after = HashFile(model);
		const bool succeeded = SUCCEEDED(result) && before == after;
		ostringstream json;
		json << setprecision(9)
			 << "{\"schema\":\"lostark.static-lod-model-bake\",\"version\":2,\"codecVersion\":6,\"rangeCount\":"
			 << Engine::MESH_LOD_RANGE_COUNT << ",\"status\":" << Quote(succeeded ? "PASS" : "FAIL")
			 << ",\"modelPath\":" << Quote(Utf8(model)) << ",\"preScale\":" << scale
			 << ",\"sourceSha256Before\":" << Quote(before) << ",\"sourceSha256After\":" << Quote(after)
			 << ",\"sourceUnchanged\":" << (before == after ? "true" : "false") << ",\"error\":" << Quote(error)
			 << ",\"rows\":[";
		bool first = true;

		// 판단 3. 메시마다 굽기 결과와 사유를 기록한다. 생성물 경로가 있는 행은 실제 파일의 해시도 남겨 나중에 보고서와 대조할 수 있게 한다.
		for (const auto& row : rows)
		{
			if (!first)
			{
				json << ',';
			}

			first = false;
			json << "{\"meshIndex\":" << row.meshIndex
				 << ",\"attributeSensitive\":" << (row.attributeSensitive ? "true" : "false")
				 << ",\"status\":" << static_cast<int32_t>(row.status) << ",\"reason\":" << Quote(row.reason)
				 << ",\"vertexCount\":" << row.vertexCount << ",\"sourceIndices\":" << row.sourceIndices
				 << ",\"ordinaryRanges\":" << row.ordinaryRanges
				 << ",\"relativeFile\":" << Quote(Utf8(row.relativeFile))
				 << ",\"sha256\":" << Quote(row.relativeFile.empty() ? "" : HashFile(outputRoot / row.relativeFile))
				 << ",\"indexCounts\":[";

			for (size_t i = 0u; i < row.indexCounts.size(); ++i)
			{
				if (i)
				{
					json << ',';
				}

				json << row.indexCounts[i];
			}

			json << "],\"localErrors\":[";

			for (size_t i = 0u; i < row.localErrors.size(); ++i)
			{
				if (i)
				{
					json << ',';
				}

				json << row.localErrors[i];
			}

			json << "],\"recommendedLevel\":" << row.recommendedLevel << ",\"sourceMetrics\":";
			Write_Metrics(json, row.sourceMetrics);
			json << ",\"previewMetrics\":[";

			for (size_t i = 0u; i < row.previewMetrics.size(); ++i)
			{
				if (i != 0u)
				{
					json << ',';
				}

				Write_Metrics(json, row.previewMetrics[i]);
			}

			json << "]}";
		}

		json << "]}\n";
		filesystem::create_directories(reportPath.parent_path());

		auto temporary = reportPath;
		temporary += L"." + to_wstring(GetCurrentProcessId()) + L".tmp";
		{
			ofstream file(temporary, ios::binary | ios::trunc);
			file << json.str();
			file.flush();

			// 판단 4. 임시 보고서 쓰기나 flush가 실패하면 기존 보고서에 불완전한 JSON이 설치되지 않도록 교체 전에 중단한다.
			if (!file)
			{
				throw runtime_error("Report write failed");
			}
		}

		// 판단 5. 임시 보고서를 다 쓴 뒤에만 최종 경로를 교체한다. 교체까지 성공해야 호출자가 새 보고서를 읽을 수 있다.
		if (!MoveFileExW(temporary.c_str(), reportPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			throw runtime_error("Report atomic replace failed");
		}

		cout << (succeeded ? "PASS " : "FAIL ") << rows.size() << " mesh/policy rows\n";
		return succeeded ? 0 : 1;
	}
	catch (const exception& error)
	{
		cerr << error.what() << '\n';
		return 1;
	}
}
