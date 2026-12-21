// Copyright Epic Games, Inc. All Rights Reserved.

#include "HordeMassSpawner.h"

#include "MassEntityConfigAsset.h"
#include "MassGridSpawnLibrary.h"
#include "UObject/ConstructorHelpers.h"

AHordeMassSpawner::AHordeMassSpawner()
{
	PrimaryActorTick.bCanEverTick = false;

	static ConstructorHelpers::FObjectFinder<UMassEntityConfigAsset> DefaultConfig(
		TEXT("/Game/Mass/DA_Horde_Enemy_Base.DA_Horde_Enemy_Base"));

	if (DefaultConfig.Succeeded())
	{
		EntityConfig = DefaultConfig.Object;
	}
}

void AHordeMassSpawner::PostInitializeComponents()
{
	Super::PostInitializeComponents();

	// Mass entities are created by the server only. Standalone also has authority.
	if (!bSpawnOnBeginPlay || !HasAuthority())
	{
		return;
	}

	if (!EntityConfig)
	{
		UE_LOG(LogTemp, Error, TEXT("Horde Mass Spawner '%s': EntityConfig is not assigned."), *GetName());
		return;
	}

	const FVector SpawnCenter = GetActorLocation();
	const int32 Spawned = UMassGridSpawnLibrary::SpawnMassGrid(
		this,
		EntityConfig,
		EnemyCount,
		Columns,
		Spacing,
		SpawnCenter);

	UE_LOG(LogTemp, Display,
		TEXT("HORDE SPAWNER '%s': Requested=%d Spawned=%d Center=%s"),
		*GetName(),
		EnemyCount,
		Spawned,
		*SpawnCenter.ToString());
}
