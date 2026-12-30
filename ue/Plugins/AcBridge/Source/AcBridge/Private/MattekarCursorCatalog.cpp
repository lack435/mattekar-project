#include "MattekarCursorSubsystem.h"

#include "AcBridgeLog.h"
#include "AcCursorCertJournal.h"
#include "ac_bridge_protocol.h"       // AC_CURSOR_CERT_WIN32_KIND_* / OWNERSHIP flags
#include "ac_cursor_fingerprint.h"    // AcCursorPathDigest_Hash (C1b-3 hit-path digest)
#include "MattekarGameViewportClient.h"
#include "AcExternalContainerWidget.h"
#include "AcInventoryItemWidget.h"
#include "AcItemShortcut.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/ICursor.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"           // GetGameInstance()->GetSubsystem<> (C1d-A DumpState)
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Engine/Texture2D.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateUser.h"  // FSlateUser::GetCursorCaptor (C1b-3)
#include "Layout/WidgetPath.h"                // FWidgetPath (C1b-3 hit path)
#include "Slate/UMGDragDropOp.h"
#include "AcRuntimeContentArchive.h"          // ADR 0033 P3 cursors slice: editorless pixel source
#include "AcRuntimeTexture.h"                 // ACTX decode -> BGRA8 mip0
#include "TextureResource.h"
#include "Util/AcManifest.h"                  // AcManifestPath / AcLooseArtifactPath
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>                       // provenance: fold-verify the corpus content id
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
	uint32 ParseRole(const FString& Role)
	{
		if (Role == TEXT("Arrow")) return AC_CURSOR_ROLE_ARROW;
		if (Role == TEXT("Action")) return AC_CURSOR_ROLE_ACTION;
		if (Role == TEXT("Text")) return AC_CURSOR_ROLE_TEXT;
		if (Role == TEXT("Drag")) return AC_CURSOR_ROLE_DRAG;
		if (Role == TEXT("ResizeHorizontal")) return AC_CURSOR_ROLE_RESIZE_HORIZONTAL;
		if (Role == TEXT("ResizeVertical")) return AC_CURSOR_ROLE_RESIZE_VERTICAL;
		if (Role == TEXT("ResizeNWSE")) return AC_CURSOR_ROLE_RESIZE_NWSE;
		if (Role == TEXT("ResizeNESW")) return AC_CURSOR_ROLE_RESIZE_NESW;
		if (Role == TEXT("TargetNone")) return AC_CURSOR_ROLE_TARGET_NONE;
		if (Role == TEXT("TargetCompatible")) return AC_CURSOR_ROLE_TARGET_COMPATIBLE;
		if (Role == TEXT("TargetUnavailable")) return AC_CURSOR_ROLE_TARGET_UNAVAILABLE;
		return AC_CURSOR_ROLE_UNKNOWN;
	}

	uint32 ParseMode(const FString& Mode)
	{
		if (Mode == TEXT("Default")) return AC_CURSOR_MODE_DEFAULT;
		if (Mode == TEXT("Spell")) return AC_CURSOR_MODE_SPELL;
		if (Mode == TEXT("Combat")) return AC_CURSOR_MODE_COMBAT;
		if (Mode == TEXT("Busy")) return AC_CURSOR_MODE_BUSY;
		return AC_CURSOR_MODE_UNKNOWN;
	}

	bool ParseDid(const FString& Text, uint32& OutDid)
	{
		if (!Text.StartsWith(TEXT("0x")) || Text.Len() != 10) return false;
		for (int32 Index = 2; Index < Text.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(Text[Index])) return false;
		}
		OutDid = FParse::HexNumber(*Text.Mid(2));
		return OutDid != 0u;
	}

	FColor ModeColor(uint32 Mode)
	{
		switch (Mode)
		{
		case AC_CURSOR_MODE_COMBAT: return FColor(235, 45, 35);
		case AC_CURSOR_MODE_SPELL: return FColor(50, 135, 255);
		case AC_CURSOR_MODE_BUSY: return FColor(240, 240, 240);
		default: return FColor(255, 220, 0);
		}
	}

	TArray<FColor> MakeFallbackPixels(const FMattekarCursorResourceKey& Key,
		int32& OutSize, FVector2D& OutHotspot)
	{
		const float CombinedScale = (static_cast<float>(Key.Dpi) / 96.0f) *
			(static_cast<float>(Key.ScalePercent) / 100.0f);
		OutSize = FMath::Clamp(FMath::RoundToInt(32.0f * CombinedScale), 16, 128);
		OutHotspot = FVector2D::ZeroVector;
		TArray<FColor> Pixels;
		Pixels.Init(FColor::Transparent, OutSize * OutSize);
		const FColor Fill = ModeColor(Key.Mode);
		const int32 Margin = FMath::Max(1, OutSize / 16);
		for (int32 Y = Margin; Y < OutSize - Margin * 2; ++Y)
		{
			const int32 Width = FMath::Min(OutSize / 2,
				Margin * 2 + Y / 2);
			for (int32 X = Margin; X < Width; ++X)
			{
				const bool bEdge = X == Margin || X == Width - 1 ||
					Y == Margin || Y == OutSize - Margin * 2 - 1;
				Pixels[Y * OutSize + X] = bEdge ? FColor::Black : Fill;
			}
		}
		if (Key.Role == AC_CURSOR_ROLE_ACTION)
		{
			for (int32 I = OutSize / 2; I < OutSize - Margin; ++I)
			{
				Pixels[(OutSize - Margin - 1) * OutSize + I] = FColor::White;
				Pixels[I * OutSize + (OutSize - Margin - 1)] = FColor::White;
			}
		}
		return Pixels;
	}
}

bool UMattekarCursorSubsystem::LoadCatalog()
{
	if (bCatalogLoadAttempted) return bCatalogValid;
	bCatalogLoadAttempted = true;
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(),
		TEXT("AcAssets"), TEXT("manifests"), TEXT("cursor_assets.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcCursor, Warning,
			TEXT("Cursor catalog is missing; using bounded authored fallbacks: %s"), *Path);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
		!Root.IsValid() ||
		Root->GetStringField(TEXT("schema")) != TEXT("mattekar.ue.cursor-assets.v1"))
	{
		UE_LOG(LogAcCursor, Error, TEXT("Cursor catalog manifest is malformed: %s"), *Path);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Variants = nullptr;
	if (!Root->TryGetArrayField(TEXT("variants"), Variants) ||
		Variants == nullptr || Variants->Num() != 272)
	{
		UE_LOG(LogAcCursor, Error, TEXT("Cursor catalog variant count is not 272"));
		return false;
	}
	TMap<FMattekarCursorResourceKey, FCatalogVariant> Parsed;
	TMap<uint32, uint32> DidModes;
	for (const TSharedPtr<FJsonValue>& Value : *Variants)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Object.IsValid()) return false;
		FMattekarCursorResourceKey Key;
		FCatalogVariant Variant;
		if (!ParseCatalogVariantCommon(Object, Key, Variant)) return false;
		Variant.TexturePath = Object->GetStringField(TEXT("texture"));
		if (Variant.TexturePath.IsEmpty() || Parsed.Contains(Key))
		{
			return false;
		}
		if (Key.SourceDid != 0u)
		{
			// All variants of one DID share a mode; last write wins harmlessly.
			DidModes.Add(Key.SourceDid, Key.Mode);
		}
		Parsed.Add(Key, MoveTemp(Variant));
	}
	CatalogVariants = MoveTemp(Parsed);
	CatalogDidMode = MoveTemp(DidModes);
	bCatalogValid = true;
	UE_LOG(LogAcCursor, Display, TEXT("Cursor catalog loaded: variants=%d"),
		CatalogVariants.Num());
	return true;
}

bool UMattekarCursorSubsystem::ParseCatalogVariantCommon(
	const TSharedPtr<FJsonObject>& Object,
	FMattekarCursorResourceKey& OutKey, FCatalogVariant& OutVariant)
{
	FString DidText;
	if (Object->TryGetStringField(TEXT("source_did"), DidText) &&
		!ParseDid(DidText, OutKey.SourceDid))
	{
		return false;
	}
	OutKey.Role = ParseRole(Object->GetStringField(TEXT("role")));
	FString ModeText;
	OutKey.Mode = Object->TryGetStringField(TEXT("mode"), ModeText)
		? ParseMode(ModeText) : AC_CURSOR_MODE_UNKNOWN;
	OutKey.Dpi = static_cast<uint16>(Object->GetIntegerField(TEXT("platform_dpi")));
	OutKey.ScalePercent = static_cast<uint16>(
		Object->GetIntegerField(TEXT("accessibility_scale_percent")));
	const TArray<TSharedPtr<FJsonValue>>* Hotspot = nullptr;
	if (OutKey.Role == AC_CURSOR_ROLE_UNKNOWN ||
		!Object->TryGetArrayField(TEXT("hotspot"), Hotspot) ||
		Hotspot == nullptr || Hotspot->Num() != 2)
	{
		return false;
	}
	OutVariant.Width = Object->GetIntegerField(TEXT("width"));
	OutVariant.Height = Object->GetIntegerField(TEXT("height"));
	OutVariant.HotspotPixels = FVector2D(
		(*Hotspot)[0]->AsNumber(), (*Hotspot)[1]->AsNumber());
	OutVariant.Classification = Object->GetStringField(TEXT("classification")) ==
		TEXT("known") ? AC_CURSOR_CLASS_KNOWN : AC_CURSOR_CLASS_AUTHORED_FALLBACK;
	return OutVariant.Width > 0 && OutVariant.Height > 0;
}

bool UMattekarCursorSubsystem::LoadRuntimeCatalog()
{
	// The editorless replacement for the cooked cursor_assets.json + imported UTexture2D variants:
	// runtime-cursors.json binds each pre-scaled variant to an ACTX record ordinal in
	// runtime-cursors.accontent (uncompressed BGRA8 pixels the datpipe export produced). Adopting the
	// whole corpus is all-or-nothing. Imported Classic cursor packages are not a runtime fallback.
	const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
	FString ManifestPath;
	bool bManifestOverride = false;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeCursorManifest="), ManifestPath) &&
		!ManifestPath.IsEmpty())
	{
		bManifestOverride = true;
	}
	else
	{
		// An accepted Local set serves the manifest from its own set root -- the archive resolves the
		// same way, and the pair are both admitted loose artifacts (RUNTIME_LOOSE_FILES).
		ManifestPath = AcUtil::AcLooseArtifactPath(TEXT("runtime-cursors.json"));
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *ManifestPath))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
		!Root.IsValid() ||
		Root->GetStringField(TEXT("schema")) != TEXT("mattekar.datpipe.runtime-cursors.v1"))
	{
		UE_LOG(LogAcCursor, Warning,
			TEXT("Runtime cursor manifest is malformed: %s"),
			*ManifestPath);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Variants = nullptr;
	if (!Root->TryGetArrayField(TEXT("variants"), Variants) ||
		Variants == nullptr || Variants->Num() != 272)
	{
		UE_LOG(LogAcCursor, Warning, TEXT("Runtime cursor manifest variant count is not 272"));
		return false;
	}
	const FString Fallback = Root->GetStringField(TEXT("fallback_mapping"));
	if (Fallback.IsEmpty()) return false;

	FString ArchivePath;
	// An explicit -AcRuntimeCursorArchive= override is trusted as-mounted and never claims installed-set
	// provenance (mirroring the other families); only a corpus resolved from an accepted Local set does.
	bool bArchiveOverride = false;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeCursorArchive="), ArchivePath) &&
		!ArchivePath.IsEmpty())
	{
		bArchiveOverride = true;
	}
	else
	{
		ArchivePath = AcUtil::AcLooseArtifactPath(TEXT("runtime-cursors.accontent"));
	}
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		ArchivePath.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(ArchivePath, Error);
	if (!Archive.IsValid())
	{
		UE_LOG(LogAcCursor, Warning,
			TEXT("Runtime cursor archive unavailable (%s)"), *Error);
		return false;
	}

	// One row per variant, carrying the exact fields the canonical bindings digest hashes.
	struct FBindingRow
	{
		uint32 Ordinal = 0;
		uint32 Did = 0;
		int32 Dpi = 0;
		int32 Scale = 0;
		int32 Width = 0;
		int32 Height = 0;
		int32 HotspotX = 0;
		int32 HotspotY = 0;
		FString Role;
		FString Mode;
		FString Classification;
		FString Mapping;
	};
	TMap<FMattekarCursorResourceKey, FCatalogVariant> Parsed;
	TMap<uint32, uint32> DidModes;
	TArray<FBindingRow> Rows;
	Rows.Reserve(Variants->Num());
	// A JSON number field that must be a non-fractional integer >= Min. The runtime path binds these
	// values into the provenance digest AND uses them directly, so a fractional value (e.g. record 0.5
	// truncating to 0, or a fractional hotspot) would bind one value and use another; the Python
	// validator likewise rejects non-integers.
	auto RequireIntegral =
		[](const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, int32 Min, int32& Out) -> bool
	{
		// Require an actual JSON number, not a numeric string or boolean (UE's AsNumber coerces both);
		// the Python validator rejects those types, so accepting them would break producer/validator
		// parity even though the coerced value might match.
		const TSharedPtr<FJsonValue> Number = Obj->TryGetField(Field);
		if (!Number.IsValid() || Number->Type != EJson::Number) return false;
		const double Value = Number->AsNumber();
		if (Value != FMath::TruncToDouble(Value) ||
			Value < static_cast<double>(Min) || Value > static_cast<double>(MAX_int32))
		{
			return false;
		}
		Out = static_cast<int32>(Value);
		return true;
	};
	for (const TSharedPtr<FJsonValue>& Value : *Variants)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Object.IsValid()) return false;
		FMattekarCursorResourceKey Key;
		FCatalogVariant Variant;
		if (!ParseCatalogVariantCommon(Object, Key, Variant)) return false;
		int32 RecordOrdinal = 0;
		int32 ManifestWidth = 0;
		int32 ManifestHeight = 0;
		if (!RequireIntegral(Object, TEXT("record"), 0, RecordOrdinal) ||
			!RequireIntegral(Object, TEXT("width"), 1, ManifestWidth) ||
			!RequireIntegral(Object, TEXT("height"), 1, ManifestHeight) ||
			ManifestWidth != Variant.Width || ManifestHeight != Variant.Height)
		{
			return false;
		}
		Variant.Record = RecordOrdinal;
		// DPI/scale are parsed coercively by the shared helper (GetIntegerField); re-validate them as
		// true JSON numbers matching the parsed key, for the same producer/validator type parity.
		int32 ManifestDpi = 0;
		int32 ManifestScale = 0;
		if (!RequireIntegral(Object, TEXT("platform_dpi"), 0, ManifestDpi) ||
			!RequireIntegral(Object, TEXT("accessibility_scale_percent"), 0, ManifestScale) ||
			ManifestDpi != static_cast<int32>(Key.Dpi) ||
			ManifestScale != static_cast<int32>(Key.ScalePercent) ||
			// Only the fixed ADR 0023 DPI/scale buckets exist in the corpus (and are the ones the
			// resolver keys by), matching the datpipe validator; a value outside them would only ever
			// resolve to a miss.
			!(ManifestDpi == 96 || ManifestDpi == 120 || ManifestDpi == 144 || ManifestDpi == 192) ||
			!(ManifestScale == 100 || ManifestScale == 125 ||
				ManifestScale == 150 || ManifestScale == 200))
		{
			return false;
		}
		// Hotspot elements must be JSON numbers too (not coerced strings/bools).
		const TArray<TSharedPtr<FJsonValue>>* HotspotArray = nullptr;
		if (!Object->TryGetArrayField(TEXT("hotspot"), HotspotArray) || HotspotArray == nullptr ||
			HotspotArray->Num() != 2 ||
			(*HotspotArray)[0]->Type != EJson::Number || (*HotspotArray)[1]->Type != EJson::Number)
		{
			return false;
		}
		// Hotspot must be integral and inside the frame (the digest hashes the integer value).
		if (Variant.HotspotPixels.X != FMath::TruncToDouble(Variant.HotspotPixels.X) ||
			Variant.HotspotPixels.Y != FMath::TruncToDouble(Variant.HotspotPixels.Y) ||
			Variant.HotspotPixels.X < 0.0 || Variant.HotspotPixels.X > Variant.Width ||
			Variant.HotspotPixels.Y < 0.0 || Variant.HotspotPixels.Y > Variant.Height)
		{
			return false;
		}
		if (Parsed.Contains(Key)) return false;
		if (Key.SourceDid != 0u)
		{
			DidModes.Add(Key.SourceDid, Key.Mode);
		}
		FBindingRow Row;
		Row.Ordinal = static_cast<uint32>(Variant.Record);
		Row.Did = Key.SourceDid;
		Row.Dpi = Key.Dpi;
		Row.Scale = Key.ScalePercent;
		Row.Width = Variant.Width;
		Row.Height = Variant.Height;
		Row.HotspotX = static_cast<int32>(Variant.HotspotPixels.X);
		Row.HotspotY = static_cast<int32>(Variant.HotspotPixels.Y);
		Row.Role = Object->GetStringField(TEXT("role"));
		FString ModeText;
		Row.Mode = Object->TryGetStringField(TEXT("mode"), ModeText) ? ModeText : FString();
		Row.Classification = Object->GetStringField(TEXT("classification"));
		Row.Mapping = Object->GetStringField(TEXT("mapping"));
		Rows.Add(MoveTemp(Row));
		Parsed.Add(Key, MoveTemp(Variant));
	}

	// Recompute the canonical bindings digest (byte-for-byte with
	// RuntimeContentArchive.ComputeCursorBindingsDigest) and confirm it is the one folded into the
	// archive content id, so a manifest whose bindings or fallback drifted from this archive is
	// rejected before any cursor resolves from it. Bindings are hashed in ascending record order.
	Rows.Sort([](const FBindingRow& A, const FBindingRow& B) { return A.Ordinal < B.Ordinal; });
	// Ordinals must be the dense range 0..N-1 (the record key the archive and LoadRuntimeCursorPixels
	// address by), matching the datpipe producer and the independent validator.
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		if (Rows[Index].Ordinal != static_cast<uint32>(Index)) return false;
	}
	TArray<uint8> Blob;
	bool bStringsAscii = true;
	auto AppendU32 = [&Blob](uint32 V)
	{
		Blob.Add(V & 0xFF); Blob.Add((V >> 8) & 0xFF);
		Blob.Add((V >> 16) & 0xFF); Blob.Add((V >> 24) & 0xFF);
	};
	// Cursor mapping keys, roles, modes, and classifications are ASCII identifiers by contract, and the
	// C# producer rejects non-ASCII outright. Flag any non-ASCII or overlong (> u16) string so a
	// manifest the producer could not have written is refused (the whole corpus retreats to cooked)
	// rather than silently digested with truncated/low-byte framing that could never match the archive.
	auto AppendString = [&Blob, &bStringsAscii](const FString& S)
	{
		if (S.Len() > 0xFFFF) { bStringsAscii = false; }
		const uint16 Len = static_cast<uint16>(S.Len());
		Blob.Add(Len & 0xFF); Blob.Add((Len >> 8) & 0xFF);
		for (TCHAR Character : S)
		{
			if (Character > 0x7f || Character < 0) { bStringsAscii = false; }
			Blob.Add(static_cast<uint8>(Character));
		}
	};
	for (const FBindingRow& Row : Rows)
	{
		AppendU32(Row.Ordinal);
		AppendU32(Row.Did);
		AppendU32(static_cast<uint32>(Row.Dpi));
		AppendU32(static_cast<uint32>(Row.Scale));
		AppendU32(static_cast<uint32>(Row.Width));
		AppendU32(static_cast<uint32>(Row.Height));
		AppendU32(static_cast<uint32>(Row.HotspotX));
		AppendU32(static_cast<uint32>(Row.HotspotY));
		AppendString(Row.Role);
		AppendString(Row.Mode);
		AppendString(Row.Classification);
		AppendString(Row.Mapping);
	}
	AppendString(Fallback);
	if (!bStringsAscii) return false;
	uint8 BindingsDigest[SHA256_DIGEST_LENGTH]{};
	SHA256(Blob.GetData(), static_cast<size_t>(Blob.Num()), BindingsDigest);

	// The manifest's declared bindings_digest must match its own variants -- a clearer, earlier
	// rejection than the folded-identity archive bind below (which is authoritative).
	const FString DeclaredDigest = Root->GetStringField(TEXT("bindings_digest"));
	if (DeclaredDigest.Len() != SHA256_DIGEST_LENGTH * 2) return false;
	for (int32 ByteIndex = 0; ByteIndex < SHA256_DIGEST_LENGTH; ++ByteIndex)
	{
		const TCHAR HiChar = DeclaredDigest[ByteIndex * 2];
		const TCHAR LoChar = DeclaredDigest[ByteIndex * 2 + 1];
		if (!FChar::IsHexDigit(HiChar) || !FChar::IsHexDigit(LoChar)) return false;
		const uint8 Byte = static_cast<uint8>(
			(FParse::HexDigit(HiChar) << 4) | FParse::HexDigit(LoChar));
		if (Byte != BindingsDigest[ByteIndex]) return false;
	}

	SHA256_CTX IdentityCtx{};
	if (SHA256_Init(&IdentityCtx) != 1) return false;
	const char* const Label = "AC-RUNTIME-CURSORS-V1";  // 21 chars + the NUL below = 22 bytes
	const uint8 LabelNul = 0;
	SHA256_Update(&IdentityCtx, Label, 21);
	SHA256_Update(&IdentityCtx, &LabelNul, 1);
	SHA256_Update(&IdentityCtx, BindingsDigest, SHA256_DIGEST_LENGTH);
	for (const FBindingRow& Row : Rows)
	{
		TArray<uint8> Payload;
		if (!Archive->Read(EAcRuntimeContentKind::Texture2D, Row.Ordinal, 0, Payload, Error))
		{
			return false;
		}
		// Adoption is all-or-nothing on DECODE too: every record must decode to the exact BGRA8 pixels
		// the cursor path will use. A runtime variant carries no cooked texture path, so an adopted
		// record that later failed to decode would silently become a procedural cursor -- refuse the
		// whole corpus here instead, retreating to the cooked catalog.
		FAcRuntimeTextureData Data;
		if (!FAcRuntimeTexture::Decode(Payload, Data, Error) ||
			Data.PixelFormat != EAcRuntimeTexturePixelFormat::Bgra8 || Data.Mips.Num() == 0 ||
			Data.Width != Row.Width || Data.Height != Row.Height ||
			Data.Mips[0].Bytes.Num() != static_cast<int64>(Row.Width) * Row.Height * 4)
		{
			return false;
		}
		uint8 RecordHeader[12];
		const uint32 Kind = static_cast<uint32>(EAcRuntimeContentKind::Texture2D);
		auto WriteLe = [&RecordHeader](int32 Offset, uint32 V)
		{
			RecordHeader[Offset] = V & 0xFF; RecordHeader[Offset + 1] = (V >> 8) & 0xFF;
			RecordHeader[Offset + 2] = (V >> 16) & 0xFF; RecordHeader[Offset + 3] = (V >> 24) & 0xFF;
		};
		WriteLe(0, Kind);
		WriteLe(4, Row.Ordinal);
		WriteLe(8, 0);
		SHA256_Update(&IdentityCtx, RecordHeader, sizeof(RecordHeader));
		SHA256_Update(&IdentityCtx, Payload.GetData(), static_cast<size_t>(Payload.Num()));
	}
	uint8 FoldedIdentity[SHA256_DIGEST_LENGTH]{};
	SHA256_Final(FoldedIdentity, &IdentityCtx);
	if (FMemory::Memcmp(
			FoldedIdentity, Archive->GetSourceIdentity().GetData(), SHA256_DIGEST_LENGTH) != 0)
	{
		UE_LOG(LogAcCursor, Warning,
			TEXT("Runtime cursor manifest does not match the archive provenance; using the cooked path"));
		return false;
	}

	CatalogVariants = MoveTemp(Parsed);
	CatalogDidMode = MoveTemp(DidModes);
	RuntimeCursorArchive = Archive;
	bRuntimeCursorsReady = true;
	// Installed-set provenance (Milestone C): both the archive AND the manifest resolved from an
	// accepted Local set that admits them as loose artifacts -- and neither was a command-line override
	// (an override is trusted as-mounted and never claims set provenance, even for the other half).
	bRuntimeCursorProvenanceLocalSet = !bArchiveOverride && !bManifestOverride &&
		Snapshot.HasAcceptedLocal() &&
		Snapshot.FindLooseArtifact(TEXT("AcAssets/runtime-cursors.accontent")) != nullptr &&
		Snapshot.FindLooseArtifact(TEXT("AcAssets/runtime-cursors.json")) != nullptr;
	bCatalogValid = true;
	bCatalogLoadAttempted = true;
	UE_LOG(LogAcCursor, Display,
		TEXT("Runtime cursor corpus adopted (editorless): variants=%d local_set=%d"),
		CatalogVariants.Num(), bRuntimeCursorProvenanceLocalSet ? 1 : 0);
	return true;
}

bool UMattekarCursorSubsystem::LoadRuntimeCursorPixels(const FCatalogVariant& Variant,
	TArray<FColor>& OutPixels, FVector2D& OutHotspot) const
{
	if (!RuntimeCursorArchive.IsValid() || Variant.Record < 0) return false;
	TArray<uint8> Payload;
	FString Error;
	if (!RuntimeCursorArchive->Read(
			EAcRuntimeContentKind::Texture2D, static_cast<uint32>(Variant.Record), 0, Payload, Error))
	{
		return false;
	}
	FAcRuntimeTextureData Data;
	if (!FAcRuntimeTexture::Decode(Payload, Data, Error) ||
		Data.PixelFormat != EAcRuntimeTexturePixelFormat::Bgra8 || Data.Mips.Num() == 0 ||
		Data.Width != Variant.Width || Data.Height != Variant.Height)
	{
		return false;
	}
	const FAcRuntimeTextureMipData& Mip = Data.Mips[0];
	const int64 ExpectedBytes = static_cast<int64>(Variant.Width) * Variant.Height * 4;
	if (Mip.Bytes.Num() != ExpectedBytes) return false;
	OutPixels.SetNumUninitialized(Variant.Width * Variant.Height);
	const uint8* Source = Mip.Bytes.GetData();
	for (int32 Index = 0; Index < OutPixels.Num(); ++Index)
	{
		const uint8* Pixel = Source + Index * 4;  // BGRA8, matching the cooked mip0 read
		OutPixels[Index] = FColor(Pixel[2], Pixel[1], Pixel[0], Pixel[3]);
	}
	OutHotspot = FVector2D(
		Variant.HotspotPixels.X / static_cast<float>(Variant.Width),
		Variant.HotspotPixels.Y / static_cast<float>(Variant.Height));
	return true;
}

const UMattekarCursorSubsystem::FCatalogVariant*
UMattekarCursorSubsystem::FindCatalogVariant(
	const FMattekarCursorResourceKey& Key) const
{
	if (!bCatalogValid) return nullptr;
	if (const FCatalogVariant* Exact = CatalogVariants.Find(Key)) return Exact;
	FMattekarCursorResourceKey RoleModeWildcard = Key;
	RoleModeWildcard.Mode = AC_CURSOR_MODE_UNKNOWN;
	if (const FCatalogVariant* Variant = CatalogVariants.Find(RoleModeWildcard))
	{
		return Variant;
	}
	// A client-authored commit can carry a DID whose family mode lags the semantic
	// mode (ADR 0023 sec.1: a stationary transition leaves the applied DID stale).
	// Resolve such a DID under ITS OWN canonical mode so Original View mirrors the
	// cursor the client is actually displaying, independent of the semantic mode.
	if (Key.SourceDid != 0u)
	{
		if (const uint32* CanonicalMode = CatalogDidMode.Find(Key.SourceDid))
		{
			FMattekarCursorResourceKey ByDid = Key;
			ByDid.Mode = *CanonicalMode;
			if (const FCatalogVariant* Variant = CatalogVariants.Find(ByDid))
			{
				return Variant;
			}
		}
	}
	// Source-less semantic leases resolve to their explicit catalog artwork.
	if (Key.SourceDid == 0u)
	{
		FMattekarCursorResourceKey Semantic = Key;
		switch (Semantic.Role)
		{
		case AC_CURSOR_ROLE_ACTION:
			switch (Semantic.Mode)
			{
			case AC_CURSOR_MODE_COMBAT: Semantic.SourceDid = 0x06004D6Bu; break;
			case AC_CURSOR_MODE_SPELL: Semantic.SourceDid = 0x06004D6Du; break;
			case AC_CURSOR_MODE_BUSY: Semantic.SourceDid = 0x06004D75u; break;
			default:
				Semantic.SourceDid = 0x06004D69u;
				Semantic.Mode = AC_CURSOR_MODE_DEFAULT;
				break;
			}
			break;
		case AC_CURSOR_ROLE_TARGET_NONE:
			Semantic.SourceDid = 0x06004D73u;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		case AC_CURSOR_ROLE_TARGET_COMPATIBLE:
			Semantic.SourceDid = 0x06005E6Bu;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		case AC_CURSOR_ROLE_TARGET_UNAVAILABLE:
			Semantic.SourceDid = 0x06005E6Au;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		// #2655: a UI element's own move and resize cursors (retail's direct UI-element assignments,
		// re/offsets/cursor-state.md), leased by Edit HUD's name bars and grips.
		case AC_CURSOR_ROLE_DRAG:
			Semantic.SourceDid = 0x06006119u;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		case AC_CURSOR_ROLE_RESIZE_NWSE:
			Semantic.SourceDid = 0x06006126u;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		case AC_CURSOR_ROLE_RESIZE_NESW:
			Semantic.SourceDid = 0x06006127u;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		case AC_CURSOR_ROLE_RESIZE_HORIZONTAL:
			Semantic.SourceDid = 0x06006128u;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		case AC_CURSOR_ROLE_RESIZE_VERTICAL:
			Semantic.SourceDid = 0x06005E66u;
			Semantic.Mode = AC_CURSOR_MODE_UNKNOWN;
			break;
		default: break;
		}
		if (const FCatalogVariant* Variant = CatalogVariants.Find(Semantic)) return Variant;
	}
	FMattekarCursorResourceKey Fallback = Key;
	Fallback.SourceDid = 0x06004D68u;
	Fallback.Role = AC_CURSOR_ROLE_ARROW;
	Fallback.Mode = AC_CURSOR_MODE_DEFAULT;
	return CatalogVariants.Find(Fallback);
}

bool UMattekarCursorSubsystem::LoadCatalogPixels(const FCatalogVariant& Variant,
	TArray<FColor>& OutPixels, FVector2D& OutHotspot) const
{
	// ADR 0033 P3 cursors slice: a runtime variant sources its pixels from the ACTX corpus, not a
	// cooked UTexture2D. Same FColor(R,G,B,A) shape downstream, so the R/B swap + hardware-cursor
	// creation in GetOrCreateHandle is unchanged.
	if (Variant.Record != INDEX_NONE && RuntimeCursorArchive.IsValid())
	{
		return LoadRuntimeCursorPixels(Variant, OutPixels, OutHotspot);
	}
	UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Variant.TexturePath);
	FTexturePlatformData* Data = Texture != nullptr ? Texture->GetPlatformData() : nullptr;
	if (Data == nullptr || Data->Mips.IsEmpty() || Data->SizeX != Variant.Width ||
		Data->SizeY != Variant.Height ||
		(Data->PixelFormat != PF_B8G8R8A8 && Data->PixelFormat != PF_R8G8B8A8))
	{
		return false;
	}
	FTexture2DMipMap& Mip = Data->Mips[0];
	const int64 ExpectedBytes = static_cast<int64>(Variant.Width) * Variant.Height * 4;
	if (Mip.BulkData.GetBulkDataSize() != ExpectedBytes) return false;
	const uint8* Source = static_cast<const uint8*>(Mip.BulkData.LockReadOnly());
	if (Source == nullptr) return false;
	OutPixels.SetNumUninitialized(Variant.Width * Variant.Height);
	for (int32 Index = 0; Index < OutPixels.Num(); ++Index)
	{
		const uint8* Pixel = Source + Index * 4;
		const uint8 Red = Data->PixelFormat == PF_B8G8R8A8 ? Pixel[2] : Pixel[0];
		const uint8 Green = Pixel[1];
		const uint8 Blue = Data->PixelFormat == PF_B8G8R8A8 ? Pixel[0] : Pixel[2];
		OutPixels[Index] = FColor(Red, Green, Blue, Pixel[3]);
	}
	Mip.BulkData.Unlock();
	OutHotspot = FVector2D(
		Variant.HotspotPixels.X / static_cast<float>(Variant.Width),
		Variant.HotspotPixels.Y / static_cast<float>(Variant.Height));
	return true;
}

void* UMattekarCursorSubsystem::GetOrCreateHandle(
	const FMattekarCursorResourceKey& Key)
{
	if (void** Found = HandleCache.Find(Key)) return *Found;
	if (HandleCache.Num() >= 512)
	{
		UE_LOG(LogAcCursor, Error, TEXT("Cursor hardware cache exceeded its catalog bound"));
		return nullptr;
	}
	if (!FSlateApplication::IsInitialized()) return nullptr;
	const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
	if (!Cursor.IsValid() || !Cursor->IsCreateCursorFromRGBABufferSupported()) return nullptr;
	int32 Width = 0;
	int32 Height = 0;
	FVector2D Hotspot;
	TArray<FColor> Pixels;
	const FCatalogVariant* Variant = FindCatalogVariant(Key);
	if (Variant != nullptr && LoadCatalogPixels(*Variant, Pixels, Hotspot))
	{
		Width = Variant->Width;
		Height = Variant->Height;
	}
	else
	{
		Pixels = MakeFallbackPixels(Key, Width, Hotspot);
		Height = Width;
		++UnknownFallbackCount;
	}
#if PLATFORM_WINDOWS
	// FWindowsCursor swaps FColor's semantic R/B channels before CreateBitmap. Pre-swap
	// every final pixel buffer exactly once, including the procedural fallback path.
	for (FColor& Pixel : Pixels)
	{
		Swap(Pixel.R, Pixel.B);
	}
#endif
	void* Handle = Cursor->CreateCursorFromRGBABuffer(
		Pixels.GetData(), Width, Height, Hotspot);
	if (Handle != nullptr)
	{
		HandleCache.Add(Key, Handle);
		OwnedHandles.Add(Handle);  // ownership set for the WIN32 observer's classification
		++HandleCreationCount;
	}
	return Handle;
}
