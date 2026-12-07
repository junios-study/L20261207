#define _WINSOCK_DEPRECATED_NO_WARNINGS

#include <iostream>
#include <WinSock2.h>

#pragma comment(lib, "ws2_32")


int main()
{
	WSAData wsaData;
	WSAStartup(MAKEWORD(2, 2), &wsaData);

	SOCKET ServerSocket = socket(AF_INET, SOCK_STREAM, 0);

	SOCKADDR_IN ServerSockAddr;
	ZeroMemory(&ServerSockAddr, 0);
	ServerSockAddr.sin_family = PF_INET;
	ServerSockAddr.sin_addr.s_addr = inet_addr("127.0.0.1");
	ServerSockAddr.sin_port = htons(18080);
	int ServerSockAddrLength = sizeof(ServerSockAddr);

	connect(ServerSocket, (SOCKADDR*)&ServerSockAddr, sizeof(ServerSockAddr));

	srand(time(0));
	char Buffer[1024] = { 0, };

	sprintf_s(Buffer, "%d", rand() % 100);

	while (true)
	{
		int SentBytes = send(ServerSocket, Buffer, (int)(strlen(Buffer) + 1), 0);

		int RecvBytes = recv(ServerSocket, Buffer, sizeof(Buffer), 0);

		std::cout << "from server : " << Buffer << std::endl;

		Sleep(500);
	}

	closesocket(ServerSocket);

	WSACleanup();

	return 0;
}
