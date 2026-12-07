// ac.Cine.HoldCells: keep whole dungeon landblocks built for capture. The streamer normally builds only the
// player's cell and its PVS, so a free camera (ac.Cine.Free) that leaves that set flies into unbuilt rooms.
// Held landblocks join the desired set beside the coverage probes (AcWorldStreamer.cpp, TickEnvCellSystem),
// through the same build path, so every kit, recipe and light rule runs as in play.
#include "AcWorldStreamer.h"

#include "AcBridgeSubsystem.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"

bool UAcWorldStreamer::ParseHeldEnvCellBlocks(const TArray<FString>& Arguments, TSet<uint32>& OutLandblocks, FString& OutError)
{
	OutLandblocks.Reset();
	if (Arguments.Num() == 1 && Arguments[0].Equals(TEXT("off"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	if (Arguments.IsEmpty())
	{
		OutError = TEXT("usage ac.Cine.HoldCells <landblock or cell, hex>... | off");
		return false;
	}
	for (const FString& Argument : Arguments)
	{
		FString Digits = Argument.TrimStartAndEnd();
		if (Digits.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase))
		{
			Digits.RightChopInline(2);
		}
		if (Digits.IsEmpty() || Digits.Len() > 8)
		{
			OutError = FString::Printf(TEXT("'%s' is not a landblock or cell id"), *Argument);
			return false;
		}
		for (const TCHAR Character : Digits)
		{
			if (!FChar::IsHexDigit(Character))
			{
				OutError = FString::Printf(TEXT("'%s' is not a landblock or cell id"), *Argument);
				return false;
			}
		}
		const uint32 Value = static_cast<uint32>(FCString::Strtoui64(*Digits, nullptr, 16));
		// Four digits name a landblock (0x019E); more name a cell (0x019E0124), whose high word is its landblock.
		OutLandblocks.Add(Digits.Len() <= 4 ? Value : Value >> 16);
	}
	return true;
}

static void RunHoldCells(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE_HOLDCELLS refused: no bridge in this world (start PIE)"));
		return;
	}
	if (!Arguments.IsEmpty())
	{
		TSet<uint32> Landblocks;
		FString Error;
		if (!UAcWorldStreamer::ParseHeldEnvCellBlocks(Arguments, Landblocks, Error))
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_CINE_HOLDCELLS refused: %s"), *Error);
			return;
		}
		Streamer->SetHeldEnvCellBlocks(Landblocks);
	}
	TArray<FString> Held;
	for (const uint32 Word : Streamer->GetHeldEnvCellBlocks())
	{
		TArray<uint32> Cells;
		Streamer->GetLandblockEnvCellIds(Word, Cells);
		int32 Built = 0;
		for (const uint32 Cell : Cells)
		{
			Built += Streamer->IsEnvCellRealized(Cell) ? 1 : 0;
		}
		Held.Add(FString::Printf(TEXT("0x%04X:%d/%d"), Word, Built, Cells.Num()));
	}
	Output.Logf(TEXT("AC_CINE_HOLDCELLS held=%s"), Held.IsEmpty() ? TEXT("none") : *FString::Join(Held, TEXT(",")));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineHoldCellsCommand(
	TEXT("ac.Cine.HoldCells"),
	TEXT("Keep every cell of these landblocks built for a fly-through: ac.Cine.HoldCells 0x019E [more...] (a cell id names its ")
	TEXT("landblock); off releases them; no arguments prints each held block as built/total cells."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunHoldCells));
