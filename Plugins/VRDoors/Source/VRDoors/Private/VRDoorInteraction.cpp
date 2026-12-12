#include "VRDoorInteraction.h"

#include "CollisionQueryParams.h"
#include "EnhancedPlayerInput.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "MotionControllerComponent.h"
#include "VRHingedDoor.h"

namespace
{
constexpr double Reach = 13.0;
constexpr double FingerOffset = 7.0;
constexpr double DesktopReach = 230.0;
constexpr double DesktopLockReach = 17.0;
constexpr double MaxGripSeparation = 62.0;

float ReadGrip(APlayerController& Player, const UInputAction* Action, bool bLeft)
{
    static const FKey LeftAxes[] = {FKey(TEXT("PICO_Left_Grip_Axis")), FKey(TEXT("OculusTouch_Left_Grip_Axis")),
        FKey(TEXT("ValveIndex_Left_Grip_Axis")), FKey(TEXT("Vive_Left_Grip_Click"))};
    static const FKey RightAxes[] = {FKey(TEXT("PICO_Right_Grip_Axis")), FKey(TEXT("OculusTouch_Right_Grip_Axis")),
        FKey(TEXT("ValveIndex_Right_Grip_Axis")), FKey(TEXT("Vive_Right_Grip_Click"))};
    float Value = 0.f;
    if (const UEnhancedPlayerInput* Input = Cast<UEnhancedPlayerInput>(Player.PlayerInput); Input && Action)
    {
        const FInputActionValue ActionValue = Input->GetActionValue(Action);
        Value = ActionValue.GetMagnitude();
    }
    for (const FKey& Key : bLeft ? LeftAxes : RightAxes)
    {
        if (Key.IsValid())
        {
            Value = FMath::Max(Value, Player.IsInputKeyDown(Key) && !Key.IsAxis1D() ? 1.f : Player.GetInputAnalogKeyState(Key));
        }
    }
    return Value;
}
}

TStatId UVRDoorInteraction::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UVRDoorInteraction, STATGROUP_Tickables);
}

void UVRDoorInteraction::RegisterDoor(AVRHingedDoor* Door)
{
    Doors.AddUnique(Door);
    if (Doors.Num() == 1)
    {
        LeftGripAction = LoadObject<UInputAction>(nullptr,
            TEXT("/Game/XRFramework/Input/Actions/IA_DoorGrip_Left.IA_DoorGrip_Left"));
        RightGripAction = LoadObject<UInputAction>(nullptr,
            TEXT("/Game/XRFramework/Input/Actions/IA_DoorGrip_Right.IA_DoorGrip_Right"));
    }
}

void UVRDoorInteraction::RefreshPlayer(APlayerController* Controller)
{
    APawn* NewPawn = Controller ? Controller->GetPawn() : nullptr;
    if (Player.Get() == Controller && Pawn.Get() == NewPawn)
    {
        return;
    }
    for (FHand* Hand : {&LeftHand, &RightHand})
    {
        if (AVRHingedDoor* Door = Hand->HeldDoor.Get())
        {
            Door->ReleaseGrip(true);
        }
        *Hand = FHand{};
    }
    if (AVRHingedDoor* Door = DesktopDoor.Get())
    {
        Door->ReleaseGrip(true);
    }
    DesktopDoor.Reset();
    bMouseDown = false;
    bLockKeyDown = false;
    Pawn = NewPawn;
    Player = Controller;

    if (NewPawn)
    {
        TInlineComponentArray<UMotionControllerComponent*> Controllers(NewPawn);
        for (UMotionControllerComponent* Motion : Controllers)
        {
            const FName Source = Motion->GetTrackingMotionSource();
            if (Source == FName(TEXT("LeftGrip")) || Motion->GetFName() == FName(TEXT("MotionControllerLeftGrip")))
            {
                LeftHand.Controller = Motion;
            }
            if (Source == FName(TEXT("RightGrip")) || Motion->GetFName() == FName(TEXT("MotionControllerRightGrip")))
            {
                RightHand.Controller = Motion;
            }
        }
    }
}

AVRHingedDoor* UVRDoorInteraction::FindHandle(const FVector& Position) const
{
    double BestDistance = FMath::Square(Reach);
    AVRHingedDoor* Closest = nullptr;
    for (const TWeakObjectPtr<AVRHingedDoor>& Entry : Doors)
    {
        if (AVRHingedDoor* Door = Entry.Get())
        {
            const double Distance = Door->HandleDistanceSquared(Position);
            if (Distance <= BestDistance)
            {
                BestDistance = Distance;
                Closest = Door;
            }
        }
    }
    return Closest;
}

void UVRDoorInteraction::UpdateHand(FHand& Hand, bool bLeft, APlayerController& Controller)
{
    UMotionControllerComponent* Motion = Hand.Controller.Get();
    Hand.bTracked = Motion && Motion->IsTracked();
    const float GripValue = ReadGrip(Controller, bLeft ? LeftGripAction.Get() : RightGripAction.Get(), bLeft);
    const bool bPressed = GripValue >= (Hand.bGripDown ? 0.35f : 0.55f);
    const bool bNewPress = bPressed && !Hand.bGripDown;
    Hand.bGripDown = bPressed;
    if (Hand.bTracked)
    {
        Hand.Position = Motion->GetComponentLocation();
        Hand.Finger = Hand.Position + Motion->GetForwardVector() * FingerOffset;
    }

    if (AVRHingedDoor* Door = Hand.HeldDoor.Get())
    {
        const bool bCancel = !Hand.bTracked || Door->IsLocked()
            || Door->HandleDistanceSquared(Hand.Position) > FMath::Square(MaxGripSeparation);
        if (bCancel || !bPressed)
        {
            Door->ReleaseGrip(bCancel);
            Hand.HeldDoor.Reset();
        }
        else
        {
            Door->FollowHand(Hand.Position);
        }
    }
    else if (bNewPress && Hand.bTracked)
    {
        if (AVRHingedDoor* NearbyDoor = FindHandle(Hand.Position); NearbyDoor && NearbyDoor->BeginHandGrip(Hand.Position))
        {
            Hand.HeldDoor = NearbyDoor;
        }
    }
}

void UVRDoorInteraction::UpdateDesktop(APlayerController& Controller, const FVector& ViewLocation, const FRotator& ViewRotation)
{
    const bool bMousePressed = Controller.IsInputKeyDown(EKeys::LeftMouseButton);
    const bool bLockPressed = Controller.IsInputKeyDown(EKeys::E);
    const bool bNewMousePress = bMousePressed && !bMouseDown;
    const bool bNewLockPress = bLockPressed && !bLockKeyDown;
    bMouseDown = bMousePressed;
    bLockKeyDown = bLockPressed;

    if (AVRHingedDoor* Door = DesktopDoor.Get())
    {
        if (bMousePressed && !Door->IsLocked())
        {
            float MouseX = 0.f;
            float MouseY = 0.f;
            Controller.GetInputMouseDelta(MouseX, MouseY);
            Door->MoveDesktopGrip(MouseX);
        }
        else
        {
            Door->ReleaseGrip(Door->IsLocked());
            DesktopDoor.Reset();
        }
        return;
    }
    if (!bNewMousePress && !bNewLockPress)
    {
        return;
    }

    const FVector End = ViewLocation + ViewRotation.Vector() * DesktopReach;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(VRDoorDesktopAim), true, Controller.GetPawn());
    FHitResult Hit;
    if (GetWorld()->LineTraceSingleByChannel(Hit, ViewLocation, End, ECC_Visibility, Query))
    {
        if (AVRHingedDoor* Door = Cast<AVRHingedDoor>(Hit.GetActor()))
        {
            if (Door->IsLockButtonHit(Hit)
                || (bNewLockPress && Door->LockDistanceSquared(Hit.ImpactPoint) < FMath::Square(DesktopLockReach)))
            {
                Door->TogglePlayerLock();
            }
            else if (bNewMousePress && Door->BeginDesktopGrip())
            {
                DesktopDoor = Door;
            }
        }
    }
}

void UVRDoorInteraction::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    Doors.RemoveAllSwap([](const TWeakObjectPtr<AVRHingedDoor>& Door) { return !Door.IsValid(); });
    if (Doors.IsEmpty())
    {
        return;
    }

    APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    RefreshPlayer(Controller);
    if (!Controller || !Controller->IsLocalController() || !Controller->PlayerInput)
    {
        return;
    }

    FVector ViewLocation;
    FRotator ViewRotation;
    Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);
    UpdateHand(LeftHand, true, *Controller);
    UpdateHand(RightHand, false, *Controller);
    UpdateDesktop(*Controller, ViewLocation, ViewRotation);

    for (const TWeakObjectPtr<AVRHingedDoor>& Entry : Doors)
    {
        if (AVRHingedDoor* Door = Entry.Get())
        {
            const auto TouchesLock = [Door](const FHand& Hand)
            {
                return Hand.bTracked && !Hand.bGripDown
                    && Door->TouchesLockButton(Hand.Position, Hand.Finger);
            };
            Door->SetLockContact(TouchesLock(LeftHand) || TouchesLock(RightHand));
            Door->ShowLockState(ViewLocation);
        }
    }
}
