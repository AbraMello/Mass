// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeEnemyTrait.h"

#include "MassActorSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplateRegistry.h"

void UMassHordeEnemyTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// Preserve Epic's movable representation, LOD and actor-template setup.
	Super::BuildTemplate(BuildContext, World);

	// Supply the core transform and actor-link fragments required by the horde.
	// AddFragment reuses an existing fragment if another built-in trait supplied it.
	BuildContext.AddFragment<FTransformFragment>();
	BuildContext.AddFragment<FMassActorFragment>();
}
