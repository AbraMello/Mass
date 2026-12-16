// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassHordeActorSyncProcessor.generated.h"

/** Copies the Mass transform to the spawned Actor representation every frame. */
UCLASS()
class MASS_API UMassHordeActorSyncProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassHordeActorSyncProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};
