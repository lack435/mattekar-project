// The palette records a character's colours are composed from: index maps and default palettes, read by a worker ahead of
// need (PreparePaletteRecords) or on demand (the finds).
#include "AcRuntimeContentCacheDomain.h"

#include "AcCharacterReads.h"
#include "AcDomainProfile.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeSkeletalAssembly.h"

#include "Tasks/Task.h"

static TSharedPtr<FAcRuntimePaletteIndexMap> AcReadPaletteIndexMap(
	const FAcRuntimeContentArchive& Archive, uint32 SourceId, uint32 Variant)
{
	TArray<uint8> Payload;
	FString Error;
	FAcRuntimePaletteIndexMap Map;
	if (!Archive.Read(EAcRuntimeContentKind::PaletteIndex, SourceId, Variant, Payload, Error) ||
		!FAcRuntimePaletteIndexMap::Decode(Payload, Map, Error))
	{
		return nullptr;
	}
	return MakeShared<FAcRuntimePaletteIndexMap>(MoveTemp(Map));
}

static TSharedPtr<FAcRuntimeDefaultPalette> AcReadDefaultPalette(
	const FAcRuntimeContentArchive& Archive, uint32 BasePaletteId)
{
	TArray<uint8> Payload;
	FString Error;
	FAcRuntimeDefaultPalette Palette;
	if (!Archive.Read(EAcRuntimeContentKind::DefaultPalette, BasePaletteId, 0, Payload, Error) ||
		!FAcRuntimeDefaultPalette::Decode(Payload, BasePaletteId, Palette, Error))
	{
		return nullptr;
	}
	return MakeShared<FAcRuntimeDefaultPalette>(MoveTemp(Palette));
}

/** What one read found: a texture's index map and the palette it names, or a palette alone. Null for a record that is
 *  absent or damaged, as the finds cache it. */
struct FAcPaletteRecords
{
	TSharedPtr<FAcRuntimePaletteIndexMap> Map;
	uint32 PaletteId = 0;
	TSharedPtr<FAcRuntimeDefaultPalette> Palette;
};

struct UAcRuntimeContentCacheDomain::FPaletteRead
{
	/** The texture whose map it reads, or 0 and the palette. */
	uint32 Texture = 0;
	uint32 Palette = 0;
	UE::Tasks::TTask<FAcPaletteRecords> Task;
};

void UAcRuntimeContentCacheDomain::TakeFinishedPaletteReads()
{
	for (int32 Index = PaletteReads.Num() - 1; Index >= 0; --Index)
	{
		if (!PaletteReads[Index]->Task.IsCompleted())
		{
			continue;
		}
		// The finds' own bound on these caches.
		if (OverrideIndexMapCache.Num() >= 8192)
		{
			OverrideIndexMapCache.Reset();
		}
		if (DefaultPaletteCache.Num() >= 8192)
		{
			DefaultPaletteCache.Reset();
		}
		const FAcPaletteRecords& Found = PaletteReads[Index]->Task.GetResult();
		if (const uint32 Texture = PaletteReads[Index]->Texture)
		{
			OverrideIndexMapCache.FindOrAdd(MakeKey(Texture, 0), Found.Map);
		}
		if (Found.PaletteId != 0)
		{
			DefaultPaletteCache.FindOrAdd(Found.PaletteId, Found.Palette);
		}
		PaletteReads.RemoveAtSwap(Index);
	}
}

bool UAcRuntimeContentCacheDomain::PreparePaletteRecords(
	TConstArrayView<uint32> Textures, TConstArrayView<uint32> Palettes)
{
	check(IsInGameThread());
	if (bShuttingDown || !Archive)
	{
		return true;   // the finds answer without a read
	}
	TakeFinishedPaletteReads();
	bool bReady = true;
	// One task a record, so several workers share them.
	const auto Read = [this, &bReady](uint32 Texture, uint32 Palette)
	{
		bReady = false;
		if (PaletteReads.ContainsByPredicate([Texture, Palette](const TSharedPtr<FPaletteRead>& Running)
			{ return Running->Texture == Texture && Running->Palette == Palette; }))
		{
			return;
		}
		const TSharedRef<FPaletteRead> Next = MakeShared<FPaletteRead>();
		Next->Texture = Texture;
		Next->Palette = Palette;
		// Ahead of the world's streaming: a character waits for it.
		Next->Task = UE::Tasks::Launch(TEXT("AcPaletteRecord"), [Source = Archive.ToSharedRef(), Texture, Palette]
		{
			FAcPaletteRecords Found;
			Found.PaletteId = Palette;
			if (Texture != 0)
			{
				Found.Map = AcReadPaletteIndexMap(*Source, Texture, 0);
				Found.PaletteId = Found.Map ? Found.Map->BasePaletteId : 0;
			}
			if (Found.PaletteId != 0)
			{
				Found.Palette = AcReadDefaultPalette(*Source, Found.PaletteId);
			}
			return Found;
		}, UE::Tasks::ETaskPriority::High);
		AcCharacterReads::Add(Next->Task);
		PaletteReads.Add(Next);
	};
	for (const uint32 Texture : Textures)
	{
		if (Texture == 0 || OverrideIndexMapCache.Contains(MakeKey(Texture, 0)))
		{
			continue;
		}
		if (!Archive->Contains(EAcRuntimeContentKind::PaletteIndex, Texture, 0))
		{
			OverrideIndexMapCache.Add(MakeKey(Texture, 0), nullptr);   // an unpaletted texture has nothing to read
			continue;
		}
		Read(Texture, 0);
	}
	for (const uint32 Palette : Palettes)
	{
		if (Palette != 0 && !DefaultPaletteCache.Contains(Palette))
		{
			Read(0, Palette);
		}
	}
	return bReady;
}

const FAcRuntimePaletteIndexMap* UAcRuntimeContentCacheDomain::FindRuntimePaletteIndexMap(
	uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	const uint64 Key = MakeKey(SourceId, Variant);
	if (const TSharedPtr<FAcRuntimePaletteIndexMap>* Cached = OverrideIndexMapCache.Find(Key))
	{
		return Cached->Get();   // may be null: a previously checked-absent record
	}
	// Bound the decode cache like the compose MID caches: each entry roots a decoded index buffer, so an
	// unbounded cache (a world of distinct override textures) would grow without end. Drop it wholesale on
	// overflow -- the maps re-read from the still-mounted archive on the next lookup -- rather than leak.
	if (OverrideIndexMapCache.Num() >= 8192)
	{
		OverrideIndexMapCache.Reset();
	}
	AcDomainProfile::FStep Step(TEXT("palette map"));
	TSharedPtr<FAcRuntimePaletteIndexMap> Decoded;
	if (Archive.IsValid())
	{
		Decoded = AcReadPaletteIndexMap(*Archive, SourceId, Variant);
	}
	OverrideIndexMapCache.Add(Key, Decoded);   // cache even absence (null) so a miss is not re-read
	return Decoded.Get();
}

const FAcRuntimeDefaultPalette* UAcRuntimeContentCacheDomain::FindRuntimeDefaultPalette(
	uint32 BasePaletteId)
{
	check(IsInGameThread());
	if (const TSharedPtr<FAcRuntimeDefaultPalette>* Cached = DefaultPaletteCache.Find(BasePaletteId))
	{
		return Cached->Get();   // may be null: a previously checked-absent record
	}
	// Bound the decode cache like the override index-map cache: each entry roots a decoded colour ramp.
	// Drop it wholesale on overflow -- the ramps re-read from the still-mounted archive -- rather than leak.
	if (DefaultPaletteCache.Num() >= 8192)
	{
		DefaultPaletteCache.Reset();
	}
	AcDomainProfile::FStep Step(TEXT("default palette"));
	TSharedPtr<FAcRuntimeDefaultPalette> Decoded;
	if (Archive.IsValid())
	{
		Decoded = AcReadDefaultPalette(*Archive, BasePaletteId);
	}
	DefaultPaletteCache.Add(BasePaletteId, Decoded);   // cache even absence (null) so a miss is not re-read
	return Decoded.Get();
}
