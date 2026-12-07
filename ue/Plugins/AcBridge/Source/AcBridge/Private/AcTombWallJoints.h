#pragma once

#include "AcTombWallMount.h"
#include "Subsystems/WorldSubsystem.h"
#include "AcTombWallJoints.generated.h"

UCLASS()
class UAcTombWallJoints final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// Collect only real cut fronts on one of this cell's side portals.
	static void Collect(TArray<FAcTombWallCut>& OutCuts, UStaticMeshComponent& Draw,
		const TArray<uint8>& Borders, const FAcEnvCell& Cell, uint32 CellId,
		const FTransform& LocalMount, const FTransform& CellFrame, bool bPassage);
	void Mount(UStaticMeshComponent& Shell, uint32 Cell, TArray<FAcTombWallCut>&& Cuts);
	void Unmount(UAcTombWallMount& Mount);

private:
	void Fit(UAcTombWallMount& Mount);
	void RefitNeighbors(const UAcTombWallMount& Mount);
	TMultiMap<uint32, TWeakObjectPtr<UAcTombWallMount>> Cells;
};
