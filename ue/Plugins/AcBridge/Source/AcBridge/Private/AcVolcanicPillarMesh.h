#pragma once

#include "CoreMinimal.h"
#include "Engine/StaticMesh.h"
#include "AcAssetLibrary.h"
#include "Materials/MaterialInterface.h"

namespace AcWorldStreamerPrivate
{
    // The setup resolver selects this authored provider only in Remastered World Art.
    // Identify the selected payload so Classic fallbacks keep their camera behavior.
    inline bool IsCrystallinePillarPath(const FString& Path)
    {
        return Path.StartsWith(TEXT(
            "/Game/Mattekar/Rendition/WorldArt/VolcanicCrystallinePillars/volcanic_glass_"));
    }

    inline bool IsCrystallinePillarMesh(const UStaticMesh* Mesh)
    {
        return Mesh && IsCrystallinePillarPath(Mesh->GetPathName());
    }

    inline void ConfigurePillarWeather(
        UMaterialInterface* Material, const FString& MeshPath, FAcSurfaceWeatherProfile& Profile)
    {
        if (!Material) { return; }
        if (!IsCrystallinePillarPath(MeshPath))
        {
            if (Material->GetName().Equals(TEXT("MI_VolcanicObsidianPillar"), ESearchCase::CaseSensitive))
            {
                Profile.Name = TEXT("VolcanicObsidianPillar");
                Profile.PhysicalFamily = TEXT("Stone");
                Profile.Porosity = 0.04f;
                Profile.WetDarkening = 0.68f;
                Profile.WetRoughness = 0.34f;
                Profile.WetSpecular = 0.48f;
                Profile.SnowRetention = 0.16f;
            }
            return;
        }
        Profile.Name = TEXT("VolcanicCrystallinePillar");
        Profile.PhysicalFamily = TEXT("Stone");
        // Keep authored glass targets when the shared weather owner wraps the material.
        Material->GetScalarParameterValue(TEXT("SurfacePorosity"), Profile.Porosity);
        Material->GetScalarParameterValue(TEXT("SurfaceWetDarkeningTarget"), Profile.WetDarkening);
        Material->GetScalarParameterValue(TEXT("SurfaceWetRoughnessTarget"), Profile.WetRoughness);
        Material->GetScalarParameterValue(TEXT("SurfaceWetSpecularTarget"), Profile.WetSpecular);
        Material->GetScalarParameterValue(TEXT("SurfaceSnowRetention"), Profile.SnowRetention);
    }
}
