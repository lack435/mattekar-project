// ac.OlthoiLights (#4225): every retail setup light standing in the streamed cells of each landblock an
// Olthoi kit has bound, by cell, with the cell's kit and whether that kit currently covers it whole; and
// with 'world', the same kits' recognition over every cell in the world. It is the inventory a
// light-suppression decision is reviewed from; it changes nothing.

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcAuthoredPropPolicy.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcFixtureLight.h"
#include "AcGiantMushroomLightComponent.h"
#include "AcOlthoiAcid.h"
#include "AcOlthoiWholeRoom.h"
#include "AcWorldStreamer.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

// The tags an Olthoi kit leaves on a shell it bound (AcOlthoiHive / AcOlthoiTunnel and its extensions
// and transitions), the kit's group or profile name with them.
static FString OlthoiBinding(const UStaticMeshComponent& Shell)
{
	const bool bHive = Shell.ComponentHasTag(TEXT("MattekarOlthoiHiveBound"));
	const bool bTunnel = Shell.ComponentHasTag(TEXT("MattekarOlthoiTunnelBound"));
	if (!bHive && !bTunnel)
	{
		return FString();
	}
	TArray<FString> Names;
	for (const FName& Tag : Shell.ComponentTags)
	{
		const FString Text = Tag.ToString();
		if (!Text.StartsWith(TEXT("Mattekar")))
		{
			Names.Add(Text);
		}
	}
	return FString::Printf(TEXT("%s[%s]"), bHive ? TEXT("hive") : TEXT("tunnel"), *FString::Join(Names, TEXT(",")));
}

// What may claim a retail light of SetupId under a remaster, decided from the setup alone: the acid
// basin's restyle, a lilac reusing the marker, the fire kit's look, an authored lamp, or an authored prop
// drawn in the setup's place. The live claim also needs that owner shown; "none" goes dark in a whole
// room.
static const TCHAR* PossibleClaim(uint32 SetupId)
{
	if (AcOlthoiAcid::IsBasinSetup(SetupId)) { return TEXT("acid"); }
	if (SetupId == 0x02000817) { return TEXT("organ"); }
	if (AcFire::FindLightLook(SetupId)) { return TEXT("fire"); }
	if (AcFixtureLight::FindLamp(SetupId, /*bInDungeon*/ true)) { return TEXT("lamp"); }
	if (AcAuthoredProp::Role(SetupId) != AcAuthoredProp::ERole::None) { return TEXT("prop"); }
	return TEXT("none");
}

// ac.OlthoiLights world: every cell an Olthoi kit recognizes, world-wide, and every retail setup light
// standing in it, with whether the kit remasters the whole room, what may claim the light, and the nearest
// other static within 2 m (a light there probably belongs to it). One CSV row per light, and a per-setup
// summary of the lights that would go dark.
static void RunOlthoiWorldCensus(const UAcWorldStreamer& Streamer, const UAcAssetLibrary& Assets, FOutputDevice& Output)
{
	struct FSetupTotals
	{
		int32 Recognized = 0;
		int32 Retired = 0;
		int32 World = 0;
		TSet<uint32> Landblocks;
		TMap<FString, int32> Kits;
		TMap<uint32, int32> Near;
	};
	TMap<uint32, FSetupTotals> Setups;
	TMap<uint32, int32> RecognizedByBlock;
	int32 WholeRoomCells = 0;
	TArray<FString> Rows{TEXT("landblock,cell,shape,kit,whole_room,setup,marker,claim,retires,near_setup,near_m,x,y,z")};
	const bool bBacked = Streamer.VisitAllEnvCellBlocks([&](uint32 Word, const TMap<uint32, FAcEnvCell>& Cells)
	{
		for (const TPair<uint32, FAcEnvCell>& Pair : Cells)
		{
			const FAcEnvCell& Cell = Pair.Value;
			for (const FAcScenePlacement& Static : Cell.Statics)
			{
				if (Assets.SetupLightDefs.Contains(Static.ModelId))
				{
					++Setups.FindOrAdd(Static.ModelId).World;
				}
			}
			bool bWholeRoom = false;
			const FString Kit = AcOlthoiWholeRoom::Recognize(Cell,
				[&](uint16 Index) { return Cells.Find((Word << 16) | Index); }, bWholeRoom);
			if (Kit.IsEmpty())
			{
				continue;
			}
			++RecognizedByBlock.FindOrAdd(Word);
			WholeRoomCells += bWholeRoom ? 1 : 0;
			for (const FAcScenePlacement& Light : Cell.Statics)
			{
				if (!Assets.SetupLightDefs.Contains(Light.ModelId))
				{
					continue;
				}
				const bool bMarker = Assets.IsSetupMeshEmptyByDesign(Light.ModelId);
				const bool bAtMushroom = Light.ModelId == UAcGiantMushroomLightComponent::RetailMarkerSetupId &&
					Cell.Statics.ContainsByPredicate([&Light](const FAcScenePlacement& Other)
					{
						return UAcGiantMushroomLightComponent::IsGiantMushroom(Other.ModelId) &&
							UAcGiantMushroomLightComponent::IsMarkerAtMushroom(Light.AcPos, Other.AcPos);
					});
				const TCHAR* Claim = bAtMushroom ? TEXT("mushroom") : PossibleClaim(Light.ModelId);
				const bool bRetires = bWholeRoom && FCString::Strcmp(Claim, TEXT("none")) == 0;
				// A visible light-bearing setup is its own owner; a marker's is the nearest other static.
				uint32 NearSetup = bMarker ? 0u : Light.ModelId;
				double NearM = 0.0;
				if (bMarker)
				{
					NearM = 2.0;
					for (const FAcScenePlacement& Other : Cell.Statics)
					{
						const double Distance = FVector::Distance(Other.AcPos, Light.AcPos);
						if (&Other != &Light && !Assets.IsSetupMeshEmptyByDesign(Other.ModelId) && Distance < NearM)
						{
							NearM = Distance;
							NearSetup = Other.ModelId;
						}
					}
				}
				FSetupTotals& Totals = Setups.FindOrAdd(Light.ModelId);
				++Totals.Recognized;
				Totals.Retired += bRetires ? 1 : 0;
				Totals.Landblocks.Add(Word);
				++Totals.Kits.FindOrAdd(Kit);
				if (bRetires && NearSetup != 0)
				{
					++Totals.Near.FindOrAdd(NearSetup);
				}
				Rows.Add(FString::Printf(TEXT("0x%04X,0x%08X,0x%08X,%s,%d,0x%08X,%d,%s,%d,0x%08X,%.2f,%.2f,%.2f,%.2f"), Word,
					Pair.Key, Cell.ShapeKey, *Kit, bWholeRoom ? 1 : 0, Light.ModelId, bMarker ? 1 : 0, Claim,
					bRetires ? 1 : 0, NearSetup, NearSetup ? NearM : 0.0, Light.AcPos.X, Light.AcPos.Y, Light.AcPos.Z));
			}
		}
	});
	if (!bBacked)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_OLTHOI_WORLD refused: EnvCells are not bin-backed"));
		return;
	}
	int32 RecognizedCells = 0;
	for (const TPair<uint32, int32>& Block : RecognizedByBlock)
	{
		RecognizedCells += Block.Value;
	}
	const FString Path = FPaths::ProjectSavedDir() / TEXT("LightSurvey") / TEXT("olthoi_world_lights.csv");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree*/ true);
	const bool bSaved = FFileHelper::SaveStringArrayToFile(Rows, *Path);
	if (!bSaved)
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_OLTHOI_WORLD could not write %s"), *FPaths::ConvertRelativePathToFull(Path));
	}
	Output.Logf(TEXT("AC_OLTHOI_WORLD recognized_cells=%d whole_room_cells=%d landblocks=%d csv=%s"), RecognizedCells,
		WholeRoomCells, RecognizedByBlock.Num(), bSaved ? *FPaths::ConvertRelativePathToFull(Path) : TEXT("none"));
	TArray<uint32> Order;
	for (const TPair<uint32, FSetupTotals>& Setup : Setups)
	{
		if (Setup.Value.Recognized > 0)
		{
			Order.Add(Setup.Key);
		}
	}
	Order.Sort([&](uint32 A, uint32 B) { return Setups[A].Recognized > Setups[B].Recognized; });
	for (const uint32 SetupId : Order)
	{
		FSetupTotals& Totals = Setups[SetupId];
		const TArray<FAcLight>& Defs = Assets.SetupLightDefs[SetupId];
		const FAcLight* First = Defs.IsEmpty() ? nullptr : &Defs[0];
		TArray<FString> Kits;
		for (const TPair<FString, int32>& Kit : Totals.Kits)
		{
			Kits.Add(FString::Printf(TEXT("%s=%d"), *Kit.Key, Kit.Value));
		}
		Kits.Sort();
		Totals.Near.ValueSort([](int32 A, int32 B) { return A > B; });
		TArray<FString> Near;
		for (const TPair<uint32, int32>& Owner : Totals.Near)
		{
			Near.Add(FString::Printf(TEXT("0x%08X=%d"), Owner.Key, Owner.Value));
		}
		Output.Logf(TEXT("AC_OLTHOI_WORLD_SETUP setup=0x%08X marker=%d claim=%s colour=(%.2f,%.2f,%.2f) falloff_m=%.1f in_olthoi=%d retires=%d landblocks=%d world=%d near=%s kits=%s"),
			SetupId, Assets.IsSetupMeshEmptyByDesign(SetupId) ? 1 : 0, PossibleClaim(SetupId),
			First ? First->Color.R : 0.f, First ? First->Color.G : 0.f, First ? First->Color.B : 0.f,
			First ? First->FalloffM : 0.f, Totals.Recognized, Totals.Retired, Totals.Landblocks.Num(), Totals.World,
			Near.IsEmpty() ? TEXT("none") : *FString::Join(Near, TEXT(" ")), *FString::Join(Kits, TEXT(" ")));
	}
}

static void RunOlthoiLights(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	const UAcEffectsDomain* Effects = Bridge ? Bridge->GetDomain<UAcEffectsDomain>() : nullptr;
	const UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
	if (!Streamer || !Effects || !Assets)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_OLTHOI_LIGHTS refused: no bridge in this world (start PIE)"));
		return;
	}
	if (!Arguments.IsEmpty() && Arguments[0] == TEXT("world"))
	{
		RunOlthoiWorldCensus(*Streamer, *Assets, Output);
		return;
	}
	TArray<uint32> Cells;
	TArray<AActor*> Shells;
	Streamer->GetEnvCellShellActors(Cells, Shells);
	TMap<uint32, FString> Binding;
	TMap<uint32, bool> OwnsLighting;
	TSet<uint32> Landblocks;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		const UStaticMeshComponent* Shell = Cast<UStaticMeshComponent>(Shells[Index]->GetRootComponent());
		if (!Shell)
		{
			continue;
		}
		const FString Kit = OlthoiBinding(*Shell);
		Binding.Add(Cells[Index], Kit);
		OwnsLighting.Add(Cells[Index], AcOlthoiWholeRoom::OwnsLighting(*Shell));
		if (!Kit.IsEmpty())
		{
			Landblocks.Add(Cells[Index] >> 16);
		}
	}
	TSet<uint32> Reported;
	for (const uint32 Cell : Cells)
	{
		if (Landblocks.Contains(Cell >> 16))
		{
			Reported.Add(Cell);
		}
	}
	TMap<uint32, TArray<FString>> Lines;
	Effects->DescribeCellLights(Reported, Lines);
	TArray<uint32> Sorted = Reported.Array();
	Sorted.Sort();
	int32 LightCount = 0;
	for (const uint32 Cell : Sorted)
	{
		const TArray<FString>* CellLines = Lines.Find(Cell);
		const FString* Kit = Binding.Find(Cell);
		const bool bBound = Kit && !Kit->IsEmpty();
		if (!CellLines && !bBound)
		{
			continue;
		}
		const FAcEnvCell* Data = Streamer->FindEnvCellData(Cell);
		Output.Logf(TEXT("AC_OLTHOI_CELL cell=0x%08X shape=0x%08X kit=%s owns_lighting=%d lights=%d"), Cell,
			Data ? Data->ShapeKey : 0u, bBound ? **Kit : TEXT("none"), OwnsLighting.FindRef(Cell) ? 1 : 0,
			CellLines ? CellLines->Num() : 0);
		if (CellLines)
		{
			for (const FString& Line : *CellLines)
			{
				Output.Logf(TEXT("AC_OLTHOI_LIGHT cell=0x%08X %s"), Cell, *Line);
			}
			LightCount += CellLines->Num();
		}
		// The lights the kit itself brings to this cell (lilacs, colonies), beside the retail ones above.
		if (const AActor* Shell = bBound ? Streamer->FindEnvCellShellActor(Cell) : nullptr)
		{
			for (const UPointLightComponent* Own : TInlineComponentArray<UPointLightComponent*>(Shell))
			{
				const TCHAR* Kind = Own->ComponentHasTag(TEXT("MattekarOlthoiOrganLight")) ? TEXT("lilac")
					: Own->ComponentHasTag(TEXT("MattekarOlthoiLight")) ? TEXT("colony") : TEXT("other");
				const FVector At = Own->GetComponentLocation();
				Output.Logf(TEXT("AC_OLTHOI_OWN cell=0x%08X kind=%s visible=%d at=(%.0f,%.0f,%.0f) intensity=%.3f reach_cm=%.0f"),
					Cell, Kind, Own->IsVisible() ? 1 : 0, At.X, At.Y, At.Z, Own->Intensity, Own->AttenuationRadius);
			}
		}
	}
	Output.Logf(TEXT("AC_OLTHOI_LIGHTS landblocks=%d cells=%d lights=%d"), Landblocks.Num(), Reported.Num(), LightCount);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcOlthoiLightsCommand(
	TEXT("ac.OlthoiLights"),
	TEXT("List the retail setup lights in every streamed cell of each landblock an Olthoi kit has bound, with the ")
	TEXT("cell's kit and whether it covers the cell whole. 'world' instead runs the kits' recognition over every cell ")
	TEXT("in the world and writes Saved/LightSurvey/olthoi_world_lights.csv (#4225 review inventory; changes nothing)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunOlthoiLights));
