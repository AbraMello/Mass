// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeChaseProcessor.h"

#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"

UMassHordeChaseProcessor::UMassHordeChaseProcessor()
	: EntityQuery(*this)
{
	bAutoRegisterWithProcessingPhases = true;
	bRequiresGameThreadExecution = true;
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);
}

void UMassHordeChaseProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassHordeChaseProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	UWorld* World = Context.GetWorld();
	if (!World || World->GetNetMode() == NM_Client)
	{
		return;
	}

	UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!NavigationSystem)
	{
		return;
	}

	// Collect player positions once per frame, not once per enemy.
	TArray<FVector> PlayerLocations;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PlayerController = It->Get();
		const APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
		if (IsValid(Pawn))
		{
			PlayerLocations.Add(Pawn->GetActorLocation());
		}
	}

	if (PlayerLocations.IsEmpty())
	{
		return;
	}

	const float DeltaTime = FMath::Min(Context.GetDeltaTimeSeconds(), 0.05f);
	if (DeltaTime <= 0.0f)
	{
		return;
	}

	// Search far enough vertically to find the NavMesh on ramps and uneven terrain.
	const FVector NavProjectionExtent(100.0f, 100.0f, 1000.0f);

	EntityQuery.ForEachEntityChunk(Context, [&PlayerLocations, DeltaTime, NavigationSystem, NavProjectionExtent, this](FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			FTransform& Transform = TransformFragments[Index].GetMutableTransform();
			const FVector CurrentLocation = Transform.GetLocation();

			float BestDistanceSquared = TNumericLimits<float>::Max();
			FVector TargetLocation = FVector::ZeroVector;

			for (const FVector& PlayerLocation : PlayerLocations)
			{
				const float DistanceSquared = FVector::DistSquared2D(CurrentLocation, PlayerLocation);
				if (DistanceSquared < BestDistanceSquared)
				{
					BestDistanceSquared = DistanceSquared;
					TargetLocation = PlayerLocation;
				}
			}

			const FVector Direction = (TargetLocation - CurrentLocation).GetSafeNormal2D();
			if (Direction.IsNearlyZero() || BestDistanceSquared <= FMath::Square(StopDistance))
			{
				continue;
			}

			const FVector CandidateLocation = CurrentLocation + Direction * MoveSpeed * DeltaTime;
			FNavLocation GroundLocation;

			// Only commit the move when the destination step lies on the NavMesh.
			// This prevents enemies from continuing horizontally through gaps or off ledges.
			if (NavigationSystem->ProjectPointToNavigation(CandidateLocation, GroundLocation, NavProjectionExtent))
			{
				Transform.SetLocation(GroundLocation.Location);
				Transform.SetRotation(Direction.Rotation().Quaternion());
			}
		}
	});
}
