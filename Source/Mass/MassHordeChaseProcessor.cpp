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

namespace
{
	static FIntVector MakeRouteRegionKey(const FVector& Location, const float RegionSize, const float HeightLayerSize)
	{
		return FIntVector(
			FMath::FloorToInt(Location.X / RegionSize),
			FMath::FloorToInt(Location.Y / RegionSize),
			FMath::FloorToInt(Location.Z / HeightLayerSize));
	}

	static FVector FindRouteLookAhead(const TArray<FVector>& Points, const FVector& Current, const float LookAhead)
	{
		if (Points.Num() < 2)
		{
			return Points.IsEmpty() ? Current : Points.Last();
		}

		float BestDistanceSquared = TNumericLimits<float>::Max();
		int32 BestSegment = 0;
		FVector ClosestPoint = Points[0];

		for (int32 Index = 0; Index < Points.Num() - 1; ++Index)
		{
			const FVector Segment = Points[Index + 1] - Points[Index];
			const float SegmentLengthSquared = Segment.SizeSquared();
			const float Alpha = SegmentLengthSquared > KINDA_SMALL_NUMBER
				? FMath::Clamp(FVector::DotProduct(Current - Points[Index], Segment) / SegmentLengthSquared, 0.0f, 1.0f)
				: 0.0f;
			const FVector Candidate = Points[Index] + Segment * Alpha;
			const float DistanceSquared = FVector::DistSquared(Current, Candidate);
			if (DistanceSquared < BestDistanceSquared)
			{
				BestDistanceSquared = DistanceSquared;
				BestSegment = Index;
				ClosestPoint = Candidate;
			}
		}

		float Remaining = LookAhead;
		FVector Cursor = ClosestPoint;
		for (int32 Index = BestSegment; Index < Points.Num() - 1; ++Index)
		{
			const FVector End = Points[Index + 1];
			const float SegmentLength = FVector::Distance(Cursor, End);
			if (SegmentLength >= Remaining && SegmentLength > KINDA_SMALL_NUMBER)
			{
				return FMath::Lerp(Cursor, End, Remaining / SegmentLength);
			}
			Remaining -= SegmentLength;
			Cursor = End;
		}
		return Points.Last();
	}
}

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

	const float DeltaTime = FMath::Min(Context.GetDeltaTimeSeconds(), 0.05f);
	if (DeltaTime <= 0.0f)
	{
		return;
	}

	APawn* TargetPawn = nullptr;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC && IsValid(PC->GetPawn()))
		{
			TargetPawn = PC->GetPawn();
			break;
		}
	}
	if (!TargetPawn)
	{
		return;
	}

	FNavLocation ProjectedGoal;
	if (!NavigationSystem->ProjectPointToNavigation(
		TargetPawn->GetActorLocation(), ProjectedGoal, FVector(500.0f, 500.0f, 1500.0f)))
	{
		return;
	}

	TArray<FVector> EntityLocations;
	TMap<FIntVector, TArray<FVector>> SpatialGrid;
	TMap<FIntVector, FVector> RegionRepresentatives;
	EntityLocations.Reserve(1024);
	SpatialGrid.Reserve(256);
	RegionRepresentatives.Reserve(64);

	const auto ToNeighborCell = [](const FVector& P)
	{
		constexpr float NeighborCellSize = 250.0f;
		constexpr float HeightCellSize = 300.0f;
		return FIntVector(
			FMath::FloorToInt(P.X / NeighborCellSize),
			FMath::FloorToInt(P.Y / NeighborCellSize),
			FMath::FloorToInt(P.Z / HeightCellSize));
	};

	EntityQuery.ForEachEntityChunk(Context, [&EntityLocations, &SpatialGrid, &RegionRepresentatives,
		&ToNeighborCell, this](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Position = Transforms[Index].GetTransform().GetLocation();
			EntityLocations.Add(Position);
			SpatialGrid.FindOrAdd(ToNeighborCell(Position)).Add(Position);

			const FIntVector RegionKey = MakeRouteRegionKey(Position, RouteRegionSize, RouteHeightLayerSize);
			RegionRepresentatives.FindOrAdd(RegionKey, Position);
		}
	});

	if (EntityLocations.IsEmpty())
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	const bool bGoalMoved = FVector::DistSquared(ProjectedGoal.Location, CachedRouteGoal) > FMath::Square(200.0f);
	const bool bFirstBuild = LastRouteBuildTime < 0.0;
	if (bFirstBuild || bGoalMoved)
	{
		SharedRoutes.Reset();
		PendingRouteBuilds.Reset();
		QueuedRouteKeys.Reset();
		CachedRouteGoal = ProjectedGoal.Location;
		LastRouteBuildTime = Now;
	}

	// Discover new occupied regions without rebuilding routes that are already
	// valid. A region shares one Recast path between all entities in that region.
	for (const TPair<FIntVector, FVector>& Region : RegionRepresentatives)
	{
		if (!SharedRoutes.Contains(Region.Key) && !QueuedRouteKeys.Contains(Region.Key))
		{
			PendingRouteBuilds.Emplace(Region.Key, Region.Value);
			QueuedRouteKeys.Add(Region.Key);
		}
	}

	// Bound synchronous path queries per frame. This avoids a large hitch when
	// thousands of agents occupy many regions or when the player changes floors.
	constexpr int32 MaxRouteBuildsPerFrame = 6;
	int32 RoutesBuiltThisFrame = 0;
	while (!PendingRouteBuilds.IsEmpty() && RoutesBuiltThisFrame < MaxRouteBuildsPerFrame)
	{
		const TPair<FIntVector, FVector> Region = PendingRouteBuilds[0];
		PendingRouteBuilds.RemoveAt(0, 1, EAllowShrinking::No);
		++RoutesBuiltThisFrame;

		FNavLocation ProjectedStart;
		if (!NavigationSystem->ProjectPointToNavigation(
			Region.Value, ProjectedStart, FVector(300.0f, 300.0f, 600.0f)))
		{
			continue;
		}

		UNavigationPath* NavPath = UNavigationSystemV1::FindPathToLocationSynchronously(
			World, ProjectedStart.Location, ProjectedGoal.Location, nullptr);
		if (!NavPath || NavPath->PathPoints.Num() < 2)
		{
			continue;
		}

		FSharedNavRoute Route;
		Route.Start = ProjectedStart.Location;
		Route.Points = NavPath->PathPoints;
		SharedRoutes.Add(Region.Key, MoveTemp(Route));
	}

	if (RoutesBuiltThisFrame > 0)
	{
		UE_LOG(LogTemp, Display,
			TEXT("Mass Horde Shared Navigation: CachedRoutes=%d PendingRoutes=%d BuiltThisFrame=%d Goal=%s"),
			SharedRoutes.Num(), PendingRouteBuilds.Num(), RoutesBuiltThisFrame, *CachedRouteGoal.ToString());
	}

	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);
	const FVector ProjectionExtent(120.0f, 120.0f, 700.0f);

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, this, DeltaTime, NavigationSystem,
		 SeparationRadiusSquared, ProjectionExtent](FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> Transforms =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			FTransform& Transform = Transforms[Index].GetMutableTransform();
			const FVector Current = Transform.GetLocation();

			const FIntVector RegionKey = MakeRouteRegionKey(Current, RouteRegionSize, RouteHeightLayerSize);
			const FSharedNavRoute* Route = SharedRoutes.Find(RegionKey);
			if (!Route || Route->Points.Num() < 2)
			{
				continue;
			}

			const FVector LookAheadPoint = FindRouteLookAhead(Route->Points, Current, RouteLookAhead);
			FVector MoveDirection = (LookAheadPoint - Current).GetSafeNormal();
			if (MoveDirection.IsNearlyZero())
			{
				continue;
			}

			FVector2D Separation = FVector2D::ZeroVector;
			const FIntVector CenterCell = ToNeighborCell(Current);
			for (int32 DX = -1; DX <= 1; ++DX)
			{
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					for (int32 DZ = -1; DZ <= 1; ++DZ)
					{
						const TArray<FVector>* Neighbors = SpatialGrid.Find(
							FIntVector(CenterCell.X + DX, CenterCell.Y + DY, CenterCell.Z + DZ));
						if (!Neighbors)
						{
							continue;
						}

						for (const FVector& Other : *Neighbors)
						{
							// Ignore agents on a different floor even when their XY
							// coordinates overlap in the crowd hash grid.
							if (FMath::Abs(Other.Z - Current.Z) > 160.0f)
							{
								continue;
							}

							const FVector2D Offset(Other.X - Current.X, Other.Y - Current.Y);
							const float DistanceSquared = Offset.SizeSquared();
							if (DistanceSquared <= KINDA_SMALL_NUMBER || DistanceSquared >= SeparationRadiusSquared)
							{
								continue;
							}

							const float Distance = FMath::Sqrt(DistanceSquared);
							Separation -= Offset.GetSafeNormal() * (1.0f - Distance / SeparationRadius);
						}
					}
				}
			}
			const FVector2D RouteDirection2D(MoveDirection.X, MoveDirection.Y);
			const FVector2D Steering2D =
				(RouteDirection2D + Separation.GetSafeNormal() * SeparationStrength).GetSafeNormal();
			if (!Steering2D.IsNearlyZero())
			{
				MoveDirection.X = Steering2D.X;
				MoveDirection.Y = Steering2D.Y;
				MoveDirection = MoveDirection.GetSafeNormal();
			}

			const FVector Desired = Current + MoveDirection * MoveSpeed * DeltaTime;
			FNavLocation Ground;
			if (!NavigationSystem->ProjectPointToNavigation(Desired, Ground, ProjectionExtent))
			{
				continue;
			}

			// Do not allow projection to snap an agent sideways through a wall
			// or onto a different nearby navigation surface.
			if (FVector::DistSquared2D(Desired, Ground.Location) > FMath::Square(180.0f)
				|| FMath::Abs(Desired.Z - Ground.Location.Z) > 250.0f)
			{
				continue;
			}

			const FVector ActualMove = Ground.Location - Current;
			if (ActualMove.IsNearlyZero())
			{
				continue;
			}

			const FRotator DesiredRotation = ActualMove.Rotation();
			const FRotator NewRotation = FMath::RInterpTo(
				Transform.GetRotation().Rotator(), DesiredRotation, DeltaTime, TurnRate);

			Transform.SetLocation(Ground.Location);
			Transform.SetRotation(NewRotation.Quaternion());
		}
	});
}
