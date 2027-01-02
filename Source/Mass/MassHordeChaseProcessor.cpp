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

	static FVector2D MakePairSeparationDirection(const uint32 OwnAgentId, const uint32 OtherAgentId)
	{
		const uint32 LowId = FMath::Min(OwnAgentId, OtherAgentId);
		const uint32 HighId = FMath::Max(OwnAgentId, OtherAgentId);
		const uint32 PairHash = (LowId * 73856093u) ^ (HighId * 19349663u);
		const float Angle = static_cast<float>(PairHash % 62832u) * 0.0001f;
		FVector2D Direction(FMath::Cos(Angle), FMath::Sin(Angle));
		return OwnAgentId > OtherAgentId ? -Direction : Direction;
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
			if (SegmentLength > KINDA_SMALL_NUMBER)
			{
				// Never let the look-ahead cut across a sharp Recast corner.
				// Cutting the inside of a ramp turn can put the desired position
				// outside the walkable polygon, where projection repeatedly fails.
				if (Index + 2 < Points.Num() && Remaining > SegmentLength)
				{
					const FVector Incoming = (End - Cursor).GetSafeNormal();
					const FVector Outgoing = (Points[Index + 2] - End).GetSafeNormal();
					if (FVector::DotProduct(Incoming, Outgoing) < 0.90f)
					{
						return End;
					}
				}
				if (SegmentLength >= Remaining)
				{
					return FMath::Lerp(Cursor, End, Remaining / SegmentLength);
				}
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
	EntityQuery.AddRequirement<FMassHordeVisualFacingFragment>(EMassFragmentAccess::ReadWrite);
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
	uint32 GatheredAgentId = 0;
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
		&ToNeighborCell, &TargetLocations, &GatheredAgentId, this](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Position = Transforms[Index].GetTransform().GetLocation();
			EntityLocations.Add(Position);
			SpatialGrid.FindOrAdd(ToNeighborCell(Position)).Add({ FVector2D(Position.X, Position.Y), ChunkContext.GetFragmentView<FMassHordeVelocityFragment>()[Index].Velocity, static_cast<float>(Position.Z), GatheredAgentId++ });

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
	constexpr int32 MaxRouteBuildsPerFrame = 8;
	int32 RoutesBuiltThisFrame = 0;
	while (PendingRouteBuildIndex < PendingRouteBuilds.Num()
		&& RoutesBuiltThisFrame < MaxRouteBuildsPerFrame)
	{
		const TPair<FIntVector, FVector> Region = PendingRouteBuilds[PendingRouteBuildIndex++];
		++RoutesBuiltThisFrame;

		FNavLocation ProjectedStart;
		if (!NavigationSystem->ProjectPointToNavigation(
			Region.Value, ProjectedStart, FVector(500.0f, 500.0f, 350.0f)))
		{
			QueuedRouteKeys.Remove(Region.Key);
			RouteRetryAfter.Add(Region.Key, Now + 0.25);
			continue;
		}

		const int32 TargetIndex = GetRouteTargetIndex(Region.Key);
		const FVector* RouteGoal = RegionGoals.Find(Region.Key);
		if (!RouteGoal || !TargetLocations.IsValidIndex(TargetIndex))
		{
			QueuedRouteKeys.Remove(Region.Key);
			RouteRetryAfter.Add(Region.Key, Now + 0.25);
			continue;
		}
		UNavigationPath* NavPath = UNavigationSystemV1::FindPathToLocationSynchronously(
			World, ProjectedStart.Location, *RouteGoal, nullptr);
		if (!NavPath || NavPath->PathPoints.Num() < 2)
		{
			QueuedRouteKeys.Remove(Region.Key);
			RouteRetryAfter.Add(Region.Key, Now + 0.25);
			continue;
		}

		FSharedNavRoute Route;
		Route.Start = ProjectedStart.Location;
		Route.Points = NavPath->PathPoints;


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
	uint32 MovingAgentId = 0;

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, &TargetLocations, &MovingAgentId, this, DeltaTime, NavigationSystem,
		 ProjectionExtent](FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> Transforms =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();
		const TArrayView<FMassHordeBehaviorFragment> Behaviors =
			ChunkContext.GetMutableFragmentView<FMassHordeBehaviorFragment>();
		const TArrayView<FMassHordeVelocityFragment> Velocities =
			ChunkContext.GetMutableFragmentView<FMassHordeVelocityFragment>();
		const TArrayView<FMassHordeVisualFacingFragment> VisualFacings =
			ChunkContext.GetMutableFragmentView<FMassHordeVisualFacingFragment>();
		static_cast<void>(Velocities);

		TArray<TPair<float, MassHordeRVO2::FAgent>> CandidateNeighbors;
		CandidateNeighbors.Reserve(32);
		TArray<MassHordeRVO2::FAgent> Neighbors;
		Neighbors.Reserve(16);
		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			CandidateNeighbors.Reset();
			Neighbors.Reset();
			FTransform& Transform = Transforms[Index].GetMutableTransform();
			const FVector Current = Transform.GetLocation();
			const uint32 OwnAgentId = MovingAgentId++;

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
			// Keep agents in attack/hold mode until they have moved well clear
			// of the target. This hysteresis prevents rapid Chase/Attack toggling
			// while crowd separation gently opens space around the player.
			const bool bWasAttacking = Behaviors[Index].State == EMassHordeBehaviorState::Attack;
			const float AttackExitRange = AttackRange + 60.0f;
			const bool bAttacking = BestTargetDistance <= FMath::Square(bWasAttacking ? AttackExitRange : AttackRange);
			Behaviors[Index].State = bAttacking
				? EMassHordeBehaviorState::Attack
				: EMassHordeBehaviorState::Chase;

			FVector MoveDirection = FVector::ZeroVector;
			FVector2D RouteDirection2D = FVector2D::ZeroVector;
			float RouteSlope = 0.0f;
			if (!bAttacking)
			{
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
				const FVector RouteLookAheadPoint = FindRouteLookAhead(Route->Points, Current, FMath::Max(RouteLookAhead, 220.0f));
				const FVector RouteDelta = RouteLookAheadPoint - Current;
				RouteDirection2D = FVector2D(RouteDelta.X, RouteDelta.Y).GetSafeNormal();
				const float HorizontalDistance = FVector2D(RouteDelta.X, RouteDelta.Y).Size();
				RouteSlope = HorizontalDistance > KINDA_SMALL_NUMBER ? RouteDelta.Z / HorizontalDistance : 0.0f;
				MoveDirection = RouteDelta.GetSafeNormal();
				if (MoveDirection.IsNearlyZero() || RouteDirection2D.IsNearlyZero())
				{
					Velocities[Index].Velocity = FVector2D::ZeroVector;
					continue;
				}
			}

			// Store visual facing separately. The Mass transform remains responsible
			// only for position; ActorSync rotates the VAT mesh component instead.
			FVector FacingDirection = bAttacking
				? TargetLocations[TargetIndex] - Current
				: FVector(RouteDirection2D.X, RouteDirection2D.Y, 0.0f);
			FacingDirection.Z = 0.0f;
			if (!FacingDirection.IsNearlyZero())
			{
				VisualFacings[Index].Direction = FacingDirection.GetSafeNormal();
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
							if (Other.Id == OwnAgentId) continue;
							if (FMath::Abs(Other.Height - Current.Z) > 160.0f) continue;
							const float DistanceSq = (Other.Position - FVector2D(Current.X, Current.Y)).SizeSquared();
							// Do not discard coincident agents: they are the highest
							// priority separation case and RVO2 has a deterministic
							// fallback direction for a zero-length separation vector.
							if (DistanceSq > NeighborDistanceSq) continue;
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

			// In attack range, preferred velocity is zero but ORCA still runs.
			// Overlapping agents therefore receive separation velocities instead
			// of all stopping at the exact same point around the player.
			const FVector2D PreferredVelocity = bAttacking
				? FVector2D::ZeroVector
				: RouteDirection2D * MoveSpeed;
			FVector2D SafeVelocity = MassHordeRVO2::Solve(
				FVector2D(Current.X, Current.Y), Velocities[Index].Velocity, PreferredVelocity,
				Neighbors, RVO2AgentRadius, MoveSpeed, RVO2TimeHorizon, DeltaTime, OwnAgentId);

			// In dense crowds ORCA may choose a strong sideways/backward velocity
			// to satisfy every local constraint. That prevents the horde from
			// feeding through ramps and toward the player. Preserve a guaranteed
			// forward component; the post-projection separation pass below handles
			// residual crowd compression without allowing the group to deadlock.
			if (!bAttacking)
			{
				const FVector2D RouteDirection = PreferredVelocity.GetSafeNormal();
				const float ForwardSpeed = FVector2D::DotProduct(SafeVelocity, RouteDirection);
				const float MinimumForwardSpeed = MoveSpeed * 0.70f;
				const float ForwardComponent = FMath::Max(ForwardSpeed, MinimumForwardSpeed);
				FVector2D LateralComponent = SafeVelocity - RouteDirection * ForwardSpeed;

				// Keep enough lateral room for avoidance, but reserve most of the
				// speed budget for actually closing the distance to the player.
				const float LateralSpeedBudget = FMath::Sqrt(FMath::Max(
					0.0f, FMath::Square(MoveSpeed) - FMath::Square(ForwardComponent)));
				LateralComponent = LateralComponent.GetClampedToMaxSize(LateralSpeedBudget);
				SafeVelocity = RouteDirection * ForwardComponent + LateralComponent;
			}
			const float RouteForwardSpeed = FVector2D::DotProduct(SafeVelocity, RouteDirection2D);
			const FVector SafeVelocity3D(
				SafeVelocity.X, SafeVelocity.Y, bAttacking ? 0.0f : RouteForwardSpeed * RouteSlope);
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

			// ORCA constrains velocity before navigation projection, but Recast can
			// snap the result sideways or back onto a crowded polygon. Apply a
			// second, position-based separation correction to the projected point.
			// Both members of a pair use opposite deterministic directions, so
			// exact overlaps do not remain locked together.
			const float MinimumCenterDistance = RVO2AgentRadius * 2.0f;
			FVector2D SeparationCorrection = FVector2D::ZeroVector;
			for (const MassHordeRVO2::FAgent& Other : Neighbors)
			{
				FVector2D Away = FVector2D(Ground.Location.X, Ground.Location.Y) - Other.Position;
				float Distance = Away.Size();
				if (Distance >= MinimumCenterDistance)
				{
					continue;
				}
				if (Distance <= KINDA_SMALL_NUMBER)
				{
					Away = MakePairSeparationDirection(OwnAgentId, Other.Id);
					Distance = 0.0f;
				}
				else
				{
					Away /= Distance;
				}
				// Split penetration correction between the two reciprocal agents.
				SeparationCorrection += Away * ((MinimumCenterDistance - Distance) * 0.5f);
			}

			if (!SeparationCorrection.IsNearlyZero())
			{
				// Keep the correction bounded to avoid teleporting an entity out
				// of the navigation corridor in a single frame.
				SeparationCorrection = SeparationCorrection.GetClampedToMaxSize(MoveSpeed * DeltaTime * 0.75f);
				const FVector CorrectedDesired = Ground.Location
					+ FVector(SeparationCorrection.X, SeparationCorrection.Y, 0.0f);
				FNavLocation CorrectedGround;
				if (NavigationSystem->ProjectPointToNavigation(CorrectedDesired, CorrectedGround, ProjectionExtent)
					&& FVector::DistSquared2D(CorrectedDesired, CorrectedGround.Location) <= FMath::Square(180.0f)
					&& FMath::Abs(CorrectedDesired.Z - CorrectedGround.Location.Z) <= 250.0f)
				{
					Ground = CorrectedGround;
				}
			}

			const FVector ActualMove = Ground.Location - Current;
			if (ActualMove.IsNearlyZero())
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

			// Keep the smoothed route-facing yaw while updating the NavMesh position.
			Transform.SetLocation(Ground.Location);
			Velocities[Index].Velocity = FVector2D(ActualMove.X, ActualMove.Y) / DeltaTime;
		}
	});
}
