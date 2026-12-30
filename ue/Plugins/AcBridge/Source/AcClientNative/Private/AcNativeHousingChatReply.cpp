#include "AcNativeHousingChatReply.h"

#include "Misc/CString.h"
#include "Misc/Crc.h"
#include "ac_bridge_protocol.h"

#include <algorithm>

/** The server sends a reply in one burst. */
static constexpr double HousingChatReplyQuietSeconds = 0.5;

static bool IsHousingChatLine(std::string_view Line, const char* Expected)
{
	return FCStringAnsi::Stricmp(std::string(Line).c_str(), Expected) == 0;
}

/** "   Public: Allow" or "   Public: Deny", without its indent. */
static bool ReadHousingChatSetting(std::string_view Line, const std::string& Name, bool& bOutAllowed)
{
	bOutAllowed = IsHousingChatLine(Line, (Name + ": Allow").c_str());
	return bOutAllowed || IsHousingChatLine(Line, (Name + ": Deny").c_str());
}

bool FAcNativeHousingChatReply::Read(std::string_view Line, double Now)
{
	while (!Line.empty() && (Line.back() == '\n' || Line.back() == '\r' || Line.back() == ' '))
	{
		Line.remove_suffix(1);
	}
	if (IsHousingChatLine(Line, "Access:"))
	{
		List = {};
		Step = EStep::PublicAccess;
	}
	else if (Step == EStep::Idle || Step == EStep::Complete)
	{
		return false;
	}
	else if (!ReadStep(Line))
	{
		// Another line ends a list of storage names, and anything else is no reply after all.
		Step = Step == EStep::StorageNames ? EStep::Complete : EStep::Idle;
		return false;
	}
	LastLineTime = Now;
	return true;
}

bool FAcNativeHousingChatReply::ReadStep(std::string_view Line)
{
	const size_t Indent = std::min(Line.find_first_not_of(' '), Line.size());
	const std::string_view Entry = Line.substr(Indent);
	bool bAllowed = false;
	const auto ReadSetting = [&](const char* Name, uint32 Flag, EStep Next)
	{
		if (!Indent || !ReadHousingChatSetting(Entry, Name, bAllowed))
		{
			return false;
		}
		List.Bitmask |= bAllowed ? Flag : 0u;
		Step = Next;
		return true;
	};
	switch (Step)
	{
	case EStep::PublicAccess:
		return ReadSetting("Public", AC_HOUSING_HAR_OPEN, EStep::AllegianceAccess);
	case EStep::AllegianceAccess:
		return ReadSetting("Allegiance", AC_HOUSING_HAR_ALLEGIANCE_GUEST, EStep::Storage);
	case EStep::Storage:
		Step = EStep::PublicStorage;
		return !Indent && IsHousingChatLine(Line, "Storage:");
	case EStep::PublicStorage:
		// The access record has no such setting, and neither has the Property tab.
		return ReadSetting("Public", 0u, EStep::AllegianceStorage);
	case EStep::AllegianceStorage:
		return ReadSetting("Allegiance", AC_HOUSING_HAR_ALLEGIANCE_STORAGE, EStep::Guests);
	case EStep::Guests:
		// The server's own spelling, and the right one should it ever be mended.
		if (IsHousingChatLine(Line, "Your dwelling's acess list is empty.") ||
			IsHousingChatLine(Line, "Your dwelling's access list is empty."))
		{
			Step = EStep::StorageGuests;
			return true;
		}
		Step = EStep::GuestNames;
		return IsHousingChatLine(Line, "Access List:");
	case EStep::GuestNames:
		if (Indent)
		{
			return ReadGuest(Entry, false);
		}
		[[fallthrough]];
	case EStep::StorageGuests:
		if (IsHousingChatLine(Line, "Your dwelling's storage access list is empty."))
		{
			Step = EStep::Complete;
			return true;
		}
		Step = EStep::Idle;
		if (IsHousingChatLine(Line, "Storage Access list:"))
		{
			Step = EStep::StorageNames;
			return true;
		}
		return false;
	case EStep::StorageNames:
		return Indent && ReadGuest(Entry, true);
	default:
		return false;
	}
}

bool FAcNativeHousingChatReply::ReadGuest(std::string_view Line, bool bStorage)
{
	if (Line.empty())
	{
		return false;
	}
	const std::string Name(Line);
	const std::vector<AcCore::FHouseGuest>::iterator Known = std::find_if(List.Guests.begin(), List.Guests.end(),
		[&Name](const AcCore::FHouseGuest& Guest)
		{
			return FCStringAnsi::Stricmp(Guest.Name.c_str(), Name.c_str()) == 0;
		});
	if (Known != List.Guests.end())
	{
		Known->StoragePermission |= bStorage ? 1 : 0;
		return true;
	}
	AcCore::FHouseGuest& Guest = List.Guests.emplace_back();
	// The server names no ids. The Property tab only tells its rows apart by them, so one that stays with the name does.
	Guest.ObjectId = std::max(FCrc::StrCrc32(Name.c_str()), 1u);
	Guest.StoragePermission = bStorage ? 1 : 0;
	Guest.Name = Name;
	return true;
}

std::optional<AcCore::FHouseAccessRestrictions> FAcNativeHousingChatReply::Take(double Now)
{
	if (Step != EStep::Complete && (Step != EStep::StorageNames || Now < LastLineTime + HousingChatReplyQuietSeconds))
	{
		return std::nullopt;
	}
	Step = EStep::Idle;
	return std::move(List);
}
