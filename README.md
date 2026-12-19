# LostArk Refactoring

4인 팀이 C++과 DirectX 11로 구현한 로스트아크 모작입니다. 팀장을 맡아 발탄과 쿠크세이튼 레이드, 패턴을 편집하고 재생하는 제작 도구를 개발했습니다. 팀 프로젝트 이후에는 AI와 함께 편집 데이터의 저장·게시 과정과 서버 판정 코드를 리팩터링했습니다. 이 저장소에는 팀원들의 구현과 이후에 정리한 코드를 함께 담았습니다. 팀 개발 당시의 코드와 커밋 기록은 [로스트아크 원본 저장소](https://github.com/tnestyle70/LostArk)에서 확인할 수 있습니다. 이 저장소의 커밋 기록은 리팩터링 시점부터 시작합니다.

[자막 영상](https://www.youtube.com/watch?v=GkypM5AM4ko) · [쇼타임 전투](https://www.youtube.com/watch?v=GkypM5AM4ko&t=210s) · [패턴 편집 도구](https://www.youtube.com/watch?v=GkypM5AM4ko&t=691s)

## 편집한 패턴이 서버에서 실행되기까지

시퀀서에서 보스의 동작과 이펙트, 충돌 영역, 판정 구간을 한 시간축에 배치합니다. 쿠크세이튼의 패턴에는 성공·실패·시간 초과에 따라 실행할 결과가 각각 있습니다. 서버는 전투 방마다 판정이 열린 시점과 처리한 결과를 관리합니다.

| 단계 | 읽어 볼 코드 |
| --- | --- |
| 리소스 선택과 편집 | [통합 리소스 목록](Client/Private/Tools/Sequencer/CompositionResourceInventory.cpp)에서 항목을 찾고 [시퀀서](Client/Private/Tools/Sequencer/CompositionSequencer.cpp#L848)에서 상자의 위치와 길이를 조절합니다. |
| 저장과 게시 | [쿠크세이튼 편집 문서](Client/Private/Tools/Sequencer/KoukuCompositionCodec.cpp#L1296)에 성공·실패 시 연결할 로직을 기록합니다. [게시 스크립트](Tools/GameplayPipeline/Publish-GameplayBalance.ps1)는 실행 데이터를 검사하고 출력합니다. |
| 패턴 등록 | [서버 카탈로그](Server/Private/GameplayCatalog.cpp#L2946)는 패턴 ID와 판정 구간을 검사한 뒤 [판정 규칙과 결과 목록](Server/Public/GameplayCatalog.h#L783)을 패턴에 추가합니다. |
| 전투 판정 | [전투 방](Server/Private/GameRoom_KoukuSimulation.cpp#L72)이 [판정 구간을 갱신](Server/Private/KoukuSaydonLogicRuntime.cpp#L833)합니다. [시선 검사](Server/Private/KoukuSaydonLogicRuntime.cpp#L3613)처럼 기믹별 함수가 돌려준 값에 따라 [결과 목록](Server/Private/KoukuSaydonLogicRuntime.cpp#L2138)을 고릅니다. |
| 다음 동작 | 발탄은 [판정 결과와 다음 단계의 연결](Server/Private/ValtanPatternStages.cpp#L633)을 찾아 다음 동작으로 전환합니다. |

## 프로젝트 구성

- [Engine](Engine)과 [셰이더](Engine/Bin/ShaderFiles)는 렌더링과 게임 객체의 공통 기능을 담당합니다.
- [Client](Client)와 [ClientEditor](ClientEditor)는 게임 화면과 [이펙트 편집기](Client/Private/Effect_Tool_V2.cpp), [미리 보기](Client/Private/Tools/Sequencer/SequencePlaybackSession.cpp)를 구성합니다.
- [Shared](Shared/Public/Network)와 [Server](Server)는 통신 규약과 전투 방의 상태를 관리합니다.
- [Tools](Tools)와 [Test](Test)에는 데이터 변환 도구와 [보스 편집 문서 검사](Tools/BossToolTests/Private/BossCompositionDocumentContractTests.cpp) 등 검증 코드가 있습니다.

## 빌드 환경과 공개 범위

[Framework.sln](Framework.sln)의 기준 환경은 Visual Studio 2022, MSVC v143, C++20, Windows x64입니다. 제작 도구와 검사에는 PowerShell과 Python을 사용합니다.

코드 검토용으로 공개한 소스입니다. 게임 리소스와 실행 데이터, 자동 생성한 리소스 표와 셰이더, 외부 라이브러리, 실행 파일, 개인별 개발 설정은 제외했습니다. 일부 스크립트의 로컬 경로와 네트워크 주소는 예시 값으로 바꿨습니다. 전체 빌드와 전투 재생에는 별도로 준비한 데이터와 DirectXTK, Effects 11, Assimp, PhysX, FMOD, Dear ImGui 등의 의존성이 필요합니다.
