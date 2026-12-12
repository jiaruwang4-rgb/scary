#include "MonsterEncounter.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Sound/SoundWaveProcedural.h"
#include "SceneView.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
const FName SmallProp(TEXT("StitchesSmallProp"));
constexpr float HalfHeight = 84;

// The room and its furniture may share one actor. Ignore only the small mesh hit.
template <typename TTrace>
bool TraceScene(FCollisionQueryParams Params, FHitResult& Hit, TTrace Trace)
{
    while (Trace(Hit, Params))
    {
        UPrimitiveComponent* Component = Hit.GetComponent();
        AActor* Actor = Hit.GetActor();
        if (Actor && Actor->ActorHasTag(SmallProp)) { Params.AddIgnoredActor(Actor); }
        else if (Component && Component->ComponentHasTag(SmallProp)) { Params.AddIgnoredComponent(Component); }
        else { return true; }
    }
    return false;
}

#if !UE_BUILD_SHIPPING
TAutoConsoleVariable<int32> CVarDebugEncounter(TEXT("stitches.MonsterDebug"), 0,
    TEXT("Show encounter state, sight, route points and reasons for rejected actions."));
#endif
}

AMonsterEncounter::AMonsterEncounter()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    // Final-cloth input and the transition into the corridor must run before damage.
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Feet")));
    Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Monster"));
    Body->SetupAttachment(RootComponent);
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body->SetCanEverAffectNavigation(false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Game/BlackSmokeMonster/01_Mesh/SM_Monster1.SM_Monster1"));
    if (Mesh.Succeeded())
    {
        DefaultBodyMesh = Mesh.Object;
        Body->SetStaticMesh(Mesh.Object);
        const FBox Box = Mesh.Object->GetBoundingBox();
        const float Scale = 180.f / FMath::Max(1., Box.GetSize().Z);
        Body->SetRelativeScale3D(FVector(Scale));
        Body->SetRelativeLocation(-FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z) * Scale);
    }
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Fade(TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent.Widget3DPassThrough_Translucent"));
    FadeParent = Fade.Object;
    static ConstructorHelpers::FObjectFinder<UTexture> Texture(TEXT("/Game/BlackSmokeMonster/03_Texture/T_Monster1.T_Monster1"));
    BodyTexture = Texture.Object;
    Audio = CreateDefaultSubobject<UAudioComponent>(TEXT("Footfall"));
    Audio->SetupAttachment(RootComponent);
    Audio->SetRelativeLocation(FVector(0, 0, 28));
    Audio->bAutoActivate = false;
    Audio->bOverrideAttenuation = true;
    Audio->AttenuationOverrides.bAttenuate = true;
    Audio->AttenuationOverrides.bSpatialize = true;
    Audio->AttenuationOverrides.AttenuationShapeExtents = FVector(130);
    Audio->AttenuationOverrides.FalloffDistance = 1450;
    SetActorHiddenInGame(true);
}

void AMonsterEncounter::Initialize(const TArray<FVector>& FloorPoints, const FVector& EndingFloorPoint)
{
    ResetEncounter();
    if (UStaticMesh* Chosen = AppearanceMesh ? AppearanceMesh.Get() : DefaultBodyMesh.Get())
    {
        const FBox Bounds = Chosen->GetBoundingBox();
        const double Scale = 180. / FMath::Max(1.,Bounds.GetSize().Z);
        const FRotator Rotation(0,MeshFacingYaw,0);
        const FVector Feet(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Min.Z);
        Body->SetStaticMesh(Chosen);
        Body->SetRelativeTransform(FTransform(Rotation,Rotation.RotateVector(-Feet * Scale),FVector(Scale)));
    }
    Points.Reset(FloorPoints.Num());
    for (const FVector& Floor : FloorPoints)
    {
        if (!Floor.ContainsNaN() && !Points.ContainsByPredicate([&](const FVector& P){ return P.Equals(Floor, 1.); }))
            Points.Add(Floor);
    }
    EndingPoint = EndingFloorPoint;
}

void AMonsterEncounter::ResetEncounter()
{
    SetActorTickEnabled(false);
    SetActorHiddenInGame(true);
    Audio->Stop();
    Audio->SetSound(nullptr);
    EndingWave = nullptr;
    EndingLoop.Reset();
    if (FadeMaterial)
    {
        Body->EmptyOverrideMaterials();
        for (int32 i=0; i<BeforeFadeMaterials.Num(); ++i)
            Body->SetMaterial(i,BeforeFadeMaterials[i]);
        BeforeFadeMaterials.Reset();
    }
    Body->SetCastShadow(true);
    FadeMaterial = nullptr;
    bUsingEndingMaterial = false;
    State = EStitchesEncounter::Inactive;
    Node = PreviousNode = INDEX_NONE;
    StepCount = 0;
    FadeProgress = UnseenSeconds = Cooldown = Safety = SoundLeft = 0;
    bInTutorial = bLessonComplete = bDiscovered = bSeen = false;
}

void AMonsterEncounter::SetEncounterPaused(bool bPaused)
{
    if (bEncounterPaused == bPaused) { return; }
    bEncounterPaused = bPaused;
    Audio->SetPaused(bPaused);
}

void AMonsterEncounter::BeginEncounter(bool bTutorial, bool bTutorialAlreadyComplete)
{
    if (Points.IsEmpty() || (State != EStitchesEncounter::Inactive && State != EStitchesEncounter::Caught)) { return; }
    ResetEncounter();
    BuildEdges();
    Node = Points.IndexOfByPredicate([&](const FVector& Point){ return CanStandAt(Point); });
    if (Node == INDEX_NONE)
    {
        UE_LOG(LogTemp,Error,TEXT("Stitches encounter has no grounded, unoccupied spawn. Check the room layout."));
        return;
    }
    SetActorLocation(Points[Node]);
    bInTutorial = bTutorial;
    bLessonComplete = bTutorialAlreadyComplete;
    Safety = RetrySafetySeconds;
    State = bTutorial && !bLessonComplete ? EStitchesEncounter::AwaitDiscovery : EStitchesEncounter::Grace;
    SetActorHiddenInGame(false);
    SetActorTickEnabled(true);
    FView View;
    if (GetView(View)) { SetActorRotation(FRotator(0, (View.Foot - GetActorLocation()).Rotation().Yaw, 0)); }
    PlayCue(0.55f);
}

void AMonsterEncounter::PauseForMemory()
{
    if (State == EStitchesEncounter::Memory || State == EStitchesEncounter::Ending || State == EStitchesEncounter::Finished) { return; }
    State = EStitchesEncounter::Memory;
    Audio->Stop();
    SoundLeft = Cooldown = UnseenSeconds = 0;
    SetActorTickEnabled(false);
    OnMemorySafe.Broadcast();
}

void AMonsterEncounter::BeginEnding()
{
    if (State != EStitchesEncounter::Memory) { return; }
    FView View;
    // If the current body or the destination would pop in view, keep the current reachable point.
    if (GetView(View) && CanStandAt(EndingPoint) && (IsHidden() || (CanReachEnding(GetActorLocation()) &&
        !VisibleAt(GetActorLocation(), View, View.ScreenHalfAngle, true) &&
        !VisibleAt(EndingPoint, View, View.ScreenHalfAngle, true))))
    {
        SetActorLocation(EndingPoint);
    }
    SetActorHiddenInGame(false);
    State = EStitchesEncounter::Ending;
    FadeProgress = 0;
    bSeen = false;
    SetActorTickEnabled(true);
}

void AMonsterEncounter::GetTrackedView(const APlayerController& Controller, FVector& Eye, FRotator& Rotation)
{
    // The XR pawn owns the camera that follows the headset, including room-scale offsets.
    if (const UCameraComponent* Camera = Controller.GetPawn()->FindComponentByClass<UCameraComponent>())
    {
        Eye = Camera->GetComponentLocation();
        Rotation = Camera->GetComponentRotation();
        return;
    }
    Controller.GetPlayerViewPoint(Eye, Rotation);
}

bool AMonsterEncounter::GetView(FView& View) const
{
    APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
    if (!PC || !PC->GetPawn()) { return false; }
    FRotator Rotation;
    GetTrackedView(*PC, View.Eye, Rotation);
    View.Forward = Rotation.Vector();
    View.Right = FRotationMatrix(Rotation).GetUnitAxis(EAxis::Y);
    // The tracked head can move laterally, while the player's capsule locates their floor.
    APawn* Pawn = PC->GetPawn();
    double FootZ = Pawn->GetNavAgentLocation().Z;
    if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn->GetRootComponent()))
    {
        FootZ = Capsule->GetComponentLocation().Z - Capsule->GetScaledCapsuleHalfHeight();
    }
    else
    {
        // The apartment's VR pawn origin moves with locomotion and may sit above the floor.
        const FVector NearFloor(View.Eye.X, View.Eye.Y, Pawn->GetActorLocation().Z);
        FHitResult FloorHit;
        if (GetWorld()->LineTraceSingleByChannel(FloorHit, NearFloor + FVector(0, 0, 25),
            NearFloor - FVector(0, 0, 135), ECC_Visibility, QueryParams()) &&
            FloorHit.ImpactNormal.Z >= 0.72)
        {
            FootZ = FloorHit.ImpactPoint.Z;
        }
    }
    View.Foot = FVector(View.Eye.X, View.Eye.Y, FootZ);
    const float Horizontal = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetFOVAngle() : 90.f;
    float Aspect = 1.33f;
    int32 Width, Height;
    PC->GetViewportSize(Width, Height);
    if (Height > 0 && Width > 0) { Aspect = float(Width) / Height; }
    const float TanH = FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Horizontal, 45.f, 155.f) / 2.f));
    View.ScreenHalfAngle = FMath::Max(LookHalfAngle + EdgeTolerance,
        FMath::RadiansToDegrees(FMath::Atan(TanH * FMath::Sqrt(1.f + 1.f / (Aspect * Aspect)))) + 3.f);
    if (const ULocalPlayer* Local = PC->GetLocalPlayer(); Local && Local->ViewportClient && Local->ViewportClient->Viewport)
    {
        FViewport* Viewport = Local->ViewportClient->Viewport;
        const bool Stereo=GEngine && GEngine->IsStereoscopic3D(Viewport);
        for(int32 Index=0;Index<(Stereo ? 2 : 1);++Index)
        {
            FSceneViewProjectionData Data;
            if (Local->GetProjectionData(Viewport,Data,Stereo ? Index : INDEX_NONE) &&
                FVector::DistSquared(Data.ViewOrigin, View.Eye) < FMath::Square(30.0))
            {
                View.ProjectionOrigin[View.ProjectionCount] = Data.ViewOrigin;
                View.Projection[View.ProjectionCount++] = Data.ComputeViewProjectionMatrix();
            }
        }
    }
    return true;
}

FCollisionQueryParams AMonsterEncounter::QueryParams() const
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(StitchesMonster), false, this);
    Params.AddIgnoredActor(UGameplayStatics::GetPlayerPawn(this, 0));
    return Params;
}

bool AMonsterEncounter::VisibleAt(const FVector& Floor, const FView& View, float Angle, bool bScreenCheck) const
{
    const double CosAngle = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Angle, 1.f, 177.f)));
    const FVector Chest = Floor + FVector(0, 0, 116);
    const FVector Probes[] = { Chest, Floor + FVector(0, 0, 165), Chest + View.Right * 21,
        Chest - View.Right * 21, Floor + FVector(0, 0, 45) };
    for (const FVector& Probe : Probes)
    {
        if ((!bScreenCheck || !View.ProjectionCount) &&
            FVector::DotProduct((Probe - View.Eye).GetSafeNormal(), View.Forward) < CosAngle) { continue; }
        for (int32 EyeIndex = 0; EyeIndex < FMath::Max(1, View.ProjectionCount); ++EyeIndex)
        {
            FVector Eye = View.Eye;
            if (View.ProjectionCount)
            {
                const FVector4 Clip=View.Projection[EyeIndex].TransformFVector4(FVector4(Probe,1.));
                const double Limit = Clip.W * (bScreenCheck ? 1.06 : 1.0);
                if (Clip.W <= 0 || FMath::Abs(Clip.X) > Limit || FMath::Abs(Clip.Y) > Limit) { continue; }
                Eye = View.ProjectionOrigin[EyeIndex];
            }
            FHitResult Hit;
            if (!TraceScene(QueryParams(), Hit, [&](FHitResult& Out, const FCollisionQueryParams& Params)
                { return GetWorld()->LineTraceSingleByChannel(Out, Eye, Probe, ECC_Visibility, Params); })) { return true; }
        }
    }
    return false;
}

bool AMonsterEncounter::Grounded(const FVector& Floor) const
{
    if (Floor.ContainsNaN()) { return false; }
    FHitResult Hit;
    const bool bHit = TraceScene(QueryParams(), Hit, [&](FHitResult& Out, const FCollisionQueryParams& Params)
        { return GetWorld()->LineTraceSingleByChannel(Out, Floor + FVector(0,0,22), Floor - FVector(0,0,25), ECC_Visibility, Params); });
    return bHit && Hit.ImpactNormal.Z >= 0.72 && FMath::Abs(Hit.ImpactPoint.Z - Floor.Z) <= 12;
}

bool AMonsterEncounter::CanStandAt(const FVector& Floor) const
{
    return Grounded(Floor) && Traversable(Floor, Floor + FVector(0, 0, 0.1));
}

bool AMonsterEncounter::CanReachEnding(const FVector& From) const
{
    if (Traversable(From, EndingPoint)) { return true; }
    TArray<int32> Queue;
    TBitArray<> Visited(false, Points.Num());
    for (int32 i = 0; i < Points.Num(); ++i)
    {
        if (FVector::Distance(From, Points[i]) <= MaxStep && Traversable(From, Points[i]))
        {
            Visited[i] = true;
            Queue.Add(i);
        }
    }
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 Current = Queue[Head];
        if (Traversable(Points[Current], EndingPoint)) { return true; }
        for (int32 Next : Edges[Current])
        {
            if (!Visited[Next] && Traversable(Points[Current], Points[Next]))
            {
                Visited[Next] = true;
                Queue.Add(Next);
            }
        }
    }
    return false;
}

bool AMonsterEncounter::Traversable(const FVector& From, const FVector& To) const
{
    const FVector Lift(0, 0, HalfHeight + 4);
    const FCollisionShape Capsule = FCollisionShape::MakeCapsule(FMath::Clamp(ClearRadius, 1.f, HalfHeight), HalfHeight);
    FHitResult Hit;
    if (TraceScene(QueryParams(), Hit, [&](FHitResult& Out, const FCollisionQueryParams& Params)
        { return GetWorld()->SweepSingleByChannel(Out, From + Lift, To + Lift, FQuat::Identity, ECC_Pawn, Capsule, Params); })) { return false; }
    const int32 Pieces = FMath::Max(1, FMath::CeilToInt(FVector::Distance(From, To) / 55.0));
    for (int32 i = 1; i <= Pieces; ++i)
    {
        if (!Grounded(FMath::Lerp(From, To, double(i) / Pieces))) { return false; }
    }
    return true;
}

bool AMonsterEncounter::UnseenRoute(const FVector& From, const FVector& To, const FView& View) const
{
    const int32 Pieces = FMath::Max(1, FMath::CeilToInt(FVector::Distance(From, To) / 45.0));
    for (int32 i = 0; i <= Pieces; ++i)
    {
        if (VisibleAt(FMath::Lerp(From, To, double(i) / Pieces), View, View.ScreenHalfAngle, true)) { return false; }
    }
    return true;
}

void AMonsterEncounter::BuildEdges()
{
    Edges.Reset();
    Edges.SetNum(Points.Num());
    NextGraphReview = GetWorld()->GetTimeSeconds() + 2.;
    for (int32 i = 0; i < Points.Num(); ++i)
    {
        if (!Grounded(Points[i])) { continue; }
        for (int32 j = i + 1; j < Points.Num(); ++j)
        {
            const double Length = FVector::Dist(Points[i], Points[j]);
            if (Length < 2 || Length > MaxStep || !Traversable(Points[i], Points[j])) { continue; }
            Edges[i].Add(j);
            Edges[j].Add(i);
        }
    }
}

void AMonsterEncounter::TryStep(const FView& View)
{
    const FVector From = GetActorLocation();
    const float PlayerDistance = FVector::Dist(From, View.Foot);
    const float SafeLanding = FMath::Max(CatchDistance + 35.f, LandingBuffer);

    // Telegraph the remaining short approach; a jump never ends inside the damage radius.
    if (PlayerDistance <= SafeLanding + 28 && Traversable(From, View.Foot) &&
        !VisibleAt(From, View, View.ScreenHalfAngle, true))
    {
        State = EStitchesEncounter::Closing;
        ClosingStart = From;
        ClosingTarget = View.Foot;
        return;
    }

    // Shortest walkable distance from every point to the sampled player position.
    // A node around the end of the sofa can be useful even when Euclidean distance grows.
    const int32 Count = Points.Num();
    constexpr double Infinity = 1.e20;
    TArray<double> Remaining;
    TArray<bool> Settled;
    Remaining.Init(Infinity, Count);
    Settled.Init(false, Count);
    for (int32 i = 0; i < Count; ++i)
    {
        if (Traversable(Points[i], View.Foot)) { Remaining[i] = FVector::Dist(Points[i], View.Foot); }
    }
    for (int32 pass = 0; pass < Count; ++pass)
    {
        int32 Nearest = INDEX_NONE;
        double Best = Infinity;
        for (int32 i = 0; i < Count; ++i)
        {
            if (!Settled[i] && Remaining[i] < Best) { Best = Remaining[i]; Nearest = i; }
        }
        if (Nearest == INDEX_NONE) { break; }
        Settled[Nearest] = true;
        for (const int32 Other : Edges[Nearest])
        {
            Remaining[Other] = FMath::Min(Remaining[Other], Best + FVector::Dist(Points[Nearest], Points[Other]));
        }
    }
    TArray<double> Weights;
    Weights.Init(0, Count);
    const bool bOnNode = Node != INDEX_NONE && From.Equals(Points[Node], 2);
    double CurrentCost = bOnNode ? Remaining[Node] :
        (Traversable(From, View.Foot) ? (double)PlayerDistance : Infinity);
    if (!bOnNode)
    {
        for (int32 i = 0; i < Count; ++i)
        {
            const double Link = FVector::Distance(From, Points[i]);
            if (Link <= MaxStep && Link + Remaining[i] < CurrentCost && Traversable(From, Points[i]))
            { CurrentCost = Link + Remaining[i]; }
        }
    }
    double Total = 0;
    for (int32 i = 0; i < Count; ++i)
    {
        const FVector To = Points[i];
        const double Dist = FVector::Distance(From, To);
        const double Gain = CurrentCost - Remaining[i];
        FString Reason;
        if (bOnNode && !Edges[Node].Contains(i)) { Reason = TEXT("no edge"); }
        else if (Dist > MaxStep || Dist < 2 || Remaining[i] >= Infinity || Gain < 1) { Reason = TEXT("no progress"); }
        else if (FVector::Dist(To, View.Foot) < SafeLanding ||
            FMath::PointDistToSegment(View.Foot, From, To) < CatchDistance) { Reason = TEXT("player buffer"); }
        else if (!Traversable(From, To)) { Reason = TEXT("occupied / floor"); }
        else if (!UnseenRoute(From, To, View)) { Reason = TEXT("visible"); }
        if (Reason.IsEmpty())
        {
            // Reward progress along the walkable route to the player's sampled side of the sofa.
            const double Progress = FMath::Clamp(Gain / FMath::Max(1.f, MaxStep), 0., 1.);
            Weights[i] = FMath::Pow(0.05 + Progress, FMath::Max(0.f, StepBias)) *
                (i == PreviousNode ? FMath::Clamp(BacktrackWeight, 0.01f, 1.f) : 1.f);
            Total += Weights[i];
        }
#if !UE_BUILD_SHIPPING
        if (CVarDebugEncounter.GetValueOnGameThread())
        {
            DrawDebugString(GetWorld(), To + FVector(0,0,55), Reason.IsEmpty() ? TEXT("candidate") : Reason,
                nullptr, Weights[i] ? FColor::Green : FColor::Silver, 0.28f);
        }
#endif
    }
    if (Total > 0)
    {
        double Sample = FMath::FRand() * Total;
        for (int32 i = 0; i < Count; ++i)
        {
            if (Weights[i] <= 0) { continue; }
            Sample -= Weights[i];
            if (Sample > 0) { continue; }
            // All checks use the current post-camera tick; the move has no deferred callback.
            PreviousNode = Node;
            Node = i;
            SetActorLocation(Points[i]);
            ++StepCount;
            SetActorRotation(FRotator(0, (View.Foot - Points[i]).Rotation().Yaw, 0));
            const float Near = 1.f - FMath::Clamp(float(FVector::Dist(Points[i], View.Foot) / 900.), 0.f, 1.f);
            PlayCue(0.4f + Near * 0.55f);
            StartCooldown(FVector::Dist(From, Points[i]));
            return;
        }
    }
    // Keep the old position and sample again after a short delay.
    if (GetWorld()->GetTimeSeconds() >= NextGraphReview) { BuildEdges(); }
    Cooldown = 0.28f;
    State = EStitchesEncounter::Cooldown;
}

void AMonsterEncounter::AdvanceClosing(const FView& View, float Delta)
{
    const FVector From = GetActorLocation();
    const FVector To = FMath::VInterpConstantTo(From, ClosingTarget, FMath::Min(Delta, 0.1f), FMath::Max(1.f, CloseSpeed));
    if (From.Equals(ClosingTarget, 1) || !Traversable(From, To) || !UnseenRoute(From, To, View))
    {
        // A close approach can leave the original graph node; route selection checks
        // new edges physically from this position on the next action.
        StartCooldown(FVector::Dist(ClosingStart, From));
        return;
    }
    if (From.Equals(To, KINDA_SMALL_NUMBER) || !SetActorLocation(To)) { return; }
    const double Before = FVector::Dist(ClosingStart, From), After = FVector::Dist(ClosingStart, To);
    if (Before <= KINDA_SMALL_NUMBER) { PlayCue(0.8f); }
    // A visually distinguishable displacement is required for the tutorial's second sighting.
    constexpr double VisibleTravel = 20.;
    if (Before < VisibleTravel && After >= VisibleTravel) { ++StepCount; }
}

void AMonsterEncounter::StartCooldown(float TravelDistance)
{
    Cooldown = FMath::FRandRange(FMath::Max(0.2, CooldownRange.GetMin()), FMath::Max(0.2, CooldownRange.GetMax()));
    Cooldown += TravelDistance / FMath::Max(1.f, RouteSpeed);
    if (bInTutorial && !bLessonComplete) { Cooldown += 0.7f; }
    State = EStitchesEncounter::Cooldown;
}

void AMonsterEncounter::PlayCue(float Intensity)
{
    Audio->Stop();
    if (StepSound)
    {
        Audio->SetSound(StepSound);
        SoundLeft = FMath::Clamp(StepSound->GetDuration(), 0.1f, 10.f);
    }
    else
    {
        // A short shoe scuff with a low impact. A production cue can replace this directly.
        constexpr int32 Rate = 16000, Samples = 6080;
        TArray<int16> PCM;
        PCM.SetNumUninitialized(Samples);
        float Rustle = 0;
        FRandomStream Noise(734 + StepCount);
        for (int32 i = 0; i < Samples; ++i)
        {
            const float T = float(i) / Rate;
            Rustle = 0.84f * Rustle + 0.16f * Noise.FRandRange(-1.f, 1.f);
            const float Envelope = FMath::Min(1.f, T * 90.f) * FMath::Exp(-T * 13.f);
            PCM[i] = int16(Envelope * (FMath::Sin(2.f * PI * 74 * T) * 8000 + Rustle * 22500));
        }
        USoundWaveProcedural* Cue = NewObject<USoundWaveProcedural>(Audio);
        Cue->SetSampleRate(Rate);
        Cue->NumChannels = 1;
        Cue->Duration = float(Samples) / Rate;
        Cue->QueueAudio(reinterpret_cast<const uint8*>(PCM.GetData()), PCM.Num() * sizeof(int16));
        Audio->SetSound(Cue);
        SoundLeft = Cue->Duration + 0.08f;
    }
    Audio->SetVolumeMultiplier(Intensity);
    Audio->Play();
    if (bEncounterPaused) { Audio->SetPaused(true); }
}

void AMonsterEncounter::UpdateEndingSound()
{
    constexpr int32 Rate = 16000;
    const bool bStart = !EndingWave;
    if (bStart)
    {
        EndingWave = NewObject<USoundWaveProcedural>(Audio);
        EndingWave->SetSampleRate(Rate);
        EndingWave->NumChannels = 1;
        EndingWave->Duration = INDEFINITELY_LOOPING_DURATION;
        EndingLoop.SetNumUninitialized(Rate);
        FRandomStream Noise(30017);
        float Air = 0;
        for (int32 i = 0; i < Rate; ++i)
        {
            const float Phase = 2.f * PI * i / Rate;
            Air = .95f * Air + .05f * Noise.FRandRange(-1.f, 1.f);
            const float Breath = .5f - .5f * FMath::Cos(Phase);
            EndingLoop[i] = int16(2100.f * FMath::Sin(91.f * Phase) +
                1300.f * FMath::Sin(137.f * Phase) + 18000.f * Air * Breath);
        }
        Audio->Stop();
        Audio->SetSound(EndingWave);
        SoundLeft = 0;
    }
    const int32 Bytes = EndingLoop.Num() * sizeof(int16);
    if (EndingWave->GetAvailableAudioByteCount() <= Bytes)
    {
        EndingWave->QueueAudio(reinterpret_cast<const uint8*>(EndingLoop.GetData()), Bytes);
    }
    Audio->SetVolumeMultiplier(0.35f * (1.f - FadeProgress));
    if (bStart) { Audio->Play(); }
}

void AMonsterEncounter::UpdateEnding(const FView& View, float Delta)
{
    bSeen = VisibleAt(GetActorLocation(), View, EndingHalfAngle + (bSeen ? EdgeTolerance : 0));
    if (!bSeen || FVector::Dist(View.Foot, GetActorLocation()) > EndingDistance)
    {
        if (EndingWave) { UpdateEndingSound(); }
        return;
    }
    FadeProgress = FMath::Min(1.f, FadeProgress + Delta / FMath::Max(0.1f, FadeSeconds));
    if (!FadeMaterial && (EndingMaterial || FadeParent))
    {
        float Opacity;
        bUsingEndingMaterial = EndingMaterial && EndingMaterial->GetScalarParameterValue(EndingOpacityParameter, Opacity);
        FadeMaterial = UMaterialInstanceDynamic::Create(bUsingEndingMaterial ? EndingMaterial.Get() : FadeParent.Get(), this);
        if (FadeMaterial && !bUsingEndingMaterial)
        {
            if (EndingTexture || !AppearanceMesh)
                FadeMaterial->SetTextureParameterValue(TEXT("SlateUI"), EndingTexture ? EndingTexture.Get() : BodyTexture.Get());
            FadeMaterial->SetScalarParameterValue(TEXT("OpacityFromTexture"), 0);
        }
        if (FadeMaterial)
        {
            BeforeFadeMaterials = Body->OverrideMaterials;
            for (int32 i = 0; i < Body->GetNumMaterials(); ++i) { Body->SetMaterial(i, FadeMaterial); }
            Body->SetCastShadow(false);
        }
    }
    if (FadeMaterial)
    {
        if (bUsingEndingMaterial) FadeMaterial->SetScalarParameterValue(EndingOpacityParameter,1.f-FadeProgress);
        else FadeMaterial->SetVectorParameterValue(TEXT("TintColorAndOpacity"), FLinearColor(0.29f,0.27f,0.32f,1.f - FadeProgress));
    }
    UpdateEndingSound();
    if (FadeProgress >= 1)
    {
        State = EStitchesEncounter::Finished;
        SetActorHiddenInGame(true);
        SetActorTickEnabled(false);
        Audio->Stop();
        OnFadeComplete.Broadcast();
    }
}

void AMonsterEncounter::Tick(float Delta)
{
    Super::Tick(Delta);
    if (bEncounterPaused) { return; }
    FView View;
    if (!GetView(View)) { return; }
    Advance(View, Delta);
}

void AMonsterEncounter::Advance(const FView& View, float Delta)
{
    if (bEncounterPaused) { return; }
    if (SoundLeft > 0 && (SoundLeft -= Delta) <= 0) { Audio->Stop(); }
    if (State == EStitchesEncounter::Ending) { UpdateEnding(View, Delta); return; }
    if (State == EStitchesEncounter::Inactive || State == EStitchesEncounter::Caught ||
        State == EStitchesEncounter::Memory || State == EStitchesEncounter::Finished) { return; }
    bSeen = VisibleAt(GetActorLocation(), View, LookHalfAngle + (bSeen ? EdgeTolerance : 0));
    Cooldown = FMath::Max(0.f, Cooldown - Delta);
    Safety = FMath::Max(0.f, Safety - Delta);
#if !UE_BUILD_SHIPPING
    if (CVarDebugEncounter.GetValueOnGameThread() && GEngine)
    {
        GEngine->AddOnScreenDebugMessage(int32(GetUniqueID()), 0.f, FColor::Cyan,
            FString::Printf(TEXT("%s  seen %d  node %d  grace %.1f  cool %.1f  steps %d"),
                *UEnum::GetValueAsString(State), bSeen, Node, FMath::Max(0.f, GraceSeconds-UnseenSeconds), Cooldown, StepCount));
    }
#endif
    if (!bDiscovered && bSeen)
    {
        bDiscovered = true;
        const EStitchesEncounter Before = State;
        OnDiscovered.Broadcast();
        if (State != Before || bEncounterPaused || !bDiscovered) { return; }
    }
    if (State == EStitchesEncounter::AwaitDiscovery && !bSeen) { return; }
    if (Safety <= 0 && FVector::Dist(View.Foot, GetActorLocation()) <= CatchDistance &&
        Traversable(GetActorLocation(), View.Foot))
    {
        State = EStitchesEncounter::Caught;
        Audio->Stop();
        SetActorTickEnabled(false);
        OnCaught.Broadcast();
        return;
    }
    if (bSeen)
    {
        State = EStitchesEncounter::Watched;
        UnseenSeconds = 0;
        if (bInTutorial && bDiscovered && !bLessonComplete && StepCount > 0)
        {
            bLessonComplete = true;
            OnTutorialComplete.Broadcast();
        }
        return;
    }
    if (State == EStitchesEncounter::Closing) { AdvanceClosing(View, Delta); return; }
    UnseenSeconds += Delta;
    if (UnseenSeconds < GraceSeconds || Safety > 0) { State = EStitchesEncounter::Grace; return; }
    if (Cooldown > 0) { State = EStitchesEncounter::Cooldown; return; }
    State = EStitchesEncounter::Choosing;
    TryStep(View);
}

