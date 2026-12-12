#pragma once

#include "MonsterEncounter.h"
#include "TimerManager.h"
#include "Round2MonsterEncounter.generated.h"

UCLASS()
class STITCHESMONSTER_API ARound2MonsterEncounter : public AMonsterEncounter
{
    GENERATED_BODY()

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    // Local to the encounter actor. The first valid floor point is the spawn.
    UPROPERTY(EditInstanceOnly, Category="Round 2")
    TArray<FVector> RoutePoints;

    UPROPERTY(EditInstanceOnly, Category="Round 2")
    FVector TriggerCenter = FVector(0, 0, 130);

    UPROPERTY(EditInstanceOnly, Category="Round 2")
    FVector TriggerExtent = FVector(70, 65, 120);

    FTimerHandle ActivationTimer;
    FTimerHandle RestartTimer;

    void CheckActivation();

    UFUNCTION()
    void RestartOnCaught();

    void ReloadRound();
};
