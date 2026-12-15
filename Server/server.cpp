#define _WINSOCK_DEPRECATED_NO_WARNINGS
#define FD_SETSIZE			100

#define NOMINMAX

#include <iostream>
#include <WinSock2.h> //ipv4
#include <WS2tcpip.h> //ipv6 지원
#include <string>

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"
#include "Common.h"

#include "SDL_keycode.h"

#pragma comment(lib, "ws2_32")

#define TICK_INTERVAL_MS 16	//틱 주기 (ms, 약 60Hz)
#define SPEED_PX_PER_SEC 50.0f	//초당 이동 픽셀 (px/s)
#define PLAYER_SIZE 100		//플레이어 크기 (px)
#define MAP_MAX_X 700		//맵 경계 X (창 800 - 플레이어 100)
#define MAP_MAX_Y 500		//맵 경계 Y (창 600 - 플레이어 100)

//눌린 키 비트마스크 (WASD와 방향키 분리)
#define KEY_BIT_W		(1 << 0)
#define KEY_BIT_UP		(1 << 1)
#define KEY_BIT_S		(1 << 2)
#define KEY_BIT_DOWN		(1 << 3)
#define KEY_BIT_A		(1 << 4)
#define KEY_BIT_LEFT		(1 << 5)
#define KEY_BIT_D		(1 << 6)
#define KEY_BIT_RIGHT	(1 << 7)

FSessionManager SessionManager;

SOCKET ListenSocket;
fd_set ReadSockets;


void CreateS2C_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);


void SendAllSpawnPlayers(const PlayerInfo& NewPlayerInfo);
void SendAllDestroyPlayers(SOCKET DestroyedPlayerID);

void SendUserID(SOCKET UserID);

void SendAllMoveData(const PlayerInfo& MovePlayerInfo);

void ProcessTick(float DeltaSec);

int GetKeyBit(int KeyCode);
bool IsPositionBlocked(const PlayerInfo& SelfPlayerInfo, float CheckX, float CheckY);

//entry point
int main()
{
	srand((unsigned int)time(0));

	WSAData wsaData;
	WSAStartup(MAKEWORD(2, 2), &wsaData);

	ListenSocket = socket(AF_INET, SOCK_STREAM, 0);

	SOCKADDR_IN ListenSockAddr;
	memset(&ListenSockAddr, 0, sizeof(ListenSockAddr));
	ListenSockAddr.sin_family = PF_INET;
	ListenSockAddr.sin_addr.s_addr = INADDR_ANY;
	ListenSockAddr.sin_port = htons(18080);

	bind(ListenSocket, (SOCKADDR*)&ListenSockAddr, sizeof(ListenSockAddr));
	listen(ListenSocket, 0);

	//socket list, recv sockets
	fd_set CopyReadSockets;

	FD_ZERO(&ReadSockets);
	FD_ZERO(&CopyReadSockets);

	//set add ListenSocket
	FD_SET(ListenSocket, &ReadSockets);

	//Single Process

	TIMEVAL TimeOut;
	TimeOut.tv_sec = 0;
	TimeOut.tv_usec = TICK_INTERVAL_MS * 1000;
	ULONGLONG LastTickTime = GetTimeStamp();
	//blocking
	while (true)
	{
		CopyReadSockets = ReadSockets;
		int ChangeCount = select(0, &CopyReadSockets, 0, 0, &TimeOut);

		if (ChangeCount == 0)
		{
			//서버에서 그냥 매 Tick마다 할일
			//std::cout << "Server Process..." << std::endl;
		}
		else
		{
			//network 처리
			for (int i = 0; i < (int)ReadSockets.fd_count; ++i)
			{
				if (FD_ISSET(ReadSockets.fd_array[i], &CopyReadSockets))
				{
					if (ReadSockets.fd_array[i] == ListenSocket)
					{
						//accept
						SOCKADDR_IN ClientSockAddr;
						memset(&ClientSockAddr, 0, sizeof(ClientSockAddr));
						int ClientSockAddrLength = sizeof(ClientSockAddr);

						SOCKET ClientSocket = accept(ReadSockets.fd_array[i], (SOCKADDR*)&ClientSockAddr, &ClientSockAddrLength);
						FD_SET(ClientSocket, &ReadSockets);
						std::cout << "Player Connected. " << inet_ntoa(ClientSockAddr.sin_addr) << std::endl;

						//서버에 신규 유저 등록
						PlayerInfo NewPlayer;
						NewPlayer.PlayerID = ClientSocket;
						//기존 플레이어와 겹치지 않는 스폰 위치 탐색
						int SpawnAttempts = 0;
						do
						{
							NewPlayer.X = (float)(rand() % 400);
							NewPlayer.Y = (float)(rand() % 300);
							SpawnAttempts++;
						}
						while (SpawnAttempts < 50 && IsPositionBlocked(NewPlayer, NewPlayer.X, NewPlayer.Y));
						NewPlayer.R = rand() % 255;
						NewPlayer.G = rand() % 255;
						NewPlayer.B = rand() % 255;

						SendUserID(ClientSocket);

						SessionManager.Add(ClientSocket, NewPlayer);
						for (const auto& SendPlayer : SessionManager.Session)
						{
							SendAllSpawnPlayers(SendPlayer.second);
						}
					}
					else
					{
						//flatbuffer로 변환된 패킷 받는 부분
						char Buffer[4096] = { 0, };
						int RecvBytes = RecvPacket(ReadSockets.fd_array[i], Buffer);

						if (RecvBytes <= 0)
						{
							SOCKET DisconnectedSocket = ReadSockets.fd_array[i];

							SOCKADDR_IN DisconnectAddr;
							int DisconnectAddrLength = sizeof(DisconnectAddr);
							if (getpeername(DisconnectedSocket, (struct sockaddr*)&DisconnectAddr, &DisconnectAddrLength) == 0) {
								char IP[INET_ADDRSTRLEN];
								inet_ntop(AF_INET, &DisconnectAddr.sin_addr, IP, sizeof(IP));

								std::cout << "Player disconnected. " << inet_ntoa(DisconnectAddr.sin_addr) << std::endl;
							}


							closesocket(DisconnectedSocket);
							FD_CLR(DisconnectedSocket, &ReadSockets);
							SessionManager.Remove(DisconnectedSocket);

							SendAllDestroyPlayers(DisconnectedSocket);
							break;
						}

						ProcessPacket(ReadSockets.fd_array[i], Buffer);
					}
				}
			}
		}
		//Tick - 이동 중인 플레이어의 연속 이동 처리
		ULONGLONG CurrentTime = GetTimeStamp();
		if (CurrentTime - LastTickTime >= TICK_INTERVAL_MS)
		{
			//이전 틱 이후 실제 경과 시간 (ms)
			ULONGLONG DeltaTime = CurrentTime - LastTickTime;
			LastTickTime = CurrentTime;
			//틱 지연 보정: 경과 시간을 초 단위로 환산해 전달
			ProcessTick((float)DeltaTime / 1000.0f);
		}
	}



	WSACleanup();

	return 0;
}


void CreateS2C_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message)
{
	auto LoginEventData = UserEvents::CreateS2C_PlayerChat(
		Builder,
		PlayerID,
		Builder.CreateString(UserID),
		Builder.CreateString(Message)
	);
	auto EventData = UserEvents::CreateEventData(Builder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_PlayerChat,
		LoginEventData.Union());
	Builder.Finish(EventData); //[][][][][]..[][][][]
}

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer)
{
	//builder 패턴
	//class -> raw pointer(byte array) -> serialize
	flatbuffers::FlatBufferBuilder SendBuilder;

	//raw pointer -> class 형태 변환 -> deserialize
	//[][][] -> playerid, userid, message 변환
	auto RecvEventData = UserEvents::GetEventData(OutBuffer);

	//std::cout << RecvEventData->timestamp() << std::endl;

	switch (RecvEventData->data_type())
	{
		case UserEvents::EventType_C2S_PlayMove:
		{
			auto MoveData = RecvEventData->data_as_C2S_PlayMove();
			if (MoveData)
			{
				int PlayerID = MoveData->player_id();
				auto FindPlayer = SessionManager.Session.find((SOCKET)PlayerID);

				if (FindPlayer != SessionManager.Session.end())
				{
					int KeyBit = GetKeyBit(MoveData->key_code());
					if (KeyBit != 0)
					{
						if (MoveData->key_state() == 1)
						{
							//키 누름 - 눌린 키에 추가
							FindPlayer->second.HeldKeys |= KeyBit;
						}
						else
						{
							//키 뗌 - 눌린 키에서 제거
							FindPlayer->second.HeldKeys &= ~KeyBit;
						}
					}
				}
			}
		}
		break;
	}
}

void SendAllSpawnPlayers(const PlayerInfo& SendPlayerInfo)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	//Data
	auto SpawnData = UserEvents::CreateS2C_Spawn(SendBuilder,
		(uint32_t)SendPlayerInfo.PlayerID,
		(uint16_t)SendPlayerInfo.X,
		(uint16_t)SendPlayerInfo.Y,
		(uint8_t)SendPlayerInfo.R,
		(uint8_t)SendPlayerInfo.G,
		(uint8_t)SendPlayerInfo.B
	);

	//header, code, timestamp
	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_Spawn,
		SpawnData.Union());

	SendBuilder.Finish(EventData);

	for (const auto& Data : SessionManager.Session)
	{
		SendPacket(Data.second.PlayerID, SendBuilder);
	}
}

void SendAllDestroyPlayers(SOCKET DestroyedPlayerID)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	//Data
	auto SpawnData = UserEvents::CreateS2C_Destroy(SendBuilder,
		(uint32_t)DestroyedPlayerID
	);

	//header, code, timestamp
	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_Destroy,
		SpawnData.Union());

	SendBuilder.Finish(EventData);

	for (const auto& Data : SessionManager.Session)
	{
		SendPacket(Data.second.PlayerID, SendBuilder);
	}
}

void SendUserID(SOCKET UserID)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	//Data
	auto UserData = UserEvents::CreateS2C_UserID(SendBuilder,
		(uint32_t)UserID
	);

	//header, code, timestamp
	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_UserID,
		UserData.Union());

	SendBuilder.Finish(EventData);

	SendPacket(UserID, SendBuilder);

}

void SendAllMoveData(const PlayerInfo& MovePlayerInfo)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	//Data
	auto MoveData = UserEvents::CreateS2C_PlayMove(SendBuilder,
		(uint32_t)MovePlayerInfo.PlayerID,
		(uint16_t)MovePlayerInfo.X,
		(uint16_t)MovePlayerInfo.Y
	);

	//header, code, timestamp
	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_PlayMove,
		MoveData.Union());

	SendBuilder.Finish(EventData);

	for (const auto& Data : SessionManager.Session)
	{
		SendPacket(Data.second.PlayerID, SendBuilder);
	}
}

//키 코드를 비트마스크로 매핑
int GetKeyBit(int KeyCode)
{
	switch (KeyCode)
	{
		case SDLK_w:
			return KEY_BIT_W;
		case SDLK_UP:
			return KEY_BIT_UP;
		case SDLK_s:
			return KEY_BIT_S;
		case SDLK_DOWN:
			return KEY_BIT_DOWN;
		case SDLK_a:
			return KEY_BIT_A;
		case SDLK_LEFT:
			return KEY_BIT_LEFT;
		case SDLK_d:
			return KEY_BIT_D;
		case SDLK_RIGHT:
			return KEY_BIT_RIGHT;
	}
	return 0;
}

//지정한 위치(PLAYER_SIZE x PLAYER_SIZE)가 다른 플레이어와 겹치는지 확인
bool IsPositionBlocked(const PlayerInfo& SelfPlayerInfo, float CheckX, float CheckY)
{
	for (const auto& SessionPair : SessionManager.Session)
	{
		//자기 자신은 건너뜀
		if (&SessionPair.second == &SelfPlayerInfo)
		{
			continue;
		}

		const PlayerInfo& OtherPlayer = SessionPair.second;

		//AABB 겹침 판정 (가장자리 접하는 것은 겹침 아님)
		if (CheckX < OtherPlayer.X + PLAYER_SIZE && CheckX + PLAYER_SIZE > OtherPlayer.X &&
			CheckY < OtherPlayer.Y + PLAYER_SIZE && CheckY + PLAYER_SIZE > OtherPlayer.Y)
		{
			return true;
		}
	}
	return false;
}

void ProcessTick(float DeltaSec)
{
	for (auto& SessionPair : SessionManager.Session)
	{
		PlayerInfo& MovePlayerInfo = SessionPair.second;

		//눌린 키가 없으면 건너뜀
		if (MovePlayerInfo.HeldKeys == 0)
		{
			continue;
		}

		//초당 이동 픽셀 * 경과 시간(초) = 이번 틱 이동 거리(px)
		float MoveDistance = SPEED_PX_PER_SEC * DeltaSec;

		//축별 이동 방향 (-1 / 0 / 1)
		float SpeedX = 0.0f;
		float SpeedY = 0.0f;

		if (MovePlayerInfo.HeldKeys & (KEY_BIT_A | KEY_BIT_LEFT))
		{
			SpeedX -= 1.0f;
		}
		if (MovePlayerInfo.HeldKeys & (KEY_BIT_D | KEY_BIT_RIGHT))
		{
			SpeedX += 1.0f;
		}
		if (MovePlayerInfo.HeldKeys & (KEY_BIT_W | KEY_BIT_UP))
		{
			SpeedY -= 1.0f;
		}
		if (MovePlayerInfo.HeldKeys & (KEY_BIT_S | KEY_BIT_DOWN))
		{
			SpeedY += 1.0f;
		}

		//변경 여부 판단용 원본 위치 기록
		float OrigX = MovePlayerInfo.X;
		float OrigY = MovePlayerInfo.Y;

		//이동 거리 계산 (float 누적 -> 부드러운 이동)
		float NewX = OrigX + SpeedX * MoveDistance;
		float NewY = OrigY + SpeedY * MoveDistance;

		//맵 경계 클램핑 (창 800x600 - 플레이어 100x100)
		if (NewX < 0.0f)
			NewX = 0.0f;
		if (NewX > (float)MAP_MAX_X)
			NewX = (float)MAP_MAX_X;
		if (NewY < 0.0f)
			NewY = 0.0f;
		if (NewY > (float)MAP_MAX_Y)
			NewY = (float)MAP_MAX_Y;

		//이미 다른 플레이어와 겹쳐 있으면(비정상 상황) 탈출 이동을 허용
		if (IsPositionBlocked(MovePlayerInfo, OrigX, OrigY))
		{
			MovePlayerInfo.X = NewX;
			MovePlayerInfo.Y = NewY;
		}
		else
		{
			//X축 이동 판정: 겹치면 X축 이동만 취소 (축 분리 -> 가장자리 슬라이딩)
			if (!IsPositionBlocked(MovePlayerInfo, NewX, OrigY))
			{
				MovePlayerInfo.X = NewX;
			}
			//Y축 이동 판정: X축 이동 후의 위치 기준
			if (!IsPositionBlocked(MovePlayerInfo, MovePlayerInfo.X, NewY))
			{
				MovePlayerInfo.Y = NewY;
			}
		}

		//위치가 실제로 변경된 경우에만 브로드캐스트
		if (MovePlayerInfo.X != OrigX || MovePlayerInfo.Y != OrigY)
		{
			SendAllMoveData(MovePlayerInfo);
		}
	}
}