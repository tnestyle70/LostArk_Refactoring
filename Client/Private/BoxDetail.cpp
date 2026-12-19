#include "CompositionEditing.h"
#include "Client_StdDefines.h"
#include "BoxDetail.h"
#include "CompositionResourceTree.h"
#include "imgui.h"

NS_BEGIN(Client)
void CBoxDetail::Render(IBoxDetailSource& source, BOX_DETAIL_HOST host, BOX_DETAIL_INTERACTION* interaction)
{
	source.Render_SelectedBoxDetail(host);

	if (interaction)
	{
		interaction->focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		interaction->drop = Accept_CompositionResourceDropInWindow();
	}
}
NS_END
