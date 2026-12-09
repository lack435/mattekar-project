// Developer console command that dumps the running native session's published world, vitals,
// combat stance, inventory and external-container state as JSON for retail-vs-native diffs (#7574).

#include "AcNativeConsoleCommands.h"

#if !UE_BUILD_SHIPPING
#include "AcLobbyDomain.h"
#include "AcNativeSpellbook.h"
#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/UniquePtr.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static FString AcFormatHex32(uint32 Value)
{
	return FString::Printf(TEXT("0x%08X"), Value);
}

static double AcRoundNumber(double Value, double Scale)
{
	return FMath::IsFinite(Value) ? FMath::RoundToDouble(Value * Scale) / Scale : 0.0;
}

static TArray<TSharedPtr<FJsonValue>> AcMakeVec3Array(const AcVec3& Value)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	Out.Reserve(3);
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.x, 1000.0)));
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.y, 1000.0)));
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.z, 1000.0)));
	return Out;
}

static TArray<TSharedPtr<FJsonValue>> AcMakeQuatArray(const AcQuat& Value)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	Out.Reserve(4);
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.w, 10000.0)));
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.x, 10000.0)));
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.y, 10000.0)));
	Out.Add(MakeShared<FJsonValueNumber>(AcRoundNumber(Value.z, 10000.0)));
	return Out;
}

static FString AcDecodeUtf8Fixed(const char* Text, int32 MaxLen)
{
	int32 Length = 0;
	while (Length < MaxLen && Text[Length] != '\0')
	{
		++Length;
	}
	if (Length <= 0)
	{
		return FString();
	}
	const FUTF8ToTCHAR Converter(Text, Length);
	return FString(Converter.Length(), Converter.Get());
}

static TSharedRef<FJsonObject> AcSerializeVitalPair(const AcVitalPair& Pair)
{
	TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetNumberField(TEXT("current"), static_cast<double>(Pair.current));
	Obj->SetNumberField(TEXT("max"), static_cast<double>(Pair.max));
	return Obj;
}

static TSharedRef<FJsonObject> AcSerializeInventoryNode(const AcInventoryNode& Node)
{
	TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetStringField(TEXT("iid"), AcFormatHex32(Node.iid));
	Obj->SetNumberField(TEXT("wcid"), static_cast<double>(Node.wcid));
	Obj->SetStringField(TEXT("name"), AcDecodeUtf8Fixed(Node.name, AC_INVENTORY_NAME_MAX));
	Obj->SetStringField(TEXT("parent_iid"), AcFormatHex32(Node.parent_iid));
	Obj->SetNumberField(TEXT("parent_kind"), static_cast<double>(Node.parent_kind));
	Obj->SetNumberField(TEXT("slot_kind"), static_cast<double>(Node.slot_kind));
	Obj->SetNumberField(TEXT("ordinal"), static_cast<double>(Node.ordinal));
	Obj->SetNumberField(TEXT("depth"), static_cast<double>(Node.depth));
	Obj->SetStringField(TEXT("item_type"), AcFormatHex32(Node.item_type));
	Obj->SetBoolField(TEXT("wielded"), Node.wielded != 0u);
	Obj->SetStringField(TEXT("valid_wield_locations"), AcFormatHex32(Node.valid_wield_locations));
	Obj->SetStringField(TEXT("current_wield_location"), AcFormatHex32(Node.current_wield_location));
	Obj->SetNumberField(TEXT("stack_size"), static_cast<double>(Node.stack_size));
	Obj->SetNumberField(TEXT("max_stack_size"), static_cast<double>(Node.max_stack_size));
	Obj->SetNumberField(TEXT("base_burden"), static_cast<double>(Node.base_burden));
	Obj->SetNumberField(TEXT("base_value"), static_cast<double>(Node.base_value));
	return Obj;
}

static void AcDumpNativeState(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
{
	UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
	if (!Lobby || !Lobby->IsNativeBackend())
	{
		AcReportNativeResult(Output, false, TEXT("ac.Native.DumpState: refused (needs a native session)"));
		return;
	}

	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcNameplateFrame> Nameplates = MakeUnique<AcNameplateFrame>();
	TUniquePtr<AcAttachmentFrame> Attachments = MakeUnique<AcAttachmentFrame>();
	uint16 TeleportStamp = 0;
	const uint32 Epoch = Lobby->CopyNativeWorldFrame(
		*Frame, TeleportStamp, Nameplates.Get(), nullptr, nullptr, Attachments.Get(), nullptr, nullptr);
	if (Epoch == 0u)
	{
		AcReportNativeResult(Output, false, TEXT("ac.Native.DumpState: unavailable (not in world)"));
		return;
	}

	TMap<uint32, FString> NameById;
	const uint32 NameplateCount = FMath::Min<uint32>(Nameplates->count, AC_NAMEPLATE_MAX_ENTRIES);
	for (uint32 Index = 0; Index < NameplateCount; ++Index)
	{
		const AcNameplateEntry& Entry = Nameplates->entries[Index];
		if ((Entry.flags & AC_NAMEPLATE_NAME_VALID) != 0u)
		{
			NameById.Add(Entry.object_id, AcDecodeUtf8Fixed(Entry.name, AC_NAMEPLATE_NAME_MAX));
		}
	}

	TMap<uint32, const AcObjectAttachment*> AttachmentByChild;
	const uint32 AttachmentCount = FMath::Min<uint32>(Attachments->count, AC_ATTACHMENT_MAX_RECORDS);
	for (uint32 Index = 0; Index < AttachmentCount; ++Index)
	{
		const AcObjectAttachment& Record = Attachments->records[Index];
		AttachmentByChild.Add(Record.object_id, &Record);
	}

	AcVitals Vitals{};
	const bool bHasVitals = Lobby->CopyNativeVitals(Vitals);

	uint32 CombatRevision = 0;
	uint32 CombatMode = 0;
	AcCombatBar CombatBar{};
	FAcNativeSpellFavorites Favorites;
	const bool bHasCombatBar = Lobby->ReadNativeCombatBar(CombatRevision, CombatMode, CombatBar, Favorites);

	TUniquePtr<AcInventorySnapshot> Inventory = MakeUnique<AcInventorySnapshot>();
	uint32 InventoryRevision = 0;
	const bool bHasInventory = Lobby->CopyNativeInventory(InventoryRevision, *Inventory);

	TUniquePtr<AcExternalContainerSnapshot> External = MakeUnique<AcExternalContainerSnapshot>();
	uint32 ExternalRevision = 0;
	const bool bHasExternal = Lobby->CopyNativeExternalContainer(ExternalRevision, *External);

	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema"), 1);
	Root->SetStringField(TEXT("backend"), TEXT("native"));
	Root->SetNumberField(TEXT("frame_index"), static_cast<double>(Frame->header.frame_index));

	const uint32 PlayerId = Frame->header.player_object_id;
	const AcObject* PlayerObject = nullptr;
	const uint32 ObjectCount = FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);

	TSharedRef<FJsonObject> ObjectsJson = MakeShared<FJsonObject>();
	for (uint32 Index = 0; Index < ObjectCount; ++Index)
	{
		const AcObject& Object = Frame->objects[Index];
		if (Object.object_id == PlayerId)
		{
			PlayerObject = &Object;
		}
		TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		const FString IdHex = AcFormatHex32(Object.object_id);
		Row->SetStringField(TEXT("id"), IdHex);
		const FString* KnownName = NameById.Find(Object.object_id);
		Row->SetStringField(TEXT("name"), KnownName ? *KnownName : FString());
		Row->SetNumberField(TEXT("flags"), static_cast<double>(Object.flags));
		Row->SetNumberField(TEXT("setup_id"), static_cast<double>(Object.setup_id));
		Row->SetNumberField(TEXT("weenie_class_id"), static_cast<double>(Object.weenie_class_id));
		Row->SetStringField(TEXT("cell"), AcFormatHex32(Object.cell_id));
		Row->SetArrayField(TEXT("pos"), AcMakeVec3Array(Object.origin));
		Row->SetArrayField(TEXT("rot"), AcMakeQuatArray(Object.rotation));
		Row->SetNumberField(TEXT("scale"), AcRoundNumber(Object.scale, 1000.0));
		Row->SetNumberField(TEXT("placement_id"), static_cast<double>(Object.placement_id));
		Row->SetNumberField(TEXT("anim_state"), static_cast<double>(Object.anim_state));
		if (const AcObjectAttachment* const* Attached = AttachmentByChild.Find(Object.object_id))
		{
			const AcObjectAttachment& Record = **Attached;
			TSharedRef<FJsonObject> AttachObj = MakeShared<FJsonObject>();
			AttachObj->SetStringField(TEXT("parent_id"), AcFormatHex32(Record.parent_id));
			AttachObj->SetNumberField(TEXT("parent_part"), static_cast<double>(Record.parent_part));
			AttachObj->SetNumberField(TEXT("location_id"), static_cast<double>(Record.location_id));
			AttachObj->SetArrayField(TEXT("origin"), AcMakeVec3Array(Record.origin));
			AttachObj->SetArrayField(TEXT("rotation"), AcMakeQuatArray(Record.rotation));
			Row->SetObjectField(TEXT("attached_to"), AttachObj);
		}
		else
		{
			Row->SetField(TEXT("attached_to"), MakeShared<FJsonValueNull>());
		}
		ObjectsJson->SetObjectField(IdHex, Row);
	}

	TSharedRef<FJsonObject> PlayerJson = MakeShared<FJsonObject>();
	PlayerJson->SetStringField(TEXT("object_id"), AcFormatHex32(PlayerId));
	if (PlayerObject)
	{
		PlayerJson->SetStringField(TEXT("cell"), AcFormatHex32(PlayerObject->cell_id));
		PlayerJson->SetArrayField(TEXT("pos"), AcMakeVec3Array(PlayerObject->origin));
		PlayerJson->SetArrayField(TEXT("rot"), AcMakeQuatArray(PlayerObject->rotation));
	}
	else
	{
		PlayerJson->SetStringField(TEXT("cell"), AcFormatHex32(0u));
		PlayerJson->SetArrayField(TEXT("pos"), AcMakeVec3Array(AcVec3{0.0f, 0.0f, 0.0f}));
		PlayerJson->SetArrayField(TEXT("rot"), AcMakeQuatArray(AcQuat{1.0f, 0.0f, 0.0f, 0.0f}));
	}
	PlayerJson->SetNumberField(TEXT("combat_mode"), static_cast<double>(bHasCombatBar ? CombatMode : 0u));

	TSharedRef<FJsonObject> VitalsJson = MakeShared<FJsonObject>();
	const bool bVitalsValid = bHasVitals && ((Vitals.flags & AC_VITALS_VALID) != 0u);
	VitalsJson->SetBoolField(TEXT("valid"), bVitalsValid);
	VitalsJson->SetStringField(TEXT("player_object_id"), AcFormatHex32(bHasVitals ? Vitals.player_iid : 0u));
	VitalsJson->SetObjectField(TEXT("health"), AcSerializeVitalPair(Vitals.health));
	VitalsJson->SetObjectField(TEXT("stamina"), AcSerializeVitalPair(Vitals.stamina));
	VitalsJson->SetObjectField(TEXT("mana"), AcSerializeVitalPair(Vitals.mana));
	PlayerJson->SetObjectField(TEXT("vitals"), VitalsJson);

	const bool bInventoryValid = bHasInventory && ((Inventory->header.flags & 1u) != 0u);
	const bool bInventoryComplete = bHasInventory && ((Inventory->header.flags & 2u) != 0u);
	TSharedRef<FJsonObject> BurdenJson = MakeShared<FJsonObject>();
	BurdenJson->SetBoolField(TEXT("valid"), bInventoryValid);
	BurdenJson->SetNumberField(TEXT("current"), static_cast<double>(bInventoryValid ? Inventory->header.current_burden : 0u));
	BurdenJson->SetNumberField(TEXT("max"), static_cast<double>(bInventoryValid ? Inventory->header.maximum_burden : 0u));
	BurdenJson->SetNumberField(TEXT("encumbrance_state"), static_cast<double>(bInventoryValid ? Inventory->header.encumbrance_state : 0u));
	PlayerJson->SetObjectField(TEXT("burden"), BurdenJson);

	TSharedRef<FJsonObject> InventoryJson = MakeShared<FJsonObject>();
	InventoryJson->SetBoolField(TEXT("valid"), bInventoryValid);
	InventoryJson->SetBoolField(TEXT("complete"), bInventoryComplete);
	InventoryJson->SetStringField(TEXT("player_object_id"), AcFormatHex32(bHasInventory ? Inventory->header.player_iid : 0u));
	InventoryJson->SetNumberField(TEXT("current_burden"), static_cast<double>(bInventoryValid ? Inventory->header.current_burden : 0u));
	InventoryJson->SetNumberField(TEXT("maximum_burden"), static_cast<double>(bInventoryValid ? Inventory->header.maximum_burden : 0u));
	InventoryJson->SetNumberField(TEXT("encumbrance_state"), static_cast<double>(bInventoryValid ? Inventory->header.encumbrance_state : 0u));
	const uint32 InventoryCount = bInventoryValid
		? FMath::Min<uint32>(Inventory->header.node_count, AC_INVENTORY_MAX_NODES) : 0u;
	InventoryJson->SetNumberField(TEXT("node_count"), static_cast<double>(InventoryCount));
	TArray<TSharedPtr<FJsonValue>> InventoryItems;
	InventoryItems.Reserve(static_cast<int32>(InventoryCount));
	for (uint32 Index = 0; Index < InventoryCount; ++Index)
	{
		InventoryItems.Add(MakeShared<FJsonValueObject>(AcSerializeInventoryNode(Inventory->nodes[Index])));
	}
	InventoryJson->SetArrayField(TEXT("items"), MoveTemp(InventoryItems));

	const bool bExternalValid = bHasExternal && ((External->header.flags & 1u) != 0u);
	const bool bExternalActive = bHasExternal && ((External->header.external_flags & AC_EXTERNAL_CONTAINER_ACTIVE) != 0u);
	TSharedRef<FJsonObject> ExternalJson = MakeShared<FJsonObject>();
	ExternalJson->SetBoolField(TEXT("valid"), bExternalValid);
	ExternalJson->SetBoolField(TEXT("complete"), bHasExternal && ((External->header.flags & 2u) != 0u));
	ExternalJson->SetBoolField(TEXT("active"), bExternalActive);
	ExternalJson->SetBoolField(TEXT("opening"), bHasExternal && ((External->header.external_flags & AC_EXTERNAL_CONTAINER_OPENING) != 0u));
	ExternalJson->SetStringField(TEXT("root_iid"), AcFormatHex32(bExternalActive ? External->header.root_iid : 0u));
	ExternalJson->SetNumberField(TEXT("wcid"), static_cast<double>(bExternalActive ? External->header.wcid : 0u));
	ExternalJson->SetStringField(TEXT("name"), bExternalActive ? AcDecodeUtf8Fixed(External->header.name, AC_INVENTORY_NAME_MAX) : FString());
	const uint32 ExternalCount = bExternalActive
		? FMath::Min<uint32>(External->header.node_count, AC_EXTERNAL_MAX_NODES) : 0u;
	ExternalJson->SetNumberField(TEXT("node_count"), static_cast<double>(ExternalCount));
	TArray<TSharedPtr<FJsonValue>> ExternalItems;
	ExternalItems.Reserve(static_cast<int32>(ExternalCount));
	for (uint32 Index = 0; Index < ExternalCount; ++Index)
	{
		ExternalItems.Add(MakeShared<FJsonValueObject>(AcSerializeInventoryNode(External->nodes[Index])));
	}
	ExternalJson->SetArrayField(TEXT("items"), MoveTemp(ExternalItems));

	Root->SetObjectField(TEXT("player"), PlayerJson);
	Root->SetObjectField(TEXT("objects"), ObjectsJson);
	Root->SetObjectField(TEXT("inventory"), InventoryJson);
	Root->SetObjectField(TEXT("external_container"), ExternalJson);

	FString OutputPath = Args.IsEmpty()
		? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NativeStateDump.json"))
		: FString::Join(Args, TEXT(" "));
	OutputPath = FPaths::ConvertRelativePathToFull(OutputPath);
	const FString Directory = FPaths::GetPath(OutputPath);
	if (!Directory.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*Directory, true);
	}

	FString JsonText;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&JsonText);
	if (!FJsonSerializer::Serialize(Root, Writer) ||
		!FFileHelper::SaveStringToFile(JsonText, *OutputPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		AcReportNativeResult(Output, false,
			FString::Printf(TEXT("ac.Native.DumpState: failed to write %s"), *OutputPath));
		return;
	}

	Output.Logf(TEXT("AC_NATIVE_DUMP path=%s objects=%u items=%u player=%s"),
		*OutputPath, ObjectCount, InventoryCount, *AcFormatHex32(PlayerId));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcNativeDumpStateCommand(
	TEXT("ac.Native.DumpState"),
	TEXT("Write the native session's published world, vitals, stance and inventory state to a JSON file: ")
	TEXT("ac.Native.DumpState [path]. Defaults to Saved/NativeStateDump.json."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&AcDumpNativeState));
#endif
