#pragma once

#include "Math/Vector.h"

namespace AcOlthoiTunnel { struct FProfile; }

namespace AcOlthoiCompactJunction
{
AcOlthoiTunnel::FProfile Fit(const AcOlthoiTunnel::FProfile& Donor);
FVector Point(const FVector& Donor);
}
