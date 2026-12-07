#pragma once

#include "Commandlets/Commandlet.h"

#include "AcPayloadTextureBakeCommandlet.generated.h"

/**
 * Encodes an authored payload's PNG maps to GPU-ready DDS beside them (#4394): block-compressed
 * with a full mip chain by the engine's own texture build, so the runtime uploads them as they are
 * instead of decoding uncompressed single-mip PNGs.
 *
 *   -run=AcBridgeEditor.AcPayloadTextureBake -Directory=<payload directory>
 *   -run=AcBridgeEditor.AcPayloadTextureBake -DirectoryList=<file of directories, one per line>
 *
 * base-color.png, emissive.png, faces.png and faces-glow.png become BC7 sRGB, normal.png and regions-skin-cloth-metal.png BC7
 * linear, roughness.png, metallic.png and mail.png BC4 (their red channel, which the material samples). Each
 * <map>.png present writes <map>.dds; other files are untouched. tools/creature_pilot records the
 * hashes (workflow bake-textures).
 */
UCLASS()
class UAcPayloadTextureBakeCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
