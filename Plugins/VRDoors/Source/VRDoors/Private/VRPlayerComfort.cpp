#include "VRPlayerComfort.h"

#include "Camera/CameraComponent.h"
#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "EnhancedPlayerInput.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "IXRTrackingSystem.h"
#include "MotionControllerComponent.h"
#include "UObject/UnrealType.h"
#include "VRSeat.h"

namespace
{
constexpr double StandingEyeHeight = 120.;
constexpr float ChildWorldToMeters = 80.f;
constexpr double SeatReach = 135.;
constexpr double HeadRadius = 13.;
constexpr double StairResponseSeconds = .11;
constexpr double StepLength = 68.;

bool ReadBool(const UObject& Object, FName Name)
{
    const FBoolProperty* Property = FindFProperty<FBoolProperty>(Object.GetClass(), Name);
    return Property && Property->GetPropertyValue_InContainer(&Object);
}

bool Pressed(const APlayerController& Controller, const UInputAction* Action, const FKey& Keyboard,
    const FKey& Pico, const FKey& Oculus)
{
    const UEnhancedPlayerInput* Input = Cast<UEnhancedPlayerInput>(Controller.PlayerInput);
    return (Input && Action && Input->GetActionValue(Action).Get<bool>())
        || Controller.IsInputKeyDown(Keyboard) || (Pico.IsValid() && Controller.IsInputKeyDown(Pico))
        || Controller.IsInputKeyDown(Oculus);
}

bool Walking(const APawn& Pawn)
{
    static const FName Axes[] = { TEXT("WalkForward"), TEXT("WalkSide") };
    for (const FName Name : Axes)
    {
        // The XR Blueprint stores thumbstick direction as -1, 0, or 1.
        if (const FIntProperty* Axis = FindFProperty<FIntProperty>(Pawn.GetClass(), Name))
        {
            if (Axis->GetPropertyValue_InContainer(&Pawn) != 0)
            {
                return true;
            }
        }
    }
    return false;
}

bool IsChairHeld(AActor& Chair)
{
    TInlineComponentArray<UActorComponent*> Components(&Chair);
    for (const UActorComponent* Component : Components)
    {
        if (const FBoolProperty* Held = FindFProperty<FBoolProperty>(Component->GetClass(), TEXT("bIsHeld")))
        {
            if (Held->GetPropertyValue_InContainer(Component))
            {
                return true;
            }
        }
    }
    return false;
}

USceneComponent* FindHeightOrigin(APawn& Pawn, UCameraComponent& Camera)
{
    USceneComponent* Origin = Camera.GetAttachParent();
    static const FName ViewHeightName(TEXT("VRViewHeight"));
    if (!Origin || (Origin->GetFName() != FName(TEXT("VROrigin")) && Origin->GetFName() != ViewHeightName))
    {
        return nullptr;
    }
    if (Origin != Pawn.GetRootComponent())
    {
        return Origin;
    }

    // This XR pawn uses its VROrigin as the actor root. Keep that root at floor height and
    // move the camera and tracked hands together under a separate height adjustment.
    USceneComponent* Height = NewObject<USceneComponent>(&Pawn, ViewHeightName);
    Height->SetupAttachment(Origin);
    Pawn.AddInstanceComponent(Height);
    Height->RegisterComponent();
    Camera.AttachToComponent(Height, FAttachmentTransformRules::KeepRelativeTransform);
    TInlineComponentArray<UMotionControllerComponent*> Controllers(&Pawn);
    for (UMotionControllerComponent* Controller : Controllers)
    {
        if (Controller->GetAttachParent() == Origin)
        {
            Controller->AttachToComponent(Height, FAttachmentTransformRules::KeepRelativeTransform);
        }
    }
    return Height;
}
}

TStatId UVRPlayerComfort::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UVRPlayerComfort, STATGROUP_Tickables);
}

bool UVRPlayerComfort::DoesSupportWorldType(EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UVRPlayerComfort::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    // OpenXR uses this scale for the headset, hand controllers, and stereo separation together.
    World.GetWorldSettings()->WorldToMeters = ChildWorldToMeters;
    SeatAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/XRFramework/Locomotion/IA_SeatToggle.IA_SeatToggle"));
    HeightAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/XRFramework/Locomotion/IA_RecenterHeight.IA_RecenterHeight"));
}

void UVRPlayerComfort::Deinitialize()
{
    RefreshPawn(nullptr);
    Super::Deinitialize();
}

void UVRPlayerComfort::RegisterSeat(AVRSeat& Seat)
{
    Seats.AddUnique(&Seat);
}

bool UVRPlayerComfort::IsOccupying(const AVRSeat& Seat) const
{
    return OccupiedSeat.Get() == &Seat;
}

void UVRPlayerComfort::RefreshPawn(APawn* NewPawn)
{
    if (Pawn.Get() == NewPawn && !(bSeated && !NewPawn))
    {
        return;
    }
    ReleaseSeat();
    if (Camera.IsValid())
    {
        Camera->TransformUpdated.Remove(CameraTransformHandle);
    }
    if (PawnRoot.IsValid())
    {
        PawnRoot->TransformUpdated.Remove(PawnTransformHandle);
    }
    Pawn = NewPawn;
    Camera.Reset();
    PawnRoot.Reset();
    TrackingOrigin.Reset();
    StandingOffset = 0.;
    bViewInitialized = false;
    bViewRelocated = true;
    bHeadsetActive = bHasTrackingPose = bGrounded = bSeatPressed = bHeightPressed = false;
    if (!NewPawn)
    {
        return;
    }
    UCameraComponent* NewCamera = NewPawn->FindComponentByClass<UCameraComponent>();
    USceneComponent* Origin = NewCamera ? FindHeightOrigin(*NewPawn, *NewCamera) : nullptr;
    if (!Origin)
    {
        return;
    }
    Camera = NewCamera;
    TrackingOrigin = Origin;
    PawnRoot = NewPawn->GetRootComponent();
    PreviousWalkLocation = NewPawn->GetActorLocation();
    PawnTransformHandle = PawnRoot->TransformUpdated.AddUObject(this, &UVRPlayerComfort::OnPawnMoved);
    CameraTransformHandle = NewCamera->TransformUpdated.AddUObject(this, &UVRPlayerComfort::OnCameraMoved);
    UpdateTracking();
    SnapToFloor();
}

void UVRPlayerComfort::OnPawnMoved(USceneComponent* Component, EUpdateTransformFlags, ETeleportType Teleport)
{
    if (!Pawn.IsValid() || !TrackingOrigin.IsValid())
    {
        return;
    }
    const FVector Feet = Component->GetComponentLocation();
    const FVector Delta = Feet - PreviousWalkLocation;
    PreviousWalkLocation = Feet;
    const double Distance = Delta.Size2D();
    if (Teleport != ETeleportType::None || Distance > 35. || FMath::Abs(Delta.Z) > 40.)
    {
        bViewRelocated = true;
        ApplyViewOffset(0., ETeleportType::None);
        return;
    }
    if (bViewRelocated || bSeated || Distance <= .01 || !ReadBool(*Pawn.Get(), TEXT("SmoothWalking")) || !Walking(*Pawn.Get()))
    {
        return;
    }

    WalkDistance += Distance;
    if (!FMath::IsNearlyZero(Delta.Z))
    {
        // Compensate as the Blueprint moves the feet, including moves later than the subsystem tick.
        StairOffset = FMath::Clamp(StairOffset - Delta.Z, -38., 38.);
        ApplyViewOffset(StairOffset + WalkBob, ETeleportType::None);
    }
}

void UVRPlayerComfort::OnCameraMoved(USceneComponent*, EUpdateTransformFlags, ETeleportType Teleport)
{
    if (Teleport != ETeleportType::None)
    {
        bViewRelocated = true;
        ResetHeadCollision();
    }
}

void UVRPlayerComfort::ResetHeadCollision()
{
    if (Pawn.IsValid() && Camera.IsValid())
    {
        // Reset the Blueprint's swept-head baseline after an intentional relocation or calibration.
        if (const FStructProperty* ClearHead = FindFProperty<FStructProperty>(Pawn->GetClass(), TEXT("LastClearHead"));
            ClearHead && ClearHead->Struct == TBaseStructure<FVector>::Get())
        {
            *ClearHead->ContainerPtrToValuePtr<FVector>(Pawn.Get()) = Camera->GetComponentLocation();
        }
    }
}

void UVRPlayerComfort::SetViewOffset(double Offset)
{
    BaseViewOffset = Offset;
    ApplyViewOffset(0., ETeleportType::TeleportPhysics);
    ResetHeadCollision();
}

void UVRPlayerComfort::ApplyViewOffset(double MotionOffset, ETeleportType Teleport)
{
    FVector Position = TrackingOrigin->GetRelativeLocation();
    Position.Z = BaseViewOffset + MotionOffset;
    TrackingOrigin->SetRelativeLocation(Position, false, nullptr, Teleport);
}

void UVRPlayerComfort::UpdateWalkView(float DeltaTime)
{
    const double Distance = WalkDistance;
    WalkDistance = 0.;
    const bool bSmoothMode = !bSeated && ReadBool(*Pawn.Get(), TEXT("SmoothWalking"));
    if (bViewRelocated || !bSmoothMode)
    {
        StairOffset = WalkCycle = WalkWeight = WalkBob = 0.;
        bViewRelocated = false;
        ApplyViewOffset(0., ETeleportType::None);
        return;
    }

    // Feet stay on collision. The headset and hands follow a damped vertical path over risers.
    const bool bAdvancing = Distance > .01;
    if (bAdvancing)
    {
        WalkCycle = FMath::Fmod(WalkCycle + Distance * UE_TWO_PI / StepLength, UE_TWO_PI);
    }
    const double Blend = 1. - FMath::Exp(-DeltaTime / StairResponseSeconds);
    StairOffset = FMath::Lerp(StairOffset, 0., Blend);
    WalkWeight = FMath::Lerp(WalkWeight, bAdvancing ? 1. : 0., Blend);
    WalkBob = (bHeadsetActive ? .65 : 1.) * WalkWeight * FMath::Sin(WalkCycle);
    ApplyViewOffset(StairOffset + WalkBob, ETeleportType::None);
}

void UVRPlayerComfort::UpdateTracking()
{
    IXRTrackingSystem* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    const bool bUsingHeadset = XR && XR->IsHeadTrackingAllowedForWorld(*GetWorld());
    if (bUsingHeadset != bHeadsetActive || !bViewInitialized)
    {
        bViewInitialized = true;
        bHeadsetActive = bUsingHeadset;
        bHasTrackingPose = false;
        StandingOffset = bUsingHeadset ? 0. : StandingEyeHeight;
        if (!bSeated)
        {
            SetViewOffset(StandingOffset);
        }
    }
    if (bUsingHeadset && !bHasTrackingPose)
    {
        FQuat Rotation;
        FVector Head;
        if (XR->HasValidTrackingPosition() && XR->GetCurrentPose(IXRTrackingSystem::HMDDeviceId, Rotation, Head)
            && FMath::IsNearlyEqual(XR->GetWorldToMetersScale(), ChildWorldToMeters, .1f))
        {
            StandingOffset = StandingEyeHeight - Head.Z;
            bHasTrackingPose = true;
            if (!bSeated)
            {
                SetViewOffset(StandingOffset);
            }
        }
    }
}

bool UVRPlayerComfort::FindFloor(const FVector& Point, const AActor* IgnoredActor, FVector& Floor) const
{
    FCollisionQueryParams Query(SCENE_QUERY_STAT(VRPlayerGround), false, Pawn.Get());
    if (IgnoredActor)
    {
        Query.AddIgnoredActor(IgnoredActor);
    }
    FHitResult Hit;
    if (!GetWorld()->LineTraceSingleByChannel(Hit, Point + FVector(0., 0., 12.), Point - FVector(0., 0., 240.),
        ECC_Visibility, Query) || Hit.ImpactNormal.Z < .55)
    {
        return false;
    }
    Floor = Hit.ImpactPoint;
    return true;
}

void UVRPlayerComfort::SnapToFloor()
{
    FVector Foot;
    if (FindFloor(Pawn->GetActorLocation(), nullptr, Foot))
    {
        Pawn->SetActorLocation(Foot, false, nullptr, ETeleportType::TeleportPhysics);
        ResetHeadCollision();
        bGrounded = true;
    }
}

void UVRPlayerComfort::RecenterHeight()
{
    const double RawEyeOffset = Camera->GetComponentLocation().Z - TrackingOrigin->GetComponentLocation().Z;
    if (AVRSeat* Seat = OccupiedSeat.Get())
    {
        SetViewOffset(Seat->GetActorLocation().Z + Seat->SeatedEyeAboveSeat - Pawn->GetActorLocation().Z - RawEyeOffset);
    }
    else
    {
        StandingOffset = StandingEyeHeight - RawEyeOffset;
        SetViewOffset(StandingOffset);
    }
}

AVRSeat* UVRPlayerComfort::FindFocusedSeat() const
{
    const FVector Eye = Camera->GetComponentLocation();
    const FVector Forward = Camera->GetForwardVector();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(VRSeatAim), true, Pawn.Get());
    double BestDistance = FMath::Square(SeatReach);
    AVRSeat* Best = nullptr;
    for (const TWeakObjectPtr<AVRSeat>& Entry : Seats)
    {
        AVRSeat* Seat = Entry.Get();
        if (!Seat || !IsValid(Seat->Chair))
        {
            continue;
        }
        const FVector Target = Seat->GetActorLocation() + FVector(0., 0., 25.);
        const double Distance = FVector::DistSquared2D(Eye, Target);
        if (Distance > BestDistance || FVector::DotProduct(Forward, (Target - Eye).GetSafeNormal()) < .60)
        {
            continue;
        }
        FHitResult Hit;
        if (!GetWorld()->LineTraceSingleByChannel(Hit, Eye, Target, ECC_Visibility, Query) || Hit.GetActor() == Seat->Chair)
        {
            Best = Seat;
            BestDistance = Distance;
        }
    }
    return Best;
}

bool UVRPlayerComfort::ToggleSeat(AVRSeat& Seat, APawn* TargetPawn)
{
    if (!TargetPawn || Pawn.Get() != TargetPawn || !Camera.IsValid() || !bGrounded)
    {
        return false;
    }
    if (bSeated)
    {
        return IsOccupying(Seat) && TryStand();
    }
    if (FindFocusedSeat() != &Seat || IsChairHeld(*Seat.Chair))
    {
        return false;
    }

    const FVector Surface = Seat.GetActorLocation();
    const FVector Eye = Camera->GetComponentLocation();
    const FVector SeatedEye = Surface + FVector(0., 0., Seat.SeatedEyeAboveSeat);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(VRSeatClearance), true, Pawn.Get());
    if (GetWorld()->OverlapBlockingTestByChannel(SeatedEye, FQuat::Identity, ECC_Visibility,
        FCollisionShape::MakeSphere(HeadRadius), Query))
    {
        return false;
    }
    FVector Floor;
    if (!FindFloor(Surface, Seat.Chair, Floor) || Surface.Z - Floor.Z > 75.)
    {
        return false;
    }
    PreviousStandingLocation = Pawn->GetActorLocation();
    const FVector HorizontalHead = FVector(Eye.X, Eye.Y, 0.) - FVector(PreviousStandingLocation.X, PreviousStandingLocation.Y, 0.);
    const double RawEyeOffset = Eye.Z - TrackingOrigin->GetComponentLocation().Z;
    SeatedLocation = Floor - HorizontalHead;
    OccupiedSeat = &Seat;
    bSeated = true;
    UPrimitiveComponent* Body = Seat.Chair->FindComponentByClass<UPrimitiveComponent>();
    if (Body && Body->IsSimulatingPhysics())
    {
        SeatPhysics = Body;
        Body->SetSimulatePhysics(false);
    }
    Pawn->SetActorLocation(SeatedLocation, false, nullptr, ETeleportType::TeleportPhysics);
    SetViewOffset(SeatedEye.Z - Floor.Z - RawEyeOffset);
    return true;
}

bool UVRPlayerComfort::TryStand()
{
    AVRSeat* Seat = OccupiedSeat.Get();
    if (!Seat)
    {
        ReleaseSeat();
        SetViewOffset(StandingOffset);
        return true;
    }
    const FVector Forward = Seat->GetActorForwardVector().GetSafeNormal2D();
    const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
    const FVector Center = Seat->GetActorLocation();
    const FVector Near = Center + Forward * Seat->StandDistance;
    const FVector Targets[] = { Near, Near + Right * 55., Near - Right * 55., PreviousStandingLocation };
    FCollisionQueryParams Query(SCENE_QUERY_STAT(VRStandClearance), false, Pawn.Get());
    for (const FVector& Target : Targets)
    {
        FVector Floor;
        if (!FindFloor(Target, nullptr, Floor) || FMath::Abs(Floor.Z - SeatedLocation.Z) > 35.)
        {
            continue;
        }
        constexpr double BodyHalfHeight = (StandingEyeHeight + HeadRadius) * .5;
        if (GetWorld()->OverlapBlockingTestByChannel(Floor + FVector(0., 0., BodyHalfHeight + 2.), FQuat::Identity,
            ECC_Visibility, FCollisionShape::MakeCapsule(18., BodyHalfHeight), Query))
        {
            continue;
        }
        const FVector Head = Camera->GetComponentLocation();
        const FVector OldRoot = Pawn->GetActorLocation();
        const FVector Offset(Head.X - OldRoot.X, Head.Y - OldRoot.Y, 0.);
        ReleaseSeat();
        Pawn->SetActorLocation(Floor - Offset, false, nullptr, ETeleportType::TeleportPhysics);
        SetViewOffset(StandingOffset);
        return true;
    }
    return false;
}

void UVRPlayerComfort::ReleaseSeat()
{
    bSeated = false;
    OccupiedSeat.Reset();
    if (SeatPhysics.IsValid())
    {
        SeatPhysics->SetSimulatePhysics(true);
    }
    SeatPhysics.Reset();
}

void UVRPlayerComfort::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    RefreshPawn(Controller && Controller->IsLocalController() ? Controller->GetPawn() : nullptr);
    if (!Camera.IsValid() || !Controller || !Controller->PlayerInput)
    {
        return;
    }
    UpdateTracking();
    if (!bGrounded)
    {
        SnapToFloor();
    }

    static const FKey PicoX(TEXT("PICO_Left_X_Click"));
    static const FKey PicoY(TEXT("PICO_Left_Y_Click"));
    const bool bSeatDown = Pressed(*Controller, SeatAction, EKeys::E, PicoX, EKeys::OculusTouch_Left_X_Click);
    const bool bHeightDown = Pressed(*Controller, HeightAction, EKeys::H, PicoY, EKeys::OculusTouch_Left_Y_Click);
    const bool bToggleSeat = bSeatDown && !bSeatPressed;
    const bool bRecenter = bHeightDown && !bHeightPressed;
    bSeatPressed = bSeatDown;
    bHeightPressed = bHeightDown;

    if (bSeated)
    {
        if (!OccupiedSeat.IsValid() || FVector::DistSquared2D(SeatedLocation, Pawn->GetActorLocation()) > FMath::Square(40.))
        {
            // An ordinary teleport keeps its chosen destination and restores the standing view.
            ReleaseSeat();
            SetViewOffset(StandingOffset);
        }
        else if (bToggleSeat || Walking(*Pawn.Get()))
        {
            TryStand();
        }
    }
    else if (bToggleSeat)
    {
        if (AVRSeat* Seat = FindFocusedSeat())
        {
            ToggleSeat(*Seat, Pawn.Get());
        }
    }
    if (bRecenter && (!bHeadsetActive || bHasTrackingPose))
    {
        RecenterHeight();
    }
    UpdateWalkView(DeltaTime);

    AVRSeat* Focus = bSeated ? nullptr : FindFocusedSeat();
    if (FocusedSeat.IsValid() && FocusedSeat.Get() != Focus)
    {
        FocusedSeat->ShowPrompt(false, bHeadsetActive, FVector::ZeroVector);
    }
    FocusedSeat = Focus;
    if (Focus)
    {
        Focus->ShowPrompt(true, bHeadsetActive, Camera->GetComponentLocation());
    }
}
