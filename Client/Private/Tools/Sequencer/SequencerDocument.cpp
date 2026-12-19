#include "SequencerDocument.h"
#include "Shared_Macros.h"
#include "CompositionEditing.h"
#include "CompositionSequencerHost.h"

NS_BEGIN(Client)

bool COMPOSITION_SEQUENCER_EDIT::Dispatch_DocumentCommand(ISequencerDocument& document, string& status) const
{
	const auto* command = std::get_if<COMPOSITION_EDIT_COMMAND>(&operation);

	if (!command)
	{
		return false;
	}

	document.Execute_CompositionEdit(*command, status);

	return true;
}

// 기본 세션은 편집을 거절한다. 애니메이션 snapshot만 기존 삽입 경로로 넘기고 실패 시 문서를 보존한다.
bool ISequencerDocument::Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND, string& status)
{
	status = "Select an editable resource or timeline box in this session.";
	return false;
}

bool ISequencerDocument::Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status)
{
	if (const auto animation = std::dynamic_pointer_cast<const COMPOSITION_ANIMATION_TRANSFER>(transfer))
	{
		return Append_CompositionAnimationResource(animation->resource, false, status);
	}

	status = "This session cannot insert the selected resource type.";

	return false;
}

bool ISequencerDocument::Can_AppendCompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE&, bool, string& status) const
{
	status = "The selected action session does not accept physical animation rows.";
	return false;
}

bool ISequencerDocument::Append_CompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE&, bool, string& status)
{
	status = "The selected action session does not accept physical animation rows.";
	return false;
}

NS_END
