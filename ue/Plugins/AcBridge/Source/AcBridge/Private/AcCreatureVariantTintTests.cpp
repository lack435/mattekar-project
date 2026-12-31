#include "AcCreatureVariantTint.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "HAL/FileManager.h"
#include "ac_bridge_protocol.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureVariantTintTest,
	"AcBridge.CreaturePilot.VariantTint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreatureVariantTintTest::RunTest(const FString& Parameters)
{
	// Three texels of a light colour, one of a dark one, one clip-map key, one past the palette.
	FAcRuntimePaletteIndexMap Map;
	Map.Width = 6; Map.Height = 1;
	Map.Indices = {8,8,8,9,3,500};
	TArray<uint32> Colors;
	Colors.Init(0xFF000000u,10);
	Colors[8] = 0xFFFFFFFFu;   // white
	Colors[9] = 0xFF000000u;   // black
	Colors[3] = 0xFFFF0000u;   // red: only seen when not a clip map
	FAcPaletteTexels Texels;
	AcAccumulatePaletteTexels(Map,Colors,true,Texels);
	const FAcRuntimePaletteIndexMap Copy = Map;
	Map.Indices = {8,8,9000};
	TArray<uint32> Counts;
	AcCountPaletteIndices(Copy,true,Counts);
	TestTrue(TEXT("a copy keeps its counts when the original takes other indices"),
		Counts.Num() == 501 && Counts[3] == 0 && Counts[8] == 3 && Counts[9] == 1 && Counts[500] == 1);
	AcCountPaletteIndices(Map,false,Counts);
	TestTrue(TEXT("counts add up over surfaces; an index past the largest palette is its last entry"),
		Counts.Num() == AC_PALETTE_MAX_COLORS && Counts[8] == 5 && Counts[AC_PALETTE_MAX_COLORS - 1] == 1);
	Map = Copy;
	const TOptional<FLinearColor> Mean = AcPaletteTexelsMean(Texels,{});
	TestTrue(TEXT("clip-map key is transparent; overflow draws the last colour; texel-weighted linear mean"),
		Mean.IsSet() && Mean->Equals(FLinearColor(0.6f,0.6f,0.6f,1.0f),0.0001f));
	TestTrue(TEXT("a range reads only its own indices"),
		AcPaletteTexelsMean(Texels,{TRange<int32>(TRangeBound<int32>::Inclusive(8),TRangeBound<int32>::Exclusive(9))})
			->Equals(FLinearColor::White,0.0001f));
	TestFalse(TEXT("a range nothing paints measures nothing"),
		AcPaletteTexelsMean(Texels,{TRange<int32>(TRangeBound<int32>::Inclusive(100),TRangeBound<int32>::Exclusive(200))}).IsSet());
	FAcPaletteTexels Unclipped;
	AcAccumulatePaletteTexels(Map,Colors,false,Unclipped);
	TestTrue(TEXT("without a clip map the red texel counts"),Unclipped.Contains(3));

	// An owned part's palette entries, each once: the colour of a range no texel paints (the helm's steel).
	TArray<uint32> Owned;
	Owned.Init(0xFF000000u,4);
	Owned[2] = 0xFF00FF00u;   // green
	Owned[3] = 0xFFFFFFFFu;   // white
	FAcPaletteTexels Entries;
	AcAccumulatePaletteEntries(Owned,Entries);
	TestTrue(TEXT("one entry's range measures that entry"),
		AcPaletteTexelsMean(Entries,{TRange<int32>(TRangeBound<int32>::Inclusive(2),TRangeBound<int32>::Exclusive(3))})
			->Equals(FLinearColor(0.0f,1.0f,0.0f,1.0f),0.0001f));
	TestTrue(TEXT("a range averages its entries alike"),
		AcPaletteTexelsMean(Entries,{TRange<int32>(TRangeBound<int32>::Inclusive(2),TRangeBound<int32>::Exclusive(4))})
			->Equals(FLinearColor(0.5f,1.0f,0.5f,1.0f),0.0001f));

	// Slot 0 serves parts 1 and 2 (one surface); slot 1 belongs to part 3. A shift on part 2 must
	// reach the shared slot, though its owning part is 1, and of two shifts reaching it the later one
	// is drawn; slot 1, unshifted, reads its default palette.
	const TMap<int32,TArray<int32>> PartToSlots = {{1,{0}},{2,{0}},{3,{1}}};
	const TArray<int32> Shared = AcShiftedSlotPalettes(2,PartToSlots,TArray<TPair<int32,int32>>({{2,7},{9,4}}));
	TestEqual(TEXT("a shift reaches a slot its part shares"),Shared[0],7);
	TestEqual(TEXT("an unshifted slot keeps its default palette"),Shared[1],static_cast<int32>(INDEX_NONE));
	const TArray<int32> Overwritten = AcShiftedSlotPalettes(2,PartToSlots,TArray<TPair<int32,int32>>({{1,5},{2,7}}));
	TestEqual(TEXT("the last shift to reach a slot is the one drawn"),Overwritten[0],7);

	// A region tint takes the live hue at the authored brightness, scaled by the live brightness
	// over the reference template's.
	const FLinearColor Brown(0.4f,0.2f,0.1f);
	TestTrue(TEXT("the reference hue on matching authored art is untinted"),
		AcCreatureRegionTint(Brown*0.25f,Brown*0.25f,Brown).Equals(FLinearColor::White,0.001f));
	const FLinearColor Red = AcCreatureRegionTint(FLinearColor(0.2f,0.02f,0.01f),Brown*0.25f,Brown);
	TestTrue(TEXT("a red variant reddens brown horns"),Red.R > Red.G * 2.0f);
	auto Luma = [](const FLinearColor& Color) { return 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B; };
	const FLinearColor Grey(0.3f,0.3f,0.3f);
	TestEqual(TEXT("a far brighter variant is bounded at twice the authored brightness"),
		Luma(AcCreatureRegionTint(FLinearColor(0.9f,0.9f,0.9f),FLinearColor(0.01f,0.01f,0.01f),Grey) * Grey),Luma(Grey) * 2.0f,0.001f);
	TestTrue(TEXT("a black variant darkens"),Luma(AcCreatureRegionTint(FLinearColor(0.004f,0.004f,0.004f),Grey,Grey)) < 0.1f);

	// With a curve a strong dye keeps its hue (the plain rule clips blue first), and a dark one lifts.
	const FLinearColor Dye(0.004f,0.22f,0.53f);
	const FLinearColor Middle(0.3f,0.3f,0.3f);
	const FLinearColor Curved = AcCreatureRegionTint(Dye,Middle,Grey,0.7f);
	TestEqual(TEXT("a curved dye keeps its hue"),Curved.G / Curved.B,Dye.G / Dye.B,0.001f);
	TestTrue(TEXT("a curved bright dye is held back"),Curved.B < Dye.B / Middle.B && Curved.B > 1.0f);
	TestEqual(TEXT("the reference is where a curve changes nothing"),AcCreatureRegionTint(Middle,Middle,Grey,0.7f).R,1.0f,0.001f);
	TestTrue(TEXT("a curved dark dye lifts"),AcCreatureRegionTint(Dye * 0.1f,Middle,Grey,0.7f).B > Dye.B * 0.1f / Middle.B);

	FAcCreaturePilotPalette Palette;
	Palette.Regions[1].Reach = 1.0f;
	Palette.Regions[1].Reference = FLinearColor(0.25f,0.125f,0.0625f);
	Palette.Regions[1].Authored = FLinearColor(0.5f,0.5f,0.5f);
	Palette.Regions[1].Ranges.Emplace(TRangeBound<int32>::Inclusive(1696),TRangeBound<int32>::Exclusive(2048));
	FAcCreaturePilotPalette Read;
	FString Error;
	const FString Valid = AcWriteCreaturePilotPalette(Palette);
	TestTrue(TEXT("written palette reads back"),AcReadCreaturePilotPalette(Valid,Read,Error));
	TestTrue(TEXT("reference round trip"),Read.Regions[1].Reference.Equals(Palette.Regions[1].Reference,0.00001f));
	TestTrue(TEXT("ranges round trip"),Read.Regions[1].Ranges == Palette.Regions[1].Ranges);
	TestTrue(TEXT("an unreached region needs only its reach"),Read.Regions[0].Reach == 0 && Read.Regions[0].Ranges.IsEmpty());
	TestTrue(TEXT("palette-2 has no marks"),Read.Version == 2 && Read.Marks.IsEmpty());
	TestEqual(TEXT("a region has no curve unless it names one"),Read.Regions[1].Curve,0.0f);
	FAcCreaturePilotPalette Bent = Palette;
	Bent.Regions[1].Curve = 0.75f;
	const FString ValidCurve = AcWriteCreaturePilotPalette(Bent);
	TestTrue(TEXT("a curve round trips"),AcReadCreaturePilotPalette(ValidCurve,Read,Error) && Read.Regions[1].Curve == 0.75f);
	TestFalse(TEXT("a curve is over 0, to 1"),AcReadCreaturePilotPalette(ValidCurve.Replace(TEXT("0.75"),TEXT("1.5")),Read,Error));
	FAcCreaturePilotPalette Marked = Palette;
	Marked.Version = 3;
	Marked.Marks.Emplace(TRangeBound<int32>::Inclusive(416),TRangeBound<int32>::Exclusive(640));
	const FString ValidMarks = AcWriteCreaturePilotPalette(Marked);
	TestTrue(TEXT("palette-3 reads back"),AcReadCreaturePilotPalette(ValidMarks,Read,Error));
	TestTrue(TEXT("marks round trip"),Read.Version == 3 && Read.Marks == Marked.Marks);
	Marked.Marks.Reset();
	TestTrue(TEXT("palette-3 may mark nothing"),AcReadCreaturePilotPalette(AcWriteCreaturePilotPalette(Marked),Read,Error) &&
		Read.Version == 3 && Read.Marks.IsEmpty());
	TestFalse(TEXT("palette-2 carries no marks"),AcReadCreaturePilotPalette(ValidMarks.Replace(TEXT("palette-3"),TEXT("palette-2")),Read,Error));
	TestFalse(TEXT("palette-3 needs its marks"),AcReadCreaturePilotPalette(Valid.Replace(TEXT("palette-2"),TEXT("palette-3")),Read,Error));
	TestFalse(TEXT("a mark stays inside the palette"),AcReadCreaturePilotPalette(ValidMarks.Replace(TEXT("416"),TEXT("2000")),Read,Error));
	FAcCreaturePilotPalette Shifted = Marked;
	Shifted.Version = 4;
	Shifted.MarkShifts.Add(14,2.5f);
	const FString ValidShifts = AcWriteCreaturePilotPalette(Shifted);
	TestTrue(TEXT("palette-4 mark shifts round trip"),AcReadCreaturePilotPalette(ValidShifts,Read,Error) && Read.Version == 4 &&
		Read.MarkShifts.Num() == 1 && Read.MarkShifts.FindRef(14) == 2.5f);
	TestFalse(TEXT("palette-3 carries no mark shifts"),AcReadCreaturePilotPalette(ValidShifts.Replace(TEXT("palette-4"),TEXT("palette-3")),Read,Error));
	TestFalse(TEXT("a shift names a Local part"),AcReadCreaturePilotPalette(ValidShifts.Replace(TEXT("\"14\""),TEXT("\"head\"")),Read,Error));
	TestFalse(TEXT("a shift stays within 50 cm"),AcReadCreaturePilotPalette(ValidShifts.Replace(TEXT("2.5"),TEXT("51")),Read,Error));
	FAcCreaturePilotPalette Eyed = Palette;
	Eyed.Version = 5;
	Eyed.Eyes = {1.0f,FLinearColor(0.5f,0.25f,0.125f),FLinearColor(0.5f,0.5f,0.5f),{TRange<int32>(0,128)}};
	const FString ValidEyes = AcWriteCreaturePilotPalette(Eyed);
	TestTrue(TEXT("palette-5 eyes round trip"),AcReadCreaturePilotPalette(ValidEyes,Read,Error) && Read.Version == 5 &&
		Read.Eyes.Reach == 1.0f && Read.Eyes.Ranges == Eyed.Eyes.Ranges && Read.Eyes.Reference.Equals(Eyed.Eyes.Reference,0.00001f));
	TestTrue(TEXT("a palette without eyes leaves white mask texels to its regions"),AcCreatureEyeTint(Palette,FLinearColor::Red).A == 0.0f);
	TestTrue(TEXT("eyes without a live colour stay as painted, clear of the regions' tints"),AcCreatureEyeTint(Eyed,{}).Equals(FLinearColor::White));
	const FLinearColor LiveEye(0.5f,0.05f,0.02f);
	const FLinearColor FullEye = AcCreatureEyeTint(Eyed,LiveEye);
	TestTrue(TEXT("eyes take the live colour"),FullEye.Equals(AcCreatureRegionTint(LiveEye,Eyed.Eyes.Reference,Eyed.Eyes.Authored)));
	Eyed.Eyes.Reach = 0.5f;
	TestTrue(TEXT("a half reach takes half of it"),AcCreatureEyeTint(Eyed,LiveEye).Equals(FMath::Lerp(FLinearColor::White,FullEye,0.5f),0.0001f));
	TestFalse(TEXT("palette-4 carries no eyes"),AcReadCreaturePilotPalette(ValidEyes.Replace(TEXT("palette-5"),TEXT("palette-4")),Read,Error));
	TestFalse(TEXT("palette-5 needs its eyes"),AcReadCreaturePilotPalette(ValidShifts.Replace(TEXT("palette-4"),TEXT("palette-5")),Read,Error));
	for (const FString& Invalid : {
		Valid.Replace(TEXT("palette-2"),TEXT("palette-1")),
		Valid.Replace(TEXT("\"leather\""),TEXT("\"bone\"")),
		Valid.Replace(TEXT("0.25"),TEXT("0")),
		Valid.Replace(TEXT("1696"),TEXT("2047")),
		Valid.Replace(TEXT("{"),TEXT("{\"extra\":1,"))})
	{
		TestFalse(TEXT("invalid palette rejected"),AcReadCreaturePilotPalette(Invalid,Read,Error));
	}

	// The loader needs the region mask and the PBR trio beside a palette, as promotion does.
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Automation"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory,false,true); };
	TOptional<FAcCreaturePilotPalette> Loaded;
	TestTrue(TEXT("no palette is valid and leaves the tint unset"),AcLoadCreaturePilotPalette(Directory,Loaded,Error) && !Loaded.IsSet());
	FFileHelper::SaveStringToFile(Valid,*FPaths::Combine(Directory,TEXT("palette.json")));
	TestFalse(TEXT("a palette without its region mask is refused"),AcLoadCreaturePilotPalette(Directory,Loaded,Error));
	for (const TCHAR* Companion : {TEXT("regions-skin-cloth-metal.png"),TEXT("normal.png"),TEXT("roughness.png"),TEXT("metallic.png")})
	{ FFileHelper::SaveStringToFile(TEXT("png"),*FPaths::Combine(Directory,Companion)); }
	TestTrue(TEXT("a palette with its companions loads"),AcLoadCreaturePilotPalette(Directory,Loaded,Error) && Loaded.IsSet());
	return true;
}
#endif
