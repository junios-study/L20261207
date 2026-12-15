#define _WINSOCK_DEPRECATED_NO_WARNINGS

#define NOMINMAX


#include <iostream>
#include <string>

#include <WinSock2.h>
#include <Windows.h>
#include <process.h> //windows api
#include <mutex> //c++ STL
#include "SDL.h"

#pragma comment(lib, "SDL2main")
#pragma comment(lib, "SDL2")

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"
#include "Common.h"

#pragma comment(lib, "ws2_32")


SOCKET MyPlayerID;
std::string UserID;

SDL_Window* MyWindow;
SDL_Renderer* MyRenderer;
SDL_Event MyEvent;
bool bIsRunning = true;

std::mutex SessionLock;

FSessionManager SessionManager;


void CreateC2S_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);

unsigned RecvThread(void* Arg);
unsigned SendThread(void* Arg);

void Render();
void SendPlayerMove(SOCKET ServerSocket, int KeyCode, int State);


int SDL_main(int argc, char* argv[])
{


	WSAData wsaData;
	WSAStartup(MAKEWORD(2, 2), &wsaData);

	SOCKET ServerSocket = socket(AF_INET, SOCK_STREAM, 0);

	SOCKADDR_IN ServerSockAddr;
	ZeroMemory(&ServerSockAddr, sizeof(ServerSockAddr));
	ServerSockAddr.sin_family = PF_INET;
	ServerSockAddr.sin_addr.s_addr = inet_addr("192.168.0.173");
	ServerSockAddr.sin_port = htons(18080);
	int ServerSockAddrLength = sizeof(ServerSockAddr);



	//std::cout << "UserID : ";
	//std::getline(std::cin, UserID);

	connect(ServerSocket, (SOCKADDR*)&ServerSockAddr, sizeof(ServerSockAddr));


	std::cout << "connectd." << std::endl;

	srand((unsigned int)time(0));

	HANDLE ThreadHandle[2] = { 0, };

	//포인터의 종류를 가리지 않겠음. void* 물이랑 형태가 없다.
	//void* i;
	

	ThreadHandle[0] = (HANDLE)_beginthreadex(nullptr, 0, SendThread, (void*)&ServerSocket, 0, nullptr);
	ThreadHandle[1] = (HANDLE)_beginthreadex(nullptr, 0, RecvThread, (void*)&ServerSocket, 0, nullptr);


	WaitForMultipleObjects(2, ThreadHandle, true, INFINITE);
	//while (true)
	//{
	//	Sleep(0);
	//}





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

	//std::cout << RecvEventData->timestamp() << std::endl;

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
		case UserEvents::EventType_S2C_Spawn:
		{
			auto SpawnData = RecvEventData->data_as_S2C_Spawn();
			if (SpawnData)
			{
				PlayerInfo NewPlayer;
				NewPlayer.PlayerID = SpawnData->player_id();
				NewPlayer.X = SpawnData->x();
				NewPlayer.Y = SpawnData->y();
				NewPlayer.R = SpawnData->r();
				NewPlayer.G = SpawnData->g();
				NewPlayer.B = SpawnData->b();

				{
					std::lock_guard<std::mutex> Lock(SessionLock);
					SessionManager.Add(NewPlayer.PlayerID, NewPlayer);
				}
			}
		}
		break;
		case UserEvents::EventType_S2C_Destroy:
		{
			auto DestroyData = RecvEventData->data_as_S2C_Destroy();
			if (DestroyData)
			{
				{
					std::lock_guard<std::mutex> Lock(SessionLock);
					SessionManager.Remove(DestroyData->player_id());
				}
			}
		}
		break;
		case UserEvents::EventType_S2C_UserID:
		{
			auto UserIDData = RecvEventData->data_as_S2C_UserID();
			if (UserIDData)
			{
				MyPlayerID = UserIDData->player_id();
			}
		}
		break;

		case UserEvents::EventType::EventType_S2C_PlayMove:
		{
			auto MoveData = RecvEventData->data_as_S2C_PlayMove();
			if (MoveData)
			{
				std::lock_guard<std::mutex> Lock(SessionLock);

				SessionManager.Session[MoveData->player_id()].X = MoveData->x();
				SessionManager.Session[MoveData->player_id()].Y = MoveData->y();
			}
		}
		break;
	}
}
 

unsigned SendThread(void* Arg)
{
	SDL_Init(SDL_INIT_EVERYTHING);

	MyWindow = SDL_CreateWindow("Jinyoung must hanwoo.", 100, 100, 800, 600, SDL_WINDOW_SHOWN);

	MyRenderer = SDL_CreateRenderer(MyWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);

	SOCKET ServerSocket = *(SOCKET*)(Arg);
	char Buffer[1024] = { 0, };

	flatbuffers::FlatBufferBuilder SendBuilder;

	while (bIsRunning)
	{
		SDL_PollEvent(&MyEvent);

		switch (MyEvent.type)
		{
			case SDL_QUIT:
				bIsRunning = false;
				shutdown(ServerSocket, SD_BOTH);
				closesocket(ServerSocket);
				break;

			case SDL_KEYDOWN:
			{
				SDL_Keycode KeyCode = MyEvent.key.keysym.sym;
				//자동 반복은 반복 이벤트 - 키를 처음 눌렀을 때만 패킷 전송
				if (MyEvent.key.repeat != 0)
					break;
				switch (KeyCode)
				{
					case SDLK_w:
					case SDLK_a:
					case SDLK_s:
					case SDLK_d:
					case SDLK_UP:
					case SDLK_DOWN:
					case SDLK_LEFT:
					case SDLK_RIGHT:
						SendPlayerMove(ServerSocket, KeyCode, 1);
					break;
				}
				break;
			}
			case SDL_KEYUP:
			{
				SDL_Keycode KeyCode = MyEvent.key.keysym.sym;
				switch (KeyCode)
				{
					case SDLK_w:
					case SDLK_a:
					case SDLK_s:
					case SDLK_d:
					case SDLK_UP:
					case SDLK_DOWN:
					case SDLK_LEFT:
					case SDLK_RIGHT:
						SendPlayerMove(ServerSocket, KeyCode, 0);
					break;
				}
			}
			break;

		}

		SendBuilder.Clear();

		Render();
	}

	SDL_DestroyRenderer(MyRenderer);
	SDL_DestroyWindow(MyWindow);
	SDL_Quit();

	return 0;
}

unsigned RecvThread(void* Arg)
{
	SOCKET ServerSocket = *(SOCKET*)(Arg);

	char Message[4096] = { 0, };


	while (bIsRunning)
	{
		int RecvBytes = RecvPacket(ServerSocket, Message);
		if (RecvBytes <= 0)
		{
			std::cout << "Disconnected.";
			bIsRunning = false;

			break;
		}

		ProcessPacket(ServerSocket, Message);
	}
	
	return 0;
}

void Render()
{
	//명령어만 적음
	SDL_SetRenderDrawColor(MyRenderer, 255, 255, 255, 0);
	SDL_RenderClear(MyRenderer);

	//명령어만 리스트 업, 

	{
		std::lock_guard<std::mutex> Lock(SessionLock);

		for (const auto& Player : SessionManager.Session)
		{
			SDL_SetRenderDrawColor(MyRenderer, Player.second.R, Player.second.G, Player.second.B, 0);
			SDL_Rect PlayerRect{ (int)Player.second.X, (int)Player.second.Y, 100, 100 };
			SDL_RenderFillRect(MyRenderer, &PlayerRect);
		}
	}



	SDL_RenderPresent(MyRenderer);

}

void SendPlayerMove(SOCKET ServerSocket, int KeyCode, int State)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	auto MoveData = UserEvents::CreateC2S_PlayMove(
		SendBuilder,
		(uint32_t)MyPlayerID,
		KeyCode,
		State
	);

	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_C2S_PlayMove,
		MoveData.Union());
	SendBuilder.Finish(EventData);

	SendPacket(ServerSocket, SendBuilder);
}