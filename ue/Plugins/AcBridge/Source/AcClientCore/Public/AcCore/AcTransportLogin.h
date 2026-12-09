#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcClientRuleProfile.h"

#include "AcCore/AcTransportPacket.h"

#include <string>
#include <string_view>

namespace AcCore
{
	struct FTransportLogon
	{
		uint32_t Type = 0;
		uint32_t Flags = 0;
		uint32_t ConnectionSequence = 0;
		std::string Account;
		std::optional<std::string> AccountToLogonAs;
		std::vector<uint8_t> CryptoData;
		std::vector<uint8_t> ExtraData;
		std::string Version{RetailLogonVersion};
	};

	struct FTransportConnectRequest
	{
		double ServerTime = 0;
		uint64_t Cookie = 0;
		uint32_t WireAssignedId = 0;
		uint32_t ReceiveSeed = 0;
		uint32_t SendSeed = 0;
	};

	AC_CORE_API bool MakeTransportPasswordAuth(std::string_view Account, std::string_view Password,
		uint32_t ConnectionSequence, FTransportLogon& OutAuth);
	bool EncodeTransportLogon(const FTransportLogon& Auth, FTransportOption& OutOption);
	bool DecodeTransportConnectRequest(const FTransportOption& Option, FTransportConnectRequest& OutRequest);
	FTransportOption MakeTransportConnectResponse(uint64_t Cookie);
}
