// Copyright (c) AbraMello. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MassVATActorComponent.generated.h"

class UAnimToTextureDataAsset;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;

/** Runtime Bone VAT playback for the existing Actor representation. */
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

	UFUNCTION(BlueprintCallable, Category="Mass|VAT")
	bool InitializeVAT();

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> VATMaterials;

	int32 AnimationStartFrame = 0;
	int32 AnimationEndFrame = 0;
	float PlaybackTime = 0.0f;
	bool bNeedsCPUFrameDrive = false;

	bool ResolveTargetMesh();
	void ApplyDataAssetToMaterials();
	void UpdateFrame(float DeltaTime);
};
