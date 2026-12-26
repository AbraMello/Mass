// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeChaseProcessor.h"
#include "MassHordeEnemyTrait.h"
#include "MassHordeRVO2.h"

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
	static constexpr int32 RouteTargetKeyStride = 16;
	static FIntVector MakeRouteRegionKey(const FVector& Location, const float RegionSize, const float HeightLayerSize, const int32 TargetIndex)
	{
		const int32 HeightLayer = FMath::FloorToInt(Location.Z / HeightLayerSize);
		return FIntVector(FMath::FloorToInt(Location.X / RegionSize), FMath::FloorToInt(Location.Y / RegionSize), HeightLayer * RouteTargetKeyStride + TargetIndex);
	}
	static int32 GetRouteTargetIndex(const FIntVector& Key)
	{
		return ((Key.Z % RouteTargetKeyStride) + RouteTargetKeyStride) % RouteTargetKeyStride;
	}
	static int32 GetRouteHeightLayer(const FIntVector& Key)
	{
		return FMath::FloorToInt(static_cast<float>(Key.Z) / RouteTargetKeyStride);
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
	EntityQuery.AddRequirement<FMassHordeBehaviorFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassHordeVelocityFragment>(EMassFragmentAccess::ReadWrite);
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

	TArray<FVector> TargetLocations;
	TargetLocations.Reserve(16);
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It && TargetLocations.Num() < 16; ++It)
	{
		const APlayerController* PC = It->Get();
		if (!PC || !IsValid(PC->GetPawn()))
		{
			continue;
		}
		FNavLocation ProjectedGoal;
		if (NavigationSystem->ProjectPointToNavigation(PC->GetPawn()->GetActorLocation(), ProjectedGoal, FVector(500.0f, 500.0f, 1500.0f)))
		{
			TargetLocations.Add(ProjectedGoal.Location);
		}
	}
	if (TargetLocations.IsEmpty())
	{
		return;
	}

	TArray<FVector> EntityLocations;
	TMap<FIntVector, TArray<MassHordeRVO2::FAgent>> SpatialGrid;
	TMap<FIntVector, FVector> RegionRepresentatives;
	TMap<FIntVector, FVector> RegionGoals;
	EntityLocations.Reserve(1024);
	SpatialGrid.Reserve(256);
	RegionRepresentatives.Reserve(64);

	const auto ToNeighborCell = [](const FVector& P)
	{
		constexpr float NeighborCellSize = 500.0f;
		constexpr float HeightCellSize = 250.0f;
		return FIntVector(
			FMath::FloorToInt(P.X / NeighborCellSize),
			FMath::FloorToInt(P.Y / NeighborCellSize),
			FMath::FloorToInt(P.Z / HeightCellSize));
	};

	EntityQuery.ForEachEntityChunk(Context, [&EntityLocations, &SpatialGrid, &RegionRepresentatives, &RegionGoals,
		&ToNeighborCell, &TargetLocations, this](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Position = Transforms[Index].GetTransform().GetLocation();
			EntityLocations.Add(Position);
			SpatialGrid.FindOrAdd(ToNeighborCell(Position)).Add({ FVector2D(Position.X, Position.Y), ChunkContext.GetFragmentView<FMassHordeVelocityFragment>()[Index].Velocity, static_cast<float>(Position.Z) });

			int32 TargetIndex = 0;
			float BestTargetDistance = TNumericLimits<float>::Max();
			for (int32 CandidateIndex = 0; CandidateIndex < TargetLocations.Num(); ++CandidateIndex)
			{
				const float DistanceSquared = FVector::DistSquared(Position, TargetLocations[CandidateIndex]);
				if (DistanceSquared < BestTargetDistance)
				{
					BestTargetDistance = DistanceSquared;
					TargetIndex = CandidateIndex;
				}
			}
			const FIntVector RegionKey = MakeRouteRegionKey(Position, RouteRegionSize, RouteHeightLayerSize, TargetIndex);
			RegionRepresentatives.FindOrAdd(RegionKey, Position);
			RegionGoals.FindOrAdd(RegionKey, TargetLocations[TargetIndex]);
		}
	});

	// Drop regional data for areas no longer occupied. This keeps the route
	// cache bounded as the horde moves through a large level.
	for (auto It = SharedRoutes.CreateIterator(); It; ++It)
	{
		if (!RegionRepresentatives.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = RouteRetryAfter.CreateIterator(); It; ++It)
	{
		if (!RegionRepresentatives.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}

	if (EntityLocations.IsEmpty())
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	bool bGoalMoved = CachedRouteGoals.Num() != TargetLocations.Num();
	if (!bGoalMoved)
	{
		for (int32 TargetIndex = 0; TargetIndex < TargetLocations.Num(); ++TargetIndex)
		{
			if (FVector::DistSquared(TargetLocations[TargetIndex], CachedRouteGoals[TargetIndex]) > FMath::Square(400.0f))
			{
				bGoalMoved = true;
				break;
			}
		}
	}
	const bool bFirstBuild = LastRouteBuildTime < 0.0;
	if (bFirstBuild || bGoalMoved)
	{
		SharedRoutes.Reset();
		PendingRouteBuilds.Reset();
		PendingRouteBuildIndex = 0;
		QueuedRouteKeys.Reset();
		RouteRetryAfter.Reset();
		CachedRouteGoals = TargetLocations;
		LastRouteBuildTime = Now;
	}

	// Discover new occupied regions without rebuilding routes that are already
	// valid. A region shares one Recast path between all entities in that region.
	for (const TPair<FIntVector, FVector>& Region : RegionRepresentatives)
	{
		const double* RetryAfter = RouteRetryAfter.Find(Region.Key);
		if (!SharedRoutes.Contains(Region.Key) && !QueuedRouteKeys.Contains(Region.Key)
			&& (!RetryAfter || Now >= *RetryAfter))
		{
			PendingRouteBuilds.Emplace(Region.Key, Region.Value);
			QueuedRouteKeys.Add(Region.Key);
		}
	}

	// Bound synchronous path queries per frame. This avoids a large hitch when
	// thousands of agents occupy many regions or when the player changes floors.
	constexpr int32 MaxRouteBuildsPerFrame = 3;
	int32 RoutesBuiltThisFrame = 0;
	while (PendingRouteBuildIndex < PendingRouteBuilds.Num()
		&& RoutesBuiltThisFrame < MaxRouteBuildsPerFrame)
	{
		const TPair<FIntVector, FVector> Region = PendingRouteBuilds[PendingRouteBuildIndex++];
		++RoutesBuiltThisFrame;

		FNavLocation ProjectedStart;
		if (!NavigationSystem->ProjectPointToNavigation(
			Region.Value, ProjectedStart, FVector(300.0f, 300.0f, 600.0f)))
		{
			QueuedRouteKeys.Remove(Region.Key);
			RouteRetryAfter.Add(Region.Key, Now + 1.0);
			continue;
		}

		const int32 TargetIndex = GetRouteTargetIndex(Region.Key);
		const FVector* RouteGoal = RegionGoals.Find(Region.Key);
		if (!RouteGoal || !TargetLocations.IsValidIndex(TargetIndex))
		{
			QueuedRouteKeys.Remove(Region.Key);
			RouteRetryAfter.Add(Region.Key, Now + 1.0);
			continue;
		}
		UNavigationPath* NavPath = UNavigationSystemV1::FindPathToLocationSynchronously(
			World, ProjectedStart.Location, *RouteGoal, nullptr);
		if (!NavPath || NavPath->PathPoints.Num() < 2)
		{
			QueuedRouteKeys.Remove(Region.Key);
			RouteRetryAfter.Add(Region.Key, Now + 1.0);
			continue;
		}

		FSharedNavRoute Route;
		Route.Start = ProjectedStart.Location;
		Route.Points = NavPath->PathPoints;

		// Convert the shared Recast path into a local 3D flow field. Every cell
		// in this region receives a direction toward the route corridor and
		// forward along it. All agents in a cell reuse the same steering data.
		constexpr float FlowCellSize = 250.0f;
		const FVector RegionMin(
			Region.Key.X * RouteRegionSize,
			Region.Key.Y * RouteRegionSize,
			GetRouteHeightLayer(Region.Key) * RouteHeightLayerSize);
		const int32 MinCellX = FMath::FloorToInt(RegionMin.X / FlowCellSize);
		const int32 MaxCellX = FMath::FloorToInt((RegionMin.X + RouteRegionSize) / FlowCellSize);
		const int32 MinCellY = FMath::FloorToInt(RegionMin.Y / FlowCellSize);
		const int32 MaxCellY = FMath::FloorToInt((RegionMin.Y + RouteRegionSize) / FlowCellSize);
		const int32 CellZ = FMath::FloorToInt((RegionMin.Z + RouteHeightLayerSize * 0.5f) / FlowCellSize);

		for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
		{
			for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
			{
				const FIntVector Cell(CellX, CellY, CellZ);
				const FVector CellCenter(
					(CellX + 0.5f) * FlowCellSize,
					(CellY + 0.5f) * FlowCellSize,
					(CellZ + 0.5f) * FlowCellSize);
				const FVector FlowTarget = FindRouteLookAhead(Route.Points, CellCenter, FlowCellSize);
				const FVector FlowDirection = (FlowTarget - CellCenter).GetSafeNormal();
				if (!FlowDirection.IsNearlyZero())
				{
					Route.FlowDirections.Add(Cell, FlowDirection);
				}
			}
		}

		SharedRoutes.Add(Region.Key, MoveTemp(Route));
		RouteRetryAfter.Remove(Region.Key);
	}

	if (PendingRouteBuildIndex >= PendingRouteBuilds.Num())
	{
		PendingRouteBuilds.Reset();
		PendingRouteBuildIndex = 0;
	}

	if (RoutesBuiltThisFrame > 0)
	{
		UE_LOG(LogTemp, Display,
			TEXT("Mass Horde Shared Navigation: CachedRoutes=%d PendingRoutes=%d BuiltThisFrame=%d Goal=%s"),
			SharedRoutes.Num(), PendingRouteBuilds.Num(), RoutesBuiltThisFrame, TargetLocations.IsEmpty() ? TEXT("None") : *TargetLocations[0].ToString());
	}

	const FVector ProjectionExtent(120.0f, 120.0f, 700.0f);

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, &TargetLocations, this, DeltaTime, NavigationSystem,
		 ProjectionExtent](FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> Transforms =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();
		const TArrayView<FMassHordeBehaviorFragment> Behaviors =
			ChunkContext.GetMutableFragmentView<FMassHordeBehaviorFragment>();
		const TArrayView<FMassHordeVelocityFragment> Velocities =
			ChunkContext.GetMutableFragmentView<FMassHordeVelocityFragment>();

		TArray<TPair<float, MassHordeRVO2::FAgent>> CandidateNeighbors;
		CandidateNeighbors.Reserve(16);
		TArray<MassHordeRVO2::FAgent> Neighbors;
		Neighbors.Reserve(10);
		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			CandidateNeighbors.Reset();
			Neighbors.Reset();
			FTransform& Transform = Transforms[Index].GetMutableTransform();
			const FVector Current = Transform.GetLocation();

			int32 TargetIndex = 0;
			float BestTargetDistance = TNumericLimits<float>::Max();
			for (int32 CandidateIndex = 0; CandidateIndex < TargetLocations.Num(); ++CandidateIndex)
			{
				const float DistanceSquared = FVector::DistSquared(Current, TargetLocations[CandidateIndex]);
				if (DistanceSquared < BestTargetDistance)
				{
					BestTargetDistance = DistanceSquared;
					TargetIndex = CandidateIndex;
				}
			}
			if (BestTargetDistance <= FMath::Square(AttackRange))
			{
				Behaviors[Index].State = EMassHordeBehaviorState::Attack;
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}
			Behaviors[Index].State = EMassHordeBehaviorState::Chase;

			const FIntVector RegionKey = MakeRouteRegionKey(Current, RouteRegionSize, RouteHeightLayerSize, TargetIndex);
			const FSharedNavRoute* Route = SharedRoutes.Find(RegionKey);
			if (!Route || Route->Points.Num() < 2)
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

			// Steer each agent toward its own look-ahead point on the actual
			// Recast corridor. A coarse shared cell direction can point across
			// the ramp entrance or toward the wrong side of a narrow navmesh link.
			const FVector RouteLookAheadPoint = FindRouteLookAhead(Route->Points, Current, RouteLookAhead);
			FVector MoveDirection = (RouteLookAheadPoint - Current).GetSafeNormal();
			if (MoveDirection.IsNearlyZero())
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

			const FIntVector CenterCell = ToNeighborCell(Current);
			const float NeighborDistance = RVO2NeighborDistance;
			const float NeighborDistanceSq = FMath::Square(NeighborDistance);
			for (int32 DX = -1; DX <= 1; ++DX)
			{
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					for (int32 DZ = -1; DZ <= 1; ++DZ)
					{
						const TArray<MassHordeRVO2::FAgent>* CellAgents = SpatialGrid.Find(
							FIntVector(CenterCell.X + DX, CenterCell.Y + DY, CenterCell.Z + DZ));
						if (!CellAgents) continue;
						for (const MassHordeRVO2::FAgent& Other : *CellAgents)
						{
							if (FMath::Abs(Other.Height - Current.Z) > 160.0f) continue;
							const float DistanceSq = (Other.Position - FVector2D(Current.X, Current.Y)).SizeSquared();
							if (DistanceSq <= KINDA_SMALL_NUMBER || DistanceSq > NeighborDistanceSq) continue;
							CandidateNeighbors.Emplace(DistanceSq, Other);
						}
					}
				}
			}
			CandidateNeighbors.Sort([](const TPair<float, MassHordeRVO2::FAgent>& A,
				const TPair<float, MassHordeRVO2::FAgent>& B) { return A.Key < B.Key; });
			const int32 NeighborCount = FMath::Min(CandidateNeighbors.Num(), RVO2MaxNeighbors);
			Neighbors.Reserve(NeighborCount);
			for (int32 NeighborIndex = 0; NeighborIndex < NeighborCount; ++NeighborIndex)
				Neighbors.Add(CandidateNeighbors[NeighborIndex].Value);

			const FVector2D PreferredVelocity(MoveDirection.X * MoveSpeed, MoveDirection.Y * MoveSpeed);
			FVector2D SafeVelocity = MassHordeRVO2::Solve(
				FVector2D(Current.X, Current.Y), Velocities[Index].Velocity, PreferredVelocity,
				Neighbors, RVO2AgentRadius, MoveSpeed, RVO2TimeHorizon, DeltaTime);

			// ORCA can return almost zero when a dense crowd reaches a narrow
			// bottleneck. Preserve a small amount of route-directed progress so
			// the group can feed through the ramp entrance instead of deadlocking.
			const float MinimumProgressSpeed = MoveSpeed * 0.18f;
			if (SafeVelocity.Size() < MinimumProgressSpeed)
			{
				const FVector2D RouteProgress = PreferredVelocity.GetSafeNormal() * MinimumProgressSpeed;
				SafeVelocity = SafeVelocity * 0.5f + RouteProgress * 0.5f;
			}
			const float SpeedScale = PreferredVelocity.SizeSquared() > KINDA_SMALL_NUMBER
				? SafeVelocity.Size() / PreferredVelocity.Size() : 0.0f;
			const FVector SafeVelocity3D(
				SafeVelocity.X, SafeVelocity.Y, MoveDirection.Z * MoveSpeed * SpeedScale);
			const FVector Desired = Current + SafeVelocity3D * DeltaTime;
			FNavLocation Ground;
			if (!NavigationSystem->ProjectPointToNavigation(Desired, Ground, ProjectionExtent))
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

			// Do not allow projection to snap an agent sideways through a wall
			// or onto a different nearby navigation surface.
			if (FVector::DistSquared2D(Desired, Ground.Location) > FMath::Square(180.0f)
				|| FMath::Abs(Desired.Z - Ground.Location.Z) > 250.0f)
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

			const FVector ActualMove = Ground.Location - Current;
			if (ActualMove.IsNearlyZero())
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

			const FRotator DesiredRotation = ActualMove.Rotation();
			const FRotator NewRotation = FMath::RInterpTo(
				Transform.GetRotation().Rotator(), DesiredRotation, DeltaTime, TurnRate);

			Transform.SetLocation(Ground.Location);
			Transform.SetRotation(NewRotation.Quaternion());
			Velocities[Index].Velocity = FVector2D(ActualMove.X, ActualMove.Y) / DeltaTime;
		}
	});
}
