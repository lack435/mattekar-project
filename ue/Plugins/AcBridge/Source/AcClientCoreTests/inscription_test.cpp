#include "AcCore/AcInscription.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cstring>
#include <initializer_list>

using AcCore::FShadowState;
using AcCore::FInboundMessage;
using AcCore::EInboundDecode;
using FBytes = std::vector<uint8_t>;

static FBytes Words(std::initializer_list<uint32_t> Values)
{
	FBytes Bytes;
	for (uint32_t Value : Values)
	{
		for (uint32_t Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
		}
	}
	return Bytes;
}

static void Consume(FShadowState& World, const FBytes& Bytes)
{
	FInboundMessage Message;
	assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
}

static void Create(FShadowState& World, uint32_t Id, const std::string& Name, uint32_t Flags = 2, uint16_t Instance = 1)
{
	FBytes Bytes = Words({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, Instance, 0});
	Bytes.push_back(static_cast<uint8_t>(Name.size()));
	Bytes.push_back(0);
	Bytes.insert(Bytes.end(), Name.begin(), Name.end());
	while (Bytes.size() % 4)
	{
		Bytes.push_back(0);
	}
	const FBytes Tail = Words({0, 1, Flags});
	Bytes.insert(Bytes.end(), Tail.begin(), Tail.end());
	Consume(World, Bytes);
}

int main()
{
	using namespace AcCore;
	constexpr uint32_t Player = 0x50000001;
	constexpr uint32_t Item = 0x80000001;
	constexpr uint32_t Pack = 0x80000002;
	FShadowState World;
	Consume(World, Words({0xF746, Player}));
	Create(World, Player, "Test Player");
	Create(World, Item, "Ring");
	Create(World, Pack, "Pack");
	Consume(World, Words({0xF7B0, Player, 1, 0x22, Pack, Player, 0, 1}));
	Consume(World, Words({0xF7B0, Player, 2, 0x22, Item, Pack, 0, 0}));
	FAppraisalProfile Profile;
	Profile.WireSuccess = 1;
	FInscriptionAppraisal Appraisal = MakeInscriptionAppraisal(World, Profile, Item, 1);
	assert(Appraisal.bSuccessful && Appraisal.bInscribable && Appraisal.Instance == 1);
	const auto Check = [&](std::string_view Text)
	{
		return CheckInscriptionRequest(World, Appraisal, Player, Appraisal.Generation, Text);
	};
	assert(Check("Holtburg") == EInscriptionRefusal::None);
	assert(Check("") == EInscriptionRefusal::Unchanged);
	assert(Check(std::string(512, 'x')) == EInscriptionRefusal::BadText);
	assert(Check(std::string("a\0b", 3)) == EInscriptionRefusal::BadText);
	assert(Check("a\rb") == EInscriptionRefusal::BadText);
	assert(Check("a\nb") == EInscriptionRefusal::None);
	assert(CheckInscriptionRequest(World, Appraisal, Player, 2, "x") == EInscriptionRefusal::Stale);
	assert(CheckInscriptionRequest(World, Appraisal, Player + 1, 1, "x") == EInscriptionRefusal::Stale);
	Profile.Strings.Entries[7].Text = "Old words";
	Profile.Strings.Entries[8].Text = "tEsT pLaYeR";
	Appraisal = MakeInscriptionAppraisal(World, Profile, Item, 2);
	assert(Appraisal.bScribeIsPlayer);
	assert(Check("") == EInscriptionRefusal::None);
	assert(Check("Old words") == EInscriptionRefusal::Unchanged);
	Profile.Strings.Entries[8].Text = "Someone Else";
	Appraisal = MakeInscriptionAppraisal(World, Profile, Item, 3);
	assert(Check("Replacement") == EInscriptionRefusal::OtherScribe);
	Profile.Strings.Entries[8].Text.assign(64, 'x');
	Appraisal = MakeInscriptionAppraisal(World, Profile, Item, 4);
	assert(Check("Replacement") == EInscriptionRefusal::Stale);
	Profile.Strings.Entries.clear();
	Appraisal = MakeInscriptionAppraisal(World, Profile, Item, 5);
	Consume(World, Words({0xF7B0, Player, 3, 0x22, Pack, Player + 1, 0, 0}));
	assert(Check("x") == EInscriptionRefusal::NotOwned);
	Consume(World, Words({0xF7B0, Player, 4, 0x23, Item, 1})); // worn ownership
	assert(Check("x") == EInscriptionRefusal::None);
	Create(World, Item, "Ring", 0);
	assert(Check("x") == EInscriptionRefusal::NotInscribable);
	Create(World, Item, "Ring", 2, 2);
	assert(Check("x") == EInscriptionRefusal::Stale);
	Profile.WireSuccess = 0;
	Appraisal = MakeInscriptionAppraisal(World, Profile, Item, 6);
	assert(Check("x") == EInscriptionRefusal::Stale);
	const FBytes Action = EncodeInscriptionAction(7, Item, "A\xE9\n");
	FBytes Expected = Words({0xF7B1, 7, 0xBF, Item});
	Expected.insert(Expected.end(), {3, 0, 'A', 0xE9, '\n', 0, 0, 0});
	assert(Action == Expected);
	const FBytes Clear = EncodeInscriptionAction(8, Item, "");
	assert(Clear.size() == 20 && Clear[16] == 0 && Clear[17] == 0);
	assert(EncodeInscriptionAction(1, 0, "x").empty());
	assert(EncodeInscriptionAction(1, Item, std::string(512, 'x')).empty());
}
