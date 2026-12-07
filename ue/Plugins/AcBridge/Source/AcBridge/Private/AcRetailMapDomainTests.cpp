#include "AcRetailMapDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcCore/AcDatRegionCalendar.h"
#include "AcHousingModel.h"
#include "AcMapRetailLayout.h"
#include "AcOriginalViewRetailArt.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailHouseReport.h"
#include "AcRetailUiDomain.h"
#include "AcUiModelTestAccess.h"
#include "Containers/Set.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #5403: retail's World page on Original View's retail UI host (re/wire/ui-map.md): where gmMapUI puts the player's and
// the house's markers, its coordinates line, and the page as the player's DATs build it.

// The World page as the domain sets it: the last text, visibility and position of each element, and the notes it creates.
class FAcMapTestWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override { Visible.Add(ElementId, bVisible); }
	void MoveElementTo(uint32 ElementId, const FIntPoint& Position) override { Positions.Add(ElementId, Position); }
	void AddTemplateChild(uint32 ParentId, uint32 TemplateLayoutId, uint32 TemplateKey, uint32 ElementId,
		const FIntRect& Box) override
	{
		if (ParentId == AcMapRetail::Map && TemplateLayoutId == AcMapRetail::MapLayoutId &&
			TemplateKey == AcMapRetail::MapNoteTemplate)
		{
			Notes.Add(ElementId, Box);
		}
	}
	void SetElementTooltip(uint32 ElementId, const FString& Text) override { Tooltips.Add(ElementId, Text); }
	const FSlateBrush& GetBrush() override { return Brush; }

	TMap<uint32, FString> Texts;
	TMap<uint32, bool> Visible;
	TMap<uint32, FIntPoint> Positions;
	/** The town notes created under the Map from its note template, and the tooltips set. */
	TMap<uint32, FIntRect> Notes;
	TMap<uint32, FString> Tooltips;

private:
	FSlateBrush Brush;
};

// The run-time id of a town's hot spot.
static uint32 FindMapNote(const TCHAR* Name)
{
	const TConstArrayView<AcMapRetail::FMapNote> Notes = AcMapRetail::GetMapNotes();
	for (int32 Index = 0; Index < Notes.Num(); ++Index)
	{
		if (FCString::Strcmp(Notes[Index].Name, Name) == 0)
		{
			return AcMapRetail::FirstMapNote + static_cast<uint32>(Index);
		}
	}
	return 0u;
}

static FAcRetailMapPlayer MakeMapPlayer(bool bOutside, double EastWest, double NorthSouth)
{
	FAcRetailMapPlayer Player;
	Player.bOutside = bOutside;
	Player.EastWest = EastWest;
	Player.NorthSouth = NorthSouth;
	return Player;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMapDomainTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Map.Markers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMapDomainTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcMapRetail;
	TestTrue(TEXT("The Map opens retail's World page on the host"), UAcRetailUiDomain::HostsPanel(TEXT("Map")));

	// PlaceMarkerOnMap: east runs right and north runs up over the marker box, each quotient truncated toward zero.
	TestEqual(TEXT("Holtburg, 42.1N 33.6E: the marker's corner"), Retail::PlaceMarker(33.6, 42.1, Retail::PlayerIconSize),
		FIntPoint(158, 73));
	const FIntPoint Holtburg = Retail::PlaceMarker(33.6, 42.1, Retail::PlayerIconSize) + Retail::PlayerIconSize / 2;
	TestTrue(TEXT("and its centre about (166, 81), on Holtburg's glyph"),
		FMath::Abs(Holtburg.X - 166) <= 1 && FMath::Abs(Holtburg.Y - 81) <= 1);
	TestEqual(TEXT("The world's centre"), Retail::PlaceMarker(0.0, 0.0, Retail::PlayerIconSize), FIntPoint(119, 125));
	TestEqual(TEXT("The south-west corner"), Retail::PlaceMarker(-102.4, -102.4, Retail::PlayerIconSize),
		FIntPoint(-2, 250));
	TestEqual(TEXT("The north-east corner: a small negative quotient truncates to 0, not -1"),
		Retail::PlaceMarker(102.4, 102.4, Retail::PlayerIconSize), FIntPoint(240, 0));
	TestEqual(TEXT("The house marker centres its own 8 x 8"), Retail::PlaceMarker(0.0, 0.0, Retail::HouseIconSize),
		FIntPoint(123, 129));

	// The coordinates line: north-south first, a letter only for a value that is not exactly 0.
	TestEqual(TEXT("North and east"), Retail::FormatCoordinates(33.6, 42.1), FString(TEXT("42.1N, 33.6E")));
	TestEqual(TEXT("South and west"), Retail::FormatCoordinates(-12.3, -45.6), FString(TEXT("45.6S, 12.3W")));
	TestEqual(TEXT("An exact 0 has no letter"), Retail::FormatCoordinates(0.0, 5.0), FString(TEXT("5.0N, 0.0")));
	TestEqual(TEXT("Both 0"), Retail::FormatCoordinates(0.0, 0.0), FString(TEXT("0.0, 0.0")));
	TestEqual(TEXT("A value that rounds to 0 keeps its letter"), Retail::FormatCoordinates(-0.04, 0.0),
		FString(TEXT("0.0, 0.0W")));

	// InqPlayerCoords from a cell (the native session): Holtburg's land cell; an EnvCell has none.
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	TestTrue(TEXT("A land cell has coordinates"), Retail::FindLandCellCoordinates(0xA9B40019u, EastWest, NorthSouth));
	TestTrue(TEXT("Holtburg's cell is 33.6E 42.1N"),
		FMath::IsNearlyEqual(EastWest, 33.6) && FMath::IsNearlyEqual(NorthSouth, 42.1));
	TestFalse(TEXT("An EnvCell (a dungeon or an interior) has none"),
		Retail::FindLandCellCoordinates(0xA9B40105u, EastWest, NorthSouth));
	TestFalse(TEXT("No cell has none"), Retail::FindLandCellCoordinates(0u, EastWest, NorthSouth));
	// The bridge's map snapshot is a reading only for this frame, bridge and player: the frame is published before the
	// snapshot, so the one before can still show and must not count.
	FAcMapPlayerState Snapshot;
	Snapshot.bSnapshotValid = true;
	Snapshot.BridgeEpoch = 3u;
	Snapshot.PlayerIid = 0x50000092u;
	Snapshot.ObservedFrame = 41u;
	TestTrue(TEXT("This frame's snapshot is a reading"), Retail::IsCurrentMapSnapshot(Snapshot, 3u, 0x50000092u, 41u));
	TestFalse(TEXT("The frame before's is not"), Retail::IsCurrentMapSnapshot(Snapshot, 3u, 0x50000092u, 42u));
	TestFalse(TEXT("Another bridge's is not"), Retail::IsCurrentMapSnapshot(Snapshot, 4u, 0x50000092u, 41u));
	TestFalse(TEXT("Another player's is not"), Retail::IsCurrentMapSnapshot(Snapshot, 3u, 0x50000093u, 41u));
	Snapshot.bSnapshotValid = false;
	TestFalse(TEXT("An invalid snapshot is not"), Retail::IsCurrentMapSnapshot(Snapshot, 3u, 0x50000092u, 41u));
	// A Position's outside cell is the land cell under its origin, an EnvCell's too.
	TestTrue(TEXT("An interior's position finds its outside cell"),
		Retail::FindPositionCoordinates(0xA9B40105u, 3.0 * 24.0 + 1.0, 1.0, EastWest, NorthSouth) &&
		FMath::IsNearlyEqual(EastWest, 33.6) && FMath::IsNearlyEqual(NorthSouth, 42.1));
	TestFalse(TEXT("A position off the world's west edge has none"),
		Retail::FindPositionCoordinates(0x00100001u, -1.0, 1.0, EastWest, NorthSouth));

	UAcRetailMapDomain* Domain = NewObject<UAcRetailMapDomain>();
	const TSharedRef<FAcMapTestWindow> Window = MakeShared<FAcMapTestWindow>();
	Domain->Window = Window;
	Domain->InitializeWorldPage();
	TestTrue(TEXT("A page just built shows neither marker"),
		!Window->Visible.FindRef(Retail::PlayerIcon) && !Window->Visible.FindRef(Retail::HouseIcon));
	// PostInit's 53 town notes under the Map, each its town's name as its tooltip.
	TestEqual(TEXT("The page creates retail's 53 town hot spots"), Window->Notes.Num(), 53);
	const uint32 HoltburgNote = FindMapNote(TEXT("Holtburg"));
	TestTrue(TEXT("Holtburg's over its glyph"), Window->Notes.FindRef(HoltburgNote) == FIntRect(164, 77, 173, 85));
	TestEqual(TEXT("named as its tooltip"), Window->Tooltips.FindRef(HoltburgNote), FString(TEXT("Holtburg")));

	// Outside: the coordinates and the marker at its place.
	UAcHousingModel* Housing = NewObject<UAcHousingModel>();
	Domain->Refresh(MakeMapPlayer(true, 33.6, 42.1), Housing, {});
	TestEqual(TEXT("Outside: the coordinates"), Window->Texts.FindRef(Retail::CoordinateLabel),
		FString(TEXT("42.1N, 33.6E")));
	TestTrue(TEXT("and the marker shows"), Window->Visible.FindRef(Retail::PlayerIcon));
	TestEqual(TEXT("at Holtburg"), Window->Positions.FindRef(Retail::PlayerIcon), FIntPoint(158, 73));
	TestFalse(TEXT("No housing known: no house marker"), Window->Visible.FindRef(Retail::HouseIcon));

	// The date and time label (GameTime::GetDateTimeString): on a fixture calendar of 8-second days, six to a year, two
	// seconds ahead of the clock. Without a game time or a calendar each string is a space.
	const FString NoDateTime(TEXT("Date:  \nTime:  "));
	TestEqual(TEXT("No game time: a space for each"), Window->Texts.FindRef(Retail::DateTimeLabel), NoDateTime);
	const TSharedRef<AcCore::FRegionCalendar> Calendar = MakeShared<AcCore::FRegionCalendar>();
	Calendar->ZeroTime = 2.0;
	Calendar->ZeroYear = 10;
	Calendar->DayLength = 8.0f;
	Calendar->DaysPerYear = 6;
	Calendar->YearSpec = "P.Y.";
	Calendar->TimesOfDay = {{0.0f, "Night"}, {0.5f, "Day"}};
	Calendar->Seasons = {{0, "Thaw"}, {3, "Sow"}};
	Domain->Calendar = Calendar;
	Domain->bCalendarReadAttempted = true;
	Domain->Refresh(MakeMapPlayer(true, 33.6, 42.1), Housing, 22.0);
	TestEqual(TEXT("The fourth day starts the second season, at night"), Window->Texts.FindRef(Retail::DateTimeLabel),
		FString(TEXT("Date: Sow 1, 10 P.Y.\nTime: Night")));
	Domain->Refresh(MakeMapPlayer(true, 33.6, 42.1), Housing, 50.0);
	TestEqual(TEXT("A year on, half through the day"), Window->Texts.FindRef(Retail::DateTimeLabel),
		FString(TEXT("Date: Thaw 1, 11 P.Y.\nTime: Day")));
	Domain->Calendar = nullptr;
	Domain->Refresh(MakeMapPlayer(true, 33.6, 42.1), Housing, 22.0);
	TestEqual(TEXT("No calendar: a space for each"), Window->Texts.FindRef(Retail::DateTimeLabel), NoDateTime);

	// In an EnvCell the line is blank and the marker hides; the house marker does not depend on it.
	FAcUiModelTestAccess::SetHousing(*Housing, true, 1, 0xA9B40019u, 0u, {}, {});
	Domain->Refresh(MakeMapPlayer(false, 0.0, 0.0), Housing, {});
	TestTrue(TEXT("In an EnvCell the coordinates are blank"), Window->Texts.FindRef(Retail::CoordinateLabel).IsEmpty());
	TestFalse(TEXT("and the player's marker hides"), Window->Visible.FindRef(Retail::PlayerIcon));
	// The fixture's origin (12.5, 34.25) stands in the cell west and north of the house's: 33.3E 42.2N.
	TestTrue(TEXT("An owned house shows its marker"), Window->Visible.FindRef(Retail::HouseIcon));
	TestEqual(TEXT("at its outside cell"), Window->Positions.FindRef(Retail::HouseIcon),
		Retail::PlaceMarker(33.3, 42.2, Retail::HouseIconSize));
	FAcUiModelTestAccess::SetHousing(*Housing, true, Retail::UnmarkedHouseType, 0xA9B40019u, 0u, {}, {});
	Domain->Refresh(MakeMapPlayer(false, 0.0, 0.0), Housing, {});
	TestFalse(TEXT("A house of type 4 is not marked"), Window->Visible.FindRef(Retail::HouseIcon));
	FAcUiModelTestAccess::SetHousing(*Housing, false, 0, 0u, 0u, {}, {});
	Domain->Refresh(MakeMapPlayer(true, 0.0, 0.0), Housing, {});
	TestFalse(TEXT("No house: no marker"), Window->Visible.FindRef(Retail::HouseIcon));
	TestEqual(TEXT("Back outside at the centre"), Window->Texts.FindRef(Retail::CoordinateLabel),
		FString(TEXT("0.0, 0.0")));

	Domain->SetOpen(true);
	Domain->HandleButton(Retail::CloseButton);
	TestFalse(TEXT("The close button closes it"), Domain->IsOpen());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMapWorldPageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Map.WorldPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMapWorldPageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcMapRetail;
	const TSharedRef<const IAcOriginalViewUiAppearance> Appearance = IAcOriginalViewUiAppearance::GetRetail();
	if (&Appearance.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the World page is not checked"));
		return true;
	}
	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Appearance->CreateRetailWindowTab(Retail::WorldLayoutId, Retail::WorldRootKey, {});
	if (!TestTrue(TEXT("The installed World page builds"), Window.IsValid()))
	{
		return false;
	}
	UAcRetailMapDomain* Domain = NewObject<UAcRetailMapDomain>();
	Domain->Window = Window;
	Domain->InitializeWorldPage();
	UAcHousingModel* Housing = NewObject<UAcHousingModel>();
	FAcUiModelTestAccess::SetHousing(*Housing, true, 1, 0xA9B40019u, 0u, {}, {});
	Domain->Refresh(MakeMapPlayer(true, 33.6, 42.1), Housing, {});
	// The panels window's page container at its default size (re/wire/ui-panels.md), as the host fits a page into it.
	Window->ResizeRoot(FIntPoint(300, 362));
	TestEqual(TEXT("The page fills the panels window's container"), FVector2D(Window->GetBrush().ImageSize),
		FVector2D(300.0, 362.0));

	// The tabs and the close button along the top; the map centred below them, its labels above and below it.
	FIntRect Rect;
	TestTrue(TEXT("The Map tab at (0, 0), 138 x 25"),
		Window->FindElementRect(Retail::MapTab, Rect) && Rect == FIntRect(0, 0, 138, 25));
	TestTrue(TEXT("The House tab beside it"),
		Window->FindElementRect(Retail::HouseTab, Rect) && Rect == FIntRect(138, 0, 276, 25));
	Window->MovePointer(Rect.Min + Rect.Size() / 2);
	TestEqual(TEXT("The House tab takes the press"), Window->PressPointer(0.0), Retail::HouseTab);
	FIntRect WhileHeld;
	TestTrue(TEXT("The Map stays open while House is held"), Window->FindElementRect(Retail::Map, WhileHeld));
	Domain->HandleButton(Window->ReleasePointer());
	TestTrue(TEXT("Clicking House shows its report list"), Window->FindElementRect(Retail::HouseTextList, Rect));
	TestFalse(TEXT("House hides the Map page"), Window->FindElementRect(Retail::Map, Rect));
	Window->SetLayoutList(Retail::HouseTextList, Retail::HouseLayoutId,
		AcRetailHouse::BuildReport(Housing, 0, 1700086400), INDEX_NONE);
	FIntRect Price;
	TestTrue(TEXT("The report's row template resolves from the installed House layout"),
		Window->FindListRowFieldRect(Retail::HouseTextList, 0, Retail::HouseTextEntry, Price));
	FIntRect Bought;
	TestTrue(TEXT("The two-line price section is taller than the one-line purchase date"),
		Window->FindListRowFieldRect(Retail::HouseTextList, 2, Retail::HouseTextEntry, Bought) &&
		Price.Height() > Bought.Height());
	Window->MovePointer(FIntPoint(69, 12));
	TestEqual(TEXT("The Map tab takes the press"), Window->PressPointer(0.1), Retail::MapTab);
	Domain->HandleButton(Window->ReleasePointer());
	TestFalse(TEXT("Clicking Map hides the House report"), Window->FindElementRect(Retail::HouseTextList, Rect));
	FIntRect Close;
	TestTrue(TEXT("The close button at the right"),
		Window->FindElementRect(Retail::CloseButton, Close) && Close == FIntRect(276, 0, 300, 25));
	FIntRect Map;
	// The page below the tabs is 337 high; the map's 330-high field centres in it (3 down), the map 36 into the field.
	if (!TestTrue(TEXT("The map stands at (21, 64), 257 x 267"),
		Window->FindElementRect(Retail::Map, Map) && Map == FIntRect(21, 64, 278, 331)))
	{
		AddInfo(FString::Printf(TEXT("map at %s"), *Map.ToString()));
	}
	TestTrue(TEXT("The coordinates line just below it, as wide"),
		Window->FindElementRect(Retail::CoordinateLabel, Rect) && Rect.Min == FIntPoint(Map.Min.X, Map.Max.Y) &&
		Rect.Width() == 257);
	TestTrue(TEXT("The date and time label above it"),
		Window->FindElementRect(Retail::DateTimeLabel, Rect) && Rect.Min == Map.Min + FIntPoint(0, -32) &&
		Rect.Width() == 227);

	// The markers stand in the map's own pixels where PlaceMarkerOnMap puts them.
	TestTrue(TEXT("The player's marker at Holtburg"), Window->FindElementRect(Retail::PlayerIcon, Rect) &&
		Rect == FIntRect(Map.Min + FIntPoint(158, 73), Map.Min + FIntPoint(158, 73) + Retail::PlayerIconSize));
	const FIntPoint House = Map.Min + Retail::PlaceMarker(33.3, 42.2, Retail::HouseIconSize);
	FIntRect HouseRect;
	TestTrue(TEXT("The house marker at its cell"), Window->FindElementRect(Retail::HouseIcon, HouseRect) &&
		HouseRect == FIntRect(House, House + Retail::HouseIconSize));

	// The painted map draws from the DATs: many colours inside the map's box.
	Window->GetBrush();
	const AcCore::FUiCanvas& Canvas = static_cast<FAcRetailWindow*>(Window.Get())->GetCanvas();
	TSet<uint32> Colours;
	for (int32 Y = Map.Min.Y; Y < Map.Max.Y && Y < static_cast<int32>(Canvas.Height); Y += 3)
	{
		for (int32 X = Map.Min.X; X < Map.Max.X && X < static_cast<int32>(Canvas.Width); X += 3)
		{
			Colours.Add(Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + X]);
		}
	}
	TestTrue(FString::Printf(TEXT("The painted map draws (%d colours sampled)"), Colours.Num()), Colours.Num() > 64);

	// The map itself has no tooltip (its template properties carry no text).
	FAcRetailTooltip Tooltip;
	Window->MovePointer(Map.Min + FIntPoint(120, 200));
	TestTrue(TEXT("The bare map shows no tooltip"), !Window->FindPointerTooltip(Tooltip) || Tooltip.Text.IsEmpty());

	// The town hot spots: invisible at rest; hovered, the thin green outline (the note's state 2) and the town's name.
	const uint32 Holtburg = FindMapNote(TEXT("Holtburg"));
	FIntRect Note;
	TestTrue(TEXT("Holtburg's hot spot stands over its glyph"), Window->FindElementRect(Holtburg, Note) &&
		Note == FIntRect(Map.Min + FIntPoint(164, 77), Map.Min + FIntPoint(173, 85)));
	TestFalse(TEXT("No outline shows at rest"), Window->FindElementRect(Retail::NoteOutline, Rect));
	const auto PixelAt = [&Window](const FIntPoint& Pixel)
	{
		Window->GetBrush();
		const AcCore::FUiCanvas& Pixels = static_cast<FAcRetailWindow*>(Window.Get())->GetCanvas();
		return Pixels.Pixels[static_cast<size_t>(Pixel.Y) * Pixels.Width + Pixel.X];
	};
	// Its top-right corner: the house marker covers its top-left one here.
	const FIntPoint Corner(Note.Max.X - 1, Note.Min.Y);
	const uint32 Rest = PixelAt(Corner);
	// Beside the house marker, which overlaps Holtburg's west edge here.
	Window->MovePointer(Map.Min + FIntPoint(171, 80));
	TestTrue(TEXT("Hovering Holtburg shows its name"), Window->FindPointerTooltip(Tooltip) &&
		Tooltip.Text == TEXT("Holtburg") && Tooltip.OwnerElementId == Holtburg && Tooltip.OwnerBox == Note);
	TestTrue(TEXT("and its outline at its box"), Window->FindElementRect(Retail::NoteOutline, Rect) && Rect == Note);
	TestNotEqual(TEXT("drawn over the map"), PixelAt(Corner), Rest);
	Window->MovePointer(Note.Min + FIntPoint(8, 3));
	TestTrue(TEXT("still under the pointer as it moves on it"), Window->FindPointerTooltip(Tooltip) &&
		Tooltip.OwnerElementId == Holtburg);
	Window->PressPointer(0.0);
	TestEqual(TEXT("A press on it clicks it (the domain does nothing with it)"), Window->ReleasePointer(), Holtburg);

	// The house marker, nested in the Map button, takes the pointer and shows the layout's "Your House" when hovered,
	// and stays shown (its layout hides it; its hover state must not).
	Window->MovePointer(HouseRect.Min + FIntPoint(1, 4));
	TestTrue(TEXT("Hovering the house marker shows \"Your House\""), Window->FindPointerTooltip(Tooltip) &&
		Tooltip.Text == TEXT("Your House") && Tooltip.OwnerElementId == Retail::HouseIcon);
	TestTrue(TEXT("and it stays shown, its outline with it"), Window->FindElementRect(Retail::HouseIcon, Rect) &&
		Rect == HouseRect && Window->FindElementRect(Retail::NoteOutline, Rect) && Rect == HouseRect);
	Window->PressPointer(0.0);
	TestEqual(TEXT("A press on it reaches it, not the Map"), Window->ReleasePointer(), Retail::HouseIcon);
	Window->MovePointer(Map.Min + FIntPoint(120, 200));

	// The panels window grown taller: the map moves down with its centred field, the markers stay on it (a root resize
	// re-anchors from the layout's boxes and must keep a moved element where it was moved, and a sized one its size).
	Window->ResizeElement(Retail::DateTimeLabel, FIntPoint(100, 20));
	Window->ResizeRoot(FIntPoint(300, 500));
	TestTrue(TEXT("A code-sized element keeps its size through a root resize"),
		Window->FindElementRect(Retail::DateTimeLabel, Rect) && Rect.Size() == FIntPoint(100, 20));
	FIntRect Grown;
	TestTrue(TEXT("A taller window moves the map down"), Window->FindElementRect(Retail::Map, Grown) &&
		Grown.Min.Y > Map.Min.Y && Grown.Size() == Map.Size());
	TestTrue(TEXT("and the player's marker stays at Holtburg on it"), Window->FindElementRect(Retail::PlayerIcon, Rect) &&
		Rect.Min == Grown.Min + FIntPoint(158, 73));
	// The hot spots are created again by the rebuild and stay on the map through the root resize.
	TestTrue(TEXT("Holtburg's hot spot moves with the map"), Window->FindElementRect(Holtburg, Rect) &&
		Rect == FIntRect(Grown.Min + FIntPoint(164, 77), Grown.Min + FIntPoint(173, 85)));
	Window->MovePointer(Grown.Min + FIntPoint(171, 80));
	TestTrue(TEXT("and still shows its name"), Window->FindPointerTooltip(Tooltip) && Tooltip.Text == TEXT("Holtburg"));
	Window->MovePointer(Grown.Min + FIntPoint(120, 200));

	// In an EnvCell the player's marker hides.
	Domain->Refresh(MakeMapPlayer(false, 0.0, 0.0), Housing, {});
	TestFalse(TEXT("In an EnvCell the player's marker is not shown"), Window->FindElementRect(Retail::PlayerIcon, Rect));

	// The close button is a button: a press and release over it clicks it.
	Window->MovePointer(Close.Min + Close.Size() / 2);
	Window->PressPointer(0.0);
	TestEqual(TEXT("The close button clicks"), Window->ReleasePointer(), Retail::CloseButton);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailHouseReportTest, "Mattekar.UI.OriginalView.RetailHouseReport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailHouseReportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int64 Now = 1700086400;
	UAcHousingModel* Housing = NewObject<UAcHousingModel>();
	TestTrue(TEXT("No ownership claim until the backend responds"),
		AcRetailHouse::BuildReport(Housing, {}, Now).IsEmpty());
	const auto ReportText = [Housing](TOptional<int32> LastPurchase)
	{
		FString Text;
		for (const FAcRetailListRow& Row : AcRetailHouse::BuildReport(Housing, LastPurchase, Now))
		{
			Text += Row.Fields[0].Text.GetValue() + TEXT("\n");
		}
		return Text;
	};
	FAcUiModelTestAccess::SetHousing(*Housing, false, 0, 0, 0, {}, {});
	TestTrue(TEXT("The confirmed unowned state shows purchase eligibility"),
		ReportText(0) == TEXT("You do not currently own a house.\nYou may buy another house immediately.\n"));
	FAcHousingPaymentValue Rent;
	Rent.Required = 10000;
	Rent.Paid = 500;
	Rent.SingularName = TEXT("Pyreal");
	Rent.PluralName = TEXT("Pyreals");
	FAcUiModelTestAccess::SetHousing(*Housing, true, 1, 0xA9B40019u, 0, {Rent}, {Rent});
	const FString Landscape = ReportText(1700000000);
	TestTrue(TEXT("Owned landscape house shows its coordinates and remaining rent"),
		Landscape.Contains(TEXT("Location: 42.2N, 33.3E")) && Landscape.Contains(TEXT("500/")) &&
		Landscape.Contains(TEXT("The purchase price for this dwelling is:\n")) &&
		Landscape.Contains(TEXT("This maintenance period ends: ")) && Landscape.Contains(TEXT("Maintenance is next due: ")) &&
		Landscape.Contains(TEXT("Warning!  You have not paid your maintenance costs for the last 30 day maintenance period.  Please pay these costs by this deadline or you will lose your house, and all your items within it.")));
	TestTrue(TEXT("An active landscape cooldown exempts apartments"),
		Landscape.Contains(TEXT("You may buy another landscape house at ")) &&
		Landscape.Contains(TEXT(". This restriction does not apply to apartments.")));
	TestTrue(TEXT("An owned house with an expired wait keeps stock's abandonment instruction"),
		ReportText(0).Contains(TEXT("You may buy another house immediately after you abandon this one.")));
	FAcUiModelTestAccess::SetHousing(*Housing, true, 4, 0xA9B40019u, 0, {}, {Rent});
	TestTrue(TEXT("Unpaid apartment warning uses its 90-day maintenance period"),
		ReportText(0).Contains(TEXT("for the last 90 day maintenance period.")));
	Rent.Paid = Rent.Required;
	FAcUiModelTestAccess::SetHousing(*Housing, true, 4, 0xA9B40019u, 0, {}, {Rent});
	const FString Apartment = ReportText(0);
	TestTrue(TEXT("Paid apartment omits coordinates and shows the no-prepayment rule"),
		!Apartment.Contains(TEXT("Location:")) && Apartment.Contains(TEXT("The maintenance has already been paid for this period. You may not prepay next period's maintenance.")));
	return true;
}

#endif
