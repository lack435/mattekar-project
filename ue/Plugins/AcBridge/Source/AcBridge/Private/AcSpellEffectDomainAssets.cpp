#include "AcSpellEffectDomain.h"

#include "AcBridgeLog.h"
#include "AcCreatureEffectTable.h"
#include "AcEffectsDomain.h"
#include "AcSpellAuraTable.h"
#include "AcSpellCastingTable.h"
#include "AcSpellProjectileTable.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraSystem.h"

static UNiagaraSystem* AcLoadSpellSystem(const FString& Path)
{
	if (Path.IsEmpty())
	{
		return nullptr;
	}
	UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, *Path);
	if (!System)
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Spell effect system %s did not load; its retail emitters stay"), *Path);
	}
	return System;
}

void UAcSpellEffectDomain::CancelLookAssetPrewarm()
{
	if (LookPrewarmHandle.IsValid())
	{
		LookPrewarmHandle->CancelHandle();
		LookPrewarmHandle.Reset();
	}
}

void UAcSpellEffectDomain::ResetLookAssetState()
{
	CancelLookAssetPrewarm();
	bLookPrewarmRequested = false;
	const FAcSpellProjectileTable& Table = FAcSpellProjectileTable::Shipped();
	const FAcSpellAuraTable& AuraTable = FAcSpellAuraTable::Shipped();
	const FAcCreatureEffectTable& CreatureTable = FAcCreatureEffectTable::Shipped();
	FlightSystems.Reset();
	ImpactSystems.Reset();
	FlightSystems.SetNum(Table.GetLookCount());
	ImpactSystems.SetNum(Table.GetLookCount());
	FlightLoaded.Init(false, Table.GetLookCount());
	ImpactLoaded.Init(false, Table.GetLookCount());
	AuraSystems.Reset();
	AuraSheens.Reset();
	AuraSystems.SetNum(AuraTable.GetLookCount());
	AuraSheens.SetNum(AuraTable.GetLookCount());
	AuraLoaded.Init(false, AuraTable.GetLookCount());
	WindupSystem = nullptr;
	bWindupLoaded = false;
	CreatureSystems.Reset();
	CreatureSystems.SetNum(CreatureTable.GetLookCount());
	CreatureLoaded.Init(false, CreatureTable.GetLookCount());
}

void UAcSpellEffectDomain::StartAsyncLookAssetPrewarm()
{
	if (bLookPrewarmRequested)
	{
		return;
	}
	bLookPrewarmRequested = true;
	const FAcSpellProjectileTable& Table = FAcSpellProjectileTable::Shipped();
	const FAcSpellAuraTable& AuraTable = FAcSpellAuraTable::Shipped();
	const FAcCreatureEffectTable& CreatureTable = FAcCreatureEffectTable::Shipped();
	TArray<FSoftObjectPath> Paths;
	auto QueueIfUnloaded = [&Paths](const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return;
		}
		const FSoftObjectPath SoftPath(Path);
		if (SoftPath.IsValid() && !SoftPath.ResolveObject())
		{
			Paths.AddUnique(SoftPath);
		}
	};
	for (int32 Look = 0; Look < Table.GetLookCount(); ++Look)
	{
		const FAcSpellProjectileLook* Entry = Table.GetLook(Look);
		if (!FlightLoaded.IsValidIndex(Look) || !FlightLoaded[Look])
		{
			QueueIfUnloaded(Entry->SystemPath);
		}
		if (!ImpactLoaded.IsValidIndex(Look) || !ImpactLoaded[Look])
		{
			QueueIfUnloaded(Entry->ImpactSystemPath);
		}
	}
	for (int32 Look = 0; Look < AuraTable.GetLookCount(); ++Look)
	{
		if (!AuraLoaded.IsValidIndex(Look) || !AuraLoaded[Look])
		{
			const FAcSpellAuraLook* Entry = AuraTable.GetLook(Look);
			QueueIfUnloaded(Entry->SystemPath);
			QueueIfUnloaded(Entry->SheenPath);
		}
	}
	if (!bWindupLoaded)
	{
		QueueIfUnloaded(FAcSpellCastingTable::Shipped().GetSystemPath());
	}
	for (int32 Look = 0; Look < CreatureTable.GetLookCount(); ++Look)
	{
		if (!CreatureLoaded.IsValidIndex(Look) || !CreatureLoaded[Look])
		{
			QueueIfUnloaded(CreatureTable.GetLook(Look)->SystemPath);
		}
	}
	if (Paths.IsEmpty())
	{
		FinalizePrewarmedLookAssets();
	}
	else if (UAssetManager::IsInitialized())
	{
		LookPrewarmHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
			MoveTemp(Paths),
			FStreamableDelegate::CreateWeakLambda(this, [this]()
			{
				FinalizePrewarmedLookAssets();
			}));
	}
}

void UAcSpellEffectDomain::EnsureProjectileLookLoaded(int32 Look, bool bImpact)
{
	TArray<bool>& Loaded = bImpact ? ImpactLoaded : FlightLoaded;
	if (!Loaded.IsValidIndex(Look) || Loaded[Look])
	{
		return;
	}
	Loaded[Look] = true;
	const FAcSpellProjectileLook* Entry = FAcSpellProjectileTable::Shipped().GetLook(Look);
	if (!Entry)
	{
		return;
	}
	if (bImpact)
	{
		ImpactSystems[Look] = AcLoadSpellSystem(Entry->ImpactSystemPath);
	}
	else
	{
		FlightSystems[Look] = AcLoadSpellSystem(Entry->SystemPath);
	}
}

void UAcSpellEffectDomain::EnsureAuraLookLoaded(int32 Look)
{
	if (!AuraLoaded.IsValidIndex(Look) || AuraLoaded[Look])
	{
		return;
	}
	AuraLoaded[Look] = true;
	const FAcSpellAuraLook* Entry = FAcSpellAuraTable::Shipped().GetLook(Look);
	if (!Entry)
	{
		return;
	}
	AuraSystems[Look] = AcLoadSpellSystem(Entry->SystemPath);
	if (!Entry->SheenPath.IsEmpty())
	{
		AuraSheens[Look] = LoadObject<UMaterialInterface>(nullptr, *Entry->SheenPath);
		if (!AuraSheens[Look])
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Spell aura sheen %s did not load; %s plays without it"),
				*Entry->SheenPath, *Entry->Name);
		}
	}
}

void UAcSpellEffectDomain::EnsureWindupLoaded()
{
	if (bWindupLoaded)
	{
		return;
	}
	bWindupLoaded = true;
	WindupSystem = AcLoadSpellSystem(FAcSpellCastingTable::Shipped().GetSystemPath());
}

void UAcSpellEffectDomain::EnsureCreatureLookLoaded(int32 Look)
{
	if (!CreatureLoaded.IsValidIndex(Look) || CreatureLoaded[Look])
	{
		return;
	}
	CreatureLoaded[Look] = true;
	if (const FAcCreatureEffectLook* Entry = FAcCreatureEffectTable::Shipped().GetLook(Look))
	{
		// A hide-only look has no system to load.
		CreatureSystems[Look] = AcLoadSpellSystem(Entry->SystemPath);
	}
}

void UAcSpellEffectDomain::FinalizePrewarmedLookAssets()
{
	for (int32 Look = 0; Look < FlightSystems.Num(); ++Look)
	{
		EnsureProjectileLookLoaded(Look, false);
		EnsureProjectileLookLoaded(Look, true);
	}
	for (int32 Look = 0; Look < AuraSystems.Num(); ++Look)
	{
		EnsureAuraLookLoaded(Look);
	}
	EnsureWindupLoaded();
	for (int32 Look = 0; Look < CreatureSystems.Num(); ++Look)
	{
		EnsureCreatureLookLoaded(Look);
	}
	LookPrewarmHandle.Reset();
	if (Effects)
	{
		Effects->InvalidateNativePresentation();
	}
}

void UAcSpellEffectDomain::LoadLookAssets()
{
	ResetLookAssetState();
	bLookPrewarmRequested = true;
	for (int32 Look = 0; Look < FlightSystems.Num(); ++Look)
	{
		EnsureProjectileLookLoaded(Look, false);
		EnsureProjectileLookLoaded(Look, true);
	}
	for (int32 Look = 0; Look < AuraSystems.Num(); ++Look)
	{
		EnsureAuraLookLoaded(Look);
	}
	EnsureWindupLoaded();
	for (int32 Look = 0; Look < CreatureSystems.Num(); ++Look)
	{
		EnsureCreatureLookLoaded(Look);
	}
}

void UAcSpellEffectDomain::ReloadLooks()
{
	ReleaseAll();
	LoadLookAssets();
}
