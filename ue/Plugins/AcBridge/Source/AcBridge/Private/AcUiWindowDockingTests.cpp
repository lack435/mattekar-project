#include "AcBridgeLog.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/UserInterfaceSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeLock.h"

// ADR 0046 P3 docking, pure: the ladder a contextual window docks down beside the Inventory
// (UAcUiWindowManager::ComputeDockedLayout) and the Inventory's open and close bookkeeping
// (FAcUiDockHostState). The window manager applies them at runtime (AcUiWindowDockingRuntimeTests.cpp).

namespace AcUiDockingTests
{
	const FName GInventory(TEXT("Inventory"));
	const FName GVendor(TEXT("Vendor"));
	const FName GCrafting(TEXT("CraftingSalvage"));
	const FName GHousing(TEXT("HousingContext"));
	const FName GTray(TEXT("ExternalContainer"));

	/** The Inventory from its registry row, at its default placement unless given a top-left, and its guests' rows. */
	FAcUiDockInputs MakeInputs(FAutomationTestBase& Test, const FVector2D& View, const TArray<FName>& Guests,
		bool bHostFixed = false, TOptional<FVector2D> HostTopLeft = TOptional<FVector2D>())
	{
		FAcUiDockInputs Inputs;
		Inputs.ViewportUnits = View;
		Inputs.HostId = GInventory;
		if (const FAcUiPanelDescriptor* Host = AcUiPanels::FindDescriptor(GInventory))
		{
			Inputs.HostSize = Host->DefaultSize;
			Inputs.HostMinSize = Host->MinSize;
		}
		Inputs.HostTopLeft = HostTopLeft.IsSet() ? HostTopLeft.GetValue()
			: UAcUiWindowManager::ComputeDefaultWindowTopLeft(View, Inputs.HostSize, 0);
		Inputs.bHostFixed = bHostFixed;
		for (const FName Id : Guests)
		{
			FAcUiDockGuestInput& Guest = Inputs.Guests.AddDefaulted_GetRef();
			Test.TestTrue(FString::Printf(TEXT("%s docks (its registry row)"), *Id.ToString()),
				UAcUiWindowManager::DescribeDockGuest(Id, Guest));
		}
		return Inputs;
	}

	const FAcUiDockedWindow* FindGuest(const FAcUiDockedLayout& Layout, FName Id)
	{
		return Layout.Guests.FindByPredicate([Id](const FAcUiDockedWindow& Window) { return Window.Id == Id; });
	}

	/** The rules every docked layout keeps, whatever the viewport. */
	void CheckInvariants(FAutomationTestBase& Test, const FString& Label, const FAcUiDockInputs& Inputs,
		const FAcUiDockedLayout& Layout)
	{
		const double Tolerance = 0.02;
		const FVector2D& View = Inputs.ViewportUnits;
		const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(View);
		const FBox2D& Host = Layout.HostRect;
		if (Layout.bHostShrunk)
		{
			Test.TestTrue(Label + TEXT(": the host shrinks to no less than 480"), Host.GetSize().Y >= 480.0 - Tolerance);
		}
		TArray<TPair<FName, FBox2D>> Rects = {TPair<FName, FBox2D>(Inputs.HostId, Host)};
		for (int32 Index = 0; Index < Layout.Guests.Num(); ++Index)
		{
			const FAcUiDockedWindow& Window = Layout.Guests[Index];
			const FAcUiDockGuestInput& Guest = Inputs.Guests[Index];
			const FString Name = FString::Printf(TEXT("%s %s"), *Label, *Guest.Id.ToString());
			if (!Window.IsDocked())
			{
				Test.TestTrue(Name + TEXT(": undocked, with a reason"), Window.UndockReason != EAcUiUndockReason::None);
				continue;
			}
			const FBox2D& Rect = Window.Rect;
			if (Window.Edge == EAcUiDockEdge::Left)
			{
				Test.TestTrue(Name + TEXT(": against the host's left edge, tops aligned"),
					FMath::IsNearlyEqual(Rect.Max.X, Host.Min.X, Tolerance) &&
					FMath::IsNearlyEqual(Rect.Min.Y, Host.Min.Y, Tolerance));
				Test.TestTrue(Name + TEXT(": no taller than the host, or its own minimum"),
					Rect.Max.Y <= FMath::Max(Host.Max.Y, Host.Min.Y + Guest.MinSize.Y) + Tolerance);
			}
			else
			{
				Test.TestTrue(Name + TEXT(": on the host's bottom edge, under it"),
					FMath::IsNearlyEqual(Rect.Min.Y, Host.Max.Y, Tolerance) && Rect.Min.X < Host.Max.X &&
					Rect.Max.X > Host.Min.X);
				Test.TestTrue(Name + TEXT(": right edges aligned, short of the awareness column"),
					FMath::IsNearlyEqual(Rect.Max.X, FMath::Min(Host.Max.X, Zone.Max.X), Tolerance));
				Test.TestTrue(Name + TEXT(": above the combat cluster"), Rect.Max.Y <= Zone.Max.Y + Tolerance);
			}
			if (Guest.bCombatContext)
			{
				Test.TestTrue(Name + TEXT(": clear of the awareness column"), Rect.Max.X <= Zone.Max.X + Tolerance);
			}
			const FVector2D Size = Rect.GetSize();
			Test.TestTrue(Name + TEXT(": no smaller than its minimum"),
				Size.X >= Guest.MinSize.X - Tolerance && Size.Y >= Guest.MinSize.Y - Tolerance);
			Test.TestEqual(Name + TEXT(": shrunk only when smaller than its size"), Window.bSessionShrunk,
				Size.X < Guest.Size.X - Tolerance || Size.Y < Guest.Size.Y - Tolerance);
			Rects.Emplace(Guest.Id, Rect);
		}
		for (int32 Index = 0; Index < Rects.Num(); ++Index)
		{
			const FBox2D& Rect = Rects[Index].Value;
			Test.TestTrue(FString::Printf(TEXT("%s %s: inside the viewport's side margins"), *Label,
				*Rects[Index].Key.ToString()), Rect.Min.X >= 24.0 - Tolerance && Rect.Max.X <= View.X - 24.0 + Tolerance);
			for (int32 Other = Index + 1; Other < Rects.Num(); ++Other)
			{
				const FBox2D& B = Rects[Other].Value;
				const double OverlapX = FMath::Min(Rect.Max.X, B.Max.X) - FMath::Max(Rect.Min.X, B.Min.X);
				const double OverlapY = FMath::Min(Rect.Max.Y, B.Max.Y) - FMath::Max(Rect.Min.Y, B.Min.Y);
				Test.TestFalse(FString::Printf(TEXT("%s: %s and %s do not overlap"), *Label, *Rects[Index].Key.ToString(),
					*Rects[Other].Key.ToString()), OverlapX > Tolerance && OverlapY > Tolerance);
			}
		}
	}

	/** One guest's expected outcome. */
	struct FExpect
	{
		EAcUiDockEdge Edge = EAcUiDockEdge::None;
		EAcUiDockRung Rung = EAcUiDockRung::None;
		FVector2D Size = FVector2D::ZeroVector;
		EAcUiUndockReason Reason = EAcUiUndockReason::None;
	};

	FExpect Left(EAcUiDockRung Rung, double Width, double Height)
	{
		return FExpect{EAcUiDockEdge::Left, Rung, FVector2D(Width, Height)};
	}

	FExpect Below(EAcUiDockRung Rung, double Width, double Height)
	{
		return FExpect{EAcUiDockEdge::Below, Rung, FVector2D(Width, Height)};
	}

	FExpect Undocked(EAcUiUndockReason Reason)
	{
		return FExpect{EAcUiDockEdge::None, EAcUiDockRung::None, FVector2D::ZeroVector, Reason};
	}

	void CheckExpect(FAutomationTestBase& Test, const FString& Label, const FAcUiDockedLayout& Layout, FName Id,
		const FExpect& Expect, double Tolerance)
	{
		const FAcUiDockedWindow* Window = FindGuest(Layout, Id);
		const FString Name = FString::Printf(TEXT("%s %s"), *Label, *Id.ToString());
		if (!Test.TestNotNull(Name + TEXT(": has a result"), Window))
		{
			return;
		}
		Test.TestEqual(Name + TEXT(": edge"), static_cast<int32>(Window->Edge), static_cast<int32>(Expect.Edge));
		Test.TestEqual(Name + TEXT(": rung"), static_cast<int32>(Window->Rung), static_cast<int32>(Expect.Rung));
		if (Expect.Edge == EAcUiDockEdge::None)
		{
			Test.TestEqual(Name + TEXT(": undock reason"), static_cast<int32>(Window->UndockReason),
				static_cast<int32>(Expect.Reason));
			return;
		}
		const FVector2D Size = Window->Rect.GetSize();
		Test.TestTrue(FString::Printf(TEXT("%s: %.2fx%.2f is %.2fx%.2f"), *Name, Size.X, Size.Y, Expect.Size.X,
			Expect.Size.Y), Size.Equals(Expect.Size, Tolerance));
	}

	/**
	 * Collects LogAcUi lines while alive. The undock line is at Log verbosity, which automation's
	 * expected messages never see (they capture Display and up).
	 */
	class FLogCapture : public FOutputDevice
	{
	public:
		FLogCapture() { GLog->AddOutputDevice(this); }
		virtual ~FLogCapture() override { GLog->RemoveOutputDevice(this); }
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == LogAcUi.GetCategoryName())
			{
				FScopeLock Lock(&Guard);
				Lines.Add(Text);
			}
		}
		int32 Count(const TCHAR* Needle) const
		{
			FScopeLock Lock(&Guard);
			return Lines.FilterByPredicate([Needle](const FString& Line) { return Line.Contains(Needle); }).Num();
		}

	private:
		mutable FCriticalSection Guard;
		TArray<FString> Lines;
	};
}

// The docking table for the 484x680 Inventory across the resolutions and UI scales players use; the
// layout viewport comes from the project's DPI curve and the UI Scale (DefaultPlacementMatrix's
// method). Each 16:9 resolution is one layout per UI Scale (1280x720 a unit or two larger, its DPI
// curve key is 0.666), so the table is written per aspect and scale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingPairMatrixTest,
	"Mattekar.UI.WindowManager.Docking.PairMatrix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingPairMatrixTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	using ERung = EAcUiDockRung;
	using EWhy = EAcUiUndockReason;
	struct FCell
	{
		bool bUltrawide = false;
		float UiScale = 1.0f;
		FExpect Vendor, Crafting, Housing, Tray;
		/** The host's height with the tray (alone, and with Crafting). */
		double TrayHostHeight = 680.0;
		FExpect PairCrafting, PairTray;
	};
	struct FAlone
	{
		FName Id;
		const FExpect* Expect;
	};
	const FCell Cells[] = {
		// 16:9: layouts 2560x1440, 1920x1080, 1536x864 and 1280x720.
		{false, 0.75f, Left(ERung::Defaults, 840, 620), Left(ERung::Defaults, 520, 560), Left(ERung::Defaults, 500, 560),
			Below(ERung::Defaults, 760, 131), 680, Left(ERung::Defaults, 520, 560), Below(ERung::Defaults, 760, 131)},
		// UI Scale 1.0 (ADR 0046 P4-1, decision 2 of #2202): the zone ends above the stacked combat cluster
		// (784 tall since the item shortcuts lost their header, P4-4) and clear of the native 320-unit target frame (1239 wide, #2211), so the Vendor shrinks to
		// the 755.2 left of the Inventory, and the loot tray (#8710: 120 min) takes the Inventory down to 664.
		{false, 1.0f, Left(ERung::GuestShrunk, 755.2, 620), Left(ERung::Defaults, 520, 560),
			Left(ERung::Defaults, 500, 560), Below(ERung::HostShrunk, 760, 120), 664, Left(ERung::Defaults, 520, 560),
			Below(ERung::HostShrunk, 760, 120)},
		// UI Scale 1.25: Crafting narrows into the room left of the Inventory (its minimum is one slot row's
		// window); the Vendor and Housing spill over the player column (the Vendor narrowed to 660); the tray
		// has no room below (the Inventory would go under 480), so it takes the left edge over the player
		// column, narrowed to 660, unless Crafting holds that edge.
		{false, 1.25f, Left(ERung::OverPlayerColumn, 660, 620), Left(ERung::GuestShrunk, 376.96, 560),
			Left(ERung::OverPlayerColumn, 500, 560), Left(ERung::OverPlayerColumn, 660, 131), 680,
			Left(ERung::GuestShrunk, 376.96, 560), Undocked(EWhy::EdgeHeld)},
		// UI Scale 1.5: the Vendor spills over both columns, Crafting and Housing over the player column
		// (narrowed to 404); the tray has no room below nor left, and never covers the target.
		{false, 1.5f, Left(ERung::OverBothColumns, 748, 620), Left(ERung::OverPlayerColumn, 404, 560),
			Left(ERung::OverPlayerColumn, 404, 560), Undocked(EWhy::NoRoom), 680,
			Left(ERung::OverPlayerColumn, 404, 560), Undocked(EWhy::EdgeHeld)},
		// 3440x1440: layouts 3440x1440, 2580x1080, 2064x864 and 1720x720.
		{true, 0.75f, Left(ERung::Defaults, 840, 620), Left(ERung::Defaults, 520, 560), Left(ERung::Defaults, 500, 560),
			Below(ERung::Defaults, 760, 131), 680, Left(ERung::Defaults, 520, 560), Below(ERung::Defaults, 760, 131)},
		{true, 1.0f, Left(ERung::Defaults, 840, 620), Left(ERung::Defaults, 520, 560), Left(ERung::Defaults, 500, 560),
			Below(ERung::HostShrunk, 760, 120), 664, Left(ERung::Defaults, 520, 560), Below(ERung::HostShrunk, 760, 120)},
		// UI Scale 1.25: the Vendor fits the zone at its size; the tray has no room below, so it takes the
		// left edge at its size, unless Crafting holds it.
		{true, 1.25f, Left(ERung::Defaults, 840, 620), Left(ERung::Defaults, 520, 560), Left(ERung::Defaults, 500, 560),
			Left(ERung::Defaults, 760, 131), 680, Left(ERung::Defaults, 520, 560), Undocked(EWhy::EdgeHeld)},
		// UI Scale 1.5: the Vendor spills over the player column at its 840; Crafting and Housing fit at their
		// sizes; the tray alone falls back to the left edge over the player column, and with Crafting
		// open that edge is held.
		{true, 1.5f, Left(ERung::OverPlayerColumn, 840, 620), Left(ERung::Defaults, 520, 560),
			Left(ERung::Defaults, 500, 560), Left(ERung::OverPlayerColumn, 760, 131), 680,
			Left(ERung::Defaults, 520, 560), Undocked(EWhy::EdgeHeld)},
	};

	const UUserInterfaceSettings* Settings = GetDefault<UUserInterfaceSettings>();
	const float ApplicationScale = Settings->ApplicationScale;
	const FIntPoint Resolutions[] = {
		FIntPoint(1280, 720), FIntPoint(1920, 1080), FIntPoint(2560, 1440), FIntPoint(3440, 1440)};
	for (const FIntPoint& Pixels : Resolutions)
	{
		const float DpiScale = Settings->GetDPIScaleBasedOnSize(Pixels);
		const float CurveScale = ApplicationScale > 0.0f ? DpiScale / ApplicationScale : DpiScale;
		const bool bUltrawide = Pixels.X * 9 != Pixels.Y * 16;
		// 1280x720's layouts are up to two units larger than the table's; the rest are exact.
		const double Tolerance = Pixels == FIntPoint(1280, 720) ? 2.0 : 0.05;
		for (const FCell& Cell : Cells)
		{
			if (Cell.bUltrawide != bUltrawide)
			{
				continue;
			}
			const FVector2D View = AcUiLayoutCheck::LayoutSizeFor(Pixels, CurveScale, Cell.UiScale);
			const FString Case = FString::Printf(TEXT("%dx%d@%.2f"), Pixels.X, Pixels.Y, Cell.UiScale);
			const FAlone Alone[] = {
				{GVendor, &Cell.Vendor}, {GCrafting, &Cell.Crafting}, {GHousing, &Cell.Housing}, {GTray, &Cell.Tray}};
			for (const FAlone& Guest : Alone)
			{
				const FAcUiDockInputs Inputs = MakeInputs(*this, View, {Guest.Id});
				const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
				CheckExpect(*this, Case, Layout, Guest.Id, *Guest.Expect, Tolerance);
				CheckInvariants(*this, Case + TEXT(" ") + Guest.Id.ToString(), Inputs, Layout);
				if (Guest.Id == GTray)
				{
					TestTrue(FString::Printf(TEXT("%s: with the tray the Inventory is %.2f tall"), *Case,
						Layout.HostRect.GetSize().Y), FMath::IsNearlyEqual(Layout.HostRect.GetSize().Y, Cell.TrayHostHeight,
						Tolerance));
				}
			}
			// Crafting and the tray, in either order: the same layout.
			const FAcUiDockInputs CraftingFirst = MakeInputs(*this, View, {GCrafting, GTray});
			const FAcUiDockInputs TrayFirst = MakeInputs(*this, View, {GTray, GCrafting});
			const FAcUiDockedLayout Pair = UAcUiWindowManager::ComputeDockedLayout(CraftingFirst);
			const FAcUiDockedLayout Reversed = UAcUiWindowManager::ComputeDockedLayout(TrayFirst);
			const FString PairCase = Case + TEXT(" Crafting+tray");
			CheckExpect(*this, PairCase, Pair, GCrafting, Cell.PairCrafting, Tolerance);
			CheckExpect(*this, PairCase, Pair, GTray, Cell.PairTray, Tolerance);
			TestTrue(FString::Printf(TEXT("%s: the Inventory is %.2f tall"), *PairCase, Pair.HostRect.GetSize().Y),
				FMath::IsNearlyEqual(Pair.HostRect.GetSize().Y, Cell.TrayHostHeight, Tolerance));
			CheckInvariants(*this, PairCase, CraftingFirst, Pair);
			TestTrue(PairCase + TEXT(": the host lands in the same place in either order"),
				Pair.HostRect.Min.Equals(Reversed.HostRect.Min, 0.001) && Pair.HostRect.Max.Equals(Reversed.HostRect.Max, 0.001));
			for (const FName Id : {GCrafting, GTray})
			{
				const FAcUiDockedWindow* A = FindGuest(Pair, Id);
				const FAcUiDockedWindow* B = FindGuest(Reversed, Id);
				TestTrue(FString::Printf(TEXT("%s %s: the same in either order"), *PairCase, *Id.ToString()),
					A != nullptr && B != nullptr && A->Edge == B->Edge && A->Rung == B->Rung &&
					A->Rect.Min.Equals(B->Rect.Min, 0.001) && A->Rect.Max.Equals(B->Rect.Max, 0.001));
			}
		}
	}
	return true;
}

// The primary resolution (#2208 review): at 1920x1080, UI Scale 1, the Vendor and the Inventory dock inside
// the window zone, clear of both HUD columns, the Vendor shrunk to the room left of the Inventory; with the
// loot tray under the Inventory too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingVendorPairInsideZoneTest,
	"Mattekar.UI.WindowManager.Docking.VendorPairInsideZoneAt1080p",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingVendorPairInsideZoneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	const FVector2D View(1920.0, 1080.0);
	const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(View);
	const auto Inside = [&Zone](const FBox2D& Rect)
	{
		return Rect.Min.X >= Zone.Min.X - 0.01 && Rect.Min.Y >= Zone.Min.Y - 0.01 && Rect.Max.X <= Zone.Max.X + 0.01 &&
			Rect.Max.Y <= Zone.Max.Y + 0.01;
	};
	for (const TArray<FName>& Guests : {TArray<FName>{GVendor}, TArray<FName>{GVendor, GTray}})
	{
		const FString Case = Guests.Num() == 1 ? TEXT("the Vendor") : TEXT("the Vendor and the tray");
		const FAcUiDockInputs Inputs = MakeInputs(*this, View, Guests);
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		const FAcUiDockedWindow* Vendor = FindGuest(Layout, GVendor);
		if (!TestTrue(Case + TEXT(": the Vendor docks"), Vendor != nullptr && Vendor->IsDocked()))
		{
			continue;
		}
		TestEqual(Case + TEXT(": by shrinking to fit the zone, not by spilling over a HUD column"),
			static_cast<int32>(Vendor->Rung), static_cast<int32>(EAcUiDockRung::GuestShrunk));
		TestTrue(FString::Printf(TEXT("%s: the Inventory inside the window zone (%s)"), *Case, *Layout.HostRect.ToString()),
			Inside(Layout.HostRect));
		for (const FAcUiDockedWindow& Window : Layout.Guests)
		{
			TestTrue(FString::Printf(TEXT("%s: %s inside the window zone (%s)"), *Case, *Window.Id.ToString(),
				*Window.Rect.ToString()), Window.IsDocked() && Inside(Window.Rect));
		}
		CheckInvariants(*this, Case, Inputs, Layout);
	}
	return true;
}

// #9506: the Inventory is only as tall as a nearly empty pack makes it (#8710), shorter than the Vendor may be. The Vendor
// stays docked beside it, at its own minimum height; where even that has no room above the combat cluster it undocks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingShortHostKeepsLeftGuestTest,
	"Mattekar.UI.WindowManager.Docking.ShortHostKeepsLeftGuest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingShortHostKeepsLeftGuestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	FAcUiDockInputs Inputs = MakeInputs(*this, FVector2D(1743.0, 1081.0), {GVendor});
	Inputs.HostSize.Y = 424.0;
	const double Minimum = Inputs.Guests[0].MinSize.Y;
	TestTrue(TEXT("the Inventory is shorter than the Vendor's minimum"), Inputs.HostSize.Y < Minimum);
	const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
	CheckInvariants(*this, TEXT("a short Inventory"), Inputs, Layout);
	const FAcUiDockedWindow* Vendor = FindGuest(Layout, GVendor);
	if (TestTrue(TEXT("the Vendor stays docked on its left"), Vendor && Vendor->Edge == EAcUiDockEdge::Left))
	{
		TestEqual(TEXT("at its own minimum height"), Vendor->Rect.GetSize().Y, Minimum, 0.01);
	}
	TestEqual(TEXT("the Inventory keeps its height"), Layout.HostRect.GetSize().Y, 424.0, 0.01);

	// Saved so low that the Vendor's minimum would reach past the zone's bottom.
	const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(Inputs.ViewportUnits);
	Inputs.bHostFixed = true;
	Inputs.HostTopLeft = FVector2D(Zone.Max.X - Inputs.HostSize.X, Zone.Max.Y - Inputs.HostSize.Y);
	Inputs.bQuiet = true;
	const FAcUiDockedLayout Low = UAcUiWindowManager::ComputeDockedLayout(Inputs);
	const FAcUiDockedWindow* LowVendor = FindGuest(Low, GVendor);
	TestTrue(TEXT("with no room for its minimum it undocks"), LowVendor && !LowVendor->IsDocked() &&
		LowVendor->UndockReason == EAcUiUndockReason::NoRoom);
	return true;
}

// A saved Inventory is never moved or resized, not even for the session: its guests take the room
// beside and under it, and a guest with no room under it goes to its next edge.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingSavedHostKeptTest,
	"Mattekar.UI.WindowManager.Docking.SavedHostKept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingSavedHostKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	const FVector2D View(1920.0, 1080.0);
	// The zone runs from 312.8 to 1552 across and from 24 to 808 down (ADR 0046 P4-1, P4-4).
	{
		const FAcUiDockInputs Inputs = MakeInputs(*this, View, {GVendor}, true, FVector2D(1000.0, 100.0));
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		CheckExpect(*this, TEXT("saved at 1000,100"), Layout, GVendor, Left(EAcUiDockRung::GuestShrunk, 687.2, 620.0),
			0.01);
		TestTrue(TEXT("the saved host stays where it is"),
			Layout.HostRect.Min.Equals(FVector2D(1000.0, 100.0), 0.001) && !Layout.bHostMoved && !Layout.bHostShrunk);
		CheckInvariants(*this, TEXT("saved at 1000,100"), Inputs, Layout);
	}
	{
		// 680 tall from 180 ends at 860, past the zone's bottom: the host keeps its size, and the tray goes
		// to its next edge, narrowed to the 687.2 between the zone's left end and the host.
		const FAcUiDockInputs Inputs = MakeInputs(*this, View, {GTray}, true, FVector2D(1000.0, 180.0));
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		CheckExpect(*this, TEXT("saved at 1000,180"), Layout, GTray, Left(EAcUiDockRung::GuestShrunk, 687.2, 131.0), 0.01);
		const FAcUiDockedWindow* Tray = FindGuest(Layout, GTray);
		TestTrue(TEXT("left of the host, tops aligned"), Tray != nullptr &&
			Tray->Rect.Min.Equals(FVector2D(312.8, 180.0), 0.01) && Tray->Rect.Max.Equals(FVector2D(1000.0, 311.0), 0.01));
		TestTrue(TEXT("the saved host stays where it is, at its size"),
			Layout.HostRect.Min.Equals(FVector2D(1000.0, 180.0), 0.001) &&
			Layout.HostRect.Max.Equals(FVector2D(1484.0, 860.0), 0.001) && !Layout.bHostMoved && !Layout.bHostShrunk);
		CheckInvariants(*this, TEXT("saved at 1000,180"), Inputs, Layout);
		// The same host unsaved there may still shrink this session, and moves with the tray.
		const FAcUiDockInputs Movable = MakeInputs(*this, View, {GTray}, false, FVector2D(1000.0, 180.0));
		const FAcUiDockedLayout Moved = UAcUiWindowManager::ComputeDockedLayout(Movable);
		CheckExpect(*this, TEXT("movable at 1000,180"), Moved, GTray, Below(EAcUiDockRung::HostShrunk, 760.0, 120.0), 0.01);
		CheckInvariants(*this, TEXT("movable at 1000,180"), Movable, Moved);
	}
	{
		// With the left edge held too (Crafting there), the tray has no edge left under a saved host.
		const FAcUiDockInputs Inputs = MakeInputs(*this, View, {GCrafting, GTray}, true, FVector2D(1000.0, 180.0));
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		CheckExpect(*this, TEXT("saved at 1000,180 with Crafting"), Layout, GTray, Undocked(EAcUiUndockReason::EdgeHeld),
			0.01);
		TestFalse(TEXT("and the saved host is not shrunk for it"), Layout.bHostShrunk);
	}
	{
		// Saved at the left edge: there is no room left of it, even over the player column.
		const FAcUiDockInputs Inputs = MakeInputs(*this, View, {GVendor}, true, FVector2D(100.0, 100.0));
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		CheckExpect(*this, TEXT("saved at 100,100"), Layout, GVendor, Undocked(EAcUiUndockReason::NoRoom), 0.01);
		TestTrue(TEXT("the saved host is not moved to make room"), Layout.HostRect.Min.Equals(FVector2D(100.0, 100.0), 0.001));
		// A movable host in the same place goes right with its guest instead.
		const FAcUiDockInputs Movable = MakeInputs(*this, View, {GVendor}, false, FVector2D(100.0, 100.0));
		const FAcUiDockedLayout Moved = UAcUiWindowManager::ComputeDockedLayout(Movable);
		CheckExpect(*this, TEXT("movable at 100,100"), Moved, GVendor, Left(EAcUiDockRung::GuestShrunk, 755.2, 620.0),
			0.01);
		TestTrue(TEXT("the movable host moved"), Moved.bHostMoved);
		CheckInvariants(*this, TEXT("movable at 100,100"), Movable, Moved);
		// The tray has no room under it (680 tall from 100 ends 6 short of the zone's bottom, and a saved
		// host never shrinks) nor left of it: it opens undocked.
		const FAcUiDockInputs Tray = MakeInputs(*this, View, {GTray}, true, FVector2D(100.0, 100.0));
		const FAcUiDockedLayout UnderSaved = UAcUiWindowManager::ComputeDockedLayout(Tray);
		CheckExpect(*this, TEXT("tray under saved at 100,100"), UnderSaved, GTray,
			Undocked(EAcUiUndockReason::NoRoom), 0.01);
		CheckInvariants(*this, TEXT("tray under saved at 100,100"), Tray, UnderSaved);
	}
	{
		// At 1280x720 a movable Inventory spills over both columns with the Vendor; a saved one at
		// the same place never takes that rung (it cannot move), so the Vendor opens undocked.
		const FVector2D Small(1280.0, 720.0);
		const FAcUiDockInputs Movable = MakeInputs(*this, Small, {GVendor});
		CheckExpect(*this, TEXT("movable at 1280x720"), UAcUiWindowManager::ComputeDockedLayout(Movable), GVendor,
			Left(EAcUiDockRung::OverBothColumns, 748.0, 620.0), 0.01);
		const FAcUiDockInputs Saved = MakeInputs(*this, Small, {GVendor}, true);
		CheckExpect(*this, TEXT("saved at 1280x720"), UAcUiWindowManager::ComputeDockedLayout(Saved), GVendor,
			Undocked(EAcUiUndockReason::NoRoom), 0.01);
	}
	return true;
}

// A guest with no rung left opens undocked, with its reason, and the log says why once per guest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingUndockFallbackLoggedTest,
	"Mattekar.UI.WindowManager.Docking.UndockFallbackLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingUndockFallbackLoggedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	{
		FLogCapture Log;
		const FAcUiDockInputs Inputs = MakeInputs(*this, FVector2D(1280.0, 720.0), {GTray});
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		CheckExpect(*this, TEXT("1280x720"), Layout, GTray, Undocked(EAcUiUndockReason::NoRoom), 0.01);
		TestEqual(TEXT("the tray's undock is logged once, each edge's result named"), Log.Count(
			TEXT("Docking: ExternalContainer opens undocked beside Inventory (Below: no room; Left: no room)")), 1);
	}
	{
		FLogCapture Log;
		const FAcUiDockInputs Inputs = MakeInputs(*this, FVector2D(1920.0, 1080.0), {GVendor, GHousing});
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		CheckExpect(*this, TEXT("1920x1080"), Layout, GHousing, Undocked(EAcUiUndockReason::EdgeHeld), 0.01);
		TestEqual(TEXT("Housing's undock is logged once, naming the guest that holds the edge"), Log.Count(
			TEXT("Docking: HousingContext opens undocked beside Inventory (Left: held by Vendor)")), 1);
		TestEqual(TEXT("a docked guest is not logged"), Log.Count(TEXT("Docking: Vendor")), 0);
	}
	return true;
}

// One guest per edge: a later guest on a held edge opens undocked, the loot tray falls back to the
// left edge only while no guest holds it, and every guest's first choice comes before a fallback.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingTwoGuestsOnePerEdgeTest,
	"Mattekar.UI.WindowManager.Docking.TwoGuestsOnePerEdge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingTwoGuestsOnePerEdgeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	using ERung = EAcUiDockRung;
	const FVector2D Full(1920.0, 1080.0);
	const FVector2D Wide(1720.0, 720.0);
	struct FCase
	{
		const TCHAR* Label;
		FVector2D View;
		TArray<FName> Guests;
		TArray<FExpect> Expected;
	};
	const FCase Cases[] = {
		{TEXT("Vendor then Housing"), Full, {GVendor, GHousing},
			{Left(ERung::GuestShrunk, 755.2, 620), Undocked(EAcUiUndockReason::EdgeHeld)}},
		{TEXT("Housing then Vendor"), Full, {GHousing, GVendor},
			{Left(ERung::Defaults, 500, 560), Undocked(EAcUiUndockReason::EdgeHeld)}},
		// The tray under the Inventory takes it down to 664 (#8710: 120 min), which still leaves the Vendor beside it its own 620.
		{TEXT("Crafting and the tray"), Full, {GCrafting, GTray},
			{Left(ERung::Defaults, 520, 560), Below(ERung::HostShrunk, 760, 120)}},
		{TEXT("Vendor, Crafting and the tray"), Full, {GVendor, GCrafting, GTray},
			{Left(ERung::GuestShrunk, 755.2, 620), Undocked(EAcUiUndockReason::EdgeHeld), Below(ERung::HostShrunk, 760, 120)}},
		// At 1720x720 the tray has no room below, so it falls back to the left edge...
		{TEXT("the tray at 1720x720"), Wide, {GTray}, {Left(ERung::OverPlayerColumn, 760, 131)}},
		// ...unless Crafting opens, before or after it: Crafting's first choice comes first.
		{TEXT("the tray then Crafting at 1720x720"), Wide, {GTray, GCrafting},
			{Undocked(EAcUiUndockReason::EdgeHeld), Left(ERung::Defaults, 520, 560)}},
		{TEXT("Crafting then the tray at 1720x720"), Wide, {GCrafting, GTray},
			{Left(ERung::Defaults, 520, 560), Undocked(EAcUiUndockReason::EdgeHeld)}},
	};
	for (const FCase& Case : Cases)
	{
		const FAcUiDockInputs Inputs = MakeInputs(*this, Case.View, Case.Guests);
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		for (int32 Index = 0; Index < Case.Guests.Num(); ++Index)
		{
			CheckExpect(*this, Case.Label, Layout, Case.Guests[Index], Case.Expected[Index], 0.01);
		}
		CheckInvariants(*this, Case.Label, Inputs, Layout);
	}
	FAcUiDockGuestInput NotAGuest;
	TestFalse(TEXT("a window that does not dock has no dock row"), UAcUiWindowManager::DescribeDockGuest(TEXT("Magic"), NotAGuest));
	return true;
}

// The Inventory's bookkeeping: its guests open it and count as openers; it closes with the last
// of them, unless the player opened it; the player's close leaves the guests open, undocked, and
// they dock again when it reopens.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingHostBookkeepingTest,
	"Mattekar.UI.WindowManager.Docking.HostBookkeeping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingHostBookkeepingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingTests;
	using EHost = EAcUiDockHostAction;
	const auto HostAction = [this](const TCHAR* What, const FAcUiDockTransition& Transition, EHost Expected)
	{
		TestEqual(What, static_cast<int32>(Transition.Host), static_cast<int32>(Expected));
	};
	{
		// Opened by its guests: it closes when the last of them leaves.
		FAcUiDockHostState State;
		FAcUiDockTransition Transition = State.GuestJoined(GVendor);
		HostAction(TEXT("a guest opens the closed host"), Transition, EHost::Open);
		TestTrue(TEXT("and docks"), Transition.Dock == TArray<FName>{GVendor} && State.bHostOpen);
		Transition = State.GuestJoined(GTray);
		HostAction(TEXT("a second guest finds it open"), Transition, EHost::None);
		TestTrue(TEXT("docks, and counts as an opener"), Transition.Dock == TArray<FName>{GTray} &&
			State.OpenedBy == TArray<FName>({GVendor, GTray}));
		const FAcUiDockHostState Before = State;
		TestTrue(TEXT("joining twice changes nothing"), State.GuestJoined(GTray).Dock.IsEmpty() &&
			State.Guests == Before.Guests && State.OpenedBy == Before.OpenedBy);
		HostAction(TEXT("the first guest leaving leaves the host open"), State.GuestLeft(GVendor), EHost::None);
		TestTrue(TEXT("for the other opener"), State.bHostOpen);
		HostAction(TEXT("leaving without joining changes nothing"), State.GuestLeft(GCrafting), EHost::None);
		HostAction(TEXT("the last guest leaving closes it"), State.GuestLeft(GTray), EHost::Close);
		TestTrue(TEXT("so it is closed, with no guests"), !State.bHostOpen && State.Guests.IsEmpty() &&
			State.OpenedBy.IsEmpty());
	}
	{
		// Opened by the player: it never closes on its own.
		FAcUiDockHostState State;
		HostAction(TEXT("the player opens the host"), State.HostOpenedByPlayer(), EHost::None);
		const FAcUiDockTransition Joined = State.GuestJoined(GVendor);
		HostAction(TEXT("a guest joining the player's host"), Joined, EHost::None);
		TestTrue(TEXT("docks without becoming an opener"), Joined.Dock == TArray<FName>{GVendor} && State.OpenedBy.IsEmpty());
		HostAction(TEXT("the guest leaving"), State.GuestLeft(GVendor), EHost::None);
		TestTrue(TEXT("leaves the player's host open"), State.bHostOpen);
		HostAction(TEXT("opening an open host"), State.HostOpenedByPlayer(), EHost::None);
	}
	{
		// The player closes a host its guest opened: the guest stays, undocked, until it reopens.
		FAcUiDockHostState State;
		State.GuestJoined(GVendor);
		const FAcUiDockTransition Closed = State.HostClosedByPlayer();
		HostAction(TEXT("the player's close"), Closed, EHost::None);
		TestTrue(TEXT("leaves the guest open, undocked in place"), Closed.UndockInPlace == TArray<FName>{GVendor} &&
			State.bGuestsHeldUndocked && !State.bHostOpen && State.Guests == TArray<FName>{GVendor});
		TestTrue(TEXT("closing a closed host changes nothing"), State.HostClosedByPlayer().UndockInPlace.IsEmpty());
		const FAcUiDockTransition Reopened = State.HostOpenedByPlayer();
		TestTrue(TEXT("the player reopening it docks the guest again"), Reopened.Dock == TArray<FName>{GVendor} &&
			!State.bGuestsHeldUndocked && State.bHostOpen);
		HostAction(TEXT("and it is the player's now: the guest leaving"), State.GuestLeft(GVendor), EHost::None);
		TestTrue(TEXT("leaves it open"), State.bHostOpen);
	}
	{
		// A new guest reopens a host the player closed: every open guest docks and counts as an opener.
		FAcUiDockHostState State;
		State.GuestJoined(GVendor);
		State.HostClosedByPlayer();
		const FAcUiDockTransition Joined = State.GuestJoined(GTray);
		HostAction(TEXT("a new guest opens the host the player closed"), Joined, EHost::Open);
		TestTrue(TEXT("and both guests dock"), Joined.Dock == TArray<FName>({GVendor, GTray}) && !State.bGuestsHeldUndocked);
		HostAction(TEXT("the held guest leaving"), State.GuestLeft(GVendor), EHost::None);
		HostAction(TEXT("then the new one closes it"), State.GuestLeft(GTray), EHost::Close);
	}
	{
		// The last guest leaving a host the player closed clears the hold.
		FAcUiDockHostState State;
		State.GuestJoined(GVendor);
		State.HostClosedByPlayer();
		HostAction(TEXT("the held guest leaving a closed host"), State.GuestLeft(GVendor), EHost::None);
		TestFalse(TEXT("leaves nothing held"), State.bGuestsHeldUndocked);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
