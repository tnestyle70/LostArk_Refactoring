#pragma once
#include "Engine_StdDefines.h"

//레벨 전체에 대한 관리를 하는 Manager이기 때문에, level 자체에 대한 포인터와
//레벨을 구분할 수 있는 타입을 가지고 있는다.
//레벨에 대한 관리는 여러 Client에서 공통으로 사용하는 엔진쪽의 기능이기 때문에 Engine에서 관리
//레벨을 enum class의 type으로 분류한다.
//이 타입 자체를 밖으로 빼버리는 선택지도 있을까?
//이 레벨에 대한 타입을 어떤 식으로 관리를 하는 게 맞는 방향일까?
enum class LEVEL_CATEGORY
{
	LOBBY,
	CHARACTER_SELECT,
	BERN,
	VALTAN,
	KOUKUSAYDON,
	MAHARAKA,
	COLOSEUM
};

class _declspec(dllexport) CLevel_ManagerM
{
public:
	CLevel_ManagerM();
	//싱글턴, 여러 레벨들을 하나의 매니저 객체를 중심으로 관리를 한다.
	//왜? 레벨들의 경우 여러 레벨들이 존재하고, 그 레벨을 개별적인
	//객체들로 생성해서 Client 상에서 관리하는 것보다, Level_Manager라는
	//매니저를 통해서 입력을 받아서 처리하는 구조가 더 관리 및 유지보수하기
	//편하기 때문이다.

private:
	~CLevel_ManagerM();

public:
	std::unique_ptr<CLevel_ManagerM> Create();
};
