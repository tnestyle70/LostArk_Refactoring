#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

// 시퀀서가 소유하는 클립과 모델을 호출 중에만 빌린다. 모델 교체와 종료 시 복원은 시퀀서가 맡는다.
class CAnimation_Playback final
{
public:
	// startMs와 durationMs는 타임라인 구간이며 sourceStartMs와 sourcePlayMs는 원본 클립 구간이다.
	struct CLIP final
	{
		string id, label, memberId, clipName;
		uint32_t startMs = 0u, durationMs = 0u, sourceStartMs = 0u, sourcePlayMs = 0u;
		float playRate = 1.f;
		bool loop = false;
		bool muted = false;
	};

	static bool Read_ClipMetadata(
		const shared_ptr<Engine::CModel>& model, const string& name, uint32_t& index, float& duration, float& tickRate);

	// 반환한 포인터는 clips의 원소다. 호출자가 행을 교체하기 전에 사용한다.
	static const CLIP* Find_ActiveClip(span<const CLIP> clips, uint32_t clockMs);
	static const CLIP* Find_PoseClip(span<const CLIP> clips, uint32_t clockMs, bool holdFirstPose);
	static bool Sample_Clip(
		const shared_ptr<Engine::CModel>& model, const CLIP& clip, uint32_t clockMs, string& status);
};

NS_END
