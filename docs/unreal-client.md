# Unreal 클라이언트 연동 (스파이크)

> 상태: **스파이크 성공.** Unreal Engine 5.4.4에서 먼저 확인했고, **5.8.4로 올린 뒤에도 같은 시험을 통과했다.** 프로젝트가 이 서버에 TCP로 접속해 `PingRequest` 5건을 보내고 `PingResponse`를 받아 요청ID와 payload를 바이트 단위로 대조했다(분할 전송 1건, 한글 payload 1건 포함). 서버 로그도 프레임 5개 수신, 5개 송신으로 일치했다. 아직 게임 기능(방, 이동)은 없고, 에디터 화면(UI)에서의 확인도 하지 않았다. 이 문서는 프로토콜을 다른 클라이언트에서 구현하는 사람(그리고 이후의 나)을 위한 안내다.

## 환경과 위치

| 항목 | 값 |
| --- | --- |
| 엔진 | **Unreal Engine 5.8.4** (`D:\UE_5.8`, 런처 설치본). 5.4.4(`D:\UE_5.4`)에서 먼저 시험했고, 그 시점의 프로젝트는 `D:\UnrealProjects\YongClient_UE54_backup`에 백업해 두었다 |
| Unreal 프로젝트 | `D:\UnrealProjects\YongClient` (이 저장소와 별개. 경로에 한글이 있으면 Unreal 빌드가 깨질 수 있어 영문 경로에 둠) |
| 컴파일러 | MSVC 14.44 (VS 2022). 5.8의 선호 버전이라 별도 우회 없이 빌드된다. (5.4는 14.38을 선호하는데 이 PC의 14.38은 x64 라이브러리가 없는 불완전 설치라서 14.44를 강제로 써야 했고 우회 코드가 필요했다) |
| Protobuf | 서버와 **같은 6.33.4** (서버용 vcpkg 빌드의 헤더와 정적 라이브러리를 복사해 사용. 정적 라이브러리 + 동적 CRT(`/MD`)) |
| 프로젝트 구성 | 모듈 `YongClient`(런타임), 커맨들릿 `PingSpikeCommandlet`(화면 없이 Ping 확인), 생성된 `ping.pb.*`, `chat.pb.*`. 타깃은 `DefaultBuildSettings = BuildSettingsVersion.Latest`를 써야 한다(`V5`로 두면 5.8의 공유 빌드 환경과 경고 수준이 달라 "UnrealEditor와 공통 빌드 산출물을 가진다" 오류로 빌드가 실패함) |

## 프로토콜 (docs/protocol.md가 기준)

프레임: `[body_length: uint32][message_id: uint16][Protobuf 본문]`, 모두 **big-endian**. `body_length`는 `message_id`(2바이트)와 본문의 합이며 허용 범위는 2~65,536이다. 요청 `PingRequest`는 ID 1, 응답 `PingResponse`는 ID 2.

### 기준 바이트 (golden bytes, 구현 확인용)

Protobuf 본문은 `protoc --encode`로, 프레임은 위 형식대로 만든 값이다.

| 내용 | 프레임 전체 (16진수) |
| --- | --- |
| `PingRequest{request_id=1, payload="hi"}` | `00 00 00 08` `00 01` `08 01 12 02 68 69` |
| `PingRequest{request_id=1000, payload="unreal-ping-0"}` | `00 00 00 14` `00 01` `08 E8 07 12 0D 75 6E 72 65 61 6C 2D 70 69 6E 67 2D 30` |
| 위 요청의 응답 (`PingResponse`, ID 2) | 요청과 같되 `message_id`만 `00 02` |

첫 줄에서 `00 00 00 08`은 `body_length` = 2(ID) + 6(본문)이고, `08 01`은 `request_id=1`, `12 02 68 69`는 `payload="hi"`다. 두 번째 줄의 `08 E8 07`은 `request_id=1000`(varint)이다. 이 값으로 클라이언트 구현의 인코더를 단위 시험할 수 있다. 두 번째 줄은 Unreal 스파이크가 실제로 서버에 보낸 프레임이다.

## Unreal에 Protobuf 넣기 (핵심만)

1. 서버 저장소의 `proto/*.proto`를 서버가 쓰는 `protoc`(`C:\dev\vcpkg_installed\game-server-lab\x64-windows-static-md\tools\protobuf\protoc.exe`, libprotoc 33.4)로 생성해 **프로젝트의 `ThirdParty/Generated/`** 에 둔다. 생성 코드는 `Source/` 밖에 둬야 UBT가 따로 컴파일하지 않는다(경고 억제 래퍼로만 컴파일하기 위해).

   ```bash
   protoc.exe -I <저장소>/proto --cpp_out=D:/UnrealProjects/YongClient/ThirdParty/Generated <저장소>/proto/ping.proto <저장소>/proto/chat.proto
   ```

2. `ThirdParty/Protobuf/{include,lib,bin}`에 서버 vcpkg 설치본의 `google/`, `absl/`, `utf8_*.h`(include), `libprotobuf.lib`, `utf8_range.lib`, `utf8_validity.lib`, `absl_*.lib`(lib), `protoc.exe`(bin)를 복사한다(약 300 MB, 저장소에 올리지 않는다).
3. `YongClient.Build.cs`가 위 두 폴더를 include 경로와 라이브러리로 등록한다. `bEnableExceptions = true`, `bUseRTTI = true`가 필요하다.
4. 생성된 `.pb.cc`는 파일마다 하나씩 래퍼(`Private/Proto_ping.cpp`, `Proto_chat.cpp`)에서 `THIRD_PARTY_INCLUDES_START/END`와 `Windows/AllowWindowsPlatformTypes.h`로 감싸 포함한다. 두 개를 한 파일에 합치면 익명 이름공간과 `init_seg` 때문에 컴파일이 깨진다.
5. Protobuf 헤더를 포함하는 구간에서는 Unreal의 `verify`, `check` 매크로를 잠시 해제한다(`#pragma push_macro` / `#undef` / `pop_macro`). 안 하면 Abseil의 `btree::verify()`와 충돌한다.

`.proto`를 바꾸면 1번을 다시 실행하고 에디터 타깃을 다시 빌드한다. 서버와 클라이언트의 Protobuf 버전이 달라지면 생성 코드가 맞지 않을 수 있다.

## 겪은 문제

5.8로 올리면서 **5.4 시절의 우회 중 세 가지(ASAN 정의, 공유 PCH 끄기, 컴파일러 버전 고정)를 뺐고 빌드가 통과했다.** 아래 표에서 "5.4만"이라고 적은 줄이 그것이다. 나머지(매크로 해제, `.pb.cc` 래퍼 분리, PowerShell 따옴표)는 5.8에서도 그대로 유지했고 필요 여부는 따로 시험하지 않았다.

| 문제 | 원인 | 해결 |
| --- | --- | --- |
| **(5.4만)** vcpkg로 Unreal용 Protobuf를 MSVC 14.38/14.40으로 빌드하려 했더니 "Visual Studio 인스턴스를 찾을 수 없음" | 14.38은 `lib\x64`가 없는 불완전 설치. 14.40은 설치돼 있으나 vcpkg가 해당 툴셋 버전을 인식하지 못함(원인은 확인하지 못함) | 서버용으로 이미 빌드한 Protobuf(14.44)를 복사해 쓰고, Unreal도 14.44로 고정. 이후 링크까지 성공했다 |
| **(5.4만)** Unreal 5.4 헤더가 컴파일 오류(`__has_feature`, C4668/C4067) | MSVC 14.44에 asan 헤더가 있어 UE의 `PLATFORM_HAS_ASAN_INCLUDE`가 켜지는데 MSVC에는 `__has_feature`가 없음 | 모듈 규칙에서 `PLATFORM_HAS_ASAN_INCLUDE=0`을 정의하고 공유 PCH를 쓰지 않음(`PCHUsage = NoPCHs`). 타깃 전체 정의는 `UnrealEditor`와 공유되어 바꿀 수 없다. 5.8에서는 제거 |
| Abseil `btree.h`의 `verify()` 선언이 컴파일 오류 | Unreal이 `verify` 매크로를 정의 | Protobuf 포함 구간에서 `verify`, `check` 매크로 해제 |
| 두 `.pb.cc`를 한 파일로 합치자 오류(`schemas` 재정의, init 세그먼트) | 생성 코드의 익명 이름공간과 `init_seg` | 파일마다 래퍼를 따로 둠 |
| 커맨들릿이 `Assertion failed: GEngine && GEditor`로 종료 | 커맨들릿의 `IsEditor = false` 설정으로 엔진이 에디터 없이 초기화됨 | 기본값(`IsEditor = true`) 사용 |
| `-host=127.0.0.1`이 `127`로 잘려 "잘못된 주소" | **PowerShell**이 따옴표 없는 `-host=127.0.0.1` 인자를 점에서 쪼개 넘김 | 인자를 작은따옴표로 감싸 `'-host=127.0.0.1'`로 전달 (Unreal 파서 문제가 아니었다. 처음엔 `FParse::Value` 탓으로 짐작하고 파서를 바꿨는데 효과가 없었고, 원인은 셸이었다) |

## 확인 방법

### 터미널 (화면 없이)

서버를 띄운 뒤 Unreal 커맨들릿으로 Ping을 보낸다. **PowerShell에서는 인자를 따옴표로 감싸야 한다.**

```bash
build\windows-local\Release\game_server.exe --port 17777 --log-level debug --stats-interval 0
```

```bash
& 'D:\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' 'D:\UnrealProjects\YongClient\YongClient.uproject' '-run=PingSpike' '-host=127.0.0.1' '-port=17777' '-count=5' '-unattended' '-nullrhi' '-nosplash' '-stdout' '-FullStdOutLogOutput'
```

`LogPingSpike`가 붙은 줄에 각 요청의 `OK`와 마지막 줄 "결과: 성공"이 나오고 종료 코드는 0이다. 한글은 콘솔 코드 페이지 때문에 `?`로 보일 수 있다(비교는 바이트로 하므로 결과에는 영향 없음). 서버 로그에는 `[요청] id=1 request_id=1000 …`이 찍힌다.

빌드(코드를 고친 뒤):

```bash
& 'D:\UE_5.8\Engine\Build\BatchFiles\Build.bat' YongClientEditor Win64 Development '-Project=D:\UnrealProjects\YongClient\YongClient.uproject' -WaitMutex
```

### Unreal 에디터 / Visual Studio

아직 에디터 화면에서의 확인은 하지 않았다. `YongClient.uproject`를 더블클릭하면 에디터가 열리고(처음에는 모듈을 빌드하겠냐고 물을 수 있음), 커맨들릿은 터미널에서만 실행한다. Visual Studio에서 열려면 `.uproject`를 우클릭해 "Generate Visual Studio project files"를 실행한다(이 PC에서는 아직 시도하지 않았다).

## 4단계 게임 프로토콜 (Unreal 구현용)

서버가 지원하는 게임 메시지다(자세한 규칙은 [stage4.md](stage4.md), 정의는 `proto/game.proto`). 프레임 형식은 위와 같다. 같은 연결에서 응답, 스냅샷(초당 20개), 방 알림이 섞여 오므로 `message_id`로 구분해야 한다.

| ID | 메시지 | 방향 |
| ---: | --- | --- |
| 100 / 101 | `CreateRoomRequest{nickname}` / `CreateRoomResponse{result, state, wood, stone}` | C→S / S→C (`wood`, `stone`은 들어간 직후의 내 인벤토리. 농장이면 저장된 값, 아니면 0. 필드 추가라 기존 바이트와 호환) |
| 102 / 103 | `JoinRoomRequest{room_code, nickname}` / `JoinRoomResponse{result, state, wood, stone}` | C→S / S→C |
| 104 / 105 | `LeaveRoomRequest{}` / `LeaveRoomResponse{result}` | C→S / S→C |
| 106 | `MoveInput{sequence, dir_x, dir_y}` (응답 없음) | C→S |
| 110 | `RoomEvent{kind, player, host_player_id}` | S→C |
| 111 | `WorldSnapshot{tick, players[{player_id, x, y, last_input_seq}]}` | S→C |
| 107 / 108 | `GatherRequest{node_id}` / `GatherResponse{result, node_id, wood, stone}` | C→S / S→C |
| 112 | `ResourceUpdate{tick, nodes[{node_id, hp}]}` (바뀐 노드가 있는 틱에만) | S→C |
| 120 / 121 | `RegisterRequest{login_name, password}` / `RegisterResponse{result}` (결과는 `AccountResult`, `proto/account.proto`) | C→S / S→C |
| 122 / 123 | `LoginRequest{login_name, password}` / `LoginResponse{result, profile{login_name, wood_gathered, stone_gathered, houses_built}}` | C→S / S→C |
| 124 / 125 | `ProfileRequest{}` / `ProfileResponse{result, profile}` (로그인 필요) | C→S / S→C |
| 113 / 114 | `BuildRequest{structure_type, x, y}` / `BuildResponse{result, structure_id, wood, stone}` | C→S / S→C |
| 115 | `StructureUpdate{tick, structures[{structure_id, type, x, y, width, height, state, ready_tick}]}` (새로 생기거나 바뀐 구조물이 있는 틱에만. `ready_tick`은 건설 중이면 0, 완공이면 완공된 틱) | S→C |
| 116 / 117 | `SleepRequest{sleep}` / `SleepResponse{result, sleeping}` (하루와 잠, 결과 코드 21 `GAME_SLEEP_TOO_FAR`, 22 `GAME_SLEEPING`) | C→S / S→C |
| 118 | `SleepUpdate{tick, sleeping_player_ids[]}` (잠든 사람 목록이 바뀐 틱에만, 현재 잠든 사람 전부) | S→C |
| 119 | `DayStarted{tick, clock{day, day_start_tick, day_length_ticks, ticks_per_game_minute, day_start_minute}, forced}` (밤 정산을 한 틱에 가장 먼저) | S→C |

**계정과 농장 저장(서버 구현 완료, Unreal 클라이언트는 아직 구현하지 않음):** 로그인(122)한 연결의 `CreateRoomRequest`는 닉네임을 무시하고 **내 농장을 연다**(방 코드는 농장이 있는 동안 같다). 농장 방에는 로그인한 사람만 입장하고(게스트는 `GAME_LOGIN_REQUIRED` 19), 로그인한 사람은 임시 방에 입장할 수 없다(`GAME_ROOM_NOT_FOUND`). 농장을 불러오지 못하면 `GAME_STORAGE_UNAVAILABLE` 20이다. 비밀번호는 **평문으로 전송된다(TLS 없음)**. 설계와 규칙은 [persistence.md](persistence.md)다.

자원 채집(107, 108, 112, `RoomState.nodes`, 결과 코드 9~12)의 규칙은 [stage4-gather.md](stage4-gather.md)가 기준이고, Unreal 쪽 구현은 아래 "자원 채집 (Unreal)" 절이다. 집 짓기(113~115, `RoomState.structures`, 결과 코드 13~17)와 이동 충돌은 [content-roadmap.md](content-roadmap.md)가 기준이고 Unreal 쪽은 "집 짓기 (Unreal)" 절이다.

**하루와 잠(콘텐츠 조각 2, 서버 완료, Unreal C++(S1) 완료, 아래 "하루와 잠 (Unreal)" 절):** 규칙은 [content-day.md](content-day.md)가 기준이다. Unreal 쪽 설계는 그 문서 10절이다. 클라이언트가 알아야 할 것:

- 방 상태(`RoomState`)에 `clock`(7), `landmarks`(8, 지금은 시작 집 하나: 중심 (2500, 2850), 400 x 300 cm), `sleeping_player_ids`(9)가 더해졌다. 시각은 클라이언트가 계산한다: 게임 분 = `day_start_minute + (스냅샷 tick - day_start_tick) / ticks_per_game_minute`. `day_start_tick`은 **음수일 수 있는 int64**다(저장된 농장을 열 때).
- `DayStarted`를 받으면 모두 아침 위치(자기 시작 칸)로 순간이동한 스냅샷이 바로 뒤따른다. **보간을 초기화**해야 미끄러지듯 그리지 않는다. 그 틱의 순서는 `DayStarted` → `WorldSnapshot` → `ResourceUpdate` → `StructureUpdate` → `SleepUpdate`다.
- 잠든 동안 보낸 `MoveInput`은 서버가 통째로 버린다(`last_input_seq`도 그대로). 채집과 건설은 `GAME_SLEEPING`(22)이다.
- **조각 2 이전의 Unreal 클라이언트와 시험이 기대하던 것과 달라진 점(S1에서 고쳤다):** 집은 5초 뒤가 아니라 다음 밤 정산에 완공된다. 노드 재생도 30초가 아니라 밤이다. 시작 집 자리(x 2300~2700, y 2700~3000)에는 지을 수 없고 걸어 들어갈 수 없다. `ready_tick`은 건설 중이면 0이라 진행률에 쓸 수 없다. 117~119를 모르는 클라이언트도 기본 하루(10분)가 지나면 `DayStarted`를 받는다(모르는 ID라 무시된다). 기존 시험 중 `build`만 5건 깨졌고 고친 내용은 "하루와 잠 (Unreal)" 절에 있다.

- 방 코드는 숫자 6자리 **문자열**이다(`"000042"`처럼 앞자리가 0일 수 있다). 정수로 바꾸지 않는다.
- 위치 단위는 센티미터(Unreal과 같음), 맵은 5,000 x 5,000 cm이고 원점은 한쪽 모서리다. 이동 속도 360 cm/s(처음에는 300), 최대 4명, 틱 20 Hz는 **임의로 정한 기본값**이다(`PlayConfig`).
- 클라이언트는 이동 **방향**(길이 1 이하)과 증가하는 `sequence`만 보낸다. 위치는 서버가 계산한 스냅샷을 그린다. 정지는 방향 (0, 0)을 보낸다. 서버는 다음 입력이 올 때까지 마지막 방향으로 계속 움직인다.
- `last_input_seq`는 서버가 마지막으로 반영한 이 플레이어의 입력 번호다. 나중에 클라이언트 예측과 보정에 쓸 수 있다.
- 규칙 위반(잘못된 코드, 가득 참 등)은 응답의 `result`로 알리고 연결은 유지한다.

### 기준 바이트 (Unreal 인코더 시험용, `protoc --encode`로 만든 값)

| 내용 | 프레임 전체 (16진수) |
| --- | --- |
| `CreateRoomRequest{nickname="alice"}` | `00 00 00 09` `00 64` `0A 05 61 6C 69 63 65` |
| `JoinRoomRequest{room_code="000042", nickname="bob"}` | `00 00 00 0F` `00 66` `0A 06 30 30 30 30 34 32 12 03 62 6F 62` |
| `LeaveRoomRequest{}` | `00 00 00 02` `00 68` (본문 없음) |
| `MoveInput{sequence=1, dir_x=1.0, dir_y=0}` | `00 00 00 09` `00 6A` `08 01 15 00 00 80 3F` (`dir_y`가 0이면 필드를 생략) |
| `MoveInput{sequence=2, dir_x=0.5, dir_y=-1.0}` | `00 00 00 0E` `00 6A` `08 02 15 00 00 00 3F 1D 00 00 80 BF` |
| `CreateRoomResponse{OK, state{room_code="000042", your=1, host=1, players=[1:"alice"]}}` | `00 00 00 1B` `00 65` `12 17 0A 06 30 30 30 30 34 32 10 01 18 01 22 09 08 01 12 05 61 6C 69 63 65` (`result`가 OK(0)이면 필드를 생략) |

| `GatherRequest{node_id=7}` | `00 00 00 04` `00 6B` `08 07` |
| `GatherResponse{OK, node_id=7, wood=1, stone=0}` | `00 00 00 06` `00 6C` `10 07 18 01` (`result`가 OK(0)이면 생략, `stone`이 0이면 생략) |
| `GatherResponse{TOO_FAR(11), node_id=7, wood=3, stone=2}` | `00 00 00 0A` `00 6C` `08 0B 10 07 18 03 20 02` |
| `ResourceUpdate{tick=3, nodes=[{node_id=1, hp=0}]}` | `00 00 00 08` `00 70` `08 03 12 02 08 01` (`hp`가 0이면 필드를 생략) |

| `BuildRequest{HOUSE, x=2600, y=2400}` | `00 00 00 0C` `00 71` `15 00 80 22 45 1D 00 00 16 45` (`structure_type`이 HOUSE(0)이면 생략) |
| `BuildResponse{OK, structure_id=1}` | `00 00 00 04` `00 72` `10 01` |
| `BuildResponse{NOT_ENOUGH_RESOURCES(15), wood=19, stone=9}` | `00 00 00 08` `00 72` `08 0F 18 13 20 09` |
| `StructureUpdate{tick=3, [{id=1, HOUSE, x=2600, y=2400, 300x300, BUILDING, ready_tick=100}]}` | `00 00 00 1E` `00 73` `08 03 12 18 08 01 1D 00 80 22 45 25 00 00 16 45 2D 00 00 96 43 35 00 00 96 43 40 64` (`type`과 `state`가 0이면 생략) |

하루와 잠(조각 2). `protoc --encode`로 만든 값이다(proto3라 기본값 0, false, 빈 목록은 생략된다. `repeated uint32`는 packed로 인코딩된다).

| 내용 | 프레임 전체 (16진수) |
| --- | --- |
| `SleepRequest{sleep=true}` | `00 00 00 04` `00 74` `08 01` |
| `SleepRequest{sleep=false}` | `00 00 00 02` `00 74` (본문 없음) |
| `SleepResponse{OK, sleeping=true}` | `00 00 00 04` `00 75` `10 01` |
| `SleepResponse{SLEEP_TOO_FAR(21), sleeping=false}` | `00 00 00 04` `00 75` `08 15` |
| `GatherResponse{SLEEPING(22), node_id=7, wood=1, stone=0}` | `00 00 00 08` `00 6C` `08 16 10 07 18 01` |
| `SleepUpdate{tick=44, sleeping_player_ids=[1]}` | `00 00 00 07` `00 76` `08 2C 12 01 01` |
| `SleepUpdate{tick=64, sleeping_player_ids=[]}` | `00 00 00 04` `00 76` `08 40` |
| `DayStarted{tick=64, clock{day=2, day_start_tick=64, 12000, 10, 360}, forced=false}` | `00 00 00 12` `00 77` `08 40 12 0C 08 02 10 40 18 E0 5D 20 0A 28 E8 02` |
| `DayStarted{tick=12000, clock{day=2, day_start_tick=12000, 12000, 10, 360}, forced=true}` | `00 00 00 16` `00 77` `08 E0 5D 12 0D 08 02 10 E0 5D 18 E0 5D 20 0A 28 E8 02 18 01` |
| `CreateRoomResponse{OK, state{room_code="000042", your=1, host=1, clock{day=3, day_start_tick=-5000, 12000, 10, 360}, landmarks=[FARMHOUSE (2500, 2850) 400x300], sleeping=[2]}} (players, nodes, structures 생략)` | `00 00 00 40` `00 65` `12 3C 0A 06 30 30 30 30 34 32 10 01 18 01 3A 15 08 03 10 F8 D8 FF FF FF FF FF FF FF 01 18 E0 5D 20 0A 28 E8 02 42 14 15 00 40 1C 45 1D 00 20 32 45 25 00 00 C8 43 2D 00 00 96 43 4A 01 02` |
| `StructureUpdate{tick=3, [{id=1, HOUSE, x=2600, y=2400, 300x300, BUILDING, ready_tick=0}]}` | `00 00 00 1C` `00 73` `08 03 12 16 08 01 1D 00 80 22 45 25 00 00 16 45 2D 00 00 96 43 35 00 00 96 43` |

위 집 짓기 표의 `StructureUpdate{… BUILDING, ready_tick=100}`은 조각 2 이전 규칙의 예다(인코딩은 그대로 맞지만, 지금 서버는 건설 중이면 `ready_tick`을 0으로 보낸다. 이 표의 마지막 줄). 마지막에서 두 번째 줄의 `10 F8 D8 FF FF FF FF FF FF FF 01`이 음수 `day_start_tick`(-5000)이다. `int64` 음수는 varint 10바이트가 된다(`sint64`가 아니다).

맵 여러 개(조각 2.5, [content-maps.md](content-maps.md)). 같은 방법(`protoc --encode`, 서버의 `proto/game.proto`)으로 만든 값이다. 맵 0(농장), 종류 `MAP_FARM`(0), 고정 물체 종류 `FARMHOUSE`(0)처럼 0인 값은 생략된다.

| 내용 | 프레임 전체 (16진수) |
| --- | --- |
| `MapEntered{tick=100, map{map_id=1, nodes=[{node_id=1, TREE, x=1000, y=1200, hp=3, max_hp=3}]}, x=4850, y=2500}` (농장 → 숲) | `00 00 00 24` `00 7E` `08 64 12 14 08 01 12 10 08 01 1D 00 00 7A 44 25 00 00 96 44 28 03 30 03 1D 00 90 97 45 25 00 40 1C 45` |
| `MapEntered{tick=64, map{map_id=0, landmarks=[FARMHOUSE (2500, 2850) 400x300]}, x=2400, y=2400}` (밤 정산으로 농장) | `00 00 00 26` `00 7E` `08 40 12 16 22 14 15 00 40 1C 45 1D 00 20 32 45 25 00 00 C8 43 2D 00 00 96 43 1D 00 00 16 45 25 00 00 16 45` |
| `RoomEvent{MAP_CHANGED, player{2, "bob", map_id=1}, host=1, map_id=1}` | `00 00 00 13` `00 6E` `08 03 12 09 08 02 12 03 62 6F 62 18 01 18 01 20 01` |
| `WorldSnapshot{tick=5, players=[{1, x=4850, y=2500}], map_id=1}` | `00 00 00 14` `00 6F` `08 05 12 0C 08 01 15 00 90 97 45 1D 00 40 1C 45 18 01` |
| `ResourceUpdate{tick=3, nodes=[{node_id=31, hp=0, x=1000, y=1200}], map_id=2}` | `00 00 00 14` `00 70` `08 03 12 0C 08 1F 1D 00 00 7A 44 25 00 00 96 44 18 02` |
| `CreateRoomResponse{OK, state{room_code="000042", your=1, host=1, players=[1:"alice"], maps=[{0, FARM, 5000x5000, exits=[{to 1, (0, 2500), 400}, {to 2, (5000, 2500), 400}]}, {1, FOREST, 5000x5000, exits=[{to 0, (5000, 2500), 400}]}]}}` (`map_id`=0, 빈 `nodes` 생략) | `00 00 00 69` `00 65` `12 65 0A 06 30 30 30 30 34 32 10 01 18 01 22 09 08 01 12 05 61 6C 69 63 65 5A 2B 1D 00 40 9C 45 25 00 40 9C 45 2A 0C 08 01 1D 00 40 1C 45 25 00 00 C8 43 2A 11 08 02 15 00 40 9C 45 1D 00 40 1C 45 25 00 00 C8 43 5A 1F 08 01 10 01 1D 00 40 9C 45 25 00 40 9C 45 2A 0F 15 00 40 9C 45 1D 00 40 1C 45 25 00 00 C8 43` |

`RoomEvent`의 `player.map_id`(3, `18 01`)와 `host_player_id`(3, `18 01`)는 태그 바이트가 같지만 들어 있는 메시지가 다르다(앞은 `PlayerInfo` 안, 뒤는 `RoomEvent`). 지금 서버는 이 표의 마지막 줄처럼 입장 응답의 `nodes`를 비워 보낸다. 그래서 맵을 모르는 클라이언트는 나무와 돌을 보지 못한다.

`float`은 Protobuf가 4바이트 little-endian으로 인코딩한다(`1.0` = `00 00 80 3F`). 프레임 헤더(길이, ID)는 big-endian이다.

### 터미널로 같은 것을 먼저 해 보기

Unreal 없이 서버를 확인하는 터미널 클라이언트가 있다(`game_client`).

```bash
build\windows-local\Release\game_server.exe --port 7777 --log-level info
```

```bash
build\windows-local\Release\game_client.exe --port 7777 --create --nick alice
```

방 코드가 출력되면 다른 터미널에서 `game_client.exe --port 7777 --join <코드> --nick bob`으로 입장하고, `/move 1 0`, `/stop`, `/leave`, `/help`를 써 본다.

## 접속 계층 (`FGameNetworkConnection`, Unreal 프로젝트)

Unreal 프로젝트의 `Source/YongClient/{Public,Private}/Network/GameNetworkConnection.*`가 서버와의 TCP 연결 하나를 맡는다. **프레임 단위 송수신만** 하며 게임 메시지(방 만들기, 입장, 이동, 스냅샷)는 아직 모른다(다음 단계). 수신 전용 스레드가 프레임을 큐에 넣고 게임 스레드가 `ReceiveMessage`로 꺼낸다.

처음 작성된 버전에서 코드 검토로 찾아 고친 4가지:

| 문제 | 수정 |
| --- | --- |
| 헤더(6바이트)나 본문이 쪼개져 오면 연결을 끊음(`Recv`가 요청보다 적게 줄 수 있음) | 정확히 N바이트가 모일 때까지 반복해서 읽음(`RecvExact`, 0.1초 대기 단위) |
| 서버가 아무것도 보내지 않으면 `Disconnect`가 수신 스레드의 무한 대기 때문에 멈춤 | 0.1초마다 중지 요청을 확인하므로 끝나는 데 길어야 0.1초 |
| 본문 버퍼가 65,530바이트라 최대 크기(65,534바이트) 프레임에서 넘침 | 길이(2~65,536)를 검사한 뒤에만 그 크기만큼 동적 할당 |
| 헤더와 본문을 따로 `Send`하고 `NoDelay`를 켜지 않아 지연 ACK와 겹치면 수십 ms 튈 수 있음 | 한 버퍼로 합쳐 한 번에 전송, `NoDelay` 켬, 부분 전송 반복 |

덤으로: 연결 제한 시간(기본 5초), 큐를 `TQueue`(SPSC)로, 오류 문자열의 스레드 안전성, 연결이 끊기면 `Tick`에서 자원 정리.

### 시험 (`GameConnectSpike` 커맨들릿, 에디터를 닫고 실행)

| 모드 | 상대 | 확인하는 것 |
| --- | --- | --- |
| `real` | 진짜 `game_server` | Ping 50회 응답 일치와 지연(p50 약 1.6~2.0 ms, 최대 약 2.5~3.3 ms), 유휴 상태 `Disconnect` 시간(수 ms), 서버가 없을 때 제한 시간 안에 실패, 너무 큰 본문 거부 |
| `fake` | `Tools/fake_server.py <포트>` | 프레임을 1바이트씩 쪼개 보내기, 두 프레임 붙여 보내기, 최대 크기(65,534바이트) 본문, 규약에 어긋난 길이(65,537)에 연결 끊기 |
| `send` | `Tools/fake_server.py <포트> send` | 프레임 20개가 한 번의 수신으로 통째로 도착하는지(송신을 한 번에 하는지). 판정은 가짜 서버의 종료 코드 |

모두 통과했다. **변형 검증:** 코드를 예전 버그 방식으로 되돌려 시험이 잡는지 확인했다. 분할 수신, `Disconnect` 지연, 본문 크기 제한, 송신 분리 4가지를 모두 잡았다. 다만 송신 분리는 처음 만든 "왕복 지연" 시험으로는 **못 잡았다**(루프백은 ACK가 즉시 와서 지연이 생기지 않음). 그래서 `send` 모드를 추가했고, 수정한 코드는 20/20(첫 수신 1,006바이트), 되돌린 코드는 0/20(첫 수신 6바이트)이었다.

시험은 로그의 `[통과]/[실패]`와 마지막 `결과:` 줄로 판정한다. **종료 코드로는 판정하지 못한다.** 프로젝트에 `AllToolsets` 플러그인이 켜져 있으면 엔진이 시작할 때 `GameFeatureData` 규칙 오류 2건을 내서 종료 코드가 항상 1이다(시험 결과와 무관).

```bash
build\windows-local\Release\game_server.exe --port 18300 --log-level info --stats-interval 0
```

```bash
& 'D:\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' 'D:\UnrealProjects\YongClient\YongClient.uproject' '-run=GameConnectSpike' '-mode=real' '-host=127.0.0.1' '-port=18300' '-unattended' '-nullrhi' '-nosplash' '-stdout'
```

## 게임 메시지 계층 (`FGameClient`, Unreal 프로젝트)

`Source/YongClient/{Public,Private}/Network/GameClient.*`가 접속 계층 위에서 서버의 게임 프로토콜([stage4.md](stage4.md))을 말한다. 메시지 ID 표는 `GameMessageIds.h`(서버 `message_ids.h`와 같은 값, 서버가 바뀌면 함께 고친다)다. Protobuf는 `GameClient.cpp` 안에만 있고 헤더는 Unreal 타입만 쓴다.

| 하는 일 | 내용 |
| --- | --- |
| 요청 | `CreateRoom(닉네임)`, `JoinRoom(코드, 닉네임)`, `LeaveRoom()`, `SendMove(dx, dy)`. 응답은 델리게이트(`OnCreateRoomResult`, `OnJoinRoomResult`, `OnLeaveRoomResult`)로 온다 |
| 이동 입력 | 길이 1 초과 방향은 1로 줄이고(`double`로 계산), NaN/무한대는 보내지 않는다. 입력 번호는 **보낸 것만** 1씩 올린다 |
| 방 상태 | 접속자 목록과 방장을 보관한다. 입장/퇴장/방장 변경 알림(`OnRoomEvent`)을 받으면 **상태를 먼저 갱신한 뒤** 알린다 |
| 스냅샷 | 서버가 계산한 위치(cm)를 보관하고 `OnSnapshot`으로 알린다. 위치를 클라이언트가 계산하지 않는다 |
| 끊김 | 서버/네트워크/프로토콜 오류로 끊기면 이유와 함께 `OnDisconnected`를 **한 번만** 부른다. 사용자가 `Disconnect()`로 끊으면 부르지 않는다 |
| 모르는 입력 | Ping 응답과 모르는 메시지 ID, 모르는 이벤트 종류는 무시한다(서버가 새 종류를 추가해도 깨지지 않게). 알려진 메시지를 해석하지 못하면 프로토콜 오류로 연결을 끊는다 |

`UObject`가 아닌 일반 클래스다(에디터 없이 커맨들릿에서 시험하려고). 게임 안에서는 `GameInstance` 서브시스템이나 액터가 매 프레임 `Tick()`을 부르는 얇은 래퍼가 필요하다(아직 없다).

### 시험 (`GameClientSpike` 커맨들릿, 에디터를 닫고 실행)

| 모드 | 상대 | 내용 |
| --- | --- | --- |
| `real` (53건) | 진짜 `game_server` | 클라이언트 셋(alice, bob, carol)으로 방 만들기, 코드 입장, 입장 알림(본인은 못 받음), 오류 응답 4종(잘못된 코드, 없는 방, 중복 닉네임, 규칙 위반 닉네임)과 연결 유지, 이동 입력과 스냅샷(틱 증가, 틱당 이동 거리 15 cm 이하, 입력 번호 반영), 나가기와 퇴장 알림, 방에 없을 때 `NotInRoom`, 다시 입장하면 새 플레이어 번호, 방장이 나가면 퇴장 -> 방장 변경 알림과 방장 교체, 사용자가 끊으면 `OnDisconnected` 없음 |
| `fake` (7건) | `Tools/fake_server.py <포트>` | 규약에 어긋난 길이를 받으면 `OnDisconnected`(이유에 `body_length`), 한 번만 알림, 끊긴 뒤 요청은 실패하고 죽지 않음 |
| `garbage` (7건) | `Tools/fake_server.py <포트> garbage` | 해석할 수 없는 `WorldSnapshot`을 받으면 프로토콜 오류로 끊고 알림 |

전부 통과했다. **변형 검증(9가지):** 코드를 일부러 망가뜨려 시험이 잡는지 확인했다. 나가기 후 방 상태 안 비움, 퇴장 알림 미반영, 방장 변경 미반영, 입장 알림 미반영, NaN 입력 전송, 해석 불가 스냅샷 무시, 끊김 미통지, 방 만들기 상태 미저장 8가지는 잡혔다. **1가지는 잡지 못했다:** "전송에 실패한 입력의 번호도 올림"이다. `SendMove`가 연결이 끊긴 상태에서는 먼저 거절하므로, 연결은 있는데 전송만 실패하는 경우를 시험으로 만들 수 없다(방어 코드로만 남아 있다).

시험은 로그의 `[통과]/[실패]`와 마지막 `결과:` 줄로 판정한다(종료 코드는 `AllToolsets` 플러그인 때문에 항상 1). 에디터가 열려 있으면 Live Coding이 빌드를 막으므로 닫고 실행한다.

```bash
build\windows-local\Release\game_server.exe --port 18320 --log-level info --stats-interval 0
```

```bash
& 'D:\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' 'D:\UnrealProjects\YongClient\YongClient.uproject' '-run=GameClientSpike' '-mode=real' '-host=127.0.0.1' '-port=18320' '-unattended' '-nullrhi' '-nosplash' '-stdout'
```

## Unreal 프로젝트 저장소

`D:\UnrealProjects\YongClient`는 이 저장소와 별개인 **로컬 git 저장소**다(원격 없음). 제외 항목은 `.gitignore`: 빌드 산출물, 서버에서 복사한 `ThirdParty/Protobuf`(약 300 MB), 로그, `.claude/`(로컬 설정). `Content/`의 애셋(`.uasset`, `.umap` 등)은 `.gitattributes`로 **Git LFS**에 올린다(`git lfs ls-files`로 확인). `Config/DefaultEngine.ini`에 엔진이 만든 `SecurityToken`(Android 파일 서버용)이 있으니 원격에 올릴 때는 비공개 저장소로 하거나 그 줄을 뺀다.

## 게임 클라이언트 기반 (Unreal 프로젝트의 `Yong/` 클래스)

게임 메시지 계층 위에 화면을 만드는 C++ 기반이다. 위치는 **서버가 계산한 값**이고 클라이언트는 방향만 보낸다.

| 클래스 | 역할 |
| --- | --- |
| `FGameSnapshotInterpolator` (`Network/`) | 20Hz 스냅샷 사이를 보간해 화면 프레임마다 부드러운 위치를 만든다. 순수 계산이다. 시간축은 **서버 틱 번호**이고, 도착 시각의 지터는 최근 (도착 시각 - 틱 x 틱 간격)의 **최솟값**으로 흡수한다. 0.1초(2틱) 과거를 그린다. 다음 스냅샷이 없으면 외삽하지 않고 마지막 위치에 머문다 |
| `UYongNetSubsystem` | `GameInstance` 수명의 블루프린트용 서버 연결(연결, 방 만들기/입장/나가기, 이동 입력, 방 상태, 보간된 위치, 끊김 이벤트). 레벨을 옮겨도 연결과 방 상태가 유지된다. PIE에서 플레이어를 여러 명으로 실행하면 플레이어마다 서브시스템이 따로 생긴다 |
| `YongTypes.h` | 블루프린트 타입(`EYongGameResult`, `FYongRoomState`, `FYongRoomEvent`, `FYongPlayerState`). 번호는 `int32` |
| `AYongPlayerActor` | 플레이어 한 명의 화면 표현. 서버 위치를 반영하고 움직인 방향으로 돌아본다. 모양/색/닉네임 위젯은 블루프린트 자식(`BP_YongPlayer`)에서 만들고 `OnPlayerInitialized`, `OnInfoUpdated`, `OnMovementStateChanged` 이벤트를 구현한다 |
| `AYongCameraRig` | 탑뷰 카메라(기본 경사 -55도, 거리 1,800 cm, 회전 고정). 화면 위가 +X, 오른쪽이 +Y |
| `AYongPlayerController` | WASD/방향키를 읽어 방향이 **바뀔 때만** 서버에 보낸다(대각선은 길이 1). Enhanced Input 애셋이 없어도 동작한다 |
| `AYongRoomGameMode` | 보간된 서버 위치로 플레이어 액터를 만들고, 위치를 갱신하고, 나간 사람은 지운다. 카메라가 내 플레이어를 따라간다. 연결이 끊기면 메뉴 레벨(`MenuLevelName`, 기본 `L_Menu`)로 돌아간다 |

좌표는 변환 없이 쓴다. 서버 좌표(cm)가 곧 월드 좌표이므로 바닥을 (0,0)~(5000,5000)에 두면 된다.

**시험(`GameClientSpike`):** `interp`(21건, 서버 불필요), `subsystem`(18건, 진짜 서버에 `GameInstance` 둘), `subsystem-fake`(4건). 전부 통과했다. 서브시스템 시험에서 서버 위치를 약 4 ms 간격으로 읽었을 때 샘플 사이 최대 이동이 1.94 cm였다(보간이 없으면 스냅샷마다 15 cm씩 점프). **변형 검증 10가지(보간기 6, 서브시스템 4)를 모두 잡았다.** 지터 시험의 핵심은 Offset을 최솟값 대신 마지막 값으로 바꾸면 프레임당 이동 편차가 7.4 cm로 커져 실패하는 것이다.

**월드가 필요한 부분은 PIE에서 확인했다**(아래 "메뉴와 HUD" 절의 시험). `Connect`는 서버가 없으면 제한 시간(기본 3초)만큼 게임 스레드를 막는다(비동기 연결은 아직 아니다). 블루프린트 이벤트(동적 델리게이트)는 같은 이벤트의 C++ 판(`NativeOn...`)으로만 자동 시험했다.

## 메뉴와 HUD (UMG)

화면 로직은 C++, 배치와 모양은 에디터(UMG)가 맡는다. 위젯 로직 클래스는 `UCLASS(Abstract)`이고, 블루프린트 자식이 `BindWidget` 이름과 **같은 이름과 타입**의 위젯을 트리에 두어야 컴파일된다.

| C++ 클래스 | 블루프린트 자식 | 필요한 위젯 (이름: 타입) |
| --- | --- | --- |
| `UYongMenuWidget` | `WBP_MainMenu` | `NicknameBox`, `HostBox`, `PortBox`, `CodeBox`: EditableTextBox / `CreateButton`, `JoinButton`: Button / `StatusText`: TextBlock |
| `UYongHudWidget` | `WBP_HUD` | `RoomCodeText`, `StatusText`: TextBlock / `PlayerListBox`: VerticalBox / `LeaveButton`: Button |

- `AYongMenuGameMode`(블루프린트 `BP_MenuGameMode`)는 `MenuWidgetClass`로 메뉴를 띄우고, `AYongRoomGameMode`(`BP_YongRoomGameMode`)는 `HudWidgetClass`로 HUD를 띄운다. 레벨은 메뉴 `L_Menu`, 플레이 `L_Farm`이다.
- 입력 검증은 순수 함수(`YongUi::` 네임스페이스, `YongUiHelpers.*`)로 분리했다: 방 코드는 숫자 6자리(입력 필터가 숫자 외 글자를 걸러 내고 6자리로 자른다), 닉네임은 앞뒤 공백을 지우고 1~16 코드포인트(이모지 같은 서로게이트 쌍은 한 글자), 결과 열거형(`EYongGameResult`)별 한국어 문구는 서로 다르다. 서버가 거부하는 전각 숫자를 걸러 내는 것도 여기서 한다.
- 컨트롤러는 `FInputModeGameAndUI`와 마우스 커서를 쓴다. WASD는 게임이 받고 클릭은 HUD 버튼이 받는다.
- `UYongNetSubsystem::LastDisconnectReason`에 끊김 사유를 남겨 메뉴 레벨로 돌아온 뒤 `StatusText`에 보여 준다.

**자동 시험:** `-run=GameClientSpike -mode=ui`(21건, 서버·월드 불필요)가 `YongUi::` 함수를 확인한다. **변형 검증 5가지를 모두 잡았다**(6자리 자르기 제거, 길이 검사 제거, 닉네임 공백 제거 제거, 서로게이트 처리 제거, `RoomFull` 문구를 `RoomNotFound`와 같게 변경).

**PIE 시험(사람이 확인):** 서버를 켜고 에디터의 플레이 설정을 Number of Players 2, Net Mode `Play Standalone`, "Run Under One Process" 끔으로 둔 뒤 `L_Menu`에서 플레이했다. 사용자가 방 만들기, 코드로 입장, 한 방에 여러 플레이어가 보이는 흐름이 잘 동작한다고 확인했다. 창별 세부 항목(닉네임 라벨, 나가기, 서버 종료 시 메뉴 복귀, 창 3~4개)은 항목별 기록이 없으므로 확인된 것으로 적지 않는다. 패키징한 빌드는 시험하지 않았다.

**에디터 쪽 메모**
- `Config/*.ini`에 기본 맵(`GameDefaultMap`)이 없다. 에디터 플레이에는 영향이 없고 패키징할 때 정한다.
- 환경 소품은 Kenney 메시 8개(`Content/YongClient/Environment/Kenney/`)다. 출처와 라이선스는 아직 확인하지 않았다(Kenney 에셋은 보통 CC0이지만 받은 파일의 라이선스를 확인해 이 문서에 적는다).
- 이 에셋들은 MCP 세션이 만들었다. 이 작업에서 MCP는 레이아웃과 에셋만 맡고 로직은 C++에 둔다.

**작업 순서 규칙:** C++ 빌드는 에디터가 꺼져 있어야 하고(Live Coding이 막는다), MCP는 에디터가 켜져 있어야 한다. C++ 단계와 에디터 단계를 번갈아 한다. 애셋(`Content/`)을 만들기 전에 Unreal 저장소의 `.gitattributes`(Git LFS)를 커밋해 둔다.

## 자원 채집 (Unreal)

서버 규칙과 완료 기준은 [stage4-gather.md](stage4-gather.md)다. Unreal 쪽 구현:

| 클래스 | 역할 |
| --- | --- |
| `FGameClient` | `Gather(NodeId)`, 채집 응답(`OnGatherResult`: 결과, 노드 번호, 내 인벤토리), 체력 변화(`OnResourcesChanged`), 방 상태의 `Nodes`(체력은 `ResourceUpdate`로 갱신), `GetInventory()`. 방을 나가거나 연결이 끊기면 인벤토리와 노드가 비워지고, 방 밖에서 도착한 응답/알림은 버린다. 모르는 노드 번호나 종류는 건너뛴다 |
| `UYongNetSubsystem` | 블루프린트용 `Gather`, `GetResourceNodes`, `GetInventory`, `FindNearestAliveNode(위치, 최대 거리)`, `GetMyPosition()`(보간된 내 위치), 이벤트 `OnGatherResult`, `OnResourcesChanged`(바뀐 노드 번호들) |
| `AYongResourceNodeActor` | 노드 하나의 화면 표현. 노드 번호로 메시 후보(`MeshVariants`) 중 하나를 고르고, 체력이 줄면 눌리는 연출, 0이면 숨김, 재생하면 다시 보이게 한다(C++가 처리). 목표로 고르면 약간 커진다. 충돌 없음. `OnNodeHit/Depleted/Respawned`는 블루프린트 이벤트 |
| `AYongRoomGameMode` | `TreeNodeClass`, `RockNodeClass`로 서버 노드 목록에서 액터를 만들고 체력 변화를 반영한다. `SetTargetedNode`로 목표 표시 |
| `AYongPlayerController` | 내 위치에서 150 cm 안의 가장 가까운 살아 있는 노드를 목표로 고르고, `E`를 누르고 있으면 0.55초마다 채집을 요청한다(서버 허용 거리는 200 cm, 쿨다운 0.5초) |
| `UYongHudWidget` | 선택 위젯 `WoodText`, `StoneText`, `HintText`(`BindWidgetOptional`, 없어도 컴파일된다). 거부 문구(너무 멂, 고갈)는 2초만 `StatusText`에 보인다. 쿨다운 거부는 띄우지 않는다 |

**시험(`GameClientSpike`):** `gather`(40건, 진짜 서버에 `FGameClient` 셋: 방 만들기 응답의 노드 50개와 종류, 시작 위치에서 `TooFar`와 `NodeNotFound`, 가까운 나무까지 **실제로 걸어가** 치기, 목재 증가, 방 사람 모두의 체력 변화, 쿨다운 거부, 쿨다운을 지킨 연속 채집과 고갈, `NodeDepleted`, 돌의 석재, 늦은 입장자가 고갈 상태를 받음, 나가면 인벤토리와 노드가 비워짐), `subsystem-gather`(25건: 같은 흐름을 서브시스템으로, 가장 가까운 노드 찾기의 경계와 "번호가 낮은 쪽이 아니라 가까운 쪽" 선택 포함). 서버 재생은 여기서 기다리지 않는다(조각 2부터 재생은 밤 정산이고 `day` 모드가 확인한다). 서버는 기본 설정이면 되고(`game_server.exe --port N`) 특별한 옵션이 없다.

**아직 시험하지 못한 것:** 노드 액터, 게임 모드의 노드 동기화, 컨트롤러의 `E` 입력과 목표 선택, HUD 표시는 컴파일만 확인했다(월드가 필요하다). 에디터 쪽 에셋(`BP_ResourceTree`, `BP_ResourceRock`, `WBP_HUD`의 새 위젯)은 MCP 세션이 만들고, PIE에서 사람이 확인한다.

## 집 짓기 (Unreal)

서버 규칙, 완료 기준, 기본값은 [content-roadmap.md](content-roadmap.md)다. **서버 판정 이동에 충돌이 생겼다**: 건설 중이든 완공이든 구조물, 그리고 고갈되지 않은 나무/돌(반지름 60 cm 원)이 플레이어(반지름 40 cm)를 막는다. 노드 가까이에서는 중심에서 약 100 cm까지만 다가갈 수 있으므로(채집 허용 거리 200 cm 안), 노드를 향해 걸어가는 시험은 100 cm보다 먼 곳(125 cm)에서 멈춘다.

| 클래스 | 역할 |
| --- | --- |
| `FGameClient` | `BuildHouse(X, Y)`, 건설 응답(`OnBuildResult`: 결과, 구조물 번호, 내 인벤토리), 구조물 변화(`OnStructuresChanged`), 방 상태의 `Structures`(번호가 같으면 갱신, 없으면 추가). 나가거나 끊기면 비워지고, 방 밖에서 도착한 응답/알림은 버린다 |
| `YongBuild`(`YongBuildRules.*`) | 서버 규칙을 그대로 따라 한 순수 함수: `SnapToGrid`, `Evaluate`(너무 멂 → 맵 밖/겹침 → 자원 부족, 서버와 같은 순서), `Describe`(조각 2부터 시작 집 겹침도 본다). 값(집 300x300 cm, 격자 100, 거리 500, 목재 20/석재 10)은 서버 `PlayConfig`의 복사이며 어긋나면 서버가 기준이다. 보간된(0.1초 늦은) 위치로 계산하므로 경계에서는 서버와 다를 수 있다 |
| `UYongNetSubsystem` | `BuildHouse`, `GetStructures`, `EvaluatePlacement(마우스 땅 좌표)`(격자로 맞춘 자리와 판정을 돌려줌), 이벤트 `OnBuildResult`, `OnStructuresChanged` |
| `AYongStructureActor` | 구조물 하나의 표현. 건설 중이면 낮은 모양과 "내일 완공" 글자, 완료되면 완성 모양(조각 2 전에는 서버 틱 기준 진행률만큼 자랐다). 메시는 발자국에 맞춰 크기가 조정되고 바닥이 지면에 닿는다. 기본 모양은 엔진 큐브이고 `CompleteMesh`/`BuildingMesh`로 바꾼다. 충돌 없음 |
| `AYongBuildGhost` | 건설 미리보기. 지을 수 있으면 `ValidMaterial`(초록), 없으면 `InvalidMaterial`(빨강). 비워 두면 엔진 기본 머티리얼에 색 값을 넣어 본다 |
| `AYongRoomGameMode` | `HouseClass`, `BuildGhostClass`로 구조물 액터를 만들고 서버 틱과 완료를 반영한다. `ShowBuildGhost`로 미리보기를 켜고 끈다 |
| `AYongPlayerController` | `B`로 건설 모드를 켜고 끈다. 켜면 마우스가 가리키는 땅(Z = 0 평면)의 격자 중심에 미리보기가 따라가고, **왼쪽 클릭**으로 짓고(클라이언트가 지을 수 있다고 볼 때만 요청), **오른쪽 클릭이나 B**로 취소한다. 건설이 성공하면 자동으로 꺼진다 |
| `UYongHudWidget` | 선택 위젯 `BuildCostText`(평소 비용, 건설 모드에서는 지금 자리의 판정 문구), `BuildHintText`(건설 모드 안내). 건설 결과 문구를 `StatusText`에 2초 보인다 |

**시험(`GameClientSpike`):** `buildrules`(25건, 서버 불필요: 격자, 거리 경계 500 cm, 맵 경계, 구조물/노드/플레이어 겹침, 닿기만 하는 경계, 비용, 판정 순서), `build`(35건, 진짜 서버에 서브시스템 셋: 자원 없을 때 거부, **가까운 나무와 돌까지 실제로 걸어가 목재 20, 석재 10을 모으고**, 클라이언트가 지을 수 있다고 본 자리에 서버도 짓게 하는 판정 일치, 거부 코드(자원 부족, 겹침, 너무 멂), 정확한 비용 차감, 건설 중 → 완공 알림(조각 2부터는 둘이 잠들어 밤 정산으로 넘긴다, 45건), 집 한가운데로 걸어도 **몸이 발자국 안으로 들어가지 못함**, 늦은 입장자가 완공된 집을 받음, 나가면 비워지고 지은 사람이 나가도 집은 남음). 이 시험은 약 1분 걸린다. `ui`는 새 결과 문구 5개가 서로 다른지도 확인한다.

**아직 시험하지 못한 것:** 구조물 액터와 미리보기의 모양, 건설 모드의 마우스 입력(땅 좌표 계산, 클릭), HUD 표시는 컴파일만 확인했다(월드와 창이 필요). 에디터 에셋과 PIE 확인은 MCP 작업 뒤에 사람이 한다.

## 하루와 잠 (Unreal)

서버 규칙과 완료 기준은 [content-day.md](content-day.md)다(Unreal 설계는 10절, 자동 시험 기준은 9절 16). **C++ 구현과 커맨들릿 시험(S1), 에디터 에셋(S2)은 끝났고, 사람의 PIE 확인(S3)이 남았다.** 서버 코드는 고치지 않았고, 서버가 설계와 다르게 움직이는 곳은 찾지 못했다.

| 클래스 | 역할 |
| --- | --- |
| `FGameClient` | `Sleep(bool)`(116), 잠 응답(`OnSleepResult`: 결과, 잠든 상태), 잠든 사람 알림(`OnSleepStateChanged`: 목록, 틱), 새 날(`OnDayStarted`: 시계, 틱, 강제 여부). 상태 `GetClock()`(`FGameDayClock`, `DayStartTick`은 **int64**라 음수를 그대로 읽는다), `IsSleeping()`, `GetSleepingPlayers()`, `GetLandmarks()`. 결과 코드 `SleepTooFar`(21), `Sleeping`(22). 잠든 동안 `SendMove`는 보내지 않고 입력 번호도 올리지 않는다(서버가 어차피 버린다). `SleepUpdate`는 목록을 통째로 바꾸고 내 번호가 있으면 잠든 상태다. `DayStarted`는 시계를 바꾸고 잠든 사람을 비운다. 방 밖에서 도착한 것은 버리고, 나가기/끊김/새 방에서 잠든 상태를 푼다 |
| `FGameSnapshotInterpolator` | `ResetPositions()`: 받은 스냅샷을 비운다. 서버 시계와의 차이(offset)는 남긴다(새 날에도 틱은 이어지므로) |
| `UYongNetSubsystem` | 블루프린트용 `Sleep`, `GetDay`, `GetGameMinute`(마지막 스냅샷 틱으로 계산, 스냅샷 전이면 그날 시작 분), `GetClockText`, `GetClock`, `IsSleeping`, `GetSleepingCount`, `GetSleepingPlayerIds`, `GetLandmarks`, `CanSleepHere`. 이벤트 `OnSleepResult`, `OnSleepStateChanged`, `OnDayStarted`(+ C++용 `Native…`). `DayStarted`를 받으면 **보간을 초기화한 뒤** 이벤트를 알린다(바로 뒤따르는 아침 스냅샷이 미끄러지지 않고 그대로 그려진다) |
| `YongUi::`(`YongUiHelpers.*`) | `GameMinuteAt`(그날 시작 틱부터 센다. 시계보다 앞선 틱은 경과 0, 분당 틱 0은 1로 본다), `FormatClock(날, 분)`(`1일차 06:00`, 24시간을 넘긴 새벽은 `01:59`), `CanSleepNear(위치, 구조물, 고정 물체)`(서버와 같은 double 계산, 경계 150 cm 포함, 시작 집과 **완공된** 집만), `FormatSleepStatus`(`잠든 사람 1/2`), `StructureStatusText`(`내일 완공`), `DecideSleepKey`(F 키 판단), `SleepHintText`, 결과 문구 21/22. 고갈 문구는 "밤이 지나면 다시 자랍니다"로 바꿨다 |
| `YongBuild`(`YongBuildRules.*`) | `Evaluate`가 고정 물체도 받아 시작 집과 겹치면 `OverlapsLandmark`("시작 집과 겹칩니다.")다. 서버처럼 구조물 다음에 본다. 옛 `BuildTicks`(100틱)를 지웠다 |
| `AYongStructureActor` | 진행률로 자라던 것을 없앴다. 건설 중이면 낮은 모양(높이 40%)과 머리 위 글자 "내일 완공"(`StatusLabel`, `TextRenderComponent`, 탑뷰에서 읽히게 눕힘), 완공이면 완성 모양이다. `ready_tick`을 쓰지 않는다(건설 중이면 0) |
| `AYongLandmarkActor`(새) | 고정 물체 하나(지금은 시작 집)의 표현. 발자국에 맞춘 메시(기본 큐브, `LandmarkMesh`로 바꾼다), **충돌 없음**(판정은 서버). 블루프린트 이벤트 `OnLandmarkInitialized` |
| `AYongRoomGameMode` | `FarmhouseClass`(비우면 `AYongLandmarkActor`)로 방 상태의 고정 물체를 방마다 한 번 만든다. `DayStarted`에 플레이어 액터와 카메라를 아침 위치로 바로 옮기고(`PrepareTeleport`, `SnapToTarget`) 화면을 검게 했다가 `NewDayFadeSeconds`(기본 1초) 동안 밝힌다. 조명 회전은 하지 않았다(선택) |
| `AYongPlayerController` | `F`: 깨어 있고 집 앞이면 잠자기, 잠들어 있으면 어디서든 깨어나기(서버가 최종 판정). 잠들 때 건설 모드를 끈다. 잠든 동안 이동 입력, 채집, 건설을 하지 않는다. 잠 상태나 날이 바뀌면 "마지막으로 보낸 방향"을 잊는다(안 그러면 새 날에 같은 방향 키를 누르고 있어도 다시 보내지 않아 아침 위치에 멈춰 있었다) |
| `UYongHudWidget` | 선택 위젯 `ClockText`(날과 시각), `SleepStatusText`(`잠든 사람 1/2`, 아무도 안 자면 빈 문장), `SleepHintText`(`F: 잠자기`/`F: 깨어나기`, 잘 수 없는 곳이면 빈 문장). 매 틱 갱신한다. 잠 거부 문구는 `StatusText`에 2초, 새 날은 "N일차 아침입니다."를 3초 보인다 |

**시험(`GameClientSpike`, 에디터를 닫고 실행):**

| 모드 | 상대 | 건수 | 내용 |
| --- | --- | --- | --- |
| `dayrules`(새) | 없음 | 36 | 시각 계산(경과 9/10틱, 11,999틱, 새 날 시작 틱 기준, 음수 `day_start_tick`, 시계보다 앞선 틱, 분당 0틱), 표시 문구, 잠 거리(시작 집 면에서 150.0 허용/150.1 거부, 모서리 대각선 150 허용/150.05 거부, 시작 칸 0·1은 거부하고 2·3은 허용, 건설 중인 집 거부, 완공된 집의 경계), F 키 판단, 결과 문구 21/22, 건설 미러의 시작 집 겹침(겹침, 닿기만 함, 목록 비어 있음), 보간기 초기화 |
| `day-golden`(새) | `Tools/fake_server.py <포트> day-golden` | 20 | 위 "기준 바이트" 표의 값으로: 클라이언트의 잠 요청 바이트 두 가지(가짜 서버가 비교), 음수 `day_start_tick`(varint 10바이트), 시작 집, 방 상태의 잠든 사람, 잠 응답, `SLEEP_TOO_FAR`/`SLEEPING` 매핑, 잠든 동안 이동 입력을 보내지 않음, 강제 `DayStarted`와 그 알림 순간의 잠든 사람(비어 있음), 빈 `SleepUpdate`, 건설 중 `ready_tick` 0 |
| `day`(새) | 진짜 서버 `--bench-day-ticks 200`(하루 10초) | 45 | 서브시스템 셋(alice, bob, carol)으로: 새 방 1일차와 시작 집, 시각이 흐름, 시작 칸 0에서 잠 거부(클라이언트 판정도 같음), 집 앞으로 걸어가 잠듦, bob이 받은 잠든 사람과 HUD 문구 "잠든 사람 1/2", 잠든 채 채집은 `Sleeping`, 한 명만 자면 넘어가지 않음, 늦게 들어온 사람의 시계와 잠든 사람, 둘 다 자면 새 날(2일차, 강제 아님, 알림 순간부터 모두 깨어 있음, 각자 시작 칸, 06:00), **새 날 직후 그리는 위치가 아침 위치이고 0.3초 동안 미끄러지지 않음**, 깨어나면 이동 입력을 다시 보냄, 하루 안에 나무 하나를 다 깎고 아무도 자지 않으면 하루 끝에 강제 정산(`forced = true`)과 나무의 재생, 강제 정산 뒤 늦게 들어온 사람의 날과 시각 |
| `build`(고침) | 진짜 서버(기본 하루) | 39 → 45 | 아래 "고친 기존 시험" |

"지은 집이 다음 날 완공된다"(완료 기준 16)는 `build`가 확인한다. 집 한 채의 자원(목재 20, 석재 10)을 모으는 데 10초 하루보다 오래 걸려서, `day`가 아니라 기본 하루의 `build`에서 둘이 잠들어 넘긴다. 실행은 다른 모드와 같고 `day`만 서버를 `--bench-day-ticks 200`으로 켠다.

```bash
build\windows-local\Release\game_server.exe --port 18320 --log-level info --stats-interval 0 --bench-day-ticks 200
```

```bash
& 'D:\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' 'D:\UnrealProjects\YongClient\YongClient.uproject' '-run=GameClientSpike' '-mode=day' '-host=127.0.0.1' '-port=18320' '-unattended' '-nullrhi' '-nosplash' '-stdout'
```

**모드별 건수(전 → 후, 모두 실패 0):** `ui` 42, `interp` 21, `buildrules` 29, `real` 53, `subsystem` 19, `gather` 40, `subsystem-gather` 25, `account` 46, `subsystem-account` 11, `garbage` 7, `fake` 7, `subsystem-fake` 6, `garbage-login` 7, `login-fake` 5는 그대로이고, `build` 39 → 45, 새 모드 `dayrules` 36, `day-golden` 20, `day` 45. 전체 18모드 464건(전에는 15모드 357건). 고치기 전 기준 실행에서는 `build`만 5건 실패했다.

**고친 기존 시험과 이유(`build` 모드):**

| 시험 | 고치기 전 | 이유와 고친 것 |
| --- | --- | --- |
| "서버도 NotEnoughResources로 거부" | 실패 | 자원 없이 지어 보는 자리(시작 위치 + (0, 400))가 시작 집과 겹쳐 서버가 `BuildBlocked`를 먼저 돌려줬다(판정 순서상 겹침이 자원 부족보다 먼저). 자리를 시작 위치 + (0, -400)으로 옮겼다 |
| "완료 예정 틱이 지금부터 약 100틱 뒤" | 실패 | 건설 중 `ready_tick`은 이제 0이다. "건설 중이면 ready_tick은 0"으로 바꿨다 |
| "약 5초 뒤 완공이 두 사람에게 알려짐" | 실패 | 완공이 밤 정산으로 바뀌었다. "6초(옛 완공 시각 5초)가 지나도 건설 중이고 완공 알림이 없음"을 확인한 뒤, alice와 bob이 시작 집 앞으로 걸어가 잠들고 "모두 잠들면 새 날이 시작됨", "밤 정산에 완공이 두 사람에게 알려짐"을 본다. alice는 지은 집과 시작 집을 피해 (x, 2200) → (2400, 2200) → (2400, 2600)으로 걷는다 |
| "건설 중, 완공 두 번의 알림" | 실패 | 위와 같은 이유. 밤 정산 뒤에 센다 |
| "늦게 입장한 사람은 완공된 집을 받음" | 실패 | 완공이 오지 않아서였다. 시험은 그대로이고 밤 정산 뒤에 통과한다 |
| (새) "완공되면 ready_tick은 완공된 틱" | | 완공 틱이 0보다 크다 |

`build` 시험은 이제 약 80초 걸린다(걸어서 모으기, 걸어서 잠자리로 가기).

**시험 밖에서 찾아 고친 것:** 건설 미리보기의 규칙 미러에 시작 집 겹침이 없어서, 시작 집 위에 초록 미리보기가 뜨고 클릭하면 서버가 거부했을 것이다(`dayrules`의 "건설 미러" 4건으로 시험). 컨트롤러가 새 날 뒤 같은 방향 키를 누르고 있으면 입력을 다시 보내지 않아 아침 위치에 멈춰 있었을 것이다(위 표).

**변형 검증(17가지, 16가지 잡음, 1가지 시험 보강 뒤 잡음):** 코드를 일부러 망가뜨리고 → 에디터 타깃을 빌드하고 → 관련 모드를 돌리고 → 되돌렸다. 끝나고 원래 코드로 다시 빌드했다.

| 번호 | 변형 | 결과 | 잡은 모드(시험 일부) |
| --- | --- | --- | --- |
| U01 | `DayStarted`에 보간 초기화 누락 | 잡음 | `day`("새 날 직후 그리는 위치가 바로 아침 위치", "0.3초 동안 아침 위치에 머묾") |
| U02 | 시각 계산에서 `day_start_tick` 무시 | 잡음 | `dayrules`(새 날 시작 틱 기준, 음수 시작), `day`(새 날의 시각 06:00) |
| U03 | 음수 `day_start_tick`을 0으로 자름 | 잡음 | `day-golden`(음수 그대로 읽음, 월드 틱 0의 시각 14:20) |
| U04 | 잠든 사람 수를 내 잠 상태로 셈 | 잡음 | `day`(bob이 보는 잠든 사람 수 1, HUD 문구 "잠든 사람 1/2") |
| U05 | 잠든 동안 이동 입력 전송 | 잡음 | `day-golden`(가짜 서버가 기대하지 않은 바이트를 받음), `day` |
| U06a | 결과 코드 21/22 매핑 뒤바뀜(`FGameClient`) | 잡음 | `day-golden`, `day` |
| U06b | 결과 코드 21/22 매핑 뒤바뀜(서브시스템) | 잡음 | `day`(멀면 `SleepTooFar`, 잠든 채 채집 `Sleeping`) |
| U07 | `CanSleepNear` 경계 150.0 제외(`<=`를 `<`로) | 잡음 | `dayrules`(면에서 150.0, 모서리 대각선 150) |
| U08 | 건설 중인 집도 잘 곳으로 봄 | 잡음 | `dayrules` |
| U09 | `SleepUpdate` 미반영 | 잡음 | `day-golden`, `day`(bob이 받은 목록 [alice]) |
| U10a | 방 상태의 시계 미반영(늦은 입장자) | 잡음 | `day-golden`, `day` |
| U10b | 방 상태의 잠든 사람 미반영(늦은 입장자) | 잡음 | `day-golden`, `day` |
| U11 | `DayStarted`에서 잠 상태를 풀지 않음 | **처음에 살아남음 → 시험 보강 뒤 잡음** | `day-golden`, `day`(아래) |
| U12 | F 키: 잠든 사람이 F를 누르면 다시 잠자기 | 잡음 | `dayrules` |
| U13 | 구조물 글자: 완공이어도 "내일 완공" | 잡음 | `dayrules` |
| U14 | 건설 미러에서 시작 집 겹침을 뺌 | 잡음 | `dayrules`(겹침, 아래쪽 50 cm 겹침) |
| U15 | `DayStarted`가 시계를 바꾸지 않음 | 잡음 | `day-golden`, `day` |

**U11이 처음에 살아남은 이유:** 서버는 잠든 사람이 있던 날을 정산하면 같은 틱에 빈 `SleepUpdate`를 `DayStarted` 바로 뒤에 보낸다. 그래서 `DayStarted`에서 잠 상태를 풀지 않아도 다음 메시지에서 결국 맞아지고, 기존 시험은 그 뒤의 상태만 봤다. 틀린 상태는 `OnDayStarted`를 처리하는 그 순간에 보인다. 게임 모드(카메라, 페이드)와 HUD("N일차 아침입니다.")가 바로 그때 상태를 읽으므로, 이 차이는 동등 변형이 아니다. 알림 순간의 상태를 기록하는 시험 두 개를 더했다: `day-golden` "새 날 알림을 받는 순간 이미 잠든 사람이 비워짐(뒤따르는 SleepUpdate 전)"과 `day` "새 날 알림을 받는 순간(HUD와 게임 모드가 읽는 때) 이미 깨어 있고 잠든 사람이 0명". U11을 다시 심어 둘 다 실패하는 것을 확인했다. 전체 실행은 그 뒤에 다시 했다(18모드 실패 0).

**시험 로그의 괄호 값:** `Check(조건, 이름, 자세히)`에서 C++ 인자 평가 순서가 정해져 있지 않아(MSVC는 오른쪽부터 계산), 조건 안에서 기다리거나 출력 인자를 채우는 시험 몇 개가 괄호 값을 조건보다 먼저 계산해 "그림 0.0, 0.0"처럼 찍혔다. 판정은 맞았고 표시만 틀렸다. 조건을 먼저 `bool`로 계산하게 고쳤다.

**아직 시험하지 못한 것:** 컨트롤러의 F 입력과 잠든 동안의 입력 차단, HUD 표시, 새 날 페이드와 카메라 이동, 시작 집 액터, 구조물 액터의 "내일 완공" 글자는 컴파일만 확인했다(월드와 창이 필요). F 키 판단(`DecideSleepKey`)과 문구 함수는 `dayrules`가 시험한다. `TextRenderComponent`의 기본 글꼴이 한글을 그리지 못할 수 있다(S2에서 확인하고 필요하면 한글 글꼴을 지정한다).

**에디터 쪽(S2, 완료, MCP로 했다):**

| 에셋 | 한 일 |
| --- | --- |
| `BP_Farmhouse`(새, `Blueprints/`) | 부모 `AYongLandmarkActor`. Kenney 메시에 집 모양이 없어 `LandmarkMesh`는 기본 큐브 그대로이고, `Mesh` 컴포넌트에 집과 같은 `M_House` 머티리얼을 넣었다(메시가 빈 컴포넌트에는 머티리얼이 저장되지 않아 `staticMesh`를 큐브로 먼저 지정). 레벨에는 놓지 않았다 |
| `BP_YongRoomGameMode` | `FarmhouseClass` = `BP_Farmhouse_C`(이전에는 C++ 기본값 `AYongLandmarkActor`). `NewDayFadeSeconds`는 1초 그대로 |
| `WBP_HUD` | `RootCanvas`에 TextBlock 세 개(모두 변수): `ClockText`(위 가운데, 위에서 16, 24pt 굵게, 검은 외곽선), `SleepStatusText`(그 아래 54, 16pt, 옅은 파랑), `SleepHintText`(아래 가운데, 바닥에서 32, 18pt). 모두 자동 크기, 가운데 정렬. 배경 상자 없이 외곽선으로 읽히게 했다. 디자이너용 기본 글자는 C++가 매 틱 덮어쓴다. 기존 위젯은 건드리지 않았다 |

블루프린트 셋을 컴파일하고(`WBP_HUD` 컴파일 성공) 세 에셋만 저장했다. 저장 뒤 위젯 트리와 기본값을 다시 읽어 이름, 타입, 변수 여부, `FarmhouseClass` 값을 확인했다. 입력 매핑은 만들지 않았다(C++ 기본값 `F`).

**"내일 완공" 글자(확인 못 함, S3에서 볼 것):** 구조물 블루프린트(`BP_House`)의 `StatusLabel` 글꼴은 엔진 기본 `RobotoDistanceField`다. 이 글꼴은 미리 구운(offline) 라틴 문자 글꼴이라 한글이 보이지 않을 가능성이 높다. 엔진에는 한글이 든 offline 글꼴이 없고, `TextRenderComponent`는 UMG처럼 대체 글꼴을 쓰지 않는다. MCP로는 블루프린트의 그림을 찍을 수 없어 확인하지 못했다(확인하려고 글자를 잠시 바꿨다가 되돌렸고 `BP_House`는 저장하지 않았다). PIE에서 글자가 안 보이면 고칠 방법은 둘이다. (1) C++에서 `StatusLabel`을 UMG 위젯 컴포넌트로 바꾼다(UMG는 한글 대체 글꼴을 쓴다, 에디터를 닫고 빌드). (2) 에디터에서 한글 글꼴(예: 맑은 고딕)로 "내일완공" 글자만 구운 offline 글꼴 에셋을 만들어 지정한다. 집의 건설 중 모양(낮은 상자)은 글자와 상관없이 보인다.

**원래 지시(S2 목록):**

1. `BP_Farmhouse`: 부모 `AYongLandmarkActor`의 블루프린트 자식. `LandmarkMesh`에 집 모양 메시를 지정한다(비워 두면 큐브). 레벨에 손으로 놓지 않는다(게임 모드가 방 상태로 만든다).
2. `BP_YongRoomGameMode`의 `FarmhouseClass`를 `BP_Farmhouse`로. 필요하면 `NewDayFadeSeconds`를 조정한다.
3. `WBP_HUD`에 TextBlock 세 개를 이름 그대로 추가하고 "변수로 만들기"를 켠다: `ClockText`(화면 위쪽, 날과 시각), `SleepStatusText`(그 아래, "잠든 사람 1/2"), `SleepHintText`(아래쪽 안내 줄 근처, "F: 잠자기"). 컴파일 후 위젯 트리를 다시 조회해 이름, 타입, 변수 여부를 확인한다(`BindWidgetOptional`은 없어도 컴파일되므로).
4. 구조물 블루프린트(`HouseClass`)의 `StatusLabel` 글자 "내일 완공"이 한글로 보이는지 확인하고, 깨지면 한글이 있는 글꼴을 지정한다. 건설 중 모양이 낮은 상자로 보이는지 본다.
5. 입력은 C++ 기본값(`F`)이라 입력 매핑을 만들 필요는 없다.
6. 블루프린트를 컴파일해 오류가 없는지 확인하고 저장한다(Content는 Git LFS).

**사람이 확인할 것(S3, PIE, [content-day.md](content-day.md) 완료 기준 17):** 서버를 `--bench-day-ticks 600`(하루 30초)으로 켜면 빨리 볼 수 있다. 위젯을 바꿨으므로 이미 켜 둔 PIE가 있으면 껐다가 다시 켠다.

1. 창 2개로 PIE(한쪽 방 만들기, 다른 쪽 코드로 입장). 시작 집이 보이고, `ClockText`가 `1일차 06:00`부터 흐른다.
2. 1일차에 나무 하나를 다 베고 집 하나를 짓는다. 집 위에 "내일 완공"이 **한글로 보이는지** 본다(안 보이면 위 "내일 완공 글자"의 두 방법 중 하나로 고친다). 시작 집 위에는 미리보기가 빨갛다.
3. 집에서 먼 곳(시작 칸 0, 1은 시작 집에서 300 cm)에서는 안내가 비어 있고 F를 눌러도 잠들지 않는다. 시작 집 앞(150 cm 안)으로 가면 "F: 잠자기"가 보인다.
4. 한쪽만 F로 잠든다: 두 창 모두 "잠든 사람 1/2". 잠든 쪽은 WASD로 움직이지 않는다. 날이 넘어가지 않는다. 잠든 쪽이 다시 F를 누르면 깨어난다(확인 뒤 다시 재운다).
5. 다른 쪽도 잠든다: 화면이 검게 됐다가 밝아지고, 두 사람이 **2일차 06:00**에 각자 시작 칸(시작 집 앞)에서 깨어나며 미끄러지지 않는다. "2일차 아침입니다."
6. 1일차에 지은 집이 완공되어 있고("내일 완공" 글자가 없음), 1일차에 다 벤 나무가 돌아와 있다.
7. (선택) 아무도 자지 않고 기다리면 02:00에 강제로 새 날이 온다.

## 계정과 로그인 (Unreal)

서버의 계정(가입, 로그인, 내 기록)과 농장 저장([persistence.md](persistence.md))을 쓰는 Unreal 쪽 구현이다. **C++ 구현과 커맨들릿 시험(S1), 에디터 에셋(S2)은 끝났고 사람의 PIE 확인(S3)은 진행 중이다.** S3에서 "농장을 다시 열면 HUD의 목재/석재가 0"을 발견했다. 서버는 인벤토리를 복원했는데 방 만들기/입장 응답에 그 값이 없어서, 클라이언트가 다음 채집 응답 전까지 0으로 보였다. 두 응답에 `wood`, `stone`을 더하고 `FGameClient`가 읽게 고쳤으며, `account` 모드에 "농장을 연 직후 채집 전에 목재 1" 검사를 넣었다(46건, 전체 15모드 실패 0).

| 클래스 | 역할 |
| --- | --- |
| `FGameClient` | `Register`, `Login`, `RequestProfile`, 응답 이벤트(`OnRegisterResult`, `OnLoginResult`, `OnProfileResult`), 상태 `IsLoggedIn`/`GetProfile`. **로그인은 연결에 묶여 있다**: 직접 끊어도, 서버가 끊어도 로그아웃으로 돌아가고 기록이 비워진다. 결과 코드 `LoginRequired`, `StorageUnavailable`이 늘었다. 비밀번호를 로그에 남기거나 저장하지 않는다 |
| `UYongNetSubsystem` | 블루프린트용 `Register`, `Login`, `RequestProfile`, `IsLoggedIn`, `GetProfile`과 이벤트(`OnRegisterResult`, `OnLoginResult`, `OnProfileResult`, C++용 `Native*`). 타입 `EYongAccountResult`, `FYongProfile`(누적 값은 `int64`) |
| `YongUi::` 함수 | `CheckLoginName`(영문/숫자/밑줄 4~16자, 앞뒤 공백 제거), `CheckPassword`(**UTF-8 바이트 수 8~64**, 공백을 지우지 않음), `DescribeAccountResult`, `FormatProfile` 등 순수 함수. 서버도 같은 규칙으로 다시 검사한다 |
| `UYongMenuWidget` | 로그인/가입/로그아웃 버튼 로직. 로그인하면 닉네임 칸이 계정 ID로 채워지고 읽기 전용이 되며, 방 만들기 버튼이 **내 농장 열기**로 바뀐다. 가입이 성공하면 같은 ID와 비밀번호로 바로 로그인한다(비밀번호는 응답이 올 때까지만 메모리에 두고 지운다). 로그인 응답이 오면 비밀번호 칸을 비운다. 로그인 실패가 5번이면 서버가 연결을 닫는데, 그때 "연결이 끊겼습니다" 문구가 "로그인 실패가 너무 많습니다" 안내를 덮지 않는다. 플레이에서 메뉴로 돌아오면 로그인 상태가 그대로 남아 있다(연결이 유지됨) |
| `UYongHudWidget` | 선택 위젯 `RecordText`: 로그인했으면 `ID  누적 목재 N / 석재 N / 지은 집 N`, 게스트면 "기록은 저장되지 않음". 채집/건설이 성공하면 서버에 기록을 다시 묻는다(서버는 메모리 값으로 바로 답한다) |

**게스트는 그대로다.** 로그인하지 않고 닉네임만으로 임시 방을 만들고 코드로 입장하는 흐름은 바뀌지 않았다. 게스트가 농장 코드로 입장하면 "농장에는 로그인한 사람만..." 문구가 나온다(`LoginRequired`). **비밀번호는 서버로 평문 전송된다(TLS 없음).**

**위젯 이름 규약(전부 선택, 없으면 그 기능만 건너뛴다)**

| 위젯 블루프린트 | 이름: 타입 | 용도 |
| --- | --- | --- |
| `WBP_MainMenu` | `LoginNameBox`: EditableTextBox | ID 입력 |
| | `PasswordBox`: EditableTextBox | 비밀번호 입력(코드가 입력을 가리도록 `SetIsPassword(true)`를 직접 건다) |
| | `LoginButton`, `RegisterButton`, `LogoutButton`: Button | 로그인, 가입(성공하면 바로 로그인), 로그아웃(연결 끊기) |
| | `AccountText`: TextBlock | "게스트 (...)" 또는 로그인한 계정과 누적 기록 |
| | `CreateButtonLabel`: TextBlock | `CreateButton` 안의 글자. 코드가 "방 만들기" / "내 농장 열기"로 바꾼다 |
| `WBP_HUD` | `RecordText`: TextBlock | 내 누적 기록 |

**시험(`GameClientSpike`, 에디터를 닫고 실행. 서버는 모드마다 새로 띄운다)**

| 모드 | 상대 | 내용 |
| --- | --- | --- |
| `ui` (42건, 서버 불필요) | 없음 | ID 규칙(길이 경계, 한글, 공백, 글자 오류가 길이 오류보다 먼저), 비밀번호 규칙(**한글은 글자 수가 아니라 바이트 수**, 공백 보존), 계정 결과 문구 12가지가 서로 다름, 기록 표시(32비트를 넘는 값 포함) |
| `account` (46건) | 진짜 서버 | 가입 거부 2종과 성공과 대소문자만 다른 중복, 틀린 비밀번호와 없는 ID가 같은 응답, 로그인과 소문자 ID와 0으로 시작한 기록, 같은 연결의 두 번째 로그인과 같은 계정의 다른 연결 로그인 거부, **로그인한 사람의 방 만들기 = 농장 열기(닉네임은 계정 ID)**, 게스트의 농장 입장 `LoginRequired`, **실제로 걸어가 나무를 쳐 누적 기록이 바로 1**, 나가고 연결을 끊으면 로그아웃, **새 연결로 다시 로그인하면 누적 기록과 같은 농장 코드와 인벤토리(1 + 1 = 2)가 이어짐**, 로그인 실패 5번이면 `TooManyAttempts`가 도착한 뒤 서버가 연결을 닫음, 게스트는 임시 방을 그대로 만듦 |
| `subsystem-account` (11건) | 진짜 서버 | 서브시스템의 가입/로그인/기록 이벤트와 상태, 다른 서브시스템의 중복 로그인 거부, 농장 닉네임, 게스트 입장 `LoginRequired`, 끊으면 로그아웃 |
| `garbage-login` (7건) | `Tools/fake_server.py <포트> garbage-login` | 해석할 수 없는 로그인 응답은 프로토콜 오류로 연결을 끊고 한 번만 알림 |
| `login-fake` (5건) | `Tools/fake_server.py <포트> login-garbage` | 로그인에 성공한 뒤 서버의 깨진 메시지로 끊기면 로그인 상태와 기록이 비워짐 |

기존 모드(`interp` 21, `real` 53, `subsystem` 19, `gather` 40, `subsystem-gather` 25, `buildrules` 29, `build` 39, `garbage` 7, `fake` 7, `subsystem-fake` 6)도 모두 다시 통과했다. 판정은 로그의 `[통과]/[실패]` 줄과 마지막 `결과:` 줄이다(종료 코드는 `AllToolsets` 플러그인 때문에 항상 1).

**알려진 시험의 약점:** `subsystem` 모드의 보간 시험("샘플 50개 이상", "샘플 간 최대 이동 6 cm 미만")은 4 ms 간격으로 읽는 시간에 기대므로 **PC에 부하가 있으면 실패한다.** 이 계정 작업을 마친 직후의 마지막 실행에서 그 두 항목이 실패했고(샘플 42개, 최대 이동 6.84 cm), 같은 시각에 PC에서 게임 클라이언트가 돌고 있었으며 종료되지 않은 `find.exe`가 코어 하나를 쓰고 있었다. 보간 코드는 이번에 바꾸지 않았고 부하가 없던 앞선 전체 실행에서는 19건 모두 통과했다. 인벤토리 응답을 고친 뒤 부하가 없을 때 전체 15모드를 다시 돌렸고 `subsystem`도 19건 모두 통과했다. 시험이 시간에 기대는 약점 자체는 그대로다.

**변형 검증 21가지를 모두 잡았다**: 결과 코드 매핑 5가지(틀린 비밀번호, 로그인 실패 초과, 농장 입장 거부, 서브시스템의 중복 로그인), 직접 끊어도/서버가 끊어도 로그인이 풀리는 것, 로그인 표시 누락, 로그인 요청에 비밀번호를 이름으로 보냄, 기록의 목재와 석재 뒤바뀜, 기록 응답을 저장하지 않음, 가입이 로그인 메시지 ID를 씀, ID 길이 경계와 공백 제거와 글자 검사, 비밀번호를 글자 수로 셈, 비밀번호 최대 길이 경계, 기록 표시 문장의 값 뒤바뀜, 결과 문구 중복, 서브시스템이 로그인 이벤트를 전달하지 않음, 깨진 로그인 응답을 프로토콜 오류로 처리하지 않음. **처음에는 "서버가 끊었을 때 로그인이 풀리는지"를 잡는 시험이 없어서** 가짜 서버로 로그인에 성공한 뒤 깨진 메시지를 보내는 `login-fake` 모드를 추가했다. 결과 문구 중복 변형은 처음 만든 것이 컴파일되지 않아(도달할 수 없는 코드) 고쳐서 다시 확인했다.

**에디터 쪽(S2, 완료)**: MCP로 추가했다. 메뉴는 제목 아래에 `LoginNameBox`, `PasswordBox`, 버튼 줄(`AuthRow` HorizontalBox 안에 같은 폭으로 로그인/가입/로그아웃), `AccountText` 순이고, 메뉴 상자는 화면 세로 중앙(높이 600)이다(처음에 위로 올려 위쪽이 잘렸던 것을 고쳤다). HUD는 `RecordText`를 방 코드와 플레이어 목록 아래에 두었다. 위젯 트리를 다시 조회해 이름, 타입, 변수 여부를 확인했다(`BindWidgetOptional`은 없어도 컴파일되기 때문). 원래 지시: 위 표의 위젯을 `WBP_MainMenu`와 `WBP_HUD`에 추가하고 이름과 타입을 **그대로** 맞춘다(`PasswordBox`는 Is Password도 켜 둔다). 배치 예: 메뉴 위쪽에 계정 줄(`AccountText`), 그 아래 `LoginNameBox`와 `PasswordBox`, 그 아래 `LoginButton`/`RegisterButton`/`LogoutButton`. `CreateButton` 안의 기존 글자를 `CreateButtonLabel`로 이름 붙이고 "변수로 만들기"를 켠다. 끝나면 블루프린트를 컴파일해 오류가 없는지 확인하고 저장한다(Content는 Git LFS).

**사람이 확인할 것(S3)**
1. 서버를 켠다: `game_server.exe --port 7777 --log-level info`(DB 없이 메모리).
2. 에디터에서 `L_Menu`로 플레이하고(Number of Players 2, Play Standalone) 창 1에서 ID와 비밀번호를 넣고 **가입**한다. 바로 로그인되어 계정 줄이 바뀌고 닉네임 칸이 읽기 전용이 되며 버튼 글자가 "내 농장 열기"로 바뀌는지.
3. **내 농장 열기**로 들어가 `E`로 채집하고, HUD의 `RecordText`가 늘어나는지. 집을 지으면 지은 집 수가 늘어나는지.
4. 창 2에서 **게스트**(닉네임만)로 창 1의 방 코드를 입력해 입장하면 "농장에는 로그인한 사람만..." 문구가 나오는지. 창 2에서 닉네임만으로 임시 방을 만드는 것은 되는지.
5. 틀린 비밀번호로 로그인을 5번 시도하면 "로그인 실패가 너무 많습니다" 문구가 남고 서버가 연결을 닫는지.
6. 창 1에서 나가기로 메뉴로 돌아오면 로그인이 그대로인지, **로그아웃**하면 게스트 상태로 돌아가는지.
7. 저장까지 보려면 서버를 `--storage mysql`로(계정과 농장이 DB에 남는다) 켜고 같은 계정으로 다시 로그인했을 때 집과 인벤토리와 누적 기록이 그대로인지(MySQL이 필요하고 비밀번호는 환경변수로 준다).

**한계:** 메뉴/HUD 위젯 로직(버튼 클릭, 입력칸 갱신)은 월드와 창이 필요해 **컴파일까지만 확인했고 자동 시험은 없다**(사람이 PIE로 확인한다). 비밀번호는 평문으로 전송된다. 가입 직후 자동 로그인에 쓰는 비밀번호 보관은 응답이 올 때까지로 제한했지만 입력칸이 비워지기 전의 메모리 노출은 막지 못한다.

## Unreal MCP (Epic 제공, 5.8)

UE 5.8에는 Epic의 실험 기능 플러그인 `ModelContextProtocol`("Unreal MCP")과 `EditorToolset`이 들어 있다(`Engine\Plugins\Experimental`). 기본으로 꺼져 있고, 켜면 에디터가 HTTP로 MCP 서버를 연다. 이 프로젝트에서 켜서 서버 응답까지 확인했다.

| 항목 | 값 |
| --- | --- |
| 켜는 곳 | `YongClient.uproject`의 `Plugins`에 `ModelContextProtocol`, `EditorToolset` |
| 주소 | `http://127.0.0.1:8000/mcp` (`Config/DefaultEngine.ini`의 `[HTTPServer.Listeners] DefaultBindAddress=127.0.0.1`로 로컬에만 연다) |
| 자동 시작 | `Config/DefaultEditorPerProjectUserSettings.ini`의 `bAutoStartServer=True`. 끄려면 `False` |
| 설정 화면 | **편집 > 에디터 환경설정(Editor Preferences)** 에서 "Model Context Protocol"을 검색한다. 프로젝트 설정에는 없다(이 설정 클래스가 `EditorPerProjectUserSettings`라서 에디터 쪽에 표시됨) |
| Claude Code 연결 | 프로젝트 폴더의 `.mcp.json`(`mcpServers.unreal-mcp`, `type: http`)을 Claude Code가 읽는다. 또는 `claude mcp add --transport http unreal-mcp http://127.0.0.1:8000/mcp` |
| 설정 파일 생성 | 에디터 콘솔 명령 `ModelContextProtocol.GenerateClientConfig ClaudeCode`가 `.mcp.json`을 만든다(직접 쓴 것과 같은 형식) |

기본 도구는 `list_toolsets`, `describe_toolset`, `call_tool` 세 개이고 나머지는 툴셋 이름으로 호출한다(`bEnableToolSearch`). `list_toolsets`로 확인한 툴셋은 에디터 상태(콘솔 변수, 선택, 카메라, 플레이 세션, 로그), 액터, 에셋, 블루프린트, 레벨, 데이터 테이블, 머티리얼, 메시, 텍스처, 오브젝트 프로퍼티, 그리고 호출을 묶는 샌드박스 파이썬 도구다. 이 절을 처음 쓸 때는 쓰기 도구를 호출해 보지 않았고, 이후 메뉴/채집/집 짓기 에셋 작업(블루프린트, 머티리얼, 위젯, 레벨)을 MCP 세션으로 했다(정리는 [unreal-client-structure.md](unreal-client-structure.md)).

- **인증이 없다.** 플러그인은 DNS 리바인딩을 막는 Origin 검사만 한다. 로컬 주소로만 열어 두는 것이 유일한 방어이므로, 이 PC의 다른 프로그램은 이 포트로 에디터를 조작할 수 있다. 쓰지 않을 때는 에디터를 닫는다.
- Epic의 실험 기능이라 도구 범위와 안정성은 써 보며 확인해야 한다.

## 한계

- Unreal 에디터 타깃(`Development Editor`)만 5.8에서 빌드하고 시험했다. 게임 타깃(`Game`), Debug/Shipping 구성, 다른 플랫폼은 확인하지 않았다.
- 5.8과 MSVC 14.44 조합은 선호 구성이라 추가 우회가 필요 없었다. 5.4로 되돌려 쓸 경우 위 "5.4만" 우회가 다시 필요하다(백업 폴더에 그 버전이 있다).
- 접속은 동기식 소켓으로 한 번에 끝내는 시험이다. 게임 틱 안에서 쓰려면 비동기(별도 스레드 또는 비차단 소켓)로 바꿔야 한다.
- 채팅 메시지(`chat.pb.*`)는 컴파일만 되며 Unreal에서 보내 본 적은 없다.
- `ThirdParty/Protobuf`(약 300 MB)는 이 PC에서만 복사해 둔 것이다. 다른 PC에서는 위 절차를 반복해야 한다.

## 다음

1. 메뉴 → 방 → 이동까지 되는 최소 클라이언트는 완성됐다. 남은 확인: 3~4명, 방장 변경, 서버 종료 시 복귀, 잘못된 입력 문구.
2. Unreal 쪽 비동기 접속(지금은 `Connect`가 게임 스레드를 막는다).
3. 맵 크기, 이동 속도, 충돌 크기는 서버의 임의 기본값 그대로다(`PlayConfig`). 바꿀 값은 [game-plan.md](game-plan.md)의 "열린 결정"에 모은다.
4. 게임 기능은 [content-roadmap.md](content-roadmap.md)의 조각 순서를 따른다(채집, 집 짓기, 하루와 잠의 C++는 구현됨. 하루와 잠은 S2 MCP 에셋과 S3 PIE 확인이 남았고, 그다음 조각 2.5 맵 여러 개). 진행 상태는 [status.md](status.md).
