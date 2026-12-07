#include "AcCore/AcComponentRestock.h"
#include "AcCore/AcPlayerStateActions.h"

#include <cassert>

int main()
{
	using namespace AcCore;
	assert(ParseComponentRestockArguments("")->Category == 8);
	assert(ParseComponentRestockArguments(" ScArAbS 100 ")->Category == 0);
	assert(ParseComponentRestockArguments("powders")->Category == 2);
	assert(ParseComponentRestockArguments("potions")->Category == 3);
	assert(ParseComponentRestockArguments("100")->MaximumPrice == 100);
	assert(ParseComponentRestockArguments("clear")->bClear);
	for (const char* Invalid : {"0", "-1", "2147483648", "100x", "x", "100 scarab", "herbs 0", "herbs 1 extra",
		"clear 100", "clear tapers"})
	{
		assert(!ParseComponentRestockArguments(Invalid));
	}
	FPlayerDescriptionOptions Options;
	Options.DesiredComponents.WireBucketCount = 256;
	Options.DesiredComponents.Entries = {{691, 5}, {1643, 12}, {947, 3}};
	Options.DesiredComponents.InsertionOrder = {691, 947, 1643};
	FSpellDat Spells;
	Spells.ComponentClasses = {{1, 691}, {2, 1643}, {3, 947}};
	Spells.Components[1].Category = 0;
	Spells.Components[2].Category = 5;
	Spells.Components[3].Category = 0;
	FComponentRestockRequest Request;
	Request.Targets = GetComponentRestockTargets(Options, Spells);
	assert(Request.Targets[0].WeenieClass == 1643);
	assert(Request.Targets[1].WeenieClass == 947); // Same bucket as 691, inserted later.
	assert(Request.Targets[2].WeenieClass == 691);
	Request.Targets.erase(Request.Targets.begin() + 1);
	const std::map<uint32_t, uint64_t> Owned{{691, 1}, {1643, 1}};
	const std::vector<FComponentRestockStock> Stock{{10, 1643, 5000, 10, 0x1000}, {11, 691, 5000, 20, 0x1000}};
	auto Plan = PlanComponentRestock(Request, Owned, Stock, {}, 1.55f);
	assert(Plan.Lines.size() == 2 && Plan.Lines[0].Quantity == 11 && Plan.Lines[1].Quantity == 4);
	assert(PlanComponentRestock(Request, Owned, Stock, Plan.Lines, 1.55f).Lines[0].Quantity == 11);
	Request.Command.Category = 0;
	Plan = PlanComponentRestock(Request, Owned, Stock, {{99, 2}}, 1.55f);
	assert(Plan.Lines.size() == 2 && Plan.Lines[0].ItemId == 99 && Plan.Lines[1].Quantity == 4);
	Request.Command.Category = 8;
	Request.Command.MaximumPrice = 100;
	Plan = PlanComponentRestock(Request, Owned, Stock, {}, 1.55f);
	assert(Plan.bPriceReached && Plan.Lines.empty());
	// A budget rollback restores this invocation's update, never an unrelated staged tail.
	Plan = PlanComponentRestock(Request, Owned, Stock, {{10, 1}, {99, 2}}, 1.55f);
	assert(Plan.bPriceReached && Plan.Lines.size() == 2);
	assert(Plan.Lines[0].ItemId == 10 && Plan.Lines[0].Quantity == 1);
	assert(Plan.Lines[1].ItemId == 99 && Plan.Lines[1].Quantity == 2);
	Plan = PlanComponentRestock(Request, Owned, Stock, {{99, 2}}, 1.55f);
	assert(Plan.bPriceReached && Plan.Lines.size() == 1 && Plan.Lines[0].ItemId == 99);
	// No final budget check after the last desired key.
	Request.Targets.erase(Request.Targets.begin());
	Request.Command.MaximumPrice = 1;
	Plan = PlanComponentRestock(Request, Owned, Stock, {}, 1.55f);
	assert(!Plan.bPriceReached && Plan.Lines.size() == 1 && Plan.Lines[0].Quantity == 4);
	Request.Command.MaximumPrice = 0;
	auto Limited = Stock;
	Limited[1].Available = 2;
	Plan = PlanComponentRestock(Request, Owned, Limited, {}, 1.55f);
	assert(Plan.Lines[0].Quantity == 2 && Plan.MissingClasses == std::vector<uint32_t>{691});
	Plan = PlanComponentRestock(Request, Owned, {}, {{99, 2}}, 1.55f);
	assert(Plan.Lines.size() == 1 && Plan.MissingClasses.size() == 1);
	// Already staged above the target cannot underflow into a large addition.
	Plan = PlanComponentRestock(Request, Owned, Stock, {{11, 20}}, 1.55f);
	assert(Plan.Lines[0].Quantity == 20);
	assert(PlanComponentRestock(Request, {{691, 5}}, Stock, {}, 1.55f).Lines.empty());
	FPlayerStateActions State(Options);
	State.SetDesiredComponent(691, 9);
	assert(GetComponentRestockTargets(State.GetOptions(), Spells)[1].WeenieClass == 947);
	State.ClearDesiredComponents();
	assert(GetComponentRestockTargets(State.GetOptions(), Spells).empty());
}
