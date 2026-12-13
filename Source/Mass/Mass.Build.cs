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

			// Mass Entity core (UE 5.8+ module split).
			"MassCore",
			"MassEntity",

			// Mass Gameplay systems used by the shared-world crowd.
			"MassCommon",
			"MassLOD",
			"MassSpawner",
			"MassRepresentation",
			"MassReplication"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });
	}
}
