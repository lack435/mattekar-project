#include "AcCore/AcDatPartPicking.h"

#include <cassert>

using AcCore::FDatGfxObjDrawing;
using AcCore::FDatPartPicker;
using AcCore::FDatSphere;
using AcCore::FDatVector;

static void AddTriangle(FDatGfxObjDrawing& Drawing, uint16_t Id, int16_t FirstVertex, float X)
{
	// A front-facing triangle on the positive X ray.
	const int16_t SecondVertex = static_cast<int16_t>(FirstVertex + 1);
	const int16_t ThirdVertex = static_cast<int16_t>(FirstVertex + 2);
	Drawing.Vertices.emplace(static_cast<uint16_t>(FirstVertex), FDatVector{X, -1, -1});
	Drawing.Vertices.emplace(static_cast<uint16_t>(SecondVertex), FDatVector{X, -1, 1});
	Drawing.Vertices.emplace(static_cast<uint16_t>(ThirdVertex), FDatVector{X, 1, 0});
	Drawing.Polygons[Id].VertexIds = {FirstVertex, SecondVertex, ThirdVertex};
	Drawing.PolygonOrder.push_back(Id);
}

int main()
{
	const FDatVector Origin{};
	const FDatVector Forward{1, 0, 0};
	FDatGfxObjDrawing NearBound{};
	NearBound.DrawingSphere = FDatSphere{{2, 0, 0}, 1};
	FDatGfxObjDrawing FarPart{};
	FarPart.DrawingSphere = FDatSphere{{5, 0, 0}, 2};
	AddTriangle(FarPart, 7, 0, 6);
	AddTriangle(FarPart, 2, 3, 4);

	FDatPartPicker Picker;
	Picker.ConsiderPart(0, 1, NearBound, Origin, Forward);
	Picker.ConsiderPart(1, 1, NearBound, {2, 0, 0}, Forward);
	assert(!Picker.GetHit());
	Picker.ConsiderPart(1, 2, NearBound, Origin, Forward);
	Picker.ConsiderPart(2, 3, NearBound, Origin, Forward);
	assert(Picker.GetHit()->ObjectId == 1 && Picker.GetHit()->Distance == 1);
	Picker.ConsiderPart(3, 4, FarPart, Origin, Forward);
	assert(Picker.GetHit()->ObjectId == 3 && Picker.GetHit()->PartIndex == 4);
	assert(Picker.GetHit()->Distance == 6); // Stored order, not sorted ID or nearest polygon.

	FDatGfxObjDrawing MiddlePart{};
	MiddlePart.DrawingSphere = FDatSphere{{5, 0, 0}, 2};
	AddTriangle(MiddlePart, 7, 0, 5);
	Picker.ConsiderPart(4, 5, MiddlePart, Origin, Forward);
	assert(Picker.GetHit()->ObjectId == 4 && Picker.GetHit()->Distance == 5);
	Picker.ConsiderPart(5, 6, MiddlePart, Origin, Forward);
	assert(Picker.GetHit()->ObjectId == 4);

	FDatPartPicker BackFacing;
	const FDatVector RearOrigin{8, 0, 0};
	const FDatVector Reverse{-1, 0, 0};
	BackFacing.ConsiderPart(6, 7, FarPart, RearOrigin, Reverse);
	assert(BackFacing.GetHit()->Distance == 1); // Front-only surfaces leave only the bound hit.
	FarPart.Polygons.at(7).Sides = 1;
	BackFacing.ConsiderPart(6, 7, FarPart, RearOrigin, Reverse);
	assert(BackFacing.GetHit()->Distance == 2);
}
