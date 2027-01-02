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
#include "NavigationData.h"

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
	EntityQuery.AddRequirement<FMassHordeAvoidanceFragment>(EMassFragmentAccess::ReadOnly);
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
		// A finer density grid gives the pressure field useful gradients while
		// the 3x3 neighborhood still covers the full local RVO query radius.
		constexpr float NeighborCellSize = 300.0f;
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
		const TConstArrayView<FMassHordeAvoidanceFragment> Avoidance =
			ChunkContext.GetFragmentView<FMassHordeAvoidanceFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Position = Transforms[Index].GetTransform().GetLocation();
			EntityLocations.Add(Position);
			MassHordeRVO2::FAgent GatheredAgent;
			GatheredAgent.Position = FVector2D(Position.X, Position.Y);
			GatheredAgent.Velocity = ChunkContext.GetFragmentView<FMassHordeVelocityFragment>()[Index].Velocity;
			GatheredAgent.Height = static_cast<float>(Position.Z);
			GatheredAgent.Id = GatheredAgentId++;
			GatheredAgent.Group = Avoidance[Index].Group;
			GatheredAgent.Mask = Avoidance[Index].Mask;
			SpatialGrid.FindOrAdd(ToNeighborCell(Position)).Add(GatheredAgent);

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
	TSet<FIntVector> ActiveRegionKeys;
	ActiveRegionKeys.Reserve(RegionRepresentatives.Num());
	for (const TPair<FIntVector, FVector>& Region : RegionRepresentatives)
	{
		ActiveRegionKeys.Add(Region.Key);
	}
	for (auto It = SharedRoutes.CreateIterator(); It; ++It)
	{
		if (!RegionRepresentatives.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = RouteRetryAfter.CreateIterator(); It; ++It)
	{
		if (!ActiveRegionKeys.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	// Compact already-processed entries and discard queued regions that no
	// longer contain agents. Without this, stale work can accumulate while
	// a large horde streams through a long level.
	if (PendingRouteBuildIndex > 0)
	{
		PendingRouteBuilds.RemoveAt(0, PendingRouteBuildIndex, EAllowShrinking::No);
		PendingRouteBuildIndex = 0;
	}
	PendingRouteBuilds.RemoveAll([&ActiveRegionKeys, &QueuedRouteKeys](const TPair<FIntVector, FVector>& Pending)
	{
		if (!ActiveRegionKeys.Contains(Pending.Key))
		{
			QueuedRouteKeys.Remove(Pending.Key);
			return true;
		}
		return false;
	});
	for (auto It = QueuedRouteKeys.CreateIterator(); It; ++It)
	{
		if (!ActiveRegionKeys.Contains(*It) && !SharedRoutes.Contains(*It))
		{
			It.RemoveCurrent();
		}
	}

	if (EntityLocations.IsEmpty())
	{
		SmoothedCellDensity.Reset();
		return;
	}
	// Smooth cell occupancy over time so pressure does not flip direction at
	// cell boundaries or oscillate when agents briefly cross a cell edge.
	const float DensityBlend = 1.0f - FMath::Exp(-4.0f * DeltaTime);
	for (const TPair<FIntVector, TArray<MassHordeRVO2::FAgent>>& Cell : SpatialGrid)
	{
		float& SmoothedDensity = SmoothedCellDensity.FindOrAdd(Cell.Key, 0.0f);
		SmoothedDensity = FMath::Lerp(SmoothedDensity, static_cast<float>(Cell.Value.Num()), DensityBlend);
	}
	for (auto It = SmoothedCellDensity.CreateIterator(); It; ++It)
	{
		if (!SpatialGrid.Contains(It.Key()))
		{
			It.Value() = FMath::FInterpTo(It.Value(), 0.0f, DeltaTime, 2.5f);
			if (It.Value() < 0.05f)
			{
				It.RemoveCurrent();
			}
		}
	}

	const double Now = World->GetTimeSeconds();
	bool bGoalMoved = CachedRouteGoals.Num() != TargetLocations.Num();
	if (!bGoalMoved)
	{
		for (int32 TargetIndex = 0; TargetIndex < TargetLocations.Num(); ++TargetIndex)
		{
			if (FVector::DistSquared(TargetLocations[TargetIndex], CachedRouteGoals[TargetIndex]) > FMath::Square(250.0f))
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
		++RouteRequestGeneration;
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

	// Submit a bounded number of asynchronous Recast path requests per frame.
	// QueuedRouteKeys remains populated until the callback completes, preventing
	// duplicate requests for the same occupied region.
	constexpr int32 MaxRouteRequestsPerFrame = 8;
	int32 RouteRequestsThisFrame = 0;
	ANavigationData* NavData = NavigationSystem->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
	while (NavData && PendingRouteBuildIndex < PendingRouteBuilds.Num()
		&& RouteRequestsThisFrame < MaxRouteRequestsPerFrame)
	{
		const TPair<FIntVector, FVector> Region = PendingRouteBuilds[PendingRouteBuildIndex++];
		++RouteRequestsThisFrame;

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

		const FVector GoalSnapshot = *RouteGoal;
		const FIntVector RegionKey = Region.Key;
		const uint32 RequestGeneration = RouteRequestGeneration;
		FPathFindingQuery Query(this, *NavData, ProjectedStart.Location, GoalSnapshot,
			NavData->GetDefaultQueryFilter(), nullptr, 0.0f, true);
		Query.SetAllowPartialPaths(false);

		TWeakObjectPtr<UMassHordeChaseProcessor> WeakThis(this);
		FNavPathQueryDelegate Delegate;
		Delegate.BindLambda([WeakThis, RegionKey, RequestGeneration](
			uint32 QueryID, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path)
		{
			UMassHordeChaseProcessor* Processor = WeakThis.Get();
			if (!Processor || Processor->RouteRequestGeneration != RequestGeneration)
			{
				return;
			}

			Processor->QueuedRouteKeys.Remove(RegionKey);
			if (Result == ENavigationQueryResult::Success && Path.IsValid()
				&& Path->GetPathPoints().Num() >= 2)
			{
				FSharedNavRoute Route;
				const TArray<FNavPathPoint>& PathPoints = Path->GetPathPoints();
				Route.Points.Reserve(PathPoints.Num());
				for (const FNavPathPoint& Point : PathPoints)
				{
					Route.Points.Add(Point.Location);
				}
				Route.Start = Route.Points[0];
				Processor->SharedRoutes.Add(RegionKey, MoveTemp(Route));
				Processor->RouteRetryAfter.Remove(RegionKey);
			}
			else
			{
				Processor->RouteRetryAfter.Add(RegionKey, Processor->GetWorld()
					? Processor->GetWorld()->GetTimeSeconds() + 0.5 : 0.5);
			}
		});

		NavigationSystem->FindPathAsync(FNavAgentProperties(), MoveTemp(Query), Delegate, EPathFindingMode::Regular);
	}

	if (PendingRouteBuildIndex >= PendingRouteBuilds.Num())
	{
		PendingRouteBuilds.Reset();
		PendingRouteBuildIndex = 0;
	}

	if (RouteRequestsThisFrame > 0)
	{
		UE_LOG(LogTemp, Display,
			TEXT("Mass Horde Shared Navigation: CachedRoutes=%d PendingRoutes=%d RequestsThisFrame=%d Goal=%s"),
			SharedRoutes.Num(), PendingRouteBuilds.Num(), RouteRequestsThisFrame, TargetLocations.IsEmpty() ? TEXT("None") : *TargetLocations[0].ToString());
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
		const TConstArrayView<FMassHordeAvoidanceFragment> Avoidance =
			ChunkContext.GetFragmentView<FMassHordeAvoidanceFragment>();
		static_cast<void>(Velocities);

		const int32 MaxNeighbors = FMath::Max(1, RVO2MaxNeighbors);
		TArray<TPair<float, MassHordeRVO2::FAgent>> CandidateNeighbors;
		CandidateNeighbors.Reserve(MaxNeighbors);
		TArray<MassHordeRVO2::FAgent> Neighbors;
		Neighbors.Reserve(MaxNeighbors);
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
			// Approximate the supporting ground normal from the route grade.
			VisualFacings[Index].Up = bAttacking
				? FVector::UpVector
				: FVector(-RouteDirection2D.X * RouteSlope, -RouteDirection2D.Y * RouteSlope, 1.0f).GetSafeNormal();

			const FIntVector CenterCell = ToNeighborCell(Current);
			const float LocalDensity = SmoothedCellDensity.FindRef(CenterCell);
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
							if ((Avoidance[Index].Mask & Other.Group) == 0u || (Other.Mask & Avoidance[Index].Group) == 0u) continue;
							if (FMath::Abs(Other.Height - Current.Z) > 160.0f) continue;
							const float DistanceSq = (Other.Position - FVector2D(Current.X, Current.Y)).SizeSquared();
							// Do not discard coincident agents: they are the highest
							// priority separation case and RVO2 has a deterministic
							// fallback direction for a zero-length separation vector.
							if (DistanceSq > NeighborDistanceSq) continue;
							if (CandidateNeighbors.Num() < MaxNeighbors)
							{
								CandidateNeighbors.Emplace(DistanceSq, Other);
							}
							else
							{
								int32 FarthestIndex = 0;
								for (int32 CandidateIndex = 1; CandidateIndex < CandidateNeighbors.Num(); ++CandidateIndex)
								{
									if (CandidateNeighbors[CandidateIndex].Key > CandidateNeighbors[FarthestIndex].Key)
										FarthestIndex = CandidateIndex;
								}
								if (DistanceSq < CandidateNeighbors[FarthestIndex].Key)
									CandidateNeighbors[FarthestIndex] = TPair<float, MassHordeRVO2::FAgent>(DistanceSq, Other);
							}
						}
					}
				}
			}
			CandidateNeighbors.Sort([](const TPair<float, MassHordeRVO2::FAgent>& A,
				const TPair<float, MassHordeRVO2::FAgent>& B) { return A.Key < B.Key; });
			const int32 NeighborCount = CandidateNeighbors.Num();
			Neighbors.Reserve(NeighborCount);
			for (int32 NeighborIndex = 0; NeighborIndex < NeighborCount; ++NeighborIndex)
				Neighbors.Add(CandidateNeighbors[NeighborIndex].Value);

			// Decoupled crowd pressure: use coarse cell occupancy to gently bias
			// agents toward less crowded neighboring cells. This is deliberately
			// separate from RVO2, so every agent does not need a strong pairwise
			// repulsion force to find room to pass.
			FVector2D PressureDirection = FVector2D::ZeroVector;
			if (!bAttacking)
			{
				const float CenterDensity = LocalDensity;
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					for (int32 DY = -1; DY <= 1; ++DY)
					{
						if (DX == 0 && DY == 0) continue;
						const TArray<MassHordeRVO2::FAgent>* NeighborCell = SpatialGrid.Find(
							FIntVector(CenterCell.X + DX, CenterCell.Y + DY, CenterCell.Z));
						const float NeighborDensity = SmoothedCellDensity.FindRef(
							FIntVector(CenterCell.X + DX, CenterCell.Y + DY, CenterCell.Z));
						const float DensityDifference = CenterDensity - NeighborDensity;
						if (DensityDifference > 0.15f)
						{
							PressureDirection += FVector2D(static_cast<float>(DX), static_cast<float>(DY))
								* DensityDifference;
						}
					}
				}
				PressureDirection = PressureDirection.GetSafeNormal();
			}

			// Flow direction remains dominant. Pressure is a gentle lateral
			// preference, not a force that can reverse the route or stop progress.
			// Deterministic alternating lane preference prevents large groups
			// approaching one another from choosing the exact same passing side.
			// It is deliberately weak and disappears in attack/hold mode.
			const float LaneSide = (OwnAgentId & 1u) == 0u ? 1.0f : -1.0f;
			const FVector2D LaneBias = FVector2D(-RouteDirection2D.Y, RouteDirection2D.X)
				* (MoveSpeed * 0.08f * LaneSide);
			FVector2D PreferredVelocity = bAttacking
				? FVector2D::ZeroVector
				: (RouteDirection2D * MoveSpeed
					+ PressureDirection * (MoveSpeed * 0.25f)
					+ LaneBias).GetClampedToMaxSize(MoveSpeed);
			// Compress the effective personal-space radius as local density rises.
			// This enables close pass-through in a packed horde without disabling
			// predictive avoidance in ordinary-density situations.
			const float DensityCompression = FMath::Clamp(
				(LocalDensity - 4.0f) / 24.0f, 0.0f, 0.35f);
			const float EffectiveAgentRadius = RVO2AgentRadius * (1.0f - DensityCompression);

			FVector2D SafeVelocity = MassHordeRVO2::Solve(
				FVector2D(Current.X, Current.Y), Velocities[Index].Velocity, PreferredVelocity,
				Neighbors, EffectiveAgentRadius, MoveSpeed, RVO2TimeHorizon, DeltaTime, OwnAgentId);

			// In dense crowds ORCA may choose a strong sideways/backward velocity
			// to satisfy every local constraint. That prevents the horde from
			// feeding through ramps and toward the player. Preserve a guaranteed
			// forward component; the pressure field handles broad crowd distribution.
			if (!bAttacking)
			{
				const FVector2D RouteDirection = RouteDirection2D;
				const float ForwardSpeed = FVector2D::DotProduct(SafeVelocity, RouteDirection);
				const float MinimumForwardSpeed = MoveSpeed * 0.45f;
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
			// Velocity-change banking is visual-only. It never alters the Mass root,
			// navigation projection or the velocity selected by ORCA.
			if (!bAttacking)
			{
				const FVector2D PreviousVelocity = Velocities[Index].Velocity;
				const FVector2D Acceleration = (SafeVelocity - PreviousVelocity) / FMath::Max(DeltaTime, 0.001f);
				const FVector2D RouteRight(-RouteDirection2D.Y, RouteDirection2D.X);
				const float LateralAcceleration = FVector2D::DotProduct(Acceleration, RouteRight);
				const float BankAngle = FMath::Clamp(-FMath::Atan2(LateralAcceleration, 980.0f),
					-FMath::DegreesToRadians(12.0f), FMath::DegreesToRadians(12.0f));
				const FVector SurfaceUp(-RouteDirection2D.X * RouteSlope, -RouteDirection2D.Y * RouteSlope, 1.0f);
				VisualFacings[Index].Up = FQuat(FacingDirection.GetSafeNormal(), BankAngle)
					.RotateVector(SurfaceUp.GetSafeNormal()).GetSafeNormal();
			}
			else
			{
				VisualFacings[Index].Up = FVector::UpVector;
			}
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

 			// Do not run a second hard separation pass after NavMesh projection.
			// It can push agents outside the corridor and make reciprocal agents
			// oscillate or repeatedly fail projection. RVO2 plus the decoupled
			// pressure preference now handle local spacing before projection.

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
