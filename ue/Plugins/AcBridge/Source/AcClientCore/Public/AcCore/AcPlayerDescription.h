#pragma once

#include "AcCore/AcCoreApi.h"

// Engine-free (ADR 0059 section 2). See re/wire/player-description.md.
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcPackableTable.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace AcCore
{
	constexpr uint32_t PlayerDescriptionEventType = 0x0013u;

	template <typename ValueType>
	using FPlayerDescriptionTable = FPackableTable<ValueType>;

	struct FPlayerDescriptionProperties
	{
		uint32_t WireMask = 0;
		uint32_t WeenieType = 0;
		FPlayerDescriptionTable<int32_t> Integers;
		FPlayerDescriptionTable<int64_t> LongIntegers;
		FPlayerDescriptionTable<int32_t> WireBooleans;
		FPlayerDescriptionTable<double> Floats;
		FPlayerDescriptionTable<FPackedName> Strings;
		FPlayerDescriptionTable<uint32_t> DataIds;
		FPlayerDescriptionTable<uint32_t> InstanceIds;
		FPlayerDescriptionTable<FObjectPosition> Positions;
	};

	struct FPlayerDescriptionAttribute
	{
		uint32_t Ranks = 0;
		uint32_t InitialLevel = 0;
		uint32_t PointsSpent = 0;
	};

	struct FPlayerDescriptionVital
	{
		FPlayerDescriptionAttribute Attribute;
		uint32_t CurrentValue = 0;
	};

	struct FPlayerDescriptionAttributes
	{
		uint32_t WireMask = 0;
		// Strength, endurance, quickness, coordination, focus, self.
		std::array<FPlayerDescriptionAttribute, 6> Attributes{};
		// Health, stamina, mana.
		std::array<FPlayerDescriptionVital, 3> Vitals{};
	};

	struct FPlayerDescriptionSkill
	{
		uint16_t WireRanks = 0;
		uint16_t WireVersion = 0;
		uint32_t AdvancementClass = 0;
		uint32_t WireExperienceSpent = 0;
		uint32_t WireInitialLevel = 0;
		int32_t LastCheckResistance = 0;
		double WireTimeSinceLastUse = 0.0;
	};

	struct FPlayerDescriptionSpell
	{
		uint32_t WireFirstWord = 0;
		float CastingLikelihood = 0.0f;
	};

	struct FPlayerDescriptionEnchantment
	{
		uint32_t EnchantmentId = 0;
		uint16_t SpellCategory = 0;
		uint16_t WireVersion = 0;
		int32_t PowerLevel = 0;
		double WireStartTimeOffset = 0.0;
		double Duration = 0.0;
		uint32_t CasterId = 0;
		float DegradationModifier = 0.0f;
		float DegradationLimit = 0.0f;
		double WireLastDegradedOffset = 0.0;
		uint32_t StatModifierType = 0;
		uint32_t StatModifierKey = 0;
		float StatModifierValue = 0.0f;
		std::optional<uint32_t> SpellSetId;
	};

	struct FPlayerDescriptionEnchantments
	{
		uint32_t WireMask = 0;
		std::vector<FPlayerDescriptionEnchantment> Multiplicative;
		std::vector<FPlayerDescriptionEnchantment> Additive;
		std::vector<FPlayerDescriptionEnchantment> Cooldowns;
		std::optional<FPlayerDescriptionEnchantment> Vitae;
	};

	struct FPlayerDescriptionBodyPart
	{
		uint32_t WireHasSelection = 0;
		int32_t DamageType = 0;
		int32_t DamageValue = 0;
		float DamageVariance = 0.0f;
		// Base, slash, pierce, bludgeon, cold, fire, acid, electric, nether.
		std::array<int32_t, 9> Armor{};
		int32_t BodyHeight = 0;
		// High, medium and low for each of left front, right front, left back, right back.
		std::optional<std::array<float, 12>> SelectionWeights;
	};

	struct FPlayerDescriptionCreationProfile
	{
		uint32_t WeenieClassId = 0;
		uint32_t Palette = 0;
		float Shade = 0.0f;
		uint32_t Destination = 0;
		int32_t StackSize = 0;
		int32_t WireTryToBond = 0;
	};

	struct FPlayerDescriptionEmote
	{
		uint32_t Type = 0;
		float Delay = 0.0f;
		float Extent = 0.0f;
		FPackedName Message;
		FPackedName TestString;
		uint32_t Amount = 0;
		uint64_t LongAmount = 0;
		uint64_t HeroExperience = 0;
		uint32_t Minimum = 0;
		uint32_t Maximum = 0;
		uint64_t LongMinimum = 0;
		uint64_t LongMaximum = 0;
		double FloatMinimum = 0.0;
		double FloatMaximum = 0.0;
		double Percent = 0.0;
		int32_t WireDisplay = 0;
		uint32_t Stat = 0;
		uint32_t Motion = 0;
		uint32_t PhysicsScript = 0;
		uint32_t Sound = 0;
		uint32_t SpellId = 0;
		uint32_t WealthRating = 0;
		uint32_t TreasureClass = 0;
		int32_t TreasureType = 0;
		std::optional<FPlayerDescriptionCreationProfile> CreationProfile;
		// For actions carrying only a frame, CellId stays zero.
		std::optional<FObjectPosition> Position;
	};

	struct FPlayerDescriptionEmoteSet
	{
		uint32_t Category = 0;
		float Probability = 0.0f;
		uint32_t WeenieClassId = 0;
		uint32_t VendorType = 0;
		uint32_t Style = 0;
		uint32_t Substyle = 0;
		FPackedName Quest;
		float MinimumHealth = 0.0f;
		float MaximumHealth = 0.0f;
		std::vector<FPlayerDescriptionEmote> Emotes;
	};

	struct FPlayerDescriptionPage
	{
		uint32_t AuthorId = 0;
		FPackedName AuthorName;
		FPackedName AuthorAccount;
		uint32_t WireFormat = 0;
		uint32_t WireTextIncluded = 1;
		uint32_t WireIgnoreAuthor = 0;
		std::optional<FPackedName> Text;
	};

	struct FPlayerDescriptionPages
	{
		int32_t MaximumPages = 0;
		int32_t MaximumCharacters = 0;
		std::vector<FPlayerDescriptionPage> Entries;
	};

	struct FPlayerDescriptionGeneratorProfile
	{
		float Probability = 0.0f;
		uint32_t Type = 0;
		double Delay = 0.0;
		int32_t InitialCreateCount = 0;
		int32_t MaximumCount = 0;
		uint32_t WhenCreate = 0;
		uint32_t WhereCreate = 0;
		int32_t StackSize = 0;
		uint32_t PaletteTemplate = 0;
		float Shade = 0.0f;
		FObjectPosition Position;
		uint32_t Slot = 0;
	};

	struct FPlayerDescriptionGeneratorRegistryNode
	{
		uint32_t WeenieOrTreasureTypeId = 0;
		double Timestamp = 0.0;
		int32_t WireTreasureType = 0;
		uint32_t Slot = 0;
		int32_t WireCheckpointed = 0;
		int32_t WireShop = 0;
		int32_t Amount = 0;
	};

	struct FPlayerDescriptionGeneratorQueueNode
	{
		uint32_t Slot = 0;
		double ScheduledTime = 0.0;
	};

	struct FPlayerDescriptionQualities
	{
		FPlayerDescriptionProperties Properties;
		uint32_t WireMask = 0;
		uint32_t DatabaseObjectId = 0;
		FPlayerDescriptionAttributes Attributes;
		FPlayerDescriptionTable<FPlayerDescriptionSkill> Skills;
		FPlayerDescriptionTable<FPlayerDescriptionBodyPart> Body;
		FPlayerDescriptionTable<FPlayerDescriptionSpell> Spellbook;
		FPlayerDescriptionEnchantments Enchantments;
		std::vector<uint32_t> EventFilter;
		FPlayerDescriptionTable<std::vector<FPlayerDescriptionEmoteSet>> EmoteTable;
		std::vector<FPlayerDescriptionCreationProfile> CreationProfiles;
		std::optional<FPlayerDescriptionPages> Pages;
		std::vector<FPlayerDescriptionGeneratorProfile> GeneratorTable;
		FPlayerDescriptionTable<FPlayerDescriptionGeneratorRegistryNode> GeneratorRegistry;
		std::vector<FPlayerDescriptionGeneratorQueueNode> GeneratorQueue;
	};

	struct FPlayerDescriptionShortcut
	{
		int32_t Slot = 0;
		uint32_t ObjectId = 0;
		uint32_t SpellId = 0;
	};

	template <typename ValueType>
	struct FPlayerDescriptionOptionTable : FPlayerDescriptionTable<ValueType>
	{
		// Retail prepends each loaded or newly added key to its bucket chain.
		std::vector<uint32_t> InsertionOrder;
	};

	struct FPlayerDescriptionOptionData
	{
		uint32_t WireMask = 0;
		FPlayerDescriptionOptionTable<int32_t> Integers;
		FPlayerDescriptionOptionTable<int32_t> WireBooleans;
		FPlayerDescriptionOptionTable<double> Floats;
		FPlayerDescriptionOptionTable<FPackedName> Strings;
	};

	struct FPlayerDescriptionStringVariable;

	struct FPlayerDescriptionStringInfo
	{
		uint8_t WireOverride = 0;
		std::u16string Literal;
		uint32_t StringId = 0;
		uint32_t TableId = 0;
		std::optional<std::array<std::string, 3>> TokenTexts; // Token, English, comment.
		uint8_t WireVariableBucketIndex = 0;
		std::vector<FPlayerDescriptionStringVariable> Variables;
		uint8_t WireLiteralCountWidth = 0;
		std::array<uint8_t, 3> WireTokenCountWidths{};
		uint8_t WireVariableCountWidth = 0;
	};

	struct FPlayerDescriptionStringVariable
	{
		uint32_t Key = 0;
		uint16_t AllocationType = 0;
		uint16_t WireType = 0;
		uint32_t VariableId = 0;
		std::variant<FPlayerDescriptionStringInfo, double, int64_t, uint64_t> Value;
		uint16_t Precision = 0;
		uint8_t WireGrouping = 0;
		uint16_t Base = 0;
	};

	struct FPlayerDescriptionGameplayProperty;

	struct FPlayerDescriptionGameplayProperties
	{
		uint8_t WireBucketIndex = 0;
		std::vector<FPlayerDescriptionGameplayProperty> Entries;
		uint8_t WireCountWidth = 0;
	};

	struct FPlayerDescriptionGameplayProperty
	{
		// Array entries carry only the name.
		std::optional<uint32_t> Key;
		uint32_t Name = 0;
		std::variant<std::monostate, uint8_t, int32_t, uint32_t, float, uint64_t, FPlayerDescriptionStringInfo,
			std::vector<FPlayerDescriptionGameplayProperty>, FPlayerDescriptionGameplayProperties> Value;
	};

	struct FPlayerDescriptionArchiveVersion
	{
		uint32_t Token = 0;
		uint32_t Version = 0;
	};

	struct FPlayerDescriptionGameplayOptions
	{
		uint32_t WireVersionHeader = 0;
		std::vector<FPlayerDescriptionArchiveVersion> Versions;
		FPlayerDescriptionGameplayProperties Properties;
	};

	struct FPlayerDescriptionOptions
	{
		uint32_t WireMask = 0;
		uint32_t PrimaryOptions = 0;
		std::vector<FPlayerDescriptionShortcut> WireShortcuts;
		std::array<std::vector<uint32_t>, 8> SpellFavorites;
		FPlayerDescriptionOptionTable<int32_t> DesiredComponents;
		uint32_t SpellbookFilters = 0x3fffu;
		uint32_t SecondaryOptions = 0x02948700u;
		std::optional<FPackedName> LegacyTimestampFormat;
		FPlayerDescriptionOptionData GenericOptions;
		std::optional<FPlayerDescriptionGameplayOptions> GameplayOptions;
	};

	struct FPlayerDescriptionInventoryItem
	{
		uint32_t ObjectId = 0;
		uint32_t ContainerProperties = 0;
	};

	struct FPlayerDescriptionEquipmentItem
	{
		uint32_t ObjectId = 0;
		uint32_t LocationMask = 0;
		uint32_t Priority = 0;
	};

	struct FPlayerDescription
	{
		uint32_t ObjectId = 0;
		uint32_t Sequence = 0;
		FPlayerDescriptionQualities Qualities;
		FPlayerDescriptionOptions Options;
		std::vector<FPlayerDescriptionInventoryItem> Inventory;
		std::vector<FPlayerDescriptionEquipmentItem> Equipment;
	};

	/** False with the output reset for the wrong type or malformed or unrecognized wire data. */
	AC_CORE_API bool DecodePlayerDescription(const uint8_t* Message, size_t Size, FPlayerDescription& OutMessage);
}
