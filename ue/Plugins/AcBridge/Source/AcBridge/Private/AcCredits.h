#pragma once

#include "CoreMinimal.h"

/** One section of the Credits page: a heading and the lines under it. */
struct FAcCreditsSection
{
	FString Heading;
	TArray<FString> Lines;
};

/**
 * The Credits page's third-party entries (#1809). They come from the same manifest the player
 * bundle's THIRD-PARTY-NOTICES.md is written from (licenses/components.json, staged as
 * Content/Mattekar/UI/Credits/components.json), so the page and the bundle cannot disagree.
 * The attribution the licences ask for rides in the manifest's statements: Epic's notice
 * lines, the NVIDIA RTX mark (ADR 0004, 2026-09-27).
 */
namespace AcCredits
{
	/** The staged manifest, under the project's Content folder. */
	FString ManifestPath();

	/**
	 * The manifest's third-party components as credits sections, in manifest order: the
	 * component's name, "By <maker>. <use>.", "Licence: <licence>." and its statements
	 * with {year}, {registered} and {dash} filled in. Mattekar's own entry (`own`) is not
	 * listed, nor a component whose `game_plugin` is not in this build. False, with
	 * OutError, when the document is not a manifest.
	 */
	bool Parse(const FString& Json, TFunctionRef<bool(const FString&)> IsPluginPresent, int32 Year,
		TArray<FAcCreditsSection>& OutSections, FString& OutError);

	/** Whether the named plugin is enabled in this build. */
	bool IsPluginPresent(const FString& PluginName);

	/** Read and parse the staged manifest; empty (and logged) when it cannot be read. */
	TArray<FAcCreditsSection> Load();
}
