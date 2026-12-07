#include "AcCore/AcPlayerStateActions.h"

#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"
#include "AcPlayerOptionsCodec.h"

#include <utility>

namespace AcCore
{
	enum class EPlayerStateActionType : uint32_t
	{
		PlayerOption = 0x0005,
		AddShortcut = 0x019c,
		RemoveShortcut = 0x019d,
		CharacterOptions = 0x01a1,
		AddFavorite = 0x01e3,
		RemoveFavorite = 0x01e4,
		DesiredComponent = 0x0224,
		SpellbookFilter = 0x0286,
	};

	static bool ReadAction(FByteReader& Reader, uint32_t Type, FPlayerStateAction& Out)
	{
		if (Type == static_cast<uint32_t>(EMagicCombatActionType::RemoveSpell))
		{
			return Reader.ReadU32(Out.emplace<FSpellbookChange>().SpellId);
		}
		switch (static_cast<EPlayerStateActionType>(Type))
		{
		case EPlayerStateActionType::PlayerOption:
		{
			auto& Action = Out.emplace<FPlayerOptionChange>();
			return Reader.ReadU32(Action.OptionId) && Reader.ReadI32(Action.WireEnabled);
		}
		case EPlayerStateActionType::AddShortcut:
		{
			auto& Action = Out.emplace<FPlayerDescriptionShortcut>();
			return Reader.ReadI32(Action.Slot) && Reader.ReadU32(Action.ObjectId) && Reader.ReadU32(Action.SpellId);
		}
		case EPlayerStateActionType::RemoveShortcut:
			return Reader.ReadI32(Out.emplace<FRemoveItemShortcut>().Slot);
		case EPlayerStateActionType::CharacterOptions:
			return ReadPlayerOptions(Reader, Out.emplace<FPlayerDescriptionOptions>());
		case EPlayerStateActionType::AddFavorite:
		{
			auto& Action = Out.emplace<FAddSpellFavorite>();
			return Reader.ReadU32(Action.SpellId) && Reader.ReadU32(Action.Position) && Reader.ReadI32(Action.Bar);
		}
		case EPlayerStateActionType::RemoveFavorite:
		{
			auto& Action = Out.emplace<FRemoveSpellFavorite>();
			return Reader.ReadU32(Action.SpellId) && Reader.ReadI32(Action.Bar);
		}
		case EPlayerStateActionType::DesiredComponent:
		{
			auto& Action = Out.emplace<FSetDesiredComponent>();
			return Reader.ReadU32(Action.ComponentId) && Reader.ReadI32(Action.Level);
		}
		case EPlayerStateActionType::SpellbookFilter:
			return Reader.ReadU32(Out.emplace<FSpellbookFilterChange>().Filters);
		}
		return false;
	}

	bool DecodePlayerStateAction(const uint8_t* Message, size_t Size, FGameActionEnvelope& OutEnvelope,
		FPlayerStateAction& OutAction)
	{
		OutAction = {};
		OutEnvelope = {};
		FGameActionEnvelope Envelope{};
		if (!DecodeGameActionEnvelope(Message, Size, Envelope))
		{
			return false;
		}
		constexpr size_t PayloadOffset = 12;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		FPlayerStateAction Action;
		if (!ReadAction(Reader, Envelope.ActionType, Action))
		{
			return false;
		}
		OutEnvelope = Envelope;
		OutAction = std::move(Action);
		return true;
	}

	template <typename... PayloadWordTypes>
	static std::vector<uint8_t> EncodeAction(uint32_t Sequence, EPlayerStateActionType Type, PayloadWordTypes... Words)
	{
		std::vector<uint8_t> Bytes;
		Bytes.reserve((3u + sizeof...(Words)) * sizeof(uint32_t));
		AppendPackedValue(Bytes, GameActionMessageType);
		AppendPackedValue(Bytes, Sequence);
		AppendPackedValue(Bytes, static_cast<uint32_t>(Type));
		(AppendPackedValue(Bytes, Words), ...);
		return Bytes;
	}

	struct FPlayerStateActionEncoder
	{
		uint32_t Sequence = 0;

		std::vector<uint8_t> operator()(std::monostate) const { return {}; }

		std::vector<uint8_t> operator()(const FPlayerOptionChange& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::PlayerOption, Action.OptionId, Action.WireEnabled);
		}

		std::vector<uint8_t> operator()(const FPlayerDescriptionShortcut& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::AddShortcut, Action.Slot, Action.ObjectId, Action.SpellId);
		}

		std::vector<uint8_t> operator()(const FRemoveItemShortcut& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::RemoveShortcut, Action.Slot);
		}

		std::vector<uint8_t> operator()(const FPlayerDescriptionOptions& Action) const
		{
			std::vector<uint8_t> Bytes = EncodeAction(Sequence, EPlayerStateActionType::CharacterOptions);
			if (!AppendPlayerOptions(Bytes, Action))
			{
				Bytes.clear();
			}
			return Bytes;
		}

		std::vector<uint8_t> operator()(const FSpellbookChange& Action) const
		{
			return EncodeRemoveSpell(Sequence, Action.SpellId);
		}

		std::vector<uint8_t> operator()(const FAddSpellFavorite& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::AddFavorite, Action.SpellId, Action.Position, Action.Bar);
		}

		std::vector<uint8_t> operator()(const FRemoveSpellFavorite& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::RemoveFavorite, Action.SpellId, Action.Bar);
		}

		std::vector<uint8_t> operator()(const FSetDesiredComponent& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::DesiredComponent, Action.ComponentId, Action.Level);
		}

		std::vector<uint8_t> operator()(const FSpellbookFilterChange& Action) const
		{
			return EncodeAction(Sequence, EPlayerStateActionType::SpellbookFilter, Action.Filters);
		}
	};

	std::vector<uint8_t> EncodePlayerStateAction(uint32_t Sequence, const FPlayerStateAction& Action)
	{
		return std::visit(FPlayerStateActionEncoder{Sequence}, Action);
	}
}
