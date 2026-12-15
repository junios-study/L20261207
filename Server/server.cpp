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

FSessionManager SessionManager;

SOCKET ListenSocket;
fd_set ReadSockets;


void CreateS2C_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);


void SendAllSpawnPlayers(const PlayerInfo& NewPlayerInfo);
void SendAllDestroyPlayers(SOCKET DestroyedPlayerID);

void SendUserID(SOCKET UserID);

void SendAllMoveData(const PlayerInfo& MovePlayerInfo);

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
	TimeOut.tv_usec = 0;
	//blocking
	while (true)
	{
		CopyReadSockets = ReadSockets;
		int ChangeCount = select(0, &CopyReadSockets, 0, 0, &TimeOut);

		if (ChangeCount == 0)
		{
			//서버에서 그냥 매 Tick마다 할일
			//std::cout << "Server Process..." << std::endl;
			continue;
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
						NewPlayer.X = rand() % 400;
						NewPlayer.Y = rand() % 300;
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
				switch (MoveData->key_code())
				{
					case SDLK_w:
					//case SDLK_UP:
						SessionManager.Session[PlayerID].Y--;
						break;
					case SDLK_s:
					//case SDLK_DOWN:
						SessionManager.Session[PlayerID].Y++;
						break;
					case SDLK_a:
					//case SDLK_LEFT:
						SessionManager.Session[PlayerID].X--;
						break;
					case SDLK_d:
					//case SDLK_RIGHT:
						SessionManager.Session[PlayerID].X++;
						break;
				}

				SendAllMoveData(SessionManager.Session[PlayerID]);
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