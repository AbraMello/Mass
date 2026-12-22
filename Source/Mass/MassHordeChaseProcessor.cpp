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

	// A 12m sector keeps route requests shared without grouping huge areas
	// that may contain enemies separated by walls.
	constexpr float NeighborCellSize = 250.0f;
	constexpr float RouteSectorSize = 1200.0f;
	constexpr float SeparationRadius = 170.0f;
	constexpr float SeparationStrength = 0.18f;
	constexpr float TurnRate = 8.0f;
	constexpr float WaypointReachDistance = 100.0f;
	constexpr float RouteRefreshInterval = 1.0f;

	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);
	const FVector SmallProjectionExtent(100.0f, 100.0f, 250.0f);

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

	// Select a real entity position near each sector center as the route start.
	// This avoids projecting an arbitrary sector center onto the wrong side
	// of a wall or other navigation boundary.
	TMap<FIntPoint, FVector> SectorRepresentatives;
	TMap<FIntPoint, float> SectorRepresentativeDistances;

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &SectorRepresentatives, &SectorRepresentativeDistances,
		 &ToNeighborCell, &ToRouteSector, RouteSectorSize](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Location = TransformFragments[Index].GetTransform().GetLocation();
			SpatialGrid.FindOrAdd(ToNeighborCell(Location)).Add(Location);

			const FIntPoint Sector = ToRouteSector(Location);
			const FVector SectorCenter(
				(Sector.X + 0.5f) * RouteSectorSize,
				(Sector.Y + 0.5f) * RouteSectorSize,
				Location.Z);
			const float DistanceSquared = FVector::DistSquared2D(Location, SectorCenter);

			const float* ExistingDistance = SectorRepresentativeDistances.Find(Sector);
			if (!ExistingDistance || DistanceSquared < *ExistingDistance)
			{
				SectorRepresentativeDistances.Add(Sector, DistanceSquared);
				SectorRepresentatives.Add(Sector, Location);
			}
		}
	});

	const double CurrentTime = World->GetTimeSeconds();
	FNavLocation ProjectedPlayerTarget;
	const bool bHasProjectedPlayerTarget = NavigationSystem->ProjectPointToNavigation(
		PlayerLocations[0], ProjectedPlayerTarget, FVector(500.0f, 500.0f, 1000.0f));

	if (!bHasProjectedPlayerTarget)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("Mass Horde Navigation: Player is not on or near the NavMesh; no movement this frame."));
		return;
	}

	const FVector PlayerTarget = ProjectedPlayerTarget.Location;
	const bool bGoalMoved =
		FVector::DistSquared2D(PlayerTarget, CachedPathGoal) > FMath::Square(500.0f);
	const bool bRefreshRoutes = LastPathRefreshTime < 0.0
		|| (CurrentTime - LastPathRefreshTime) >= RouteRefreshInterval
		|| bGoalMoved;

	if (bRefreshRoutes)
	{
		CachedSectorPaths.Reset();
		EntityPathProgress.Reset();

		int32 SuccessfulPaths = 0;
		int32 FailedPaths = 0;

		for (const TPair<FIntPoint, FVector>& SectorEntry : SectorRepresentatives)
		{
			FNavLocation ProjectedSectorStart;
			if (!NavigationSystem->ProjectPointToNavigation(
				SectorEntry.Value, ProjectedSectorStart, FVector(250.0f, 250.0f, 500.0f)))
			{
				++FailedPaths;
				continue;
			}

			UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
				World, ProjectedSectorStart.Location, PlayerTarget);

			// A partial path is not accepted as a successful route to the player.
			if (Path && Path->IsValid() && !Path->IsPartial() && Path->PathPoints.Num() >= 2)
			{
				CachedSectorPaths.Add(SectorEntry.Key, Path->PathPoints);
				++SuccessfulPaths;
			}
			else
			{
				++FailedPaths;
			}
		}

		CachedPathGoal = PlayerTarget;
		LastPathRefreshTime = CurrentTime;

		UE_LOG(LogTemp, Display,
			TEXT("Mass Horde Navigation: Sectors=%d ValidRoutes=%d FailedRoutes=%d Goal=%s"),
			SectorRepresentatives.Num(), SuccessfulPaths, FailedPaths, *PlayerTarget.ToString());
	}

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, &ToRouteSector,
		 DeltaTime, NavigationSystem, SmallProjectionExtent, SeparationRadiusSquared,
		 SeparationRadius, SeparationStrength, TurnRate, WaypointReachDistance, this]
		(FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> TransformFragments =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FMassEntityHandle Entity = ChunkContext.GetEntity(Index);
			const uint64 EntityKey = Entity.AsNumber();

			FTransform& Transform = TransformFragments[Index].GetMutableTransform();
			const FVector CurrentLocation = Transform.GetLocation();

			const FIntPoint CurrentSector = ToRouteSector(CurrentLocation);
			const TArray<FVector>* CachedPath = CachedSectorPaths.Find(CurrentSector);
			if (!CachedPath || CachedPath->Num() < 2)
			{
				continue;
			}

			FMassHordePathProgress& PathProgress = EntityPathProgress.FindOrAdd(EntityKey);
			if (PathProgress.Sector != CurrentSector)
			{
				PathProgress.Sector = CurrentSector;
				PathProgress.SegmentIndex = INDEX_NONE;
			}

			int32& SegmentIndex = PathProgress.SegmentIndex;
			const int32 LastSegmentIndex = CachedPath->Num() - 2;

			// On first use, locate the closest segment. Thereafter only inspect
			// the current and next few segments, preventing jumps across corners
			// when different parts of a route pass near one another.
			if (SegmentIndex == INDEX_NONE || SegmentIndex < 0 || SegmentIndex > LastSegmentIndex)
			{
				float BestDistanceSquared = TNumericLimits<float>::Max();
				SegmentIndex = 0;

				for (int32 PathIndex = 0; PathIndex <= LastSegmentIndex; ++PathIndex)
				{
					const FVector ClosestPoint = FMath::ClosestPointOnSegment(
						CurrentLocation, (*CachedPath)[PathIndex], (*CachedPath)[PathIndex + 1]);
					const float DistanceSquared = FVector::DistSquared2D(CurrentLocation, ClosestPoint);

					if (DistanceSquared < BestDistanceSquared)
					{
						BestDistanceSquared = DistanceSquared;
						SegmentIndex = PathIndex;
					}
				}
			}
			else
			{
				const int32 SearchEnd = FMath::Min(SegmentIndex + 3, LastSegmentIndex);
				float BestDistanceSquared = TNumericLimits<float>::Max();
				int32 BestSegmentIndex = SegmentIndex;

				for (int32 PathIndex = SegmentIndex; PathIndex <= SearchEnd; ++PathIndex)
				{
					const FVector ClosestPoint = FMath::ClosestPointOnSegment(
						CurrentLocation, (*CachedPath)[PathIndex], (*CachedPath)[PathIndex + 1]);
					const float DistanceSquared = FVector::DistSquared2D(CurrentLocation, ClosestPoint);

					if (DistanceSquared < BestDistanceSquared)
					{
						BestDistanceSquared = DistanceSquared;
						BestSegmentIndex = PathIndex;
					}
				}

				SegmentIndex = BestSegmentIndex;
			}

			// Advance monotonically through route corners.
			while (SegmentIndex < LastSegmentIndex
				&& FVector::DistSquared2D(CurrentLocation, (*CachedPath)[SegmentIndex + 1])
					< FMath::Square(WaypointReachDistance))
			{
				++SegmentIndex;
			}

			const FVector SegmentStart = (*CachedPath)[SegmentIndex];
			const FVector SegmentEnd = (*CachedPath)[SegmentIndex + 1];
			const FVector ClosestPointOnRoute =
				FMath::ClosestPointOnSegment(CurrentLocation, SegmentStart, SegmentEnd);

			// If an entity is outside the route corridor, first steer back to
			// the current segment. Otherwise follow the segment toward its end.
			const FVector RouteTarget =
				FVector::DistSquared2D(CurrentLocation, ClosestPointOnRoute) > FMath::Square(100.0f)
				? ClosestPointOnRoute
				: SegmentEnd;

			const FVector RouteDirection = (RouteTarget - CurrentLocation).GetSafeNormal2D();
			if (RouteDirection.IsNearlyZero())
			{
				continue;
			}

			// Separation is restricted to the direction perpendicular to the
			// route, so it cannot overpower navigation or send agents backward.
			FVector2D Separation = FVector2D::ZeroVector;
			const FIntPoint CenterCell = ToNeighborCell(CurrentLocation);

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
						const FVector2D Offset(
							OtherLocation.X - CurrentLocation.X,
							OtherLocation.Y - CurrentLocation.Y);
						const float DistanceSquared = Offset.SizeSquared();

						if (DistanceSquared <= KINDA_SMALL_NUMBER
							|| DistanceSquared >= SeparationRadiusSquared)
						{
							continue;
						}

						const float Distance = FMath::Sqrt(DistanceSquared);
						const float Weight = 1.0f - (Distance / SeparationRadius);
						Separation -= Offset.GetSafeNormal() * Weight;
					}
				}
			}

			const FVector2D Route2D(RouteDirection.X, RouteDirection.Y);
			const FVector2D RouteSide(-Route2D.Y, Route2D.X);
			const FVector2D Separation2D = Separation.GetSafeNormal();
			const float SideAmount = FVector2D::DotProduct(Separation2D, RouteSide);
			const FVector2D Steering2D =
				(Route2D + RouteSide * SideAmount * SeparationStrength).GetSafeNormal();

			if (Steering2D.IsNearlyZero())
			{
				continue;
			}

			const FVector MoveDirection(Steering2D.X, Steering2D.Y, 0.0f);
			const FVector DesiredLocation =
				CurrentLocation + MoveDirection * MoveSpeed * DeltaTime;

			FNavLocation GroundLocation;
			if (!NavigationSystem->ProjectPointToNavigation(
				DesiredLocation, GroundLocation, SmallProjectionExtent))
			{
				continue;
			}

			// Reject large projection snaps; those can place an entity on the
			// other side of a nearby wall instead of following its route.
			if (FVector::DistSquared2D(DesiredLocation, GroundLocation.Location) > FMath::Square(75.0f))
			{
				continue;
			}

			const FRotator DesiredRotation = MoveDirection.Rotation();
			const FRotator SmoothedRotation = FMath::RInterpTo(
				Transform.GetRotation().Rotator(), DesiredRotation, DeltaTime, TurnRate);

			Transform.SetLocation(GroundLocation.Location);
			Transform.SetRotation(SmoothedRotation.Quaternion());
		}
	});
}
