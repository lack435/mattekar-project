#pragma once

#include "Math/Vector.h"
#include "UObject/SoftObjectPath.h"

namespace AcChimneyFlues
{
struct FFit
{
	uint32 ModelId;
	const TCHAR* MeshName;
	FVector Center;
	double HalfWidth;
	double HalfLength;
	double Slope;
	double Yaw;

	bool IsCapVertex(const FVector3f& Position) const;
	FSoftObjectPath MeshPath() const;
};

const FFit* Find(uint32 ModelId);
TArray<FSoftObjectPath> MeshPaths();
}
