#if WITH_DEV_AUTOMATION_TESTS
#include "AcSceneryAmbientAudit.h"

#include "AcDungeonAmbientChannels.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryAmbientAuditClassifyTest,
	"Mattekar.Lighting.SceneryAmbientAudit.Classify",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryAmbientAuditClassifyTest::RunTest(const FString&)
{
	using namespace AcSceneryAmbientAudit;
	constexpr uint32 Native = AcDungeonAmbientChannels::Native;
	constexpr uint32 Prop = AcDungeonAmbientChannels::PropExact;
	constexpr uint32 Architecture = AcDungeonAmbientChannels::Native | AcDungeonAmbientChannels::ArchitectureMask;
	const FString Tree = TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-round-broadleaf-tree/")
		TEXT("StaticMeshes/temperate-round-broadleaf-tree.temperate-round-broadleaf-tree");
	const FString Bare = TEXT("/Game/Mattekar/Rendition/WorldArt/WinterTrees/SM_Bare_x.SM_Bare_x");
	const FString Retail = TEXT("/Engine/Transient.StaticMesh_0x02000246");
	const FSlot Authored{TEXT("/Engine/Transient.MID_1"), TEXT("/Game/Mattekar/Rendition/WorldArt/M_Bark.M_Bark")};
	const FSlot RetailSlot{TEXT("/Engine/Transient.MID_2"), TEXT("/Engine/Transient.M_Dat_0x08000100")};
	const auto Flags = [](const FEntry& Entry) { return FString::Join(Classify(Entry), TEXT(",")); };
	const auto Make = [](EKind Kind, const FString& Mesh, uint32 Mask)
	{
		FEntry Entry;
		Entry.Kind = Kind;
		Entry.Mesh = Mesh;
		Entry.ChannelMask = Mask;
		return Entry;
	};

	TestEqual(TEXT("Remastered scenery on the prop receiver fits"), Classify(Make(EKind::Scenery, Tree, Prop)).Num(), 0);
	TestTrue(TEXT("Remastered scenery on the native receiver is flagged"),
		Classify(Make(EKind::Scenery, Tree, Native)).Contains(TEXT("remastered_not_prop")));
	TestEqual(TEXT("Remastered ground cover on the prop receiver fits (#8872)"),
		Classify(Make(EKind::GroundCover, Tree, Prop)).Num(), 0);
	TestEqual(TEXT("Remastered ground cover off the prop receiver is flagged as scenery is"),
		Flags(Make(EKind::GroundCover, Tree, Native)), FString(TEXT("remastered_not_prop")));
	TestTrue(TEXT("Scenery never takes the architecture share"),
		Classify(Make(EKind::Scenery, Tree, Architecture)).Contains(TEXT("remastered_not_prop")));
	TestEqual(TEXT("A Remastered static may be a structure"), Classify(Make(EKind::Static, Tree, Architecture)).Num(), 0);
	FEntry Piece = Make(EKind::Piece, TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/SM_Boulder.SM_Boulder"), Architecture);
	Piece.DungeonPlacement = EDungeonPlacement::Static;
	Piece.SourceModel = 0x020005C9;
	TestEqual(TEXT("A dungeon boulder on architecture is flagged"), Flags(Piece), FString(TEXT("remastered_not_prop")));
	FEntry PlacedStatic = Piece;
	PlacedStatic.Kind = EKind::Static;
	TestEqual(TEXT("A directly drawn dungeon boulder on architecture is flagged"),
		Flags(PlacedStatic), FString(TEXT("remastered_not_prop")));
	Piece.ChannelMask = Prop;
	TestTrue(TEXT("The drawn boulder takes prop ambient"), Classify(Piece).IsEmpty());
	Piece.ChannelMask = Architecture;
	Piece.DungeonPlacement = EDungeonPlacement::Architecture;
	TestTrue(TEXT("A shell lining or explicit frame takes architecture"), Classify(Piece).IsEmpty());
	FEntry Stairs = Make(EKind::Static, Retail, Native);
	Stairs.DungeonPlacement = EDungeonPlacement::Static;
	Stairs.SourceModel = 0x020003C4;
	Stairs.Slots.Add(Authored);
	TestTrue(TEXT("Stone stairs with a new finish keep native room light"), Classify(Stairs).IsEmpty());
	Stairs.ChannelMask = Prop;
	TestFalse(TEXT("Stone stairs on the prop channel are flagged"), Classify(Stairs).IsEmpty());
	Stairs.Kind = EKind::Piece;
	Stairs.Mesh = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/FittedStairs/SM_End.SM_End");
	TestFalse(TEXT("The upper extension cannot use prop light"), Classify(Stairs).IsEmpty());
	Stairs.ChannelMask = Native;
	TestTrue(TEXT("The upper extension shares the room's native light"), Classify(Stairs).IsEmpty());
	Piece.DungeonPlacement = EDungeonPlacement::Static;
	FAcConsoleVariableOverride WallArt;
	ON_SCOPE_EXIT { WallArt.Restore(); };
	if (TestTrue(TEXT("Enable wall art exceptions"), WallArt.Apply(TEXT("ac.WallArtAmbient"), TEXT("1"))))
	{
		Piece.SourceModel = 0x020011FD;
		TestTrue(TEXT("A dungeon mural takes architecture"), Classify(Piece).IsEmpty());
		Piece.SourceModel = 0x02000A22;
		Piece.ChannelMask = Native;
		TestTrue(TEXT("The listed Lugian painting takes native"), Classify(Piece).IsEmpty());
		PlacedStatic.SourceModel = Piece.SourceModel;
		PlacedStatic.ChannelMask = Native;
		TestTrue(TEXT("A directly drawn Lugian painting takes native"), Classify(PlacedStatic).IsEmpty());
		WallArt.Set(TEXT("0"));
		TestTrue(TEXT("With exceptions off the painting needs prop ambient"), !Classify(Piece).IsEmpty());
	}
	TestTrue(TEXT("...but not on the native receiver"),
		Classify(Make(EKind::Piece, Tree, Native)).Contains(TEXT("remastered_not_prop")));
	TestTrue(TEXT("Retail art on the prop receiver is flagged"),
		Classify(Make(EKind::Static, Retail, Prop)).Contains(TEXT("retail_on_prop")));
	TestEqual(TEXT("Retail art on the native receiver fits"), Classify(Make(EKind::Scenery, Retail, Native)).Num(), 0);

	FEntry Hidden = Make(EKind::Scenery, Tree, Native);
	Hidden.bVisible = false;
	TestEqual(TEXT("A hidden component draws nothing and is not flagged"), Classify(Hidden).Num(), 0);

	FEntry Slots = Make(EKind::Scenery, Tree, Prop);
	Slots.Slots = {Authored, RetailSlot};
	TestEqual(TEXT("A Remastered mesh with a retail slot is flagged"), Flags(Slots), FString(TEXT("retail_material")));
	FEntry RetailSlots = Make(EKind::Scenery, Retail, Native);
	RetailSlots.Slots = {RetailSlot};
	TestEqual(TEXT("A retail mesh's own materials are not flagged"), Classify(RetailSlots).Num(), 0);

	// The DAT's textures ride runtime masters stored under /Game/Mattekar: still retail art.
	const FSlot RuntimeSurface{TEXT("/Engine/Transient.MID_3"),
		TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceRuntimeOpaque_Low.MI_AcSurfaceRuntimeOpaque_Low")};
	TestTrue(TEXT("A runtime surface master carries retail art"), IsRetailMaterial(RuntimeSurface));
	FEntry RuntimeRetail = Make(EKind::Piece, Retail, Prop);
	RuntimeRetail.Slots = {RuntimeSurface};
	TestEqual(TEXT("A DAT mesh in a runtime surface on the prop receiver is flagged"), Flags(RuntimeRetail),
		FString(TEXT("retail_on_prop")));
	// A mesh built at run time from an authored payload is judged by what it wears.
	FEntry Built = Make(EKind::Piece, Retail, Prop);
	Built.Slots = {{TEXT("/Engine/Transient.MID_4"), TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr")}};
	TestEqual(TEXT("A runtime-built mesh in authored materials fits the prop receiver"), Classify(Built).Num(), 0);
	Built.ChannelMask = Native;
	TestEqual(TEXT("...and is held to it"), Flags(Built), FString(TEXT("remastered_not_prop")));

	FEntry Fire = Make(EKind::Piece, Retail, Prop);
	Fire.Slots = {{TEXT("/Engine/Transient.MID_5"), TEXT("/Game/Mattekar/RuntimeContent/Effects/Fire/M_AcFireTongue.M_AcFireTongue"), true}};
	TestEqual(TEXT("An unlit piece takes no ambient, so its receiver is not checked"), Classify(Fire).Num(), 0);

	FEntry Roof = Make(EKind::Piece, Tree, Native);
	Roof.bSeasonRelit = true;
	TestEqual(TEXT("A Winter snow roof relit to the native share on purpose is not flagged"), Classify(Roof).Num(), 0);

	FEntry Banner = Make(EKind::Static, Tree, Native);
	Banner.bOutdoorBanner = true;
	TestEqual(TEXT("A crest banner in the open keeps its share of the native one"), Classify(Banner).Num(), 0);
	Banner.ChannelMask = Prop;
	TestEqual(TEXT("...or the prop share while that is off"), Classify(Banner).Num(), 0);

	// Winter swaps the mesh but keeps the component, so its channels.
	FEntry Winter = Make(EKind::Scenery, Tree, Prop);
	Winter.Alternates.Add({TEXT("Winter"), Bare, {Authored}});
	TestEqual(TEXT("A bare tree swapped onto a prop component fits"), Classify(Winter).Num(), 0);
	Winter.Alternates[0].Slots = {RetailSlot};
	TestEqual(TEXT("A bare tree slot from outside the remastered set is flagged"), Flags(Winter), FString(TEXT("season_winter_retail_material")));
	Winter.Alternates[0] = {TEXT("winter"), Retail, {}};
	TestEqual(TEXT("A season swapping retail art onto a prop component is flagged"), Flags(Winter), FString(TEXT("season_winter_channel")));
	FEntry NativeWinter = Make(EKind::Scenery, Retail, Native);
	NativeWinter.Alternates.Add({TEXT("winter"), Bare, {Authored}});
	TestEqual(TEXT("A season swapping Remastered art onto a native component is flagged"), Flags(NativeWinter), FString(TEXT("season_winter_channel")));
	Winter.Alternates[0] = {TEXT("winter"), FString(), {}};
	TestEqual(TEXT("A season mesh that does not load is flagged"), Flags(Winter), FString(TEXT("season_winter_missing")));
	FEntry Both = Make(EKind::Scenery, Tree, Native);
	Both.Alternates.Add({TEXT("winter"), Bare, {Authored}});
	TestEqual(TEXT("An already-mismatched component is not flagged again for its season"), Flags(Both), FString(TEXT("remastered_not_prop")));

	TestEqual(TEXT("Receiver names follow the lighting controller"), FString(ReceiverName(Prop)), FString(TEXT("prop")));
	TestEqual(TEXT("Architecture"), FString(ReceiverName(Architecture)), FString(TEXT("architecture")));
	TestEqual(TEXT("Native"), FString(ReceiverName(Native)), FString(TEXT("native")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryAmbientAuditSlotTest,
	"Mattekar.Lighting.SceneryAmbientAudit.SlotSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryAmbientAuditSlotTest::RunTest(const FString&)
{
	using namespace AcSceneryAmbientAudit;
	UMaterialInterface* Base = UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInstanceDynamic* Wrapped = UMaterialInstanceDynamic::Create(Base, GetTransientPackage());
	if (!TestNotNull(TEXT("dynamic instances"), Wrapped))
	{
		return false;
	}
	// A weather wrapper reports the asset it was made from.
	const FSlot Slot = DescribeSlot(Wrapped);
	TestEqual(TEXT("The slot records the material it wears"), Slot.Material, Wrapped->GetPathName());
	TestEqual(TEXT("...and the asset under its runtime instances"), Slot.SourceMaterial, Base->GetPathName());
	TestFalse(TEXT("An engine material is outside the remastered set"), IsRemasteredPath(Slot.SourceMaterial));
	TestTrue(TEXT("An empty slot records nothing"), DescribeSlot(nullptr).SourceMaterial.IsEmpty());
	return true;
}
#endif
