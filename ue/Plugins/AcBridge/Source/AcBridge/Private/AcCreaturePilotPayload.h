#pragma once
#include "AcRuntimeSkeletalMesh.h"

// Strict authored-only intake for the local pilot. Not a promotion validator.
bool AcReadCreaturePilotPayload(const FString& Json, FAcRuntimeSkeletalMeshData& OutMesh, FString& OutError);
