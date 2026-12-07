#define FD_SETSIZE			100

#define NOMINMAX

#include <iostream>
#include <WinSock2.h>
#include <string>

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"
#include "Common.h"

#pragma comment(lib, "ws2_32")



void CreateS2C_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, std::string UserID, std::string Message)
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




int main()
{

	WSAData wsaData;
	WSAStartup(MAKEWORD(2, 2), &wsaData);

	SOCKET ListenSocket = socket(AF_INET, SOCK_STREAM, 0);

	SOCKADDR_IN ListenSockAddr;
	memset(&ListenSockAddr, 0, sizeof(ListenSockAddr));
	ListenSockAddr.sin_family = PF_INET;
	ListenSockAddr.sin_addr.s_addr = INADDR_ANY;
	ListenSockAddr.sin_port = htons(18080);

	bind(ListenSocket, (SOCKADDR*)&ListenSockAddr, sizeof(ListenSockAddr));
	listen(ListenSocket, 0);

	//socket list, recv sockets
	fd_set ReadSockets;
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
						SOCKADDR_IN ClientSockAddr;
						memset(&ClientSockAddr, 0, sizeof(ClientSockAddr));
						int ClientSockAddrLength = sizeof(ClientSockAddr);

						SOCKET ClientSocket = accept(ReadSockets.fd_array[i], (SOCKADDR*)&ClientSockAddr, &ClientSockAddrLength);
						FD_SET(ClientSocket, &ReadSockets);
					}
					else
					{
						char Buffer[1024];
						int RecvBytes = recv(ReadSockets.fd_array[i], Buffer, 1024, 0);
						if (RecvBytes <= 0)
						{
							//[][]
							closesocket(ReadSockets.fd_array[i]);
							FD_CLR(ReadSockets.fd_array[i], &ReadSockets);
							break;
						}

						std::cout << "from client : " <<  Buffer << std::endl;

						//all send

						for (int j = 0; j < (int)ReadSockets.fd_count; ++j)
						{
							if (ReadSockets.fd_array[j] == ListenSocket)
							{
								continue;
							}

							int SentBytes = send(ReadSockets.fd_array[j], Buffer, (int)(strlen(Buffer) + 1), 0);
						}

					}
				}
			}
		}
	}



	WSACleanup();

	return 0;
}