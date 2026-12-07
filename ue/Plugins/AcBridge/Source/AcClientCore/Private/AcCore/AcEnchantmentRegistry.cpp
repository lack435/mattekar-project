#include "AcCore/AcEnchantmentRegistry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace AcCore
{
	static constexpr uint32_t RegistryPresent = 0x200u;
	static constexpr uint32_t AllKeys = 0x2000u;
	static constexpr uint32_t MultiplicativeModifier = 0x4000u;
	static constexpr uint32_t AdditiveModifier = 0x8000u;
	static constexpr uint32_t AttackSkills = 0x10000u;
	static constexpr uint32_t DefenseSkills = 0x20000u;
	static constexpr uint32_t VitaeModifier = 1u << 23;
	static constexpr uint32_t CooldownModifier = 0x1000000u;
	static constexpr uint32_t HelpfulModifier = 0x2000000u;
	static constexpr uint32_t VitaeSpellId = 666u;

	static uint32_t GetSpellId(const FPlayerDescriptionEnchantment& Record)
	{
		return Record.EnchantmentId & 0xffffu;
	}

	static FActiveEnchantment Activate(const FPlayerDescriptionEnchantment& Record, double ReceivedAt)
	{
		return {Record, ReceivedAt + Record.WireStartTimeOffset, ReceivedAt + Record.WireLastDegradedOffset};
	}

	static float ApplyModifier(const FPlayerDescriptionEnchantment& Record, float Value)
	{
		if (Record.StatModifierType & AdditiveModifier)
		{
			return Value + Record.StatModifierValue;
		}
		if (Record.StatModifierType & MultiplicativeModifier)
		{
			return Value * Record.StatModifierValue;
		}
		return Value;
	}

	void FEnchantmentRegistry::Reset(const FPlayerDescriptionQualities& Qualities, double ReceivedAt)
	{
		*this = {};
		if (!(Qualities.WireMask & RegistryPresent))
		{
			return;
		}

		bPresent = true;
		const FPlayerDescriptionEnchantments& Source = Qualities.Enchantments;
		const auto LoadList = [ReceivedAt](const std::vector<FPlayerDescriptionEnchantment>& Records, FList& OutList)
		{
			OutList.reserve(Records.size());
			for (const FPlayerDescriptionEnchantment& Record : Records)
			{
				OutList.push_back(Activate(Record, ReceivedAt));
			}
		};
		LoadList(Source.Multiplicative, Multiplicative);
		LoadList(Source.Additive, Additive);
		LoadList(Source.Cooldowns, Cooldowns);
		if (Source.Vitae)
		{
			Vitae = Activate(*Source.Vitae, ReceivedAt);
		}
	}

	bool FEnchantmentRegistry::Apply(const FMagicCombatEvent& Event, double ReceivedAt)
	{
		switch (Event.Type)
		{
		case EMagicCombatEventType::UpdateEnchantment:
			if (const FPlayerDescriptionEnchantment* Record = std::get_if<FPlayerDescriptionEnchantment>(&Event.Payload))
			{
				return Update(*Record, ReceivedAt);
			}
			break;
		case EMagicCombatEventType::UpdateMultipleEnchantments:
			if (const std::vector<FPlayerDescriptionEnchantment>* Records =
				std::get_if<std::vector<FPlayerDescriptionEnchantment>>(&Event.Payload))
			{
				bPresent = true;
				bool bUpdated = false;
				for (const FPlayerDescriptionEnchantment& Record : *Records)
				{
					bUpdated |= Update(Record, ReceivedAt);
				}
				return bUpdated;
			}
			break;
		case EMagicCombatEventType::RemoveEnchantment:
		case EMagicCombatEventType::DispelEnchantment:
			if (const FEnchantmentRemoval* Removal = std::get_if<FEnchantmentRemoval>(&Event.Payload))
			{
				return Remove(Removal->EnchantmentId);
			}
			break;
		case EMagicCombatEventType::RemoveMultipleEnchantments:
		case EMagicCombatEventType::DispelMultipleEnchantments:
			if (const std::vector<uint32_t>* Ids = std::get_if<std::vector<uint32_t>>(&Event.Payload))
			{
				bool bRemoved = false;
				for (uint32_t Id : *Ids)
				{
					bRemoved |= Remove(Id);
				}
				return bRemoved;
			}
			break;
		case EMagicCombatEventType::PurgeEnchantments:
		case EMagicCombatEventType::PurgeBadEnchantments:
			return Purge(Event.Type == EMagicCombatEventType::PurgeBadEnchantments);
		default:
			break;
		}
		return false;
	}

	bool FEnchantmentRegistry::Update(const FPlayerDescriptionEnchantment& Record, double ReceivedAt)
	{
		bPresent = true;
		const uint32_t Type = Record.StatModifierType;
		const bool bCooldown = (Type & CooldownModifier) != 0;
		const bool bMultiply = (Type & MultiplicativeModifier) != 0;
		const bool bAdd = (Type & AdditiveModifier) != 0;
		if (!((static_cast<uint32_t>(bCooldown) + bMultiply + bAdd) % 2u))
		{
			return false;
		}

		const FActiveEnchantment Incoming = Activate(Record, ReceivedAt);
		if (Type & VitaeModifier)
		{
			Vitae = Incoming;
			return true;
		}

		const auto ReplaceById = [&Incoming, &Record](FList& List)
		{
			bool bFound = false;
			for (FActiveEnchantment& Active : List)
			{
				if (Active.Record.EnchantmentId == Record.EnchantmentId)
				{
					Active = Incoming;
					bFound = true;
				}
			}
			return bFound;
		};
		FList& ModifierList = bMultiply ? Multiplicative : Additive;
		if ((bCooldown && ReplaceById(Cooldowns)) ||
			((bMultiply || bAdd) && ReplaceById(ModifierList)))
		{
			return true;
		}

		FList& List = bCooldown ? Cooldowns : ModifierList;
		if (Record.Duration > 0.0 || std::isnan(Record.Duration))
		{
			for (FActiveEnchantment& Active : List)
			{
				if (GetSpellId(Active.Record) == GetSpellId(Record) && Active.Record.Duration > 0.0)
				{
					Active = Incoming;
					return true;
				}
			}
		}
		List.insert(List.begin(), Incoming);
		return true;
	}

	bool FEnchantmentRegistry::Remove(uint32_t EnchantmentId)
	{
		if (Vitae && Vitae->Record.EnchantmentId == EnchantmentId)
		{
			Vitae.reset();
			return true;
		}
		for (FList* List : {&Cooldowns, &Multiplicative, &Additive})
		{
			const FList::iterator Match = std::find_if(List->begin(), List->end(),
				[EnchantmentId](const FActiveEnchantment& Active) { return Active.Record.EnchantmentId == EnchantmentId; });
			if (Match != List->end())
			{
				List->erase(Match);
				return true;
			}
		}
		return false;
	}

	bool FEnchantmentRegistry::Purge(bool bBadOnly)
	{
		bool bRemoved = false;
		for (const FList* List : {&Multiplicative, &Additive})
		{
			std::vector<uint32_t> Ids;
			for (FList::const_reverse_iterator Entry = List->rbegin(); Entry != List->rend(); ++Entry)
			{
				if (Entry->Record.Duration != -1.0 && !(bBadOnly && (Entry->Record.StatModifierType & HelpfulModifier)))
				{
					Ids.push_back(Entry->Record.EnchantmentId);
				}
			}
			for (uint32_t Id : Ids)
			{
				bRemoved |= Remove(Id);
			}
		}
		return bRemoved;
	}

	bool FEnchantmentRegistry::IsPresent() const
	{
		return bPresent;
	}

	FEnchantmentRegistry FEnchantmentRegistry::Filter(bool bKeepVitae,
		const std::function<bool(const FPlayerDescriptionEnchantment&)>& Keep) const
	{
		FEnchantmentRegistry Filtered;
		Filtered.bPresent = bPresent;
		const auto KeepActive = [&Keep](const FActiveEnchantment& Effect) { return Keep(Effect.Record); };
		std::copy_if(Multiplicative.begin(), Multiplicative.end(),
			std::back_inserter(Filtered.Multiplicative), KeepActive);
		std::copy_if(Additive.begin(), Additive.end(), std::back_inserter(Filtered.Additive), KeepActive);
		if (bKeepVitae)
		{
			Filtered.Vitae = Vitae;
		}
		return Filtered;
	}

	bool FEnchantmentRegistry::IsEnchanted(uint32_t SpellId) const
	{
		if (!SpellId || SpellId == VitaeSpellId)
		{
			return SpellId == VitaeSpellId && Vitae.has_value();
		}
		for (const FList* List : {&Cooldowns, &Multiplicative, &Additive})
		{
			if (std::any_of(List->begin(), List->end(),
				[SpellId](const FActiveEnchantment& Active) { return GetSpellId(Active.Record) == SpellId; }))
			{
				return true;
			}
		}
		return false;
	}

	std::optional<double> FEnchantmentRegistry::GetCooldownRemaining(uint32_t SpellId, double Now)
	{
		if (SpellId)
		{
			for (FList::iterator Entry = Cooldowns.begin(); Entry != Cooldowns.end(); ++Entry)
			{
				if (GetSpellId(Entry->Record) == SpellId)
				{
					const double Remaining = Entry->StartTime + Entry->Record.Duration - Now;
					if (Remaining <= 0.0)
					{
						Cooldowns.erase(Entry);
						return std::nullopt;
					}
					return Remaining;
				}
			}
		}
		return std::nullopt;
	}

	static bool Matches(const FPlayerDescriptionEnchantment& Record, uint32_t Type, uint32_t Key)
	{
		static constexpr std::array<uint32_t, 9> AttackIds = {33u, 34u, 41u, 43u, 44u, 45u, 46u, 47u, 49u};
		static constexpr std::array<uint32_t, 4> DefenseIds = {6u, 7u, 15u, 48u};
		const uint32_t Modifier = Record.StatModifierType;
		return !Type || ((Modifier & Type) &&
			((Modifier & AllKeys) || Record.StatModifierKey == Key ||
				((Modifier & AttackSkills) && std::binary_search(AttackIds.begin(), AttackIds.end(), Key)) ||
				((Modifier & DefenseSkills) && std::binary_search(DefenseIds.begin(), DefenseIds.end(), Key))));
	}

	std::vector<const FActiveEnchantment*> FEnchantmentRegistry::Select(uint32_t Type, uint32_t Key) const
	{
		std::vector<const FActiveEnchantment*> Winners;
		for (const FList* List : {&Multiplicative, &Additive})
		{
			for (const FActiveEnchantment& Candidate : *List)
			{
				if (!Matches(Candidate.Record, Type, Key))
				{
					continue;
				}
				const auto Match = std::find_if(Winners.begin(), Winners.end(), [&Candidate](const FActiveEnchantment* Active)
				{
					return Active->Record.SpellCategory == Candidate.Record.SpellCategory;
				});
				if (Match != Winners.end())
				{
					const FActiveEnchantment& Incumbent = **Match;
					if (Incumbent.Record.PowerLevel > Candidate.Record.PowerLevel ||
						(Incumbent.Record.PowerLevel == Candidate.Record.PowerLevel && Incumbent.StartTime > Candidate.StartTime))
					{
						continue;
					}
					if (Incumbent.Record.EnchantmentId)
					{
						const uint32_t Id = Incumbent.Record.EnchantmentId;
						Winners.erase(std::find_if(Winners.begin(), Winners.end(), [Id](const FActiveEnchantment* Active)
						{
							return Active->Record.EnchantmentId == Id;
						}));
					}
				}
				Winners.push_back(&Candidate);
			}
		}
		return Winners;
	}

	std::vector<FActiveEnchantment> FEnchantmentRegistry::GetEffects() const
	{
		const std::vector<const FActiveEnchantment*> Winners = Select(0, 0);
		std::vector<FActiveEnchantment> Effects;
		Effects.reserve(Winners.size());
		for (const FActiveEnchantment* Active : Winners)
		{
			Effects.push_back(*Active);
		}
		return Effects;
	}

	std::vector<FActiveEnchantment> FEnchantmentRegistry::CopyEffectRecords() const
	{
		std::vector<FActiveEnchantment> Records;
		Records.reserve(Multiplicative.size() + Additive.size());
		Records.insert(Records.end(), Multiplicative.begin(), Multiplicative.end());
		Records.insert(Records.end(), Additive.begin(), Additive.end());
		return Records;
	}

	std::vector<FActiveEnchantment> FEnchantmentRegistry::CopyCooldownRecords() const
	{
		return Cooldowns;
	}

	float FEnchantmentRegistry::GetVitaeValue() const
	{
		return Vitae ? Vitae->Record.StatModifierValue : 1.0f;
	}

	float FEnchantmentRegistry::ApplyModifiers(EEnchantmentQuality Quality, uint32_t Key, float Value) const
	{
		if (Vitae && (Quality == EEnchantmentQuality::Vital || Quality == EEnchantmentQuality::Skill))
		{
			Value = ApplyModifier(Vitae->Record, Value);
		}
		for (const FActiveEnchantment* Active : Select(static_cast<uint32_t>(Quality), Key))
		{
			Value = ApplyModifier(Active->Record, Value);
		}
		return Value;
	}
}
