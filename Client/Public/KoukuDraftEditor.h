#pragma once

#include "Client_StdDefines.h"

#include "KoukuSaydonCompositionDocument.h"

NS_BEGIN(Client)

// 패턴과 독립 Sequence 세션마다 한 인스턴스를 갖는다. 읽는 쪽은 const 문서만 빌리고,
// 쓰기는 검증된 후보, 성공한 디스크 읽기, 검증된 이력 복원 중 하나를 통해서만 일어난다.
class CKoukuDraftEditor final
{
public:
	explicit CKoukuDraftEditor(std::filesystem::path Path);

public:
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Read() const noexcept { return m_Draft; }
	const KOUKU_SAYDON_ACTION_REFERENCE_SET& References() const noexcept { return m_ResourceReferences; }
	const CKoukuSaydonCompositionDocument& Source() const noexcept { return m_Document; }
	bool_t Has_Draft() const noexcept { return m_bHasDraft; }
	bool_t Is_Dirty() const noexcept { return m_bDirty; }
	uint64_t Generation() const noexcept { return m_iGeneration; }

	bool_t Reload(string& strStatus);
	bool_t Save(KOUKU_SAYDON_COMPOSITION_DOCUMENT& Candidate, bool_t& bMerged, string& strStatus);
	bool_t Prepare_Candidate(KOUKU_SAYDON_COMPOSITION_DOCUMENT& Candidate, string& strStatus) const;

	// 호출자는 후보와 기존 문서를 검증하고 선택·외부 World 이력까지 확보한 후 교체한다.
	void Commit_Edit(KOUKU_SAYDON_COMPOSITION_DOCUMENT&& Candidate);
	void Restore_History(KOUKU_SAYDON_COMPOSITION_DOCUMENT&& Candidate);
	// 외부 World 편집도 이 시간축의 drag·preview를 무효화하지만 이 JSON의 dirty에는 관여하지 않는다.
	void Notify_WorldChanged() noexcept;

private:
	void Adopt_SavedDocument();

private:
	CKoukuSaydonCompositionDocument m_Document;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT m_Draft;
	KOUKU_SAYDON_ACTION_REFERENCE_SET m_ResourceReferences;
	uint64_t m_iGeneration = 0;
	bool_t m_bHasDraft = false;
	bool_t m_bDirty = false;
};
NS_END
