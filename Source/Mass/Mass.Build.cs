// Fill out your copyright notice in the Description page of Project Settings.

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
			"AnimToTexture"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });
	}
}
