#pragma once

#include "Containers/Array.h"

struct FAcMapPoiRecord;

/**
 * The places of Towns that stand in the world of DatDirectory's cell DAT, told by the buildings at their spot (#9812).
 * A world may lack a town retail has, and a name over empty land would mislead, so a place is left out when unsure.
 * Reads the DAT: call it off the game thread.
 */
TArray<FAcMapPoiRecord> AcFindTownsInWorld(const FString& DatDirectory, TArray<FAcMapPoiRecord> Towns);
