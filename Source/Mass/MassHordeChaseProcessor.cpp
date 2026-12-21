// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeChaseProcessor.h"

#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"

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

	UNavigationSystemV1* NavigationSystem = UNavigationSystemV1::GetCurrent(World);
	if (!NavigationSystem)
	{
		return;
	}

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

	// Project each movement step onto the NavMesh so entity Z follows ramps
	// and slopes. If no polygon is found, keep the last valid position.
	const FVector ProjectionExtent(150.0f, 150.0f, 500.0f);

	EntityQuery.ForEachEntityChunk(Context, [&PlayerLocations, DeltaTime, NavigationSystem, ProjectionExtent, this](FMassExecutionContext& ChunkContext)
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

			const FVector DesiredLocation = CurrentLocation + Direction * MoveSpeed * DeltaTime;
			FNavLocation GroundLocation;
			if (!NavigationSystem->ProjectPointToNavigation(DesiredLocation, GroundLocation, ProjectionExtent))
			{
				continue;
			}

			Transform.SetLocation(GroundLocation.Location);
			Transform.SetRotation(Direction.Rotation().Quaternion());
		}
	});
}
