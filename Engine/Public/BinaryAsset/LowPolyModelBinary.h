#pragma once

#include "Engine_StdDefines.h"
// 기존 decoder와 같은 CPU 모델을 주고받는다. 별도의 GPU 모델·렌더러는 만들지 않는다.
#include "BinaryAsset/ModelDecoder.h"

NS_BEGIN(Engine)

class ENGINE_DLL CLowPolyModelBinary final
{
public:
	// 저작 생성기가 source의 compact CPU 모델을 순차 LALP v1 바이트로 준비한다.
	// header/metadata → materials → meshes(vertex/index) → bones → sockets → animations → SHA256 순서다.
	// 파일 offset 표와 C++ struct dump는 없으며 모든 정수/float는 명시적인 little-endian이다.
	// 이번 버전은 static geometry만 받는다. 본/소켓/애니메이션은 0개여야 하고 조용히 버리지 않는다.
	// texture는 assetRoot 상대 경로로 보존한다. 실패하면 bytes를 바꾸지 않으며 파일을 쓰지 않는다.
	static bool Encode(
		const MODEL_ASSET_LOAD_DESC& source, const MODEL_ASSET_DATA& asset, vector<uint8_t>& bytes, string& error);
};

// ModelDecoderRegistry가 소유한다. 파일별 mutable 상태는 Decode의 지역 값으로만 유지한다.
class CLowPolyModelDecoder final : public IModelDecoder
{
public:
	const char_t* Get_Name() const override;
	bool_t CanDecode(const std::filesystem::path& meshPath) const override;
	// magic/version/hash/개수/범위/채널을 검증한 지역 모델만 마지막에 commit한다.
	// 직접 호출에서 실패하면 outAsset을 보존한다. registry 자체의 기존 출력 초기화 계약은 유지한다.
	bool_t Decode(
		const MODEL_ASSET_LOAD_DESC& desc, MODEL_ASSET_DATA& outAsset, MODEL_DECODE_REPORT& outReport) const override;
};

NS_END
