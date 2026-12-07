#pragma once

#include "AcParticlePrograms.h"

class FJsonObject;

namespace AcAssetLibraryPrivate
{
	// Atomic parse: callers never see a mixture of accepted and malformed programs.
	bool ParseParticleProgramLibrary(const TSharedPtr<FJsonObject>& Root,
		FAcParticleProgramLibrary& Out, FString& Error);
}
