#include "Loading.h"

NS_BEGIN(Client)

// 작업자에서 대화상자를 열지 않는다. 레벨을 중단할지는 필수 여부를 아는 호출자가 결정한다.
HRESULT CLoading::Fail_Loading(const string_view domain, const string_view reason)
{
	OutputDebugStringA(("[Loading][" + string(domain) + "] " + string(reason) + "\n").c_str());
	return E_FAIL;
}

// 진단을 조회하는 도구가 있을 때만 호출자가 잠근 도메인별 문자열을 갱신한다.
HRESULT CLoading::Fail_Loading(const string_view domain, string& status, const string_view reason)
{
	status.assign(reason);
	return Fail_Loading(domain, status);
}

NS_END
