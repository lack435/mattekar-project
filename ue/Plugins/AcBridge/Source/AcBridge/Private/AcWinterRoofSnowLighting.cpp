#include "AcWinterRoofSnow.h"

#include "AcDungeonAmbientChannels.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#endif

// The sky light that snow painted on a roof's own finish takes in Winter, matched to the slab's and the ground's.
enum class ESnowRoof : uint8
{
	None,
	/** Every finish on it is a roof's. */
	Whole,
	/** Walls or trim share the mesh with the roof. */
	WithWalls,
};

// Remastered architecture receives only its configured share of the outdoor sky
// fill (ac.RemasteredWorldAmbientScale). Snow needs the same fill as the ground
// and the slab, even beyond slab range.
// Never relight a mixed wall/roof mesh, prop or a ledge with a little dust.
static ESnowRoof FindSnowRoof(const UStaticMeshComponent& Component)
{
	// Only additions have a fixed architecture channel set. Present() hides
	// them in Classic. It owns the source mesh's channels across mode switches,
	// even when a replacement roof finish happens to cover every source slot.
	if (!Component.ComponentHasTag(TEXT("MattekarTavernAuthored")) &&
		!Component.ComponentHasTag(TEXT("MattekarTownSurround")))
	{
		return ESnowRoof::None;
	}
	const FLightingChannels& Channels = Component.LightingChannels;
	if (!Channels.bChannel0 || !Channels.bChannel1 || Channels.bChannel2) { return ESnowRoof::None; }
	// Under its snow layer a roof keeps its snow in the second slot.
	const TArray<float>& Data = Component.GetCustomPrimitiveData().Data;
	const auto HasSnow = [&Data](int32 Slot) { return Data.IsValidIndex(Slot) && Data[Slot] > 0.0f; };
	if (!HasSnow(AcPrimitiveDataSlots::WinterAffinity) && !HasSnow(AcPrimitiveDataSlots::WinterSteepAffinity))
	{
		return ESnowRoof::None;
	}
	static const FName RoofDepth(TEXT("WinterRoofMinDepth"));
	// On a finish that covers walls too (the sanctuary's stone): every slot can be a roof's while the piece is a wall.
	static const FName Upright(TEXT("WinterCapUpright"));
	const int32 Slots = Component.GetNumMaterials();
	int32 Roofs = 0;
	bool bWalls = false;
	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		const UMaterialInterface* Material = Component.GetMaterial(Slot);
		float Depth = 0.0f;
		if (!Material || !Material->GetScalarParameterValue(RoofDepth, Depth)) { continue; }
		++Roofs;
		bWalls |= Material->GetScalarParameterValue(Upright, Depth);
	}
	if (Roofs == 0) { return ESnowRoof::None; }
	return Roofs == Slots && !bWalls ? ESnowRoof::Whole : ESnowRoof::WithWalls;
}

// What Remastered architecture leaves of the sky light (ac.RemasteredWorldAmbientScale). Snow painted on a mesh with
// walls adds it back on its own pixels, so the walls keep their light. Without Lumen's indirect light nothing is
// shared out by channel, and nothing is missing.
float UAcWinterRoofSnow::GetSnowSkyFill()
{
	static const IConsoleVariable* const LumenIndirect =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
	if (LumenIndirect && LumenIndirect->GetInt() == 0) { return 0.0f; }
	return FMath::Clamp(1.0f - AcDungeonAmbientChannels::GetOutdoorArchitectureShare(), 0.0f, 1.0f);
}

void UAcWinterRoofSnow::FPlacement::SetRoofLighting(bool bWinter, float SkyFill)
{
	const float Fill = bWinter ? SkyFill : 0.0f;
	// A replacement can load after the placement settled, also far out where it never takes a slab.
	const int32 Components = Actor.IsValid() ? Actor->GetComponents().Num() : 0;
	const bool bTurned = bWinter != bWinterLighting;
	const bool bRead = bWinter && (bTurned || Components != LitComponents);
	if (!bTurned && !bRead && Fill == WinterSkyFill) { return; }
	LitComponents = Components;
	bWinterLighting = bWinter;
	WinterSkyFill = Fill;
	if (bRead)
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor.Get());
		for (UStaticMeshComponent* Component : Meshes)
		{
			switch (Component ? FindSnowRoof(*Component) : ESnowRoof::None)
			{
			case ESnowRoof::Whole:
				SnowLitRoofs.Add(Component);
				Component->SetLightingChannels(true, false, false);
				break;
			case ESnowRoof::WithWalls:
				SnowFilledRoofs.AddUnique(Component);
				break;
			default:
				break;
			}
		}
	}
	else if (bTurned)
	{
		for (const TWeakObjectPtr<UStaticMeshComponent>& Roof : SnowLitRoofs)
		{
			if (UStaticMeshComponent* Component = Roof.Get()) { AcDungeonAmbientChannels::SelectArchitecture(*Component); }
		}
		SnowLitRoofs.Reset();
	}
	for (const TWeakObjectPtr<UStaticMeshComponent>& Roof : SnowFilledRoofs)
	{
		if (UStaticMeshComponent* Component = Roof.Get())
		{
			Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterCapSkyFill, Fill);
		}
	}
	if (!bWinter) { SnowFilledRoofs.Reset(); }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofLightingTest, "Mattekar.Seasons.WinterRoofSnow.Lighting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofLightingTest::RunTest(const FString&)
{
	UMaterialInterface* Finish = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/M_Roof.M_Roof"));
	if (!TestNotNull(TEXT("winter roof finish"), Finish)) { return false; }
	UStaticMesh* WithWall = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Smith/SM_exterior.SM_exterior"));
	if (!TestNotNull(TEXT("a building in one mesh"), WithWall)) { return false; }
	UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>();
	Piece->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Piece->SetMaterial(0, Finish);
	Piece->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, 1.0f);
	AcDungeonAmbientChannels::SelectArchitecture(*Piece);
	TestTrue(TEXT("a source keeps presentation-owned channels even with a roof finish"), FindSnowRoof(*Piece) == ESnowRoof::None);
	Piece->ComponentTags.Add(TEXT("MattekarTavernAuthored"));
	TestTrue(TEXT("a dedicated added roof takes snow lighting"), FindSnowRoof(*Piece) == ESnowRoof::Whole);
	UMaterialInterface* Stone = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Sanctuary/M_Shell.M_Shell"));
	if (!TestNotNull(TEXT("a finish of walls and roof"), Stone)) { return false; }
	Piece->SetMaterial(0, Stone);
	TestTrue(TEXT("a piece in one finish that covers walls keeps their lighting"), FindSnowRoof(*Piece) == ESnowRoof::WithWalls);
	Piece->SetMaterial(0, Finish);
	const auto GetFill = [](const UStaticMeshComponent& Component)
	{
		const TArray<float>& Data = Component.GetCustomPrimitiveData().Data;
		return Data.IsValidIndex(AcPrimitiveDataSlots::WinterCapSkyFill) ? Data[AcPrimitiveDataSlots::WinterCapSkyFill] : 0.0f;
	};
	AActor* Owner = NewObject<AActor>();
	Piece->Rename(nullptr, Owner);
	Owner->AddOwnedComponent(Piece);
	UAcWinterRoofSnow::FPlacement Placement;
	Placement.Actor = Owner;
	Placement.SetRoofLighting(true, 0.75f);
	TestFalse(TEXT("snow on a dedicated roof takes the whole sky"), Piece->LightingChannels.bChannel1);
	TestEqual(TEXT("which leaves nothing to add"), GetFill(*Piece), 0.0f);
	Placement.SetRoofLighting(false, 0.75f);
	TestTrue(TEXT("and gives it back after Winter"), Piece->LightingChannels.bChannel1);
	Piece->SetStaticMesh(WithWall);
	Piece->SetMaterial(0, Finish);
	TestTrue(TEXT("a wall in the mesh"), FindSnowRoof(*Piece) == ESnowRoof::WithWalls);
	Placement.SetRoofLighting(true, 0.75f);
	TestTrue(TEXT("keeps the walls' lighting"), Piece->LightingChannels.bChannel1);
	TestEqual(TEXT("and its snow adds the rest of the sky"), GetFill(*Piece), 0.75f);
	Placement.SetRoofLighting(true, 0.5f);
	TestEqual(TEXT("following the walls' share"), GetFill(*Piece), 0.5f);
	UStaticMeshComponent* Late = NewObject<UStaticMeshComponent>(Owner);
	Late->SetStaticMesh(WithWall);
	Late->SetMaterial(0, Finish);
	Late->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, 1.0f);
	AcDungeonAmbientChannels::SelectArchitecture(*Late);
	Late->ComponentTags.Add(TEXT("MattekarTavernAuthored"));
	Owner->AddOwnedComponent(Late);
	Placement.SetRoofLighting(true, 0.5f);
	TestEqual(TEXT("a building that loads later in Winter gets it too"),
		GetFill(*Late), 0.5f);
	Placement.SetRoofLighting(false, 0.5f);
	TestEqual(TEXT("nothing is added outside Winter"), GetFill(*Piece), 0.0f);
	Piece->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, 0.0f);
	TestTrue(TEXT("a bare roof keeps architecture lighting"), FindSnowRoof(*Piece) == ESnowRoof::None);
	Piece->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterSteepAffinity, 1.0f);
	TestTrue(TEXT("a roof under its snow layer still counts"), FindSnowRoof(*Piece) != ESnowRoof::None);
	return true;
}
#endif
