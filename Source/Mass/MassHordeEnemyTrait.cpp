// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeEnemyTrait.h"

#include "MassActorSubsystem.h"
#include "MassEntityTemplateRegistry.h"
#include "MassRepresentationFragments.h"

UMassHordeEnemyTrait::UMassHordeEnemyTrait()
{
	// The horde uses spawned Actor representations for its visual LODs.
	// Do not request a StaticMeshInstance at Low LOD without a configured mesh.
	Params.LODRepresentation[EMassLOD::Low] = EMassRepresentationType::None;
}

void UMassHordeEnemyTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// Preserve Epic's movable representation, LOD and actor-template setup.
	Super::BuildTemplate(BuildContext, World);

	// MassDebugVisualizationTrait already supplies FTransformFragment.
	// Only add the Actor link used by the horde actor synchronization processor.
	BuildContext.AddFragment<FMassActorFragment>();
}
