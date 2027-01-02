// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeActorSyncProcessor.h"
#include "MassHordeEnemyTrait.h"

#include "MassActorSubsystem.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "VAT/MassVATActorComponent.h"
#include "AnimToTextureDataAsset.h"
#include "Components/ActorComponent.h"
#include "Components/StaticMeshComponent.h"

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
	EntityQuery.AddRequirement<FMassHordeVisualFacingFragment>(EMassFragmentAccess::ReadOnly);
}

void UMassHordeActorSyncProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	const float DeltaTime = FMath::Min(Context.GetDeltaTimeSeconds(), 0.05f);
	EntityQuery.ForEachEntityChunk(Context, [DeltaTime](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms = ChunkContext.GetFragmentView<FTransformFragment>();
		const TArrayView<FMassActorFragment> ActorFragments = ChunkContext.GetMutableFragmentView<FMassActorFragment>();
		const TConstArrayView<FMassHordeVisualFacingFragment> VisualFacings =
			ChunkContext.GetFragmentView<FMassHordeVisualFacingFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			AActor* Actor = ActorFragments[Index].GetMutable();
			if (!IsValid(Actor))
			{
				continue;
			}

			EnsureHordeVATComponent(Actor);

			// Mass controls world position only. Keep the Actor/root rotation untouched
			// and rotate the VAT StaticMeshComponent as a visual-only operation.
			Actor->SetActorLocation(Transforms[Index].GetTransform().GetLocation(), false, nullptr, ETeleportType::TeleportPhysics);

			const FVector FacingDirection = VisualFacings[Index].Direction.GetSafeNormal2D();
			if (!FacingDirection.IsNearlyZero())
			{
				UStaticMeshComponent* VATMesh = nullptr;
				if (UMassVATActorComponent* VATComponent = Actor->FindComponentByClass<UMassVATActorComponent>())
				{
					VATMesh = VATComponent->TargetMesh;
				}
				if (!IsValid(VATMesh))
				{
					VATMesh = Actor->FindComponentByClass<UStaticMeshComponent>();
				}
				if (IsValid(VATMesh))
				{
					if (UMassVATActorComponent* VATComponent = Actor->FindComponentByClass<UMassVATActorComponent>())
					{
						VATComponent->SetVisualOrientation(FacingDirection, VisualFacings[Index].Up, DeltaTime);
					}
					else
					{
						const FRotator DesiredRotation(0.0f, FacingDirection.Rotation().Yaw, 0.0f);
						VATMesh->SetWorldRotation(FMath::RInterpTo(VATMesh->GetComponentRotation(), DesiredRotation, DeltaTime, 12.0f));
					}
				}
			}
		}
	});
}
