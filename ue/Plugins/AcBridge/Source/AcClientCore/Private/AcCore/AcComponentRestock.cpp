#include "AcCore/AcComponentRestock.h"
#include "AcCore/AcVendorTradeGameplay.h"

#include <algorithm>
#include <charconv>
#include <set>
#include <string>

namespace AcCore
{
	static bool ReadPositivePrice(std::string_view Text, int32_t& OutPrice)
	{
		const auto Result = std::from_chars(Text.data(), Text.data() + Text.size(), OutPrice);
		return Result.ec == std::errc{} && Result.ptr == Text.data() + Text.size() && OutPrice > 0;
	}

	std::optional<FComponentRestockCommand> ParseComponentRestockArguments(std::string_view Arguments)
	{
		std::vector<std::string> Words;
		while (!Arguments.empty())
		{
			const size_t Start = Arguments.find_first_not_of(' ');
			if (Start == std::string_view::npos)
			{
				break;
			}
			Arguments.remove_prefix(Start);
			const size_t End = Arguments.find(' ');
			std::string Word(Arguments.substr(0, End));
			for (char& Character : Word)
			{
				if (Character >= 'A' && Character <= 'Z')
				{
					Character += 'a' - 'A';
				}
			}
			Words.push_back(std::move(Word));
			Arguments.remove_prefix(End == std::string_view::npos ? Arguments.size() : End);
		}
		FComponentRestockCommand Command;
		if (Words.empty())
		{
			return Command;
		}
		if (Words.size() > 2)
		{
			return {};
		}
		if (Words[0] == "clear")
		{
			if (Words.size() != 1)
			{
				return {};
			}
			Command.bClear = true;
			return Command;
		}
		static constexpr const char* Names[] = {"scarab", "herb", "powderedgem", "alchemicalsubstance",
			"talisman", "taper", "pea", "powder", "potion"};
		std::string Category = Words[0];
		if (!Category.empty() && Category.back() == 's')
		{
			Category.pop_back();
		}
		for (uint32_t Index = 0; Index < 9; ++Index)
		{
			if (Category == Names[Index])
			{
				Command.Category = Index == 7 ? 2 : Index == 8 ? 3 : Index;
				if (Words.size() == 2 && !ReadPositivePrice(Words[1], Command.MaximumPrice))
				{
					return {};
				}
				return Command;
			}
		}
		return Words.size() == 1 && ReadPositivePrice(Words[0], Command.MaximumPrice)
			? std::optional<FComponentRestockCommand>(Command) : std::nullopt;
	}

	std::vector<FComponentRestockTarget> GetComponentRestockTargets(
		const FPlayerDescriptionOptions& Options, const FSpellDat& Spells)
	{
		const auto& Table = Options.DesiredComponents;
		std::vector<uint32_t> Keys;
		std::set<uint32_t> Seen;
		for (auto Key = Table.InsertionOrder.rbegin(); Key != Table.InsertionOrder.rend(); ++Key)
		{
			if (Table.Entries.count(*Key) && Seen.insert(*Key).second)
			{
				Keys.push_back(*Key);
			}
		}
		for (const auto& [Key, Level] : Table.Entries)
		{
			(void)Level;
			if (Seen.insert(Key).second)
			{
				Keys.push_back(Key);
			}
		}
		const uint32_t Buckets = Table.WireBucketCount ? Table.WireBucketCount : 256;
		std::stable_sort(Keys.begin(), Keys.end(), [Buckets](uint32_t Left, uint32_t Right)
		{
			return Left % Buckets < Right % Buckets;
		});
		std::vector<FComponentRestockTarget> Targets;
		for (uint32_t Key : Keys)
		{
			FComponentRestockTarget Target{Key, Table.Entries.at(Key), 8, {}};
			for (const auto& [ComponentId, WeenieClass] : Spells.ComponentClasses)
			{
				if (WeenieClass == Key)
				{
					if (const auto Component = Spells.Components.find(ComponentId); Component != Spells.Components.end())
					{
						Target.Category = Component->second.Category;
						Target.Name = Component->second.Name;
						break;
					}
				}
			}
			Targets.push_back(std::move(Target));
		}
		return Targets;
	}

	FComponentRestockPlan PlanComponentRestock(const FComponentRestockRequest& Request,
		const std::map<uint32_t, uint64_t>& Owned, const std::vector<FComponentRestockStock>& Stock,
		std::vector<FComponentRestockLine> Existing, float SellMultiplier)
	{
		FComponentRestockPlan Plan;
		Plan.Lines = std::move(Existing);
		uint64_t AddedCost = 0;
		std::optional<size_t> LastChangedLine;
		uint32_t PreviousQuantity = 0;
		FVendorInfo Vendor;
		Vendor.SellPriceMultiplier = SellMultiplier;
		for (const FComponentRestockTarget& Target : Request.Targets)
		{
			if (Request.Command.MaximumPrice > 0 && AddedCost >= static_cast<uint32_t>(Request.Command.MaximumPrice))
			{
				if (LastChangedLine)
				{
					if (PreviousQuantity)
					{
						Plan.Lines[*LastChangedLine].Quantity = PreviousQuantity;
					}
					else
					{
						Plan.Lines.erase(Plan.Lines.begin() + *LastChangedLine);
					}
				}
				Plan.bPriceReached = true;
				break;
			}
			const auto Held = Owned.find(Target.WeenieClass);
			const uint64_t Count = Held == Owned.end() ? 0 : Held->second;
			if (Target.Desired <= 0 || Target.Desired > 5000 || Count >= static_cast<uint32_t>(Target.Desired) ||
				(Request.Command.Category != 8 && Target.Category != Request.Command.Category))
			{
				continue;
			}
			const auto Item = std::find_if(Stock.begin(), Stock.end(), [&Target](const FComponentRestockStock& Row)
			{
				return Row.WeenieClass == Target.WeenieClass;
			});
			if (Item == Stock.end())
			{
				Plan.MissingClasses.push_back(Target.WeenieClass);
				continue;
			}
			auto Line = std::find_if(Plan.Lines.begin(), Plan.Lines.end(), [&Item](const FComponentRestockLine& Row)
			{
				return Row.ItemId == Item->ItemId;
			});
			const uint32_t Staged = Line == Plan.Lines.end() ? 0 : Line->Quantity;
			const uint32_t Deficit = static_cast<uint32_t>(Target.Desired - Count);
			if (Staged >= Deficit)
			{
				continue;
			}
			const uint32_t Available = std::min(Item->Available, 5000u);
			const uint32_t Desired = std::min(Deficit, Available);
			if (Desired < Deficit)
			{
				Plan.MissingClasses.push_back(Target.WeenieClass);
			}
			if (Desired <= Staged)
			{
				continue;
			}
			FPublicWeenieDesc Description;
			Description.Value = Item->UnitValue;
			Description.ItemType = Item->ItemType;
			const uint32_t Cost = QuoteVendorItem(Vendor, Description, 1, Desired - Staged, false);
			if (!Cost)
			{
				continue;
			}
			AddedCost += Cost;
			if (Line == Plan.Lines.end())
			{
				LastChangedLine = Plan.Lines.size();
				PreviousQuantity = 0;
				Plan.Lines.push_back({Item->ItemId, Desired});
			}
			else
			{
				LastChangedLine = static_cast<size_t>(Line - Plan.Lines.begin());
				PreviousQuantity = Staged;
				Line->Quantity = Desired;
			}
		}
		return Plan;
	}
}
