#include "AcNativeSelectionLog.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCreateObject.h"
#include "AcNativeSelectionKeyTestAccess.h"
#include "CoreGlobals.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"

namespace
{
/** The selection lines any thread logs while it lives. */
class FSelectionLogLines final : public FOutputDevice
{
public:
	FSelectionLogLines() { GLog->AddOutputDevice(this); }
	~FSelectionLogLines() override { GLog->RemoveOutputDevice(this); }
	void Serialize(const TCHAR* Line, ELogVerbosity::Type, const FName&) override
	{
		if (FCString::Strstr(Line, TEXT("Native selection 0x")))
		{
			FScopeLock Scope(&Mutex);
			Lines.Add(Line);
		}
	}
	bool CanBeUsedOnAnyThread() const override { return true; }
	bool CanBeUsedOnMultipleThreads() const override { return true; }
	TArray<FString> Take()
	{
		GLog->Flush();
		FScopeLock Scope(&Mutex);
		return MoveTemp(Lines);
	}

private:
	FCriticalSection Mutex;
	TArray<FString> Lines;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionLogTest, "Mattekar.NativeCore.Selection.Log",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionLogTest::RunTest(const FString&)
{
	AcCore::FCreateObject Bush;
	Bush.Weenie.Name.Text = "Withered Bush";
	Bush.Weenie.WeenieClassId = 25759;
	Bush.Physics.SetupId = 0x02001003;
	Bush.Physics.State = 0x408;
	Bush.Physics.AnimationFrameId = 0x65;
	Bush.Physics.Scale = 1.5f;
	Bush.Physics.Position.CellId = 0x8387002F;
	Bush.Physics.Position.Origin = {1.0f, 2.0f, 50.0f};
	TestEqual(TEXT("an object in the world"), AcDescribeNativeSelection(Bush, 20.5f),
		TEXT(" name=\"Withered Bush\" class=25759 setup=0x02001003 scale=1.500 state=0x00000408 placement=0x65"
			" cell=0x8387002F origin=(1.000, 2.000, 50.000) above_terrain=29.500"));
	TestTrue(TEXT("where the land is not known"),
		AcDescribeNativeSelection(Bush, std::nullopt).EndsWith(TEXT(" above_terrain=unknown")));

	const auto IsNamed = [](const AcCore::FCreateObject& Object)
	{
		return AcDescribeNativeSelection(Object, std::nullopt).Contains(TEXT("Somebody"));
	};
	AcCore::FCreateObject Named = Bush;
	Named.Weenie.Name.Text = "Somebody";
	TestTrue(TEXT("a plain name is logged"), IsNamed(Named));
	AcCore::FCreateObject Player = Named;
	Player.Weenie.DescriptionFlags = 0x8;
	TestEqual(TEXT("a player has no details"), AcDescribeNativeSelection(Player, 1.0f), TEXT(" player"));
	AcCore::FCreateObject Corpse = Named;
	Corpse.Weenie.DescriptionFlags = 0x2000;
	TestFalse(TEXT("nor a corpse a name"), IsNamed(Corpse));
	AcCore::FCreateObject Pet = Named;
	Pet.Weenie.PetOwnerId = 0x50000001;
	TestFalse(TEXT("nor a pet"), IsNamed(Pet));
	AcCore::FCreateObject House = Named;
	House.Weenie.HouseOwnerId = 0x50000001;
	TestFalse(TEXT("nor housing"), IsNamed(House));
	AcCore::FCreateObject Owned = Bush;
	for (const char* Name : {"Somebody's\nCottage", "Gift of Somebody's", "The Somebodys' Hall", "Somebody\x92s-Cottage",
		"Somebody's Cottage"})
	{
		Owned.Weenie.Name.Text = Name;
		TestFalse(TEXT("nor what is called somebody's"), IsNamed(Owned));
	}
	AcCore::FCreateObject Apostrophe = Bush;
	Apostrophe.Weenie.Name.Text = "Somebody Wa'sydo";
	TestTrue(TEXT("an apostrophe inside a word is only a name"), IsNamed(Apostrophe));
	TestTrue(TEXT("which still has its class"),
		AcDescribeNativeSelection(Owned, std::nullopt).StartsWith(TEXT(" name=withheld class=25759 ")));

	AcCore::FCreateObject Split = Bush;
	Split.Weenie.Name.Text = "Bush\nLogFake: \"line\"";
	const FString SplitLine = AcDescribeNativeSelection(Split, std::nullopt);
	TestTrue(TEXT("a name stays on its line"), SplitLine.StartsWith(TEXT(" name=\"Bush?LogFake: ?line?\" class=")));

	// Each selection has one line, in order, and the player's name none.
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 Shrub = 0x80001301;
	constexpr uint32 Stranger = 0x50001302;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::PlaceCreature(*Worker, Shrub, 13.0f, 0);
	Access::PlaceCreature(*Worker, Stranger, 14.0f, 0x8);
	FSelectionLogLines Log;
	Worker->SetSelection(Shrub);
	Worker->SetSelection(Stranger);
	Worker->SetSelection(0);
	Access::PumpSelectionLog(*Worker);
	Access::PumpSelectionLog(*Worker);
	const TArray<FString> Lines = Log.Take();
	if (TestEqual(TEXT("one line for each selection"), Lines.Num(), 3))
	{
		TestTrue(TEXT("the object with where it is"), Lines[0].Contains(TEXT("Native selection 0x80001301 name=")) &&
			Lines[0].Contains(TEXT(" cell=0xDA55001D origin=(13.000, 10.000, 0.000) above_terrain=unknown")));
		TestTrue(TEXT("the player"), Lines[1].EndsWith(TEXT("Native selection 0x50001302 player")));
		TestTrue(TEXT("and nothing selected"), Lines[2].EndsWith(TEXT("Native selection 0x00000000")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
