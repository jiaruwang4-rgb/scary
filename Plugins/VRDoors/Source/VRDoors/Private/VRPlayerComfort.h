#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "VRPlayerComfort.generated.h"

class APlayerController;
class APawn;
class AVRSeat;
class UCameraComponent;
class UInputAction;
class UPrimitiveComponent;
class USceneComponent;

UCLASS()
class UVRPlayerComfort : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual TStatId GetStatId() const override;
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Tick(float DeltaTime) override;
    virtual void Deinitialize() override;

    void RegisterSeat(AVRSeat& Seat);
    bool ToggleSeat(AVRSeat& Seat, APawn* Pawn);
    bool IsOccupying(const AVRSeat& Seat) const;

private:
    void RefreshPawn(APawn* NewPawn);
    void UpdateTracking();
    void SetViewOffset(double Offset);
    void ApplyViewOffset(double MotionOffset, ETeleportType Teleport);
    void UpdateWalkView(float DeltaTime);
    void ResetHeadCollision();
    void SnapToFloor();
    void RecenterHeight();
    void OnPawnMoved(USceneComponent* Component, EUpdateTransformFlags Flags, ETeleportType Teleport);
    void OnCameraMoved(USceneComponent* Component, EUpdateTransformFlags Flags, ETeleportType Teleport);
    bool FindFloor(const FVector& Point, const AActor* IgnoredActor, FVector& Floor) const;
    AVRSeat* FindFocusedSeat() const;
    bool TryStand();
    void ReleaseSeat();

    UPROPERTY()
    TObjectPtr<UInputAction> SeatAction;
    UPROPERTY()
    TObjectPtr<UInputAction> HeightAction;

    TArray<TWeakObjectPtr<AVRSeat>> Seats;
    TWeakObjectPtr<AVRSeat> FocusedSeat;
    TWeakObjectPtr<AVRSeat> OccupiedSeat;
    TWeakObjectPtr<APawn> Pawn;
    TWeakObjectPtr<UCameraComponent> Camera;
    TWeakObjectPtr<USceneComponent> PawnRoot;
    TWeakObjectPtr<USceneComponent> TrackingOrigin;
    TWeakObjectPtr<UPrimitiveComponent> SeatPhysics;
    FDelegateHandle CameraTransformHandle;
    FDelegateHandle PawnTransformHandle;
    FVector PreviousStandingLocation = FVector::ZeroVector;
    FVector SeatedLocation = FVector::ZeroVector;
    FVector PreviousWalkLocation = FVector::ZeroVector;
    double StandingOffset = 0.;
    double BaseViewOffset = 0.;
    double StairOffset = 0.;
    double WalkDistance = 0.;
    double WalkCycle = 0.;
    double WalkWeight = 0.;
    double WalkBob = 0.;
    bool bHeadsetActive = false;
    bool bHasTrackingPose = false;
    bool bGrounded = false;
    bool bViewInitialized = false;
    bool bViewRelocated = true;
    bool bSeated = false;
    bool bSeatPressed = false;
    bool bHeightPressed = false;
};
