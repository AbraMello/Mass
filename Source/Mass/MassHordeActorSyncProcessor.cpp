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
		if (!IsValid(Actor) || Actor->FindComponentByClass<UMassVATActorComponent>())
		{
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
