#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "VRDoorInteraction.generated.h"

class APlayerController;
class APawn;
class AVRHingedDoor;
class UInputAction;
class UMotionControllerComponent;

UCLASS()
class UVRDoorInteraction : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual TStatId GetStatId() const override;
    virtual void Tick(float DeltaTime) override;
    void RegisterDoor(AVRHingedDoor* Door);

private:
    struct FHand
    {
        TWeakObjectPtr<UMotionControllerComponent> Controller;
        TWeakObjectPtr<AVRHingedDoor> HeldDoor;
        FVector Position = FVector::ZeroVector;
        FVector Finger = FVector::ZeroVector;
        bool bGripDown = false;
        bool bTracked = false;
    };

    UPROPERTY()
    TObjectPtr<UInputAction> LeftGripAction;

    UPROPERTY()
    TObjectPtr<UInputAction> RightGripAction;

    TArray<TWeakObjectPtr<AVRHingedDoor>> Doors;
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<APawn> Pawn;
    TWeakObjectPtr<AVRHingedDoor> DesktopDoor;
    FHand LeftHand;
    FHand RightHand;
    bool bMouseDown = false;
    bool bLockKeyDown = false;

    void RefreshPlayer(APlayerController* Controller);
    void UpdateHand(FHand& Hand, bool bLeft, APlayerController& Controller);
    void UpdateDesktop(APlayerController& Controller, const FVector& ViewLocation, const FRotator& ViewRotation);
    AVRHingedDoor* FindHandle(const FVector& Position) const;
};
