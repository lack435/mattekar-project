#include "Kit/AcUiTabGroups.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// ADR 0046 P3-27c kit (#2590): the tab group list arithmetic Chat's windows use (and the split spell bar's will),
// on a bare tab type: the gap a moved tab lands in, and each window's main tab after an edit.

namespace AcUiKitTabGroupsTests
{
	/** Any tab type with an Id and a Window: the kit's functions ask nothing else. */
	struct FTab
	{
		FString Id;
		FString Window;
	};

	/** Tabs from "Id:Window" specs ("A:" is on the primary window). */
	TArray<FTab> MakeTabs(std::initializer_list<const TCHAR*> Specs)
	{
		TArray<FTab> Result;
		for (const TCHAR* Spec : Specs)
		{
			FString Id;
			FString Window;
			FString(Spec).Split(TEXT(":"), &Id, &Window);
			Result.Add(FTab{Id, Window});
		}
		return Result;
	}

	/** The list as "Id:Window" specs joined by spaces, for one readable comparison. */
	FString Describe(const TArray<FTab>& Tabs)
	{
		TArray<FString> Parts;
		for (const FTab& Tab : Tabs)
		{
			Parts.Add(Tab.Id + TEXT(":") + Tab.Window);
		}
		return FString::Join(Parts, TEXT(" "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabGroupsPlaceInGapTest,
	"Mattekar.UI.Kit.TabGroups.PlaceInGap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcUiKitTabGroupsPlaceInGapTest::RunTest(const FString& Parameters)
{
	using namespace AcUiKitTabGroupsTests;
	// By window: A, B, C on the primary window; D's window holds D and E.
	const TArray<FTab> Start = MakeTabs({TEXT("A:"), TEXT("B:"), TEXT("C:"), TEXT("D:D"), TEXT("E:D")});
	const TArray<FString> Primary = {TEXT("A"), TEXT("B"), TEXT("C")};
	const TArray<FString> WindowD = {TEXT("D"), TEXT("E")};

	TArray<FTab> Next = Start;
	AcUiTabGroups::PlaceInGap(Next, {TEXT("C")}, TEXT("D"), WindowD, 1);
	TestEqual(TEXT("into another window's gap: before the tab after it, marked for that window"), Describe(Next),
		FString(TEXT("A: B: D:D C:D E:D")));

	Next = Start;
	AcUiTabGroups::PlaceInGap(Next, {TEXT("A")}, FString(), Primary, 3);
	TestEqual(TEXT("past a strip's last tab: after its window's last tab, before another window's"), Describe(Next),
		FString(TEXT("B: C: A: D:D E:D")));

	Next = Start;
	AcUiTabGroups::PlaceInGap(Next, {TEXT("B")}, FString(), Primary, 1);
	TestEqual(TEXT("the moved tab itself does not count: its own gap changes nothing"), Describe(Next), Describe(Start));

	Next = Start;
	AcUiTabGroups::PlaceInGap(Next, {TEXT("C")}, FString(), Primary, -4);
	TestEqual(TEXT("a gap before the strip is its first"), Describe(Next), FString(TEXT("C: A: B: D:D E:D")));

	Next = Start;
	AcUiTabGroups::PlaceInGap(Next, WindowD, FString(), Primary, 1);
	TestEqual(TEXT("a whole window lands in order"), Describe(Next), FString(TEXT("A: D: E: B: C:")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabGroupsMainTabTest,
	"Mattekar.UI.Kit.TabGroups.MainTabNormalization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcUiKitTabGroupsMainTabTest::RunTest(const FString& Parameters)
{
	using namespace AcUiKitTabGroupsTests;
	const FString NewWindow = TEXT("+window");

	// Stored form: a main tab's Window is empty, a docked tab's names its main tab.
	TArray<FTab> Next = MakeTabs({TEXT("A:"), TEXT("D:D"), TEXT("E:D")});
	AcUiTabGroups::FArrangement Arrangement;
	TestTrue(TEXT("resolved"), AcUiTabGroups::ResolveArrangement(Next, NewWindow, Arrangement));
	TestEqual(TEXT("stored: main empty, docked names its main"), Describe(Next), FString(TEXT("A: D: E:D")));
	TestTrue(TEXT("D is its window's main tab"), Arrangement.Mains.Num() == 1 && Arrangement.Mains.Contains(TEXT("D")));
	TestEqual(TEXT("the window keeps its main tab"), Arrangement.Successors.FindRef(TEXT("D")), FString(TEXT("D")));
	TestTrue(TEXT("no new window"), Arrangement.NewWindowMain.IsEmpty());

	// Hand-over: D leaves its window (to the primary), so E, its next tab, is that window's main tab now.
	Next = MakeTabs({TEXT("A:"), TEXT("D:"), TEXT("E:D")});
	TestTrue(TEXT("resolved after the main tab left"), AcUiTabGroups::ResolveArrangement(Next, NewWindow, Arrangement));
	TestEqual(TEXT("the window passes to its next tab"), Arrangement.Successors.FindRef(TEXT("D")), FString(TEXT("E")));
	TestTrue(TEXT("E is the only main tab"), Arrangement.Mains.Num() == 1 && Arrangement.Mains.Contains(TEXT("E")));
	TestEqual(TEXT("stored with E as main"), Describe(Next), FString(TEXT("A: D: E:")));

	// A new window: its tab is its main tab, reported apart from the windows that already were.
	Next = MakeTabs({TEXT("A:"), TEXT("B:+window"), TEXT("D:D")});
	TestTrue(TEXT("resolved with a new window"), AcUiTabGroups::ResolveArrangement(Next, NewWindow, Arrangement));
	TestEqual(TEXT("the new window's main"), Arrangement.NewWindowMain, FString(TEXT("B")));
	TestTrue(TEXT("both windows' mains"), Arrangement.Mains.Num() == 2 && Arrangement.Mains.Contains(TEXT("B")));
	TestFalse(TEXT("a new window is no successor"), Arrangement.Successors.Contains(NewWindow));

	// The primary window keeps a tab: refused, the list untouched.
	Next = MakeTabs({TEXT("A:+window"), TEXT("D:D")});
	const FString Before = Describe(Next);
	AcUiTabGroups::FArrangement Untouched;
	TestFalse(TEXT("an empty primary window is refused"), AcUiTabGroups::ResolveArrangement(Next, NewWindow, Untouched));
	TestEqual(TEXT("and the list is untouched"), Describe(Next), Before);
	TestTrue(TEXT("and nothing is reported"), Untouched.Mains.IsEmpty() && Untouched.Successors.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabGroupsChangedTest,
	"Mattekar.UI.Kit.TabGroups.ChangeDetection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcUiKitTabGroupsChangedTest::RunTest(const FString& Parameters)
{
	using namespace AcUiKitTabGroupsTests;
	const TArray<FTab> Current = MakeTabs({TEXT("A:"), TEXT("D:"), TEXT("E:D")});
	TestFalse(TEXT("the same list"), AcUiTabGroups::HasListChanged(Current, Current));
	TestTrue(TEXT("a tab moved"), AcUiTabGroups::HasListChanged(MakeTabs({TEXT("D:"), TEXT("A:"), TEXT("E:D")}), Current));
	TestTrue(TEXT("a tab changed window"), AcUiTabGroups::HasListChanged(MakeTabs({TEXT("A:"), TEXT("D:"), TEXT("E:")}), Current));
	TestTrue(TEXT("a window's key is case-sensitive"), AcUiTabGroups::HasListChanged(MakeTabs({TEXT("A:"), TEXT("D:"), TEXT("E:d")}), Current));
	const TSet<FString> Mains = {TEXT("D")};
	TestFalse(TEXT("the same mains"), AcUiTabGroups::HaveMainsChanged(Mains, Mains));
	TestTrue(TEXT("a main came"), AcUiTabGroups::HaveMainsChanged(TSet<FString>({TEXT("D"), TEXT("B")}), Mains));
	TestTrue(TEXT("a main was replaced"), AcUiTabGroups::HaveMainsChanged(TSet<FString>({TEXT("E")}), Mains));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
