#include "VRChairMemory.h"

#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"
#include "VRHingedDoor.h"
#include "VRSeat.h"

namespace
{
const FName ImageParameter(TEXT("TextImage"));
const FName FadeParameter(TEXT("Fade"));
const FName DissolveParameter(TEXT("Dissolve"));
const FVector ArtCenter(0., 0., 15.);

float Smooth(float Value)
{
    const float X = FMath::Clamp(Value, 0.f, 1.f);
    return X * X * (3.f - 2.f * X);
}
}

AVRChairMemory::AVRChairMemory()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Projection")));
    Recording = CreateDefaultSubobject<UAudioComponent>(TEXT("Recording"));
    Recording->SetupAttachment(RootComponent);
    Recording->bAutoActivate = false;
    Recording->bOverrideAttenuation = true;
    // The recording is already gated by the seat. Keep directional audio without
    // allowing the listener's pre-seat position to cull it as the camera relocates.
    Recording->AttenuationOverrides.bAttenuate = false;
    Recording->AttenuationOverrides.bSpatialize = true;

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    ArtPlane = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StitchArtwork"));
    SubtitlePlane = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Subtitle"));
    for (UStaticMeshComponent* Layer : {ArtPlane.Get(), SubtitlePlane.Get()})
    {
        Layer->SetupAttachment(RootComponent);
        Layer->SetStaticMesh(Plane.Object);
        Layer->SetRelativeRotation(FRotator(0., 90., 90.));
        Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Layer->SetCanEverAffectNavigation(false);
        Layer->SetCastShadow(false);
        Layer->SetVisibility(false);
    }
    ArtPlane->SetRelativeLocation(ArtCenter);
    ArtPlane->SetRelativeScale3D(FVector(.84, .56, 1.));
    SubtitlePlane->SetRelativeLocation(FVector(-8., 0., -23.));
    SubtitlePlane->SetRelativeScale3D(FVector(1.08, .27, 1.));
}

void AVRChairMemory::BeginPlay()
{
    Super::BeginPlay();
    if (!Seat || !Voice || !CardMaterial || Cues.IsEmpty())
    {
        SetActorTickEnabled(false);
        UE_LOG(LogTemp, Warning, TEXT("%s is missing its seat, recording, or presentation."), *GetName());
        return;
    }
    Duration = Voice->GetDuration();
    Recording->SetSound(Voice);
    Recording->OnAudioFinished.AddDynamic(this, &AVRChairMemory::RecordingFinished);
    ArtPlane->SetMaterial(0, CardMaterial);
    SubtitlePlane->SetMaterial(0, CardMaterial);
    ArtMID = ArtPlane->CreateDynamicMaterialInstance(0);
    SubtitleMID = SubtitlePlane->CreateDynamicMaterialInstance(0);
    if (FloatMaterial)
    {
        for (const FChairMemoryProp& Prop : FloatingProps)
        {
            UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
            Mesh->SetupAttachment(RootComponent);
            Mesh->SetStaticMesh(Prop.Mesh);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetCanEverAffectNavigation(false);
            Mesh->SetCastShadow(false);
            Mesh->SetVisibility(false);
            Mesh->RegisterComponent();
            UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(FloatMaterial, this);
            for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
            {
                Mesh->SetMaterial(Slot, MID);
            }
            PropMeshes.Add(Mesh);
            PropMaterials.Add(MID);
        }
    }
    if (EchoLight)
    {
        EchoLight->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        OriginalIntensity = EchoLight->GetLightComponent()->Intensity;
        OriginalColor = EchoLight->GetLightComponent()->GetLightColor();
    }
    if (ExitDoor)
    {
        ExitDoor->SetStoryLocked(true);
    }
}

void AVRChairMemory::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Recording->OnAudioFinished.RemoveDynamic(this, &AVRChairMemory::RecordingFinished);
    HidePresentation();
    Super::EndPlay(EndPlayReason);
}

void AVRChairMemory::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    if (bComplete || !IsValid(Seat))
    {
        return;
    }
    if (bEnding)
    {
        UpdateEnding(DeltaTime);
        return;
    }
    const bool bOccupied = Seat->IsOccupied();
    if (bListening != bOccupied)
    {
        bListening = bOccupied;
        if (!bStarted)
        {
            bStarted = true;
            Recording->Play();
        }
        else
        {
            Recording->SetPaused(!bListening);
        }
        if (!bListening)
        {
            HidePresentation();
        }
    }
    if (!bListening)
    {
        return;
    }

    PlaybackSeconds += DeltaTime;
    if (PlaybackSeconds >= Duration + .35f)
    {
        // The story still completes on systems where the audio device is disabled.
        StartEnding();
        return;
    }
    Present();
}

void AVRChairMemory::RecordingFinished()
{
    if (bListening && PlaybackSeconds >= Duration - .5f)
    {
        StartEnding();
    }
}

void AVRChairMemory::StartEnding()
{
    bEnding = true;
    bListening = false;
    Recording->Stop();
    SubtitlePlane->SetVisibility(false);
    ArtPlane->SetVisibility(false);
    EndingLightStart = IsValid(EchoLight) ? EchoLight->GetLightComponent()->Intensity : 0.f;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(VRMemoryDrop), false, this);
    for (int32 Index = 0; Index < PropMeshes.Num(); ++Index)
    {
        UStaticMeshComponent& Mesh = *PropMeshes[Index];
        const FVector Center = Mesh.Bounds.Origin;
        FHitResult Hit;
        const bool bFoundFloor = GetWorld()->LineTraceSingleByChannel(Hit, Center, Center - FVector(0., 0., 230.), ECC_Visibility, Query);
        const double FloorZ = bFoundFloor ? Hit.ImpactPoint.Z : GetActorLocation().Z - 108.;
        Drops.Add({Center, Mesh.GetComponentRotation(), FMath::Min(Center.Z, FloorZ + FloatingProps[Index].Width * .26f)});
    }
}

void AVRChairMemory::UpdateEnding(float DeltaTime)
{
    EndingSeconds += DeltaTime;
    if (IsValid(EchoLight))
    {
        EchoLight->GetLightComponent()->SetIntensity(FMath::Lerp(EndingLightStart, OriginalIntensity * .42f,
            Smooth(EndingSeconds / .53f)));
    }
    if (EndingSeconds < .18f)
    {
        return;
    }
    const double Time = EndingSeconds - .18;
    for (int32 Index = 0; Index < Drops.Num(); ++Index)
    {
        UStaticMeshComponent& Mesh = *PropMeshes[Index];
        FDrop& Drop = Drops[Index];
        const UStaticMesh* Asset = Mesh.GetStaticMesh();
        if (!Asset || !Mesh.IsVisible())
        {
            continue;
        }
        FVector Center = Drop.Center;
        Center.Z = FMath::Max(Drop.GroundZ, Center.Z - 490. * Time * Time);
        const FRotator Spin = Drop.Rotation + FRotator(Time * 84., Time * (Index % 2 ? -43. : 48.), Time * 58.);
        if (!Drop.bLanded)
        {
            Mesh.SetWorldRotation(Spin);
            Mesh.SetWorldLocation(Center - Mesh.GetComponentTransform().TransformVector(Asset->GetBoundingBox().GetCenter()));
            if (Center.Z <= Drop.GroundZ + .1)
            {
                Drop.bLanded = true;
                if (DropSound)
                {
                    UGameplayStatics::PlaySoundAtLocation(this, DropSound, Center, .29f, .83f + .14f * Index);
                }
            }
        }
        PropMaterials[Index]->SetScalarParameterValue(FadeParameter, .72f * Smooth((1.45f - EndingSeconds) / .60f));
    }
    if (EndingSeconds >= 1.45f)
    {
        CompleteMemory();
    }
}

void AVRChairMemory::CompleteMemory()
{
    bComplete = true;
    bListening = false;
    bEnding = false;
    HidePresentation();
    if (IsValid(ExitDoor))
    {
        ExitDoor->UnlockDoor();
    }
    SetActorTickEnabled(false);
}

void AVRChairMemory::Present()
{
    const FChairMemoryCue* Frame = &Cues[0];
    const FChairMemoryCue* Caption = nullptr;
    for (const FChairMemoryCue& Cue : Cues)
    {
        if (Cue.Start <= PlaybackSeconds)
        {
            Frame = &Cue;
            if (Cue.End > PlaybackSeconds)
            {
                Caption = &Cue;
            }
        }
    }
    const float SceneFade = Smooth(PlaybackSeconds / 1.2f) * Smooth((Duration - PlaybackSeconds) / 1.3f);
    const float Beat = Smooth((PlaybackSeconds - Frame->Start) / .7f);
    ArtPlane->SetVisibility(true);
    ArtPlane->SetRelativeLocation(ArtCenter + FVector(0., 0., FMath::Sin(PlaybackSeconds * 1.8f) * 2.2f));
    ArtPlane->SetRelativeScale3D(FVector(.84, .56, 1.) * (.975f + .025f * Beat));
    ArtMID->SetTextureParameterValue(ImageParameter, Frame->Artwork);
    ArtMID->SetScalarParameterValue(FadeParameter, SceneFade * (.46f + .27f * Beat));
    PresentFloatingProps(Smooth(PlaybackSeconds / 1.2f));

    SubtitlePlane->SetVisibility(Caption != nullptr);
    if (Caption)
    {
        const float Ending = 1.f - Smooth((Caption->End - PlaybackSeconds) / .45f);
        SubtitleMID->SetTextureParameterValue(ImageParameter, Caption->Subtitle);
        SubtitleMID->SetScalarParameterValue(FadeParameter, Smooth((PlaybackSeconds - Caption->Start) / .25f));
        SubtitleMID->SetScalarParameterValue(DissolveParameter, Ending);
    }
    if (IsValid(EchoLight))
    {
        ULightComponent* Light = EchoLight->GetLightComponent();
        Light->SetIntensity(OriginalIntensity * (1.f + .30f * SceneFade));
        Light->SetLightColor(FMath::Lerp(OriginalColor, FLinearColor(1.f, .59f, .37f), SceneFade * .55f));
    }
}

void AVRChairMemory::PresentFloatingProps(float SceneFade)
{
    for (int32 Index = 0; Index < PropMeshes.Num(); ++Index)
    {
        const FChairMemoryProp& Prop = FloatingProps[Index];
        UStaticMeshComponent& Mesh = *PropMeshes[Index];
        const float Time = PlaybackSeconds - Prop.Appears;
        Mesh.SetVisibility(Time >= 0.f && Prop.Mesh != nullptr);
        if (Time < 0.f || !Prop.Mesh)
        {
            continue;
        }
        const float Seed = Index * 2.17f;
        const float Drift = Smooth(Time / 3.4f);
        const FVector Orbit(FMath::Sin(Time * .57f + Seed) * 13., FMath::Sin(Time * .69f - Seed) * 17.,
            FMath::Cos(Time * .84f + Seed) * 12.);
        const FRotator Tilt(23.f * FMath::Sin(Time * .63f + Seed), Seed * 43.f + Time * (Index % 2 ? -15.f : 13.f),
            29.f * FMath::Sin(Time * .39f + Seed));
        const FBox Bounds = Prop.Mesh->GetBoundingBox();
        const double Scale = Prop.Width / FMath::Max(1., Bounds.GetSize().GetMax());
        const FVector Position = Prop.Offset + Drift * (Orbit + FVector(0., 0., 15.)) - Tilt.RotateVector(Bounds.GetCenter() * Scale);
        Mesh.SetRelativeTransform(FTransform(Tilt, Position, FVector(Scale)));
        PropMaterials[Index]->SetScalarParameterValue(FadeParameter, Drift * SceneFade * (.72f + .16f * FMath::Sin(Time * 1.31f + Seed)));
    }
}

void AVRChairMemory::HidePresentation()
{
    ArtPlane->SetVisibility(false);
    SubtitlePlane->SetVisibility(false);
    for (UStaticMeshComponent* Mesh : PropMeshes)
    {
        Mesh->SetVisibility(false);
    }
    if (bStarted && !bComplete && IsValid(EchoLight))
    {
        EchoLight->GetLightComponent()->SetIntensity(OriginalIntensity);
        EchoLight->GetLightComponent()->SetLightColor(OriginalColor);
    }
}
