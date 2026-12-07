#pragma once

#include "Containers/UnrealString.h"

/**
 * Bakes a creature payload's runtime mesh (ADR 0057): reads Directory's mesh.json, lod<N>/mesh.json, lods.json and
 * bones.json as the runtime would, cuts them at their seams, and writes mesh.bin beside them. OutBytes is its size.
 * False with OutError when a source is missing or malformed, the file cannot be written, or the payload then does not
 * load from it (the bin is removed).
 * AcBridgeEditor.AcPayloadMeshBake runs it; tools/payload_meshes.py pins the result.
 */
ACBRIDGE_API bool AcBakeCreaturePayloadMesh(const FString& Directory, int64& OutBytes, FString& OutError);
