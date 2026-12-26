#include "AcCore/AcTransportLogin.h"

#include "AcCore/AcByteReader.h"

#include <utility>

namespace AcCore
{
	static constexpr size_t MaxLogonBodySize = TransportMaxDatagramSize - TransportHeaderSize;

	template<typename ValueType>
	static void AppendLogonValue(std::vector<uint8_t>& Bytes, ValueType Value)
	{
		const auto* First = reinterpret_cast<const uint8_t*>(&Value);
		Bytes.insert(Bytes.end(), First, First + sizeof(Value));
	}

	static constexpr size_t GetPackedLogonStringSize(std::string_view String)
	{
		return (2 + String.size() + 3) & ~size_t{3};
	}

	static void AppendLogonString(std::vector<uint8_t>& Bytes, std::string_view String)
	{
		const size_t End = Bytes.size() + GetPackedLogonStringSize(String);
		AppendLogonValue(Bytes, static_cast<uint16_t>(String.size()));
		Bytes.insert(Bytes.end(), String.begin(), String.end());
		Bytes.resize(End, 0);
	}

	static void AppendLogonBuffer(std::vector<uint8_t>& Bytes, const std::vector<uint8_t>& Buffer)
	{
		AppendLogonValue(Bytes, static_cast<uint32_t>(Buffer.size()));
		Bytes.insert(Bytes.end(), Buffer.begin(), Buffer.end());
	}

	bool MakeTransportPasswordAuth(std::string_view Account, std::string_view Password,
		uint32_t ConnectionSequence, FTransportLogon& OutAuth)
	{
		OutAuth = {};
		if (Account.empty() || Password.empty() || Account.size() > MaxLogonBodySize ||
			Password.size() > MaxLogonBodySize || Account.find('\0') != std::string_view::npos ||
			Password.find('\0') != std::string_view::npos)
		{
			return false;
		}
		const uint32_t Length = static_cast<uint32_t>(Password.size());
		FTransportLogon Auth;
		Auth.Type = 2;
		Auth.ConnectionSequence = ConnectionSequence;
		Auth.Account.assign(Account);
		if (Length <= 0x7F)
		{
			Auth.ExtraData.push_back(static_cast<uint8_t>(Length));
		}
		else if (Length <= 0x3FFF)
		{
			Auth.ExtraData.push_back(static_cast<uint8_t>(0x80 | (Length >> 8)));
			Auth.ExtraData.push_back(static_cast<uint8_t>(Length));
		}
		else
		{
			Auth.ExtraData.push_back(static_cast<uint8_t>(0xC0 | (Length >> 24)));
			Auth.ExtraData.push_back(static_cast<uint8_t>(Length >> 16));
			AppendLogonValue(Auth.ExtraData, static_cast<uint16_t>(Length));
		}
		constexpr size_t RetailPreambleSize = GetPackedLogonStringSize(RetailLogonVersion) + sizeof(uint32_t);
		const size_t BodySize = RetailPreambleSize + 20 + GetPackedLogonStringSize(Account) +
			Auth.ExtraData.size() + Password.size();
		if (BodySize > MaxLogonBodySize)
		{
			return false;
		}
		Auth.ExtraData.insert(Auth.ExtraData.end(), Password.begin(), Password.end());
		OutAuth = std::move(Auth);
		return true;
	}

	bool MakeTransportAccountPasswordAuth(std::string_view Account, std::string_view Password,
		uint32_t ConnectionSequence, FTransportLogon& OutAuth)
	{
		OutAuth = {};
		constexpr size_t RetailPreambleSize = GetPackedLogonStringSize(RetailLogonVersion) + sizeof(uint32_t);
		if (Account.empty() || Password.empty() || Account.size() > MaxLogonBodySize ||
			Password.size() > MaxLogonBodySize || Account.find('\0') != std::string_view::npos ||
			Account.find(':') != std::string_view::npos || Password.find('\0') != std::string_view::npos ||
			RetailPreambleSize + 20 + 2 + Account.size() + 1 + Password.size() + 3 > MaxLogonBodySize)
		{
			return false;
		}
		OutAuth.Type = 1;
		OutAuth.ConnectionSequence = ConnectionSequence;
		// Reserved first, so no reallocation leaves the password in freed memory. The caller clears it after use.
		OutAuth.Account.reserve(Account.size() + 1 + Password.size());
		OutAuth.Account.append(Account).append(1, ':').append(Password);
		return true;
	}

	bool EncodeTransportLogon(const FTransportLogon& Auth, FTransportOption& OutOption)
	{
		OutOption = {};
		const bool bAlternateAccount = Auth.AccountToLogonAs.has_value();
		if (Auth.Version.empty() || Auth.Version.size() > MaxLogonBodySize ||
			Auth.Version.find('\0') != std::string::npos ||
			bAlternateAccount != ((Auth.Flags & 2) != 0) || Auth.Account.size() > MaxLogonBodySize ||
			(bAlternateAccount && Auth.AccountToLogonAs->size() > MaxLogonBodySize) ||
			Auth.CryptoData.size() > MaxLogonBodySize || Auth.ExtraData.size() > MaxLogonBodySize)
		{
			return false;
		}
		const size_t AuthSize = 20 + GetPackedLogonStringSize(Auth.Account) +
			(bAlternateAccount ? GetPackedLogonStringSize(*Auth.AccountToLogonAs) : 0) +
			Auth.CryptoData.size() + Auth.ExtraData.size();
		const size_t PreambleSize = GetPackedLogonStringSize(Auth.Version) + sizeof(uint32_t);
		if (PreambleSize + AuthSize > MaxLogonBodySize)
		{
			return false;
		}

		FTransportOption Option{ETransportOption::Logon, {}};
		std::vector<uint8_t>& Bytes = Option.Bytes;
		Bytes.reserve(PreambleSize + AuthSize);
		AppendLogonString(Bytes, Auth.Version);
		AppendLogonValue(Bytes, static_cast<uint32_t>(AuthSize));
		AppendLogonValue(Bytes, Auth.Type);
		AppendLogonValue(Bytes, Auth.Flags);
		AppendLogonValue(Bytes, Auth.ConnectionSequence);
		AppendLogonString(Bytes, Auth.Account);
		if (bAlternateAccount)
		{
			AppendLogonString(Bytes, *Auth.AccountToLogonAs);
		}
		AppendLogonBuffer(Bytes, Auth.CryptoData);
		AppendLogonBuffer(Bytes, Auth.ExtraData);
		OutOption = std::move(Option);
		return true;
	}

	bool DecodeTransportConnectRequest(const FTransportOption& Option, FTransportConnectRequest& OutRequest)
	{
		OutRequest = {};
		if (Option.Type != ETransportOption::ConnectRequest)
		{
			return false;
		}
		FByteReader Reader(Option.Bytes.data(), Option.Bytes.size());
		FTransportConnectRequest Request;
		uint32_t CookieLow = 0;
		uint32_t CookieHigh = 0;
		const uint8_t* Padding = nullptr;
		Reader.ReadF64(Request.ServerTime);
		Reader.ReadU32(CookieLow);
		Reader.ReadU32(CookieHigh);
		Reader.ReadU32(Request.WireAssignedId);
		Reader.ReadU32(Request.ReceiveSeed);
		Reader.ReadU32(Request.SendSeed);
		if (!Reader.ReadBytes(4, Padding))
		{
			return false;
		}
		Request.Cookie = (static_cast<uint64_t>(CookieHigh) << 32) | CookieLow;
		OutRequest = Request;
		return true;
	}

	FTransportOption MakeTransportConnectResponse(uint64_t Cookie)
	{
		FTransportOption Response{ETransportOption::ConnectResponse, {}};
		AppendLogonValue(Response.Bytes, Cookie);
		return Response;
	}
}
