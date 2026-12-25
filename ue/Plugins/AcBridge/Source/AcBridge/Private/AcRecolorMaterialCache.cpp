#include "AcRecolorMaterialCache.h"

#include "AcRuntimeTexture.h"
#include "AcTextureBorderClamp.h"
#include "Components/MeshComponent.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/OutputDevice.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

CSV_DEFINE_CATEGORY(AcRecolor, true);

static TAutoConsoleVariable<int32> CVarRecolorBudgetMegabytes(TEXT("ac.Recolor.BudgetMB"), 160,
	TEXT("Megabytes of recoloured original textures kept before the longest unworn are let go. Applies live."));
static TAutoConsoleVariable<float> CVarRecolorIdleSeconds(TEXT("ac.Recolor.IdleSeconds"), 300.0f,
	TEXT("Seconds a recoloured texture stays after nothing wears it, whatever the budget. Applies live."));

static constexpr double SweepIntervalSeconds = 10.0;
static constexpr int32 SweepEntriesPerTick = 64;
// Past this many materials all are let go at once; the meshes wearing them keep theirs.
static constexpr int32 MaxEntries = 16384;

static int64 GetTextureBytes(const UTexture2D& Texture)
{
	return static_cast<int64>(Texture.GetSizeX()) * Texture.GetSizeY() * sizeof(FColor);
}

void UAcRecolorMaterialCache::NoteWearer(FEntry& Entry, UMeshComponent& Wearer)
{
	Entry.Wearers.AddUnique(&Wearer);
	Entry.LastWornSeconds = FPlatformTime::Seconds();
}

bool UAcRecolorMaterialCache::Find(EKind Kind, uint64 Key, UMeshComponent& Wearer, UMaterialInstanceDynamic*& OutMaterial)
{
	OutMaterial = nullptr;
	FEntry* Entry = Entries.Find(FKey(Kind, Key));
	if (!Entry)
	{
		return false;
	}
	if (Entry->bFailed)
	{
		return true;
	}
	OutMaterial = Entry->Material.Get();
	if (!OutMaterial)
	{
		return false;
	}
	Entry->Held = OutMaterial;
	NoteWearer(*Entry, Wearer);
	return true;
}

void UAcRecolorMaterialCache::Add(EKind Kind, uint64 Key, UMeshComponent& Wearer, UMaterialInstanceDynamic* Material,
	const UTexture2D* Texture)
{
	if (Entries.Num() >= MaxEntries)
	{
		Entries.Reset();
		SweepKeys.Reset();
	}
	FEntry& Entry = Entries.Add(FKey(Kind, Key), FEntry());
	Entry.Held = Material;
	Entry.Material = Material;
	Entry.Texture = Texture;
	Entry.bFailed = !Material;
	NoteWearer(Entry, Wearer);
}

UTexture2D* UAcRecolorMaterialCache::FindOrCreateTexture(int32 Width, int32 Height, TConstArrayView<FColor> Pixels,
	const FAcTextureBorderClamp& BorderClamp)
{
	if (Width <= 0 || Height <= 0 || Pixels.Num() != static_cast<int64>(Width) * Height)
	{
		return nullptr;
	}
	// The 128-bit hash stands for the pixels: keeping them to compare again would hold a second copy of every texture
	// in RAM, which #4807 removed.
	FTextureKey Key{};
	{
		CSV_SCOPED_TIMING_STAT(AcRecolor, HashPixels);
		Key = FTextureKey{FXxHash128::HashBuffer(Pixels.GetData(), Pixels.NumBytes()), Width, Height, BorderClamp.GetKey()};
	}
	if (UTexture2D* Shared = Textures.FindRef(Key).Get())
	{
		SharedBytes += GetTextureBytes(*Shared);
		return Shared;
	}
	CSV_SCOPED_TIMING_STAT(AcRecolor, CreateTexture);
	UTexture2D* Texture = FAcRuntimeTexture::CreatePixels(Width, Height, Pixels, BorderClamp);
	if (Texture)
	{
		Textures.Add(Key, Texture);
	}
	return Texture;
}

void UAcRecolorMaterialCache::UpdateWorn(FEntry& Entry, double NowSeconds)
{
	const UMaterialInstanceDynamic* Material = Entry.Material.Get();
	Entry.Wearers.RemoveAllSwap([Material](const TWeakObjectPtr<UMeshComponent>& Wearer)
	{
		const UMeshComponent* Component = Wearer.Get();
		return !Material || !Component || !Component->IsRegistered() || !Component->OverrideMaterials.Contains(Material);
	});
	if (!Entry.Wearers.IsEmpty())
	{
		Entry.LastWornSeconds = NowSeconds;
	}
}

void UAcRecolorMaterialCache::Tick(double NowSeconds)
{
	check(IsInGameThread());
	if (SweepKeys.IsEmpty())
	{
		if (NowSeconds < NextSweepSeconds || Entries.IsEmpty())
		{
			return;
		}
		Entries.GenerateKeyArray(SweepKeys);
	}
	for (int32 Count = 0; Count < SweepEntriesPerTick && !SweepKeys.IsEmpty(); ++Count)
	{
		if (FEntry* Entry = Entries.Find(SweepKeys.Pop(EAllowShrinking::No)))
		{
			UpdateWorn(*Entry, NowSeconds);
		}
	}
	if (SweepKeys.IsEmpty())
	{
		LetGo(NowSeconds, static_cast<int64>(CVarRecolorBudgetMegabytes.GetValueOnGameThread()) << 20,
			CVarRecolorIdleSeconds.GetValueOnGameThread());
		NextSweepSeconds = NowSeconds + SweepIntervalSeconds;
	}
}

void UAcRecolorMaterialCache::Trim(double NowSeconds, int64 BudgetBytes, double IdleSeconds)
{
	SweepKeys.Reset();
	for (TPair<FKey, FEntry>& Pair : Entries)
	{
		UpdateWorn(Pair.Value, NowSeconds);
	}
	LetGo(NowSeconds, BudgetBytes, IdleSeconds);
}

void UAcRecolorMaterialCache::LetGo(double NowSeconds, int64 BudgetBytes, double IdleSeconds)
{
	int64 HeldBytes = 0;
	TMap<const UTexture2D*, int32> HeldBy;
	TArray<FEntry*> Idle;
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		FEntry& Entry = It->Value;
		if (!Entry.bFailed && !Entry.Material.IsValid())
		{
			It.RemoveCurrent();
			continue;
		}
		if (!Entry.Held)
		{
			continue;
		}
		if (const UTexture2D* Texture = Entry.Texture.Get(); Texture && ++HeldBy.FindOrAdd(Texture) == 1)
		{
			HeldBytes += GetTextureBytes(*Texture);
		}
		if (Entry.Wearers.IsEmpty() && NowSeconds - Entry.LastWornSeconds >= IdleSeconds)
		{
			Idle.Add(&Entry);
		}
	}
	Idle.Sort([](const FEntry& A, const FEntry& B) { return A.LastWornSeconds < B.LastWornSeconds; });
	for (FEntry* Entry : Idle)
	{
		if (HeldBytes <= BudgetBytes)
		{
			break;
		}
		Entry->Held = nullptr;
		if (const UTexture2D* Texture = Entry->Texture.Get(); Texture && --HeldBy.FindChecked(Texture) == 0)
		{
			HeldBytes -= GetTextureBytes(*Texture);
		}
	}
	for (auto It = Textures.CreateIterator(); It; ++It)
	{
		if (!It->Value.IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

void UAcRecolorMaterialCache::Reset()
{
	Entries.Reset();
	Textures.Reset();
	SweepKeys.Reset();
	SharedBytes = 0;
}

UAcRecolorMaterialCache::FStats UAcRecolorMaterialCache::GetStats() const
{
	FStats Stats;
	Stats.SharedBytes = SharedBytes;
	for (const TPair<FKey, FEntry>& Pair : Entries)
	{
		Stats.Materials += Pair.Value.Material.IsValid() ? 1 : 0;
	}
	for (const TPair<FTextureKey, TWeakObjectPtr<UTexture2D>>& Pair : Textures)
	{
		if (const UTexture2D* Texture = Pair.Value.Get())
		{
			++Stats.Textures;
			Stats.TextureBytes += GetTextureBytes(*Texture);
		}
	}
	return Stats;
}

void UAcRecolorMaterialCache::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UAcRecolorMaterialCache& This = *CastChecked<UAcRecolorMaterialCache>(InThis);
	for (TPair<FKey, FEntry>& Pair : This.Entries)
	{
		Collector.AddReferencedObject(Pair.Value.Held, &This);
	}
	Super::AddReferencedObjects(InThis, Collector);
}

static FAutoConsoleCommandWithOutputDevice GAcRecolorStatus(TEXT("ac.Recolor.Status"),
	TEXT("Print how many recolour materials and textures are alive, and what sharing has saved building."),
	FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Ar)
	{
		for (TObjectIterator<UAcRecolorMaterialCache> It; It; ++It)
		{
			if (It->HasAnyFlags(RF_ClassDefaultObject))
			{
				continue;
			}
			const UAcRecolorMaterialCache::FStats Stats = It->GetStats();
			Ar.Logf(TEXT("[recolor] %d materials, %d textures, %.1f MB; sharing saved %.1f MB"),
				Stats.Materials, Stats.Textures, Stats.TextureBytes / 1048576.0, Stats.SharedBytes / 1048576.0);
		}
	}));
