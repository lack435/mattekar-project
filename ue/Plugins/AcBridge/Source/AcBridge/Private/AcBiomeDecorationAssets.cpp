#include "AcBiomeDressingDomain.h"
#include "AcBiomeGroundFields.h"
#include "AcBiomeLawnClumps.h"
#include "AcTownDecorationAssets.h"

bool UAcBiomeDressingDomain::EnsureDecorationReady(uint32 Landblock)
{
	if (!bRemasteredOnlyAdmitted) { return true; }
	bool bReady = true;
	// Holtburg's stone and contact-tuft props (AcHoltburgCommonStones) and their meshes.
	if (Landblock == 0xA9B4 || Landblock == 0xA9B3)
	{
		if (!TownGroundLoad.IsRequested())
		{
			TArray<FSoftObjectPath> Paths;
			for (const TCHAR* Name : {TEXT("DA_CommonStones"), TEXT("DA_ContactTufts"), TEXT("DA_ContactStones")})
			{
				Paths.Add(AcTownDecorationAssets::ObjectPath(
					FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/")) + Name));
			}
			for (const TCHAR* Name : {TEXT("SM_ForestMossRock"), TEXT("SM_HoltburgFineGrass")})
			{
				Paths.Add(AcTownDecorationAssets::ObjectPath(
					FString(TEXT("/Game/Mattekar/Rendition/Biome/P2/")) + Name));
			}
			TownGroundLoad.Request(Paths);
		}
		bReady = TownGroundLoad.IsComplete();
	}
	// A block a region steers may draw lawn clumps (ADR 0049); their meshes load with it.
	if (GroundFields && GroundFields->StoresAny(Landblock) && AcBiomeLawnClumps::DeclaresAnyShare(*GroundFields))
	{
		if (!LawnClumpLoad.IsRequested())
		{
			TArray<FSoftObjectPath> Paths;
			for (int32 Variant = 0; Variant < AcBiomeLawnClumps::Variants; ++Variant)
			{
				Paths.Add(AcBiomeLawnClumps::MeshPath(Variant));
			}
			LawnClumpLoad.Request(Paths);
		}
		bReady &= LawnClumpLoad.IsComplete();
	}
	return bReady;
}
