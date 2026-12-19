#pragma once

#include "Client_StdDefines.h"

// 공용 편집 명령과 복사할 값의 전달 계약을 정의하고 도구 간 클립보드 및 복사·붙여넣기 실행을 연결한다.

// Animation 전달체는 자원 정보를 포인터가 아닌 값 멤버로 소유하므로 완전한 struct 정의가 필요하다.
#include "CompositionAnimationResource.h"
#include "CompositionEditTypes.h"

// 도구별 capture/paste/duplicate 구현을 closure로 받는다. 공용 dispatch가 구체 Workbench 헤더를 포함하지 않게 한다.

// 복사한 값을 여러 도구와 clipboard가 같은 수명으로 보유하는 shared_ptr를 사용한다.

// 입력이 편집 명령이 아닌 경우를 nullopt로 표현한다. 없는 명령을 임의 enum 값으로 실행하지 않는다.

NS_BEGIN(Client)

//editor를 기준으로 적용할 수 있는 input 상태를 모아둔 구조체
// WorldObjectTool.cpp의 CWorldObjectTool::Render에서 지역 선언에 쓰고, CompositionEditing.h의 Resolve_CompositionShortcut에서 매개변수로 받는다.
struct COMPOSITION_EDIT_INPUT
{
	bool focused = false, control = false, textInput = false, activeItem = false;
	bool popup = false, dragging = false;
	bool copyPressed = false, pastePressed = false, duplicatePressed = false;
};

// 입력 상태를 읽어 명령 한 개 또는 없음으로 해석하는 순수 함수다. 실제 clipboard/문서 변경은 아래 dispatch와 대상 writer가 맡는다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
inline optional<COMPOSITION_EDIT_COMMAND> Resolve_CompositionShortcut(const COMPOSITION_EDIT_INPUT& input)
{
	//단축키 호출 API
	if (!input.focused || !input.control || input.textInput || input.activeItem || input.popup || input.dragging)
	{
		return nullopt;
	}
	if (input.copyPressed)
	{
		return COMPOSITION_EDIT_COMMAND::COPY;
	}
	if (input.pastePressed)
	{
		return COMPOSITION_EDIT_COMMAND::PASTE;
	}
	// 판단 1. 입력 input.duplicatePressed에 대응하는 반환값은 COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION이다. 이 조건을
	// 통과하지 않은 입력에는 nullopt를 사용한다.
	if (input.duplicatePressed)
	{
		return COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
	}
	return nullopt;
}

// 전달 snapshot은 저작 값을 소유한다. 파생 snapshot에 도구나 문서 행의 포인터, preview 객체,
// 오디오 handle 또는 수정 가능한 원본 문서를 보관하면 원본 변경·종료 뒤 붙여넣기의 수명이 깨진다.
struct COMPOSITION_TRANSFER_SNAPSHOT
{
	// COMPOSITION_TRANSFER_SNAPSHOT의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	virtual ~COMPOSITION_TRANSFER_SNAPSHOT() = default;
	// 파생체가 literal 타입 이름을 반환한다. string_view는 그 문자를 소유하지 않으며 snapshot 종류의 설명/검증에 쓰인다.
	virtual string_view Type() const noexcept = 0;
	string label;
};
inline constexpr char COMPOSITION_RESOURCE_DRAG_PAYLOAD[] = "COMPOSITION_RESOURCE_V1";

// SequencerTool.cpp의 CSequencerTool::Update_CompositionEdits에서 참조하는 자료형이다.
struct COMPOSITION_ANIMATION_TRANSFER final : COMPOSITION_TRANSFER_SNAPSHOT
{
	// 합성 편집기가 전송한 애니메이션 리소스의 자료 형식을 animation.resource.v1로 식별한다.
	// 가상 호출 경로 · COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	string_view Type() const noexcept override
	{
		return "animation.resource.v1";
	}
	COMPOSITION_ANIMATION_RESOURCE resource;
};

// 공용 Effect 참조는 실제 V1/V2 식별을 유지한다. 붙여넣는 쪽이 anchor나 시간 정책을 지원하지 않으면
// 그 필드를 조용히 버리지 않고 기존 writer의 검증에서 거부해야 한다.
// ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::CaptureEffectResource에서 지역 선언에 쓰는 형식이다.
struct COMPOSITION_EFFECT_ITEM
{
	// World Sequence와 공유하는 종류 식별값은 V1_EFFECT, LEAF, GROUP이다.
	string resourceKind = "V1_EFFECT", resourceId, displayName;
	// startMs는 첫 복사 항목 기준 상대 ms다. durationMs가 0이면 원래 자원 수명을 사용한다.
	uint32_t startMs = 0u, durationMs = 0u;
	array<float, 3> position{}, rotationDegrees{}, scale{1.f, 1.f, 1.f};
	string bone;
	bool followOwner = true;
	bool inheritOwnerRotation = true;
	bool fitToDuration = false;
	bool loopToDuration = false;
};

// WorldObjectTool.cpp의 CWorldObjectTool::Insert_CompositionEffects의 매개변수 형식으로 쓰인다.
struct COMPOSITION_EFFECT_TRANSFER : COMPOSITION_TRANSFER_SNAPSHOT
{
	// 합성 편집기의 이펙트 발생 묶음을 주고받을 때 effect.occurrences.v1 타입 식별값을 제공한다.
	// 가상 호출 경로 · COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	string_view Type() const noexcept override
	{
		return "effect.occurrences.v1";
	}
	vector<COMPOSITION_EFFECT_ITEM> items;
};

// shared_ptr 멤버로만 보유하므로 여기서는 전방 선언이면 충분하다. 내용에 접근하는 구현에서 실제 정의를 포함한다.
struct WORLD_SEQUENCE_OBJECT_BUNDLE;

// WorldObjectTool.cpp의 CWorldObjectTool::Paste_CompositionObject의 매개변수 형식으로 쓰인다.
struct COMPOSITION_WORLD_OBJECT_TRANSFER final : COMPOSITION_TRANSFER_SNAPSHOT
{
	// 월드 오브젝트 묶음 전송을 다른 편집 자료와 구별하도록 world.object.bundle.v1을 반환한다.
	// 가상 호출 경로 · COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	string_view Type() const noexcept override
	{
		return "world.object.bundle.v1";
	}
	shared_ptr<const WORLD_SEQUENCE_OBJECT_BUNDLE> bundle;
	bool selectedMotionsOnly = false;
};

// 편집 UI가 쓰는 process-local clipboard다. raw row pointer 대신 불변 값 snapshot을 보관한다.
// Read가 반환한 shared_ptr의 참조를 장기 보관하지 않는다. Write/Clear가 그 멤버를 교체할 수 있으며 자체 동기화는 없다.
class CCompositionClipboard final
{
public:
	CCompositionClipboard() = default;
	// 편집기들이 같은 드래그 토큰과 복사 대상을 공유하므로 클립보드 객체의 복사로 두 번째 상태를 만들지 않는다.
	CCompositionClipboard(const CCompositionClipboard&) = delete;
	CCompositionClipboard& operator=(const CCompositionClipboard&) = delete;

public:
	// 처음 호출될 때 생성한 함수 지역 CCompositionClipboard 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
	// 호출 위치 · Dispatch_CompositionEdit
	static CCompositionClipboard& Get()
	{
		static CCompositionClipboard clipboard;
		return clipboard;
	}
	// 소유 객체의 m_Value에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CSequencerTool::Render_Toolbar(SequencerTool.cpp)
	const COMPOSITION_TRANSFER& Read() const noexcept
	{
		return m_Value;
	}
	// 대표 호출 위치 · Dispatch_CompositionEdit
	// value의 내용을 m_Value로 이동해 보관한다.
	bool Write(COMPOSITION_TRANSFER value)
	{
		if (!value)
		{
			return false;
		}
		m_Value = std::move(value);
		return true;
	}
	// m_Value이 보유한 객체 참조를 해제한다.
	void Clear() noexcept
	{
		m_Value.reset();
	}

	// drag와 Ctrl+C는 서로 독립이다.
	// 호출 위치 · CompositionResourceTree.cpp의 Offer_CompositionResourceDrag
	uint64_t Begin_Drag(COMPOSITION_TRANSFER value)
	{
		// 판단 1. UI가 새 drag를 시작할 때만 token을 발행하며 drop은 값 사본을 차용한다.
		m_DragValue = std::move(value);
		if (++m_DragToken == 0u)
		{
			++m_DragToken;
		}
		return m_DragToken;
	}
	// 호출 위치 · CompositionResourceTree.cpp의 Offer_CompositionResourceDrag (반환값을 token에 저장)
	// 이 객체에 저장된 m_DragToken 값을 반환한다.
	uint64_t Get_DragToken() const noexcept
	{
		return m_DragToken;
	}
	// 대표 호출 위치 · CompositionResourceTree.cpp의 Offer_CompositionResourceDrag
	// token == m_DragToken일 때 m_DragValue를 반환하고 그렇지 않으면 빈 COMPOSITION_TRANSFER 값으로 응답한다.
	COMPOSITION_TRANSFER Read_Drag(uint64_t token) const noexcept
	{
		return token == m_DragToken ? m_DragValue : COMPOSITION_TRANSFER{};
	}

private:
	COMPOSITION_TRANSFER m_Value;
	COMPOSITION_TRANSFER m_DragValue;
	uint64_t m_DragToken = 0u;

};

// 복사는 소유자가 유효한 snapshot을 만든 뒤에만 공용 clipboard를 교체한다.
// 붙여넣기·복제는 목적지의 기존 writer를 통해 검증하고 commit한다.
// callback은 각 세션의 private 검증/commit 경로를 그대로 호출한다. std::function은 다른 closure를 같은 서명으로 받는 대신 간접 호출과 경우에 따른 할당 비용이 있다.
// status는 실패 이유를 돌려주는 출력 참조다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Execute_CompositionEdit
inline bool Dispatch_CompositionEdit(
	const COMPOSITION_EDIT_COMMAND command,
	const function<COMPOSITION_TRANSFER(string&)>& capture,
	const function<bool(const COMPOSITION_TRANSFER&, string&)>& paste,
	const function<bool(string&)>& duplicate,
	string& status)
{
	// 판단 1. COPY 캡처 실패는 기존 clipboard 값을 유지하고, PASTE의 rollback 책임은 목적지 writer에 있다.
	switch (command)
	{
	case COMPOSITION_EDIT_COMMAND::COPY:
		if (capture)
		{
			auto candidate = capture(status);
			if (candidate)
			{
				return CCompositionClipboard::Get().Write(std::move(candidate));
			}
			return false;
		}
		break;
	case COMPOSITION_EDIT_COMMAND::PASTE:
		if (!CCompositionClipboard::Get().Read())
		{
			status = "Copy a resource or timeline selection first.";
			return false;
		}
		if (paste)
		{
			return paste(CCompositionClipboard::Get().Read(), status);
		}
		break;
	case COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION:
		if (duplicate)
		{
			return duplicate(status);
		}
		break;
	}
	status = "This selection does not support the requested edit.";
	return false;
}
NS_END
