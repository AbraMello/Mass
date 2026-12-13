// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityFragments.h"
#include "MassHordeVisualReplicator.h"

void UMassHordeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// The server creates and simulates the one shared population.
	if (InWorld.GetNetMode() == NM_Client)
	{
		return;
	}

	SpawnInitialTestPopulation(InWorld);
}

void UMassHordeSubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_Client || HordeEntities.IsEmpty())
	{
		return;
	}

	MovementAccumulator += FMath::Min(DeltaTime, 0.25f);
	while (MovementAccumulator >= MovementStep)
	{
		TickHordeMovement(*World, MovementStep);
		MovementAccumulator -= MovementStep;
	}

	ReplicationAccumulator += DeltaTime;
	if (ReplicationAccumulator >= ReplicationStep)
	{
		PublishVisualSnapshot();
		ReplicationAccumulator = FMath::Fmod(ReplicationAccumulator, ReplicationStep);
	}
}

TStatId UMassHordeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMassHordeSubsystem, STATGROUP_Tickables);
}

bool UMassHordeSubsystem::IsTickable() const
{
	const UWorld* World = GetWorld();
	return World != nullptr
		&& World->IsGameWorld()
		&& World->GetNetMode() != NM_Client
		&& !HordeEntities.IsEmpty();
}

void UMassHordeSubsystem::SpawnInitialTestPopulation(UWorld& World)
{
	UMassEntitySubsystem* MassEntitySubsystem = World.GetSubsystem<UMassEntitySubsystem>();
	if (MassEntitySubsystem == nullptr)
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: UMassEntitySubsystem is unavailable."));
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();

	TArray<const UScriptStruct*> FragmentTypes;
	FragmentTypes.Add(FTransformFragment::StaticStruct());
	FragmentTypes.Add(FMassHordeFragment::StaticStruct());

	const FMassArchetypeHandle HordeArchetype =
		EntityManager.CreateArchetype(FragmentTypes, FMassArchetypeCreationParams());

	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	EntityManager.BatchCreateEntities(
		HordeArchetype,
		SharedFragmentValues,
		InitialTestEnemyCount,
		HordeEntities);

	FVector SpawnAnchor = FVector::ZeroVector;
	for (TActorIterator<APawn> It(&World); It; ++It)
	{
		const APawn* Pawn = *It;
		if (IsValid(Pawn) && Pawn->IsPlayerControlled())
		{
			SpawnAnchor = Pawn->GetActorLocation();
			break;
		}
	}

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const int32 GridX = Index % TestGridWidth;
		const int32 GridY = Index / TestGridWidth;

		const FVector SpawnLocation = SpawnAnchor + FVector(
			(GridX - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			(GridY - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			0.0f);

		FTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FTransformFragment>(HordeEntities[Index]);
		TransformFragment.GetMutableTransform().SetLocation(SpawnLocation);

		FMassHordeFragment& HordeFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeFragment>(HordeEntities[Index]);
		HordeFragment.EnemyId = Index;
		HordeFragment.Health = 100.0f;
		HordeFragment.Velocity = FVector::ZeroVector;
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	VisualReplicator = World.SpawnActor<AMassHordeVisualReplicator>(
		AMassHordeVisualReplicator::StaticClass(),
		FTransform::Identity,
		SpawnParameters);

	if (VisualReplicator == nullptr)
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: Failed to spawn visual replication bridge."));
	}
	else
	{
		PublishVisualSnapshot();
	}

	UE_LOG(
		LogTemp,
		Display,
		TEXT("MASS HORDE: Server created %d Mass enemies. NetMode=%d"),
		HordeEntities.Num(),
		static_cast<int32>(World.GetNetMode()));
}

void UMassHordeSubsystem::TickHordeMovement(UWorld& World, float DeltaTime)
{
	UMassEntitySubsystem* MassEntitySubsystem = World.GetSubsystem<UMassEntitySubsystem>();
	if (MassEntitySubsystem == nullptr)
	{
		return;
	}

	TArray<FVector> PlayerLocations;
	for (TActorIterator<APawn> It(&World); It; ++It)
	{
		const APawn* Pawn = *It;
		if (IsValid(Pawn) && Pawn->IsPlayerControlled())
		{
			PlayerLocations.Add(Pawn->GetActorLocation());
		}
	}

	if (PlayerLocations.IsEmpty())
	{
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();

	// Build a 2D spatial hash once per simulation step. Each enemy only checks
	// nearby buckets, avoiding an all-pairs O(N^2) separation pass.
	const float CellSize = SeparationRadius;
	TArray<FVector> Positions;
	Positions.SetNum(HordeEntities.Num());

	TMap<FIntPoint, TArray<int32>> SpatialBuckets;
	SpatialBuckets.Reserve(HordeEntities.Num());

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const FMassEntityHandle Entity = HordeEntities[Index];
		if (!EntityManager.IsEntityValid(Entity))
		{
			continue;
		}

		const FVector Location = EntityManager
			.GetFragmentDataChecked<FTransformFragment>(Entity)
			.GetTransform().GetLocation();

		Positions[Index] = Location;

		const FIntPoint Cell(
			FMath::FloorToInt(Location.X / CellSize),
			FMath::FloorToInt(Location.Y / CellSize));
		SpatialBuckets.FindOrAdd(Cell).Add(Index);
	}

	const float StopDistanceSquared = FMath::Square(PlayerStopDistance);
	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const FMassEntityHandle Entity = HordeEntities[Index];
		if (!EntityManager.IsEntityValid(Entity))
		{
			continue;
		}

		FTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity);
		FMassHordeFragment& HordeFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeFragment>(Entity);

		const FVector CurrentLocation = Positions[Index];

		FVector NearestPlayerLocation = PlayerLocations[0];
		float NearestDistanceSquared = FVector::DistSquared2D(CurrentLocation, NearestPlayerLocation);
		for (int32 PlayerIndex = 1; PlayerIndex < PlayerLocations.Num(); ++PlayerIndex)
		{
			const float DistanceSquared =
				FVector::DistSquared2D(CurrentLocation, PlayerLocations[PlayerIndex]);
			if (DistanceSquared < NearestDistanceSquared)
			{
				NearestDistanceSquared = DistanceSquared;
				NearestPlayerLocation = PlayerLocations[PlayerIndex];
			}
		}

		FVector SeekDirection = FVector::ZeroVector;
		if (NearestDistanceSquared > StopDistanceSquared)
		{
			SeekDirection = (NearestPlayerLocation - CurrentLocation).GetSafeNormal2D();
		}

		const FIntPoint CurrentCell(
			FMath::FloorToInt(CurrentLocation.X / CellSize),
			FMath::FloorToInt(CurrentLocation.Y / CellSize));

		FVector Separation = FVector::ZeroVector;
		for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
		{
			for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
			{
				const FIntPoint NeighborCell = CurrentCell + FIntPoint(OffsetX, OffsetY);
				const TArray<int32>* Neighbors = SpatialBuckets.Find(NeighborCell);
				if (Neighbors == nullptr)
				{
					continue;
				}

				for (const int32 OtherIndex : *Neighbors)
				{
					if (OtherIndex == Index)
					{
						continue;
					}

					const FVector Offset = CurrentLocation - Positions[OtherIndex];
					const float DistanceSquared = Offset.SizeSquared2D();
					if (DistanceSquared < SeparationRadiusSquared)
					{
						if (DistanceSquared <= KINDA_SMALL_NUMBER)
						{
							// Deterministic tie-break so perfectly overlapping entities
							// still receive a separation direction.
							const float Side = Index < OtherIndex ? -1.0f : 1.0f;
						Separation += FVector(Side, (Index & 1) == 0 ? 0.5f : -0.5f, 0.0f);
						}
						else
						{
							const float Distance = FMath::Sqrt(DistanceSquared);
						Separation += Offset / Distance * ((SeparationRadius - Distance) / SeparationRadius);
						}
					}
				}
			}
		}

		FVector DesiredVelocity = SeekDirection * EnemyMoveSpeed;
		if (!Separation.IsNearlyZero())
		{
			DesiredVelocity += Separation.GetSafeNormal2D() * EnemyMoveSpeed * 0.9f;
		}
		if (DesiredVelocity.SizeSquared2D() > FMath::Square(EnemyMoveSpeed))
		{
			DesiredVelocity = DesiredVelocity.GetSafeNormal2D() * EnemyMoveSpeed;
		}

		HordeFragment.Velocity = FMath::VInterpTo(
			HordeFragment.Velocity,
			DesiredVelocity,
			DeltaTime,
			7.0f);

		FVector NewLocation = CurrentLocation + HordeFragment.Velocity * DeltaTime;
		NewLocation.Z = CurrentLocation.Z;
		TransformFragment.GetMutableTransform().SetLocation(NewLocation);
	}
}

void UMassHordeSubsystem::PublishVisualSnapshot()
{
	if (VisualReplicator == nullptr)
	{
		return;
	}

	UWorld* World = GetWorld();
	UMassEntitySubsystem* MassEntitySubsystem =
		World != nullptr ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (MassEntitySubsystem == nullptr)
	{
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();
	TArray<FVector> Locations;
	Locations.Reserve(HordeEntities.Num());

	for (const FMassEntityHandle Entity : HordeEntities)
	{
		if (EntityManager.IsEntityValid(Entity))
		{
			Locations.Add(EntityManager
				.GetFragmentDataChecked<FTransformFragment>(Entity)
				.GetTransform().GetLocation());
		}
	}

	VisualReplicator->UpdateEnemyPositions(Locations);
}
