#define _WINSOCK_DEPRECATED_NO_WARNINGS

#define NOMINMAX


#include <iostream>
#include <string>

#include <WinSock2.h>
#include <Windows.h>
#include <process.h> //windows api
//#include <thread> //c++ STL

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"
#include "Common.h"

#pragma comment(lib, "ws2_32")


void CreateC2S_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);

unsigned RecvThread(void* Arg);
unsigned SendThread(void* Arg);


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

	std::string UserID;

	std::cout << "UserID : ";
	std::getline(std::cin, UserID);

	connect(ServerSocket, (SOCKADDR*)&ServerSockAddr, sizeof(ServerSockAddr));


	std::cout << "connectd." << std::endl;

	srand((unsigned int)time(0));
	char Buffer[1024] = { 0, };
	char Message[4096] = { 0, };

	flatbuffers::FlatBufferBuilder SendBuilder;

	while (true)
	{
	}

	closesocket(ServerSocket);

	WSACleanup();

	return 0;
}


void CreateC2S_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message)
{
	auto LoginEventData = UserEvents::CreateC2S_PlayerChat(
		Builder,
		PlayerID,
		Builder.CreateString(UserID),
		Builder.CreateString(Message)
	);
	auto EventData = UserEvents::CreateEventData(Builder,
		GetTimeStamp(),
		UserEvents::EventType_C2S_PlayerChat,
		LoginEventData.Union());
	Builder.Finish(EventData); //[][][][][]..[][][][]
}

void ProcessPacket(SOCKET ServerSocket, const char* OutBuffer)
{
	//raw pointer -> class 형태 변환 -> deserialize
	//[][][] -> playerid, userid, message 변환
	auto RecvEventData = UserEvents::GetEventData(OutBuffer);

	std::cout << RecvEventData->timestamp() << std::endl;

	switch (RecvEventData->data_type())
	{
	case UserEvents::EventType_S2C_PlayerChat:
	{
		auto ChatData = RecvEventData->data_as_S2C_PlayerChat();
		if (ChatData)
		{
			std::cout << ChatData->user_id()->c_str() << " : " << ChatData->message()->c_str() << std::endl;
		}
	}
	break;
	}
}


unsigned RecvThread(void* Arg)
{
	char Buffer[1024] = { 0, };

	flatbuffers::FlatBufferBuilder SendBuilder;

	while (true)
	{
		SendBuilder.Clear();

		std::cout << "Chat : ";
		std::cin.getline(Buffer, 1024);

		CreateC2S_PlayerChat(SendBuilder,
			(int)ServerSocket,
			UserID.c_str(),
			Buffer);

		SendPacket(ServerSocket, SendBuilder);
	}
}


unsigned SendThread(void* Arg)
{
	while (true)
	{
		int RecvBytes = RecvPacket(ServerSocket, Message);
		if (RecvBytes <= 0)
		{
			std::cout << "Disconnected.";

			break;
		}

		ProcessPacket(ServerSocket, Message);
	}

}

