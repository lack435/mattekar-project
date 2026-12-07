#pragma once

#include "HAL/Platform.h"

// Shared by setup lights, including wall torches, and the Armory forge.
namespace AcFlameFlicker
{
	float Strength();
	uint32 Stride();
	float Wave(double TimeSeconds, float Phase);
}
