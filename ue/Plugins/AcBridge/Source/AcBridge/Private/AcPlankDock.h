#pragma once

#include "Containers/ArrayView.h"

struct FAcScenePlacement;
class UStaticMeshComponent;

namespace AcPlankDock
{
	void Bind(UStaticMeshComponent& Source, const FAcScenePlacement& Piece, TConstArrayView<FAcScenePlacement> Block);
}
