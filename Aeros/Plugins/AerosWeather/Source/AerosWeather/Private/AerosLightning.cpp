// Copyright Aeros. All Rights Reserved.

#include "AerosLightning.h"
#include "AerosWeatherSubsystem.h"
#include "AerosWeatherSettings.h"
#include "AerosCloudManager.h"
#include "AerosAssetUtils.h"
#include "AerosWeatherModule.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "Components/PointLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "AerosWeatherAudio.h"
#include "UObject/ConstructorHelpers.h"
#include "Async/Async.h"

struct FAerosThunderJob
{
	TFuture<std::vector<int16_t>> Samples;
};

// Unity build: helpers in a uniquely named namespace (see CLAUDE.md).
namespace AerosLightningInternal
{
	constexpr int32 MaxSegments = 700;

	FVector GroundBelow(const UWorld* World, const FVector& Loc)
	{
		if (!World) return Loc;
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(AerosLightningGround), false);
		if (World->LineTraceSingleByObjectType(Hit, FVector(Loc.X, Loc.Y, 2000000.0), FVector(Loc.X, Loc.Y, -2000000.0),
			FCollisionObjectQueryParams(ECC_WorldStatic), Params))
		{
			return Hit.ImpactPoint;
		}
		return FVector(Loc.X, Loc.Y, 0.0);
	}

	/** Fractal channel between A and B: iterative midpoint displacement perpendicular to AB.
	 *  Roughness ~0.15-0.25 gives the zig-zag tortuosity of real lightning at every scale. */
	void FractalPath(const FVector& A, const FVector& B, float Roughness, int32 Depth, FRandomStream& Rand, TArray<FVector>& Out)
	{
		const FVector Dir = (B - A).GetSafeNormal();
		FVector Side = FVector::CrossProduct(Dir, FVector::UpVector);
		if (Side.IsNearlyZero()) Side = FVector::CrossProduct(Dir, FVector::ForwardVector);
		Side.Normalize();
		const FVector Side2 = FVector::CrossProduct(Dir, Side);

		Out.Reset();
		Out.Add(A);
		Out.Add(B);
		float Amp = float((B - A).Size()) * Roughness;
		for (int32 D = 0; D < Depth; ++D)
		{
			TArray<FVector> Next;
			Next.Reserve(Out.Num() * 2);
			for (int32 K = 0; K + 1 < Out.Num(); ++K)
			{
				Next.Add(Out[K]);
				// Turn in the local leader frame, including steep and inverted forks.
				const FVector Tangent = (Out[K + 1] - Out[K]).GetSafeNormal();
				FVector U = FVector::CrossProduct(Tangent, Side2).GetSafeNormal();
				if (U.IsNearlyZero()) U = Side;
				const FVector V = FVector::CrossProduct(Tangent, U);
				const FVector Mid = (Out[K] + Out[K + 1]) * 0.5
					+ U * (Rand.FRandRange(-1.f, 1.f) * Amp) + V * (Rand.FRandRange(-1.f, 1.f) * Amp);
				Next.Add(Mid);
			}
			Next.Add(Out.Last());
			Out = MoveTemp(Next);
			Amp *= 0.55f;
		}
	}

	/** Engine cylinder (1 m tall, 1 m wide, centred pivot) stretched from A to B. */
	FTransform SegmentTransform(const FVector& A, const FVector& B, float WidthCm)
	{
		const FVector D = B - A;
		return FTransform(FRotationMatrix::MakeFromZ(D.GetSafeNormal()).Rotator(), (A + B) * 0.5,
			FVector(WidthCm / 100.f, WidthCm / 100.f, (FMath::Max(float(D.Size()), 1.f) + 0.32f * WidthCm) / 100.f));
	}
}

AAerosLightningFlash::AAerosLightningFlash()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	bReplicates = false;
	Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("Light"));
	RootComponent = Light;
	Light->SetIntensityUnits(ELightUnits::Candelas);
	Light->SetIntensity(0.f);
	Light->SetAttenuationRadius(2000000.f);
	Light->SetLightColor(FLinearColor(0.82f, 0.86f, 1.f));
	Light->SetCastShadows(false);
	Light->SetMobility(EComponentMobility::Movable);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> BoltMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	Bolt = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Bolt"));
	Bolt->SetupAttachment(RootComponent);
	Bolt->SetUsingAbsoluteLocation(true);
	Bolt->SetUsingAbsoluteRotation(true);
	Bolt->SetUsingAbsoluteScale(true);
	Bolt->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Bolt->SetCastShadow(false);
	Bolt->SetVisibility(false);
	Bolt->SetNumCustomDataFloats(1);
	if (BoltMesh.Succeeded()) Bolt->SetStaticMesh(BoltMesh.Object);
}

void AAerosLightningFlash::GrowBranch(const TArray<FVector>& Path, int32 Level, float Width, float StartArrival, float Speed,
	const FVector& Gravity, FRandomStream& Rand)
{
	using namespace AerosLightningInternal;
	static const float LevelGlow[] = { 1.f, 0.45f, 0.22f, 0.1f };
	const float Glow = LevelGlow[FMath::Min(Level, 3)];

	TArray<float> ArrivalAt;
	ArrivalAt.SetNum(Path.Num());
	ArrivalAt[0] = StartArrival;
	for (int32 K = 0; K + 1 < Path.Num(); ++K)
	{
		const float SegmentTime = float(FVector::Dist(Path[K], Path[K + 1])) / Speed;
		ArrivalAt[K + 1] = ArrivalAt[K] + SegmentTime * Rand.FRandRange(0.62f, 1.38f);
		if (Segments.Num() >= MaxSegments) return;
		FSegment S;
		S.A = Path[K];
		S.B = Path[K + 1];
		const float Progress = float(K + 1) / float(Path.Num() - 1);
		const float Taper = Level == 0 ? 1.f : 1.f - 0.87f * Progress * Progress;
		S.Width = Width * Taper * (Level == 0 ? 1.f : Rand.FRandRange(0.64f, 1.04f));
		S.Arrival = ArrivalAt[K + 1];
		S.Glow = Glow * Taper;
		S.Level = Level;
		Segments.Add(S);
	}
	if (Level >= 3) return;

	// Branches fork mostly from the upper part of a channel and die out (stepped leader)
	const float Chance = (Level == 0 ? 0.16f : 0.09f) * (Type == EAerosLightningType::PositiveCloudToGround ? 0.35f : 1.f);
	float Remaining = 0.f;
	for (int32 K = 0; K + 1 < Path.Num(); ++K) Remaining += float(FVector::Dist(Path[K], Path[K + 1]));
	float Walked = 0.f;
	for (int32 K = 1; K + 1 < Path.Num(); ++K)
	{
		Walked += float(FVector::Dist(Path[K - 1], Path[K]));
		const float Frac = Walked / FMath::Max(Remaining, 1.f);
		if (Frac > 0.85f || Rand.FRand() > Chance * (1.2f - Frac)) continue;

		const FVector Dir = (Path[K + 1] - Path[K]).GetSafeNormal();
		const float Vertical = Gravity.IsNearlyZero() ? 0.62f : 0.3f;
		FVector Lateral = FVector(Rand.FRandRange(-1.f, 1.f), Rand.FRandRange(-1.f, 1.f), Rand.FRandRange(-Vertical, Vertical));
		Lateral = (Lateral - Dir * FVector::DotProduct(Lateral, Dir)).GetSafeNormal();
		const float Fork = Rand.FRandRange(0.45f, 1.15f);
		const FVector ChildDir = (Dir * (1.25f - 0.6f * Fork) + Lateral * Fork + Gravity * 0.38f).GetSafeNormal();
		const float Length = FMath::Min((Remaining - Walked) * Rand.FRandRange(0.1f, 0.33f), Remaining * 0.17f) * FMath::Pow(0.65f, float(Level));
		if (Length < 3000.f) continue;

		TArray<FVector> Child;
		FractalPath(Path[K], Path[K] + ChildDir * Length, 0.22f, Level == 0 ? 5 : 4, Rand, Child);
		GrowBranch(Child, Level + 1, Width * 0.45f, ArrivalAt[K], Speed * Rand.FRandRange(0.8f, 1.f), Gravity, Rand);
	}
}

void AAerosLightningFlash::BuildChannel(const FVector& Start, const FVector& End, const FVector& ViewerLocation, FRandomStream& Rand)
{
	using namespace AerosLightningInternal;
	Segments.Reset();
	const bool bIntra = Type == EAerosLightningType::IntraCloud;
	ChannelBaseZ = bIntra ? FMath::Min(Start.Z, End.Z) : Start.Z;
	const float Roughness = Type == EAerosLightningType::PositiveCloudToGround ? 0.12f : (bIntra ? 0.2f : 0.17f);
	TArray<FVector> Main;
	FractalPath(Start, End, Roughness, 6, Rand, Main); // 64 segments
	// Bias the intra-cloud leader toward condensate without moving either
	// endpoint. Keep a fixed number of probes and the same random stream.
	if (bIntra && ParentId >= 0)
	{
		const auto* Weather = UAerosWeatherSubsystem::Get(this);
		if (const auto* Field = Weather ? Weather->GetCloudManager() : nullptr)
		{
			for (int32 I = 1; I + 1 < Main.Num(); ++I)
			{
				const FVector Chord = FMath::Lerp(Start, End, double(I) / (Main.Num() - 1));
				const FVector Probe = FMath::Lerp(Main[I], Chord, 0.52);
				const float Gain = Field->DisplayedDensity(Probe) - Field->DisplayedDensity(Main[I]);
				Main[I] = FMath::Lerp(Main[I], Probe, double(FMath::SmoothStep(0.06f, 0.58f, Gain)));
			}
		}
	}
	for (int32 I = 0; I < Main.Num(); I += 4) AcousticPath.Add(Main[I]);

	float Length = 0.f;
	for (int32 K = 0; K + 1 < Main.Num(); ++K) Length += float(FVector::Dist(Main[K], Main[K + 1]));
	const float Speed = Length / FMath::Max(LeaderDuration, 0.01f);
	const FVector Gravity = bIntra ? FVector::ZeroVector : FVector(0, 0, -1);
	GrowBranch(Main, 0, 1.f, 0.f, Speed, Gravity, Rand);
	// The trunk is emitted first. Align its final segment with the first
	// return stroke while retaining the fork delays and their causal order.
	const float TimeScale = LeaderDuration / FMath::Max(Segments[Main.Num() - 2].Arrival, 0.0001f);
	for (FSegment& S : Segments) S.Arrival *= TimeScale;

	// Width: physical channel is thin, but it must stay ~2 px wide on screen or it shimmers away
	const float Current = FMath::Sqrt(FMath::Max(Peak, 1.f) / 1.2e7f);
	for (FSegment& S : Segments)
	{
		const float DistCm = float(FVector::Dist((S.A + S.B) * 0.5, ViewerLocation));
		const float Physical = 120.f * Current * S.Width;
		S.Width = FMath::Max(Physical, DistCm * 0.00113f * FMath::Sqrt(S.Width));
	}
	Segments.Sort([](const FSegment& A, const FSegment& B) { return A.Arrival < B.Arrival; });
	NumShown = 0;
	bBranchesDimmed = false;
	bVisibleChannel = true;
	Bolt->ClearInstances();
	Bolt->SetVisibility(true);
}

void AAerosLightningFlash::RevealSegments()
{
	using namespace AerosLightningInternal;
	if (!bVisibleChannel || NumShown >= Segments.Num()) return;
	// The main channel completes at the return stroke. Later branches retain their own delays.
	const float Limit = Age;
	TArray<FTransform> Add;
	const int32 First = NumShown;
	while (NumShown < Segments.Num() && Segments[NumShown].Arrival <= Limit)
	{
		const FSegment& S = Segments[NumShown++];
		Add.Add(SegmentTransform(S.A - InitialEnd, S.B - InitialEnd, S.Width));
	}
	if (Add.Num() == 0) return;
	Bolt->AddInstances(Add, false, false);
	for (int32 K = 0; K < Add.Num(); ++K)
	{
		Bolt->SetCustomDataValue(First + K, 0, Segments[First + K].Glow, false);
	}
	Bolt->MarkRenderStateDirty();
}

float AAerosLightningFlash::StrokeBrightness(float T) const
{
	float B = 0.f;
	for (int32 K = 0; K < StrokeTimes.Num(); ++K)
	{
		// Hold a crossed peak for one rendered frame, even when the frame
		// took longer than the initial decay time.
		if (T >= StrokeTimes[K])
		{
			const float Elapsed = StrokeTimes[K] > PreviousAge ? 0.f : T - StrokeTimes[K];
			B += StrokeAmps[K] * FMath::Exp(-Elapsed / 0.034f);
		}
	}
	if (ContinuingCurrent > 0.f && T >= LeaderDuration)
	{
		B += T <= ContinuingUntil ? ContinuingCurrent : ContinuingCurrent * FMath::Exp(-(T - ContinuingUntil) / 0.06f);
	}
	return B;
}

float AAerosLightningFlash::GetBrightness() const
{
	if (Age < LeaderDuration) return Type == EAerosLightningType::IntraCloud ? StrokeBrightness(Age) : 0.1f; // faint stepped leader
	return StrokeBrightness(Age);
}

void AAerosLightningFlash::Fire(const FAerosLightningStrike& Strike, const FVector& ViewerLocation)
{
	using namespace AerosLightningInternal;
	FVector Ground = GroundBelow(GetWorld(), Strike.Location);
	if (const auto* Sub = UAerosWeatherSubsystem::Get(this))
		Ground.Z = FMath::Max(Ground.Z, double(Sub->GetSimulationSettings().SeaLevelZ));
	FRandomStream Rand(int32(uint32(Strike.Sequence) * 2654435761u));
	const float Roll = Rand.FRand();
	Type = !Strike.bCloudToGround ? EAerosLightningType::IntraCloud
		: (Roll < 0.1f ? EAerosLightningType::PositiveCloudToGround : EAerosLightningType::NegativeCloudToGround);

	float CurrentKA = Strike.PeakCurrent;
	FVector Start = Ground, End = Ground, LightPos;
	StrokeTimes.Reset();
	StrokeAmps.Reset();
	ContinuingCurrent = 0.f;
	FlashWeight = 1.f;
	bool bChannel = true;

	switch (Type)
	{
	case EAerosLightningType::NegativeCloudToGround:
	{
		// From just above the cloud base, a few km of tortuous channel; 1-8 return strokes
		Start = Ground + FVector(Rand.FRandRange(-150000.f, 150000.f), Rand.FRandRange(-150000.f, 150000.f), Rand.FRandRange(150000.f, 260000.f));
		if (const UAerosWeatherSubsystem* Weather = UAerosWeatherSubsystem::Get(this))
		{
			const FAerosWeatherSample Local = Weather->GetWeatherAtLocation(Start);
			if (Local.CloudCover > 0.2f && Local.CloudBase > 0.f)
				Start.Z = Ground.Z + FMath::Clamp(Local.CloudBase + 260.f, 500.f, 4200.f) * 100.0;
		}
		LeaderDuration = Rand.FRandRange(0.03f, 0.06f);
		const int32 Strokes = 1 + FMath::Min(7, int32(-FMath::Loge(FMath::Max(1.f - Rand.FRand(), 0.001f)) * 2.2f));
		float T = LeaderDuration;
		for (int32 K = 0; K < Strokes; ++K)
		{
			StrokeTimes.Add(T);
			StrokeAmps.Add(K == 0 ? 1.f : Rand.FRandRange(0.45f, 0.9f));
			T += Rand.FRandRange(0.035f, 0.12f);
		}
		if (Rand.FRand() < 0.35f)
		{
			ContinuingCurrent = 0.22f;
			ContinuingUntil = StrokeTimes.Last() + Rand.FRandRange(0.08f, 0.25f);
		}
		break;
	}
	case EAerosLightningType::PositiveCloudToGround:
	{
		// From the anvil, far from the core: long slanted channel, one huge stroke, long continuing current
		CurrentKA *= 2.5f;
		const float Angle = Rand.FRandRange(0.f, 2.f * PI);
		const float Reach = Rand.FRandRange(600000.f, 1500000.f);
		Start = Ground + FVector(FMath::Cos(Angle) * Reach, FMath::Sin(Angle) * Reach, Rand.FRandRange(700000.f, 1000000.f));
		LeaderDuration = Rand.FRandRange(0.06f, 0.1f);
		StrokeTimes.Add(LeaderDuration);
		StrokeAmps.Add(1.6f);
		ContinuingCurrent = 0.6f;
		ContinuingUntil = LeaderDuration + Rand.FRandRange(0.2f, 0.5f);
		break;
	}
	case EAerosLightningType::IntraCloud:
	{
		// Mostly hidden inside the cloud (only the cloud glows); sometimes a slow "anvil crawler"
		FlashWeight = 0.6f;
		CurrentKA *= 0.6f;
		bChannel = Rand.FRand() < 0.45f;
		const float Angle = Rand.FRandRange(0.f, 2.f * PI);
		const float Reach = Rand.FRandRange(600000.f, 1800000.f);
		Start = Ground + FVector(0, 0, Rand.FRandRange(250000.f, 400000.f));
		End = Start + FVector(FMath::Cos(Angle) * Reach, FMath::Sin(Angle) * Reach, Rand.FRandRange(-50000.f, 80000.f));
		LeaderDuration = Rand.FRandRange(0.25f, 0.6f);
		const int32 Pulses = Rand.RandRange(3, 6);
		for (int32 K = 0; K < Pulses; ++K)
		{
			StrokeTimes.Add(LeaderDuration * Rand.FRandRange(0.1f, 1.3f));
			StrokeAmps.Add(Rand.FRandRange(0.3f, 0.7f));
		}
		StrokeTimes.Sort();
		if (!bChannel) Start.Z = Ground.Z + Rand.FRandRange(500000.f, 700000.f);
		break;
	}
	}

	// Resolve against the displayed parent only. Volcanic and standalone
	// test flashes have no parent and retain their original channel.
	ParentId = Strike.StormId;
	const bool bInCloud = Type == EAerosLightningType::IntraCloud;
	if (ParentId >= 0)
	{
		const auto* Weather = UAerosWeatherSubsystem::Get(this);
		const auto* Parent = Weather ? Weather->DisplayedStorm(ParentId) : nullptr;
		const auto* Clouds = Weather ? Weather->GetCloudManager() : nullptr;
		const bool bPositive = Type == EAerosLightningType::PositiveCloudToGround;
		const bool bCrawler = bInCloud && bChannel && Parent && Parent->Anvil > 0.55f && Rand.FRand() < 0.55f;
		const float Fraction = bInCloud ? (bCrawler ? 0.77f : 0.41f) : (bPositive ? 0.82f : 0.045f);
		FVector Source = Start;
		const bool bFound = Parent && Clouds && Clouds->FindStormPoint(*Parent, Ground, Fraction,
			bPositive ? Rand.FRandRange(6.f, 13.f) : 0.f, Source);
		if (bFound)
		{
			Start = Source;
			if (bInCloud && bChannel)
			{
				FVector Target = End;
				bChannel = Clouds->FindStormPoint(*Parent, End, bCrawler ? 0.81f : 0.72f, bCrawler ? 11.f : 6.f, Target)
					&& FVector::Dist(Start, Target) > 50000.;
				if (bChannel) End = Target;
			}
			else if (!bInCloud && Start.Z <= Ground.Z + 5000.) bChannel = false;
		}
		else
		{
			// A grid swap, distant parent or a dying cell can leave no solid
			// candidate. Keep thunder and diffuse illumination, never a floating bolt.
			bChannel = false;
			if (Parent)
			{
				Start = Parent->UpdraftLocation;
				Start.Z = (Weather->GetWeatherAtLocation(Start).Elevation + Parent->LCL + 600.f) * 100.;
			}
		}
		if (Parent) ParentOrigin = Parent->UpdraftLocation;
	}
	InitialStart = Start;
	InitialEnd = End;
	bHasChannel = bChannel;
	Bolt->SetWorldTransform(FTransform(End));
	if (FParse::Param(FCommandLine::Get(), TEXT("AerosTraceAnchors")))
		UE_LOG(LogTemp, Display, TEXT("Aeros attach flash parent=%d type=%d channel=%d start=%.0f end=%.0f"), ParentId, int32(Type), int32(bChannel), Start.Z, End.Z);

	EndTime = FMath::Max(StrokeTimes.Num() > 0 ? StrokeTimes.Last() + 0.25f : 0.3f, ContinuingCurrent > 0.f ? ContinuingUntil + 0.3f : 0.f);
	// Light on the ground and objects (the clouds have their own local glow in the renderer). At 1e5 cd
	// per kA the whole landscape out to 20 km turned brighter than the lit clouds at night, a flat grey
	// day; the clouds round the channel must stay the brightest thing.
	Peak = CurrentKA * (Type == EAerosLightningType::IntraCloud ? 1.2e4f : 3.0e4f);
	BaseIntensity = 25.f + 1.2f * CurrentKA;
	LightPos = bChannel ? (Start + End) * 0.5 : Start;
	SetActorLocation(LightPos);
	CloudLightPos = bChannel ? FMath::Lerp(Start, End, Type == EAerosLightningType::IntraCloud ? 0.5 : 0.1) : Start;
	PreviousAge = 0.f;
	AcousticPath.Reset();
	ThunderJob.Reset();
	Age = 0.f;
	Segments.Reset();
	bVisibleChannel = false;

	const UAerosWeatherSettings* Settings = UAerosWeatherSettings::Get();
	if (UNiagaraSystem* BoltSystem = Settings->LightningSystem.LoadSynchronous(); BoltSystem && Strike.bCloudToGround && bChannel)
	{
		if (UNiagaraComponent* NC = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, BoltSystem, Ground))
		{
			ChannelFX = NC;
			NC->SetVariableVec3(TEXT("Start"), Start);
			NC->SetVariableVec3(TEXT("End"), Ground);
		}
	}
	else if (Settings->bUseFallbackVisuals && bChannel)
	{
		if (!BoltMID)
		{
			UMaterialInterface* Mat = Aeros::LoadOptional(TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/AerosWeather/Materials/M_AerosLightning.M_AerosLightning"))));
			if (!Mat) Mat = Aeros::LoadOptional(TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/AerosWeather/Materials/M_AerosEmissive.M_AerosEmissive"))));
			if (Mat) Bolt->SetMaterial(0, Mat);
			BoltMID = Bolt->CreateDynamicMaterialInstance(0);
			if (BoltMID) BoltMID->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.75f, 0.82f, 1.f));
		}
		BuildChannel(Start, End, ViewerLocation, Rand);
	}

	UE_LOG(LogAeros, Verbose, TEXT("Aeros lightning: type %d, %.1f kA, %.1f km from viewer, %d segments"), int32(Type), CurrentKA,
		FVector::Dist2D(Ground, ViewerLocation) * 1e-5, Segments.Num());

	// Freeze the emitted wavefront in world space, independently of storm movement.
	if (AcousticPath.IsEmpty())
	{
		AcousticPath.Add(Start);
		if (bChannel) AcousticPath.Add(End);
	}
	ThunderSeed = uint32(Strike.Sequence) * 2654435761u;
	ThunderCurrent = CurrentKA;
	bThunderPlayed = !GetWorld()->AllowAudioPlayback() ||
		(!Settings->bProceduralWeatherAudio && Settings->ThunderSound.IsNull());
	const float Limit = Aeros::Thunder::Travel(Settings->LightningVisualRangeKm * 1000.f + 15000.f);
	SetLifeSpan(bThunderPlayed ? EndTime + 0.25f : Limit + 1.f);
}

void AAerosLightningFlash::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	PreviousAge = Age;
	Age += DeltaSeconds;
	// One transform for the entire branched discharge. The origin is at the
	// ground hit, so return strokes cannot slide across the terrain.
	if (ParentId >= 0 && Age <= EndTime && bHasChannel)
	{
		const auto* Weather = UAerosWeatherSubsystem::Get(this);
		const auto* Parent = Weather ? Weather->DisplayedStorm(ParentId) : nullptr;
		const auto* Clouds = Weather ? Weather->GetCloudManager() : nullptr;
		const bool bInCloud = Type == EAerosLightningType::IntraCloud;
		const FVector Shift = Parent ? Parent->UpdraftLocation - ParentOrigin : FVector::ZeroVector;
		const FVector Start = InitialStart + Shift;
		const FVector End = bInCloud ? InitialEnd + Shift : InitialEnd;
		if (!Parent || !Parent->IsActive() || !Clouds || Clouds->DisplayedDensity(Start) < 0.38f ||
			(bInCloud && Clouds->DisplayedDensity(End) < 0.38f))
		{
			bHasChannel = bVisibleChannel = false;
			Bolt->SetVisibility(false);
			if (ChannelFX.IsValid()) ChannelFX->DeactivateImmediate();
		}
		else
		{
			const FVector From = InitialStart - InitialEnd, To = Start - End;
			const FQuat Rotation = FQuat::FindBetweenNormals(From.GetSafeNormal(), To.GetSafeNormal());
			Bolt->SetWorldTransform(FTransform(Rotation, End, FVector(To.Size() / FMath::Max(From.Size(), 1.0))));
			SetActorLocation((Start + End) * 0.5);
			CloudLightPos = FMath::Lerp(Start, End, bInCloud ? 0.5 : 0.1);
			if (ChannelFX.IsValid()) ChannelFX->SetVariableVec3(TEXT("Start"), Start);
		}
	}

	const float B = GetBrightness();
	Light->SetIntensity(Peak * FMath::Min(B, 1.6f));

	if (bVisibleChannel)
	{
		RevealSegments();
		// Each fork brightens when the front arrives, then loses current.
		// Stop touching the instance buffer once the last fork has faded.
		if (!bBranchesDimmed && NumShown > 0)
		{
			bool bDirty = false;
			const float FirstPulse = StrokeTimes.Num() ? StrokeTimes[0] : LeaderDuration;
			for (int32 K = 0; K < NumShown; ++K)
			{
				const FSegment& S = Segments[K];
				if (!S.Level) continue;
				const float FadeAt = FMath::Max(FirstPulse, S.Arrival);
				const float Duration = 0.115f / S.Level;
				if (PreviousAge > FadeAt + Duration) continue;
				const float Rise = 0.28f + 0.72f * FMath::SmoothStep(0.f, 0.014f, Age - S.Arrival);
				const float Fade = 1.f - 0.93f * FMath::SmoothStep(0.f, Duration, Age - FadeAt);
				Bolt->SetCustomDataValue(K, 0, S.Glow * Rise * Fade, false);
				bDirty = true;
			}
			bBranchesDimmed = NumShown == Segments.Num() && Age > FMath::Max(FirstPulse, Segments.Last().Arrival) + 0.115f;
			if (bDirty) Bolt->MarkRenderStateDirty();
		}
		// Translucent meshes draw over the clouds (no depth test against them): seen from above the
		// storm, the channel showed through the anvil. Fade it when the viewer is more than 1 km above
		// the cloud base and near the storm; from the side and far away it stays visible under the base.
		float Hide = 0.f;
		if (const UAerosWeatherSubsystem* ViewSub = UAerosWeatherSubsystem::Get(this))
		{
			const FVector Viewer = ViewSub->GetViewerLocation();
			const float AboveKm = float(Viewer.Z - ChannelBaseZ) * 1e-5f;
			const float NearKm = float(FVector::Dist2D(Viewer, GetActorLocation())) * 1e-5f;
			Hide = FMath::Clamp(AboveKm - 1.f, 0.f, 1.f) * (1.f - FMath::SmoothStep(15.f, 25.f, NearKm));
		}
		if (BoltMID) BoltMID->SetScalarParameterValue(TEXT("Intensity"), BaseIntensity * B * (1.f - Hide));
		if (Age > EndTime && B < 0.01f)
		{
			bVisibleChannel = false;
			Bolt->SetVisibility(false);
		}
	}

	// Light up the clouds / screen, stroke by stroke
	if (Age <= EndTime + 0.2f)
	{
		if (UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this))
		{
			if (UAerosCloudManager* Clouds = Sub->GetCloudManager())
			{
				const float DistKm = float(FVector::Dist2D(GetActorLocation(), Sub->GetViewerLocation())) * 1e-5f;
				const float Energy = FlashWeight * FMath::Min(B, 1.f) * FMath::Clamp(1.f - DistKm / 30.f, 0.f, 1.f);
				if (bHasChannel && bVisibleChannel && NumShown > 0 && Energy > 0.f)
				{
					// Follow the lit geometry in the same moving frame as the mesh.
					// Three bounded emitters share the flash's original energy.
					const FTransform Frame = Bolt->GetComponentTransform();
					const FSegment& Tip = Segments[NumShown - 1];
					const FVector Front = Frame.TransformPosition(Tip.B - InitialEnd);
					FVector Sum = FVector::ZeroVector;
					float Mass = 0.f;
					for (int32 J = NumShown - 1; J >= 0 && J >= NumShown - 64; --J)
					{
						const FSegment& S = Segments[J];
						if (Age - S.Arrival > 0.12f) break;
						if (!S.Level) continue;
						const float W = S.Glow * (1.f - FMath::SmoothStep(0.f, 0.12f, Age - S.Arrival));
						Sum += (S.B - InitialEnd) * W;
						Mass += W;
					}
					const float Fork = 0.22f * FMath::Min(Mass, 1.f);
					const float Head = (Type == EAerosLightningType::IntraCloud ? 0.42f : 0.16f)
						* (1.f - FMath::SmoothStep(0.f, 0.085f, Age - Tip.Arrival));
					Clouds->ReportLightningFlash(Energy * (1.f - Fork - Head), CloudLightPos);
					if (Head > 0.f) Clouds->ReportLightningFlash(Head * Energy, Front);
					if (Fork > 0.f) Clouds->ReportLightningFlash(Fork * Energy, Frame.TransformPosition(Sum / Mass));
				}
				else if (bHasChannel && Type == EAerosLightningType::IntraCloud && FVector::DistSquared(InitialEnd, InitialStart) > 1.e10)
				{
					// The entire intra-cloud channel translates with its parent. Keep total energy constant.
					const FVector Offset = (InitialEnd - InitialStart) * 0.38;
					const float Propagation = FMath::Clamp(Age / FMath::Max(LeaderDuration, 0.075f), 0.f, 1.f);
					Clouds->ReportLightningFlash(0.46f * Energy, CloudLightPos);
					Clouds->ReportLightningFlash((0.42f - 0.27f * Propagation) * Energy, CloudLightPos - Offset);
					Clouds->ReportLightningFlash((0.12f + 0.27f * Propagation) * Energy, CloudLightPos + Offset);
				}
				else
				{
					Clouds->ReportLightningFlash(Energy, CloudLightPos);
				}
			}
		}
	}

	if (!bThunderPlayed)
	{
		const auto* Sub = UAerosWeatherSubsystem::Get(this);
		if (!Sub) return;
		const auto* Settings = UAerosWeatherSettings::Get();
		const float FirstStroke = StrokeTimes.IsEmpty() ? 0.f : StrokeTimes[0];
		if (!ThunderJob)
		{
			const FVector Listener = Sub->GetViewerLocation();
			ThunderSource = AcousticPath[0];
			double Best = FVector::DistSquared(Listener, ThunderSource);
			for (int32 I = 1; I < AcousticPath.Num(); ++I)
			{
				const FVector P = FMath::ClosestPointOnSegment(Listener, AcousticPath[I - 1], AcousticPath[I]);
				const double D = FVector::DistSquared(Listener, P);
				if (D < Best) { Best = D; ThunderSource = P; }
			}
			const float Metres = float(FMath::Sqrt(Best) * 0.01);
			ThunderDelay = FirstStroke + Aeros::Thunder::Travel(Metres);
			if (Age + 0.12f < ThunderDelay) return;
			ThunderVolume = FMath::Clamp(FMath::Sqrt(FMath::Max(ThunderCurrent, 1.f) / 30.f)
				/ (1.f + Metres / 3200.f), 0.f, 1.15f);
			if (!Settings->ThunderSound.IsNull() && Age < ThunderDelay) return;
			if (USoundBase* Snd = Settings->ThunderSound.LoadSynchronous())
			{
				UGameplayStatics::PlaySoundAtLocation(this, Snd, ThunderSource, ThunderVolume);
				bThunderPlayed = true;
			}
			else if (Settings->bProceduralWeatherAudio)
			{
				Aeros::Thunder::FChannel Data;
				Data.Seed = ThunderSeed;
				Data.InCloud = Type == EAerosLightningType::IntraCloud;
				// One visibility query per arrival, clear of the impact surface itself.
				const FVector Ray = ThunderSource - Listener;
				if (Metres > 60.f)
				{
					FHitResult Hit;
					const FCollisionQueryParams Params(SCENE_QUERY_STAT(AerosThunderOcclusion), false, this);
					Data.Occluded = GetWorld()->LineTraceSingleByObjectType(Hit, Listener,
						ThunderSource - Ray.GetSafeNormal() * 1500.0, FCollisionObjectQueryParams(ECC_WorldStatic), Params);
					if (Data.Occluded) ThunderVolume *= 0.56f;
					// Image source for the early ground return near the receiver.
					if (GetWorld()->LineTraceSingleByObjectType(Hit, Listener, Listener - FVector(0,0,50000),
						FCollisionObjectQueryParams(ECC_WorldStatic), Params))
					{
						const FVector Mirror = Listener - 2.0 * Hit.ImpactNormal * FVector::DotProduct(Listener - Hit.ImpactPoint, Hit.ImpactNormal);
						const float Extra = float(FVector::Dist(Mirror, ThunderSource) * 0.01) - Metres;
						Data.Reflection = FMath::Clamp(Aeros::Thunder::Travel(Extra), 0.f, 1.5f);
					}
				}
				Data.Metres.push_back(Metres);
				for (const FVector& P : AcousticPath) Data.Metres.push_back(float(FVector::Dist(P, Listener) * 0.01));
				for (int32 I = 0; I < StrokeTimes.Num(); ++I)
				{
					Data.Strokes.push_back(StrokeTimes[I] - FirstStroke);
					Data.Amplitudes.push_back(StrokeAmps[I]);
				}
				ThunderJob = MakeShared<FAerosThunderJob>();
				ThunderJob->Samples = Async(EAsyncExecution::ThreadPool, [Data = MoveTemp(Data)]()
				{
					return Aeros::Thunder::Render(Data);
				});
			}
			else bThunderPlayed = true;
		}
		if (ThunderJob && Age >= ThunderDelay && ThunderJob->Samples.IsReady())
		{
			Aeros::WeatherAudio::PlayThunder(this, ThunderSource, ThunderVolume, ThunderJob->Samples.Get());
			ThunderJob.Reset();
			bThunderPlayed = true;
		}
		if (bThunderPlayed)
		{
			SetLifeSpan(FMath::Max(0.25f, EndTime + 0.25f - Age));
			UE_LOG(LogAeros, Verbose, TEXT("Thunder arrival %.3fs expected %.3fs"), Age, ThunderDelay);

		}
	}
}
