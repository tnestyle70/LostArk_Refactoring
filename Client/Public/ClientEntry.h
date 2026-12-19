#pragma once

#include "Client_StdDefines.h"
#include <WinSock2.h>
#include <Windows.h>

struct ID3D11Device;
struct ID3D11DeviceContext;

NS_BEGIN(Microsoft::WRL)
template <class T> class ComPtr;
NS_END

NS_BEGIN(Client)

class IClientFrameHost;
class CClientLevel_Manager;

// EXE는 호스트 생성 함수만 지정한다. 장치를 만들고 프레임 소비자를 소유하는 쪽은 CMainApp이다.
using CLIENT_FRAME_HOST_FACTORY = unique_ptr<IClientFrameHost> (*)(
	const Microsoft::WRL::ComPtr<ID3D11Device>&,
	const Microsoft::WRL::ComPtr<ID3D11DeviceContext>&,
	CClientLevel_Manager&);

unique_ptr<IClientFrameHost> Create_RuntimeFrameHost(
	const Microsoft::WRL::ComPtr<ID3D11Device>& device,
	const Microsoft::WRL::ComPtr<ID3D11DeviceContext>& context,
	CClientLevel_Manager& levels);
unique_ptr<IClientFrameHost> Create_EditorFrameHost(
	const Microsoft::WRL::ComPtr<ID3D11Device>& device,
	const Microsoft::WRL::ComPtr<ID3D11DeviceContext>& context,
	CClientLevel_Manager& levels);

// 각 프로세스가 고른 호스트만 링크하며, 창·장치·Update·Render 순서는 한 곳에서 실행한다.
int Run_Client(HINSTANCE instance, int show, CLIENT_FRAME_HOST_FACTORY createHost, const wchar_t* title = nullptr);
NS_END
