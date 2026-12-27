// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeActorSyncProcessor.h"

#include "MassActorSubsystem.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "VAT/MassVATActorComponent.h"
#include "AnimToTextureDataAsset.h"
#include "Components/ActorComponent.h"

namespace
{
	UAnimToTextureDataAsset* GetHordeVATDataAsset()
	{
		static TWeakObjectPtr<UAnimToTextureDataAsset> CachedAsset;
		if (!CachedAsset.IsValid())
		{
			CachedAsset = LoadObject<UAnimToTextureDataAsset>(
				nullptr,
				TEXT("/Game/Mass/VAT_Test/DA_SKM_Quinn_Simple.DA_SKM_Quinn_Simple"));
		}
		return CachedAsset.Get();
	}

	void EnsureHordeVATComponent(AActor* Actor)
	{
		static const FName VATAttachedTag(TEXT("MassVATAttached"));
		if (!IsValid(Actor) || Actor->Tags.Contains(VATAttachedTag))
		{
			return;
		}

		if (UMassVATActorComponent* Existing = Actor->FindComponentByClass<UMassVATActorComponent>())
		{
			if (!Existing->VATDataAsset)
			{
				Existing->VATDataAsset = GetHordeVATDataAsset();
			}
			Actor->Tags.AddUnique(VATAttachedTag);
			return;
		}

		UAnimToTextureDataAsset* DataAsset = GetHordeVATDataAsset();
		if (!IsValid(DataAsset))
		{
			UE_LOG(LogTemp, Warning, TEXT("Mass VAT: could not load /Game/Mass/VAT_Test/DA_SKM_Quinn_Simple"));
			return;
		}

		UMassVATActorComponent* VATComponent = NewObject<UMassVATActorComponent>(Actor, TEXT("MassVATActorComponent"));
		if (!VATComponent)
		{
			return;
		}

		VATComponent->VATDataAsset = DataAsset;
		Actor->AddInstanceComponent(VATComponent);
		Actor->Tags.AddUnique(VATAttachedTag);
		VATComponent->RegisterComponent();
	}
}

UMassHordeActorSyncProcessor::UMassHordeActorSyncProcessor()
	: EntityQuery(*this)
{
	bAutoRegisterWithProcessingPhases = true;
	bRequiresGameThreadExecution = true;
	ProcessingPhase = EMassProcessingPhase::FrameEnd;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);
}

void UMassHordeActorSyncProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassActorFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassHordeActorSyncProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms = ChunkContext.GetFragmentView<FTransformFragment>();
		const TArrayView<FMassActorFragment> ActorFragments = ChunkContext.GetMutableFragmentView<FMassActorFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			AActor* Actor = ActorFragments[Index].GetMutable();
			if (!IsValid(Actor))
			{
				continue;
			}

			EnsureHordeVATComponent(Actor);

			// Mass is authoritative. Teleport-style sync bypasses capsule collision
			// so a visual Character cannot be left behind by its collision shape.
			Actor->SetActorTransform(Transforms[Index].GetTransform(), false, nullptr, ETeleportType::TeleportPhysics);
		}
	});
}
