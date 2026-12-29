#pragma once

#include "AcItemReplacement.h"

// Parse the retail Surface identifiers used in both the registration and mesh payload.
bool AcParseSurfaceId(const FString& Text, uint32& OutSurfaceId);

/** AcItemReplacement::ForgetPayload for every payload read, built or still on its way. */
void AcForgetPayloads();

// Below this screen size (UE's bounds-sphere measure: about a sword's length 2 m from the camera) a two-LOD
// payload draws its budget mesh, so only an item seen up close pays for the detail mesh.
inline constexpr float AcItemBudgetLodScreenSize = 0.4f;

/** The finish of each surface a payload's triangles name, from the base Setup's Classic material bindings in the
 *  player's corpus; only the surfaces with a finish of their own. Empty without the corpus: every part is Plain.
 *  Game thread (it reads the corpus and the registrations). */
TMap<uint32, AcItemReplacement::FFinish> AcItemPayloadFinishes(const FString& Directory,
	const TArray<TArray<uint32>>& TriangleSurfaces);
