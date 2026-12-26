#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterPreviewStage.h"
#include "AcPaperDollPortrait.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSection.h"
#include "ac_bridge_protocol.h"

#include "Components/SizeBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// Issues #1944 and #2914: the paper doll's figure of the player's own character, standing among the doll's places.
// The pure pieces (what the player wears this frame, a camera that sees all of it, retail's body regions and who
// answers for them) and the laid-out doll run here; the capture, the pick and the lighting, with a real rig and the
// renderer, are checked live (the PR's live checks).

namespace AcInventoryPortraitTests
{
	constexpr uint32 Player = 0x50000001u;
	constexpr uint32 Stranger = 0x50000002u;

	void AddPalette(AcBridgeFrame& Frame, uint32 BaseDid, uint32 Color)
	{
		AcPalette& Palette = Frame.palettes[Frame.header.palette_count++];
		Palette.base_did = BaseDid;
		Palette.num_colors = 4u;
		for (uint32 Index = 0; Index < 4u; ++Index)
		{
			Palette.colors[Index] = Color + Index;
		}
	}

	/**
	 * A crowded frame: the stranger's entries first and between the player's, the stranger's palette at
	 * index 0, the player's at 1 and 2 (the player's shifts name 2 then 1, and 1 twice).
	 */
	TUniquePtr<AcBridgeFrame> MakeFrame()
	{
		TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
		FMemory::Memzero(Frame.Get(), sizeof(AcBridgeFrame));
		AddPalette(*Frame, 0x04000010u, 0xFF100000u);
		AddPalette(*Frame, 0x04000020u, 0xFF200000u);
		AddPalette(*Frame, 0x04000030u, 0xFF300000u);
		const AcPartSwap Swaps[] = {{Stranger, 1u, 0x01000011u, 0u, 0u, 0u}, {Player, 9u, 0x01000099u, 0x80000202u, 0u, 0u},
			{Stranger, 2u, 0x01000012u, 0u, 0u, 0u}, {Player, 10u, 0x0100009Au, 0u, 0u, 0u}};
		for (const AcPartSwap& Swap : Swaps)
		{
			Frame->part_swaps[Frame->header.part_swap_count++] = Swap;
		}
		const AcTextureOverride Overrides[] = {{Stranger, 0x05000001u, 0x05000002u}, {Player, 0x05000003u, 0x05000004u}};
		for (const AcTextureOverride& Override : Overrides)
		{
			Frame->overrides[Frame->header.override_count++] = Override;
		}
		const AcPalShift Shifts[] = {{Stranger, 1u, 0u}, {Player, 9u, 2u}, {Player, 10u, 1u}, {Player, 11u, 1u}};
		for (const AcPalShift& Shift : Shifts)
		{
			Frame->pal_shifts[Frame->header.pal_shift_count++] = Shift;
		}
		return Frame;
	}

	FAcUiInventoryItem WornAt(int64 Iid, int64 Location)
	{
		FAcUiInventoryItem Item;
		Item.Iid = Iid;
		Item.bWielded = true;
		Item.ValidWieldLocations = Location;
		Item.CurrentWieldLocation = Location;
		return Item;
	}
}

// Only the player's entries, with their palettes copied and renumbered from 0; a re-dye of someone else
// leaves the signature, the player's own re-dye or a new part changes it; a shift naming a palette the
// frame does not carry leaves the collection incomplete (the portrait holds its last dress).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPortraitCompositionTest,
	"Mattekar.Inventory.Portrait.Composition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPortraitCompositionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPortraitTests;
	TUniquePtr<AcBridgeFrame> Frame = MakeFrame();
	AcPaperDollPortrait::FComposition Composition;
	if (!TestTrue(TEXT("the player's dress collects"), AcPaperDollPortrait::CollectObjectComposition(*Frame, Player, Composition)))
	{
		return false;
	}
	TestEqual(TEXT("the player's two part swaps"), Composition.PartSwaps.Num(), 2);
	TestTrue(TEXT("in the frame's order"), Composition.PartSwaps.Num() == 2 && Composition.PartSwaps[0].part_index == 9u &&
		Composition.PartSwaps[1].gfx_did == 0x0100009Au);
	TestTrue(TEXT("the player's one texture override"), Composition.TextureOverrides.Num() == 1 &&
		Composition.TextureOverrides[0].new_tex == 0x05000004u);
	TestEqual(TEXT("the player's three shifts"), Composition.PaletteShifts.Num(), 3);
	TestEqual(TEXT("two palettes, each once"), Composition.Palettes.Num(), 2);
	if (Composition.PaletteShifts.Num() == 3 && Composition.Palettes.Num() == 2)
	{
		TestTrue(TEXT("the first shift's palette is local 0 (the frame's 2)"), Composition.PaletteShifts[0].palette_index == 0u &&
			Composition.Palettes[0].base_did == 0x04000030u);
		TestTrue(TEXT("the others share local 1 (the frame's 1)"), Composition.PaletteShifts[1].palette_index == 1u &&
			Composition.PaletteShifts[2].palette_index == 1u && Composition.Palettes[1].base_did == 0x04000020u &&
			Composition.Palettes[1].colors[3] == 0xFF200003u);
	}
	const uint32 Signature = Composition.Signature;

	Frame->palettes[0].colors[0] = 0xFF999999u;
	Frame->part_swaps[0].gfx_did = 0x01000077u;
	AcPaperDollPortrait::CollectObjectComposition(*Frame, Player, Composition);
	TestEqual(TEXT("the stranger's re-dye and new part leave the signature"), Composition.Signature, Signature);

	Frame->palettes[1].colors[2] = 0xFF999999u;
	AcPaperDollPortrait::CollectObjectComposition(*Frame, Player, Composition);
	TestNotEqual(TEXT("the player's re-dye changes it"), Composition.Signature, Signature);
	Frame->palettes[1].colors[2] = 0xFF200002u;
	Frame->part_swaps[3].gfx_did = 0x0100009Bu;
	AcPaperDollPortrait::CollectObjectComposition(*Frame, Player, Composition);
	TestNotEqual(TEXT("and so does a new piece of armour"), Composition.Signature, Signature);

	Frame->pal_shifts[2].palette_index = 3u;
	TestFalse(TEXT("a shift past the frame's palettes is incomplete"),
		AcPaperDollPortrait::CollectObjectComposition(*Frame, Player, Composition));
	TestTrue(TEXT("and hands back nothing"), Composition.PartSwaps.IsEmpty() && Composition.Palettes.IsEmpty());
	TestTrue(TEXT("someone with no entries collects an empty dress"),
		AcPaperDollPortrait::CollectObjectComposition(*Frame, 0x50000099u, Composition) && Composition.PartSwaps.IsEmpty());
	return true;
}

// The camera fits the whole figure: a 100, 180 or 250 cm tall body (and a wide one), round seen from above, lies
// inside the doll's figure column (100 x 178), with room to spare, and not far outside it either.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPortraitFramingTest,
	"Mattekar.Inventory.Portrait.Framing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPortraitFramingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const float Aspect = 100.0f / 178.0f;
	const float Fov = AC_PREWORLD_PREVIEW_FOV_DEGREES;
	const double TanHorizontal = FMath::Tan(FMath::DegreesToRadians(0.5 * Fov));
	const double TanVertical = TanHorizontal / Aspect;
	for (const FVector Extent : {FVector(25.0, 25.0, 50.0), FVector(40.0, 40.0, 90.0), FVector(50.0, 50.0, 125.0),
			 FVector(120.0, 120.0, 90.0)})
	{
		const FVector Centre(3.0, 2000.0, -99900.0);
		const FBox Body(Centre - Extent, Centre + Extent);
		const AcCharacterPreview::FView View = AcCharacterPreview::FitView(MakeArrayView(&Body, 1), Aspect, Fov);
		const FVector Camera = View.LookAt + FVector(View.Distance, 0.0, 0.0);
		double Widest = 0.0;
		for (int32 Step = 0; Step < 32; ++Step)
		{
			const double Angle = UE_DOUBLE_TWO_PI * Step / 32.0;
			const FVector Point = Centre + FVector(Extent.X * FMath::Cos(Angle), Extent.Y * FMath::Sin(Angle),
				(Step & 1) ? Extent.Z : -Extent.Z);
			const double Depth = Camera.X - Point.X;
			const double Across = FMath::Abs(Point.Y - Camera.Y) / (Depth * TanHorizontal);
			const double Up = FMath::Abs(Point.Z - Camera.Z) / (Depth * TanVertical);
			TestTrue(FString::Printf(TEXT("%.0f cm tall: point %d is in front of the camera and inside the frame"),
				2.0 * Extent.Z, Step), Depth > 0.0 && Across <= 0.95 && Up <= 0.95);
			Widest = FMath::Max(Widest, FMath::Max(Across, Up));
		}
		TestTrue(FString::Printf(TEXT("%.0f cm tall: the figure fills the frame (%.2f)"), 2.0 * Extent.Z, Widest), Widest >= 0.85);
	}
	return true;
}

// The doll's figure is framed by its parts as they stand, not by one box round them all: a 185 cm body with a hand
// and a foot held forward fills the column's height (the joint box's front corners at head height framed it far
// smaller than retail's), and no corner of any part leaves the frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPortraitPartsFramingTest,
	"Mattekar.Inventory.Portrait.PartsFraming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPortraitPartsFramingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const float Aspect = 100.0f / 178.0f;
	const float Fov = AC_PREWORLD_PREVIEW_FOV_DEGREES;
	const double TanHorizontal = FMath::Tan(FMath::DegreesToRadians(0.5 * Fov));
	const double TanVertical = TanHorizontal / Aspect;
	const FVector Ground(0.0, 0.0, -100000.0);
	const TArray<FBox> Parts = {
		FBox(Ground + FVector(-15.0, -20.0, 10.0), Ground + FVector(15.0, 20.0, 185.0)),
		FBox(Ground + FVector(-5.0, -15.0, 0.0), Ground + FVector(30.0, -5.0, 10.0)),
		FBox(Ground + FVector(0.0, 22.0, 90.0), Ground + FVector(40.0, 32.0, 100.0)),
	};
	const AcCharacterPreview::FView View = AcCharacterPreview::FitView(Parts, Aspect, Fov);
	const FVector Camera = View.LookAt + FVector(View.Distance, 0.0, 0.0);
	double Widest = 0.0;
	for (const FBox& Part : Parts)
	{
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Point((Corner & 1) ? Part.Max.X : Part.Min.X, (Corner & 2) ? Part.Max.Y : Part.Min.Y,
				(Corner & 4) ? Part.Max.Z : Part.Min.Z);
			const double Depth = Camera.X - Point.X;
			const double Across = FMath::Abs(Point.Y - Camera.Y) / (Depth * TanHorizontal);
			const double Up = FMath::Abs(Point.Z - Camera.Z) / (Depth * TanVertical);
			TestTrue(TEXT("every corner of every part is in front of the camera and inside the frame"),
				Depth > 0.0 && Across <= 0.95 && Up <= 0.95);
			Widest = FMath::Max(Widest, FMath::Max(Across, Up));
		}
	}
	TestTrue(FString::Printf(TEXT("the figure fills the frame (%.2f)"), Widest), Widest >= 0.9);
	// The head (the body's top, at its own depth) reaches far up the frame: retail's figure fills its column.
	const double HeadDepth = Camera.X - 15.0;
	const double HeadUp = (Ground.Z + 185.0 - Camera.Z) / (HeadDepth * TanVertical);
	TestTrue(FString::Printf(TEXT("the head stands high in the frame (%.2f)"), HeadUp), HeadUp >= 0.85);

	// A robe's wide skirt is round: its wearer stands about as tall as in other clothes, not as small as the empty
	// front corners of the skirt's box would have it.
	const TArray<FBox> Robed = {Parts[0], FBox(Ground + FVector(-40.0, -62.0, 0.0), Ground + FVector(40.0, 62.0, 90.0))};
	const AcCharacterPreview::FView RobedView = AcCharacterPreview::FitView(Robed, Aspect, Fov);
	const FVector RobedCamera = RobedView.LookAt + FVector(RobedView.Distance, 0.0, 0.0);
	const double RobedHeadUp = (Ground.Z + 185.0 - RobedCamera.Z) / ((RobedCamera.X - 15.0) * TanVertical);
	TestTrue(FString::Printf(TEXT("a robe's wearer stands about as high (%.2f)"), RobedHeadUp), RobedHeadUp >= 0.78);
	return true;
}

// Retail's body regions (gmPaperDollUI): each figure part is in one region (a region's parts light together); the
// worn item that answers for a region is the one the figure shows there when the bridge could tell, else armour
// over clothing, else nothing (the player answers); and an item's regions are those it answers for, so a shirt
// under a coat lights only where the coat leaves it showing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPortraitRegionsTest,
	"Mattekar.Inventory.Portrait.Regions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPortraitRegionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPortraitTests;
	using namespace AcPaperDollPortrait;
	TestEqual(TEXT("the head is part 16"), RegionOfPart(16), HeadRegion);
	TestEqual(TEXT("the left foot's toe is the feet"), RegionOfPart(8), FeetRegion);
	TestEqual(TEXT("a part retail never lights is in none"), RegionOfPart(17), 0u);
	TArray<int32> Parts;
	AppendRegionParts(UpperArmsRegion | HandsRegion, Parts);
	Parts.Sort();
	TestTrue(TEXT("the upper arms and the hands are parts 10, 12, 13 and 15"), Parts == TArray<int32>({10, 12, 13, 15}));
	Parts.Reset();
	AppendRegionParts(AllRegions, Parts);
	TestEqual(TEXT("every region together is all 17 parts"), Parts.Num(), 17);

	constexpr int64 CoatIid = 0x80000301;
	constexpr int64 ShirtIid = 0x80000302;
	constexpr int64 PantsIid = 0x80000303;
	constexpr int64 RobeIid = 0x80000304;
	// A coat (chest and both arms' armour) over a shirt (chest and both arms' clothing), and trousers.
	const TArray<FAcUiInventoryItem> Worn = {WornAt(ShirtIid, 0x0000001A), WornAt(CoatIid, 0x00001A00),
		WornAt(PantsIid, 0x000000C4)};
	const TMap<int32, int64> Unattributed;
	TestEqual(TEXT("the coat answers for the chest, over the shirt"), FindUpperWornItem(Worn, ChestRegion, Unattributed), CoatIid);
	TestEqual(TEXT("whichever came first"), FindUpperWornItem({Worn[1], Worn[0], Worn[2]}, ChestRegion, Unattributed), CoatIid);
	TestEqual(TEXT("the trousers for the upper legs"), FindUpperWornItem(Worn, UpperLegsRegion, Unattributed), PantsIid);
	TestEqual(TEXT("nothing for the head (the player answers)"), FindUpperWornItem(Worn, HeadRegion, Unattributed), int64(0));
	TestEqual(TEXT("the coat covers the chest and both arms' regions"), CoveredRegions(Worn, CoatIid, Unattributed),
		ChestRegion | UpperArmsRegion | LowerArmsRegion);
	TestEqual(TEXT("the shirt under it answers for none"), CoveredRegions(Worn, ShirtIid, Unattributed), 0u);
	const TArray<FAcUiInventoryItem> NoCoat = {Worn[0], Worn[2]};
	TestEqual(TEXT("without the coat the shirt answers for its own"), CoveredRegions(NoCoat, ShirtIid, Unattributed),
		ChestRegion | UpperArmsRegion | LowerArmsRegion);
	TestEqual(TEXT("nothing answers for no item"), CoveredRegions(Worn, 0, Unattributed), 0u);

	// What the figure shows wins: a robe (armour over the chest, the abdomen and the upper legs) worn with the coat,
	// the chest's part attributed to the robe.
	TArray<FAcUiInventoryItem> Robed = Worn;
	Robed.Add(WornAt(RobeIid, 0x00002600));
	TestEqual(TEXT("unattributed, the last armour worn answers for the chest"), FindUpperWornItem(Robed, ChestRegion,
		Unattributed), RobeIid);
	TMap<int32, int64> Shown;
	Shown.Add(9, CoatIid);
	TestEqual(TEXT("the chest's part showing the coat makes it the coat"), FindUpperWornItem(Robed, ChestRegion, Shown), CoatIid);
	Shown.Add(9, 0x80009999);
	TestEqual(TEXT("a part showing an item no longer worn is no answer"), FindUpperWornItem(Robed, ChestRegion, Shown), RobeIid);

	// Known layers rank as retail's placement priority does: the higher value is the outer piece, whatever the order.
	FAcUiInventoryItem LayeredCoat = WornAt(CoatIid, 0x00001A00);
	LayeredCoat.MetadataFlags = AC_INVENTORY_META_CLOTHING_PRIORITY;
	LayeredCoat.ClothingPriority = 0x00004000;
	FAcUiInventoryItem LayeredRobe = WornAt(RobeIid, 0x00002600);
	LayeredRobe.MetadataFlags = AC_INVENTORY_META_CLOTHING_PRIORITY;
	LayeredRobe.ClothingPriority = 0x00000400;
	TestEqual(TEXT("the coat's higher layer is over the robe's"), FindUpperWornItem({Worn[0], LayeredCoat, LayeredRobe},
		ChestRegion, Unattributed), CoatIid);
	TestEqual(TEXT("in either order"), FindUpperWornItem({LayeredRobe, LayeredCoat, Worn[0]}, ChestRegion, Unattributed),
		CoatIid);

	FComposition Composition;
	Composition.PartSwaps = {{1u, 9u, 0x01000001u, static_cast<uint32>(CoatIid), 0u, AC_PART_SOURCE_ITEM_VALID},
		{1u, 10u, 0x01000002u, static_cast<uint32>(ShirtIid), 0u, 0u}, {1u, 16u, 0x01000003u, 0u, 0u, AC_PART_SOURCE_ITEM_VALID}};
	const TMap<int32, int64> Sources = CollectPartSources(Composition);
	TestTrue(TEXT("only a part the bridge attributed has a source"), Sources.Num() == 1 && Sources.FindRef(9) == CoatIid);
	return true;
}

// The figure stands in the doll's ground where retail's does, among the places, the nine armour places hidden; the
// Slots option shows them instead (the figure hidden, its stage parked). It is the figure for target mode's pick and
// for retail's drop on it: armour and clothing worn, a ring refused in retail's words, its verdict on it (tooling's
// preview_drop reads the same); a place over it, and the ground beside it, are not. A collapsed band hides it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollPortraitTest,
	"Mattekar.UI.Inventory.DollPortrait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollPortraitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	using namespace AcInventoryPortraitTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out figure checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 CoatIid = 0x80000302;
	constexpr int64 RingIid = 0x80000304;
	constexpr int64 WornIid = 0x80000305;
	FAcUiInventoryItem Coat = MakeItem(CoatIid, TEXT("Coat"), PlayerIid, 0);
	Coat.ValidWieldLocations = 0x00001A00;
	FAcUiInventoryItem Ring = MakeItem(RingIid, TEXT("Ring"), PlayerIid, 1);
	Ring.ValidWieldLocations = 0x000C0000;
	FAcUiInventoryItem Helm = MakeItem(WornIid, TEXT("Helm"), PlayerIid, 0);
	Helm.bWielded = true;
	Helm.ValidWieldLocations = 0x00000001;
	Helm.CurrentWieldLocation = 0x00000001;
	Publish(Window.Model(), {Coat, Ring, Helm});
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Window.Paint();
	const UWidget* Figure = Find<UWidget>(Inventory, TEXT("InventoryDollFigure"));
	const UWidget* Ground = Find<UWidget>(Inventory, TEXT("InventoryDollGround"));
	const UWidget* HeadPlace = Find<UWidget>(Inventory, TEXT("InventoryDollHead"));
	const UWidget* RingPlace = Find<UWidget>(Inventory, TEXT("InventoryDollLeftRing"));
	UAcUiCheckBox* SlotsOption = Find<UAcUiCheckBox>(Inventory, TEXT("InventoryDollSlots"));
	if (!TestTrue(TEXT("the figure, the ground, the places and the Slots option are built"), Figure != nullptr &&
		Ground != nullptr && HeadPlace != nullptr && RingPlace != nullptr && SlotsOption != nullptr))
	{
		return false;
	}
	const FGeometry& FigureGeometry = Figure->GetCachedGeometry();
	const FSlateRect FigureRect = FigureGeometry.GetLayoutBoundingRect();
	const FSlateRect GroundRect = Ground->GetCachedGeometry().GetLayoutBoundingRect();
	TestTrue(TEXT("the figure shows by default (retail's portrait)"), Inventory.IsPortraitShown() &&
		!Inventory.AreDollSlotsShown() && !SlotsOption->IsChecked());
	TestTrue(TEXT("on the doll's ground, among the places"), FigureRect.Left >= GroundRect.Left - 0.5 &&
		FigureRect.Right <= GroundRect.Right + 0.5 && FigureRect.Top >= GroundRect.Top - 0.5 &&
		FigureRect.Bottom <= GroundRect.Bottom + 0.5);
	TestTrue(FString::Printf(TEXT("100 x 178 (%.1f x %.1f)"), FigureGeometry.GetLocalSize().X, FigureGeometry.GetLocalSize().Y),
		FMath::IsNearlyEqual(FigureGeometry.GetLocalSize().X, 100.0, 0.5) &&
		FMath::IsNearlyEqual(FigureGeometry.GetLocalSize().Y, 178.0, 0.5));
	TestFalse(TEXT("the head's place is hidden: the figure stands there"), HeadPlace->IsVisible());
	TestTrue(TEXT("the jewellery's are not"), RingPlace->IsVisible());
	TestTrue(TEXT("the stage follows the figure's size on screen"), Inventory.GetPortraitPresentedSize().Equals(
		FigureGeometry.GetLocalSize() * FigureGeometry.Scale, 0.5));
	const FVector2D Centre = FigureGeometry.LocalToAbsolute(FigureGeometry.GetLocalSize() * 0.5);
	TestTrue(TEXT("the figure's middle is the figure (target mode's pick)"), Inventory.IsOverDollFigure(Centre));
	const FGeometry& RingGeometry = RingPlace->GetCachedGeometry();
	TestFalse(TEXT("a place is not"), Inventory.IsOverDollFigure(RingGeometry.LocalToAbsolute(RingGeometry.GetLocalSize() * 0.5)));
	TestFalse(TEXT("nor the ground beside it"), Inventory.IsOverDollFigure(
		Ground->GetCachedGeometry().LocalToAbsolute(FVector2D(39.0, 10.0))));

	// The verdict on the figure, as a drag and as tooling shows it.
	TestEqual(TEXT("the coat would be worn"), Inventory.PreviewDropForTooling(CoatIid, TEXT("portrait"), false),
		FString(TEXT("accept")));
	TestEqual(TEXT("the ring would be refused"), Inventory.PreviewDropForTooling(RingIid, TEXT("portrait"), false),
		FString(TEXT("reject")));
	TestEqual(TEXT("the worn helm does nothing"), Inventory.PreviewDropForTooling(WornIid, TEXT("portrait"), false),
		FString(TEXT("none")));
	Inventory.ClearDropPreviewForTooling();

	// A drop on it: retail's drop on the figure.
	UAcInventoryDragOperation* CoatDrag = NewObject<UAcInventoryDragOperation>(&Inventory);
	CoatDrag->PrimaryIid = CoatIid;
	CoatDrag->SourceIids = {CoatIid};
	TestTrue(TEXT("the coat dropped on the figure"), FAcInventoryWidgetTestAccess::DropAt(Inventory, CoatDrag, Centre));
	if (TestEqual(TEXT("is one request"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("to wear it where it goes"), Window.Sent[0].Action == AC_INVENTORY_ACTION_EQUIP_AUTOMATIC &&
			Window.Sent[0].SourceIid == static_cast<uint32>(CoatIid));
		Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	UAcInventoryDragOperation* RingDrag = NewObject<UAcInventoryDragOperation>(&Inventory);
	RingDrag->PrimaryIid = RingIid;
	RingDrag->SourceIids = {RingIid};
	TestTrue(TEXT("the ring dropped on the figure"), FAcInventoryWidgetTestAccess::DropAt(Inventory, RingDrag, Centre));
	TestEqual(TEXT("is not sent"), Window.Sent.Num(), 1);
	TestEqual(TEXT("and the footer says so"), Window.Footer(), FString(TEXT("You can't put that item there.")));

	// Retail's Slots option: the armour places instead of the figure.
	SlotsOption->SetIsChecked(true);
	SlotsOption->OnPayloadCheckChanged().Broadcast(*SlotsOption, true, FAcUiPayload());
	Window.Paint();
	TestTrue(TEXT("the Slots shown"), Inventory.AreDollSlotsShown() && Window.Domain->AreDollSlotsShown());
	TestTrue(TEXT("show the head's place"), HeadPlace->IsVisible());
	TestFalse(TEXT("and hide the figure (its stage parks)"), Inventory.IsPortraitShown() || Figure->IsVisible());
	TestFalse(TEXT("where it stood is not the figure"), Inventory.IsOverDollFigure(
		Ground->GetCachedGeometry().LocalToAbsolute(FVector2D(60.0, 10.0))));
	TestTrue(TEXT("tooling's portrait target is gone"), Inventory.PreviewDropForTooling(CoatIid, TEXT("portrait"), false).IsEmpty());
	Inventory.ClearDropPreviewForTooling();
	SlotsOption->SetIsChecked(false);
	SlotsOption->OnPayloadCheckChanged().Broadcast(*SlotsOption, false, FAcUiPayload());
	Window.Paint();
	TestTrue(TEXT("unchecked, the figure is back"), Inventory.IsPortraitShown() && !HeadPlace->IsVisible());

	// At the window's minimum the doll is still whole.
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Inventory"));
	USizeBox* Frame = Find<USizeBox>(Inventory, TEXT("InventoryFrame"));
	if (TestTrue(TEXT("the registry sizes the Inventory"), Descriptor != nullptr && Frame != nullptr))
	{
		Frame->SetWidthOverride(static_cast<float>(Descriptor->MinSize.X));
		Frame->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
		Window.Paint();
		const FSlateRect Band = Find<UWidget>(Inventory, TEXT("InventoryEquipment"))->GetCachedGeometry().GetLayoutBoundingRect();
		const FSlateRect Small = Figure->GetCachedGeometry().GetLayoutBoundingRect();
		TestTrue(TEXT("the figure still inside the band"), Small.Right <= Band.Right + 0.5 && Small.Left >= Band.Left - 0.5);
		TestTrue(TEXT("and shown"), Inventory.IsPortraitShown());
	}

	// A collapsed band hides it.
	UAcUiSection* BandSection = Find<UAcUiSection>(Inventory, TEXT("InventoryEquipment"));
	if (TestNotNull(TEXT("the band"), BandSection))
	{
		BandSection->Toggle();
		Window.Paint();
		TestFalse(TEXT("a collapsed band hides the figure"), Inventory.IsPortraitShown());
		BandSection->Toggle();
	}
	return true;
}

#endif
