#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

struct FAcNativeSalvagePanel
{
	uint32 Generation = 0;
	uint32 ToolId = 0;
	TArray<uint32> StagedItems;
	bool bSalvageMultiple = false;
};

struct FAcNativeSalvageCommand
{
	uint64 RequestId = 0;
	uint32 PanelGeneration = 0;
};

struct FAcNativeCraftingPrompt
{
	uint64 RequestId = 0;
	uint32 Generation = 0;
	uint32 SourceId = 0;
	uint32 TargetId = 0;
	uint32 ServerContext = 0;
	FString Text;
	bool bActive = false;
	bool bServerChance = false;
};

struct FAcNativeConfirmationAnswer
{
	uint32 Generation = 0;
	uint32 Type = 0;
	uint32 Context = 0;
	bool bAccepted = false;
};
