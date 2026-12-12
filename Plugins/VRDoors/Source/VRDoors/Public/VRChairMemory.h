#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "VRChairMemory.generated.h"

class APointLight;
class AVRHingedDoor;
class AVRSeat;
class UAudioComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USoundBase;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

USTRUCT(BlueprintType)
struct FChairMemoryCue
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Memory") float Start = 0.f;
    UPROPERTY(EditAnywhere, Category="Memory") float End = 0.f;
    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<UTexture2D> Subtitle;
    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<UTexture2D> Artwork;
};

USTRUCT(BlueprintType)
struct FChairMemoryProp
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<UStaticMesh> Mesh;
    UPROPERTY(EditAnywhere, Category="Memory") FVector Offset = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, Category="Memory") float Appears = 4.f;
    UPROPERTY(EditAnywhere, Category="Memory") float Width = 20.f;
};

UCLASS()
class VRDOORS_API AVRChairMemory : public AActor
{
    GENERATED_BODY()

public:
    AVRChairMemory();

    UPROPERTY(EditInstanceOnly, Category="Memory") TObjectPtr<AVRSeat> Seat;
    UPROPERTY(EditInstanceOnly, Category="Memory") TObjectPtr<AVRHingedDoor> ExitDoor;
    UPROPERTY(EditInstanceOnly, Category="Memory") TObjectPtr<APointLight> EchoLight;
    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<USoundBase> Voice;
    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<USoundBase> DropSound;
    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<UMaterialInterface> CardMaterial;
    UPROPERTY(EditAnywhere, Category="Memory") TArray<FChairMemoryCue> Cues;
    UPROPERTY(EditAnywhere, Category="Memory") TObjectPtr<UMaterialInterface> FloatMaterial;
    UPROPERTY(EditAnywhere, Category="Memory") TArray<FChairMemoryProp> FloatingProps;
    UPROPERTY(BlueprintReadOnly, Category="Memory") float PlaybackSeconds = 0.f;
    UPROPERTY(BlueprintReadOnly, Category="Memory") bool bListening = false;
    UPROPERTY(BlueprintReadOnly, Category="Memory") bool bEnding = false;
    UPROPERTY(BlueprintReadOnly, Category="Memory") bool bComplete = false;

    virtual void Tick(float DeltaTime) override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UPROPERTY() TObjectPtr<UAudioComponent> Recording;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> ArtPlane;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> SubtitlePlane;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ArtMID;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SubtitleMID;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> PropMeshes;
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> PropMaterials;
    float OriginalIntensity = 0.f;
    float Duration = 0.f;
    float EndingSeconds = 0.f;
    float EndingLightStart = 0.f;
    FLinearColor OriginalColor;
    bool bStarted = false;
    struct FDrop
    {
        FVector Center;
        FRotator Rotation;
        double GroundZ;
        bool bLanded = false;
    };
    TArray<FDrop> Drops;

    UFUNCTION() void RecordingFinished();
    void StartEnding();
    void UpdateEnding(float DeltaTime);
    void CompleteMemory();
    void Present();
    void PresentFloatingProps(float SceneFade);
    void HidePresentation();
};
