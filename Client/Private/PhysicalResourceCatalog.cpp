#include "PhysicalResourceCatalog.h"
#include "Client_StdDefines.h"
// 실제 Resources 기준 경로를 구한다.
#include "RuntimeAssetRoot.h"

// 확장자를 소문자로 바꾸고 결과를 상대 ID순으로 정렬한다.

// 확장자 대소문자와 관계없이 WModel/DDS를 고른다.
#include <cctype>
// Advance의 반복 중 경과 시간을 검사한다.

NS_BEGIN(Client)
bool CPhysicalResourceScan::Begin(const vector<string>& relativeRoots, string& outStatus)
{
	for (const auto& folder : relativeRoots)
	{
		// 판단 1. Effect/Map/Deploy/Character 폴더만 허용하고 내부 탐색 상태를 새로 시작한다.
		if (folder != "Effect" && folder != "Map" && folder != "Deploy" && folder != "Character")
		{
			outStatus = "Unsupported physical resource folder: " + folder;
			return false;
		}
	}

	m_Root = CRuntimeAssetRoot::Get();
	m_RelativeRoots = relativeRoots;
	m_Iterator = {};
	m_Assets.clear();
	m_Ids.clear();
	m_Unavailable.clear();
	m_NextRoot = 0;
	m_AvailableFolders = 0;
	m_Complete = false;
	outStatus = "Scanning physical files; saved objects and Save/Publish remain available.";

	return true;
}

// 현재 iterator를 이어 읽어 파일 ID를 모은다. 일부 누락·접근 오류를 전체 탐색 실패로 반환하지는 않는다.
bool CPhysicalResourceScan::Advance()
{
	if (m_Complete)
	{
		return true;
	}

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
	const std::filesystem::recursive_directory_iterator end;
	size_t visited = 0;

	do
	{
		if (m_Iterator == end)
		{
			if (m_NextRoot == m_RelativeRoots.size())
			{
				std::sort(
					m_Assets.begin(),
					m_Assets.end(),
					[](const auto& left, const auto& right)
					{
						return left.assetId < right.assetId;
					});
				m_Complete = true;
				return true;
			}

			const auto& folder = m_RelativeRoots[m_NextRoot++];
			const auto path = m_Root / folder;
			error_code error;

			// 판단 1. !std::filesystem::is_directory(path, error)에 따라 실행 대상이 갈린다. 이 조건이면 m_Unavailable 갱신을 수행하고
			// 반대쪽은 m_Iterator 갱신을 수행한다.
			if (!std::filesystem::is_directory(path, error))
			{
				m_Unavailable += (m_Unavailable.empty() ? "" : ", ") + folder;
			}
			else
			{
				++m_AvailableFolders;
				m_Iterator = std::filesystem::recursive_directory_iterator(
					path,
					std::filesystem::directory_options::skip_permission_denied,
					error);
			}
		}
		else
		{
			const auto entry = *m_Iterator;
			error_code error;

			// is_symlink로 판정된 항목은 후보에서 제외하고 하위 탐색을 막는다.
			const bool symlink = entry.is_symlink(error);

			if (symlink)
			{
				m_Iterator.disable_recursion_pending();
			}

			if (!error && !symlink && entry.is_regular_file(error) && !error)
			{
				auto extension = entry.path().extension().string();
				std::transform(
					extension.begin(),
					extension.end(),
					extension.begin(),
					[](unsigned char c)
					{
						return static_cast<char>(std::tolower(c));
					});

				if (extension == ".wmodel" || extension == ".dds")
				{
					const auto id = entry.path().lexically_relative(m_Root).generic_string();

					if (m_Ids.insert(id).second)
					{
						m_Assets.push_back(
							{id,
							 entry.path().filename().string(),
							 extension == ".wmodel" ? PHYSICAL_RESOURCE_KIND::MODEL : PHYSICAL_RESOURCE_KIND::TEXTURE});
					}
				}
			}

			m_Iterator.increment(error);
		}

		++visited;
	} while (visited < 128u && std::chrono::steady_clock::now() < deadline);

	return false;
}

// 완료 여부와 존재했던 폴더 수를 검사한 뒤 후보 목록을 호출자에게 이동한다.
bool CPhysicalResourceScan::Commit(vector<PHYSICAL_RESOURCE_ASSET>& outAssets, string& outStatus)
{
	// 판단 1. 검색이 끝나기 전에는 찾지 못한 자원과 아직 검사하지 않은 자원을 구별할 수 없다. 완료된 탐색 결과만 확정한다.
	if (!m_Complete)
	{
		outStatus = "Physical resource scan is still running; previous files preserved.";
		return false;
	}

	if (m_AvailableFolders == 0)
	{
		outStatus = "Resource folders unavailable: " + m_Unavailable;
		return false;
	}

	outAssets = std::move(m_Assets);
	outStatus = std::to_string(outAssets.size()) + " physical WModel/DDS files";

	if (!m_Unavailable.empty())
	{
		outStatus += "; folders unavailable: " + m_Unavailable;
	}

	return true;
}
NS_END

// Begin→Advance 반복→Commit을 한 호출에서 끝낸다. 이 wrapper 자체는 UI 프레임에 나누어 실행하지 않는다.
bool Client::Scan_PhysicalResources(
	const vector<string>& relativeRoots, vector<PHYSICAL_RESOURCE_ASSET>& outAssets, string& outStatus)
{
	CPhysicalResourceScan scan;

	// 판단 1. Commit 호출은 Begin 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!scan.Begin(relativeRoots, outStatus))
	{
		return false;
	}

	while (!scan.Advance())
	{
	}

	return scan.Commit(outAssets, outStatus);
}
