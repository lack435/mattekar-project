#include "AcCore/AcInscription.h"

#include "AcCore/AcShadowState.h"
#include "AcPackedText.h"

namespace AcCore
{
	static bool IsValidInscriptionText(std::string_view Text)
	{
		if (Text.size() > 511)
		{
			return false;
		}
		for (unsigned char Byte : Text)
		{
			if ((Byte < 32 && Byte != '\n') || Byte == 127 || Byte == 0x81 || Byte == 0x8D ||
				Byte == 0x8F || Byte == 0x90 || Byte == 0x9D)
			{
				return false;
			}
		}
		return true;
	}

	bool IsInscriptionScribe(const FShadowState& World, std::string_view Name)
	{
		const auto Player = World.GetObjects().find(World.GetPlayerId());
		if (Name.empty() || Player == World.GetObjects().end())
		{
			return false;
		}
		const std::string& PlayerName = Player->second.Description.Weenie.Name.Text;
		if (PlayerName.size() != Name.size())
		{
			return false;
		}
		for (size_t Index = 0; Index < Name.size(); ++Index)
		{
			const auto Fold = [](unsigned char Byte)
			{
				return Byte >= 'A' && Byte <= 'Z' ? Byte + ('a' - 'A') : Byte;
			};
			if (Fold(static_cast<unsigned char>(PlayerName[Index])) != Fold(static_cast<unsigned char>(Name[Index])))
			{
				return false;
			}
		}
		return true;
	}

	FInscriptionAppraisal MakeInscriptionAppraisal(const FShadowState& World,
		const FAppraisalProfile& Profile, uint32_t ItemId, uint32_t Generation)
	{
		FInscriptionAppraisal Result{};
		Result.ItemId = ItemId;
		Result.PlayerId = World.GetPlayerId();
		Result.Generation = Generation;
		const auto Object = World.GetObjects().find(ItemId);
		if (Object == World.GetObjects().end())
		{
			return Result;
		}
		Result.Instance = Object->second.Description.Physics.Timestamps[8];
		Result.bInscribable = (Object->second.Description.Weenie.DescriptionFlags & 2u) != 0;
		Result.bSuccessful = Profile.WireSuccess != 0;
		const auto CopyString = [&Profile, &Result](uint32_t Property, size_t Capacity, std::string& Out)
		{
			if (const auto Value = Profile.Strings.Entries.find(Property); Value != Profile.Strings.Entries.end())
			{
				const std::string& Text = Value->second.Text;
				Result.bTruncated |= Text.size() >= Capacity || Text.find('\0') != std::string::npos;
				Out = Text.substr(0, Capacity - 1);
			}
		};
		CopyString(7, 512, Result.Text);
		CopyString(8, 64, Result.ScribeName);
		Result.bScribeIsPlayer = IsInscriptionScribe(World, Result.ScribeName);
		return Result;
	}

	EInscriptionRefusal CheckInscriptionRequest(const FShadowState& World,
		const FInscriptionAppraisal& Appraisal, uint32_t PlayerId, uint32_t Generation, std::string_view Text)
	{
		if (!PlayerId || PlayerId != World.GetPlayerId() || Appraisal.PlayerId != PlayerId ||
			!Generation || Generation != Appraisal.Generation || !Appraisal.bSuccessful || Appraisal.bTruncated)
		{
			return EInscriptionRefusal::Stale;
		}
		if (!IsValidInscriptionText(Text))
		{
			return EInscriptionRefusal::BadText;
		}
		const auto Object = World.GetObjects().find(Appraisal.ItemId);
		if (!Appraisal.ItemId || Object == World.GetObjects().end())
		{
			return EInscriptionRefusal::NoItem;
		}
		if (Object->second.Description.Physics.Timestamps[8] != Appraisal.Instance)
		{
			return EInscriptionRefusal::Stale;
		}
		if (!(Object->second.Description.Weenie.DescriptionFlags & 2u))
		{
			return EInscriptionRefusal::NotInscribable;
		}
		if (!World.IsItemOwned(Appraisal.ItemId))
		{
			return EInscriptionRefusal::NotOwned;
		}
		if (!Appraisal.ScribeName.empty() && !IsInscriptionScribe(World, Appraisal.ScribeName))
		{
			return EInscriptionRefusal::OtherScribe;
		}
		return Text == Appraisal.Text || (Text.empty() && Appraisal.ScribeName.empty())
			? EInscriptionRefusal::Unchanged : EInscriptionRefusal::None;
	}

	std::vector<uint8_t> EncodeInscriptionAction(uint32_t Sequence, uint32_t ItemId, std::string_view Text)
	{
		if (!ItemId || !IsValidInscriptionText(Text))
		{
			return {};
		}
		std::vector<uint8_t> Bytes;
		AppendPackedValue(Bytes, GameActionMessageType);
		AppendPackedValue(Bytes, Sequence);
		AppendPackedValue(Bytes, 0x00BFu);
		AppendPackedValue(Bytes, ItemId);
		AppendPackedText(Bytes, Text);
		return Bytes;
	}
}
