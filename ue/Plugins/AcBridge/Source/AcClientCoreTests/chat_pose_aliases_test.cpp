#include "AcCore/AcDatChatPoses.h"

#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

// The aliases /emotes lists (#5971): every alias whose motion has a pose, folded to lower case, in order.

static void PutU16(std::vector<uint8_t>& Bytes, uint16_t Value)
{
	Bytes.push_back(static_cast<uint8_t>(Value));
	Bytes.push_back(static_cast<uint8_t>(Value >> 8));
}

static void PutU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	PutU16(Bytes, static_cast<uint16_t>(Value));
	PutU16(Bytes, static_cast<uint16_t>(Value >> 16));
}

static void PutText(std::vector<uint8_t>& Bytes, const std::string& Text)
{
	PutU16(Bytes, static_cast<uint16_t>(Text.size()));
	Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	while (Bytes.size() % 4)
	{
		Bytes.push_back(0);
	}
}

int main()
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, AcCore::FDatChatPoseTable::FileId);
	PutU16(Bytes, 4);
	PutU16(Bytes, 4);
	PutText(Bytes, "Wave");
	PutText(Bytes, "Wave");
	PutText(Bytes, "bow");
	PutText(Bytes, "BowDeep");
	PutText(Bytes, "Orphan");
	PutText(Bytes, "NoSuchMotion");
	PutText(Bytes, "AKIMBO");
	PutText(Bytes, "Akimbo");
	PutU16(Bytes, 3);
	PutU16(Bytes, 4);
	for (const char* Motion : {"Wave", "BowDeep", "Akimbo"})
	{
		PutText(Bytes, Motion);
		PutText(Bytes, "You do it.");
		PutText(Bytes, "");
	}

	AcCore::FDatChatPoseTable Table;
	assert(Table.Decode(Bytes.data(), Bytes.size()));
	const std::vector<std::string> Expected = {"akimbo", "bow", "wave"};
	assert(Table.UsableAliases() == Expected); // "orphan" has no pose, so a chat line cannot use it.

	AcCore::FDatChatPoseTable Empty;
	assert(Empty.UsableAliases().empty());
	return 0;
}
