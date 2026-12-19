// MapTool과 Object Details가 같은 저폴리 생성·비교·저장 입력을 제공한다.
#include "MapModelLowPolyPanel.h"
#include "Client_StdDefines.h"

#ifdef _DEBUG
#include "MapModelLowPolyService.h"
#include "imgui.h"
#include <cmath>

NS_BEGIN(Client)
// 대표 호출 위치 · CMapModelLowPolyPanel::Render_Body
// 파일시스템 경로를 일반 구분자를 쓰는 UTF-8 표현으로 바꿔 경로 문자열을 반환한다.
static string PathLabel(const std::filesystem::path& path)
{
	const auto utf8 = path.generic_u8string();

	return string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}
// CMapModelLowPolyPanel의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
// 생성 위치 · CMapTool::Initialize(MapTool.cpp), CWorldSceneTool::Initialize(WorldSceneTool.cpp)에서 이 형식의 소유 객체를 생성한다.
CMapModelLowPolyPanel::CMapModelLowPolyPanel() = default;

CMapModelLowPolyPanel::~CMapModelLowPolyPanel() = default;

void CMapModelLowPolyPanel::Render(const MAP_MODEL_LOW_POLY_SELECTION& selection)
{
	Render(span<const MAP_MODEL_LOW_POLY_SELECTION>(&selection, 1u), false);
}

void CMapModelLowPolyPanel::Render(span<const MAP_MODEL_LOW_POLY_SELECTION> selections, bool worldAvailable)
{
	// 판단 1. m_Service의 멤버 Get_SelectionGeneration에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Service)
	{
		return;
	}

	const uint64_t before = m_Service->Get_SelectionGeneration();

	m_Service->Select(selections);

	if (before != m_Service->Get_SelectionGeneration())
	{
		// 선택을 바꾼 프레임에는 기존 lease 해제를 먼저 요청한다. owner는 세대/lease를 검증한다.
		m_WorldRequest = MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::RESTORE;
		m_HasWorldRequest = true;
		m_WorldStatus.clear();
	}

	m_Service->Poll();

	if (!m_Service->Get_SelectionStatus().empty())
	{
		ImGui::TextWrapped("%s", m_Service->Get_SelectionStatus().c_str());
	}

	const auto* active = m_Service->Get_ActiveSelection();

	if (!active)
	{
		return;
	}

	ImGui::PushID(this);
	Render_Models();
	ImGui::PopID();
	active = m_Service->Get_ActiveSelection();
	Render_Body(*active, worldAvailable);
}

// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
// m_WorldRequest 값을 인자 output에 기록한다.
bool CMapModelLowPolyPanel::Consume_WorldRequest(MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND& output)
{
	if (!m_HasWorldRequest)
	{
		return false;
	}

	output = m_WorldRequest;
	m_HasWorldRequest = false;

	return true;
}

// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
// output, error를 m_Service->Get_WorldCandidates에 넘긴다.
bool CMapModelLowPolyPanel::Get_WorldCandidates(vector<MAP_MODEL_LOW_POLY_WORLD_CANDIDATE>& output, string& error) const
{
	// 판단 1. m_Service의 멤버 Get_WorldCandidates에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Service)
	{
		error = "Low-poly service is unavailable.";
		return false;
	}

	return m_Service->Get_WorldCandidates(output, error);
}

// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
// 호출자가 넘긴 월드 상태 문자열을 이동해 런타임의 현재 상태로 보관한다.
void CMapModelLowPolyPanel::Set_WorldStatus(string status)
{
	m_WorldStatus = std::move(status);
}

// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
void CMapModelLowPolyPanel::Poll()
{
	if (m_Service)
	{
		m_Service->Poll();
	}
}

// 호출 위치 · MapTool.cpp의 CMapTool::Needs_AuthoringFrame
// 저폴리 모델 서비스가 실행 중인 작업을 보유할 때만 패널을 계속 갱신할 대상으로 표시한다.
bool CMapModelLowPolyPanel::Has_PendingJob() const
{
	return m_Service && m_Service->Is_Busy();
}

// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
void CMapModelLowPolyPanel::Cancel()
{
	m_WorldRequest = MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::RESTORE;
	m_HasWorldRequest = true;
	m_WorldStatus.clear();

	if (m_Service)
	{
		m_Service->Cancel();
	}
}

// 호출 위치 · CMapModelLowPolyPanel::Render_Body
void CMapModelLowPolyPanel::Render_Preview()
{
	if (!m_Service || !m_Service->Get_State().hasCandidate)
	{
		return;
	}

	ImGui::SeparatorText("Geometry comparison");
	ImGui::TextWrapped(
		"Same camera, simplified preview material. Use world comparison to inspect the live materials and lighting when available.");

	const float available = ImGui::GetContentRegionAvail().x;
	const uint32_t width = static_cast<uint32_t>((std::max)(64.f, std::floor((available - 20.f) * .5f)));
	const uint32_t height = static_cast<uint32_t>(std::clamp(float(width) * .8f, 150.f, 320.f));

	// 두 SRV는 서비스의 서로 다른 RT다. 먼저 같은 카메라로 둘 다 그린 뒤 입력을 모아
	// 적용하므로 왼쪽을 drag한 프레임에도 오른쪽만 다른 구도가 되지 않는다.
	m_Service->Set_Preview(false);
	ID3D11ShaderResourceView* const original = m_Service->Render_Preview(width, height);

	m_Service->Set_Preview(true);
	ID3D11ShaderResourceView* const candidate = m_Service->Render_Preview(width, height);
	float orbitX = 0.f, orbitY = 0.f, wheel = 0.f;

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("ModelComparison", 2, ImGuiTableFlags_SizingStretchSame))
	{
		const auto image = [&](const char* label, ID3D11ShaderResourceView* texture)
		{
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(label);

			if (!texture)
			{
				ImGui::TextDisabled("Preview unavailable");
				return;
			}

			const auto id = static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(texture));
			ImGui::Image(ImTextureRef(id), ImVec2(float(width), float(height)));

			if (ImGui::IsItemHovered())
			{
				const ImGuiIO& io = ImGui::GetIO();

				if (ImGui::IsMouseDragging(ImGuiMouseButton_Left))
				{
					orbitX += io.MouseDelta.x;
					orbitY += io.MouseDelta.y;
				}

				wheel += io.MouseWheel;
			}
		};

		image("Original", original);
		image("Candidate", candidate);
		ImGui::EndTable();
	}

	if (orbitX != 0.f || orbitY != 0.f)
	{
		m_Service->Orbit(orbitX, orbitY);
	}

	if (wheel != 0.f)
	{
		m_Service->Zoom(wheel);
	}

	ImGui::TextDisabled("Drag either model to orbit; wheel to zoom both.");
}

// 호출 위치 · CMapModelLowPolyPanel::Render
// 현재 도구 창에 “Selected low-poly models” 항목을 구성해 표시한다.
void CMapModelLowPolyPanel::Render_Models()
{
	const auto& rows = m_Service->Get_ModelStates();

	if (rows.size() <= 1u)
	{
		return;
	}

	size_t placements = 0u, ready = 0u, failed = 0u, saved = 0u;

	for (const auto& row : rows)
	{
		placements += row.targetCount;
		ready += row.state.hasCandidate;
		failed += row.failed;
		saved += row.state.saved;
	}

	ImGui::Text(
		"%zu placements / %zu source models | Ready %zu | Failed %zu | Saved %zu",
		placements,
		rows.size(),
		ready,
		failed,
		saved);
	ImGui::TextWrapped(
		"Each source file is generated once. Select a row to inspect its geometry; world comparison covers the full placement selection.");

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("Selected low-poly models", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableSetupColumn("Source model");
		ImGui::TableSetupColumn("Placements");
		ImGui::TableSetupColumn("State");
		ImGui::TableHeadersRow();

		for (size_t index = 0u; index < rows.size(); ++index)
		{
			const auto& row = rows[index];
			ImGui::PushID(static_cast<int>(index));
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);

			if (ImGui::Selectable(PathLabel(row.sourceModel.filename()).c_str(), index == m_Service->Get_ActiveModel()))
			{
				m_Service->Set_ActiveModel(index);
			}

			ImGui::TableSetColumnIndex(1);
			ImGui::Text("%u", row.targetCount);
			ImGui::TableSetColumnIndex(2);
			ImGui::TextUnformatted(
				row.queued               ? "Queued"
				: row.state.busy         ? "Generating"
				: row.failed             ? "Failed"
				: row.state.saved        ? "Saved"
				: row.state.hasCandidate ? row.state.reduced ? "Candidate ready" : "Original retained (0%)"
										 : "Not generated");

			// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (!row.state.status.empty() && ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", row.state.status.c_str());
			}

			ImGui::PopID();
		}

		ImGui::EndTable();
	}
}

// 대표 호출 위치 · MapTool.cpp의 CMapTool::Initialize
HRESULT CMapModelLowPolyPanel::Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto staged = std::make_unique<CMapModelLowPolyService>();
	const HRESULT result = staged->Initialize(std::move(device), std::move(context));

	if (FAILED(result))
	{
		return result;
	}

	m_Service = std::move(staged);

	return S_OK;
}

// 호출 위치 · CMapModelLowPolyPanel::Render
void CMapModelLowPolyPanel::Render_Body(const MAP_MODEL_LOW_POLY_SELECTION& selection, bool worldAvailable)
{
	// 판단 1. m_Service의 멤버 Get_GeometryBytes에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Service)
	{
		return;
	}

	ImGui::PushID(this);

	// 판단 2. ‘Model low-poly’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (!ImGui::CollapsingHeader("Model low-poly", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::PopID();
		return;
	}

	ImGui::TextWrapped("Model: %s", PathLabel(selection.modelRelativePath).c_str());
	ImGui::TextWrapped("Asset: %s", selection.assetId.c_str());

	if (selection.meshIndex != UINT32_MAX)
	{
		ImGui::Text("Picked mesh: %u | Generate processes the whole model.", selection.meshIndex);
	}
	else
	{
		ImGui::TextDisabled("Generate processes every material section of the selected model.");
	}

	ImGui::TextWrapped(
		"Selection limit: 256 placements / 32 source models. Prepared source + candidate geometry: %.2f / 256 MiB (VB/IB only; textures and render targets excluded).",
		double(m_Service->Get_GeometryBytes()) / (1024. * 1024.));

	const auto& state = m_Service->Get_State();

	// 판단 3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("Counts", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableSetupColumn("Geometry");
		ImGui::TableSetupColumn("Vertices");
		ImGui::TableSetupColumn("Indices");
		ImGui::TableHeadersRow();

		const auto row = [](const char* label, uint64_t vertices, uint64_t indices, bool known)
		{
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(label);
			ImGui::TableSetColumnIndex(1);

			if (known)
			{
				ImGui::Text("%llu", static_cast<unsigned long long>(vertices));
			}
			else
			{
				ImGui::TextDisabled("--");
			}

			ImGui::TableSetColumnIndex(2);

			if (known)
			{
				ImGui::Text("%llu", static_cast<unsigned long long>(indices));
			}
			else
			{
				ImGui::TextDisabled("--");
			}
		};

		row("Loaded base model",
			selection.currentVertexCount,
			selection.currentIndexCount,
			selection.currentVertexCount > 0u && selection.currentIndexCount > 0u);
		row("Original file", state.sourceVertexCount, state.sourceIndexCount, state.sourceIndexCount > 0u);
		row("Candidate", state.vertexCount, state.indexCount, state.hasCandidate);
		ImGui::EndTable();
	}

	static constexpr array<const char*, 3> labels = {"1/2 (50%)", "1/4 (25%)", "1/8 (12.5%)"};
	static constexpr array<float, 3> ratios = {.5f, .25f, .125f};
	ImGui::BeginDisabled(m_Service->Is_Busy());
	ImGui::SetNextItemWidth(180.f);
	ImGui::Combo("Target remaining indices", &m_RatioChoice, labels.data(), static_cast<int>(labels.size()));

	if (ImGui::Button("Generate selected models"))
	{
		// 재생성 전에 소유한 world lease를 같은 프레임에 해제한다. Service의 세대 변경만으로
		// runtime의 shared 후보가 해제되지는 않으므로 owner에 명시 명령을 보낸다.
		m_WorldRequest = MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::RESTORE;
		m_HasWorldRequest = true;
		m_WorldStatus.clear();
		(void)m_Service->Begin_Generate(ratios[static_cast<size_t>(m_RatioChoice)]);
	}

	ImGui::EndDisabled();

	if (m_Service->Is_Busy())
	{
		ImGui::SameLine();

		if (ImGui::Button("Cancel generation"))
		{
			Cancel();
		}

		ImGui::TextDisabled("Generating from the original model...");
	}

	// Generate/Cancel이 같은 프레임에 state를 바꿀 수 있으므로 갱신된 결과를 다시 조회한다.
	const auto& result = m_Service->Get_State();

	if (result.hasCandidate && result.sourceIndexCount > 0u)
	{
		const double indexRatio = double(result.indexCount) / double(result.sourceIndexCount);
		const double vertexRatio =
			result.sourceVertexCount > 0u ? double(result.vertexCount) / double(result.sourceVertexCount) : 0.;

		ImGui::Text("Actual remaining: %.2f%% indices | %.2f%% vertices", indexRatio * 100., vertexRatio * 100.);
		ImGui::Text(
			"Target %.2f%%: %s",
			double(result.targetRatio) * 100.,
			result.targetReached ? "reached" : "not reached (preservation/error limits)");

		if (!result.reduced)
		{
			ImGui::TextDisabled("No geometry reduction was possible with the current constraints.");
		}
	}

	if (!result.meshes.empty() && ImGui::TreeNode("Per-mesh result"))
	{
		for (const auto& mesh : result.meshes)
		{
			ImGui::Text(
				"Mesh %u / material %u: V %llu -> %llu, I %llu -> %llu",
				mesh.meshIndex,
				mesh.materialIndex,
				static_cast<unsigned long long>(mesh.sourceVertexCount),
				static_cast<unsigned long long>(mesh.vertexCount),
				static_cast<unsigned long long>(mesh.sourceIndexCount),
				static_cast<unsigned long long>(mesh.indexCount));

			if (!mesh.status.empty())
			{
				ImGui::TextWrapped("%s", mesh.status.c_str());
			}
		}

		ImGui::TreePop();
	}

	Render_Preview();

	if (worldAvailable)
	{
		ImGui::SeparatorText("Compare in the current world");

		const auto& worldModels = m_Service->Get_ModelStates();
		const bool worldReady = !m_Service->Is_Busy() && !worldModels.empty() &&
								std::all_of(
									worldModels.begin(),
									worldModels.end(),
									[](const auto& row)
									{
										return row.state.hasCandidate && !row.failed;
									});
		const auto request = [&](const char* label, MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND kind)
		{
			if (ImGui::Button(label))
			{
				m_WorldRequest = kind;
				m_HasWorldRequest = true;
			}
		};

		ImGui::BeginDisabled(!worldReady);
		request("World: original", MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::ORIGINAL);
		ImGui::SameLine();
		request("World: candidate", MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::CANDIDATE);
		ImGui::EndDisabled();
		request("Restore world", MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::RESTORE);
		ImGui::SameLine();
		request("Review HLOD", MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::REVIEW_HLOD);
		ImGui::TextWrapped(
			"Original and candidate force the selected geometry at any distance. Live placement materials, lighting and transforms stay with the world.");
		ImGui::TextWrapped(
			"Comparison temporarily changes batching for the selected objects. Its FPS is not the final performance of the saved distance policy. HLOD review restores normal world rendering first.");
		ImGui::TextWrapped(
			"World comparison currently supports static batch placements. Other map objects can still generate, preview here, and save; a mixed selection keeps the world unchanged.");

		if (!m_WorldStatus.empty())
		{
			ImGui::TextWrapped("%s", m_WorldStatus.c_str());
		}
	}

	float lodDistance = result.lodDistanceMeters;
	ImGui::BeginDisabled(m_Service->Is_Busy());
	ImGui::SetNextItemWidth(180.f);

	if (ImGui::DragFloat("Low-poly distance (m)", &lodDistance, 1.f, 1.f, 1000.f, "%.1f", ImGuiSliderFlags_AlwaysClamp))
	{
		m_Service->Set_LodDistance(lodDistance);
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Near: original. Far: candidate, measured from the camera to the original model's bounding sphere surface. Shadows keep the original.");
	ImGui::TextWrapped("This policy applies to all placements that use the same source model.");

	if (m_Service->Get_ModelStates().size() > 1u)
	{
		ImGui::TextWrapped(
			"Each source recipe is saved independently. Conflicts keep that source unchanged; rows show any partial success. Sources with zero reduction are not saved.");
	}

	ImGui::TextWrapped(
		"Leave and re-enter the level, or restart. MapTool Reload alone does not rebuild model prototypes.");

	const auto& models = m_Service->Get_ModelStates();
	const bool ready = !models.empty() && std::all_of(
											  models.begin(),
											  models.end(),
											  [](const auto& model)
											  {
												  return model.state.hasCandidate && !model.failed;
											  });
	const bool reduced = std::any_of(
		models.begin(),
		models.end(),
		[](const auto& model)
		{
			return model.state.reduced;
		});

	ImGui::BeginDisabled(m_Service->Is_Busy() || !ready || !reduced);

	if (ImGui::Button("Save selected models (next level entry)"))
	{
		// 일부 recipe만 저장돼도 임시 강제 후보를 남기지 않는다. 저장된 거리 정책은 다음
		// Level 진입에 적용되므로 지금 월드의 가역 비교와 적용 결과를 혼동하지 않게 한다.
		m_WorldRequest = MAP_MODEL_LOW_POLY_WORLD_REQUEST_KIND::RESTORE;
		m_HasWorldRequest = true;
		m_WorldStatus.clear();
		(void)m_Service->Save_AndApply();
	}

	ImGui::EndDisabled();

	const auto& finalState = m_Service->Get_State();

	if (finalState.saved && !finalState.savedModelPath.empty())
	{
		ImGui::TextWrapped("Saved model: %s", finalState.savedModelPath.c_str());
	}

	if (!finalState.status.empty())
	{
		ImGui::TextWrapped("%s", finalState.status.c_str());
	}

	ImGui::PopID();
}
NS_END
#endif
