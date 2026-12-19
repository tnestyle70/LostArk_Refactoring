#pragma once

#include "Client_StdDefines.h"
#include "KoukuAnimationData.h"

NS_BEGIN(Client)

// KOUKU_CINEMATIC_ANIMATION_GROUP가 Keys의 원소로 보관한다. 한 원소에는 strId, iTrackExport 값이 함께 들어간다.
struct KOUKU_CINEMATIC_ANIMATION_KEY final
{
	string strId, strSlot, strStatus, strSourceClip, strNotice;
	uint32_t iTrackExport = 0u;
	double fNativeStartMs = 0.0, fLocalStartMs = 0.0;
	double fSourceInMs = 0.0, fSourceEndOffsetMs = 0.0;
	bool bSourceLoop = false, bSourceReverse = false;
	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE Animation;
};

// KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Append_CinematicGroup의 매개변수 형식으로 쓰인다.
struct KOUKU_CINEMATIC_ANIMATION_GROUP final
{
	string strId, strSceneId, strDisplayName, strSourceScene, strGroupName;
	string strProfileId, strRuntimeProfileId, strModelAssetId, strBindingStatus;
	uint32_t iMatineeExport = 0u, iGroupExport = 0u;
	vector<KOUKU_CINEMATIC_ANIMATION_KEY> Keys;
};

class CKoukuCinematicAnimationCatalog final
{
public:
	// A bad document preserves the previous catalog. A bad key stays visible
	// with its diagnostic and cannot become an authored occurrence.
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_CinematicResources
	static bool Load(vector<KOUKU_CINEMATIC_ANIMATION_GROUP>& groups, string& status);
	static bool Parse(string_view text, vector<KOUKU_CINEMATIC_ANIMATION_GROUP>& groups, string& status);
};
NS_END
