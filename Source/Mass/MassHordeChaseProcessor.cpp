// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeChaseProcessor.h"

#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"

namespace
{
	struct FFlowHeapNode
	{
		int32 Index = INDEX_NONE;
		float Distance = 0.0f;
	};

	static int32 ToGridIndex(const int32 X, const int32 Y, const int32 Width)
	{
		return Y * Width + X;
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
		TargetPawn->GetActorLocation(), ProjectedGoal, FVector(500.0f, 500.0f, 1000.0f)))
	{
		return;
	}

	// Gather the current crowd once. The same positions also build the local
	// neighbor hash used by the inexpensive separation steering.
	TArray<FVector> EntityLocations;
	TMap<FIntPoint, TArray<FVector>> SpatialGrid;
	EntityLocations.Reserve(1024);
	SpatialGrid.Reserve(256);

	constexpr float NeighborCellSize = 250.0f;
	const auto ToNeighborCell = [](const FVector& P)
	{
		return FIntPoint(
			FMath::FloorToInt(P.X / NeighborCellSize),
			FMath::FloorToInt(P.Y / NeighborCellSize));
	};

	EntityQuery.ForEachEntityChunk(Context, [&EntityLocations, &SpatialGrid, &ToNeighborCell]
		(FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms =
			ChunkContext.GetFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			const FVector P = Transforms[Index].GetTransform().GetLocation();
			EntityLocations.Add(P);
			SpatialGrid.FindOrAdd(ToNeighborCell(P)).Add(P);
		}
	});

	if (EntityLocations.IsEmpty())
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	const bool bGoalMoved =
		FVector::DistSquared2D(ProjectedGoal.Location, CachedFlowGoal) > FMath::Square(200.0f);
	const bool bRebuild = LastFlowFieldBuildTime < 0.0
		|| (Now - LastFlowFieldBuildTime) >= 0.75
		|| bGoalMoved
		|| GridWidth <= 0
		|| GridHeight <= 0;

	if (bRebuild)
	{
		// Build a bounded grid around the complete crowd and target. A hard
		// dimension cap prevents pathological memory/time growth in open worlds.
		FVector Min = ProjectedGoal.Location;
		FVector Max = ProjectedGoal.Location;
		for (const FVector& P : EntityLocations)
		{
			Min.X = FMath::Min(Min.X, P.X);
			Min.Y = FMath::Min(Min.Y, P.Y);
			Max.X = FMath::Max(Max.X, P.X);
			Max.Y = FMath::Max(Max.Y, P.Y);
		}

		const FVector Center((Min.X + Max.X) * 0.5f, (Min.Y + Max.Y) * 0.5f, ProjectedGoal.Location.Z);
		constexpr int32 MaxGridDimension = 160;
		const float HalfExtent = (MaxGridDimension * CellSize) * 0.5f;
		Min.X = FMath::Max(Min.X - 1000.0f, Center.X - HalfExtent);
		Min.Y = FMath::Max(Min.Y - 1000.0f, Center.Y - HalfExtent);
		Max.X = FMath::Min(Max.X + 1000.0f, Center.X + HalfExtent);
		Max.Y = FMath::Min(Max.Y + 1000.0f, Center.Y + HalfExtent);

		GridOrigin = FVector(Min.X, Min.Y, ProjectedGoal.Location.Z);
		GridWidth = FMath::Clamp(FMath::CeilToInt((Max.X - Min.X) / CellSize) + 1, 8, MaxGridDimension);
		GridHeight = FMath::Clamp(FMath::CeilToInt((Max.Y - Min.Y) / CellSize) + 1, 8, MaxGridDimension);

		const int32 CellCount = GridWidth * GridHeight;
		WalkableCells.Init(0, CellCount);
		IntegrationField.Init(TNumericLimits<float>::Max(), CellCount);
		FlowDirections.Init(FVector::ZeroVector, CellCount);

		// A cell exists only where the Recast NavMesh can project a point.
		// This makes cliffs, holes and most static obstacles impassable.
		for (int32 Y = 0; Y < GridHeight; ++Y)
		{
			for (int32 X = 0; X < GridWidth; ++X)
			{
				const int32 CellIndex = ToGridIndex(X, Y, GridWidth);
				const FVector Sample(
					GridOrigin.X + X * CellSize,
					GridOrigin.Y + Y * CellSize,
					ProjectedGoal.Location.Z);

				FNavLocation Ground;
				if (NavigationSystem->ProjectPointToNavigation(
					Sample, Ground, FVector(CellSize * 0.45f, CellSize * 0.45f, 500.0f)))
				{
					WalkableCells[CellIndex] = 1;
				}
			}
		}

		const FIntPoint GoalCoord(
			FMath::Clamp(FMath::RoundToInt((ProjectedGoal.Location.X - GridOrigin.X) / CellSize), 0, GridWidth - 1),
			FMath::Clamp(FMath::RoundToInt((ProjectedGoal.Location.Y - GridOrigin.Y) / CellSize), 0, GridHeight - 1));
		int32 GoalIndex = INDEX_NONE;
		float BestGoalDistanceSquared = TNumericLimits<float>::Max();
		for (int32 Y = 0; Y < GridHeight; ++Y)
		{
			for (int32 X = 0; X < GridWidth; ++X)
			{
				const int32 CandidateIndex = ToGridIndex(X, Y, GridWidth);
				if (WalkableCells[CandidateIndex] == 0)
				{
					continue;
				}
				const float DX = (X - GoalCoord.X) * CellSize;
				const float DY = (Y - GoalCoord.Y) * CellSize;
				const float DistanceSquared = DX * DX + DY * DY;
				if (DistanceSquared < BestGoalDistanceSquared)
				{
					BestGoalDistanceSquared = DistanceSquared;
					GoalIndex = CandidateIndex;
				}
			}
		}

		if (GoalIndex != INDEX_NONE)
		{
			// Binary min-heap for Dijkstra. This avoids a quadratic scan of the
			// integration field when the grid contains tens of thousands of cells.
			TArray<FFlowHeapNode> Heap;
			Heap.Reserve(CellCount);
			auto HeapPush = [&Heap](const FFlowHeapNode& Node)
			{
				int32 Child = Heap.Add(Node);
				while (Child > 0)
				{
					const int32 Parent = (Child - 1) / 2;
					if (Heap[Parent].Distance <= Heap[Child].Distance)
					{
						break;
					}
					Heap.Swap(Parent, Child);
					Child = Parent;
				}
			};
			auto HeapPop = [&Heap]()
			{
				const FFlowHeapNode Result = Heap[0];
				const FFlowHeapNode Last = Heap.Pop(EAllowShrinking::No);
				if (!Heap.IsEmpty())
				{
					Heap[0] = Last;
					int32 Parent = 0;
					for (;;)
					{
						const int32 Left = Parent * 2 + 1;
						const int32 Right = Left + 1;
						if (Left >= Heap.Num())
						{
							break;
						}
						int32 Smallest = Left;
						if (Right < Heap.Num() && Heap[Right].Distance < Heap[Left].Distance)
						{
							Smallest = Right;
						}
						if (Heap[Parent].Distance <= Heap[Smallest].Distance)
						{
							break;
						}
						Heap.Swap(Parent, Smallest);
						Parent = Smallest;
					}
				}
				return Result;
			};

			IntegrationField[GoalIndex] = 0.0f;
			HeapPush({GoalIndex, 0.0f});

			const int32 OffsetX[8] = {-1, 1, 0, 0, -1, -1, 1, 1};
			const int32 OffsetY[8] = {0, 0, -1, 1, -1, 1, -1, 1};

			while (!Heap.IsEmpty())
			{
				const FFlowHeapNode Current = HeapPop();
				if (Current.Distance > IntegrationField[Current.Index])
				{
					continue;
				}

				const int32 X = Current.Index % GridWidth;
				const int32 Y = Current.Index / GridWidth;

				for (int32 DirectionIndex = 0; DirectionIndex < 8; ++DirectionIndex)
				{
					const int32 NX = X + OffsetX[DirectionIndex];
					const int32 NY = Y + OffsetY[DirectionIndex];
					if (NX < 0 || NY < 0 || NX >= GridWidth || NY >= GridHeight)
					{
						continue;
					}

					const int32 NeighborIndex = ToGridIndex(NX, NY, GridWidth);
					if (WalkableCells[NeighborIndex] == 0)
					{
						continue;
					}

					// Do not allow diagonal corner cutting through blocked cells.
					if (DirectionIndex >= 4)
					{
						const int32 SideA = ToGridIndex(X + OffsetX[DirectionIndex], Y, GridWidth);
						const int32 SideB = ToGridIndex(X, Y + OffsetY[DirectionIndex], GridWidth);
						if (WalkableCells[SideA] == 0 || WalkableCells[SideB] == 0)
						{
							continue;
						}
					}

					const float StepCost = (DirectionIndex < 4) ? CellSize : CellSize * 1.41421356f;
					const float Candidate = Current.Distance + StepCost;
					if (Candidate < IntegrationField[NeighborIndex])
					{
						IntegrationField[NeighborIndex] = Candidate;
						HeapPush({NeighborIndex, Candidate});
					}
				}
			}

			// Convert the integration field into one direction per walkable cell.
			for (int32 Y = 0; Y < GridHeight; ++Y)
			{
				for (int32 X = 0; X < GridWidth; ++X)
				{
					const int32 CellIndex = ToGridIndex(X, Y, GridWidth);
					if (WalkableCells[CellIndex] == 0
						|| IntegrationField[CellIndex] == TNumericLimits<float>::Max())
					{
						continue;
					}

					FVector Direction = FVector::ZeroVector;
					const float Here = IntegrationField[CellIndex];

					for (int32 DirectionIndex = 0; DirectionIndex < 8; ++DirectionIndex)
					{
						const int32 NX = X + OffsetX[DirectionIndex];
						const int32 NY = Y + OffsetY[DirectionIndex];
						if (NX < 0 || NY < 0 || NX >= GridWidth || NY >= GridHeight)
						{
							continue;
						}

						const int32 NeighborIndex = ToGridIndex(NX, NY, GridWidth);
						if (WalkableCells[NeighborIndex] == 0
							|| IntegrationField[NeighborIndex] >= Here)
						{
							continue;
						}

						const FVector Step(
							static_cast<float>(OffsetX[DirectionIndex]),
							static_cast<float>(OffsetY[DirectionIndex]),
							0.0f);
						Direction += Step / (DirectionIndex < 4 ? 1.0f : 1.41421356f);
					}

					FlowDirections[CellIndex] = Direction.GetSafeNormal2D();
				}
			}
		}

		CachedFlowGoal = ProjectedGoal.Location;
		LastFlowFieldBuildTime = Now;

		int32 WalkableCount = 0;
		int32 ReachableCount = 0;
		for (int32 Index = 0; Index < CellCount; ++Index)
		{
			WalkableCount += WalkableCells[Index] != 0 ? 1 : 0;
			ReachableCount += IntegrationField[Index] < TNumericLimits<float>::Max() ? 1 : 0;
		}

		UE_LOG(LogTemp, Display,
			TEXT("Mass Horde FlowField: Grid=%dx%d Cells=%d Walkable=%d Reachable=%d CellSize=%.0f Goal=%s"),
			GridWidth, GridHeight, CellCount, WalkableCount, ReachableCount, CellSize,
			*CachedFlowGoal.ToString());
	}

	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);
	const FVector ProjectionExtent(CellSize * 0.5f, CellSize * 0.5f, 300.0f);

	EntityQuery.ForEachEntityChunk(Context,
		[&SpatialGrid, &ToNeighborCell, this, DeltaTime, NavigationSystem,
		 SeparationRadiusSquared, ProjectionExtent]
		(FMassExecutionContext& ChunkContext)
	{
		const TArrayView<FTransformFragment> Transforms =
			ChunkContext.GetMutableFragmentView<FTransformFragment>();

		for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index)
		{
			FTransform& Transform = Transforms[Index].GetMutableTransform();
			const FVector Current = Transform.GetLocation();

			const int32 X = FMath::RoundToInt((Current.X - GridOrigin.X) / CellSize);
			const int32 Y = FMath::RoundToInt((Current.Y - GridOrigin.Y) / CellSize);
			if (X < 0 || Y < 0 || X >= GridWidth || Y >= GridHeight)
			{
				continue;
			}

			const int32 CellIndex = ToGridIndex(X, Y, GridWidth);
			if (!FlowDirections.IsValidIndex(CellIndex) || WalkableCells[CellIndex] == 0)
			{
				continue;
			}

			FVector FlowDirection = FlowDirections[CellIndex];
			if (FlowDirection.IsNearlyZero())
			{
				continue;
			}

			// Local separation is deliberately weaker than the shared global
			// flow so crowd pressure cannot make the group orbit or reverse.
			FVector2D Separation = FVector2D::ZeroVector;
			const FIntPoint CenterCell = ToNeighborCell(Current);
			for (int32 DX = -1; DX <= 1; ++DX)
			{
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					const TArray<FVector>* Neighbors = SpatialGrid.Find(
						FIntPoint(CenterCell.X + DX, CenterCell.Y + DY));
					if (!Neighbors)
					{
						continue;
					}

					for (const FVector& Other : *Neighbors)
					{
						const FVector2D Offset(Other.X - Current.X, Other.Y - Current.Y);
						const float DistSq = Offset.SizeSquared();
						if (DistSq <= KINDA_SMALL_NUMBER || DistSq >= SeparationRadiusSquared)
						{
							continue;
						}
						const float Distance = FMath::Sqrt(DistSq);
						Separation -= Offset.GetSafeNormal() * (1.0f - Distance / SeparationRadius);
					}
				}
			}

			const FVector2D Flow2D(FlowDirection.X, FlowDirection.Y);
			const FVector2D Separation2D = Separation.GetSafeNormal();
			const FVector2D Steering = (Flow2D + Separation2D * SeparationStrength).GetSafeNormal();
			if (Steering.IsNearlyZero())
			{
				continue;
			}

			const FVector MoveDirection(Steering.X, Steering.Y, 0.0f);
			const FVector Desired = Current + MoveDirection * MoveSpeed * DeltaTime;

			FNavLocation Ground;
			if (!NavigationSystem->ProjectPointToNavigation(Desired, Ground, ProjectionExtent))
			{
				continue;
			}

			// Reject large lateral snaps so a nearby wall cannot teleport an
			// agent onto another navmesh island.
			if (FVector::DistSquared2D(Desired, Ground.Location) > FMath::Square(CellSize * 0.45f))
			{
				continue;
			}

			const FRotator DesiredRotation = MoveDirection.Rotation();
			const FRotator NewRotation = FMath::RInterpTo(
				Transform.GetRotation().Rotator(), DesiredRotation, DeltaTime, TurnRate);

			Transform.SetLocation(Ground.Location);
			Transform.SetRotation(NewRotation.Quaternion());
		}
	});
}
