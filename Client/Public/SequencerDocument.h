#pragma once

#include "Client_StdDefines.h"
#include "CompositionEditTypes.h"
#include <ranges>

NS_BEGIN(Client)

// 렌더러가 읽는 박스의 선택 키다. 세 도구가 자신의 트랙/상세 소유자 enum을 그대로 사용한다.
// 모든 문자열은 원본 행이나 도구의 현재 선택을 차용한다. 명령이 문서를 교체하거나 선택을 바꾸기 전에만 쓴다.
// stage가 없는 문서는 빈 stageId로 두며, 같은 이름의 occurrence도 문서·stage가 다르면 별개의 행이다.
template <class Track> struct SEQUENCER_BOX_VIEW final
{
	// boxId에 원소가 있으면 true다.
	bool Has_Box() const noexcept
	{
		return !boxId.empty();
	}

	// 트랙과 박스 ID가 둘 다 일치해야 같은 시퀀서 행으로 판단한다.
	bool Matches(Track rowTrack, string_view rowId) const noexcept
	{
		return track == rowTrack && boxId == rowId;
	}

	// SEQUENCER_BOX_VIEW의 track·boxId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const SEQUENCER_BOX_VIEW&) const = default;
	Track track;
	string_view boxId;
	string_view documentId;
	string_view stageId;

	// 이미 선택한 트랙의 typed 행에서 occurrence를 찾는다. 행 vector의 수명과 반환 iterator의 수명은 같다.
	template <class Rows, class Id> auto Find_Row(Rows& rows, Id id) const
	{
		return std::ranges::find(rows, boxId, id);
	}
};

// 시퀀서가 선택한 문서의 편집기에 보내는 쓰기 명령이다. 각 구현이 stable ID 조회와 검증,
// Undo, 문서 교체를 담당한다. Insert는 행 참조가 해제된 뒤 불변 리소스 사본을 받는다.
class ISequencerDocument
{
public:
	// ISequencerDocument의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	virtual ~ISequencerDocument() = default;
	// 지원하지 않는 명령은 false와 상태 문구를 반환한다. shell이 임의로 원본 문서를 고치는 fallback은 없다.
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Update_CompositionEdits
	virtual bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND, string& status);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Update_CompositionEdits (transfer에 frame.drop 전달)
	// 입력 status와 false를 Append_CompositionAnimationResource에 전달한다.
	virtual bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status);
	// 호출 위치 · SequencerAnimationBrowser.cpp의 CSequencerAnimationBrowser::Render
	// 액션 세션 기본 구현은 실제 애니메이션 리소스 행 추가 요청을 거절한다. status에 이유를 적고 false를 반환한다.
	virtual bool Can_AppendCompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE&, bool, string& status) const;
	// 대표 호출 위치 · ISequencerDocument::Insert_CompositionTransfer
	// 실제 애니메이션 행 삽입을 지원하지 않는 기본 세션은 문서를 변경하지 않고 status에 거절 이유를 적은 뒤 false를 반환한다.
	virtual bool Append_CompositionAnimationResource(const COMPOSITION_ANIMATION_RESOURCE&, bool, string& status);
};

NS_END
