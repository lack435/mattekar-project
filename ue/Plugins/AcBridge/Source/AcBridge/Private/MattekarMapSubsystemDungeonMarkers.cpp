#include "MattekarMapSubsystem.h"

#include "AcMapModel.h"

// ADR 0058 section 6: personal markers inside dungeons, in markers.json's dungeon_markers. Selection, editing and
// deleting are a Dereth marker's (by id); these place, move and list them.

bool UMattekarMapSubsystem::CreateDungeonMarker(uint32 Landblock, uint16 Cell, const FVector& Position, const FString& Name,
	const FString& Note, const FString& IconKey, const FString& ColorKey, FString& OutId, FString& OutDiagnostic)
{
	FString Id;
	const bool bResult = MarkerStore.CreateInDungeon(Landblock, Cell, Position, Name, Note, IconKey, ColorKey, Id,
		OutDiagnostic);
	MarkerDiagnostic = OutDiagnostic;
	SetMarkerPlayerMessage(bResult ? TEXT("Marker added.") : TEXT("Couldn't add the marker."), !bResult);
	if (bResult)
	{
		FocusedPoiId = Id;
		PinnedPoiId = Id;
		HoveredPoiId = Id;
		OutId = Id;
	}
	if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

bool UMattekarMapSubsystem::MoveDungeonMarker(const FString& Id, uint16 Cell, const FVector& Position, FString& OutDiagnostic)
{
	const bool bResult = MarkerStore.MoveInDungeon(Id, Cell, Position, OutDiagnostic);
	MarkerDiagnostic = OutDiagnostic;
	SetMarkerPlayerMessage(bResult ? TEXT("Marker moved.") : TEXT("Couldn't move the marker."), !bResult);
	if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

void UMattekarMapSubsystem::GetDungeonMarkers(uint32 Landblock, TArray<FAcMapMarkerRecord>& OutRecords) const
{
	OutRecords.Reset();
	for (const FAcMapMarkerRecord& Record : MarkerStore.GetRecords())
	{
		if (Record.IsInDungeon() && Record.DungeonLandblock == Landblock)
		{
			OutRecords.Add(Record);
		}
	}
}

void UMattekarMapSubsystem::GetPersonalMarkers(TArray<FAcMapMarkerRecord>& OutRecords) const
{
	OutRecords = MarkerStore.GetRecords();
}

void UMattekarMapSubsystem::SelectPersonalMarker(const FString& Id)
{
	const FString Selected = MarkerStore.Find(Id) != nullptr ? Id : FString();
	if (PinnedPoiId == Selected && FocusedPoiId == Selected)
	{
		return;
	}
	FocusedPoiId = Selected;
	PinnedPoiId = Selected;
	if (Model != nullptr) Model->OnChanged.Broadcast();
}
