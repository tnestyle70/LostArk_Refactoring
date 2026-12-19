#pragma once

#include "CompositionEditing.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)
// 독립 창과 시퀀서/Map 임베드가 같은 선택을 읽는다. 창의 포커스와 ID 범위는 표시 위치에 맞춘다.
enum class BOX_DETAIL_HOST
{
	WORKBENCH,
	STANDALONE
};

// 현재 창의 입력을 프레임 종료 시 문서 명령을 실행할 호스트에 돌려준다. Drop은 불변 값 사본이다.
struct BOX_DETAIL_INTERACTION final
{
	bool focused = false;
	COMPOSITION_TRANSFER drop;
};

class IBoxDetailSource
{
	friend class CBoxDetail;

public:
	virtual ~IBoxDetailSource() = default;

protected:
	// 현재 문서의 선택만 표시한다. 위치와 관계없이 선택 ID·편집 임시값·Undo는 같은 소유자에 남는다.
	virtual void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) = 0;
};

class CBoxDetail final
{
public:
	// 호출 시점의 소유자를 잠시 빌리고 행을 그린 뒤 창의 focus/drop을 읽는다. 프레임 사이에 포인터를 저장하지 않는다.
	static void Render(
		IBoxDetailSource& source,
		BOX_DETAIL_HOST host = BOX_DETAIL_HOST::WORKBENCH,
		BOX_DETAIL_INTERACTION* interaction = nullptr);
};
NS_END
