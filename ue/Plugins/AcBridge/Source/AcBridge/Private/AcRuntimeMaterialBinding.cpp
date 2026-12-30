#include "AcRuntimeMaterialBinding.h"

#include "AcDomainProfile.h"
#include "AcCore/AcByteReader.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeTexture.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	constexpr uint32 AcmbHeaderBytes = 64;
	// ACMB v2 carries a per-binding policy word at offset 52 (v1 kept those bytes reserved-zero).
	// Bit 0 is retired: it kept fractional-border additive art on a plain linear sum (#1226), which
	// hid dim additive art over lit scenes (#4097). Local sets written before then may still carry
	// it, so it is accepted and ignored; every additive binding takes retail's add. Bytes
	// 56..63 stay reserved (zero). See datpipe RuntimeMaterialBindingCodec.cs.
	constexpr int32 AcmbPolicyFlagsOffset = 52;
	constexpr uint32 AcmbRetiredLinearAdditivePolicy = 0x1;
	constexpr uint32 AcmbKnownPolicyFlags = AcmbRetiredLinearAdditivePolicy;
	constexpr uint32 AcmbKnownSurfaceFlags = 0xD0030377;
	constexpr uint32 AcmbBaseMask = 0x7;
	constexpr uint32 AcmbBaseSolid = 0x1;
	constexpr uint32 AcmbBaseImage = 0x2;
	constexpr uint32 AcmbBaseClipMap = 0x4;
	constexpr uint32 AcmbTranslucent = 0x10;
	constexpr uint32 AcmbDiffuse = 0x20;
	constexpr uint32 AcmbLuminous = 0x40;
	constexpr uint32 AcmbAlpha = 0x100;
	constexpr uint32 AcmbInvAlpha = 0x200;
	constexpr uint32 AcmbAdditive = 0x10000;
	constexpr uint32 AcmbStippled = 0x40000000;
	constexpr uint32 AcmbInvertedAlphaTextureFlag = 1;

	uint16 AcmbLittle16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) |
			(static_cast<uint16>(Data[1]) << 8);
	}

	uint32 AcmbLittle32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) |
			(static_cast<uint32>(Data[1]) << 8) |
			(static_cast<uint32>(Data[2]) << 16) |
			(static_cast<uint32>(Data[3]) << 24);
	}

	float AcmbFloat(const uint8* Data)
	{
		const uint32 Bits = AcmbLittle32(Data);
		float Value = 0.0f;
		FMemory::Memcpy(&Value, &Bits, sizeof(Value));
		return Value;
	}

	bool AcmbZero(const uint8* Data, int32 Bytes)
	{
		for (int32 Index = 0; Index < Bytes; ++Index)
		{
			if (Data[Index] != 0) return false;
		}
		return true;
	}

	bool AcmbFail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}

	EAcRuntimeMaterialBlendMode AcmbSelectBlend(uint32 SurfaceType, float Translucency)
	{
		if ((SurfaceType & AcmbAdditive) != 0)
		{
			return EAcRuntimeMaterialBlendMode::Additive;
		}
		if ((SurfaceType & (AcmbTranslucent | AcmbAlpha | AcmbInvAlpha)) != 0 ||
			Translucency > 0.0f)
		{
			return EAcRuntimeMaterialBlendMode::Translucent;
		}
		if ((SurfaceType & (AcmbBaseClipMap | AcmbStippled)) != 0)
		{
			return EAcRuntimeMaterialBlendMode::Masked;
		}
		return EAcRuntimeMaterialBlendMode::Opaque;
	}

	const TCHAR* AcmbMasterPath(EAcRuntimeMaterialBlendMode BlendMode, float EmissiveScale)
	{
		switch (BlendMode)
		{
		case EAcRuntimeMaterialBlendMode::Opaque:
			return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque");
		case EAcRuntimeMaterialBlendMode::Masked:
			return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface.M_RuntimeContentSurface");
		case EAcRuntimeMaterialBlendMode::Translucent:
			return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentTranslucent.M_RuntimeContentTranslucent");
		case EAcRuntimeMaterialBlendMode::Additive:
			// Retail draws texel * min(1, light + luminosity). At full luminosity no light shows, and the
			// add is composed after the tone curve as retail's display-space add (#8361). Below it (the
			// spire crown beam is luminosity 0) the light share needs the scene's lighting, exposure and
			// tone curve, so the Lit twin draws in the pre-tonemap pass.
			return EmissiveScale >= 1.0f
				? TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentAdditive.M_RuntimeContentAdditive")
				: TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentAdditiveLit.M_RuntimeContentAdditiveLit");
		default:
			return nullptr;
		}
	}
}

bool FAcRuntimeMaterialBinding::Decode(
	const TArray<uint8>& Payload,
	FAcRuntimeMaterialBindingData& Out,
	FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() != static_cast<int32>(AcmbHeaderBytes) ||
		FMemory::Memcmp(Payload.GetData(), "ACMB", 4) != 0)
	{
		return AcmbFail(OutError, TEXT("runtime material binding header is invalid"));
	}
	const uint8* Header = Payload.GetData();
	const uint16 Major = AcmbLittle16(Header + 4);
	if ((Major != 1 && Major != 2) || AcmbLittle16(Header + 6) != 0 ||
		AcmbLittle32(Header + 8) != AcmbHeaderBytes)
	{
		return AcmbFail(OutError, TEXT("runtime material binding structure is unsupported"));
	}
	if (Major == 1)
	{
		// v1: the whole tail is reserved and must be zero -- no policy word exists.
		if (!AcmbZero(Header + AcmbPolicyFlagsOffset, 12))
		{
			return AcmbFail(OutError, TEXT("runtime material binding structure is unsupported"));
		}
	}
	else
	{
		const uint32 Policy = AcmbLittle32(Header + AcmbPolicyFlagsOffset);
		if ((Policy & ~AcmbKnownPolicyFlags) != 0 || !AcmbZero(Header + AcmbPolicyFlagsOffset + 4, 8))
		{
			return AcmbFail(OutError, TEXT("runtime material binding structure is unsupported"));
		}
	}
	Out.SurfaceId = AcmbLittle32(Header + 12);
	Out.SurfaceType = AcmbLittle32(Header + 16);
	Out.TextureSourceId = AcmbLittle32(Header + 20);
	Out.PaletteId = AcmbLittle32(Header + 24);
	Out.ColorArgb = AcmbLittle32(Header + 28);
	Out.Translucency = AcmbFloat(Header + 32);
	Out.Luminosity = AcmbFloat(Header + 36);
	Out.Diffuse = AcmbFloat(Header + 40);
	const uint32 BlendValue = AcmbLittle32(Header + 44);
	Out.TextureFlags = AcmbLittle32(Header + 48);
	const uint32 BaseType = Out.SurfaceType & AcmbBaseMask;
	// Base1ClipMap alters the encoded pixels but shares TextureSourceId/PaletteId with a plain
	// Base1Image binding, so it is folded into the runtime texture identity (free bit 30, since
	// palette ids only use the 0x04 high byte) exactly as the datpipe producer does -- otherwise a
	// clipmap and a plain binding of the same texture would resolve to one ACTX record with the
	// wrong pixels (the spike's clipmap texture-key finding).
	Out.TextureVariant = Out.PaletteId |
		((Out.TextureFlags & AcmbInvertedAlphaTextureFlag) << 31) |
		(BaseType == AcmbBaseClipMap ? (1u << 30) : 0u);
	const bool bTextured = BaseType == AcmbBaseImage || BaseType == AcmbBaseClipMap;
	if ((Out.SurfaceId != 0 && (Out.SurfaceId >> 24) != 0x08) ||
		(Out.SurfaceType & ~AcmbKnownSurfaceFlags) != 0 ||
		(BaseType != AcmbBaseSolid && !bTextured) ||
		!FMath::IsFinite(Out.Translucency) || !FMath::IsFinite(Out.Luminosity) ||
		!FMath::IsFinite(Out.Diffuse) ||
		(Out.TextureFlags & ~AcmbInvertedAlphaTextureFlag) != 0)
	{
		return AcmbFail(OutError, TEXT("runtime material binding values are invalid"));
	}
	if ((bTextured && (Out.TextureSourceId >> 24) != 0x05 &&
		 (Out.TextureSourceId >> 24) != 0x06) ||
		(!bTextured && (Out.TextureSourceId != 0 || Out.PaletteId != 0)) ||
		(Out.PaletteId != 0 && (Out.PaletteId >> 24) != 0x04))
	{
		return AcmbFail(OutError, TEXT("runtime material binding dependencies are invalid"));
	}
	const uint32 ExpectedTextureFlags = (Out.SurfaceType & AcmbInvAlpha) != 0
		? AcmbInvertedAlphaTextureFlag : 0;
	if (Out.TextureFlags != ExpectedTextureFlags)
	{
		return AcmbFail(OutError, TEXT("runtime material binding texture flags are non-canonical"));
	}
	if (BlendValue > static_cast<uint32>(EAcRuntimeMaterialBlendMode::Additive))
	{
		return AcmbFail(OutError, TEXT("runtime material binding blend mode is invalid"));
	}
	Out.BlendMode = static_cast<EAcRuntimeMaterialBlendMode>(BlendValue);
	if (Out.BlendMode != AcmbSelectBlend(Out.SurfaceType, Out.Translucency))
	{
		return AcmbFail(OutError, TEXT("runtime material binding blend mode is non-canonical"));
	}
	return true;
}

bool FAcRuntimeMaterialBinding::DecodeDatSurface(uint32 SurfaceId, TConstArrayView<uint8> Bytes,
	FAcRuntimeMaterialBindingData& Out)
{
	FAcRuntimeMaterialBindingData Data;
	Data.SurfaceId = SurfaceId;
	AcCore::FByteReader Reader(Bytes.GetData(), Bytes.Num());
	Reader.ReadU32(Data.SurfaceType);
	const uint32 BaseType = Data.SurfaceType & AcmbBaseMask;
	if (BaseType == AcmbBaseSolid)
	{
		Reader.ReadU32(Data.ColorArgb);
	}
	else if (BaseType == AcmbBaseImage || BaseType == AcmbBaseClipMap)
	{
		Reader.ReadU32(Data.TextureSourceId);
		Reader.ReadU32(Data.PaletteId);
		if ((Data.TextureSourceId >> 24) != 0x05 && (Data.TextureSourceId >> 24) != 0x06)
		{
			return false;
		}
	}
	else
	{
		return false;
	}
	Reader.ReadF32(Data.Translucency);
	Reader.ReadF32(Data.Luminosity);
	Reader.ReadF32(Data.Diffuse);
	if (Reader.HasFailed() || Reader.GetRemaining() || !FMath::IsFinite(Data.Translucency) ||
		!FMath::IsFinite(Data.Luminosity) || !FMath::IsFinite(Data.Diffuse))
	{
		return false;
	}
	Data.TextureFlags = (Data.SurfaceType & AcmbInvAlpha) != 0 ? AcmbInvertedAlphaTextureFlag : 0;
	Data.BlendMode = AcmbSelectBlend(Data.SurfaceType, Data.Translucency);
	Out = Data;
	return true;
}

bool FAcRuntimeMaterialBinding::CreateTransient(
	const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
	const FAcRuntimeMaterialBindingData& Data,
	FAcRuntimeMaterialInstance& Out,
	FString& OutError)
{
	TUniquePtr<FAcRuntimeTextureData> TextureData;
	if (Data.TextureSourceId != 0)
	{
		TArray<uint8> TexturePayload;
		TextureData = MakeUnique<FAcRuntimeTextureData>();
		if (!Archive->Read(
				EAcRuntimeContentKind::Texture2D,
				Data.TextureSourceId,
				Data.TextureVariant,
				TexturePayload,
				OutError) ||
			!FAcRuntimeTexture::Decode(TexturePayload, *TextureData, OutError))
		{
			return false;
		}
	}
	return CreateTransient(Data, TextureData.Get(), Out, OutError);
}

bool FAcRuntimeMaterialBinding::CreateTransient(
	const FAcRuntimeMaterialBindingData& Data,
	const FAcRuntimeTextureData* TextureData,
	FAcRuntimeMaterialInstance& Out,
	FString& OutError)
{
	check(IsInGameThread());
	Out = {};
	OutError.Reset();
	if ((Data.TextureSourceId == 0) != (TextureData == nullptr))
	{
		return AcmbFail(OutError, TEXT("runtime material texture preparation disagrees with binding"));
	}
	if (TextureData != nullptr)
	{
		Out.Texture = FAcRuntimeTexture::CreateTransient(*TextureData, OutError);
		if (Out.Texture == nullptr) return false;
	}
	TStrongObjectPtr<UTexture2D> TextureOwner(Out.Texture);
	return CreateTransientWithTexture(Data, TextureOwner.Get(), Out, OutError);
}

bool FAcRuntimeMaterialBinding::CreateTransientWithTexture(
	const FAcRuntimeMaterialBindingData& Data,
	UTexture2D* Texture,
	FAcRuntimeMaterialInstance& Out,
	FString& OutError)
{
	check(IsInGameThread());
	Out = {};
	OutError.Reset();
	if ((Data.TextureSourceId == 0) != (Texture == nullptr))
	{
		return AcmbFail(OutError, TEXT("runtime material texture object disagrees with binding"));
	}
	Out.Texture = Texture;
	float EmissiveScale = FMath::Clamp(Data.Luminosity, 0.0f, 16.0f);
	if ((Data.SurfaceType & AcmbLuminous) != 0 && EmissiveScale == 0.0f)
	{
		EmissiveScale = 1.0f;
	}
	const TCHAR* MasterPath = AcmbMasterPath(Data.BlendMode, EmissiveScale);
	UMaterialInterface* Master = nullptr;
	{
		AcDomainProfile::FStep Step(TEXT("material master"));
		Master = MasterPath == nullptr ? nullptr : LoadObject<UMaterialInterface>(nullptr, MasterPath);
	}
	if (Master == nullptr)
	{
		return AcmbFail(OutError, TEXT("cooked runtime material master is unavailable"));
	}
	Out.Material = UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
	if (Out.Material == nullptr)
	{
		return AcmbFail(OutError, TEXT("runtime material instance allocation failed"));
	}
	const bool bTextured = Data.TextureSourceId != 0;
	const FColor SourceColor(
		static_cast<uint8>(Data.ColorArgb >> 16),
		static_cast<uint8>(Data.ColorArgb >> 8),
		static_cast<uint8>(Data.ColorArgb),
		static_cast<uint8>(Data.ColorArgb >> 24));
	FLinearColor BaseColorFactor = bTextured
		? FLinearColor::White : FLinearColor::FromSRGBColor(SourceColor);
	const float DiffuseScale = (Data.SurfaceType & AcmbDiffuse) != 0
		? FMath::Clamp(Data.Diffuse, 0.0f, 1.0f) : 1.0f;
	Out.Material->SetVectorParameterValue(TEXT("BaseColorFactor"), BaseColorFactor);
	Out.Material->SetScalarParameterValue(TEXT("BaseAlphaFactor"), BaseColorFactor.A);
	Out.Material->SetScalarParameterValue(TEXT("HasTexture"), bTextured ? 1.0f : 0.0f);
	Out.Material->SetScalarParameterValue(TEXT("DiffuseScale"), DiffuseScale);
	Out.Material->SetScalarParameterValue(TEXT("EmissiveScale"), EmissiveScale);
	Out.Material->SetScalarParameterValue(
		TEXT("OpacityScale"), 1.0f - FMath::Clamp(Data.Translucency, 0.0f, 1.0f));
	Out.Material->SetScalarParameterValue(TEXT("VFlip"), 1.0f);
	if (Out.Texture != nullptr)
	{
		Out.Material->SetTextureParameterValue(TEXT("BaseColor"), Out.Texture);
	}
	return true;
}
