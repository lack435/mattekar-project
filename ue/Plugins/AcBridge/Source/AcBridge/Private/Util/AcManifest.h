#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "MattekarContentBootstrap.h"

// Stateless manifest-path helpers shared by the domains (ADR 0010): free functions only.
// The moment a helper here wants a cache or any mutable state, it belongs in a domain.
namespace AcUtil
{
	/** Authored Base / Restored / Remastered manifests belong to the project content tree. A cookless
	 *  editor session resolves Classic runtime content only from the accepted Local set, not through this
	 *  authored path; in a packaged build ProjectContentDir is the staged cooked Base. */
	inline FString AcAuthoredManifestPath(const TCHAR* Name)
	{
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const FString Published =
			FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/Authored") / Name;
		if (PlatformFile.FileExists(*Published))
		{
			return Published;
		}
		// Developer authoring/import commands still publish their intermediate sidecars
		// here. Shipping never stages this directory.
		const FString ProjectPreferred = FPaths::ProjectContentDir() / TEXT("AcAssets/manifests") / Name;
		if (PlatformFile.FileExists(*ProjectPreferred))
		{
			return ProjectPreferred;
		}
		return FPaths::ProjectContentDir() / TEXT("AcAssets") / Name;
	}

	// Legacy/mixed manifest lookup retained for authored and bounded migration consumers.
	// A cookless session must resolve DAT-derived Classic content ONLY from the accepted Local set (the
	// .bin corpora / AcClassicRuntimeManifestPath), never from a checkout AcAssets manifest. Most Classic
	// runtime callers already avoid this helper (they gate on the AllowsImportedClassic* rules, all off),
	// but a few world-streamer JSON fallbacks (LoadEnvCellManifest, LoadLandblockObjectMap, and the scenery
	// map) reach it UNGATED when their packed .bin corpus is absent. So under GIsEditor + IsCookless this
	// resolves ONLY the authored location: a Classic manifest has no authored file there, so the fallback
	// finds nothing and fails closed onto the corpus rather than masking a missing/corrupt corpus with a
	// checkout manifest (issue #1008 / the cookless runtime-only policy). It deliberately does NOT chain to
	// AcAuthoredManifestPath, whose AcAssets/manifests fallback would reopen exactly that checkout path.
	// Ordinary cooked/migration sessions keep the full installed-then-authored lookup, unchanged.
	inline FString AcManifestPath(const TCHAR* Name)
	{
		if (FMattekarContentBootstrap::IsCooklessFirstEditorLaunch())
		{
			return FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/Authored") / Name;
		}
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const FString InstalledRoot = FMattekarContentBootstrap::GetInstalledContentRoot();
		const FString InstalledPreferred = InstalledRoot / TEXT("AcAssets/manifests") / Name;
		if (PlatformFile.FileExists(*InstalledPreferred))
		{
			return InstalledPreferred;
		}
		const FString InstalledLegacy = InstalledRoot / TEXT("AcAssets") / Name;
		if (PlatformFile.FileExists(*InstalledLegacy))
		{
			return InstalledLegacy;
		}
		return AcAuthoredManifestPath(Name);
	}

	inline FString AcLooseArtifactPath(const TCHAR* Name)
	{
		return FMattekarContentBootstrap::ResolveLooseArtifact(
			*(FString(TEXT("AcAssets/")) + Name));
	}

	inline bool UsesCooklessRuntimeContent()
	{
		return FMattekarContentBootstrap::IsCooklessFirstEditorLaunch() ||
			FMattekarContentBootstrap::GetSnapshot().IsCookless();
	}

	// DAT-authored semantic sidecars belong to the accepted Local set in every runtime surface.
	// An absent Local artifact fails closed; imported checkout state is never a runtime fallback.
	inline FString AcClassicRuntimeManifestPath(const TCHAR* RuntimeName, const TCHAR* = nullptr)
	{
		return AcLooseArtifactPath(RuntimeName);
	}

	// ADR 0028 section 9: bounded read of a runtime listed-artifact JSON sidecar into text.
	// Integrity rests on activation's set hash (this read does not re-verify bytes); this bounds a
	// pathological (dev-authored) manifest so a single load cannot exhaust memory or
	// overflow the JSON parser's recursion. It (1) rejects a file larger than MaxBytes by
	// its on-disk size BEFORE reading it -- so the bound governs allocation, not just
	// parsing; then (2) preflights delimiter nesting depth (<= MaxDepth) and balance over
	// the raw bytes, tolerating non-ASCII UTF-8 string content (these manifests carry
	// non-ASCII lore/name text, so the ASCII-only map-runtime envelope validator cannot be
	// reused). Returns false + a human reason on any bound violation; the caller fails
	// closed/dry. Depth guards the parser: a document deeper than MaxDepth is rejected
	// before FJsonSerializer recurses.
	inline bool LoadBoundedJsonText(const FString& Path, int64 MaxBytes, int32 MaxDepth,
		FString& OutText, FString& OutError)
	{
		OutText.Reset();
		OutError.Reset();
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		TUniquePtr<IFileHandle> File(PlatformFile.OpenRead(*Path));
		if (!File)
		{
			OutError = TEXT("unavailable");
			return false;
		}
		const int64 Size = File->Size();
		if (Size < 2 || Size > MaxBytes)
		{
			OutError = FString::Printf(TEXT("size %lld bytes is outside [2, %lld]"),
				static_cast<long long>(Size), static_cast<long long>(MaxBytes));
			return false;
		}
		TArray<uint8> Data;
		Data.SetNumUninitialized(static_cast<int32>(Size));
		if (!File->Read(Data.GetData(), Data.Num()))
		{
			OutError = TEXT("read failed");
			return false;
		}
		// Depth/balance preflight. Structural tokens ({ } [ ] ") are ASCII; a non-ASCII
		// byte is only valid inside a string, so we track string/escape state and never
		// reject on byte value -- only on nesting depth and delimiter balance.
		int32 Depth = 0;
		bool bInString = false;
		bool bEscape = false;
		for (int32 Index = 0; Index < Data.Num(); ++Index)
		{
			const uint8 Byte = Data[Index];
			if (bInString)
			{
				if (bEscape) { bEscape = false; }
				else if (Byte == '\\') { bEscape = true; }
				else if (Byte == '"') { bInString = false; }
				continue;
			}
			if (Byte == '"')
			{
				bInString = true;
			}
			else if (Byte == '{' || Byte == '[')
			{
				if (++Depth > MaxDepth)
				{
					OutError = FString::Printf(TEXT("nesting exceeds the %d bound"), MaxDepth);
					return false;
				}
			}
			else if (Byte == '}' || Byte == ']')
			{
				if (--Depth < 0)
				{
					OutError = TEXT("unbalanced delimiters");
					return false;
				}
			}
		}
		if (Depth != 0 || bInString || bEscape)
		{
			OutError = TEXT("incomplete or unterminated JSON");
			return false;
		}
		Data.Add(0);
		OutText = UTF8_TO_TCHAR(reinterpret_cast<const char*>(Data.GetData()));
		return true;
	}

	// As LoadBoundedJsonText, then deserialize into a JSON object. False + reason on any
	// bound violation or malformed JSON.
	inline bool LoadBoundedJsonObject(const FString& Path, int64 MaxBytes, int32 MaxDepth,
		TSharedPtr<FJsonObject>& OutRoot, FString& OutError)
	{
		OutRoot.Reset();
		FString Text;
		if (!LoadBoundedJsonText(Path, MaxBytes, MaxDepth, Text, OutError))
		{
			return false;
		}
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutRoot) ||
			!OutRoot.IsValid())
		{
			OutError = TEXT("not valid JSON");
			return false;
		}
		return true;
	}
}
