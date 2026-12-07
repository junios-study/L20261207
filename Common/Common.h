#pragma once

#define NOMINMAX

#include <iostream>
#include <WinSock2.h>
#include <string>

#include "flatbuffers/flatbuffers.h"
#include "UserEvents_generated.h"

ULONGLONG GetTimeStamp()
{
	return GetTickCount64();
}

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

int RecvPacket(SOCKET Receiver, flatbuffers::FlatBufferBuilder& Builder)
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
	RecvBytes = recv(Receiver, (char*)Builder.GetBufferPointer(), PacketSize, MSG_WAITALL);

	return RecvBytes;
}