#include "AcChimneyFlues.h"
#include "AcCottageInterior.h"
#include "AcGeneralStore.h"
#include "AcHoltburgSurrounds.h"

// Centimetres in the building model's frame. The smith's lid falls 25 cm
// across its width. Its coping and the interior wall tops follow that slope.
static const AcChimneyFlues::FFit ChimneyFits[] = {
	{AcGeneralStore::ExteriorId, TEXT("GeneralStore"), {670, 24.5, 1000}, 70, 94.1, 0, 180},
	{AcCottageInterior::ExteriorId, TEXT("Cottage"), {-508.151, -435.456, 800.832}, 63.492, 129.744, 0, 0},
	{0x01000830, TEXT("Fletcher"), {650, 24.48, 928.32}, 50, 94.08, 0, 0},
	{0x01000C1E, TEXT("Smith"), {0, -975, 987.5}, 100, 75, -.125, 0},
	{UAcHoltburgSurrounds::MageExteriorId, TEXT("Mage"), {680, 24.48, 1248.32}, 80, 94.08, 0, 0},
};

const AcChimneyFlues::FFit* AcChimneyFlues::Find(uint32 ModelId)
{
	for (const FFit& Fit : ChimneyFits)
	{
		if (Fit.ModelId == ModelId) { return &Fit; }
	}
	return nullptr;
}

bool AcChimneyFlues::FFit::IsCapVertex(const FVector3f& Position) const
{
	const FVector Offset = FVector(Position) - Center;
	constexpr double Tolerance = .2;
	return FMath::Abs(Offset.X) <= HalfWidth + Tolerance && FMath::Abs(Offset.Y) <= HalfLength + Tolerance &&
		FMath::Abs(Offset.Z - Slope * Offset.X) <= Tolerance;
}

FSoftObjectPath AcChimneyFlues::FFit::MeshPath() const
{
	return FSoftObjectPath(FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/ChimneyFlues/SM_%s.SM_%s"), MeshName, MeshName));
}

TArray<FSoftObjectPath> AcChimneyFlues::MeshPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (const FFit& Fit : ChimneyFits) { Paths.Add(Fit.MeshPath()); }
	return Paths;
}
