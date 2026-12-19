#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 값 snapshot만 저장한다. 저장 baseline, 파일 freshness, runtime 자원은 각 편집기 owner가 별도로 관리한다.
// State는 값 자체 또는 수정 불가능한 문서를 가리키는 shared_ptr처럼 안전하게 보관할 수 있는 타입이어야 한다.
template <class State> class CEditorUndoHistory final
{
public:
	// 한 drag/편집 동작의 최초 before만 보관한다.
	void Begin(State before)
	{
		// 판단 1. 이미 pending이면 중간 프레임의 Begin으로 시작점을 덮지 않는다.
		if (!m_Pending)
		{
			m_Pending = std::move(before);
		}
	}
	// owner의 same 비교로 실질 문서 변경을 판단한다. 같으면 pending만 닫고 기존 redo는 유지한다.
	// 변경이 있으면 undo에 쌓고 오래된 기록부터 제거하며 새 분기와 양립하지 않는 redo는 비운다.
	template <class EqualValues> bool Commit(State after, EqualValues same)
	{
		if (!m_Pending)
		{
			return false;
		}
		// 판단 1. 편집 전후가 같으면 되돌리기 항목을 추가하지 않는다. 같은 값만 쌓여 유효한 편집 이력이 밀려나는 것을 막는다.
		if (same(*m_Pending, after))
		{
			m_Pending.reset();
			return false;
		}
		ENTRY entry{*m_Pending, std::move(after)};
		m_Undo.push_back(std::move(entry));
		if (m_Undo.size() > m_Limit)
		{
			m_Undo.erase(m_Undo.begin());
		}
		m_Redo.clear();
		m_Pending.reset();
		return true;
	}
	// 편집 중 기록만 취소한다. 이미 바뀐 owner 문서까지 되돌리지는 않는다.
	void Cancel()
	{
		m_Pending.reset();
	}
	// 새 문서 등에서 pending/undo/redo를 모두 버린다. owner의 문서나 저장 파일은 직접 건드리지 않는다.
	void Clear()
	{
		m_Pending.reset();
		m_Undo.clear();
		m_Redo.clear();
	}
	// m_Pending.has_value에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_Pending() const
	{
		return m_Pending.has_value();
	}
	// 미완료 gesture가 있으면 과거 기록으로 이동하지 않는다.
	// 호출 위치 · CEditorUndoHistory::Undo
	bool Can_Undo() const
	{
		return !m_Pending && !m_Undo.empty();
	}
	// 호출 위치 · CEditorUndoHistory::Redo
	// m_Pending, m_Redo.empty()가 거짓일 때만 true다.
	bool Can_Redo() const
	{
		return !m_Pending && !m_Redo.empty();
	}
	// m_Undo.size에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	size_t Count_Undo() const
	{
		return m_Undo.size();
	}
	// m_Redo.size에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	size_t Count_Redo() const
	{
		return m_Redo.size();
	}

	// 편집기는 복원 중에만 이 값을 읽는다. 이력을 이동하거나 초기화하면 포인터가 무효가 된다.
	struct ENTRY
	{
		State before, after;
	};

	// 실제 문서를 바꾸기 전에 기록을 받을 공간을 확보한다.
	const ENTRY* Prepare_Undo()
	{
		// 판단 1. 복원이 실패하면 기존 기록은 그대로 남는다.
		if (!Can_Undo())
		{
			return nullptr;
		}

		m_Redo.reserve(m_Redo.size() + 1u);
		return &m_Undo.back();
	}

	const ENTRY* Prepare_Redo()
	{
		if (!Can_Redo())
		{
			return nullptr;
		}

		m_Undo.reserve(m_Undo.size() + 1u);
		return &m_Redo.back();
	}

	// 준비한 기록으로 문서를 복원한 호출자만 같은 프레임 안에서 이동을 확정한다.
	void Finish_Undo()
	{
		m_Redo.push_back(std::move(m_Undo.back()));
		m_Undo.pop_back();
	}

	void Finish_Redo()
	{
		m_Undo.push_back(std::move(m_Redo.back()));
		m_Redo.pop_back();
	}

	// 콜백을 사용하는 기존 편집기도 같은 준비와 확정 절차를 거친다.
	template <class Apply> bool Undo(Apply apply)
	{
		const ENTRY* entry = Prepare_Undo();
		if (!entry || !Apply_Target(apply, entry->before, entry->after))
		{
			return false;
		}

		Finish_Undo();
		return true;
	}

	template <class Apply> bool Redo(Apply apply)
	{
		const ENTRY* entry = Prepare_Redo();
		if (!entry || !Apply_Target(apply, entry->after, entry->before))
		{
			return false;
		}

		Finish_Redo();
		return true;
	}

private:
	// 대표 호출 위치 · CEditorUndoHistory::Undo
	template <class Apply> static bool Apply_Target(Apply& apply, const State& target, const State& expectedCurrent)
	{
		// 판단 1. 여러 owner를 복원하는 callback에는 기록된 반대편 endpoint를 기대 상태로 함께 전달할 수 있다.
		// 이 값은 현재 문서를 새로 읽은 값이 아니며, 각 owner가 실제 상태와 대조할 CAS 기준이다.
		if constexpr (std::is_invocable_r_v<bool, Apply&, const State&, const State&>)
		{
			return apply(target, expectedCurrent);
		}
		else
		{
			return apply(target);
		}
	}

	size_t m_Limit;
	optional<State> m_Pending;
	vector<ENTRY> m_Undo, m_Redo;

public:
	// 각 Workbench/WorldObjectTool 등이 소유하는 bounded history다. 보관 한도 0은 1로 올린다. 내부 lock은 없다.
	explicit CEditorUndoHistory(size_t limit = 64u) : m_Limit((std::max)(size_t{1}, limit))
	{
	}
};
NS_END
