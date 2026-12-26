#include "AcCore/AcServerStatusProbe.h"

#include "AcCore/AcTransportLogin.h"

#include <utility>

namespace AcCore
{
	std::vector<uint8_t> MakeServerStatusProbe()
	{
		// ThwargLauncher's public status marker occupies the Logon account
		// field. ACE handles it as a ping and drops the temporary session.
		FTransportLogon Logon;
		Logon.Version = "1802";
		Logon.Type = 1;
		Logon.Account = "acservertracker:jj9h26hcsggc";
		FTransportOption Option;
		if (!EncodeTransportLogon(Logon, Option))
		{
			return {};
		}
		FTransportPacket Packet;
		Packet.Options.push_back(std::move(Option));
		std::vector<uint8_t> Bytes;
		EncodeTransportPacket(Packet, std::nullopt, Bytes);
		return Bytes;
	}

	bool IsOldGdlStatusReply(const uint8_t* Data, size_t Size)
	{
		EOldLoginRefusal Reason{};
		return DecodeOldLoginRefusal(Data, Size, Reason);
	}

	bool IsServerStatusReply(const uint8_t* Data, size_t Size)
	{
		if (IsOldGdlStatusReply(Data, Size))
		{
			return true;
		}
		FTransportPacket Packet;
		if (!DecodeTransportPacket(Data, Size, std::nullopt, Packet) ||
			Packet.Header.Sequence != 0 || Packet.Options.size() != 1)
		{
			return false;
		}

		// ACE challenges the probe; GDLE rejects it before sending a challenge.
		const ETransportOption Type = Packet.Options.front().Type;
		return Type == ETransportOption::ConnectRequest || Type == ETransportOption::NetError;
	}
}
