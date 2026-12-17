#pragma once

#define NOMINMAX

#include <iostream>
#include <WinSock2.h>
#include <string>
#include <map>

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"

ULONGLONG GetTimeStamp()
{
	return GetTickCount64();
}


//[][][][]  [][][][][]... flatbuffer로 만든 패킷
int SendPacket(SOCKET Receiver, flatbuffers::FlatBufferBuilder& Builder)
{
	//메세지 크기
	//[][][][]
	int PacketSize = (int)Builder.GetSize();

	int SendPakcetSize = htonl(PacketSize);
	//4byte
	//header - 패킷 사이즈
	int SentBytes = send(Receiver, (char*)&SendPakcetSize, sizeof(SendPakcetSize), 0);
	if (SentBytes <= 0)
	{
		return SentBytes;
	}
	//실제 패킷 크기는 다 다름
	SentBytes = send(Receiver, (char*)Builder.GetBufferPointer(), PacketSize, 0);

	return SentBytes;
}

int RecvPacket(SOCKET Receiver, char* OutBuffer)
{
	int PacketSize = 0;
	//4byte
	//header - 패킷 사이즈
	int RecvBytes = recv(Receiver, (char*)&PacketSize, sizeof(PacketSize), MSG_WAITALL);
	if (RecvBytes <= 0)
	{
		return RecvBytes;
	}

	PacketSize = ntohl(PacketSize);

	//실제 패킷 크기는 다 다름
	RecvBytes = recv(Receiver, OutBuffer, PacketSize, MSG_WAITALL);

	return RecvBytes;
}

struct PlayerInfo
{
	SOCKET PlayerID;
	std::string UserID;
	float X;	//X 좌표 (float - 소수점 누적, 부드러운 이동)
	float Y;	//Y 좌표 (float - 소수점 누적, 부드러운 이동)
	int R;
	int G;
	int B;
	int HeldKeys = 0;	//누르고 있는 이동키 비트마스크
};



class FSessionManager
{
public:
	void Add(SOCKET NewPlayerID, const PlayerInfo& NewPlayerInfo);
	void Remove(SOCKET NewPlayerID);


	std::map<SOCKET, PlayerInfo> Session;
};

void FSessionManager::Add(SOCKET NewPlayerID, const PlayerInfo& NewPlayerInfo)
{
	Session[NewPlayerID] = NewPlayerInfo;
}

void FSessionManager::Remove(SOCKET NewPlayerID)
{
	Session.erase(NewPlayerID);
}