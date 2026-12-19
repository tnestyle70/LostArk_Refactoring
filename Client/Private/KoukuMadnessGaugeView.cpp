#include "KoukuMadnessGaugeView.h"
#include "Client_StdDefines.h"
#include "Character.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include "Transform.h"
#include "UILayoutRuntime.h"
#include "WorldPlayerNameplateView.h"
#include <locale>

// 호출 위치 · CKoukuMadnessGaugeView::Save_Position
// HUD 설정 파일의 텍스트를 읽고 스트림 오류가 발생하면 실패를 반환한다.
static bool ReadText(const filesystem::path& path, string& text)
{
	ifstream stream(path, ios::binary);

	if (!stream.is_open())
	{
		return false;
	}

	text.assign(istreambuf_iterator<char>(stream), istreambuf_iterator<char>());

	return !stream.bad();
}

// 대표 호출 위치 · CKoukuMadnessGaugeView::Load_Config
// 게이지의 화면 오프셋과 발 기준 거리 설정이 유효한 수치·허용 범위인지 검사한다.
static bool ReadPosition(const Client::DATA_JSON_VALUE& root, float2_t& offset, f32_t& head)
{
	const auto* madness = root.Find("madness");

	// 판단 1. madness의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!madness || !madness->Is_Object())
	{
		return false;
	}

	const auto read = [madness](const char* key, const f32_t fallback, f32_t& out)
	{
		const auto* value = madness->Find(key);

		// 판단 2. value의 멤버 Is_Number에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!value)
		{
			out = fallback;
			return true;
		}

		// 판단 3. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
		if (!value->Is_Number() || !std::isfinite(value->Get_Number()))
		{
			return false;
		}

		out = static_cast<f32_t>(value->Get_Number());
		return std::isfinite(out);
	};

	/* Metres above the feet, which is the transform origin the bar sits on. */
	return read("feetOffsetMeters", 0.f, head) && read("screenOffsetX", 0.f, offset.x) &&
		   read("screenOffsetY", 0.f, offset.y) && std::abs(head) <= 10.f && std::abs(offset.x) <= 1280.f &&
		   std::abs(offset.y) <= 1280.f;
}

// 호출 위치 · CKoukuMadnessGaugeView::Save_Position
// 파싱한 JSON 노드를 타입별로 직렬화해 위치를 바꾼 설정을 파일로 쓸 수 있게 한다.
static void WriteJson(std::ostream& out, const Client::DATA_JSON_VALUE& value, const size_t depth = 0u)
{
	using Client::DATA_JSON_TYPE;

	// 판단 1. 배열은 순서를 유지해 각 원소를, 객체는 키를 이스케이프해 각 값을 재귀적으로 쓴다. 편집한 위치 이외의
	// 숫자·문자열·중첩 구조도 원래 JSON 형식으로 남는다.
	switch (value.Get_Type())
	{
	case DATA_JSON_TYPE::NULL_VALUE:
		out << "null";
		break;
	case DATA_JSON_TYPE::BOOLEAN:
		out << (value.Get_Boolean() ? "true" : "false");
		break;
	case DATA_JSON_TYPE::NUMBER:
		out << std::setprecision(17) << value.Get_Number();
		break;
	case DATA_JSON_TYPE::STRING:
		out << '"' << Client::CDataJson::Escape(value.Get_String()) << '"';
		break;
	case DATA_JSON_TYPE::ARRAY:
		out << '[';
		for (size_t i = 0u; i < value.Get_Array().size(); ++i)
		{
			if (i)
			{
				out << ", ";
			}

			WriteJson(out, value.Get_Array()[i], depth + 1u);
		}
		out << ']';
		break;
	case DATA_JSON_TYPE::OBJECT:
		out << '{';
		{
			bool first = true;

			for (const auto& [key, item] : value.Get_Object())
			{
				out << (first ? "\n" : ",\n") << string((depth + 1u) * 2u, ' ') << '"' << Client::CDataJson::Escape(key)
					<< "\": ";
				WriteJson(out, item, depth + 1u);
				first = false;
			}
		}
		out << '\n' << string(depth * 2u, ' ') << '}';
		break;
	}
}

static constexpr f32_t REF_WIDTH = 1280.f;
static constexpr f32_t REF_HEIGHT = 720.f;
static constexpr f32_t FLASH_DECAY_PER_SECOND = 2.5f;
static const char* const ANCHOR_SLOT = "Madness_Anchor";
static const char* const FILL_SLOT = "Madness_BarFill";
static const char* const FLASH_SLOT = "Madness_BarFlash";
static const char* const STATE_SLOTS[] = {"Madness_State_0", "Madness_State_1", "Madness_State_2"};
static constexpr int32_t STATE_SLOT_COUNT = static_cast<int32_t>(sizeof(STATE_SLOTS) / sizeof(STATE_SLOTS[0]));
/* Every slot the layout document authors; all of them move with the anchor. */
static const char* const MOVING_SLOTS[] = {
	"Madness_BarBg",
	"Madness_BarBase",
	FILL_SLOT,
	FLASH_SLOT,
	"Madness_State_0",
	"Madness_State_1",
	"Madness_State_2",
	"Madness_BarTick",
};

NS_BEGIN(Client)
// 쿠크 광기 게이지 레이아웃을 준비한다. 배치가 유효하지 않을 경우 게이지를 숨긴 상태로 둔다.
// 생성 위치 · CLevel_KoukuSaydonArena::Initialize(Level_KoukuSaydonArena.cpp)에서 이 형식의 소유 객체를 생성한다.
CKoukuMadnessGaugeView::CKoukuMadnessGaugeView(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iGameObjectLevelIndex)
{
	m_pView = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		iGameObjectLevelIndex,
		TEXT("Layer_UI"),
		L"UI/KoukuSaydon/MadnessGauge_Layout.json");
	m_pView->Set_AllSlotsVisible(false);
	Capture_SlotOffsets();

	if (FAILED(Load_Config()))
	{
		OutputDebugStringA(
			"[KoukuMadnessGauge] KoukuHudModes.json madness block missing or invalid -- gauge stays hidden.\n");
	}
}

CKoukuMadnessGaugeView::~CKoukuMadnessGaugeView()
{
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_MadnessGauges(Level_KoukuSaydonArena.cpp)
// 서버의 광기 HUD 상태와 대상 캐릭터의 좌표를 기준으로 게이지 표시 여부·단계·위치를 이번 프레임에 반영한다.
void CKoukuMadnessGaugeView::Update(
	const f32_t fTimeDelta, const shared_ptr<CCharacter>& pLocalCharacter, const HUD_KOUKU_GIMMICK_STATE& State)
{
	// 판단 1. 광기 최대값이 없거나 미로·춤 HUD처럼 전용 표시가 있는 단계에서는 머리 위 게이지를 숨긴다. 일반
	// 단계라도 플레이어의 위치를 화면에 투영할 수 있어야 그린다.
	if (!m_bConfigLoaded || !State.isValid || 0u == State.iMadnessMaximum ||
		HUD_KOUKU_HUD_MODE::MAZE == State.eHudMode || HUD_KOUKU_HUD_MODE::DANCE == State.eHudMode ||
		LostArk::Shared::CARD_MAZE_ROLE::NONE != State.eCardMazeRole || nullptr == pLocalCharacter ||
		m_SlotOffsets.empty())
	{
		Hide();
		return;
	}

	const shared_ptr<CTransform> pTransform = pLocalCharacter->Get_Transform();
	CGameInstance& GameInstance = CGameInstance::Get();

	const float4x4_t* const pView = GameInstance.Get_Transform(D3DTS::VIEW);
	const float4x4_t* const pProj = GameInstance.Get_Transform(D3DTS::PROJ);

	if (nullptr == pTransform || nullptr == pView || nullptr == pProj)
	{
		Hide();
		return;
	}

	/* The bar sits at the character's feet, which is the transform origin itself, so it
	stays put no matter what the body above it does: the clown avatar swaps the body for
	its own pre-scale, a Mario stage scales it again, and the map profile plus the F1
	character size multiply the presentation root. The old constant metre offset above
	the origin rode that changing height and drifted up the body. */
	float3_t vFeet{};

	XMStoreFloat3(&vFeet, pTransform->Get_State(STATE::POSITION));
	vFeet.y += m_fFeetOffsetMeters;

	const float2_t vViewport = GameInstance.Get_ViewportSize();
	float2_t vScreen{};

	if (!CWorldPlayerNameplateView::Try_ProjectWorldPosition(vFeet, *pView, *pProj, vViewport, vScreen) ||
		vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		Hide();
		return;
	}

	/* CUILayoutRuntime positions are reference-resolution units; the projection is
	viewport pixels. */
	const f32_t fAnchorX = vScreen.x * (REF_WIDTH / vViewport.x) + m_vScreenOffset.x;
	const f32_t fAnchorY = vScreen.y * (REF_HEIGHT / vViewport.y) + m_vScreenOffset.y;

	for (const SLOT_OFFSET& Offset : m_SlotOffsets)
	{
		m_pView->Set_SlotPosition(Offset.strId, fAnchorX + Offset.fDx, fAnchorY + Offset.fDy);
	}

	const uint32_t iGauge = (std::min)(State.iMadnessGauge, State.iMadnessMaximum);

	/* Authored thresholds are percentages; Server madness uses 10000 units.
	Keep the fill ratio precise and normalize only the discrete state lookup. */
	const uint32_t iGaugePercent = static_cast<uint32_t>(static_cast<uint64_t>(iGauge) * 100u / State.iMadnessMaximum);
	const int32_t iState = Resolve_State(iGaugePercent);

	if (m_bVisible && m_iLastState >= 0 && iState > m_iLastState)
	{
		m_fFlashAlpha = 1.f;
	}

	m_iLastState = iState;

	m_pView->Set_AllSlotsVisible(true);
	m_pView->Set_SlotVisible(ANCHOR_SLOT, false);

	for (int32_t i = 0; i < STATE_SLOT_COUNT; ++i)
	{
		m_pView->Set_SlotVisible(STATE_SLOTS[i], i == iState);
	}

	/* A state past the texture list keeps the last strip (the full red bar at 100). */
	const f32_t fRatio = static_cast<f32_t>(iGauge) / static_cast<f32_t>(State.iMadnessMaximum);

	if (!m_FillTextures.empty())
	{
		const size_t iFillIndex = (std::min)(static_cast<size_t>(iState), m_FillTextures.size() - 1u);

		m_pView->Set_SlotTexture(FILL_SLOT, m_FillTextures[iFillIndex]);
		m_pView->Set_SlotFillRatio(FILL_SLOT, fRatio);
		m_pView->Set_SlotVisible(FILL_SLOT, fRatio > 0.f);
	}
	else
	{
		m_pView->Set_SlotVisible(FILL_SLOT, false);
	}

	m_fFlashAlpha = (std::max)(0.f, m_fFlashAlpha - fTimeDelta * FLASH_DECAY_PER_SECOND);
	m_pView->Set_SlotAlpha(FLASH_SLOT, m_fFlashAlpha);
	m_pView->Set_SlotVisible(FLASH_SLOT, m_fFlashAlpha > 0.f);

	m_bVisible = true;
	m_pView->Update(fTimeDelta);
}

// 모든 게이지 슬롯을 숨기고 직전 상태·점멸값을 초기화한다.
void CKoukuMadnessGaugeView::Hide()
{
	if (!m_bVisible)
	{
		return;
	}

	m_pView->Set_AllSlotsVisible(false);
	m_bVisible = false;
	m_iLastState = -1;
	m_fFlashAlpha = 0.f;
}

// 화면 오프셋과 발 기준 거리 두 값을 각각의 출력 인수로 복사한다.
void CKoukuMadnessGaugeView::Get_Position(float2_t& screenOffset, f32_t& feetOffsetMeters) const
{
	screenOffset = m_vScreenOffset;
	feetOffsetMeters = m_fFeetOffsetMeters;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Set_MadnessGaugePosition(Level_KoukuSaydonArena.cpp)
// 위치와 거리의 유효성을 검사하고 허용되는 값만 게이지 설정에 반영한다.
bool_t CKoukuMadnessGaugeView::Set_Position(const float2_t& offset, const f32_t head)
{
	// 판단 1. offset.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(head) || std::abs(offset.x) > 1280.f ||
		std::abs(offset.y) > 1280.f || std::abs(head) > 10.f)
	{
		return false;
	}

	m_vScreenOffset = offset;
	m_fFeetOffsetMeters = head;

	return true;
}

// 현재 표시 위치를 JSON에 반영하고 교체 실패 시 복구할 수 있도록 기존 파일을 보관한다.
bool_t CKoukuMadnessGaugeView::Save_Position(string& status)
{
	const filesystem::path path = CProjectDataRoot::Resolve(L"UI/KoukuSaydon/KoukuHudModes.json");
	const filesystem::path lockPath = path.wstring() + L".madness-position.lock";
	const HANDLE lock = CreateFileW(
		lockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		0u,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
		nullptr);

	if (lock == INVALID_HANDLE_VALUE)
	{
		status = "HUD position save is already in progress.";
		return false;
	}

	// 광기 게이지 위치를 저장하는 동안 잠금 핸들을 보관한다. 파일을 읽거나 검증하다가 반환해도 블록을 벗어날 때 핸들을 닫는다.
	struct LOCK_GUARD
	{
		HANDLE handle;
		~LOCK_GUARD()
		{
			CloseHandle(handle);
		}
	} guard{lock};
	string before, error;
	DATA_JSON_VALUE root;
	float2_t savedOffset{};
	f32_t savedFeet = 0.f;

	if (!ReadText(path, before) || !CDataJson::Parse(before, root, error) ||
		!ReadPosition(root, savedOffset, savedFeet))
	{
		status = "HUD configuration could not be read; disk and preview preserved. " + error;
		return false;
	}

	const bool changedX = m_vScreenOffset.x != m_vSavedScreenOffset.x;
	const bool changedY = m_vScreenOffset.y != m_vSavedScreenOffset.y;
	const bool changedFeet = m_fFeetOffsetMeters != m_fSavedFeetOffsetMeters;

	if ((changedX && savedOffset.x != m_vSavedScreenOffset.x) ||
		(changedY && savedOffset.y != m_vSavedScreenOffset.y) || (changedFeet && savedFeet != m_fSavedFeetOffsetMeters))
	{
		status =
			"Edited position field changed on disk. Reload saved position before saving; current preview preserved.";
		return false;
	}

	if (!changedX && !changedY && !changedFeet)
	{
		m_vScreenOffset = m_vSavedScreenOffset = savedOffset;
		m_fFeetOffsetMeters = m_fSavedFeetOffsetMeters = savedFeet;
		status = "No position edits; refreshed position from disk.";
		return true;
	}

	// Merge only edited fields into the latest document, including independent axis edits.
	auto fields = root.Get_Object();
	auto madness = fields.at("madness").Get_Object();

	if (changedX)
	{
		madness["screenOffsetX"] = DATA_JSON_VALUE::Number(m_vScreenOffset.x);
	}

	if (changedY)
	{
		madness["screenOffsetY"] = DATA_JSON_VALUE::Number(m_vScreenOffset.y);
	}

	if (changedFeet)
	{
		madness["feetOffsetMeters"] = DATA_JSON_VALUE::Number(m_fFeetOffsetMeters);
	}

	fields["madness"] = DATA_JSON_VALUE::Object(std::move(madness));
	ostringstream serialized;
	serialized.imbue(std::locale::classic());
	WriteJson(serialized, DATA_JSON_VALUE::Object(std::move(fields)));

	const string after = serialized.str() + "\n";
	DATA_JSON_VALUE verified;

	// 판단 1. stream.write도 after를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(after, verified, error) || !ReadPosition(verified, savedOffset, savedFeet))
	{
		status = "Position serialization rejected; disk and preview preserved.";
		return false;
	}

	const auto suffix = std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
	const filesystem::path temporary = path.wstring() + L".tmp." + suffix;
	const filesystem::path backup = path.wstring() + L".backup." + suffix;
	{
		ofstream stream(temporary, ios::binary | ios::trunc);
		stream.write(after.data(), static_cast<std::streamsize>(after.size()));
		stream.flush();

		if (!stream.good())
		{
			status = "Position temporary write failed; source preserved.";
			return false;
		}
	}
	string current;

	if (!ReadText(temporary, current) || current != after || !ReadText(path, current) || current != before)
	{
		DeleteFileW(temporary.c_str());
		status = "HUD source changed during save; disk and preview preserved.";
		return false;
	}

	if (!ReplaceFileW(path.c_str(), temporary.c_str(), backup.c_str(), 0u, nullptr, nullptr))
	{
		DeleteFileW(temporary.c_str());
		status = "Position atomic replace failed; backup preserved at " + backup.string();
		return false;
	}

	string displaced;

	if (!ReadText(backup, displaced) || displaced != before)
	{
		if (ReadText(path, current) && current == after)
		{
			const filesystem::path recovery = path.wstring() + L".conflict." + suffix;
			(void)ReplaceFileW(path.c_str(), backup.c_str(), recovery.c_str(), 0u, nullptr, nullptr);
		}

		status = "Concurrent HUD save detected; recovery files preserved beside the source. Reload before retrying.";
		return false;
	}

	m_vScreenOffset = m_vSavedScreenOffset = savedOffset;
	m_fFeetOffsetMeters = m_fSavedFeetOffsetMeters = savedFeet;
	status = "Saved madness position. Backup: " + backup.string();

	return true;
}

// 설정 파일에서 표시 위치를 다시 읽어 실행 중인 게이지에 적용한다.
bool_t CKoukuMadnessGaugeView::Reload_Position(string& status)
{
	if (FAILED(Load_Config()))
	{
		status = "Invalid HUD configuration; current preview preserved.";
		return false;
	}

	status = "Reloaded saved madness position.";

	return true;
}

// KoukuHudModes.json을 읽어 광기 게이지 임계값·슬롯·표시 위치를 준비한다.
HRESULT CKoukuMadnessGaugeView::Load_Config()
{
	const filesystem::path DataPath = CProjectDataRoot::Resolve(L"UI/KoukuSaydon/KoukuHudModes.json");
	ifstream Stream(DataPath, ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!Stream.is_open())
	{
		return E_FAIL;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		return E_FAIL;
	}

	const DATA_JSON_VALUE* pMadness = Root.Find("madness");

	// 판단 3. pMadness의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pMadness || !pMadness->Is_Object())
	{
		return E_FAIL;
	}

	vector<uint32_t> Thresholds;

	// 판단 4. pThresholds의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
	if (const DATA_JSON_VALUE* pThresholds = pMadness->Find("stateThresholds");
		nullptr != pThresholds && pThresholds->Is_Array())
	{
		// 판단 4-1. Thresholds에 넣을 값은 pThresholds->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& Value : pThresholds->Get_Array())
		{
			// 판단 4-1-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 Value의 JSON 형식을 먼저 확인한다.
			if (!Value.Is_Number() || Value.Get_Number() < 0.0)
			{
				return E_FAIL;
			}

			Thresholds.push_back(static_cast<uint32_t>(Value.Get_Number()));
		}
	}

	if (Thresholds.empty() || !std::is_sorted(Thresholds.begin(), Thresholds.end()))
	{
		return E_FAIL;
	}

	vector<string> FillTextures;

	if (const DATA_JSON_VALUE* pFills = pMadness->Find("fillTextureByState"); nullptr != pFills && pFills->Is_Array())
	{
		// 판단 5. FillTextures에 넣을 값은 pFills->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& Value : pFills->Get_Array())
		{
			// 판단 5-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Value의 JSON 형식을 먼저 확인한다.
			if (!Value.Is_String() || Value.Get_String().empty())
			{
				return E_FAIL;
			}

			FillTextures.push_back(Value.Get_String());
		}
	}

	f32_t fFeetOffset = 0.f;
	float2_t screenOffset{};

	if (!ReadPosition(Root, screenOffset, fFeetOffset))
	{
		return E_FAIL;
	}

	/* Commit only after every field validated so a bad file leaves the previous
	(empty, hidden) configuration untouched. */
	m_Thresholds = std::move(Thresholds);
	m_FillTextures = std::move(FillTextures);
	m_fFeetOffsetMeters = m_fSavedFeetOffsetMeters = fFeetOffset;
	m_vScreenOffset = m_vSavedScreenOffset = screenOffset;
	m_bConfigLoaded = true;

	return S_OK;
}

// HUD 슬롯의 기준 위치를 보관해 게이지를 옮길 때 슬롯 간 상대 간격을 유지한다.
void CKoukuMadnessGaugeView::Capture_SlotOffsets()
{
	f32_t fW = 0.f, fH = 0.f;

	if (!m_pView->Get_SlotRect(ANCHOR_SLOT, m_fAnchorX, m_fAnchorY, fW, fH))
	{
		return;
	}

	// 판단 1. m_SlotOffsets에 넣을 값은 MOVING_SLOTS의 각 항목에서 가져온다.
	for (const char* pSlotId : MOVING_SLOTS)
	{
		f32_t fX = 0.f, fY = 0.f;

		// 판단 1-1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(pSlotId, fX, fY, fW, fH))
		{
			continue;
		}

		SLOT_OFFSET Offset{};
		Offset.strId = pSlotId;
		Offset.fDx = fX - m_fAnchorX;
		Offset.fDy = fY - m_fAnchorY;
		m_SlotOffsets.push_back(std::move(Offset));
	}
}

// 호출 위치 · CKoukuMadnessGaugeView::Update
int32_t CKoukuMadnessGaugeView::Resolve_State(const uint32_t iGauge) const
{
	// 판단 1. 현재 광기 수치가 넘은 임계값 수를 세고 표시 가능한 마지막 슬롯 번호로 제한한다.
	int32_t iState = 0;

	for (const uint32_t iThreshold : m_Thresholds)
	{
		if (iGauge >= iThreshold)
		{
			++iState;
		}
	}

	return (std::min)(iState, STATE_SLOT_COUNT - 1);
}

NS_END
