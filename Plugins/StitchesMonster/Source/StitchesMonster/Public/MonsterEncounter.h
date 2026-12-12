#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MonsterEncounter.generated.h"

class UAudioComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USoundBase;
class USoundWaveProcedural;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture;
struct FCollisionQueryParams;

UENUM(BlueprintType)
enum class EStitchesEncounter : uint8
{
    Inactive, AwaitDiscovery, Watched, Grace, Choosing, Cooldown, Closing, Caught, Memory, Ending, Finished
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FStitchesEncounterEvent);

UCLASS(Blueprintable)
class STITCHESMONSTER_API AMonsterEncounter : public AActor
{
    GENERATED_BODY()

public:
    AMonsterEncounter();

    // World-space floor points. The first is the short passage spawn.
    UFUNCTION(BlueprintCallable) void Initialize(const TArray<FVector>& FloorPoints, const FVector& EndingFloorPoint);
    UFUNCTION(BlueprintCallable) void BeginEncounter(bool bTutorial, bool bTutorialAlreadyComplete = false);
    UFUNCTION(BlueprintCallable) void SetEncounterPaused(bool bPaused);
    UFUNCTION(BlueprintCallable) void PauseForMemory();
    UFUNCTION(BlueprintCallable) void BeginEnding();
    UFUNCTION(BlueprintCallable) void ResetEncounter();
    virtual void Tick(float DeltaSeconds) override;

    UPROPERTY(BlueprintAssignable) FStitchesEncounterEvent OnDiscovered;
    UPROPERTY(BlueprintAssignable) FStitchesEncounterEvent OnTutorialComplete;
    UPROPERTY(BlueprintAssignable) FStitchesEncounterEvent OnCaught;
    UPROPERTY(BlueprintAssignable) FStitchesEncounterEvent OnMemorySafe;
    UPROPERTY(BlueprintAssignable) FStitchesEncounterEvent OnFadeComplete;

    UPROPERTY(BlueprintReadOnly) EStitchesEncounter State = EStitchesEncounter::Inactive;
    UPROPERTY(BlueprintReadOnly) bool bSeen = false;
    UPROPERTY(BlueprintReadOnly) float FadeProgress = 0;
    UPROPERTY(BlueprintReadOnly) int32 StepCount = 0;
    UPROPERTY(EditAnywhere, Category="Encounter|Sight") float LookHalfAngle = 42;
    UPROPERTY(EditAnywhere, Category="Encounter|Sight") float EdgeTolerance = 4;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float GraceSeconds = 0.8f;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") FVector2D CooldownRange = FVector2D(1.6, 2.8);
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float MaxStep = 320;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float StepBias = 1.5f;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement", meta=(ClampMin="1")) float RouteSpeed = 180;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float BacktrackWeight = 0.15f;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float ClearRadius = 26;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float LandingBuffer = 105;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float CatchDistance = 49;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float CloseSpeed = 45;
    UPROPERTY(EditAnywhere, Category="Encounter|Movement") float RetrySafetySeconds = 2;
    UPROPERTY(EditAnywhere, Category="Encounter|Ending") float EndingDistance = 190;
    UPROPERTY(EditAnywhere, Category="Encounter|Ending") float EndingHalfAngle = 24;
    UPROPERTY(EditAnywhere, Category="Encounter|Ending") float FadeSeconds = 3;
    UPROPERTY(EditAnywhere, Category="Encounter|Audio") TObjectPtr<USoundBase> StepSound;
    // The movement and gaze volumes stay in centimeters when the presentation mesh changes.
    UPROPERTY(EditDefaultsOnly, Category="Encounter|Appearance") TObjectPtr<UStaticMesh> AppearanceMesh;
    UPROPERTY(EditDefaultsOnly, Category="Encounter|Appearance") float MeshFacingYaw = 0.f;
    UPROPERTY(EditDefaultsOnly, Category="Encounter|Appearance") TObjectPtr<UTexture> EndingTexture;
    UPROPERTY(EditDefaultsOnly, Category="Encounter|Appearance") TObjectPtr<UMaterialInterface> EndingMaterial;
    UPROPERTY(EditDefaultsOnly, Category="Encounter|Appearance") FName EndingOpacityParameter = TEXT("Opacity");

protected:
    static void GetTrackedView(const APlayerController& Controller, FVector& Eye, FRotator& Rotation);

private:
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Body;
    UPROPERTY() TObjectPtr<UStaticMesh> DefaultBodyMesh;
    UPROPERTY() TObjectPtr<UAudioComponent> Audio;
    UPROPERTY() TObjectPtr<UMaterialInterface> FadeParent;
    UPROPERTY() TObjectPtr<UTexture> BodyTexture;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> FadeMaterial;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> BeforeFadeMaterials;
    UPROPERTY() TObjectPtr<USoundWaveProcedural> EndingWave;
    TArray<int16> EndingLoop;

    struct FView
    {
        FVector Eye, Forward, Right, Foot;
        float ScreenHalfAngle = 53;
        FMatrix Projection[2];
        FVector ProjectionOrigin[2];
        int32 ProjectionCount = 0;
    };
    TArray<FVector> Points;
    TArray<TArray<int32>> Edges;
    FVector EndingPoint = FVector::ZeroVector;
    int32 Node = INDEX_NONE;
    int32 PreviousNode = INDEX_NONE;
    bool bInTutorial = false, bLessonComplete = false, bDiscovered = false;
    bool bEncounterPaused = false, bUsingEndingMaterial = false;
    float UnseenSeconds = 0, Cooldown = 0, Safety = 0, SoundLeft = 0;
    double NextGraphReview = 0;
    FVector ClosingStart = FVector::ZeroVector, ClosingTarget = FVector::ZeroVector;

    bool GetView(FView& View) const;
    void Advance(const FView& View, float Delta);
    bool VisibleAt(const FVector& Floor, const FView& View, float Angle, bool bScreenCheck = false) const;
    FCollisionQueryParams QueryParams() const;
    bool Grounded(const FVector& Floor) const;
    bool CanStandAt(const FVector& Floor) const;
    bool CanReachEnding(const FVector& From) const;
    bool Traversable(const FVector& From, const FVector& To) const;
    bool UnseenRoute(const FVector& From, const FVector& To, const FView& View) const;
    void BuildEdges();
    void TryStep(const FView& View);
    void AdvanceClosing(const FView& View, float Delta);
    void StartCooldown(float TravelDistance);
    void PlayCue(float Intensity);
    void UpdateEndingSound();
    void UpdateEnding(const FView& View, float Delta);
};
