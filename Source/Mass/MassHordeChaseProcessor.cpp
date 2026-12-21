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
	if (!World)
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

	// Horde steering: chase, local alignment, cohesion, separation and a loose
	// engagement ring that makes the mass surround the player instead of piling
	// onto one exact point. The spatial grid limits neighbor searches.
	constexpr float CellSize = 250.0f;
	constexpr float SeparationRadius = 185.0f;
	constexpr float CohesionRadius = 420.0f;
	constexpr float EngagementRadius = 300.0f;
	constexpr float SeparationWeight = 2.4f;
	constexpr float AlignmentWeight = 0.25f;
	constexpr float CohesionWeight = 0.18f;
	constexpr float OrbitWeight = 0.22f;
	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);
	const float CohesionRadiusSquared = FMath::Square(CohesionRadius);
	const float EngagementRadiusSquared = FMath::Square(EngagementRadius);
	const FVector ProjectionExtent(150.0f, 150.0f, 500.0f);

	TMap<FIntPoint, TArray<FVector>> SpatialGrid;
	SpatialGrid.Reserve(256);

	const auto ToCell = [CellSize](const FVector& Location) -> FIntPoint
	{
		return FIntPoint(
			FMath::FloorToInt(Location.X / CellSize),
			FMath::FloorToInt(Location.Y / CellSize));
	};

	// Snapshot all positions before steering so results do not depend on chunk order.
	EntityQuery.ForEachEntityChunk(Context, [&SpatialGrid, &ToCell](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Location = TransformFragments[Index].GetTransform().GetLocation();
			SpatialGrid.FindOrAdd(ToCell(Location)).Add(Location);
		}
	});

	EntityQuery.ForEachEntityChunk(Context,
		[&PlayerLocations, &SpatialGrid, &ToCell, DeltaTime, NavigationSystem,
		 ProjectionExtent, SeparationRadiusSquared, CohesionRadiusSquared,
		 EngagementRadiusSquared, this](FMassExecutionContext& ChunkContext)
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

			const FVector ToPlayer = (TargetLocation - CurrentLocation).GetSafeNormal2D();
			FVector DesiredDirection = ToPlayer;

			// At close range, flow around the player instead of converging on their
			// exact location. The tangent adds a gentle circulating motion.
			if (BestDistanceSquared <= EngagementRadiusSquared)
			{
				FVector Outward = (CurrentLocation - TargetLocation).GetSafeNormal2D();
				if (Outward.IsNearlyZero())
				{
					Outward = FVector::ForwardVector;
				}
				const FVector Tangent(-Outward.Y, Outward.X, 0.0f);
				DesiredDirection = (Outward + Tangent * OrbitWeight).GetSafeNormal2D();
			}

			FVector2D Separation = FVector2D::ZeroVector;
			FVector2D Alignment = FVector2D::ZeroVector;
			FVector2D NeighborCenter = FVector2D::ZeroVector;
			int32 CohesionNeighborCount = 0;

			const FIntPoint CenterCell = ToCell(CurrentLocation);

			// A 5x5 cell neighborhood covers the full cohesion radius.
			for (int32 CellX = -2; CellX <= 2; ++CellX)
			{
				for (int32 CellY = -2; CellY <= 2; ++CellY)
				{
					const FIntPoint NeighborCell(CenterCell.X + CellX, CenterCell.Y + CellY);
					const TArray<FVector>* NeighborPositions = SpatialGrid.Find(NeighborCell);
					if (!NeighborPositions)
					{
						continue;
					}

					for (const FVector& OtherLocation : *NeighborPositions)
					{
						const FVector2D Offset(
							OtherLocation.X - CurrentLocation.X,
							OtherLocation.Y - CurrentLocation.Y);
						const float DistanceSquared = Offset.SizeSquared();

						if (DistanceSquared <= KINDA_SMALL_NUMBER)
						{
							continue;
						}

						if (DistanceSquared < SeparationRadiusSquared)
						{
							const float Distance = FMath::Sqrt(DistanceSquared);
						const float Strength = 1.0f - (Distance / SeparationRadius);
						Separation -= Offset.GetSafeNormal() * Strength;
						}

					if (DistanceSquared < CohesionRadiusSquared)
					{
						NeighborCenter += FVector2D(OtherLocation.X, OtherLocation.Y);
						Alignment += FVector2D(
							TargetLocation.X - OtherLocation.X,
							TargetLocation.Y - OtherLocation.Y).GetSafeNormal();
						++CohesionNeighborCount;
					}
				}
				}
			}

			FVector2D Steering(DesiredDirection.X, DesiredDirection.Y);

			if (CohesionNeighborCount > 0)
			{
				const FVector2D AverageCenter = NeighborCenter / static_cast<float>(CohesionNeighborCount);
				const FVector2D Cohesion = (AverageCenter - FVector2D(CurrentLocation.X, CurrentLocation.Y)).GetSafeNormal();
				Alignment = Alignment.GetSafeNormal();
				Steering += Alignment * AlignmentWeight;
				Steering += Cohesion * CohesionWeight;
			}

			Steering += Separation.GetSafeNormal() * SeparationWeight;
			Steering = Steering.GetSafeNormal();

			if (Steering.IsNearlyZero())
			{
				continue;
			}

			const FVector MoveDirection(Steering.X, Steering.Y, 0.0f);
			const FVector DesiredLocation = CurrentLocation + MoveDirection * MoveSpeed * DeltaTime;

			FNavLocation GroundLocation;
			if (!NavigationSystem->ProjectPointToNavigation(DesiredLocation, GroundLocation, ProjectionExtent))
			{
				continue;
			}

			Transform.SetLocation(GroundLocation.Location);
			Transform.SetRotation(MoveDirection.Rotation().Quaternion());
		}
	});
}
