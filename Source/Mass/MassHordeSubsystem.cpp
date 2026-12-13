// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"

void UMassHordeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// The listen-server host is authoritative. Remote clients never create
	// their own copy of the horde population.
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

	TickHordeMovement(*World, DeltaTime);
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
	FragmentTypes.Add(FMassHordeTransformFragment::StaticStruct());
	FragmentTypes.Add(FMassHordeFragment::StaticStruct());

	const FMassArchetypeHandle HordeArchetype =
		EntityManager.CreateArchetype(FragmentTypes, FMassArchetypeCreationParams());

	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	EntityManager.BatchCreateEntities(
		HordeArchetype,
		SharedFragmentValues,
		InitialTestEnemyCount,
		HordeEntities);

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const int32 GridX = Index % TestGridWidth;
		const int32 GridY = Index / TestGridWidth;

		const FVector SpawnLocation(
			(GridX - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			(GridY - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			TestGridHeight);

		FMassHordeTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeTransformFragment>(HordeEntities[Index]);
		TransformFragment.Transform.SetLocation(SpawnLocation);

		FMassHordeFragment& HordeFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeFragment>(HordeEntities[Index]);
		HordeFragment.EnemyId = Index;
		HordeFragment.Health = 100.0f;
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

	// Cache player locations once per frame. Each enemy selects its nearest
	// player, allowing the listen-server host and remote client to be targets.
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
	for (const FMassEntityHandle Entity : HordeEntities)
	{
		if (!EntityManager.IsEntityValid(Entity))
		{
			continue;
		}

		FMassHordeTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeTransformFragment>(Entity);

		FVector CurrentLocation = TransformFragment.Transform.GetLocation();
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

		const FVector ToPlayer = (NearestPlayerLocation - CurrentLocation).GetSafeNormal2D();
		if (ToPlayer.IsNearlyZero() || NearestDistanceSquared <= FMath::Square(PlayerStopDistance))
		{
			continue;
		}

		CurrentLocation += ToPlayer * EnemyMoveSpeed * DeltaTime;
		TransformFragment.Transform.SetLocation(CurrentLocation);
	}
}
