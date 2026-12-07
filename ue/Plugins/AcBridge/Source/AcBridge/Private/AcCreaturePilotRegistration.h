#pragma once

#include "CoreMinimal.h"
#include "Misc/SecureHash.h"

class UWorld;
struct FMattekarRenditionStatusSnapshot;

// Version 1 is setup-wide; version 2 requires an exact client template identity;
// version 3 adds the client appearance that identifies the template's corpses.
// Version 4 optionally qualifies that appearance by the corpse's exact float32 scale.
// Version 5 mixes a setup row (template 0) with exact rows that win over it; an exact
// row with a null directory keeps its templates and corpses on Local presentation.
inline uint64 AcCreaturePilotRegistrationKey(uint32 SetupId, uint32 ClassId)
{ return (static_cast<uint64>(ClassId) << 32) | SetupId; }
struct FAcCreaturePilotRegistration
{
	FString Directory;
	TOptional<FSHAHash> CorpseAppearance;
	TOptional<float> CorpseScale;
	bool bStaysLocal = false;
};
/** An exact row on a setup that also has a setup row: its template and corpses are not the setup row's. */
struct FAcCreaturePilotException
{
	uint32 ClassId = 0;
	TOptional<FSHAHash> CorpseAppearance;
	TOptional<float> CorpseScale;
};
TArray<FAcCreaturePilotException> AcCreaturePilotSetupExceptions(const TMap<uint64,FAcCreaturePilotRegistration>& Registrations,
	uint32 SetupId);
/** Whether exact row Key presents its template's corpses. Retail draws several templates in one look, so exact rows
 *  that share a payload may share a corpse appearance; the lowest template among them claims those corpses. */
bool AcCreaturePilotClaimsCorpses(const TMap<uint64,FAcCreaturePilotRegistration>& Registrations, uint64 Key);
void AcMergeCreaturePilotRegistrations(TMap<uint64,FAcCreaturePilotRegistration>& Existing,
	const TMap<uint64,FAcCreaturePilotRegistration>& Incoming);
// Registration stores only integration identifiers and independent intake paths.
bool AcReadCreaturePilotRegistrations(const FString& Json, TMap<uint64,FAcCreaturePilotRegistration>& Out, FString& Error);
bool AcCreaturePilotRemastered(const FMattekarRenditionStatusSnapshot& Status);
bool AcCreaturePilotRemastered(const UWorld* World);
