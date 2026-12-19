#pragma once

#include "ServerWorldEntity.h"
#include "Shared_Macros.h"
#include "ServerPlayer.h"
#include "ValtanBrain.h"

NS_BEGIN(ServerGameplayContractDetail)

/* 여러 방과 보스 상태를 한 실행에서 함께 검사한다. 교체 전·후의 회차를 비교할 때 쓰는 큰 객체는 힙에 둔다.
   Windows 기본 스택에서도 컴파일러가 지역 변수 자리를 어떻게 재사용하느냐에 따라 검사가 시작부터 실패하지 않게 한다. */
// 검사 사용처 · CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp)
struct PINNED_MECHANIC_GENERATION_FIXTURE final
{
	LostArk::Server::SERVER_WORLD_ENTITY Boss;
	LostArk::Server::SERVER_WORLD_ENTITY ReconcileBoss;
	LostArk::Server::SERVER_WORLD_ENTITY ThresholdBoss;
	std::map<LostArk::Shared::PLAYER_ID, LostArk::Server::SERVER_PLAYER> Players;
	std::map<LostArk::Shared::PLAYER_ID, LostArk::Server::SERVER_PLAYER> ReconcilePlayers;
	LostArk::Server::SERVER_PLAYER Target;
	LostArk::Server::CValtanBrain Brain;
	std::vector<LostArk::Shared::DAMAGE_EVENT> DamageEvents;
	std::vector<LostArk::Shared::GameplayDataRevision> RequiredPins;
};

NS_END
