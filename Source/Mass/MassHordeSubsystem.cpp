// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeSubsystem.h"

#include "Engine/World.h"
#include "MassCommonFragments.h"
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

void UMassHordeSubsystem::SpawnInitialTestPopulation(UWorld& World)
{
	UMassEntitySubsystem* MassEntitySubsystem = World.GetSubsystem<UMassEntitySubsystem>();
	if (MassEntitySubsystem == nullptr)
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: UMassEntitySubsystem is unavailable."));
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();

	// One archetype is shared by the entire test population. Entities remain
	// Mass data; no per-enemy Actors are spawned.
	TArray<const UScriptStruct*> FragmentTypes;
	FragmentTypes.Add(FMassTransformFragment::StaticStruct());
	FragmentTypes.Add(FMassHordeFragment::StaticStruct());

	const FMassArchetypeHandle HordeArchetype =
		EntityManager.CreateArchetype(FragmentTypes, FMassArchetypeCreationParams());

	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	TArray<FMassEntityHandle> SpawnedEntities;
	EntityManager.BatchCreateEntities(
		HordeArchetype,
		SharedFragmentValues,
		InitialTestEnemyCount,
		SpawnedEntities);

	for (int32 Index = 0; Index < SpawnedEntities.Num(); ++Index)
	{
		const int32 GridX = Index % TestGridWidth;
		const int32 GridY = Index / TestGridWidth;

		const FVector SpawnLocation(
			(GridX - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			(GridY - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			TestGridHeight);

		FMassTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FMassTransformFragment>(SpawnedEntities[Index]);
		TransformFragment.GetMutableTransform().SetLocation(SpawnLocation);

		FMassHordeFragment& HordeFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeFragment>(SpawnedEntities[Index]);
		HordeFragment.EnemyId = Index;
		HordeFragment.Health = 100.0f;
	}

	UE_LOG(
		LogTemp,
		Display,
		TEXT("MASS HORDE: Server created %d Mass enemies. NetMode=%d"),
		SpawnedEntities.Num(),
		static_cast<int32>(World.GetNetMode()));
}
