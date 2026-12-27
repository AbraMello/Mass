// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Mass : ModuleRules
{
	public Mass(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"NetCore",
			"MassEntity",
			"MassCore",
			"MassCommon",
			"MassSpawner",
			"MassRepresentation",
			"MassLOD",
			"MassActors",
			"NavigationSystem",
			"AnimToTexture"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });
	}
}