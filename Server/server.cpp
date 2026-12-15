#define _WINSOCK_DEPRECATED_NO_WARNINGS
#define FD_SETSIZE			100

#define NOMINMAX

#include <iostream>
#include <WinSock2.h>
#include <string>

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"
#include "Common.h"

#pragma comment(lib, "ws2_32")

FSessionManager SessionManager;

SOCKET ListenSocket;
fd_set ReadSockets;


void CreateS2C_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);


void SendAllPlayers(const PlayerInfo& NewPlayerInfo);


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
						NewPlayer.X = rand() % 800;
						NewPlayer.Y = rand() % 600;
						NewPlayer.R = rand() % 255;
						NewPlayer.G = rand() % 255;
						NewPlayer.B = rand() % 255;

						SessionManager.Add(ClientSocket, NewPlayer);

						SendAllPlayers(NewPlayer);
					}
					else
					{
						//flatbuffer로 변환된 패킷 받는 부분
						char Buffer[4096] = { 0, };
						int RecvBytes = RecvPacket(ReadSockets.fd_array[i], Buffer);

						if (RecvBytes <= 0)
						{
							closesocket(ReadSockets.fd_array[i]);
							FD_CLR(ReadSockets.fd_array[i], &ReadSockets);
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

//class Command
//{
//
//};
//
//class MoveCommand : public Command
//{
//
//};
//
//class ChatCommon : public Command
//{
//
//};

//struct EventData
//{
//	int timestampe;
//	enum EventType;
//	C2S_PlayerChat Data;
//	S2C_PlayerChat Data;
//};
//C2S_PlayerChat
void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer)
{
	//builder 패턴
	//class -> raw pointer(byte array) -> serialize
	flatbuffers::FlatBufferBuilder SendBuilder;

	//raw pointer -> class 형태 변환 -> deserialize
	//[][][] -> playerid, userid, message 변환
	auto RecvEventData = UserEvents::GetEventData(OutBuffer);

	std::cout << RecvEventData->timestamp() << std::endl;

	switch (RecvEventData->data_type())
	{
	case UserEvents::EventType_C2S_PlayerChat:
	{
		auto ChatData = RecvEventData->data_as_C2S_PlayerChat();
		if (ChatData)
		{
			std::cout << ChatData->user_id()->c_str() << std::endl;
			std::cout << ChatData->message()->c_str() << std::endl;


			CreateS2C_PlayerChat(SendBuilder,
				ChatData->player_id(),
				ChatData->user_id()->c_str(),
				ChatData->message()->c_str()
			);

			//Session
			//playerid
			//userid
			//위치
			//인벤토리
			//스텟
			//socket
			//DB 연결해서 가져오기
			//핑정보
			//Session Manager
			for (int i = 0; i < (int)ReadSockets.fd_count; ++i)
			{
				if (ReadSockets.fd_array[i] != ListenSocket)
				{
					SendPacket(ReadSockets.fd_array[i], SendBuilder);
				}
			}
		}
		else
		{

		}
	}
	break;
	}
}

void SendAllPlayers(const PlayerInfo& NewPlayerInfo)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	//Data
	auto SpawnData = UserEvents::CreateS2C_Spawn(SendBuilder,
		(uint32_t)NewPlayerInfo.PlayerID,
		(uint16_t)NewPlayerInfo.X,
		(uint16_t)NewPlayerInfo.Y,
		(uint8_t)NewPlayerInfo.R,
		(uint8_t)NewPlayerInfo.G,
		(uint8_t)NewPlayerInfo.B
	);

	//header, code, timestamp
	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_Spawn,
		SpawnData.Union());

	SendBuilder.Finish(EventData);

	for (const auto& Data : SessionManager.Session)
	{
		////SessionManager.Session[NewPlayerInfo.PlayerID].;
		std::cout << SendBuilder.GetSize() << std::endl;
		SendPacket(Data.second.PlayerID, SendBuilder);
	}
}
