#pragma once

#include "CoreMinimal.h"
#include "MattekarPlayerSettings.h"

class FConfigFile;

enum class EMattekarProfileLoadAction : uint8
{
	FreshV7,
	PreserveV7,
	MigrateV5ToV7,
	MigrateV6ToV7,
	MigratePreV5,
	RecoverClassic
};

/** Pre-generation facts used to classify the closed v5/v6/v7 profile boundary. */
struct FMattekarProfileProbe
{
	bool bWritableUserFileExisted = false;
	bool bReadable = false;
	bool bHasNonWhitespaceInput = false;
	bool bAnySectionPresent = false;
	bool bSettingsSectionPresent = false;
	bool bSchemaPresent = false;
	bool bSchemaValid = false;
	int32 SchemaVersion = 0;
	bool bV5PayloadValid = false;
	bool bV6PayloadValid = false;
	bool bV7PayloadValid = false;
	bool bV6BiomeQualityRepaired = false;
	bool bV6WaterQualityRepaired = false;
	/** A v6/v7 profile without a valid CharacterDetail (#4534): written before the key, or invalid. The
	 *  owner derives it from the committed Overall Quality (ResolveLoadedCharacterDetail). */
	bool bCharacterDetailDerived = false;
};

struct FMattekarV5UserLayer
{
	FMattekarRenditionSelection Renditions;
	bool bReduceEnvironmentalMotion = false;
	EMattekarProfileOriginV1 Origin = EMattekarProfileOriginV1::FreshV5;
};

struct FMattekarV7UserLayer
{
	FMattekarRenditionSelection Renditions;
	bool bReduceEnvironmentalMotion = false;
	EMattekarProfileOriginV1 Origin = EMattekarProfileOriginV1::FreshV5;
	EAcBiomeDressingQuality BiomeDressingQuality = EAcBiomeDressingQuality::High;
	EAcWaterQuality WaterQuality = EAcWaterQuality::High;
	bool bSurfaceDetailEnabled = true;
	EAcCharacterDetail CharacterDetail = EAcCharacterDetail::High;
};

/**
 * The durable user-layer codec shared by the settings owner (MattekarPlayerSettings.cpp)
 * and the probe/classifier (MattekarPlayerSettingsMigration.cpp, which defines these).
 * The section name, keys and enum spellings are the persisted MattekarUser.ini format.
 */
namespace MattekarPlayerSettingsCodec
{
	inline constexpr const TCHAR* SettingsSection = TEXT("/Script/AcBridge.MattekarPlayerSettings");

	/** Write the durable v7 keys (schema, renditions, origin, qualities) into Config. */
	void ApplyDurableV7Keys(FConfigFile& Config, const FMattekarV7UserLayer& Values);
	FMattekarV7UserLayer CaptureV7UserLayer(const UMattekarPlayerSettings& Settings);
	/** Serialize a candidate to UTF-8, adding and round-tripping the v7 keys when required. */
	bool SerializeConfigCandidate(
		const FConfigFile& Config,
		const FString& Filename,
		const FMattekarV7UserLayer* RequiredV7Values,
		TArray<uint8>& OutBytes,
		FString& OutError);
	/** Seed biome/water quality and character detail from the v5 overall level, then honor explicit user keys. */
	void ApplyV5QualityMigration(
		const FString& Filename, int32 Overall, UMattekarPlayerSettings& Settings);
	/**
	 * The Character Detail a loaded v6/v7 profile keeps (#4534): Loaded when the probe found a valid key, else the
	 * tier of the committed Overall Quality level (0..3 map 1:1; High for Custom or out of range).
	 */
	EAcCharacterDetail ResolveLoadedCharacterDetail(
		const FMattekarProfileProbe& Probe, EAcCharacterDetail Loaded, int32 Overall);
}

namespace MattekarPlayerSettingsMigration
{
	FMattekarProfileProbe ProbeUserLayer(const FString& Filename);
	FMattekarProfileProbe ProbeUserLayerContents(
		bool bWritableUserFileExisted,
		bool bReadSucceeded,
		FStringView Contents,
		const FString& FileHint = TEXT("MattekarUser.ini"));
	EMattekarProfileLoadAction Classify(const FMattekarProfileProbe& Probe);
	// Test-only adapters retain byte-level migration and config-elision coverage without
	// exposing a second production persistence path beside the settings owner.
#if WITH_DEV_AUTOMATION_TESTS
	/** The load action consumed by the most recent LoadAndMigrate call. */
	TOptional<EMattekarProfileLoadAction> GetLastProfileLoadActionForProof();
	bool PersistUserLayer(
		const FString& Filename,
		const FMattekarV7UserLayer& Values,
		FString& OutError);
	bool ReadUserLayer(const FString& Filename, FMattekarV7UserLayer& OutValues);
	FMattekarV7UserLayer MigrateV5QualitiesForProof(FStringView Contents, int32 Overall);
	/** Keep v7 values explicit when Unreal later writes the cached config branch. */
	bool ProtectUserLayerInConfigCache(
		FConfigFile& CachedUserLayer,
		const FMattekarV7UserLayer& Values);
	bool ProtectUserLayerForFlush(
		FConfigFile& CachedUserLayer,
		FConfigFile& ComparisonSource,
		const FMattekarV7UserLayer& Values);
#endif
}
