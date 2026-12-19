// 복구 Camera를 현재 Stage에 연결하고 Camera Tool 열기 요청을 한 번 전달한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "ValtanActionWorkbench.h"
#include "ValtanActionWorkbench_EditSupport.h"
#include "ValtanActionWorkbench_HistoryScope.h"
#include "CameraTool.h"

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client)
// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
// 지정한 카메라 큐를 외부 편집 도구에서 열 요청을 한 번 소비한다.
bool_t CValtanActionWorkbench::Consume_CameraToolOpenRequest(CAMERA_TOOL_OPEN_REQUEST& OutRequest)
{
	if (!m_CameraPanel.openRequested)
	{
		return false;
	}

	OutRequest.strCueId = std::move(m_CameraPanel.cueId);
	m_CameraPanel.openRequested = false;

	return true;
}

// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources
bool CValtanActionWorkbench::Append_RecoveryCameraResource(
	const string& effectId,
	const string& cameraId,
	const string& patternId,
	const string& stageId,
	const uint32_t startMs,
	string& status)
{
	// 판단 1. Catalog 복사본은 CameraTool이, 실제 timeline occurrence는 BalanceTool이 소유한다.
	// 두 draft를 동기 연결하므로 invocation 실패 시 이 명령의 새 Camera 사본만 rollback한다.
	if (!m_pBalanceTool || !m_CameraPanel.pAuthoring || !Can_MutateValtanView(m_eAdmission) || m_Publish.jobId ||
		m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning())
	{
		status = "Camera Append requires an admitted, idle Valtan Stage.";
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW fresh;

	if (!m_pBalanceTool->Get_ValtanAuthoringView(fresh, status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* pattern = nullptr;
	const VALTAN_STAGE_VIEW* stage = nullptr;

	for (const auto* group : {&fresh.Gimmicks, &fresh.Rotation})
	{
		for (const auto& item : *group)
		{
			if (item.strPatternId == patternId)
			{
				pattern = &item;

				for (const auto& value : item.Stages)
				{
					if (value.strStageId == stageId)
					{
						stage = &value;
					}
				}
			}
		}
	}

	if (!pattern || !stage || !pattern->bAuthoringMasterManaged || startMs >= stage->iDurationMs)
	{
		status = "The selected Stage or cursor is no longer available; no Camera was imported.";
		return false;
	}

	HISTORY_SCOPE history(*this);
	string cueId;
	uint32_t durationMs = 0u;

	if (!m_CameraPanel.pAuthoring->Import_RecoveryCamera(
			effectId,
			cameraId,
			patternId,
			stageId,
			stage->iDurationMs - startMs,
			cueId,
			durationMs,
			status))
	{
		return false;
	}

	VALTAN_CAMERA_INVOCATION_VIEW invocation;

	for (uint32_t ordinal = 1u;; ++ordinal)
	{
		invocation.strCameraInvocationId =
			"camera.invocation.recovery." + std::to_string(GetTickCount64()) + "." + std::to_string(ordinal);

		// 판단 2. stage->CameraInvocations의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (std::none_of(
				stage->CameraInvocations.begin(),
				stage->CameraInvocations.end(),
				[&](const auto& value)
				{
					return value.strCameraInvocationId == invocation.strCameraInvocationId;
				}))
		{
			break;
		}
	}

	invocation.strCameraCueId = cueId;
	invocation.strTrigger = "ENTER";
	invocation.strDurationPolicy = "EXPLICIT";
	invocation.iStartOffsetMs = startMs;
	invocation.iDurationMs = durationMs;

	if (!m_pBalanceTool->Upsert_ValtanCameraInvocationDraft(patternId, stageId, invocation, status))
	{
		m_CameraPanel.pAuthoring->Rollback_RecoveryCamera(cueId);
		status += " The new Camera copy was rolled back; previous drafts were preserved.";
		return false;
	}

	Select_Stage(*pattern, *stage, DETAIL_OWNER::CAMERA, invocation.strCameraInvocationId);
	Invalidate_TimelineCache();
	status =
		"Camera copy appended to this Stage. Edit/Save it in Camera Tool, then use Pattern Save / Save & Publish. Original recovery data is unchanged.";
	Refresh_PatternLocalPreviewAfterMutation(pattern, status);

	return true;
}
NS_END
