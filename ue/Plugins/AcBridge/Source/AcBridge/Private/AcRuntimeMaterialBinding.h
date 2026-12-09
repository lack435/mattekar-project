#pragma once

#include "CoreMinimal.h"

class FAcRuntimeContentArchive;
struct FAcRuntimeTextureData;
class UMaterialInstanceDynamic;
class UTexture2D;

enum class EAcRuntimeMaterialBlendMode : uint32
{
	Opaque = 0,
	Masked = 1,
	Translucent = 2,
	Additive = 3,
};

struct FAcRuntimeMaterialBindingData
{
	uint32 SurfaceId = 0;
	uint32 SurfaceType = 0;
	uint32 TextureSourceId = 0;
	uint32 PaletteId = 0;
	uint32 TextureFlags = 0;
	uint32 TextureVariant = 0;
	uint32 ColorArgb = 0;
	float Translucency = 0.0f;
	float Luminosity = 0.0f;
	float Diffuse = 0.0f;
	EAcRuntimeMaterialBlendMode BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
};

struct FAcRuntimeMaterialInstance
{
	UMaterialInstanceDynamic* Material = nullptr;
	UTexture2D* Texture = nullptr;
};

class FAcRuntimeMaterialBinding
{
public:
	static constexpr uint32 StandardObjectTextureVariant = 1u << 29;

	static bool Decode(
		const TArray<uint8>& Payload,
		FAcRuntimeMaterialBindingData& Out,
		FString& OutError);
	static bool DecodeDatSurface(uint32 SurfaceId, TConstArrayView<uint8> Bytes,
		FAcRuntimeMaterialBindingData& Out);

	static bool CreateTransient(
		const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		const FAcRuntimeMaterialBindingData& Data,
		FAcRuntimeMaterialInstance& Out,
		FString& OutError);

	/** Create from worker-decoded texture data; UObject work remains on the game thread. */
	static bool CreateTransient(
		const FAcRuntimeMaterialBindingData& Data,
		const FAcRuntimeTextureData* TextureData,
		FAcRuntimeMaterialInstance& Out,
		FString& OutError);

	/** Create a MID using a game-thread-created texture shared by its resident cache entry. */
	static bool CreateTransientWithTexture(
		const FAcRuntimeMaterialBindingData& Data,
		UTexture2D* Texture,
		FAcRuntimeMaterialInstance& Out,
		FString& OutError);
};
