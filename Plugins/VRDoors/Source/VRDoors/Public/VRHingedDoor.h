#pragma once

#include "CoreMinimal.h"
#include "Engine/StaticMeshActor.h"
#include "VRHingedDoor.generated.h"

class UTextRenderComponent;
class USphereComponent;

UCLASS()
class VRDOORS_API AVRHingedDoor : public AStaticMeshActor
{
    GENERATED_BODY()

public:
    AVRHingedDoor();

    virtual void Tick(float DeltaSeconds) override;
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintCallable, Category = "Door|Lock")
    void UnlockDoor();

    UFUNCTION(BlueprintCallable, Category = "Door|Lock")
    void SetStoryLocked(bool bLocked);

    UFUNCTION(BlueprintPure, Category = "Door|Lock")
    bool IsLocked() const { return DoorLocked || bPlayerLocked; }

    UFUNCTION(BlueprintPure, Category = "Door|Level", meta = (WorldContext = "WorldContextObject"))
    static AVRHingedDoor* FindRound1Exit(const UObject* WorldContextObject);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Door|Lock")
    bool DoorLocked = false;

    UPROPERTY(EditAnywhere, Category = "Door|Geometry")
    bool bLowLockDoor = false;

    UPROPERTY(EditAnywhere, Category = "Door|Geometry")
    bool bClockwise = false;

    UPROPERTY(EditAnywhere, Category = "Door|Geometry", meta = (ClampMin = "1", ClampMax = "170"))
    float MaxOpenAngle = 105.f;

    UPROPERTY(EditAnywhere, Category = "Door|Geometry")
    FVector SweepCenter = FVector(-44., 2., 105.);

    UPROPERTY(EditAnywhere, Category = "Door|Geometry")
    FVector SweepHalfSize = FVector(32., 2.4, 84.);

    UPROPERTY(EditAnywhere, Category = "Door|Feel", meta = (ClampMin = "1"))
    float HandFollowRate = 16.f;

    UPROPERTY(EditAnywhere, Category = "Door|Feel", meta = (ClampMin = "1"))
    float MaxTravelSpeed = 170.f;

    UPROPERTY(EditAnywhere, Category = "Door|Feel", meta = (ClampMin = "0.1"))
    float ReleaseDamping = 5.5f;

    UPROPERTY(EditAnywhere, Category = "Door|Level")
    FName DestinationMap;

    UPROPERTY(EditAnywhere, Category = "Door|Level", meta = (ClampMin = "1", ClampMax = "170"))
    float TravelThreshold = 75.f;

    double HandleDistanceSquared(const FVector& Position) const;
    double LockDistanceSquared(const FVector& Position) const;
    bool IsLockButtonHit(const FHitResult& Hit) const;
    bool TouchesLockButton(const FVector& Palm, const FVector& Finger) const;
    void SetLockContact(bool bTouching);
    bool TogglePlayerLock();
    void ShowLockState(const FVector& ViewLocation);

    bool BeginHandGrip(const FVector& HandPosition);
    bool BeginDesktopGrip();
    void FollowHand(const FVector& HandPosition);
    void MoveDesktopGrip(float MouseDelta);
    void ReleaseGrip(bool bCancel);

protected:
    virtual void BeginPlay() override;

private:
    enum class EGrip { None, Hand, Mouse };
    EGrip Grip = EGrip::None;

    UPROPERTY(VisibleAnywhere, Category = "Door|Lock")
    TObjectPtr<UTextRenderComponent> FrontStatus;

    UPROPERTY(VisibleAnywhere, Category = "Door|Lock")
    TObjectPtr<UTextRenderComponent> BackStatus;

    UPROPERTY(VisibleAnywhere, Category = "Door|Lock")
    TObjectPtr<USphereComponent> FrontLockButton;

    UPROPERTY(VisibleAnywhere, Category = "Door|Lock")
    TObjectPtr<USphereComponent> BackLockButton;

    FQuat ClosedRotation = FQuat::Identity;
    bool bPlayerLocked = false;
    bool bLockContact = false;
    bool bTravelStarted = false;
    double HandYawOffset = 0.0;
    double Angle = 0.0;
    double TargetAngle = 0.0;
    double AngularSpeed = 0.0;

    double SwingSign() const { return bClockwise ? 1.0 : -1.0; }
    double HandYaw(const FVector& HandPosition) const;
    void PlaceLockButtons();
    void PlaceStatusLabels();
    void UpdateStatusText();
    void AdvanceHinge(double TimeStep);
    bool TrySetAngle(double NewAngle);
};
