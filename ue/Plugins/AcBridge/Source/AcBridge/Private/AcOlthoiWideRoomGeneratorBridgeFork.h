#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * ue/SourceArt/.../IncunabulaBridge/fit_bridge.py (#4432): the authored wall plates, pier crowns, gill
 * carriers and swept shell blades of one Vault bridge fork, fitted to its surveyed bays, with the shell
 * plates of scutes.py and the blade section of mantle.py. Python raises ValueError where these return
 * false; the bake then skips the whole hall.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** The open-sided span finish of the bridge hall (olthoi_bridge_hall.SIDE). */
	inline constexpr uint32 BridgeSideFinish = 0x080004C8;

	/** owners_for's row kind: a ceiling lid, an open-sided span or a solid landing. */
	enum class EBridgeKind : uint8 { Roof, Span, Landing };

	/** One owners_for row with its kind. */
	struct FBridgeRow
	{
		const FRow* Row = nullptr;
		EBridgeKind Kind = EBridgeKind::Landing;
	};
	const FBridgeRow* FindBridgeRow(TConstArrayView<FBridgeRow> Rows, uint32 Cell);

	/** owners_for's carriers[seed, span]: a fork's crown route over one of its spans. */
	struct FBridgeCarrier
	{
		uint32 Seed = 0;
		uint32 Span = 0;
		TArray<FHit> Hits;
	};
	const FBridgeCarrier* FindCarrier(TConstArrayView<FBridgeCarrier> Carriers, uint32 Seed, uint32 Span);

	/** A Python dict of cell -> cell, in insertion order. */
	using FCellPairs = TArray<TPair<uint32, uint32>>;
	const uint32* FindPair(const FCellPairs& Pairs, uint32 Key);

	/** fit_bridge.WORLD. */
	FFrame BridgeWorld();
	/** fit_bridge.pos: the row's origin in landblock centimetres. */
	FVector BridgePos(const FRow& Row);
	/** fit_bridge.path: the section curve through Controls at about 11 cm stations. */
	bool BridgePath(TConstArrayView<FVector> Controls, TArray<FVector>& OutPoints, FString& OutError);
	/** fit_bridge.organ: a light organ seated at Point, facing Normal, on Owner. */
	void BridgeOrgan(FOwner& Owner, const FVector& Point, const FVector& Normal, double Scale, double Power, double Reach,
		const FVector& Colour, double Offset);
	/** fit.describe([row]), the open-sided span finish read as wall when bMapSide. */
	bool DescribeBridgeRow(const FRow& Row, bool bMapSide, TArray<FPatch>& OutPatches, FString& OutError);
	/** fit_bridge.skin: relief and shell plates on the non-roof rows; only the Only cells (all when null) are dressed. */
	bool SkinBridge(FOwners& Owners, TConstArrayView<FBridgeRow> Rows, const FVector& Corner, const FFitInputs& Inputs,
		const TSet<uint32>* Only, FString& OutError);
	/**
	 * fit_bridge.fit_fork: Rows are the fork's rows in cell order; Lids, Bottoms and Ends the dicts owners_for
	 * builds. Each crown route lands in Carriers; OutFitted holds the owners the fork dressed, in Rows' order.
	 */
	bool FitBridgeFork(TConstArrayView<FBridgeRow> Rows, uint32 Seed, TConstArrayView<uint32> Spans, const FCellPairs& Lids,
		const FCellPairs& Bottoms, const FCellPairs& Ends, bool bFullCorner, TArray<FBridgeCarrier>& Carriers, const FFitInputs& Inputs,
		FOwners& OutFitted, FString& OutError);
}
