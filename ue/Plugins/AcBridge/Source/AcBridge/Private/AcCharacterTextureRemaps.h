#pragma once

#include "AcCore/AcCreateObject.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Templates/TypeHash.h"
#include "ac_bridge_protocol.h"

// The native ObjDesc is authoritative by part. The stock bridge supplies the
// older per-object bindings. Both use the same material creation path.
class FAcCharacterTextureRemaps final
{
public:
	FAcCharacterTextureRemaps(const AcBridgeFrame& InFrame, const TArray<int32>* InLegacyIndices,
		TConstArrayView<AcCore::FTextureMapChange> InPartChanges)
		: Frame(&InFrame), LegacyIndices(InLegacyIndices), PartChanges(InPartChanges)
	{
	}

	FAcCharacterTextureRemaps(const TMap<uint32, uint32>* InLegacyTargets,
		TConstArrayView<AcCore::FTextureMapChange> InPartChanges)
		: LegacyTargets(InLegacyTargets), PartChanges(InPartChanges)
	{
	}

	bool HasPartChanges() const { return !PartChanges.IsEmpty(); }

	template <typename VisitorType>
	void ForEach(const VisitorType& Visit) const
	{
		if (!PartChanges.IsEmpty())
		{
			for (const AcCore::FTextureMapChange& Change : PartChanges)
			{
				Visit(Change.PartIndex, Change.OldTextureId, Change.NewTextureId);
			}
		}
		else if (LegacyIndices)
		{
			for (const int32 Index : *LegacyIndices)
			{
				const AcTextureOverride& Change = Frame->overrides[Index];
				Visit(INDEX_NONE, Change.old_tex, Change.new_tex);
			}
		}
		else if (LegacyTargets)
		{
			for (const TPair<uint32, uint32>& Change : *LegacyTargets)
			{
				Visit(INDEX_NONE, Change.Key, Change.Value);
			}
		}
	}

	uint32 FindTarget(int32 Part, uint32 Source) const
	{
		if (!Source)
		{
			return 0;
		}
		if (!PartChanges.IsEmpty())
		{
			for (const AcCore::FTextureMapChange& Change : PartChanges)
			{
				if (Change.PartIndex == Part && Change.OldTextureId == Source)
				{
					return Change.NewTextureId;
				}
			}
			return 0;
		}
		else if (LegacyIndices)
		{
			for (int32 Index = LegacyIndices->Num() - 1; Index >= 0; --Index)
			{
				const AcTextureOverride& Change = Frame->overrides[(*LegacyIndices)[Index]];
				if (Change.old_tex == Source && Change.new_tex)
				{
					return Change.new_tex;
				}
			}
		}
		return LegacyTargets ? LegacyTargets->FindRef(Source) : 0;
	}

	TMap<uint32, uint32> BuildPartTargets(int32 Part) const
	{
		TMap<uint32, uint32> Targets;
		ForEach([&](int32 RowPart, uint32 Source, uint32 Target)
		{
			if ((RowPart == INDEX_NONE || RowPart == Part) && Source && Target)
			{
				if (RowPart == INDEX_NONE || !Targets.Contains(Source))
				{
					Targets.Add(Source, Target);
				}
			}
		});
		return Targets;
	}

	static uint32 PartSignature(TConstArrayView<AcCore::FTextureMapChange> Changes, uint32 Seed)
	{
		for (const AcCore::FTextureMapChange& Change : Changes)
		{
			Seed = HashCombine(Seed, GetTypeHash(Change.PartIndex));
			Seed = HashCombine(Seed, GetTypeHash(Change.OldTextureId));
			Seed = HashCombine(Seed, GetTypeHash(Change.NewTextureId));
		}
		return Seed;
	}

private:
	const AcBridgeFrame* Frame = nullptr;
	const TArray<int32>* LegacyIndices = nullptr;
	const TMap<uint32, uint32>* LegacyTargets = nullptr;
	TConstArrayView<AcCore::FTextureMapChange> PartChanges;
};
