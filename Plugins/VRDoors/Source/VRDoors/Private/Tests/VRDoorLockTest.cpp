#include "VRHingedDoor.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVRDoorLockTest, "VRDoors.Lock.ButtonInteraction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FVRDoorLockTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AVRHingedDoor* Door = World->SpawnActor<AVRHingedDoor>();

    FHitResult Hit;
    const FVector RayStart(-85.0, -40.0, 97.0);
    const FVector RayEnd(-85.0, 0.0, 97.0);
    const FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(VRDoorLockTest), true);
    TestTrue(TEXT("A complex Visibility ray can reach the lock button"),
        World->LineTraceSingleByChannel(Hit, RayStart, RayEnd, ECC_Visibility, TraceParams));
    TestEqual(TEXT("The click targets the owning door"), Hit.GetActor(), static_cast<AActor*>(Door));
    TestTrue(TEXT("The click is identified as a lock press"), Door->IsLockButtonHit(Hit));
    TestTrue(TEXT("Pressing a closed door locks it"), Door->TogglePlayerLock() && Door->IsLocked());
    TestFalse(TEXT("A locked door refuses a grab"), Door->BeginDesktopGrip());

    const FVector Palm(-85.0, -15.0, 97.0);
    const FVector Finger(-85.0, -8.0, 97.0);
    TestTrue(TEXT("The tracked finger can reach the button while the palm is outside it"),
        Door->TouchesLockButton(Palm, Finger));
    Door->SetLockContact(true);
    TestFalse(TEXT("A fresh touch unlocks the door"), Door->IsLocked());
    Door->SetLockContact(true);
    TestFalse(TEXT("A held touch does not toggle again"), Door->IsLocked());
    Door->SetLockContact(false);
    Door->SetLockContact(true);
    TestTrue(TEXT("Releasing and touching again locks the door"), Door->IsLocked());
    Door->SetLockContact(false);
    Door->UnlockDoor();

    TestTrue(TEXT("An unlocked door accepts a grab"), Door->BeginDesktopGrip());
    Door->MoveDesktopGrip(8.0f);
    for (int32 Frame = 0; Frame < 60; ++Frame)
    {
        Door->Tick(1.0f / 60.0f);
    }
    Door->ReleaseGrip(true);
    TestTrue(TEXT("The door moved far enough to exercise the latch"), FMath::Abs(Door->GetActorRotation().Yaw) > 4.0);
    TestTrue(TEXT("A slightly ajar door can latch shut and lock"), Door->TogglePlayerLock() && Door->IsLocked());
    TestTrue(TEXT("The latch leaves the door closed"), FMath::IsNearlyZero(Door->GetActorRotation().Yaw, 0.1));

    Door->SetStoryLocked(true);
    TestFalse(TEXT("The button cannot bypass a story lock"), Door->TogglePlayerLock());
    Door->UnlockDoor();
    TestFalse(TEXT("The puzzle can clear the story and player locks"), Door->IsLocked());
    World->DestroyWorld(false);
    return true;
}

#endif
