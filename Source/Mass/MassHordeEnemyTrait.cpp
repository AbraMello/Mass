// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeEnemyTrait.h"

#include "MassActorSubsystem.h"
#include "MassEntityTemplateRegistry.h"

void UMassHordeEnemyTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// Preserve Epic's movable representation, LOD and actor-template setup.
	Super::BuildTemplate(BuildContext, World);

	// Ensure the actor bridge fragment exists for the sync processor.
	BuildContext.AddFragment<FMassActorFragment>();
}
