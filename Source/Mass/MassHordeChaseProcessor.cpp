// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeChaseProcessor.h"
#include "MassHordeEnemyTrait.h"
#include "MassHordeRVO2.h"

#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"

namespace
{
	struct FFlowQueueNode
	{
		FIntVector Key = FIntVector::ZeroValue;
		float Cost = TNumericLimits<float>::Max();
	};

	static void FlowHeapPush(TArray<FFlowQueueNode>& Heap, const FFlowQueueNode& Node)
	{
		int32 Index = Heap.Add(Node);
		while (Index > 0)
		{
			const int32 Parent = (Index - 1) / 2;
			if (Heap[Parent].Cost <= Heap[Index].Cost) break;
			Heap.Swap(Parent, Index);
			Index = Parent;
		}
	}

	static bool FlowHeapPop(TArray<FFlowQueueNode>& Heap, FFlowQueueNode& OutNode)
	{
		if (Heap.IsEmpty()) return false;
		OutNode = Heap[0];
		const FFlowQueueNode Last = Heap.Pop(EAllowShrinking::No);
		if (Heap.IsEmpty()) return true;
		Heap[0] = Last;
		int32 Index = 0;
		for (;;)
		{
			const int32 Left = Index * 2 + 1;
			const int32 Right = Left + 1;
			int32 Smallest = Index;
			if (Left < Heap.Num() && Heap[Left].Cost < Heap[Smallest].Cost) Smallest = Left;
			if (Right < Heap.Num() && Heap[Right].Cost < Heap[Smallest].Cost) Smallest = Right;
			if (Smallest == Index) break;
			Heap.Swap(Index, Smallest);
			Index = Smallest;
		}
		return true;
	}

	static FIntVector MakeFlowKey(const FVector& Position, const float CellSize)
	{
		return FIntVector(
			FMath::FloorToInt(Position.X / CellSize),
			FMath::FloorToInt(Position.Y / CellSize),
			FMath::FloorToInt(Position.Z / CellSize));
	}

	static bool FindNearbyFlowKey(const FIntVector& Center,
		const TMap<FIntVector, FVector>& Positions, const float CellSize,
		const FVector& WorldPosition, FIntVector& OutKey)
	{
		float BestDistanceSq = TNumericLimits<float>::Max();
		bool bFound = false;
		for (int32 DZ = -1; DZ <= 1; ++DZ)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					const FIntVector Candidate = Center + FIntVector(DX, DY, DZ);
					const FVector* CandidatePosition = Positions.Find(Candidate);
					if (!CandidatePosition) continue;
					const float DistanceSq = FVector::DistSquared(WorldPosition, *CandidatePosition);
					if (DistanceSq < BestDistanceSq)
					{
						BestDistanceSq = DistanceSq;
						OutKey = Candidate;
						bFound = true;
					}
				}
			}
		}
		return bFound && BestDistanceSq <= FMath::Square(CellSize * 1.8f);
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
	if (!World) return;

	UNavigationSystemV1* NavigationSystem = UNavigationSystemV1::GetCurrent(World);
	if (!NavigationSystem) return;

	const float DeltaTime = FMath::Min(Context.GetDeltaTimeSeconds(), 0.05f);
	if (DeltaTime <= 0.0f) return;

	// The current implementation builds one shared field for the nearest player
	// target. It is intended for the current single-player movement pass; the
	// target index can be expanded to one field per player for multiplayer.
	FVector TargetLocation = FVector::ZeroVector;
	bool bHasTarget = false;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (!PC || !IsValid(PC->GetPawn())) continue;
		FNavLocation ProjectedGoal;
		if (NavigationSystem->ProjectPointToNavigation(
			PC->GetPawn()->GetActorLocation(), ProjectedGoal, FVector(500.0f, 500.0f, 1500.0f)))
		{
			TargetLocation = ProjectedGoal.Location;
			bHasTarget = true;
			break;
		}
	}
	if (!bHasTarget) return;

	TArray<FVector> EntityLocations;
	TMap<FIntVector, TArray<MassHordeRVO2::FAgent>> SpatialGrid;
	uint32 GatheredAgentId = 0;
	EntityLocations.Reserve(1024);
	SpatialGrid.Reserve(256);

	const auto ToNeighborCell = [](const FVector& P)
	{
		constexpr float NeighborCellSize = 300.0f;
		constexpr float HeightCellSize = 250.0f;
		return FIntVector(
			FMath::FloorToInt(P.X / NeighborCellSize),
			FMath::FloorToInt(P.Y / NeighborCellSize),
			FMath::FloorToInt(P.Z / HeightCellSize));
	};

	EntityQuery.ForEachEntityChunk(Context, [&EntityLocations, &SpatialGrid, &ToNeighborCell,
		&GatheredAgentId](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms =
			ChunkContext.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FMassHordeAvoidanceFragment> Avoidance =
			ChunkContext.GetFragmentView<FMassHordeAvoidanceFragment>();
		const TConstArrayView<FMassHordeVelocityFragment> Velocities =
			ChunkContext.GetFragmentView<FMassHordeVelocityFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector Position = Transforms[Index].GetTransform().GetLocation();
			EntityLocations.Add(Position);

			MassHordeRVO2::FAgent Agent;
			Agent.Position = FVector2D(Position.X, Position.Y);
			Agent.Velocity = Velocities[Index].Velocity;
			Agent.Height = Position.Z;
			Agent.Id = GatheredAgentId++;
			Agent.Group = Avoidance[Index].Group;
			Agent.Mask = Avoidance[Index].Mask;
			SpatialGrid.FindOrAdd(ToNeighborCell(Position)).Add(Agent);
		}
	});

	if (EntityLocations.IsEmpty())
	{
		FlowDirections.Reset();
		FlowSlopes.Reset();
		FlowPositions.Reset();
		return;
	}

	// Rebuild only when the target has moved materially or agents have reached
	// the edge of the sampled field. The grid is shared by every horde entity.
	bool bNeedsBuild = FlowDirections.IsEmpty()
		|| FVector::DistSquared(TargetLocation, CachedFlowTarget)
			>= FMath::Square(FlowTargetRefreshDistance);

	FBox RequiredBounds(ForceInit);
	RequiredBounds += TargetLocation;
	for (const FVector& Position : EntityLocations) RequiredBounds += Position;
	RequiredBounds = RequiredBounds.ExpandBy(FVector(650.0f, 650.0f, 300.0f));

	if (!bNeedsBuild && CachedFlowBounds.IsValid)
	{
		for (const FVector& Position : EntityLocations)
		{
			if (!CachedFlowBounds.IsInsideOrOn(Position))
			{
				bNeedsBuild = true;
				break;
			}
		}
	}
	else if (!CachedFlowBounds.IsValid)
	{
		bNeedsBuild = true;
	}

	int32 BuiltCellCount = 0;
	int32 ReachableCellCount = 0;
	if (bNeedsBuild)
	{
		float BuildCellSize = FMath::Max(200.0f, FlowCellSize);
		auto EstimateCellCount = [&RequiredBounds](const float Size)
		{
			const FIntVector Min(
				FMath::FloorToInt(RequiredBounds.Min.X / Size),
				FMath::FloorToInt(RequiredBounds.Min.Y / Size),
				FMath::FloorToInt(RequiredBounds.Min.Z / Size));
			const FIntVector Max(
				FMath::FloorToInt(RequiredBounds.Max.X / Size),
				FMath::FloorToInt(RequiredBounds.Max.Y / Size),
				FMath::FloorToInt(RequiredBounds.Max.Z / Size));
			return static_cast<int64>(Max.X - Min.X + 1)
				* static_cast<int64>(Max.Y - Min.Y + 1)
				* static_cast<int64>(Max.Z - Min.Z + 1);
		};
		while (EstimateCellCount(BuildCellSize) > MaxFlowFieldCells && BuildCellSize < 1000.0f)
		{
			BuildCellSize *= 1.25f;
		}

		FlowDirections.Reset();
		FlowSlopes.Reset();
		FlowPositions.Reset();

		const FIntVector MinKey(
			FMath::FloorToInt(RequiredBounds.Min.X / BuildCellSize),
			FMath::FloorToInt(RequiredBounds.Min.Y / BuildCellSize),
			FMath::FloorToInt(RequiredBounds.Min.Z / BuildCellSize));
		const FIntVector MaxKey(
			FMath::FloorToInt(RequiredBounds.Max.X / BuildCellSize),
			FMath::FloorToInt(RequiredBounds.Max.Y / BuildCellSize),
			FMath::FloorToInt(RequiredBounds.Max.Z / BuildCellSize));

		// Sample walkable NavMesh positions into a sparse 3D grid. The Z layers
		// preserve ramps and stacked floors instead of flattening the world.
		for (int32 Z = MinKey.Z; Z <= MaxKey.Z; ++Z)
		{
			for (int32 Y = MinKey.Y; Y <= MaxKey.Y; ++Y)
			{
				for (int32 X = MinKey.X; X <= MaxKey.X; ++X)
				{
					const FIntVector Key(X, Y, Z);
					const FVector Sample(
						(X + 0.5f) * BuildCellSize,
						(Y + 0.5f) * BuildCellSize,
						(Z + 0.5f) * BuildCellSize);
					FNavLocation Projected;
					if (NavigationSystem->ProjectPointToNavigation(
						Sample, Projected,
						FVector(BuildCellSize * 0.55f, BuildCellSize * 0.55f, BuildCellSize * 0.80f)))
					{
						FlowPositions.Add(Key, Projected.Location);
						++BuiltCellCount;
					}
				}
			}
		}

		// Seed reverse Dijkstra at the sampled cell closest to the player.
		FIntVector GoalKey = FIntVector::ZeroValue;
		float GoalDistanceSq = TNumericLimits<float>::Max();
		for (const TPair<FIntVector, FVector>& Cell : FlowPositions)
		{
			const float DistanceSq = FVector::DistSquared(Cell.Value, TargetLocation);
			if (DistanceSq < GoalDistanceSq)
			{
				GoalDistanceSq = DistanceSq;
				GoalKey = Cell.Key;
			}
		}

		TMap<FIntVector, float> IntegrationCosts;
		TArray<FFlowQueueNode> OpenSet;
		if (!FlowPositions.IsEmpty())
		{
			IntegrationCosts.Add(GoalKey, 0.0f);
			FlowHeapPush(OpenSet, { GoalKey, 0.0f });
		}

		FFlowQueueNode QueueNode;
		while (FlowHeapPop(OpenSet, QueueNode))
		{
			const float* KnownCost = IntegrationCosts.Find(QueueNode.Key);
			if (!KnownCost || QueueNode.Cost > *KnownCost + KINDA_SMALL_NUMBER) continue;
			const FVector* CurrentPosition = FlowPositions.Find(QueueNode.Key);
			if (!CurrentPosition) continue;

			for (int32 DZ = -1; DZ <= 1; ++DZ)
			{
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					for (int32 DX = -1; DX <= 1; ++DX)
					{
						if (DX == 0 && DY == 0 && DZ == 0) continue;
						// Never connect vertically stacked samples directly. A
						// floor transition must travel horizontally along a ramp.
						if (DX == 0 && DY == 0) continue;

						const FIntVector NeighborKey = QueueNode.Key + FIntVector(DX, DY, DZ);
						const FVector* NeighborPosition = FlowPositions.Find(NeighborKey);
						if (!NeighborPosition) continue;

						const FVector Delta = *NeighborPosition - *CurrentPosition;
						const float HorizontalDistance = FVector2D(Delta.X, Delta.Y).Size();
						if (HorizontalDistance < BuildCellSize * 0.45f
							|| HorizontalDistance > BuildCellSize * 1.8f
							|| FMath::Abs(Delta.Z) > BuildCellSize * 1.25f)
						{
							continue;
						}

						const float CandidateCost = QueueNode.Cost + Delta.Size();
						const float* ExistingCost = IntegrationCosts.Find(NeighborKey);
						if (!ExistingCost || CandidateCost < *ExistingCost)
						{
							IntegrationCosts.Add(NeighborKey, CandidateCost);
							FlowHeapPush(OpenSet, { NeighborKey, CandidateCost });
						}
					}
				}
			}
		}

		// Convert integration costs into a shared direction field. Every cell
		// points toward its lowest-cost reachable neighbor.
		for (const TPair<FIntVector, float>& CellCost : IntegrationCosts)
		{
			const FVector* CellPosition = FlowPositions.Find(CellCost.Key);
			if (!CellPosition || CellCost.Value <= KINDA_SMALL_NUMBER) continue;

			float BestCost = CellCost.Value;
			FVector BestDirection = FVector::ZeroVector;
			float BestSlope = 0.0f;
			for (int32 DZ = -1; DZ <= 1; ++DZ)
			{
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					for (int32 DX = -1; DX <= 1; ++DX)
					{
						if (DX == 0 && DY == 0) continue;
						const FIntVector NeighborKey = CellCost.Key + FIntVector(DX, DY, DZ);
						const float* NeighborCost = IntegrationCosts.Find(NeighborKey);
						const FVector* NeighborPosition = FlowPositions.Find(NeighborKey);
						if (!NeighborCost || !NeighborPosition || *NeighborCost >= BestCost) continue;

						const FVector Delta = *NeighborPosition - *CellPosition;
						const float HorizontalDistance = FVector2D(Delta.X, Delta.Y).Size();
						if (HorizontalDistance < KINDA_SMALL_NUMBER) continue;
						BestCost = *NeighborCost;
						BestDirection = Delta.GetSafeNormal();
						BestSlope = Delta.Z / HorizontalDistance;
					}
				}
			}
			if (!BestDirection.IsNearlyZero())
			{
				FlowDirections.Add(CellCost.Key, BestDirection);
				FlowSlopes.Add(CellCost.Key, BestSlope);
			}
		}

		FlowCellSize = BuildCellSize;
		CachedFlowTarget = TargetLocation;
		CachedFlowBounds = RequiredBounds;
		LastFlowBuildTime = World->GetTimeSeconds();
		ReachableCellCount = FlowDirections.Num();

		UE_LOG(LogTemp, Display,
			TEXT("Mass Horde Flow Field: Samples=%d Reachable=%d CellSize=%.0f Target=%s"),
			BuiltCellCount, ReachableCellCount, FlowCellSize, *TargetLocation.ToString());
	}

	const FVector ProjectionExtent(120.0f, 120.0f, 700.0f);
	uint32 MovingAgentId = 0;

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, &MovingAgentId, this, DeltaTime,
		 NavigationSystem, ProjectionExtent](FMassExecutionContext& ChunkContext)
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

		const int32 MaxNeighbors = FMath::Max(24, RVO2MaxNeighbors);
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

			const bool bWasAttacking = Behaviors[Index].State == EMassHordeBehaviorState::Attack;
			const bool bAttacking = FVector::DistSquared(Current, CachedFlowTarget)
				<= FMath::Square(bWasAttacking ? AttackRange + 60.0f : AttackRange);
			Behaviors[Index].State = bAttacking
				? EMassHordeBehaviorState::Attack
				: EMassHordeBehaviorState::Chase;

			FVector FlowDirection = FVector::ZeroVector;
			float FlowSlope = 0.0f;
			if (!bAttacking)
			{
				FIntVector FlowKey = MakeFlowKey(Current, FlowCellSize);
				if (!FlowDirections.Contains(FlowKey)
					&& !FindNearbyFlowKey(FlowKey, FlowPositions, FlowCellSize, Current, FlowKey))
				{
					Velocities[Index].Velocity = FVector2D::ZeroVector;
					continue;
				}
				FlowDirection = FlowDirections.FindRef(FlowKey);
				FlowSlope = FlowSlopes.FindRef(FlowKey);
				if (FlowDirection.IsNearlyZero())
				{
					Velocities[Index].Velocity = FVector2D::ZeroVector;
					continue;
				}
			}

			FVector2D FlowDirection2D(FlowDirection.X, FlowDirection.Y);
			FlowDirection2D = FlowDirection2D.GetSafeNormal();
			FVector FacingDirection = bAttacking
				? CachedFlowTarget - Current
				: FVector(FlowDirection2D.X, FlowDirection2D.Y, 0.0f);
			FacingDirection.Z = 0.0f;
			if (!FacingDirection.IsNearlyZero())
			{
				VisualFacings[Index].Direction = FacingDirection.GetSafeNormal();
			}
			VisualFacings[Index].Up = bAttacking
				? FVector::UpVector
				: FVector(-FlowDirection2D.X * FlowSlope,
					-FlowDirection2D.Y * FlowSlope, 1.0f).GetSafeNormal();

			const FIntVector CenterCell = ToNeighborCell(Current);
			const float NeighborDistanceSq = FMath::Square(RVO2NeighborDistance);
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
							if ((Avoidance[Index].Mask & Other.Group) == 0u
								|| (Other.Mask & Avoidance[Index].Group) == 0u) continue;
							if (FMath::Abs(Other.Height - Current.Z) > 160.0f) continue;
							const float DistanceSq =
								(Other.Position - FVector2D(Current.X, Current.Y)).SizeSquared();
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
									if (CandidateNeighbors[CandidateIndex].Key
										> CandidateNeighbors[FarthestIndex].Key)
									{
										FarthestIndex = CandidateIndex;
									}
								}
								if (DistanceSq < CandidateNeighbors[FarthestIndex].Key)
								{
									CandidateNeighbors[FarthestIndex] =
										TPair<float, MassHordeRVO2::FAgent>(DistanceSq, Other);
								}
							}
						}
					}
				}
			}

			CandidateNeighbors.Sort([](const TPair<float, MassHordeRVO2::FAgent>& A,
				const TPair<float, MassHordeRVO2::FAgent>& B)
			{
				return A.Key < B.Key;
			});
			for (const TPair<float, MassHordeRVO2::FAgent>& Candidate : CandidateNeighbors)
			{
				Neighbors.Add(Candidate.Value);
			}

			const FVector2D PreferredVelocity = bAttacking
				? FVector2D::ZeroVector
				: FlowDirection2D * MoveSpeed;

			const FVector2D SafeVelocity = MassHordeRVO2::Solve(
				FVector2D(Current.X, Current.Y), Velocities[Index].Velocity,
				PreferredVelocity, Neighbors, RVO2AgentRadius, MoveSpeed,
				RVO2TimeHorizon, DeltaTime, OwnAgentId);

			const float ForwardSpeed = FVector2D::DotProduct(SafeVelocity, FlowDirection2D);
			const FVector Desired = Current + FVector(
				SafeVelocity.X, SafeVelocity.Y,
				bAttacking ? 0.0f : ForwardSpeed * FlowSlope) * DeltaTime;

			FNavLocation Ground;
			if (!NavigationSystem->ProjectPointToNavigation(Desired, Ground, ProjectionExtent))
			{
				Velocities[Index].Velocity = FVector2D::ZeroVector;
				continue;
			}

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

			Transform.SetLocation(Ground.Location);
			Velocities[Index].Velocity = FVector2D(ActualMove.X, ActualMove.Y) / DeltaTime;
		}
	});
}
