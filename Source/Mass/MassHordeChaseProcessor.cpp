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

	// Build a lightweight 2D spatial grid from the current entity positions.
	// This avoids an expensive all-enemies-versus-all-enemies comparison.
	constexpr float CellSize = 250.0f;
	constexpr float SeparationRadius = 190.0f;
	constexpr float SeparationRadiusSquared = SeparationRadius * SeparationRadius;
	constexpr float SeparationStrength = 2.0f;
	const FVector ProjectionExtent(150.0f, 150.0f, 500.0f);

	TMap<FIntPoint, TArray<FVector>> SpatialGrid;
	const auto ToCell = [CellSize](const FVector& Location) -> FIntPoint
	{
		return FIntPoint(
			FMath::FloorToInt(Location.X / CellSize),
			FMath::FloorToInt(Location.Y / CellSize));
	};

	// Pass one: collect all positions before moving anything this frame.
	EntityQuery.ForEachEntityChunk(Context, [&SpatialGrid, &ToCell](FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Location = TransformFragments[Index].GetTransform().GetLocation();
			SpatialGrid.FindOrAdd(ToCell(Location)).Add(Location);
		}
	});

	// Pass two: chase the nearest player while steering away from nearby enemies.
	EntityQuery.ForEachEntityChunk(Context,
		[&PlayerLocations, &SpatialGrid, &ToCell, DeltaTime, NavigationSystem, ProjectionExtent, this]
		(FMassExecutionContext& ChunkContext)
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

			const bool bWithinStopDistance = BestDistanceSquared <= FMath::Square(StopDistance);
			FVector ChaseDirection = bWithinStopDistance
				? FVector::ZeroVector
				: (TargetLocation - CurrentLocation).GetSafeNormal2D();

			FVector2D SeparationDirection = FVector2D::ZeroVector;
			const FIntPoint CenterCell = ToCell(CurrentLocation);

			// Only inspect this cell and its eight neighbors.
			for (int32 CellX = -1; CellX <= 1; ++CellX)
			{
				for (int32 CellY = -1; CellY <= 1; ++CellY)
				{
					const FIntPoint NeighborCell(CenterCell.X + CellX, CenterCell.Y + CellY);
					const TArray<FVector>* NeighborPositions = SpatialGrid.Find(NeighborCell);
					if (!NeighborPositions)
					{
						continue;
					}

					for (const FVector& OtherLocation : *NeighborPositions)
					{
						const FVector2D AwayVector(
							CurrentLocation.X - OtherLocation.X,
							CurrentLocation.Y - OtherLocation.Y);
						const float DistanceSquared = AwayVector.SizeSquared();

						if (DistanceSquared <= KINDA_SMALL_NUMBER || DistanceSquared >= SeparationRadiusSquared)
						{
							continue;
						}

						const float Distance = FMath::Sqrt(DistanceSquared);
						const float Weight = 1.0f - (Distance / SeparationRadius);
					SeparationDirection += AwayVector.GetSafeNormal() * Weight;
					}
				}
			}

			if (!SeparationDirection.IsNearlyZero())
			{
				SeparationDirection.Normalize();
				ChaseDirection = (FVector(ChaseDirection.X, ChaseDirection.Y, 0.0f)
					+ FVector(SeparationDirection.X, SeparationDirection.Y, 0.0f) * SeparationStrength)
					.GetSafeNormal2D();
			}
			else if (bWithinStopDistance || ChaseDirection.IsNearlyZero())
			{
				continue;
			}

			const FVector DesiredLocation = CurrentLocation + ChaseDirection * MoveSpeed * DeltaTime;
			FNavLocation GroundLocation;
			if (!NavigationSystem->ProjectPointToNavigation(DesiredLocation, GroundLocation, ProjectionExtent))
			{
				continue;
			}

			Transform.SetLocation(GroundLocation.Location);
			Transform.SetRotation(ChaseDirection.Rotation().Quaternion());
		}
	});
}
