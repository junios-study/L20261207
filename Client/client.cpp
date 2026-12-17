#define _WINSOCK_DEPRECATED_NO_WARNINGS

#define NOMINMAX


#include <iostream>
#include <string>
#include <cstdlib>	//atoi

#include <WinSock2.h>
#include <Windows.h>
#include <process.h> //windows api
#include <mutex> //c++ STL
#include <vector> //std::vector (chat lines)
#include "SDL.h"
#include <SDL_ttf.h>

#pragma comment(lib, "SDL2main")
#pragma comment(lib, "SDL2")
#pragma comment(lib, "SDL2_ttf")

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

TTF_Font* AuthFont;	//인증 UI 한글 폰트 (UTF-8 텍스트 렌더링)

//인증 입력 필드 인덱스
enum EAuthFieldIndex
{
	AUTH_FIELD_USERID = 0,
	AUTH_FIELD_PASSWORD,
	AUTH_FIELD_NAME,
	AUTH_FIELD_MAX
};

//인증 요청 결과
enum EAuthSubmitResult
{
	AUTH_SUBMIT_DISCONNECTED,
	AUTH_SUBMIT_SUCCESS,
	AUTH_SUBMIT_FAILED
};

//인증 UI 상태
int AuthMode;					//1=로그인, 2=가입
std::string AuthUserId;
std::string AuthPassword;
std::string AuthName;
int AuthFieldIndex;				//활성 입력 필드 인덱스
std::string AuthStatusText;		//표시할 상태 메시지 (오류/성공)
bool AuthStatusIsError;

std::mutex SessionLock;

FSessionManager SessionManager;

//chat state (all strings UTF-8): Enter opens input, Enter sends, Esc cancels
bool ChatMode = false;
std::string ChatInput;
std::mutex ChatLock;
std::vector<std::string> ChatLines;

const int MAX_CHAT_LINES = 5;
const int MAX_CHAT_INPUT_CHARS = 60;


void CreateC2S_PlayerChat(flatbuffers::FlatBufferBuilder& Builder, int PlayerID, const char* UserID, const char* Message);

void ProcessPacket(SOCKET ClientSocket, const char* OutBuffer);

unsigned RecvThread(void* Arg);
unsigned SendThread(void* Arg);

void Render();
void SendPlayerMove(SOCKET ServerSocket, int KeyCode, int State);

void SendChatMessage(SOCKET ServerSocket);
int CountUtf8Chars(const std::string& Str);
void EraseLastUtf8Char(std::string& Str);
bool Authenticate(SOCKET ServerSocket);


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
	//SDL 초기화 - 창을 먼저 생성 (인증 UI + 게임 렌더링 공용)
	if (SDL_Init(SDL_INIT_VIDEO) != 0)
	{
		std::cout << "SDL_Init failed: " << SDL_GetError() << std::endl;
		closesocket(ServerSocket);
		WSACleanup();
		return 1;
	}

	MyWindow = SDL_CreateWindow("Jinyoung must hanwoo.", 100, 100, 800, 600, SDL_WINDOW_SHOWN);
	MyRenderer = SDL_CreateRenderer(MyWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);

	//한글 폰트 로드 (UTF-8 텍스트 렌더링)
	TTF_Init();
	AuthFont = TTF_OpenFont("C:\\Windows\\Fonts\\malgun.ttf", 22);
	if (!AuthFont)
	{
		AuthFont = TTF_OpenFont("C:\\Windows\\Fonts\\segoeui.ttf", 22);
	}
	if (!AuthFont)
	{
		std::cout << "Font load failed (text may not render): " << TTF_GetError() << std::endl;
	}

	//membership 인증 (로그인/가입) - 인증 성공해야 게임 시작
	if (Authenticate(ServerSocket))
	{
		srand((unsigned int)time(0));

		HANDLE ThreadHandle[2] = { 0, };

		//포인터의 종류를 가리지 않겠음. void* 물이랑 형태가 없다.
		//void* i;

		ThreadHandle[1] = (HANDLE)_beginthreadex(nullptr, 0, RecvThread, (void*)&ServerSocket, 0, nullptr);

		//SDL keyboard/mouse events are only generated when the message pump runs on the
		//thread that owns the SDL window (this main thread). Polling from a worker thread
		//never sees the key messages, so the game loop (input + render) runs here.
		//RecvThread handles network receive only.
		while (bIsRunning)
		{
			while (SDL_PollEvent(&MyEvent))
			{
				switch (MyEvent.type)
				{
					case SDL_QUIT:
						bIsRunning = false;
					break;

					case SDL_KEYDOWN:
					{
						SDL_Keycode KeyCode = MyEvent.key.keysym.sym;
						if (MyEvent.key.repeat != 0)
							break;

							// chat : Enter opens the input mode (when not chatting)
							if (!ChatMode && (KeyCode == SDLK_RETURN || KeyCode == SDLK_KP_ENTER))
							{
								ChatMode = true;
								ChatInput.clear();
								break;
							}

							// in chat mode : movement keys are ignored, Enter=send / Esc=cancel / Backspace=erase
							if (ChatMode)
							{
								switch (KeyCode)
								{
								case SDLK_RETURN:
								case SDLK_KP_ENTER:
									SendChatMessage(ServerSocket);
									ChatMode = false;
									ChatInput.clear();
									break;
								case SDLK_ESCAPE:
									ChatMode = false;
									ChatInput.clear();
									break;
								case SDLK_BACKSPACE:
									if (!ChatInput.empty())
									{
										EraseLastUtf8Char(ChatInput);
									}
									break;
								}
								break;
							}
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

					case SDL_TEXTINPUT:
					{
						if (ChatMode)
						{
							ChatInput += MyEvent.text.text;
							while (CountUtf8Chars(ChatInput) > MAX_CHAT_INPUT_CHARS)
							{
								EraseLastUtf8Char(ChatInput);
							}
						}
					}
					break;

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
						break;
					}
				}

				if (!bIsRunning)
					break;
			}

			if (!bIsRunning)
			break;

			Render();
			SDL_Delay(16);
		}

		//unblock RecvThread's blocking recv, then wait for it to finish
		shutdown(ServerSocket, SD_BOTH);
		WaitForSingleObject(ThreadHandle[1], INFINITE);
	}
	//while (true)
	//{
	//	Sleep(0);
	//}





	//SDL/font 정리
	if (AuthFont)
	{
		TTF_CloseFont(AuthFont);
	}
	TTF_Quit();
	SDL_DestroyRenderer(MyRenderer);
	SDL_DestroyWindow(MyWindow);
	SDL_Quit();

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

	//std::cout << RecvEventData->timestamp() << std::endl;

	switch (RecvEventData->data_type())
	{
		case UserEvents::EventType_S2C_PlayerChat:
		{
			auto ChatData = RecvEventData->data_as_S2C_PlayerChat();
			if (ChatData)
			{
				const char* ChatUserID = ChatData->user_id() ? ChatData->user_id()->c_str() : "";
				const char* ChatMessage = ChatData->message() ? ChatData->message()->c_str() : "";

				std::string ChatLine;
				ChatLine += ChatUserID;
				ChatLine += " : ";
				ChatLine += ChatMessage;

				{
					std::lock_guard<std::mutex> ChatGuard(ChatLock);
					ChatLines.push_back(ChatLine);
					while ((int)ChatLines.size() > MAX_CHAT_LINES)
					{
						ChatLines.erase(ChatLines.begin());
					}
				}

				std::cout << "[CHAT] " << ChatLine << std::endl;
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
 

//CP949 소스 리터럴을 UTF-8로 변환 (SDL_ttf 렌더링/와이어 인코딩은 UTF-8)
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

//UTF-8 문자 개수 세기 (비밀번호 마스킹용)
int CountUtf8Chars(const std::string& Str)
{
	int Count = 0;
	for (size_t i = 0; i < Str.size(); ++i)
	{
		if (((unsigned char)Str[i] & 0xC0) != 0x80)
		{
			Count++;
		}
	}
	return Count;
}

//비밀번호를 별표로 마스킹
std::string MaskUtf8Password(const std::string& Password)
{
	return std::string(CountUtf8Chars(Password), '*');
}

//마지막 UTF-8 문자 지우기 (백스페이스)
void EraseLastUtf8Char(std::string& Str)
{
	if (Str.empty())
	{
		return;
	}

	size_t Pos = Str.size() - 1;
	while (Pos > 0 && ((unsigned char)Str[Pos] & 0xC0) == 0x80)
	{
		Pos--;
	}
	Str.erase(Pos);
}

//UTF-8 텍스트 렌더링 (SDL_ttf - Malgun Gothic 폰트)
void DrawTextUtf8(SDL_Renderer* Renderer, const std::string& Utf8Text, int X, int Y, Uint8 R, Uint8 G, Uint8 B)
{
	if (!Renderer || Utf8Text.empty() || !AuthFont)
	{
		return;
	}

	SDL_Color TextColor{ R, G, B, 255 };
	SDL_Surface* TextSurface = TTF_RenderUTF8_Blended(AuthFont, Utf8Text.c_str(), TextColor);
	if (!TextSurface)
	{
		return;
	}

	SDL_Texture* TextTexture = SDL_CreateTextureFromSurface(Renderer, TextSurface);
	SDL_FreeSurface(TextSurface);
	if (!TextTexture)
	{
		return;
	}

	int TextureW = 0;
	int TextureH = 0;
	SDL_QueryTexture(TextTexture, nullptr, nullptr, &TextureW, &TextureH);

	SDL_Rect DestRect{ X, Y, TextureW, TextureH };
	SDL_RenderCopy(Renderer, TextTexture, nullptr, &DestRect);
	SDL_DestroyTexture(TextTexture);
}

//UTF-8 텍스트 폭 측정 (가운데 정렬용)
int TextWidthUtf8(const std::string& Utf8Text)
{
	if (Utf8Text.empty() || !AuthFont)
	{
		return 0;
	}

	int TextW = 0;
	int TextH = 0;
	TTF_SizeUTF8(AuthFont, Utf8Text.c_str(), &TextW, &TextH);
	return TextW;
}

//활성 입력 필드 포인터
std::string* GetAuthFieldPtr(int FieldIndex)
{
	switch (FieldIndex)
	{
		case AUTH_FIELD_USERID:
			return &AuthUserId;
		case AUTH_FIELD_PASSWORD:
			return &AuthPassword;
		case AUTH_FIELD_NAME:
			return &AuthName;
	}
	return &AuthUserId;
}

//인증 화면 렌더링 (로그인/가입 UI)
void RenderAuthScreen()
{
	//어두운 배경
	SDL_SetRenderDrawColor(MyRenderer, 30, 30, 38, 255);
	SDL_RenderClear(MyRenderer);

	//제목 (가운데 정렬)
	std::string TitleText = (AuthMode == 2) ? ToUtf8("회원가입") : ToUtf8("로그인");
	int TitleW = TextWidthUtf8(TitleText);
	DrawTextUtf8(MyRenderer, TitleText, (800 - TitleW) / 2, 40, 255, 255, 255);

	//모드 선택 박스 (로그인 / 가입하기)
	const int ModeBoxY = 110;
	const int ModeBoxW = 200;
	const int ModeBoxH = 40;
	const int ModeBoxX[2] = { 170, 430 };
	const char* ModeText[2] = { "로그인", "가입하기" };

	for (int i = 0; i < 2; ++i)
	{
		SDL_Rect ModeBox{ ModeBoxX[i], ModeBoxY, ModeBoxW, ModeBoxH };

		if (AuthMode == i + 1)
		{
			//선택된 모드 - 노란 테두리
			SDL_SetRenderDrawColor(MyRenderer, 255, 200, 0, 255);
			SDL_RenderDrawRect(MyRenderer, &ModeBox);
		}
		else
		{
			SDL_SetRenderDrawColor(MyRenderer, 110, 110, 120, 255);
			SDL_RenderDrawRect(MyRenderer, &ModeBox);
		}

		std::string ModeTextUtf8 = ToUtf8(ModeText[i]);
		int ModeTextW = TextWidthUtf8(ModeTextUtf8);
		DrawTextUtf8(MyRenderer, ModeTextUtf8, ModeBoxX[i] + (ModeBoxW - ModeTextW) / 2, ModeBoxY + 8, 235, 235, 235);
	}

	//입력 필드 (아이디/비밀번호/이름)
	const int FieldY[AUTH_FIELD_MAX] = { 200, 260, 320 };
	const char* FieldLabel[AUTH_FIELD_MAX] = { "아이디  :  ", "비밀번호  :  ", "이름  :  " };
	const std::string* FieldValues[AUTH_FIELD_MAX] = { &AuthUserId, &AuthPassword, &AuthName };

	int FieldCount = (AuthMode == 2) ? AUTH_FIELD_NAME + 1 : AUTH_FIELD_PASSWORD + 1;

	for (int i = 0; i < FieldCount; ++i)
	{
		//라벨
		DrawTextUtf8(MyRenderer, ToUtf8(FieldLabel[i]), 170, FieldY[i], 225, 225, 225);

		//입력 박스
		SDL_Rect FieldBox{ 330, FieldY[i] - 8, 320, 38 };

		SDL_SetRenderDrawColor(MyRenderer, 45, 45, 56, 255);
		SDL_RenderFillRect(MyRenderer, &FieldBox);

		if (i == AuthFieldIndex)
		{
			//활성 필드 - 노란 테두리
			SDL_SetRenderDrawColor(MyRenderer, 255, 200, 0, 255);
		}
		else
		{
			SDL_SetRenderDrawColor(MyRenderer, 110, 110, 120, 255);
		}
		SDL_RenderDrawRect(MyRenderer, &FieldBox);

		//입력 텍스트 (비밀번호는 마스킹, 활성 필드는 커서 표시)
		std::string DisplayText = *FieldValues[i];
		if (i == AUTH_FIELD_PASSWORD)
		{
			DisplayText = MaskUtf8Password(DisplayText);
		}
		if (i == AuthFieldIndex && (SDL_GetTicks() / 500) % 2 == 0)
		{
			DisplayText += "|";
		}
		DrawTextUtf8(MyRenderer, DisplayText, 342, FieldY[i], 240, 240, 240);
	}

	//조작 안내
	DrawTextUtf8(MyRenderer, ToUtf8("좌/우 : 로그인/가입 전환    Tab/위/아래 : 필드 이동    Enter : 완료    Esc : 종료"), 90, 420, 160, 160, 170);

	//상태 메시지 (오류=빨강, 성공=초록)
	if (!AuthStatusText.empty())
	{
		if (AuthStatusIsError)
		{
			DrawTextUtf8(MyRenderer, AuthStatusText, 90, 480, 255, 100, 100);
		}
		else
		{
			DrawTextUtf8(MyRenderer, AuthStatusText, 90, 480, 120, 230, 120);
		}
	}

	SDL_RenderPresent(MyRenderer);
}

//인증 요청 전송 후 결과 대기
EAuthSubmitResult SubmitAuthRequest(SOCKET ServerSocket)
{
	flatbuffers::FlatBufferBuilder SendBuilder;

	if (AuthMode == 2)
	{
		//가입하기
		auto JoinData = UserEvents::CreateC2S_Join(SendBuilder,
			SendBuilder.CreateString(AuthUserId),
			SendBuilder.CreateString(AuthPassword),
			SendBuilder.CreateString(AuthName)
		);
		auto EventData = UserEvents::CreateEventData(SendBuilder,
			GetTimeStamp(),
			UserEvents::EventType_C2S_Join,
			JoinData.Union());
		SendBuilder.Finish(EventData);
		SendPacket(ServerSocket, SendBuilder);
	}
	else
	{
		//로그인
		auto LoginData = UserEvents::CreateC2S_Login(SendBuilder,
			SendBuilder.CreateString(AuthUserId),
			SendBuilder.CreateString(AuthPassword)
		);
		auto EventData = UserEvents::CreateEventData(SendBuilder,
			GetTimeStamp(),
			UserEvents::EventType_C2S_Login,
			LoginData.Union());
		SendBuilder.Finish(EventData);
		SendPacket(ServerSocket, SendBuilder);
	}

	//인증 결과 대기 (인증 외 패킷이 오면 다시 읽음)
	while (bIsRunning)
	{
		char Buffer[4096] = { 0, };
		int RecvBytes = RecvPacket(ServerSocket, Buffer);
		if (RecvBytes <= 0)
		{
			std::cout << "서버 연결이 끊겼습니다." << std::endl;
			return AUTH_SUBMIT_DISCONNECTED;
		}

		auto RecvEventData = UserEvents::GetEventData(Buffer);
		if (RecvEventData->data_type() != UserEvents::EventType_S2C_AuthResult)
		{
			continue;
		}

		auto AuthData = RecvEventData->data_as_S2C_AuthResult();
		if (!AuthData)
		{
			continue;
		}

		std::string Message = AuthData->message() ? AuthData->message()->str() : "";

		switch (AuthData->result())
		{
			case UserEvents::AuthResult_AuthSuccess:
				AuthStatusText = Message;
				AuthStatusIsError = false;
				UserID = AuthUserId;
				std::cout << "[AUTH] SUCCESS user_id: " << AuthUserId << std::endl;
				return AUTH_SUBMIT_SUCCESS;

			case UserEvents::AuthResult_AuthUserNotFound:
				AuthStatusText = ToUtf8("로그인 실패 : ") + Message;
				AuthStatusIsError = true;
				std::cout << "[AUTH] FAIL user_id: " << AuthUserId << " reason: UserNotFound" << std::endl;
				AuthPassword.clear();
				return AUTH_SUBMIT_FAILED;

			case UserEvents::AuthResult_AuthWrongPassword:
				AuthStatusText = ToUtf8("로그인 실패 : ") + Message;
				AuthStatusIsError = true;
				std::cout << "[AUTH] FAIL user_id: " << AuthUserId << " reason: WrongPassword" << std::endl;
				AuthPassword.clear();
				return AUTH_SUBMIT_FAILED;

			case UserEvents::AuthResult_AuthDuplicateUser:
				AuthStatusText = (AuthMode == 2) ? (ToUtf8("가입 실패 : ") + Message) : (ToUtf8("로그인 실패 : ") + Message);
				AuthStatusIsError = true;
				std::cout << "[AUTH] FAIL user_id: " << AuthUserId << " reason: DuplicateUser" << std::endl;
				AuthPassword.clear();
				return AUTH_SUBMIT_FAILED;

			case UserEvents::AuthResult_AuthInvalidInput:
				AuthStatusText = ToUtf8("입력 오류 : ") + Message;
				AuthStatusIsError = true;
				std::cout << "[AUTH] FAIL reason: InvalidInput" << std::endl;
				return AUTH_SUBMIT_FAILED;

			case UserEvents::AuthResult_AuthDbError:
				AuthStatusText = ToUtf8("서버 오류 : ") + Message;
				AuthStatusIsError = true;
				std::cout << "[AUTH] FAIL reason: DbError" << std::endl;
				return AUTH_SUBMIT_FAILED;
		}

		return AUTH_SUBMIT_FAILED;
	}

	return AUTH_SUBMIT_DISCONNECTED;
}

//membership 인증: SDL2에서 로그인/가입 입력받아 서버에 전달
bool Authenticate(SOCKET ServerSocket)
{
	AuthMode = 1;
	AuthFieldIndex = AUTH_FIELD_USERID;
	AuthStatusText.clear();
	AuthStatusIsError = true;

	while (bIsRunning)
	{
		//SDL 이벤트 처리
		while (SDL_PollEvent(&MyEvent))
		{
			switch (MyEvent.type)
			{
				case SDL_QUIT:
					bIsRunning = false;
					break;

				case SDL_KEYDOWN:
				{
					SDL_Keycode KeyCode = MyEvent.key.keysym.sym;
					if (MyEvent.key.repeat != 0)
						break;

					switch (KeyCode)
					{
						case SDLK_ESCAPE:
							bIsRunning = false;
							break;

						case SDLK_LEFT:
						case SDLK_RIGHT:
							//로그인/가입 전환
							AuthMode = (AuthMode == 1) ? 2 : 1;
							AuthFieldIndex = AUTH_FIELD_USERID;
							AuthPassword.clear();
							AuthName.clear();
							AuthStatusText.clear();
							break;

						case SDLK_TAB:
						case SDLK_DOWN:
						{
							//다음 필드로
							int FieldCount = (AuthMode == 2) ? AUTH_FIELD_NAME + 1 : AUTH_FIELD_PASSWORD + 1;
							AuthFieldIndex = (AuthFieldIndex + 1) % FieldCount;
							break;
						}
						case SDLK_UP:
						{
							//이전 필드로
							int FieldCount = (AuthMode == 2) ? AUTH_FIELD_NAME + 1 : AUTH_FIELD_PASSWORD + 1;
							AuthFieldIndex = (AuthFieldIndex + FieldCount - 1) % FieldCount;
							break;
						}

						case SDLK_BACKSPACE:
							EraseLastUtf8Char(*GetAuthFieldPtr(AuthFieldIndex));
							break;

						case SDLK_RETURN:
						case SDLK_KP_ENTER:
						{
							//빈 값은 전송하지 않음
							if (AuthUserId.empty() || AuthPassword.empty() || (AuthMode == 2 && AuthName.empty()))
							{
								AuthStatusText = ToUtf8("빈 값은 입력할 수 없습니다. 모두 채워주세요.");
								AuthStatusIsError = true;
								break;
							}

							EAuthSubmitResult SubmitResult = SubmitAuthRequest(ServerSocket);

							if (SubmitResult == AUTH_SUBMIT_DISCONNECTED)
							{
								bIsRunning = false;
							}
							else if (SubmitResult == AUTH_SUBMIT_SUCCESS)
							{
								//환영 메시지를 잠시 표시한 후 게임 시작
								RenderAuthScreen();
								SDL_Delay(1200);
								return true;
							}
							//실패: 상태 메시지 표시 후 메뉴로 복귀 (반복문 계속)
							break;
						}
					}
					break;
				}

				case SDL_TEXTINPUT:
				{
					//텍스트 입력 (UTF-8 - 한글 IME 지원)
					*GetAuthFieldPtr(AuthFieldIndex) += MyEvent.text.text;
					break;
				}
			}

			if (!bIsRunning)
				break;
		}

		if (!bIsRunning)
			break;

		RenderAuthScreen();

		SDL_Delay(16);
	}

	return false;
}

unsigned SendThread(void* Arg)
{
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




	// chat overlay (bottom-left) : received lines + input line, hint bottom-right
	{
		std::vector<std::string> ChatSnapshot;
		{
			std::lock_guard<std::mutex> ChatGuard(ChatLock);
			ChatSnapshot = ChatLines;
		}

		std::vector<std::string> DrawLines = ChatSnapshot;
		if (ChatMode)
		{
			DrawLines.push_back(std::string("> ") + ChatInput);
		}

		const int ChatLineHeight = 30;
		int LineY = 600 - ChatLineHeight * (int)DrawLines.size();
		for (const auto& Line : DrawLines)
		{
			bool IsInputLine = ChatMode && (LineY + ChatLineHeight == 600);
			DrawTextUtf8(MyRenderer, Line, 10, LineY,
				IsInputLine ? 255 : 235, IsInputLine ? 220 : 235, IsInputLine ? 80 : 235);
			LineY += ChatLineHeight;
		}

		if (!ChatMode)
		{
			std::string HintUtf8 = ToUtf8("Enter : 채팅");
			int HintW = TextWidthUtf8(HintUtf8);
			DrawTextUtf8(MyRenderer, HintUtf8, 800 - HintW - 10, 600 - ChatLineHeight, 160, 160, 170);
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


//send chat : the server relays to everyone (including the sender), so no local echo
void SendChatMessage(SOCKET ServerSocket)
{
	if (ChatInput.empty())
	{
		return;
	}

	flatbuffers::FlatBufferBuilder SendBuilder;

	// user_id is filled in by the server from the session (anti-spoofing)
	CreateC2S_PlayerChat(SendBuilder, (int)MyPlayerID, "", ChatInput.c_str());

	SendPacket(ServerSocket, SendBuilder);
}