#include "AcNativeInventory.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcShadowState.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTradeOfferActionsTest,
	"Mattekar.NativeCore.Gameplay.TradeOfferActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTradeOfferActionsTest::RunTest(const FString&)
{
	using AcCore::EInventoryActionType;
	using AcCore::EInventoryIntent;
	using AcCore::EInventoryPresentation;
	using AcCore::EInventoryRefusal;
	constexpr uint32 Player = 0x50000100;
	constexpr uint32 Partner = 0x50000101;
	constexpr uint32 FirstItem = 0x80001000;
	constexpr uint32 AmmoSlot = 0x00800000;
	AcCore::FShadowState World;
	uint32 Sequence = 1;
	const auto Apply = [this, &World](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message{};
		TestTrue(TEXT("trade fixture event decodes"), World.Consume(
			reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message) ==
			AcCore::EInboundDecode::Decoded);
	};
	Apply({0xF7B0, Player, Sequence++, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Apply({0xF7B0, Player, Sequence++, 0x01FD, Player, Partner, 0, 0x3FF00000});

	struct FOffer
	{
		const char* Name;
		const TCHAR* StockName;
		uint32 Type;
		uint32 Useability;
		uint16 Count;
		uint32 Location;
		bool bPack;
	};
	const FOffer Offers[] = {
		{"Arrow", TEXT("Arrows"), 0x100, 1, 7, AmmoSlot, false},
		{"Parchment", TEXT("Parchment"), 0x2000, 0x20, 1, 0, false},
		{"Sack", TEXT("Sack"), 0x200, 0x20, 1, 0, true},
		{"Tart Apple", TEXT("Tart Apples"), 0x20, 0x20, 2, 0, false},
	};
	for (const bool bOwn : {true, false})
	{
		uint32 Id = bOwn ? FirstItem : FirstItem + UE_ARRAY_COUNT(Offers);
		for (const FOffer& Offer : Offers)
		{
			const uint32 Prefix[] = {0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0};
			TArray<uint8> Bytes;
			Bytes.Append(reinterpret_cast<const uint8*>(Prefix), sizeof(Prefix));
			const auto Append = [&Bytes](auto Value)
			{
				Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
			};
			const auto Align = [&Bytes]()
			{
				Bytes.AddZeroed((4 - Bytes.Num() % 4) % 4);
			};
			constexpr uint32 Fields = (1u << 1) | (1u << 4) | (1u << 12) | (1u << 13) | (1u << 14) | (1u << 16);
			const ANSICHAR* ItemName = !bOwn && Offer.bPack ? "Pack" : Offer.Name;
			const uint16 NameLength = static_cast<uint16>(FCStringAnsi::Strlen(ItemName));
			Append(Fields);
			Append(NameLength);
			Bytes.Append(reinterpret_cast<const uint8*>(ItemName), NameLength);
			Align();
			Append(uint32{0}); // Compressed class and icon.
			Append(Offer.Type);
			Append(uint32{0}); // Description flags.
			Append(static_cast<uint8>(Offer.bPack ? 10 : 0));
			Append(Offer.Useability);
			Append(Offer.Count);
			Append(static_cast<uint16>(Offer.Count > 1 ? 100 : 1));
			Append(bOwn ? Player : Partner);
			Append(Offer.Location);
			Align();
			AcCore::FInboundMessage Created{};
			if (!TestTrue(TEXT("trade item description decodes"), World.Consume(Bytes.GetData(), Bytes.Num(), Created) ==
				AcCore::EInboundDecode::Decoded))
			{
				return false;
			}
			Apply({0xF7B0, Player, Sequence++, 0x0200, Id, bOwn ? 1u : 2u, Id - FirstItem});
			const TCHAR* Name = !bOwn && Offer.bPack ? TEXT("Pack") : Offer.StockName;

			AcCore::FInventoryIntent Use{EInventoryIntent::Use, Id};
			Use.Presentation = EInventoryPresentation::OriginalViewToolbarUse;
			if (bOwn && Offer.Location)
			{
				const auto Equip = AcCore::PlanInventoryAction(World, Use, 0);
				const auto* Wield = std::get_if<AcCore::FWieldItem>(&Equip.Payload);
				TestTrue(TEXT("toolbar Use wields the whole offered stack at the ammo slot"),
					Equip.Type == EInventoryActionType::GetAndWield && Wield &&
					Wield->ItemId == Id && Wield->LocationMask == AmmoSlot);
				Apply({0xF7B0, Player, Sequence++, 0x23, Id, AmmoSlot});
			}
			else
			{
				const auto Decision = AcCore::PlanInventoryAction(World, Use, 0);
				if (bOwn || Offer.Location)
				{
					TestTrue(FString::Printf(TEXT("toolbar Use refuses %s"), Name),
						Decision.Type == EInventoryActionType::None);
					TestEqual(TEXT("toolbar Use uses the side-specific item name"),
						AcNativeInventoryRefusalText(Decision, World, Id), bOwn ?
							FString::Printf(TEXT("You cannot use the %s because you are trading it"), Name) :
							FString::Printf(TEXT("The %s cannot be used"), Name));
				}
				else
				{
					const uint32* UsedId = std::get_if<uint32>(&Decision.Payload);
					TestTrue(FString::Printf(TEXT("partner toolbar Use uses %s directly"), Name),
						Decision.Type == EInventoryActionType::Use && UsedId && *UsedId == Id);
				}
			}
			const auto UseAgain = AcCore::PlanInventoryAction(World, {EInventoryIntent::Use, Id}, 0);
			if (bOwn && Offer.Location)
			{
				TestEqual(TEXT("R cannot stow the wielded offered arrows"),
					AcNativeInventoryRefusalText(UseAgain, World, Id), FString(TEXT("The Arrows can't be put in the container")));
				TestTrue(TEXT("server-confirmed wield keeps the original offered IID"),
					World.GetTrade().SelfItems.count(Id) && World.GetItems().at(Id).WieldLocation == AmmoSlot);
			}
			else if (bOwn || Offer.Location)
			{
				TestTrue(FString::Printf(TEXT("R refuses %s with the same reason as toolbar Use"), Name),
					UseAgain.Refusal == (bOwn ? EInventoryRefusal::UsingOwnTradeOffer :
						EInventoryRefusal::PartnerTradeOfferNotUseable));
			}
			else
			{
				TestTrue(FString::Printf(TEXT("partner R uses %s directly"), Name),
					UseAgain.Type == EInventoryActionType::Use);
			}
			const auto Take = AcCore::PlanInventoryAction(World, {EInventoryIntent::PickUp, Id}, 0);
			TestTrue(FString::Printf(TEXT("F has the correct offer side for %s"), Name),
				Take.Type == EInventoryActionType::None && Take.Refusal == (bOwn ?
					EInventoryRefusal::PlacingOwnTradeOffer : EInventoryRefusal::PlacingPartnerTradeOffer));
			TestEqual(TEXT("F names the offer in the container notice"), AcNativeInventoryRefusalText(Take, World, Id),
				FString::Printf(TEXT("The %s can't be put in the container"), Name));
			const auto Drop = AcCore::PlanInventoryAction(World, {EInventoryIntent::Drop, Id}, 0);
			TestTrue(TEXT("drag remains blocked for offered items"), Drop.Refusal ==
				(bOwn ? EInventoryRefusal::DroppingOwnTradeOffer : EInventoryRefusal::InvalidItem));
			if (bOwn)
			{
				TestEqual(TEXT("a refused drop names the offer"), AcNativeInventoryRefusalText(Drop, World, Id),
					FString::Printf(TEXT("You are trading the %s, it cannot be dropped"), Name));
			}
			++Id;
		}
	}
	return true;
}

#endif
