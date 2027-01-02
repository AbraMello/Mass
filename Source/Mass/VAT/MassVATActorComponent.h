// Copyright (c) AbraMello. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MassVATActorComponent.generated.h"

class UAnimToTextureDataAsset;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;

/**
 * Runtime Bone VAT playback for the existing Mass Actor representation.
 * Animation names are taken directly from the Anim Sequences configured in the Data Asset.
 */
UCLASS(ClassGroup=(Mass), meta=(BlueprintSpawnableComponent))
class MASS_API UMassVATActorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UMassVATActorComponent();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mass|VAT")
	TObjectPtr<UAnimToTextureDataAsset> VATDataAsset;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mass|VAT")
	TObjectPtr<UStaticMeshComponent> TargetMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT", meta=(ClampMin="0.01"))
	float PlayRate = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT")
	bool bLoop = true;

	/** Index of ML_BoneAnimation_Mod in the parent material's layer stack (normally 0). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT", meta=(ClampMin="0"))
	int32 MaterialLayerIndex = 0;

	/** Name of the animation to play when this component starts. Leave None to use the Data Asset's Animation Index. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT")
	FName StartupAnimation = NAME_None;

	/** Automatically switches between Idle and Walk using the owning actor's movement. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT|Movement")
	bool bAutoSelectMovementAnimations = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT|Movement")
	FName IdleAnimationName = FName(TEXT("Idle"));

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT|Movement")
	FName WalkAnimationName = FName(TEXT("Walk"));

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mass|VAT|Movement", meta=(ClampMin="0.0"))
	float MovementSpeedThreshold = 5.0f;

	UFUNCTION(BlueprintCallable, Category="Mass|VAT")
	bool InitializeVAT();

	/** Rotates only the VAT mesh, preserving its authored relative orientation offset. */
	void SetVisualFacingDirection(const FVector& WorldDirection);
	/** Rotates the VAT mesh to face along a direction while aligning its up axis to the supporting surface. */
	void SetVisualOrientation(const FVector& WorldDirection, const FVector& WorldUp, float DeltaTime);

	/** Plays an animation by the name of its source Anim Sequence (for example Idle, Walk, Attack). */
	UFUNCTION(BlueprintCallable, Category="Mass|VAT", meta=(DisplayName="Play VAT Animation"))
	bool PlayAnimation(FName AnimationName, bool bShouldLoop = true, float InPlayRate = 1.0f);

	/** Plays an animation by its index in the Data Asset's Anim Sequences list. */
	UFUNCTION(BlueprintCallable, Category="Mass|VAT", meta=(DisplayName="Play VAT Animation By Index"))
	bool PlayAnimationByIndex(int32 AnimationIndex, bool bShouldLoop = true, float InPlayRate = 1.0f);

	/** Returns the names of all enabled Anim Sequences in the Data Asset. */
	UFUNCTION(BlueprintPure, Category="Mass|VAT")
	TArray<FName> GetAvailableAnimations() const;

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> VATMaterials;

	int32 AnimationStartFrame = 0;
	int32 AnimationEndFrame = 0;
	int32 CurrentAnimationIndex = INDEX_NONE;
	int32 PreviousLoopingAnimationIndex = INDEX_NONE;
	float PlaybackTime = 0.0f;
	float PreviousLoopingPlayRate = 1.0f;
	bool bAnimationFinished = false;
	bool bIsOneShotPlayback = false;
	FName CurrentAnimationName = NAME_None;
	FVector PreviousOwnerLocation = FVector::ZeroVector;
	bool bHasPreviousOwnerLocation = false;
	FRotator InitialMeshRelativeRotation = FRotator::ZeroRotator;
	bool bHasInitialMeshRelativeRotation = false;

	bool ResolveTargetMesh();
	void ApplyDataAssetToMaterials();
	void SetAnimationFrameRange();
	bool GetAnimationFrameRange(int32 SequenceIndex, int32& OutStartFrame, int32& OutEndFrame) const;
	void UpdateFrame(float DeltaTime);
	void UpdateMovementAnimation(float DeltaTime);
};
