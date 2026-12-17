#define _WINSOCK_DEPRECATED_NO_WARNINGS
#define FD_SETSIZE			100

#define NOMINMAX

#include <iostream>
#include <WinSock2.h> //ipv4
#include <WS2tcpip.h> //ipv6 지원
#include <string>
#include <pqxx/pqxx>
#include <Windows.h>	//MultiByteToWideChar - CP949/UTF-8 변환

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

pqxx::connection* MembershipDb = nullptr;	//PostgreSQL membership DB 연결


void CreateS2C_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);


void SendAllSpawnPlayers(const PlayerInfo& NewPlayerInfo);
void SendAllDestroyPlayers(SOCKET DestroyedPlayerID);

void SendUserID(SOCKET UserID);

void SendAllMoveData(const PlayerInfo& MovePlayerInfo);

void SendAllChatData(const PlayerInfo& FromPlayer, const char* Message);

void ProcessTick(float DeltaSec);

int GetKeyBit(int KeyCode);
bool IsPositionBlocked(const PlayerInfo& SelfPlayerInfo, float CheckX, float CheckY);

bool InitMembershipDb();
std::string ToUtf8(const std::string& Cp949Str);
void SendAuthResult(SOCKET ClientSocket, UserEvents::AuthResult Result, const char* Message);
void RegisterAuthenticatedPlayer(SOCKET ClientSocket, const std::string& UserId, const std::string& Utf8DisplayName);
void ProcessJoin(SOCKET ClientSocket, const char* UserId, const char* Password, const char* Name);
void ProcessLogin(SOCKET ClientSocket, const char* UserId, const char* Password);

//entry point
int main()
{
	srand((unsigned int)time(0));

	//PostgreSQL membership DB 연결 - 연결 실패시 서버 종료
	if (!InitMembershipDb())
	{
		return 1;
	}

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

						//인증 대기 - C2S_Join/C2S_Login 패킷을 받아야 플레이어 등록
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
		case UserEvents::EventType_C2S_Join:
		{
			auto JoinData = RecvEventData->data_as_C2S_Join();
			if (JoinData)
			{
				//이미 인증된 소켓의 중복 가입 요청 무시
				if (SessionManager.Session.find(ClientSocket) == SessionManager.Session.end())
				{
					const char* JoinUserId = JoinData->user_id() ? JoinData->user_id()->c_str() : "";
					const char* JoinPassword = JoinData->password() ? JoinData->password()->c_str() : "";
					const char* JoinName = JoinData->name() ? JoinData->name()->c_str() : "";
					ProcessJoin(ClientSocket, JoinUserId, JoinPassword, JoinName);
				}
			}
		}
		break;
		case UserEvents::EventType_C2S_Login:
		{
			auto LoginData = RecvEventData->data_as_C2S_Login();
			if (LoginData)
			{
				//이미 인증된 소켓의 중복 로그인 요청 무시
				if (SessionManager.Session.find(ClientSocket) == SessionManager.Session.end())
				{
					const char* LoginUserId = LoginData->user_id() ? LoginData->user_id()->c_str() : "";
					const char* LoginPassword = LoginData->password() ? LoginData->password()->c_str() : "";
					ProcessLogin(ClientSocket, LoginUserId, LoginPassword);
				}
			}
		}
		break;

		case UserEvents::EventType_C2S_PlayerChat:
		{
			auto ChatData = RecvEventData->data_as_C2S_PlayerChat();
			if (ChatData)
			{
				// relay chat only for authenticated sessions (session key = client socket)
				auto FindPlayer = SessionManager.Session.find(ClientSocket);
				if (FindPlayer != SessionManager.Session.end())
				{
					const char* ChatMessage = ChatData->message() ? ChatData->message()->c_str() : "";
					size_t MessageLen = strlen(ChatMessage);

					// empty or longer than 255 bytes -> ignore
					if (MessageLen > 0 && MessageLen <= 255)
					{
						SendAllChatData(FindPlayer->second, ChatMessage);
						std::cout << "[CHAT] " << FindPlayer->second.UserID << std::endl;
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

void SendAllChatData(const PlayerInfo& FromPlayer, const char* Message)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	CreateS2C_PlayerChat(SendBuilder, (int)FromPlayer.PlayerID, FromPlayer.UserID.c_str(), Message);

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

//PostgreSQL membership DB 연결
bool InitMembershipDb()
{
	try
	{
		MembershipDb = new pqxx::connection(
			"host=127.0.0.1 port=5432 dbname=membership user=postgres password=helloworld");

		std::cout << "Membership DB connected." << std::endl;
		return true;
	}
	catch (const std::exception& e)
	{
		std::cout << "Membership DB connect failed: " << e.what() << std::endl;
		return false;
	}
}

//CP949 리터럴을 UTF-8로 변환 (와이어 인증 메시지는 UTF-8)
std::string ToUtf8(const std::string& Cp949Str)
{
	if (Cp949Str.empty())
	{
		return Cp949Str;
	}

	int WideLength = MultiByteToWideChar(949, 0, Cp949Str.c_str(), (int)Cp949Str.size(), nullptr, 0);
	if (WideLength <= 0)
	{
		return Cp949Str;
	}

	std::wstring WideBuf(WideLength, 0);
	MultiByteToWideChar(949, 0, Cp949Str.c_str(), (int)Cp949Str.size(), &WideBuf[0], WideLength);

	int Utf8Length = WideCharToMultiByte(CP_UTF8, 0, WideBuf.c_str(), WideLength, nullptr, 0, nullptr, nullptr);
	if (Utf8Length <= 0)
	{
		return Cp949Str;
	}

	std::string Utf8Buf(Utf8Length, 0);
	WideCharToMultiByte(CP_UTF8, 0, WideBuf.c_str(), WideLength, &Utf8Buf[0], Utf8Length, nullptr, nullptr);

	return Utf8Buf;
}

//인증 결과 패킷 전송
void SendAuthResult(SOCKET ClientSocket, UserEvents::AuthResult Result, const char* Message)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	auto AuthData = UserEvents::CreateS2C_AuthResult(SendBuilder,
		Result,
		SendBuilder.CreateString(Message)
	);

	auto EventData = UserEvents::CreateEventData(SendBuilder,
		GetTimeStamp(),
		UserEvents::EventType_S2C_AuthResult,
		AuthData.Union());

	SendBuilder.Finish(EventData);

	SendPacket(ClientSocket, SendBuilder);
}

//인증 성공한 클라이언트를 플레이어 등록 (스폰 정보 브로드캐스트 포함)
void RegisterAuthenticatedPlayer(SOCKET ClientSocket, const std::string& UserId, const std::string& Utf8DisplayName)
{
	//서버에 신규 유저 등록
	PlayerInfo NewPlayer;
	NewPlayer.PlayerID = ClientSocket;
	NewPlayer.UserID = UserId;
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

	//환영 메시지 (CP949 리터럴 + UTF-8 이름 -> UTF-8 조립)
	std::string WelcomeMessage = ToUtf8("환영합니다, ") + Utf8DisplayName + ToUtf8("님!");
	SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthSuccess, WelcomeMessage.c_str());

	SendUserID(ClientSocket);

	SessionManager.Add(ClientSocket, NewPlayer);
	for (const auto& SendPlayer : SessionManager.Session)
	{
		SendAllSpawnPlayers(SendPlayer.second);
	}

	std::cout << "Player authenticated. user_id: " << UserId << std::endl;
}

//회원가입: user_tbl에 신규 사용자 등록 후 인증
void ProcessJoin(SOCKET ClientSocket, const char* UserId, const char* Password, const char* Name)
{
	//빈 값 검증
	if (UserId[0] == 0 || Password[0] == 0 || Name[0] == 0)
	{
		SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthInvalidInput, ToUtf8("아이디/비밀번호/이름을 모두 입력하세요.").c_str());
		return;
	}

	//클라이언트 입력은 이미 UTF-8 (SDL_TEXTINPUT) - 그대로 DB에 사용
	std::string Utf8UserId = UserId;
	std::string Utf8Password = Password;
	std::string Utf8Name = Name;

	try
	{
		pqxx::work Tx(*MembershipDb);

		//중복 아이디 확인
		pqxx::result Exists = Tx.exec("SELECT 1 FROM user_tbl WHERE user_id = $1", pqxx::params(Tx, Utf8UserId));

		if (!Exists.empty())
		{
			Tx.abort();
			SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthDuplicateUser, ToUtf8("이미 사용 중인 아이디입니다.").c_str());
			return;
		}

		Tx.exec("INSERT INTO user_tbl (user_id, password, name) VALUES ($1, $2, $3)",
			pqxx::params(Tx, Utf8UserId, Utf8Password, Utf8Name));

		Tx.commit();
	}
	catch (const pqxx::unique_violation&)
	{
		//유니크 제약 위반 (동시 요청) - 중복 아이디로 처리
		SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthDuplicateUser, ToUtf8("이미 사용 중인 아이디입니다.").c_str());
		return;
	}
	catch (const std::exception& e)
	{
		std::cout << "Join failed: " << e.what() << std::endl;
		SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthDbError, ToUtf8("서버 오류가 발생했습니다. 잠시 후 다시 시도하세요.").c_str());
		return;
	}

	std::cout << "New user joined. user_id: " << UserId << std::endl;
	RegisterAuthenticatedPlayer(ClientSocket, UserId, Utf8Name);
}

//로그인: user_tbl에서 아이디/비밀번호 확인 후 인증
void ProcessLogin(SOCKET ClientSocket, const char* UserId, const char* Password)
{
	//빈 값 검증
	if (UserId[0] == 0 || Password[0] == 0)
	{
		SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthInvalidInput, ToUtf8("아이디와 비밀번호를 입력하세요.").c_str());
		return;
	}

	//클라이언트 입력은 이미 UTF-8 (SDL_TEXTINPUT) - 그대로 DB에 사용
	std::string Utf8UserId = UserId;
	std::string Utf8Password = Password;

	std::string StoredPassword;
	std::string Utf8Name;

	try
	{
		pqxx::nontransaction Tx(*MembershipDb);

		pqxx::result Found = Tx.exec("SELECT password, name FROM user_tbl WHERE user_id = $1", pqxx::params(Tx, Utf8UserId));

		if (Found.empty())
		{
			SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthUserNotFound, ToUtf8("존재하지 않는 아이디입니다.").c_str());
			return;
		}

		StoredPassword = Found[0]["password"].as<std::string>();
		Utf8Name = Found[0]["name"].as<std::string>();
	}
	catch (const std::exception& e)
	{
		std::cout << "Login failed: " << e.what() << std::endl;
		SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthDbError, ToUtf8("서버 오류가 발생했습니다. 잠시 후 다시 시도하세요.").c_str());
		return;
	}

	if (StoredPassword != Utf8Password)
	{
		SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthWrongPassword, ToUtf8("비밀번호가 일치하지 않습니다.").c_str());
		return;
	}

		//duplicate login guard - reject if this user_id already has an active session
		for (const auto& ExistingSession : SessionManager.Session)
		{
			if (ExistingSession.second.UserID == UserId)
			{
				SendAuthResult(ClientSocket, UserEvents::AuthResult_AuthDuplicateUser, ToUtf8("이미 로그인된 계정입니다.").c_str());
				return;
			}
		}
	RegisterAuthenticatedPlayer(ClientSocket, UserId, Utf8Name);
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