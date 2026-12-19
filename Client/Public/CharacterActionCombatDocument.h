#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// Stable collider/logic/result identities are persisted; stage/projectile
// addresses only describe their current owner in the existing skill document.
// CharacterActionCombatDocument.cpp의 Decode에서 bContact·fAngleDegrees 필드에 값을 기록한다.
// CharacterActionCombatDocument.cpp의 CCharacterActionCombatDocument::Save_Atomic에서 fAngleDegrees·fHeight 값을 읽는다.
struct CHARACTER_ACTION_COMBAT_ROW final
{
	// CHARACTER_ACTION_COMBAT_ROW의 strColliderId·iSkillId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const CHARACTER_ACTION_COMBAT_ROW&) const = default;
	string strColliderId, strLogicId, strResultId, strResultKind;
	uint32_t iSkillId = 0u, iStageIndex = 0u;
	uint32_t iProjectileIndex = UINT32_MAX, iProjectileStartMs = 0u;
	uint32_t iTimeMs = 0u, iRepeatCount = 1u, iRepeatMs = 0u;
	uint32_t iAreaType = 1u, iMaxTargets = 0u, iPushMs = 0u;
	double fRange = 1.0, fAngleDegrees = 0.0, fWidth = 0.0;
	double fHeight = 1.5, fOffset = 0.0, fInner = 0.0, fPushRange = 0.0;
	bool bContact = false;
};

// Owns the existing HitShapes authoring file, never a second combat source.
// Saving uses the exact loaded baseline and preserves unrelated JSON fields.
class CCharacterActionCombatDocument final
{
public:
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class (animationAssetId에 entry.asset 전달)
	bool Reload(string_view animationAssetId, string& outStatus);
	// Workbench-owned v4 mutations.  They only stage the created or retired
	// identity in this owner; Save_Atomic stays the single file writer and
	// still refuses any identity change the Workbench did not ask for here.
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Add_Collider
	bool Insert_CasterHit(
		uint32_t skillId,
		uint32_t stageIndex,
		const CHARACTER_ACTION_COMBAT_ROW& prototypeOrDefaults,
		string& outCreatedColliderId,
		string& outError);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Remove_Collider
	bool Remove_CasterHit(const string& colliderId, string& outError);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Save_Combat
	bool Save_Atomic(const vector<CHARACTER_ACTION_COMBAT_ROW>& rows, string& outStatus);
	// 소유 객체의 m_Rows에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCharacterActionWorkbench::Add_Collider(CharacterActionWorkbench.cpp)
	const vector<CHARACTER_ACTION_COMBAT_ROW>& Get_Rows() const
	{
		return m_Rows;
	}
	// 소유 객체의 m_Path에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const std::filesystem::path& Get_Path() const
	{
		return m_Path;
	}

private:
	std::filesystem::path m_Path;
	string m_Baseline;
	vector<CHARACTER_ACTION_COMBAT_ROW> m_Rows;
};
NS_END
