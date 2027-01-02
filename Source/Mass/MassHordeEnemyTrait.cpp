// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeEnemyTrait.h"

#include "MassActorSubsystem.h"
#include "MassEntityTemplateRegistry.h"
#include "MassRepresentationFragments.h"

UMassHordeEnemyTrait::UMassHordeEnemyTrait()
{
	// This horde uses Actor representations, not an unconfigured ISM mesh.
	// The asset instance must be refreshed after this default changes.
	bRequireValidStaticMeshInstanceDesc = false;
	Params.LODRepresentation[EMassLOD::Low] = EMassRepresentationType::None;
}

void UMassHordeEnemyTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	Super::BuildTemplate(BuildContext, World);

	// TransformFragment and AgentRadiusFragment are intentionally supplied by
	// MassDebugVisualizationTrait (or a navigation/capsule trait), not duplicated here.
	BuildContext.AddFragment<FMassActorFragment>();
	BuildContext.AddFragment<FMassHordeBehaviorFragment>();
	BuildContext.AddFragment<FMassHordeVelocityFragment>();
	BuildContext.AddFragment<FMassHordeVisualFacingFragment>();
	BuildContext.AddFragment<FMassHordeAvoidanceFragment>();
}
