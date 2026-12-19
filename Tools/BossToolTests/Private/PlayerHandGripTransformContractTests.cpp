#include "PlayerHandGripTransform.h"
#include "../../Build/Tool_Defines.h"

NS_BEGIN(PlayerHandGripTransformTestsDetail)
// 호출 위치 · VerifyScaledSocketBasisDoesNotLeak, VerifyYawBasisOrientsForwardAndRight. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(const bool_t bCondition, const char* const pMessage)
{
	if (!bCondition)
	{
		throw runtime_error(pMessage);
	}
}

// 호출 위치 · VerifyScaledSocketBasisDoesNotLeak, VerifyYawBasisOrientsForwardAndRight. 호출자에게 돌려주는 결과는 std::abs(a - b) <= 1.e-4f이다.
static bool_t Near(const f32_t a, const f32_t b)
{
	return std::abs(a - b) <= 1.e-4f;
}

// 호출 위치 · VerifyScaledSocketBasisDoesNotLeak, VerifyYawBasisOrientsForwardAndRight. 호출자에게 돌려주는 결과는 View이다.
static Client::PLAYER_HAND_GRIP_SOCKET_VIEW Make_View(
	const DirectX::XMMATRIX& Socket, const DirectX::XMMATRIX& YawBasis)
{
	Client::PLAYER_HAND_GRIP_SOCKET_VIEW View{};
	DirectX::XMStoreFloat4x4(&View.SocketWorld, Socket);
	DirectX::XMStoreFloat4x4(&View.OwnerYawBasis, YawBasis);

	return View;
}

// 호출 위치 · Run_PlayerHandGripTransformContractTests. 검사 조건 중 Near(Position.x, 3.f) && Near(Position.y, 1.1f) && Near(Position.z, 1.f)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyScaledSocketBasisDoesNotLeak()
{
	const DirectX::XMMATRIX Socket = DirectX::XMMatrixScaling(0.01f, 0.01f, 0.01f) *
									 DirectX::XMMatrixRotationRollPitchYaw(0.7f, -1.1f, 0.3f) *
									 DirectX::XMMatrixTranslation(3.f, 2.f, 1.f);
	const Client::PLAYER_HAND_GRIP_LOCAL_OFFSET Grip{0.f, -0.9f, 0.f};
	float3_t Position{};

	Require(
		Client::CPlayerHandGripTransform::Compose_WorldPosition(
			Make_View(Socket, DirectX::XMMatrixIdentity()),
			Grip,
			Position),
		"a 0.01-scaled rotated socket was rejected");
	Require(
		Near(Position.x, 3.f) && Near(Position.y, 1.1f) && Near(Position.z, 1.f),
		"socket basis scale or rotation leaked into the feet position");
}

// 호출 위치 · Run_PlayerHandGripTransformContractTests. 검사 조건 중 Near(Position.x, 4.f) && Near(Position.y, 2.f) && Near(Position.z, 0.5f)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyYawBasisOrientsForwardAndRight()
{
	const DirectX::XMMATRIX Socket = DirectX::XMMatrixTranslation(3.f, 2.f, 1.f);
	const DirectX::XMMATRIX YawBasis = DirectX::XMMatrixScaling(5.f, 5.f, 5.f) *
									   DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(90.f)) *
									   DirectX::XMMatrixTranslation(-40.f, 9.f, 12.f);
	const Client::PLAYER_HAND_GRIP_LOCAL_OFFSET Grip{1.f, 0.f, 0.5f};
	float3_t Position{};

	Require(
		Client::CPlayerHandGripTransform::Compose_WorldPosition(Make_View(Socket, YawBasis), Grip, Position),
		"a scaled yaw basis was rejected");
	Require(
		Near(Position.x, 4.f) && Near(Position.y, 2.f) && Near(Position.z, 0.5f),
		"forwardM/rightM did not follow the normalized owner look/right rows");
}

// 호출 위치 · Run_PlayerHandGripTransformContractTests. 검사 조건 중 Near(Position.x, -2.f) && Near(Position.y, 4.f) && Near(Position.z, 6.f)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyOwnerTranslationNeverMovesTheGrip()
{
	const DirectX::XMMATRIX Socket = DirectX::XMMatrixTranslation(-2.f, 4.f, 6.f);
	const DirectX::XMMATRIX YawBasis = DirectX::XMMatrixTranslation(100.f, 100.f, 100.f);
	const Client::PLAYER_HAND_GRIP_LOCAL_OFFSET Grip{};
	float3_t Position{};

	Require(
		Client::CPlayerHandGripTransform::Compose_WorldPosition(Make_View(Socket, YawBasis), Grip, Position),
		"an identity-rotation owner basis was rejected");
	Require(
		Near(Position.x, -2.f) && Near(Position.y, 4.f) && Near(Position.z, 6.f),
		"the owner translation displaced a zero grip");
}

// 호출 위치 · Run_PlayerHandGripTransformContractTests. 검사 조건 중 Near(Position.x, 7.f) && Near(Position.y, 7.f) && Near(Position.z, 7.f)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyInvalidInputsAreRejected()
{
	const DirectX::XMMATRIX Socket = DirectX::XMMatrixTranslation(1.f, 1.f, 1.f);
	float3_t Position{7.f, 7.f, 7.f};
	Client::PLAYER_HAND_GRIP_SOCKET_VIEW View = Make_View(Socket, DirectX::XMMatrixIdentity());
	View.SocketWorld._42 = numeric_limits<f32_t>::quiet_NaN();
	Require(
		!Client::CPlayerHandGripTransform::Compose_WorldPosition(
			View,
			Client::PLAYER_HAND_GRIP_LOCAL_OFFSET{},
			Position),
		"a non-finite socket translation was accepted");

	View = Make_View(Socket, DirectX::XMMatrixScaling(0.f, 0.f, 0.f));
	Require(
		!Client::CPlayerHandGripTransform::Compose_WorldPosition(
			View,
			Client::PLAYER_HAND_GRIP_LOCAL_OFFSET{},
			Position),
		"a degenerate owner yaw basis was accepted");

	View = Make_View(Socket, DirectX::XMMatrixIdentity());
	Require(
		!Client::CPlayerHandGripTransform::Compose_WorldPosition(
			View,
			Client::PLAYER_HAND_GRIP_LOCAL_OFFSET{0.f, -10.01f, 0.f},
			Position),
		"an out-of-range grip was accepted");
	Require(
		Near(Position.x, 7.f) && Near(Position.y, 7.f) && Near(Position.z, 7.f),
		"a rejected composition mutated the caller's position");
}
NS_END
using namespace PlayerHandGripTransformTestsDetail;

// 호출 위치 · Main.cpp의 main. 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_PlayerHandGripTransformContractTests()
{
	try
	{
		VerifyScaledSocketBasisDoesNotLeak();
		VerifyYawBasisOrientsForwardAndRight();
		VerifyOwnerTranslationNeverMovesTheGrip();
		VerifyInvalidInputsAreRejected();
		cout << "PlayerHandGripTransformContractTests: 4/4 passed\n";
		return 0;
	}
	catch (const exception& Error)
	{
		cerr << "PlayerHandGripTransformContractTests: FAIL: " << Error.what() << '\n';
		return 1;
	}
}
