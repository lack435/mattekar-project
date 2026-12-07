#include "AcOlthoiHiveStyle.h"
#include "Engine/StaticMesh.h"

const FAcOlthoiHiveGroup* UAcOlthoiHiveStyle::FindGroup(FName Name) const
{
	return Groups.FindByPredicate([Name](const FAcOlthoiHiveGroup& Group) { return Group.Name == Name; });
}

bool UAcOlthoiHiveStyle::IsComplete() const
{
	if (!Hidden || Groups.Num() != 14) { return false; }
	for (const FAcOlthoiHiveGroup& Group : Groups)
	{
		if (Group.Pieces.IsEmpty()) { return false; }
		if ((Group.Name==TEXT("MouthA") || Group.Name==TEXT("MouthB")) && !Group.NativeFloor) { return false; }
		for (const FAcOlthoiHivePiece& Piece : Group.Pieces)
		{
			if (!Piece.Mesh || Piece.Mesh->GetNumLODs() != 4 || Piece.Mesh->GetStaticMaterials().IsEmpty() ||
				Piece.Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })) { return false; }
		}
		for (const FAcOlthoiHiveLight& Light : Group.Lights)
		{
			if (!Group.Pieces.IsValidIndex(Light.Piece) || Light.Radius <= 0) { return false; }
		}
	}
	return true;
}
