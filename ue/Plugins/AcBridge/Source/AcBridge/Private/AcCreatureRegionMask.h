#pragma once

#include "Containers/UnrealString.h"

struct FImage;
bool AcValidateCreatureRegionMask(const FImage& Image, FString& OutError);
bool AcLoadCreatureRegionMask(const FString& Directory, FImage& OutImage, FString& OutError);
