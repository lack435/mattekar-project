#include "AcMeshManifestLoader.h"

#include "AcBridgeLog.h"
#include "Util/AcManifest.h" // AcUtil::AcClassicRuntimeManifestPath
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

void AcAssetLibraryPrivate::LoadEnvCellShapeSlotManifest(TMap<uint32, TMap<FName, int32>>& OutEnvCellShapeSlots,
	TMap<uint32, TSet<int32>>& OutWrappedSlots)
{
	const FString Path = AcUtil::AcClassicRuntimeManifestPath(TEXT("envcell_shapes.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcAssets, Log, TEXT("no envcell slot map at %s; cells keep baked slot materials"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
	const TSharedPtr<FJsonObject>* Shapes = nullptr;
	if (!FJsonSerializer::Deserialize(R, Root) || !Root.IsValid() || !Root->TryGetObjectField(TEXT("shapes"), Shapes))
	{
		UE_LOG(LogAcAssets, Warning, TEXT("failed to parse envcell slot map %s (no 'shapes')"), *Path);
		return;
	}
	int32 LegacyArrayShapes = 0;
	const TSharedPtr<FJsonObject>* WrappedShapes = nullptr;
	Root->TryGetObjectField(TEXT("wrapped_slots"), WrappedShapes);
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Shapes)->Values)
	{
		FString Key = Pair.Key; Key.RemoveFromStart(TEXT("0x")); // "0xEEEECCCC" shape key
		const uint32 ShapeKey = static_cast<uint32>(FCString::Strtoui64(*Key, nullptr, 16));
		// A legacy primitive-order INDEX ARRAY here (pre name-keying) would mistexture cells silently.
		// Reject it loudly and skip -- re-export with the current datpipe (envcell_shapes.json is
		// now { "surface_0x..": index } per shape).
		if (ShapeKey == 0 || Pair.Value->Type != EJson::Object)
		{
			if (Pair.Value->Type == EJson::Array) { ++LegacyArrayShapes; }
			continue;
		}
		const TSharedPtr<FJsonObject>& SlotObj = Pair.Value->AsObject();
		TMap<FName, int32>& Slots = OutEnvCellShapeSlots.Add(ShapeKey);
		Slots.Reserve(SlotObj->Values.Num());
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Slot : SlotObj->Values)
		{
			Slots.Add(FName(*Slot.Key), static_cast<int32>(Slot.Value->AsNumber()));
		}
		const TArray<TSharedPtr<FJsonValue>>* Wrapped = nullptr;
		if (WrappedShapes && (*WrappedShapes)->TryGetArrayField(Pair.Key, Wrapped))
		{
			TSet<int32> Indices;
			bool bValid = true;
			for (const TSharedPtr<FJsonValue>& Entry : *Wrapped)
			{
				int32 Index = 0;
				if (!Entry->TryGetNumber(Index) || Index < 0)
				{
					bValid = false;
					break;
				}
				Indices.Add(Index);
			}
			if (bValid)
			{
				OutWrappedSlots.Add(ShapeKey, MoveTemp(Indices));
			}
		}
	}
	if (LegacyArrayShapes > 0)
	{
		UE_LOG(LogAcAssets, Error,
			TEXT("envcell slot map %s is the LEGACY primitive-order index format (%d shapes); dungeon ")
			TEXT("tilesets will be wrong. Re-run datpipe export-envcells and re-import the manifest."),
			*Path, LegacyArrayShapes);
	}
	UE_LOG(LogAcAssets, Log, TEXT("loaded slot maps for %d envcell shapes"), OutEnvCellShapeSlots.Num());
}
