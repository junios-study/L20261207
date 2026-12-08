#define _WINSOCK_DEPRECATED_NO_WARNINGS

#define NOMINMAX


#include <iostream>
#include <WinSock2.h>

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"
#include "Common.h"

#pragma comment(lib, "ws2_32")


void CreateC2S_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, std::string UserID, std::string Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);


int main()
{
	WSAData wsaData;
	WSAStartup(MAKEWORD(2, 2), &wsaData);

	SOCKET ServerSocket = socket(AF_INET, SOCK_STREAM, 0);

	SOCKADDR_IN ServerSockAddr;
	ZeroMemory(&ServerSockAddr, 0);
	ServerSockAddr.sin_family = PF_INET;
	ServerSockAddr.sin_addr.s_addr = inet_addr("192.168.0.173");
	ServerSockAddr.sin_port = htons(18080);
	int ServerSockAddrLength = sizeof(ServerSockAddr);

	connect(ServerSocket, (SOCKADDR*)&ServerSockAddr, sizeof(ServerSockAddr));

	srand((unsigned int)time(0));
	char Buffer[1024] = { 0, };

	while (true)
	{
		std::cout << "Chat : ";
		std::cin >> Buffer;

		//Hello'\0'World'\0'
		int SentBytes = send(ServerSocket, Buffer, (int)(strlen(Buffer) + 1), 0);

		int RecvBytes = recv(ServerSocket, Buffer, sizeof(Buffer), 0);

		std::cout << "from server : " << Buffer << std::endl;
	}

	closesocket(ServerSocket);

	WSACleanup();

	return 0;
}


void CreateC2S_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, std::string UserID, std::string Message)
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
			CreateS2C_PlayerChat(SendBuilder,
				ChatData->player_id(),
				ChatData->user_id()->c_str(),
				ChatData->message()->c_str());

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
