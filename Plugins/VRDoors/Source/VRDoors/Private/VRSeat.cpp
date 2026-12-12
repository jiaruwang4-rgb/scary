#include "VRSeat.h"

#include "Components/SceneComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "VRPlayerComfort.h"

AVRSeat::AVRSeat()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("SeatSurface")));
    Prompt = CreateDefaultSubobject<UTextRenderComponent>(TEXT("SeatPrompt"));
    Prompt->SetupAttachment(RootComponent);
    Prompt->SetRelativeLocation(FVector(12., 0., 72.));
    Prompt->SetAbsolute(false, true, true);
    Prompt->SetHorizontalAlignment(EHTA_Center);
    Prompt->SetVerticalAlignment(EVRTA_TextCenter);
    Prompt->SetWorldSize(9.f);
    Prompt->SetTextRenderColor(FColor(235, 228, 210));
    Prompt->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Prompt->SetCanEverAffectNavigation(false);
    Prompt->SetVisibility(false);
}

void AVRSeat::BeginPlay()
{
    Super::BeginPlay();
    if (UVRPlayerComfort* Comfort = GetWorld()->GetSubsystem<UVRPlayerComfort>())
    {
        Comfort->RegisterSeat(*this);
    }
}

bool AVRSeat::ToggleFor(APawn* Pawn)
{
    if (UVRPlayerComfort* Comfort = GetWorld()->GetSubsystem<UVRPlayerComfort>())
    {
        return Comfort->ToggleSeat(*this, Pawn);
    }
    return false;
}

bool AVRSeat::IsOccupied() const
{
    const UVRPlayerComfort* Comfort = GetWorld()->GetSubsystem<UVRPlayerComfort>();
    return Comfort && Comfort->IsOccupying(*this);
}

void AVRSeat::ShowPrompt(bool bShow, bool bUsingHeadset, const FVector& Viewer)
{
    Prompt->SetVisibility(bShow);
    if (!bShow)
    {
        return;
    }
    const FText Label = bUsingHeadset ? NSLOCTEXT("VRSeat", "ControllerButton", "X")
        : NSLOCTEXT("VRSeat", "KeyboardButton", "E");
    if (!Prompt->Text.EqualTo(Label))
    {
        Prompt->SetText(Label);
    }
    Prompt->SetWorldRotation((Viewer - Prompt->GetComponentLocation()).Rotation());
}
