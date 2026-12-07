#include "AcItemStudioPalette.h"

#include "AcItemReplacement.h"
#include "ac_bridge_protocol.h"
#include "Async/Async.h"
#include "Containers/Map.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool AcStudioDrawsWeenie(const AcItemStudio::FOptions& Options)
{
	return Options.View != AcItemStudio::EView::Regions && (Options.Palette != INDEX_NONE || Options.Wcid > 0);
}

bool AcParseLootPalette(const FString& Json, FAcLootPalette& OutPalette, FString& OutError)
{
	TSharedPtr<FJsonObject> Object;
	const TArray<TSharedPtr<FJsonValue>>* Colors = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Changes = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) || !Object.IsValid())
	{
		OutError = TEXT("the loot palette is not a JSON object");
		return false;
	}
	// A palette composed without a Setup lists no texture changes; texture changes alone (--textures) no colours.
	// Either may be absent, but one present must be an array.
	const bool bHasColors = Object->TryGetArrayField(TEXT("colors"), Colors);
	const bool bHasChanges = Object->TryGetArrayField(TEXT("texture_changes"), Changes);
	if ((!bHasColors && Object->HasField(TEXT("colors"))) ||
		(!bHasChanges && Object->HasField(TEXT("texture_changes"))))
	{
		OutError = TEXT("the loot palette's colors or texture_changes is not an array");
		return false;
	}
	if (!bHasColors && !bHasChanges)
	{
		OutError = TEXT("the loot palette has neither colors nor texture_changes");
		return false;
	}
	if (bHasColors && (Colors->IsEmpty() || Colors->Num() > AC_PALETTE_MAX_COLORS))
	{
		OutError = FString::Printf(TEXT("the loot palette has %d colours (1..%d)"), Colors->Num(), AC_PALETTE_MAX_COLORS);
		return false;
	}
	FAcLootPalette Palette;
	if (bHasColors)
	{
		Palette.Colors.Reserve(Colors->Num());
		for (const TSharedPtr<FJsonValue>& Value : *Colors)
		{
			double Color = -1.0;
			if (!Value.IsValid() || !Value->TryGetNumber(Color) || Color < 0.0 || Color > MAX_uint32 ||
				Color != FMath::FloorToDouble(Color))
			{
				OutError = TEXT("a loot palette colour is not a 32-bit ARGB value");
				return false;
			}
			Palette.Colors.Add(static_cast<uint32>(Color));
		}
	}
	if (bHasChanges)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Changes)
		{
			const TSharedPtr<FJsonObject>* Change = nullptr;
			double Old = -1.0;
			double New = -1.0;
			if (!Value.IsValid() || !Value->TryGetObject(Change) || !(*Change)->TryGetNumberField(TEXT("old"), Old) ||
				!(*Change)->TryGetNumberField(TEXT("new"), New) || Old < 0.0 || Old > MAX_uint32 || New < 0.0 ||
				New > MAX_uint32 || Old != FMath::FloorToDouble(Old) || New != FMath::FloorToDouble(New))
			{
				OutError = TEXT("a texture change in the loot palette is not an old and a new texture id");
				return false;
			}
			// The game skips a change with either side unset (ApplyStaticItemRecolors).
			if (Old != 0.0 && New != 0.0)
			{
				Palette.TextureChanges.Add(static_cast<uint32>(Old), static_cast<uint32>(New));
			}
		}
	}
	int32 Template = INDEX_NONE;
	int32 Wcid = 0;
	double Shade = 0.0;
	FString Name;
	Object->TryGetNumberField(TEXT("palette_template"), Template);
	Object->TryGetNumberField(TEXT("wcid"), Wcid);
	Object->TryGetNumberField(TEXT("shade"), Shade);
	Object->TryGetStringField(TEXT("name"), Name);
	Palette.Description = bHasColors
		? FString::Printf(TEXT("palette %d of %s (wcid %d), shade %.17g"), Template, *Name, Wcid, Shade)
		: FString::Printf(TEXT("no palette, %s (wcid %d)"), *Name, Wcid);
	if (!Palette.TextureChanges.IsEmpty())
	{
		Palette.Description += FString::Printf(TEXT(", %d texture change(s)"), Palette.TextureChanges.Num());
	}
	OutPalette = MoveTemp(Palette);
	return true;
}

bool AcParseLootPaletteTemplates(const FString& Json, TArray<AcItemStudio::FPaletteChoice>& OutChoices, FString& OutError)
{
	TSharedPtr<FJsonObject> Object;
	const TArray<TSharedPtr<FJsonValue>>* Templates = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) || !Object.IsValid() ||
		!Object->TryGetArrayField(TEXT("templates"), Templates))
	{
		OutError = TEXT("the palette list is not a JSON object with templates");
		return false;
	}
	TArray<AcItemStudio::FPaletteChoice> Choices;
	for (const TSharedPtr<FJsonValue>& Value : *Templates)
	{
		const TSharedPtr<FJsonObject>* Template = nullptr;
		AcItemStudio::FPaletteChoice Choice;
		if (!Value.IsValid() || !Value->TryGetObject(Template) || !(*Template)->TryGetNumberField(TEXT("id"), Choice.Template) ||
			Choice.Template < 0)
		{
			OutError = TEXT("a palette template in the list has no id");
			return false;
		}
		(*Template)->TryGetStringField(TEXT("name"), Choice.Name);
		Choices.Add(MoveTemp(Choice));
	}
	OutChoices = MoveTemp(Choices);
	return true;
}

#if !UE_BUILD_SHIPPING
namespace
{
/** One run of loot_palette.py: its stdout, or why it failed. */
struct FAcLootPaletteRun
{
	bool bSucceeded = false;
	FString Output;
};
}

/**
 * The run of loot_palette.py with Arguments, started on the thread pool on the first call from the checkout's root
 * (where tools/, dat/ and out/ace-world/ live: the parent of the UE project). False with bOutPending while it runs;
 * once done, true with its stdout in OutOutput, or false with its error in OutOutput. A finished run is forgotten, so
 * the caller keeps what it needs.
 */
static bool AcRunLootPaletteScript(const FString& Arguments, FString& OutOutput, bool& bOutPending)
{
	check(IsInGameThread());
	static TMap<FString, TFuture<FAcLootPaletteRun>> Runs;
	TFuture<FAcLootPaletteRun>* Run = Runs.Find(Arguments);
	if (!Run)
	{
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
		const FString CommandLine = TEXT("-B -m tools.items.loot_palette ") + Arguments;
		Run = &Runs.Add(Arguments, Async(EAsyncExecution::ThreadPool, [CommandLine, Root]()
		{
			int32 ReturnCode = -1;
			FString StdOut;
			FString StdErr;
			FAcLootPaletteRun Result;
			if (!FPlatformProcess::ExecProcess(TEXT("python"), *CommandLine, &ReturnCode, &StdOut, &StdErr, *Root))
			{
				Result.Output = TEXT("could not start python for tools/items/loot_palette.py");
			}
			else if (ReturnCode != 0)
			{
				Result.Output = StdErr.TrimStartAndEnd();
				if (Result.Output.IsEmpty())
				{
					Result.Output = FString::Printf(TEXT("tools/items/loot_palette.py exited %d"), ReturnCode);
				}
			}
			else
			{
				Result.bSucceeded = true;
				Result.Output = MoveTemp(StdOut);
			}
			return Result;
		}));
	}
	if (!Run->IsReady())
	{
		bOutPending = true;
		return false;
	}
	FAcLootPaletteRun Result = Run->Get();
	Runs.Remove(Arguments);
	OutOutput = MoveTemp(Result.Output);
	return Result.bSucceeded;
}

/** The script's --wcid argument, or nothing for the default weenie. */
static FString AcWcidArgument(int32 Wcid)
{
	return Wcid > 0 ? FString::Printf(TEXT(" --wcid %d"), Wcid) : FString();
}
#endif

const FAcLootPalette* AcFindLootPalette(uint32 SetupId, const AcItemStudio::FOptions& Options, FString& OutError,
	bool& bOutPending)
{
	bOutPending = false;
#if UE_BUILD_SHIPPING
	OutError = TEXT("loot palettes compose from the checkout's tools, which a shipping build does not have");
	return nullptr;
#else
	static TMap<FString, TSharedRef<FAcLootPalette>> Palettes;
	// The shade at full precision: a shade near a band boundary rounded to six digits can pick the neighbouring
	// palette. The arguments key the cache.
	FString Arguments = Options.Palette == INDEX_NONE ? FString::Printf(TEXT("--setup 0x%08X --textures"), SetupId)
		: FString::Printf(TEXT("--setup 0x%08X --palette %d"), SetupId, Options.Palette);
	if (Options.Palette != INDEX_NONE && Options.Shade >= 0.0)
	{
		Arguments += FString::Printf(TEXT(" --shade %.17g"), Options.Shade);
	}
	Arguments += AcWcidArgument(Options.Wcid);
	if (const TSharedRef<FAcLootPalette>* Palette = Palettes.Find(Arguments))
	{
		return &Palette->Get();
	}
	FString Output;
	if (!AcRunLootPaletteScript(Arguments, Output, bOutPending))
	{
		OutError = bOutPending ? FString(Options.Palette == INDEX_NONE ? TEXT("listing the weenie's texture changes")
			: TEXT("composing the loot palette")) : Output;
		return nullptr;
	}
	TSharedRef<FAcLootPalette> Palette = MakeShared<FAcLootPalette>();
	if (!AcParseLootPalette(Output, *Palette, OutError))
	{
		return nullptr;
	}
	return &Palettes.Add(Arguments, Palette).Get();
#endif
}

const TArray<AcItemStudio::FPaletteChoice>* AcFindLootPaletteTemplates(uint32 SetupId, int32 Wcid, FString& OutError,
	bool& bOutPending)
{
	bOutPending = false;
#if UE_BUILD_SHIPPING
	OutError = TEXT("loot palettes compose from the checkout's tools, which a shipping build does not have");
	return nullptr;
#else
	static TMap<FString, TArray<AcItemStudio::FPaletteChoice>> Lists;
	const FString Arguments = FString::Printf(TEXT("--setup 0x%08X --list"), SetupId) + AcWcidArgument(Wcid);
	if (const TArray<AcItemStudio::FPaletteChoice>* Choices = Lists.Find(Arguments))
	{
		return Choices;
	}
	FString Output;
	TArray<AcItemStudio::FPaletteChoice> Choices;
	if (!AcRunLootPaletteScript(Arguments, Output, bOutPending))
	{
		OutError = bOutPending ? FString(TEXT("listing the loot palettes")) : Output;
		return nullptr;
	}
	if (!AcParseLootPaletteTemplates(Output, Choices, OutError))
	{
		return nullptr;
	}
	return &Lists.Add(Arguments, MoveTemp(Choices));
#endif
}

TMap<uint32, uint32> AcStudioTextures(uint32 SetupId, const AcItemStudio::FOptions& Options)
{
	if (AcStudioDrawsWeenie(Options))
	{
		FString Error;
		bool bPending = false;
		if (const FAcLootPalette* Palette = AcFindLootPalette(SetupId, Options, Error, bPending))
		{
			return Palette->TextureChanges;
		}
	}
	TMap<uint32, uint32> Textures;
	AcItemReplacement::FindMaterialTextures(Options.Item, Textures);
	return Textures;
}
