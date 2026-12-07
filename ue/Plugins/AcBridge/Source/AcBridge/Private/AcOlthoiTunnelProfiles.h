#pragma once

#include "AcEnvCellProfile.h"
#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

struct FAcEnvCell;

namespace AcOlthoiTunnel
{
using FFace = AcEnvCellProfile::FFace;
struct FWall
{
	FName Name = NAME_None;
	double Length = 0;
	TArray<double> Stations;
	TArray<FVector> Anchors;
	TArray<FVector> Ports;
};
struct FProfile
{
	FName Name = NAME_None;
	FBox Bounds = FBox(EForceInit::ForceInit);
	TArray<FFace> Faces;
	TArray<FBox> Openings;
	TArray<FWall> Walls;
	int32 Repetitions = 1;
	double Grade = 0.;
	FName FittedMesh = NAME_None;

	FName MeshFamily() const { return FittedMesh.IsNone() ? Name : FittedMesh; }
};
const TArray<FProfile>& Profiles();
const FProfile* FindProfile(const FAcEnvCell& Cell);
TArray<FTransform> MeshFrames(const FProfile& Profile);
}
