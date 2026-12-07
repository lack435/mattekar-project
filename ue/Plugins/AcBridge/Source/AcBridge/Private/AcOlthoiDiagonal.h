#pragma once

#include "Math/Vector.h"

namespace AcOlthoiTunnel { struct FProfile; }

namespace AcOlthoiDiagonal
{
FVector Point(const FVector& Donor, int32 Bay, int32 BayCount);
AcOlthoiTunnel::FProfile Fit(const AcOlthoiTunnel::FProfile& Arm);
}
