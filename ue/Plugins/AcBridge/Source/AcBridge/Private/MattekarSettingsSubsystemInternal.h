#pragma once

// Definitions shared across the UMattekarSettingsSubsystem translation units. The class is declared
// once in the public header (MattekarSettingsSubsystem.h) and implemented across
// MattekarSettingsSubsystem.cpp (shell/menu/input lifecycle, escape/dismissable, certification
// getters, world-binding queries), MattekarSettingsQuit.cpp (return-to-select / quit / recovery
// flow), MattekarSettingsApply.cpp (engine model, resolutions, draft apply/commit, display
// confirmation, runtime/preview apply, world-binding reconcile), MattekarSettingsAudio.cpp (audio
// routing and mix), and MattekarSettingsDraft.cpp (the SetDraft* mutators, gameplay/binding setters,
// AdjustDraftChoice). Pure code motion split out of MattekarSettingsSubsystem.cpp -- behavior is
// unchanged.
//
// ToResolverRequest maps a settings rendition selection to a resolver request vector; it is used by
// both the core TU (Initialize) and the apply TU (CommitDraftValues), so it has a single definition
// (in MattekarSettingsSubsystem.cpp) and is referenced qualified. The module uses unity builds, so
// callers qualify with MattekarSettingsPrivate:: rather than a file-scope using-directive (a shared
// anonymous-namespace copy would not resolve across TUs under a non-unity / monolithic link).

#include "CoreMinimal.h"

struct FMattekarRenditionSelection;
struct FMattekarRenditionRequestVector;

namespace MattekarSettingsPrivate
{
	FMattekarRenditionRequestVector ToResolverRequest(const FMattekarRenditionSelection& Selection);
}
