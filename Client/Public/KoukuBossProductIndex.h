#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 게시된 encounter의 읽기 전용 목록이다. 레이드 참가자 준비와 편집기의 목록 표시가 같은 파서를 사용한다.
struct KOUKU_BOSS_PRODUCT_INDEX final
{
	// 제품 단계의 ID, 재생할 행동, 단계 종류와 지속 시간을 함께 읽는다. 단계 선택과 타임라인 표시가 동일한 게시 항목을 가리키게 한다.
	struct PRODUCT_STAGE final
	{
		string strStageId;
		string strActionId;
		string strStageKind;
		uint32_t iDurationMs = 0u;
	};

	// 관문·배치 보스·프로필의 소유 범위와 패턴 ID를 함께 보관한다. 표시명만 같은 패턴을 구별하고 해당 행의 로드 오류도 남긴다.
	struct PRODUCT_PATTERN final
	{
		string strGateId = "GATE1";
		string strFolderId;
		string strTargetBossPlacementId;
		string strActorProfileId;
		string strPatternId;
		string strDisplayName;
		string strCategory;
		string strLoadError;
		vector<PRODUCT_STAGE> Stages;
	};

	// 제품 인덱스에서 폴더를 안정적인 폴더 ID로 식별한다. 표시 순서가 바뀌어도 같은 폴더를 다시 찾을 수 있다.
	struct PRODUCT_FOLDER final
	{
		string strFolderId, strGateId, strDisplayName, strTimelinePatternId;
	};
	// 하나의 번들에 포함된 멤버를 ID와 상대 시작 시각으로 연결한다. 각 멤버가 같은 번들 시계에서 언제 시작할지 표현한다.
	struct PRODUCT_BUNDLE_MEMBER final
	{
		string strMemberId, strPatternId, strTargetBossPlacementId, strActorProfileId;
		uint32_t iStartOffsetMs = 0;
	};
	// 번들 하나의 지속 시간과 멤버별 시작 정보를 같은 정의로 보관한다. 소비자가 개별 클립을 하나의 재생 구간으로 복원할 수 있다.
	struct PRODUCT_BUNDLE final
	{
		string strBundleId, strFolderId, strGateId, strDisplayName, strLoadError;
		uint32_t iDurationMs = 0;
		vector<PRODUCT_BUNDLE_MEMBER> Members;
	};
	vector<PRODUCT_PATTERN> patterns;
	vector<string> playOrder;
	vector<PRODUCT_FOLDER> folders;
	vector<PRODUCT_BUNDLE> bundles;
	uint32_t sourceRevision = 0;
};
NS_END
