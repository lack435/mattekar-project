#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/** olthoi_wide_room_cache.pack_record with olthoi_room_kit.saved_pieces and lights: one owner as an ACOF record. */
namespace AcOlthoiWideRoomGenerator
{
	/** A packed owner: the ACOF-shaped record and each generated piece's encode_levels bytes. */
	struct FPackedRecord
	{
		TSharedPtr<FJsonObject> Record;
		TMap<const FJsonObject*, TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>> Levels;
	};
	bool PackRecord(const FOwner& Owner, const FFitInputs& Inputs, FPackedRecord& OutPacked, FString& OutError);
	/** olthoi_bridge_hall.pack: a bridge-hall owner, its gill lights moved to the junction emitter when it has one. */
	bool PackBridgeRecord(const FOwner& Owner, const FFitInputs& Inputs, FPackedRecord& OutPacked, FString& OutError);
	/** olthoi_gallery_route_cache.add_routes' template record: the owner's saved pieces, its route spines and lights. */
	bool PackRouteRecord(const FOwner& Owner, const FFitInputs& Inputs, FPackedRecord& OutPacked, FString& OutError);
	/**
	 * A shallow copy (Python's dict(x)) with a string set of its own. FJsonObject's copy constructor shares the
	 * source's key set, which is not thread-safe: setting a field on a copy of a shared recipe or session object
	 * while another worker does the same corrupts it.
	 */
	TSharedPtr<FJsonObject> CopyObject(const FJsonObject& Source);
}
