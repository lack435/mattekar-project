#pragma once

#include "AcDungeonGenerationFamily.h"
#include "AcDungeonRecipeFamily.h"

class UTexture;

/** Fitted three-way clay banks and their connecting warm bends. Each native cell streams its own surface. */
class FAcExcavatedPassage final : public IAcDungeonGenerationFamily
{
  public:
	const TCHAR* GetLogName() const override { return TEXT("EarthTunnelJunction"); }
	bool HasSettled() override { return true; }
	bool OwnsCell() const override { return true; }
	FJob MakeJob(const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block) override;
	void Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId, int32 Record,
	           const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell) override;
	FName GetPieceTag() const override { return TEXT("MattekarEarthTunnelJunction"); }
	FName GetBindingTag(const FJsonObject&, int32) const override { return TEXT("MattekarEarthTunnelJunctionBound"); }
	void OnAttached(UStaticMeshComponent& Shell, const FJsonObject&, const TArray<UStaticMeshComponent*>& Pieces) override;
	void Reset() override
	{
		Session.Reset();
		SourceTextures.Reset();
	}
	void Reload() override
	{
		Session = MakeShared<AcDungeonRecipeGenerator::FSession>();
		SourceTextures.Reset();
	}

  private:
	TSharedPtr<AcDungeonRecipeGenerator::FSession> Session = MakeShared<AcDungeonRecipeGenerator::FSession>();
	TMap<TWeakObjectPtr<UStaticMeshComponent>, TArray<TWeakObjectPtr<UTexture>>> SourceTextures;
};
