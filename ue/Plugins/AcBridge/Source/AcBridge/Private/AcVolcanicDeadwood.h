#pragma once

#include "Containers/UnrealString.h"
#include "Engine/StaticMesh.h"
#include "AcAssetLibrary.h"
#include "Materials/MaterialInterface.h"

namespace AcVolcanicDeadwood
{
	inline bool IsAuthoredPath(const FString& Path)
	{
		return Path.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicDeadwood/volcanic_"));
	}

	inline bool IsAuthoredMesh(const UStaticMesh* Mesh)
	{
		return Mesh && IsAuthoredPath(Mesh->GetPathName());
	}

	inline void ConfigureWeather(UMaterialInterface* Material, const FString& MeshPath,
		FAcSurfaceWeatherProfile& Profile)
	{
		if (!Material || !IsAuthoredPath(MeshPath)) { return; }
		Profile.Name = TEXT("VolcanicDeadwood");
		Profile.PhysicalFamily = TEXT("Wood");
		Material->GetScalarParameterValue(TEXT("SurfacePorosity"), Profile.Porosity);
		Material->GetScalarParameterValue(TEXT("SurfaceWetDarkeningTarget"), Profile.WetDarkening);
		Material->GetScalarParameterValue(TEXT("SurfaceWetRoughnessTarget"), Profile.WetRoughness);
		Material->GetScalarParameterValue(TEXT("SurfaceWetSpecularTarget"), Profile.WetSpecular);
		Material->GetScalarParameterValue(TEXT("SurfaceSnowRetention"), Profile.SnowRetention);
	}
}
