#include "VRHingedDoor.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "VRDoorInteraction.h"

namespace
{
constexpr double StatusDistance = 175.0;
constexpr double LatchAngle = 10.0;
constexpr double LatchSpeed = 14.0;
constexpr double LockButtonRadius = 5.0;
constexpr double FingerReach = 6.0;
constexpr double FingerReleaseReach = 8.0;
constexpr double MaxRotationStep = 1.5;
constexpr double StopSpeed = 0.5;
}

AVRHingedDoor::AVRHingedDoor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);

    FrontStatus = CreateDefaultSubobject<UTextRenderComponent>(TEXT("FrontLockStatus"));
    BackStatus = CreateDefaultSubobject<UTextRenderComponent>(TEXT("BackLockStatus"));
    for (UTextRenderComponent* Status : {FrontStatus.Get(), BackStatus.Get()})
    {
        Status->SetupAttachment(GetRootComponent());
        Status->SetAbsolute(false, true, true);
        Status->SetWorldSize(8.f);
        Status->SetHorizontalAlignment(EHTA_Center);
        Status->SetVerticalAlignment(EVRTA_TextCenter);
        Status->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Status->SetHiddenInGame(true);
    }

    FrontLockButton = CreateDefaultSubobject<USphereComponent>(TEXT("FrontLockButton"));
    BackLockButton = CreateDefaultSubobject<USphereComponent>(TEXT("BackLockButton"));
    for (USphereComponent* Button : {FrontLockButton.Get(), BackLockButton.Get()})
    {
        Button->SetupAttachment(GetRootComponent());
        Button->InitSphereRadius(LockButtonRadius);
        Button->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Button->SetCollisionResponseToAllChannels(ECR_Ignore);
        Button->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Button->SetGenerateOverlapEvents(false);
        Button->SetCanEverAffectNavigation(false);
    }
}

void AVRHingedDoor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    PlaceLockButtons();
    PlaceStatusLabels();
    UpdateStatusText();
}

void AVRHingedDoor::BeginPlay()
{
    Super::BeginPlay();
    ClosedRotation = GetActorQuat();
    PlaceLockButtons();
    PlaceStatusLabels();
    UpdateStatusText();
    if (UVRDoorInteraction* Interaction = GetWorld()->GetSubsystem<UVRDoorInteraction>())
    {
        Interaction->RegisterDoor(this);
    }
}

void AVRHingedDoor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (IsLocked() || bTravelStarted || (Grip == EGrip::None && FMath::IsNearlyZero(AngularSpeed)))
    {
        return;
    }

    double Remaining = FMath::Min<double>(DeltaSeconds, 0.1);
    while (Remaining > UE_SMALL_NUMBER && !bTravelStarted)
    {
        const double Step = FMath::Min(Remaining, 1.0 / 120.0);
        AdvanceHinge(Step);
        Remaining -= Step;
    }
}

void AVRHingedDoor::AdvanceHinge(double TimeStep)
{
    if (Grip == EGrip::None)
    {
        AngularSpeed *= FMath::Exp(-ReleaseDamping * TimeStep);
        if (FMath::Abs(AngularSpeed) < StopSpeed)
        {
            AngularSpeed = 0.0;
            return;
        }
    }
    else
    {
        const double DesiredSpeed = FMath::Clamp((TargetAngle - Angle) * HandFollowRate,
            -static_cast<double>(MaxTravelSpeed), static_cast<double>(MaxTravelSpeed));
        AngularSpeed = FMath::Lerp(AngularSpeed, DesiredSpeed, 1.0 - FMath::Exp(-24.0 * TimeStep));
    }

    const double Step = FMath::Clamp(AngularSpeed * TimeStep, -MaxRotationStep, MaxRotationStep);
    const double NewAngle = FMath::Clamp(Angle + Step, 0.0, static_cast<double>(MaxOpenAngle));
    if (FMath::IsNearlyEqual(Angle, NewAngle, 0.0001) || !TrySetAngle(NewAngle))
    {
        AngularSpeed = 0.0;
    }
}

bool AVRHingedDoor::TrySetAngle(double NewAngle)
{
    const FQuat Rotation = ClosedRotation * FQuat(FVector::UpVector, FMath::DegreesToRadians(SwingSign() * NewAngle));
    const FVector Scale = GetActorScale3D();
    const FVector Center = GetActorLocation() + Rotation.RotateVector(SweepCenter * Scale);
    const FCollisionShape Shape = FCollisionShape::MakeBox(SweepHalfSize.GetAbs() * Scale.GetAbs());
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(VRDoorSwing), false, this);
    // The narrow box is inset from the jamb. The mesh still owns the door's normal collision.
    if (GetWorld()->OverlapBlockingTestByChannel(Center, Rotation, ECC_Visibility, Shape, Query))
    {
        return false;
    }
    if (!SetActorRotation(Rotation, ETeleportType::None))
    {
        return false;
    }
    Angle = NewAngle;
    PlaceStatusLabels();

    if (!DestinationMap.IsNone() && Angle >= TravelThreshold)
    {
        bTravelStarted = true;
        UGameplayStatics::OpenLevel(this, DestinationMap);
    }
    return true;
}

double AVRHingedDoor::HandYaw(const FVector& HandPosition) const
{
    const FVector Local = ClosedRotation.UnrotateVector(HandPosition - GetActorLocation());
    return FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X));
}

bool AVRHingedDoor::BeginHandGrip(const FVector& HandPosition)
{
    if (IsLocked() || Grip != EGrip::None)
    {
        return false;
    }
    HandYawOffset = HandYaw(HandPosition) - Angle * SwingSign();
    TargetAngle = Angle;
    AngularSpeed = 0.0;
    Grip = EGrip::Hand;
    return true;
}

bool AVRHingedDoor::BeginDesktopGrip()
{
    if (IsLocked() || Grip != EGrip::None)
    {
        return false;
    }
    TargetAngle = Angle;
    AngularSpeed = 0.0;
    Grip = EGrip::Mouse;
    return true;
}

void AVRHingedDoor::FollowHand(const FVector& HandPosition)
{
    const double SignedAngle = FMath::UnwindDegrees(HandYaw(HandPosition) - HandYawOffset);
    TargetAngle = FMath::Clamp(SignedAngle * SwingSign(), 0.0, static_cast<double>(MaxOpenAngle));
}

void AVRHingedDoor::MoveDesktopGrip(float MouseDelta)
{
    TargetAngle = FMath::Clamp(TargetAngle + MouseDelta * 0.85, 0.0, static_cast<double>(MaxOpenAngle));
}

void AVRHingedDoor::ReleaseGrip(bool bCancel)
{
    Grip = EGrip::None;
    if (bCancel)
    {
        AngularSpeed = 0.0;
    }
}

double AVRHingedDoor::HandleDistanceSquared(const FVector& Position) const
{
    const FTransform& Transform = GetActorTransform();
    const double Height = bLowLockDoor ? 92.0 : 86.5;
    return FMath::Min(FVector::DistSquared(Transform.TransformPosition(FVector(-85., 10.2, Height)), Position),
        FVector::DistSquared(Transform.TransformPosition(FVector(-85., -5.8, Height)), Position));
}

double AVRHingedDoor::LockDistanceSquared(const FVector& Position) const
{
    return FMath::Min(FVector::DistSquared(FrontLockButton->GetComponentLocation(), Position),
        FVector::DistSquared(BackLockButton->GetComponentLocation(), Position));
}

bool AVRHingedDoor::IsLockButtonHit(const FHitResult& Hit) const
{
    const UPrimitiveComponent* Component = Hit.GetComponent();
    return Component == FrontLockButton || Component == BackLockButton
        || LockDistanceSquared(Hit.ImpactPoint) <= FMath::Square(LockButtonRadius);
}

bool AVRHingedDoor::TouchesLockButton(const FVector& Palm, const FVector& Finger) const
{
    const double ReachSquared = FMath::Square(bLockContact ? FingerReleaseReach : FingerReach);
    return FMath::PointDistToSegmentSquared(FrontLockButton->GetComponentLocation(), Palm, Finger) <= ReachSquared
        || FMath::PointDistToSegmentSquared(BackLockButton->GetComponentLocation(), Palm, Finger) <= ReachSquared;
}

void AVRHingedDoor::PlaceLockButtons()
{
    const double Height = bLowLockDoor ? 104.0 : 97.0;
    FrontLockButton->SetRelativeLocation(FVector(-85., bLowLockDoor ? 5.0 : 6.0, Height));
    BackLockButton->SetRelativeLocation(FVector(-85., bLowLockDoor ? -2.0 : -2.5, Height));
}

void AVRHingedDoor::SetLockContact(bool bTouching)
{
    const bool bNewContact = bTouching && !bLockContact;
    bLockContact = bTouching;
    if (bNewContact)
    {
        TogglePlayerLock();
    }
}

bool AVRHingedDoor::TogglePlayerLock()
{
    if (DoorLocked || Grip != EGrip::None || Angle > LatchAngle || FMath::Abs(AngularSpeed) > LatchSpeed)
    {
        return false;
    }
    if (!bPlayerLocked && Angle > 0.001 && !TrySetAngle(0.0))
    {
        return false;
    }
    bPlayerLocked = !bPlayerLocked;
    AngularSpeed = 0.0;
    UpdateStatusText();
    return true;
}

void AVRHingedDoor::UnlockDoor()
{
    SetStoryLocked(false);
}

AVRHingedDoor* AVRHingedDoor::FindRound1Exit(const UObject* WorldContextObject)
{
    UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
    if (!World)
    {
        return nullptr;
    }
    for (TActorIterator<AVRHingedDoor> Door(World); Door; ++Door)
    {
        if (Door->ActorHasTag(TEXT("Round1Exit")))
        {
            return *Door;
        }
    }
    return nullptr;
}

void AVRHingedDoor::SetStoryLocked(bool bLocked)
{
    DoorLocked = bLocked;
    if (bLocked)
    {
        ReleaseGrip(true);
    }
    else
    {
        bPlayerLocked = false;
    }
    UpdateStatusText();
}

void AVRHingedDoor::PlaceStatusLabels()
{
    const double LabelHeight = bLowLockDoor ? 110.0 : 117.0;
    FrontStatus->SetRelativeLocation(FVector(-62., 13., LabelHeight));
    BackStatus->SetRelativeLocation(FVector(-62., -10., LabelHeight));
    const double ScaleSign = GetActorScale3D().Y < 0.0 ? -1.0 : 1.0;
    const FVector Facing = GetActorQuat().RotateVector(FVector(0.0, ScaleSign, 0.0));
    FrontStatus->SetWorldRotation(Facing.Rotation());
    BackStatus->SetWorldRotation((-Facing).Rotation());
}

void AVRHingedDoor::UpdateStatusText()
{
    const bool bLocked = IsLocked();
    for (UTextRenderComponent* Status : {FrontStatus.Get(), BackStatus.Get()})
    {
        Status->SetText(bLocked ? NSLOCTEXT("VRDoors", "Locked", "LOCKED")
                               : NSLOCTEXT("VRDoors", "Unlocked", "UNLOCKED"));
        Status->SetTextRenderColor(bLocked ? FColor(255, 80, 65) : FColor(99, 245, 163));
    }
}

void AVRHingedDoor::ShowLockState(const FVector& ViewLocation)
{
    const bool bNearby = LockDistanceSquared(ViewLocation) < FMath::Square(StatusDistance);
    const bool bFront = GetActorTransform().InverseTransformPosition(ViewLocation).Y >= 2.0;
    FrontStatus->SetHiddenInGame(!bNearby || !bFront);
    BackStatus->SetHiddenInGame(!bNearby || bFront);
}
