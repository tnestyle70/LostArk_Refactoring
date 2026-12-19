// 실제 편집기 함수에 검증 가능한 문서·writer 대역을 연결한다. GPU와 레벨을 준비할 필요가 없다.
#include "CompositionEditing.h"
#include "../../Build/Tool_Defines.h"
#include "CompositionWorkbenchTypes.h"
#include "CompositionSequencerHost.h"
#include "SequencerDocument.h"

using namespace Client;

class CWorldObjectTool
{
public:
	enum class BOX_KIND
	{
		TRANSFORM,
		ANIMATION,
		EFFECT,
		COLLIDER,
		STAGE,
		NONE
	};
	enum class DUPLICATED
	{
		NONE,
		MOTION,
		ANIMATION,
		EFFECT,
		COLLIDER
	};

	struct HISTORY_SCOPE
	{
		explicit HISTORY_SCOPE(CWorldObjectTool&)
		{
		}
	};
	// 선택 명령 시험에서 인스턴스가 참조할 템플릿 ID만 보관한다. 문서 조회의 연결을 실제 저작 데이터 없이 재현한다.
	struct INSTANCE
	{
		string templateId = "motion";
	};
	struct TEMPLATE
	{
	};
	// 자원에서 가리키는 시퀀스 인스턴스 ID를 보관한다. 선택 명령이 자원에서 실제 재생 대상으로 이어지는지 검사한다.
	struct RESOURCE
	{
		string sequenceInstanceId;
	};
	// 선택 시험이 읽는 인스턴스·모션·자원을 같은 문서 대역에 둔다. 관계를 따라 조회하는 코드를 제품 편집기 없이 실행할 수 있다.
	struct DOCUMENT
	{
		RESOURCE* Find_ObjectResource(const string&)
		{
			return &resource;
		}
		INSTANCE* Find_Instance(const string& id)
		{
			return id == "instance" ? &instance : nullptr;
		}
		TEMPLATE* Find_Template(const string& id)
		{
			return id == "motion" ? &motion : nullptr;
		}
		INSTANCE instance;
		TEMPLATE motion;
		RESOURCE resource;
	} m_Document;
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION, string&);
	void Play_Preview()
	{
		m_Playing = true;
	}
	void Stop_Preview()
	{
		m_Playing = false;
	}
	bool Remove_TimelineBox(TEMPLATE&, BOX_KIND, size_t index)
	{
		removed = index;
		return true;
	}

	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND, string&);
	bool Duplicate_TimelineBox(TEMPLATE&, bool animation, size_t row)
	{
		assert(row == (animation ? 3u : 5u));
		result = animation ? DUPLICATED::ANIMATION : DUPLICATED::EFFECT;

		return true;
	}
	bool Duplicate_ColliderTrack(TEMPLATE&, size_t row)
	{
		assert(row == 9u);
		result = DUPLICATED::COLLIDER;

		return true;
	}
	COMPOSITION_TRANSFER Capture_CompositionObject(const string&, const string&, string&)
	{
		return std::make_shared<COMPOSITION_WORLD_OBJECT_TRANSFER>();
	}
	bool Paste_CompositionObject(const COMPOSITION_WORLD_OBJECT_TRANSFER&, bool duplicate, string&)
	{
		assert(duplicate);
		result = DUPLICATED::MOTION;

		return true;
	}
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER&, string&)
	{
		return false;
	}

	BOX_KIND m_SelectedBoxKind = BOX_KIND::NONE;
	bool m_Ready = true, m_PublishProcess = false, m_CompositionResourceFocused = false;
	bool m_NativeResourceSelected = false;
	string m_SelectedInstance = "instance", m_SelectedObject = "object", m_SelectedFolder, m_Status;
	set<string> m_SelectedResources = {"object"};
	size_t m_SelectedAnimationRow = 3u, m_SelectedEffectRow = 5u, m_SelectedColliderRow = 9u;
	DUPLICATED result = DUPLICATED::NONE;
	bool m_Playing = false, m_PreviewPreparationPending = false;
	float m_ClockMs = 0.f;
	size_t removed = 0;
};

class CAnimationTargetService
{
public:
	static string Resolve_AssetName()
	{
		return {};
	}
	static int Resolve_TargetGeneration()
	{
		return 0;
	}
};

class CEffectAuthoringSequencer
{
public:
	enum class TRACK_KIND
	{
		EFFECT,
		SCREEN_POST,
		CAMERA
	};
	TRACK_KIND m_SelectedTrack = TRACK_KIND::EFFECT;
	// 선택 결과가 미리보기의 어느 밀리초에서 시작하는지 기억한다. 명령 처리 결과를 실제 재생기를 띄우지 않고 비교한다.
	struct PREVIEW
	{
		unsigned previewStartMs = 12;
	};
	unsigned DurationMs() const
	{
		return 40;
	}
	bool Is_ElementPreview() const
	{
		return m_Transient.has_value();
	}
	bool Play()
	{
		m_Active = true;
		return true;
	}
	void Stop()
	{
		m_Active = false;
		m_Transient.reset();
	}
	bool Remove_SelectedRow()
	{
		++writes;
		return true;
	}
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION, string&);

	void Select_TimelineRow(TRACK_KIND, const string&);
	void Select_EffectPreviewBox() noexcept;
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND, string&);
	bool Has_PendingBoxEdit() const
	{
		return pending;
	}
	COMPOSITION_TRANSFER Capture_CompositionSelection(string&)
	{
		++writes;
		return std::make_shared<COMPOSITION_EFFECT_TRANSFER>();
	}
	bool Duplicate_SelectedRow()
	{
		++writes;
		return true;
	}
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER&, string&)
	{
		++writes;
		return true;
	}
	optional<PREVIEW> m_Transient;
	bool m_Active = false;
	double m_ClockMs = 0.0;
	string m_Status, m_AssetName, m_SelectedRowId, m_SelectedEffect, m_SelectedCamera;
	bool m_ModelRoot = false, m_bEffectPreviewSelected = false, m_BoxDetailOpen = false;
	int m_InventoryGeneration = 0;
	bool pending = false;
	unsigned writes = 0;
};

// @PRODUCTION_SELECTION_COMMANDS@

void Check_WorldDuplicate()
{
	using BOX = CWorldObjectTool::BOX_KIND;
	using RESULT = CWorldObjectTool::DUPLICATED;
	constexpr auto duplicate = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
	CWorldObjectTool editor;
	string status;

	for (const auto& [box, expected] :
		 {pair{BOX::NONE, RESULT::MOTION},
		  {BOX::ANIMATION, RESULT::ANIMATION},
		  {BOX::EFFECT, RESULT::EFFECT},
		  {BOX::COLLIDER, RESULT::COLLIDER},
		  {BOX::TRANSFORM, RESULT::NONE},
		  {BOX::STAGE, RESULT::NONE}})
	{
		editor.m_SelectedBoxKind = box;
		editor.result = RESULT::NONE;
		assert(editor.Execute_CompositionEdit(duplicate, status) == (expected != RESULT::NONE));
		assert(editor.result == expected);
	}

	editor.m_SelectedBoxKind = BOX::EFFECT;
	editor.m_SelectedInstance.clear();
	assert(!editor.Execute_CompositionEdit(duplicate, status) && editor.result == RESULT::NONE);
	editor.m_SelectedInstance = "instance";
	editor.m_CompositionResourceFocused = true;
	assert(!editor.Execute_CompositionEdit(duplicate, status) && editor.result == RESULT::NONE);
	editor.m_CompositionResourceFocused = false;
	editor.m_NativeResourceSelected = true;
	editor.m_SelectedBoxKind = BOX::NONE;
	assert(!editor.Execute_CompositionEdit(duplicate, status) && editor.result == RESULT::NONE);
}

void Check_EffectPreview()
{
	using TRACK = CEffectAuthoringSequencer::TRACK_KIND;
	constexpr auto duplicate = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
	constexpr auto copy = COMPOSITION_EDIT_COMMAND::COPY;
	CEffectAuthoringSequencer editor;
	string status;

	editor.Select_TimelineRow(TRACK::EFFECT, "effect.preview");
	assert(editor.Execute_CompositionEdit(copy, status) && editor.writes == 1u);

	const auto previousClipboard = CCompositionClipboard::Get().Read();
	editor.Select_EffectPreviewBox();
	assert(!editor.m_bEffectPreviewSelected);
	editor.m_Transient.emplace();
	editor.Select_EffectPreviewBox();
	assert(editor.m_bEffectPreviewSelected && editor.m_BoxDetailOpen);
	assert(editor.m_SelectedRowId == "effect.preview");
	assert(!editor.Execute_CompositionEdit(copy, status));
	assert(!editor.Execute_CompositionEdit(duplicate, status));
	assert(editor.writes == 1u && CCompositionClipboard::Get().Read() == previousClipboard);
	editor.Select_TimelineRow(TRACK::EFFECT, "effect.preview");
	assert(!editor.m_bEffectPreviewSelected);
	assert(editor.Execute_CompositionEdit(duplicate, status) && editor.writes == 2u);
	editor.pending = true;
	assert(!editor.Execute_CompositionEdit(duplicate, status) && editor.writes == 2u);
}

void Check_WorkbenchActions()
{
	using ACTION = COMPOSITION_WORKBENCH_ACTION;
	using BOX = CWorldObjectTool::BOX_KIND;
	string status;
	CWorldObjectTool world;

	assert(world.Execute_WorkbenchAction(ACTION::PLAY_PREVIEW, status) && world.m_Playing);
	assert(world.Execute_WorkbenchAction(ACTION::STOP_PREVIEW, status) && !world.m_Playing);
	assert(!world.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status));
	world.m_SelectedBoxKind = BOX::TRANSFORM;
	assert(!world.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status));
	world.m_SelectedBoxKind = BOX::EFFECT;
	assert(world.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status) && world.removed == 5u);
	world.m_Document.resource.sequenceInstanceId = "placed-alias";
	assert(!world.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status));
	world.m_SelectedBoxKind = BOX::ANIMATION;
	assert(world.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status) && world.removed == 3u);
	world.m_SelectedInstance.clear();
	assert(!world.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status));

	CEffectAuthoringSequencer effect;
	effect.m_ClockMs = 40;
	effect.m_Transient.emplace();
	assert(effect.Execute_WorkbenchAction(ACTION::PLAY_PREVIEW, status));
	assert(effect.m_Active && effect.m_ClockMs == 12);
	assert(effect.Execute_WorkbenchAction(ACTION::STOP_PREVIEW, status));
	assert(!effect.m_Active && !effect.m_Transient && effect.m_ClockMs == 0);
	effect.m_ModelRoot = true;
	effect.m_AssetName = "other-owner";
	assert(!effect.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status) && effect.writes == 0u);
	effect.m_ModelRoot = false;
	assert(effect.Execute_WorkbenchAction(ACTION::DELETE_SELECTION, status) && effect.writes == 1u);
}

// 선택·드래그는 캔버스에 남고, 복제의 성공과 거절은 같은 문서 수신자에서 한 번만 결정한다.
class DOCUMENT_COMMAND_FIXTURE final : public ISequencerDocument
{
public:
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status) override
	{
		++calls;
		assert(command == COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION);
		status = allow ? "committed" : "rejected";

		return allow;
	}
	unsigned calls = 0;
	bool allow = false;
};

void Verify_DocumentCommandDispatch()
{
	DOCUMENT_COMMAND_FIXTURE doc;
	COMPOSITION_SEQUENCER_EDIT request;
	string status;

	assert(!request.Dispatch_DocumentCommand(doc, status) && doc.calls == 0);
	request.operation = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
	assert(request.Dispatch_DocumentCommand(doc, status) && doc.calls == 1 && status == "rejected");
	doc.allow = true;
	assert(request.Dispatch_DocumentCommand(doc, status) && doc.calls == 2 && status == "committed");
}

int main()
{
	Verify_DocumentCommandDispatch();
	Check_WorkbenchActions();
	Check_WorldDuplicate();
	Check_EffectPreview();
}
