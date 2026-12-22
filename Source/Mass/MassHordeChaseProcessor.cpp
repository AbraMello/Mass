// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeChaseProcessor.h"

#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NavigationPath.h"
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

	// Stable horde steering: follow shared NavMesh routes, use mild local
	// cohesion/separation, and smoothly turn toward the resulting direction.
	constexpr float NeighborCellSize = 250.0f;
	constexpr float RouteSectorSize = 1200.0f;
	constexpr float SeparationRadius = 170.0f;
	constexpr float CohesionRadius = 500.0f;
	constexpr float SeparationWeight = 1.35f;
	constexpr float CohesionWeight = 0.12f;
	constexpr float TurnRate = 3.0f;
	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);
	const float CohesionRadiusSquared = FMath::Square(CohesionRadius);
	const FVector ProjectionExtent(150.0f, 150.0f, 500.0f);

	const auto ToNeighborCell = [NeighborCellSize](const FVector& Location) -> FIntPoint
	{
		return FIntPoint(
			FMath::FloorToInt(Location.X / NeighborCellSize),
			FMath::FloorToInt(Location.Y / NeighborCellSize));
	};
	const auto ToRouteSector = [RouteSectorSize](const FVector& Location) -> FIntPoint
	{
		return FIntPoint(
			FMath::FloorToInt(Location.X / RouteSectorSize),
			FMath::FloorToInt(Location.Y / RouteSectorSize));
	};

	TMap<FIntPoint, TArray<FVector>> SpatialGrid;
	SpatialGrid.Reserve(256);
	TSet<FIntPoint> OccupiedRouteSectors;

	// Snapshot positions before moving any entity.
	EntityQuery.ForEachEntityChunk(Context, [&SpatialGrid, &OccupiedRouteSectors, &ToNeighborCell, &ToRouteSector]
		(FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Location = TransformFragments[Index].GetTransform().GetLocation();
			SpatialGrid.FindOrAdd(ToNeighborCell(Location)).Add(Location);
			OccupiedRouteSectors.Add(ToRouteSector(Location));
		}
	});

	// Build one complete NavMesh route per occupied sector. The player goal is
	// projected onto the NavMesh first so path requests terminate on a walkable polygon.
	const double CurrentTime = World->GetTimeSeconds();
	FNavLocation ProjectedPlayerTarget;
	const bool bHasProjectedPlayerTarget = NavigationSystem->ProjectPointToNavigation(
		PlayerLocations[0], ProjectedPlayerTarget, FVector(500.0f, 500.0f, 1000.0f));
	const FVector PlayerTarget = bHasProjectedPlayerTarget
		? ProjectedPlayerTarget.Location
		: PlayerLocations[0];
	const bool bGoalMoved = FVector::DistSquared2D(PlayerTarget, CachedPathGoal) > FMath::Square(300.0f);
	const bool bRefreshRoutes = LastPathRefreshTime < 0.0
		|| (CurrentTime - LastPathRefreshTime) >= 0.5
		|| bGoalMoved;

	if (bRefreshRoutes)
	{
		CachedSectorPaths.Reset();
		if (bHasProjectedPlayerTarget)
		{
			for (const FIntPoint& Sector : OccupiedRouteSectors)
			{
				const FVector SectorCenter(
					(Sector.X + 0.5f) * RouteSectorSize,
					(Sector.Y + 0.5f) * RouteSectorSize,
					PlayerTarget.Z);

				FNavLocation ProjectedSectorStart;
				if (!NavigationSystem->ProjectPointToNavigation(
					SectorCenter, ProjectedSectorStart, FVector(1500.0f, 1500.0f, 1000.0f)))
				{
					continue;
				}

				UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
					World, ProjectedSectorStart.Location, PlayerTarget);

				if (Path && Path->IsValid() && Path->PathPoints.Num() >= 2)
				{
					CachedSectorPaths.Add(Sector, Path->PathPoints);
				}
			}
		}

		CachedPathGoal = PlayerTarget;
		LastPathRefreshTime = CurrentTime;
	}

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, &ToRouteSector,
		 DeltaTime, NavigationSystem, ProjectionExtent, SeparationRadiusSquared,
		 CohesionRadiusSquared, this](FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			FTransform& Transform = TransformFragments[Index].GetMutableTransform();
			const FVector CurrentLocation = Transform.GetLocation();

			const TArray<FVector>* CachedPath = CachedSectorPaths.Find(ToRouteSector(CurrentLocation));
			if (!CachedPath || CachedPath->Num() < 2)
			{
				// Never steer directly through an obstacle when no valid NavMesh route exists.
				continue;
			}

			// Find the closest route segment and aim for its next path point.
			// This lets each enemy advance through every corner in the shared path.
			int32 ClosestSegmentIndex = INDEX_NONE;
			float ClosestSegmentDistanceSquared = TNumericLimits<float>::Max();
			for (int32 PathIndex = 0; PathIndex < CachedPath->Num() - 1; ++PathIndex)
			{
				const FVector ClosestPoint = FMath::ClosestPointOnSegment(
					CurrentLocation, (*CachedPath)[PathIndex], (*CachedPath)[PathIndex + 1]);
				const float DistanceSquared = FVector::DistSquared2D(CurrentLocation, ClosestPoint);
				if (DistanceSquared < ClosestSegmentDistanceSquared)
				{
					ClosestSegmentDistanceSquared = DistanceSquared;
					ClosestSegmentIndex = PathIndex;
				}
			}

			if (ClosestSegmentIndex == INDEX_NONE)
			{
				continue;
			}

			int32 TargetPointIndex = ClosestSegmentIndex + 1;
			if (TargetPointIndex < CachedPath->Num() - 1
				&& FVector::DistSquared2D(CurrentLocation, (*CachedPath)[TargetPointIndex]) < FMath::Square(250.0f))
			{
				++TargetPointIndex;
			}
			const FVector RouteTarget = (*CachedPath)[TargetPointIndex];
			const FVector RouteDirection = (RouteTarget - CurrentLocation).GetSafeNormal2D();

			FVector2D Separation = FVector2D::ZeroVector;
			FVector2D NeighborCenter = FVector2D::ZeroVector;
			int32 CohesionCount = 0;
			const FIntPoint CenterCell = ToNeighborCell(CurrentLocation);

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
						const float Weight = 1.0f - (Distance / SeparationRadius);
						Separation -= Offset.GetSafeNormal() * Weight;
						}

					if (DistanceSquared < CohesionRadiusSquared)
					{
						NeighborCenter += FVector2D(OtherLocation.X, OtherLocation.Y);
						++CohesionCount;
					}
				}
				}
			}

			FVector2D Steering(RouteDirection.X, RouteDirection.Y);
			if (CohesionCount > 0)
			{
				const FVector2D AverageCenter = NeighborCenter / static_cast<float>(CohesionCount);
				const FVector2D Cohesion = (AverageCenter - FVector2D(CurrentLocation.X, CurrentLocation.Y)).GetSafeNormal();
				Steering += Cohesion * CohesionWeight;
			}
			Steering += Separation.GetClampedToMaxSize(1.0f) * SeparationWeight;
			Steering = Steering.GetSafeNormal();

			if (Steering.IsNearlyZero())
			{
				continue;
			}

			const FRotator DesiredRotation = FVector(Steering.X, Steering.Y, 0.0f).Rotation();
			const FRotator SmoothedRotation = FMath::RInterpTo(
				Transform.GetRotation().Rotator(), DesiredRotation, DeltaTime, TurnRate);
			const FVector MoveDirection = SmoothedRotation.Vector().GetSafeNormal2D();
			const FVector DesiredLocation = CurrentLocation + MoveDirection * MoveSpeed * DeltaTime;

			FNavLocation GroundLocation;
			if (!NavigationSystem->ProjectPointToNavigation(DesiredLocation, GroundLocation, ProjectionExtent))
			{
				continue;
			}

			Transform.SetLocation(GroundLocation.Location);
			Transform.SetRotation(SmoothedRotation.Quaternion());
		}
	});
}
