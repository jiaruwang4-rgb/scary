#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "VRSeat.generated.h"

class APawn;
class UTextRenderComponent;

/** The transform marks the center of the seat surface. Forward points toward the standing area. */
UCLASS()
class VRDOORS_API AVRSeat : public AActor
{
    GENERATED_BODY()

public:
    AVRSeat();

    UFUNCTION(BlueprintCallable, Category = "VR Seat")
    bool ToggleFor(APawn* Pawn);

    UFUNCTION(BlueprintPure, Category = "VR Seat")
    bool IsOccupied() const;

    UPROPERTY(EditInstanceOnly, Category = "VR Seat")
    TObjectPtr<AActor> Chair;

    UPROPERTY(EditAnywhere, Category = "VR Seat", meta = (ClampMin = "45", ClampMax = "100", Units = "cm"))
    float SeatedEyeAboveSeat = 54.f;

    UPROPERTY(EditAnywhere, Category = "VR Seat", meta = (ClampMin = "45", ClampMax = "120", Units = "cm"))
    float StandDistance = 72.f;

    void ShowPrompt(bool bShow, bool bUsingHeadset, const FVector& Viewer);

protected:
    virtual void BeginPlay() override;

private:
    UPROPERTY(VisibleAnywhere, Category = "VR Seat")
    TObjectPtr<UTextRenderComponent> Prompt;
};
