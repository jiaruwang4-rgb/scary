#include "Round2MonsterEncounter.h"

#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"

void ARound2MonsterEncounter::BeginPlay()
{
    Super::BeginPlay();
    if (RoutePoints.IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("%s needs floor points before it can start."), *GetName());
        return;
    }

    TArray<FVector> FloorPoints;
    FloorPoints.Reserve(RoutePoints.Num());
    for (const FVector& Point : RoutePoints)
    {
        FloorPoints.Add(GetActorTransform().TransformPosition(Point));
    }
    Initialize(FloorPoints, FloorPoints[0]);
    OnCaught.AddDynamic(this, &ARound2MonsterEncounter::RestartOnCaught);
    GetWorldTimerManager().SetTimer(ActivationTimer, this, &ARound2MonsterEncounter::CheckActivation, 0.15f, true);
}

void ARound2MonsterEncounter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    GetWorldTimerManager().ClearTimer(ActivationTimer);
    GetWorldTimerManager().ClearTimer(RestartTimer);
    Super::EndPlay(EndPlayReason);
}

void ARound2MonsterEncounter::CheckActivation()
{
    APlayerController* Controller = UGameplayStatics::GetPlayerController(this, 0);
    if (!Controller || !Controller->GetPawn())
    {
        return;
    }

    FVector Eye;
    FRotator ViewRotation;
    GetTrackedView(*Controller, Eye, ViewRotation);
    const FVector LocalEye = GetActorTransform().InverseTransformPosition(Eye);
    if (FBox(TriggerCenter - TriggerExtent, TriggerCenter + TriggerExtent).IsInsideOrOn(LocalEye))
    {
        GetWorldTimerManager().ClearTimer(ActivationTimer);
        BeginEncounter(true);
    }
}

void ARound2MonsterEncounter::RestartOnCaught()
{
    constexpr float RestartDelay = 0.65f;
    if (APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0))
    {
        Camera->StartCameraFade(0.f, 1.f, RestartDelay, FLinearColor::Black, false, true);
    }
    GetWorldTimerManager().SetTimer(RestartTimer, this, &ARound2MonsterEncounter::ReloadRound, RestartDelay, false);
}

void ARound2MonsterEncounter::ReloadRound()
{
    UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this)));
}
