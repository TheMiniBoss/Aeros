// Copyright Aeros. All Rights Reserved.

#include "AerosDemoPawn.h"
#include "AerosDemoHUD.h"
#include "AerosPauseInput.h"
#include "AerosDemoGameMode.h"
#include "AerosWeatherSubsystem.h"
#include "AerosWeatherRadar.h"
#include "AerosWeatherLibrary.h"
#include "AerosPrecipitationComponent.h"
#include "AerosTornado.h"
#include "AerosVolcano.h"
#include "AerosWaterSurfaceComponent.h"
#include "AerosDemoTerrain.h"
#include "AerosLightning.h"
#include "AerosCloudManager.h"
#include "Camera/CameraComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/FloatingPawnMovement.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "InputCoreTypes.h"
#include "EngineUtils.h"
#include "UnrealClient.h"
#include "Misc/CommandLine.h"
#include "ShaderCompiler.h"
#include "Misc/Paths.h"

namespace AerosDemoPawnInternal
{
	/** Shaders still compiling (uncooked game / editor): the tour waits, or its screenshots show default materials. */
	int32 PendingShaderJobs()
	{
		return GShaderCompilingManager ? GShaderCompilingManager->GetNumRemainingJobs() : 0;
	}
}

AAerosDemoPawn::AAerosDemoPawn()
{
	PrimaryActorTick.bCanEverTick = true;

	Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	Collision->InitSphereRadius(35.f);
	Collision->SetCollisionProfileName(TEXT("Pawn"));
	RootComponent = Collision;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(RootComponent);
	Camera->bUsePawnControlRotation = true;

	Precipitation = CreateDefaultSubobject<UAerosPrecipitationComponent>(TEXT("Precipitation"));
	Precipitation->SetupAttachment(Camera);

	WaterSurface = CreateDefaultSubobject<UAerosWaterSurfaceComponent>(TEXT("WaterSurface"));
	WaterSurface->SetupAttachment(RootComponent);

	Movement = CreateDefaultSubobject<UFloatingPawnMovement>(TEXT("Movement"));
	Movement->UpdatedComponent = Collision;
	Movement->MaxSpeed = BaseSpeed;
	Movement->Acceleration = 20000.f;
	Movement->Deceleration = 20000.f;

	bUseControllerRotationYaw = true;
	bUseControllerRotationPitch = true;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
}

void AAerosDemoPawn::BeginPlay()
{
	Super::BeginPlay();
	SetActorLocation(GetActorLocation() + FVector(0, 0, 200.0));
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
	}
	Notify(TEXT("Aeros demo ready (AZERTY). F1 = help, F2 = guided tour."));
	if (FParse::Param(FCommandLine::Get(), TEXT("AerosTour")) || FParse::Param(FCommandLine::Get(), TEXT("AerosTourQuit")))
	{
		bQuitAfterTour = FParse::Param(FCommandLine::Get(), TEXT("AerosTourQuit"));
		AutoTourDelay = 5.f; // let the simulation start and the first snapshot arrive
	}
}

void AAerosDemoPawn::Notify(const FString& Message)
{
	LastMessage = Message;
	MessageTime = 4.f;
}

void AAerosDemoPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	MessageTime = FMath::Max(0.f, MessageTime - DeltaSeconds);
	if (AutoTourDelay > 0.f)
	{
		// The countdown only runs once every shader is compiled
		const int32 Pending = AerosDemoPawnInternal::PendingShaderJobs();
		if (Pending > 0) Notify(FString::Printf(TEXT("Compilation des shaders : %d restants, la visite attend..."), Pending));
		WaitForShaders(Pending > 0);
		if (Pending == 0 && (AutoTourDelay -= DeltaSeconds) <= 0.f) StartTour();
	}
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (bPauseMenu)
	{
		if (PC && PC->IsLocalController()) TickPauseMenu(PC);
		return;   // the tour waits too
	}
	TickTour(DeltaSeconds);
	if (!PC || !PC->IsLocalController()) return;
	if (PC->WasInputKeyJustPressed(EKeys::Escape))
	{
		UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this);
		bWasPausedBeforeMenu = Sub && Sub->IsPaused();
		if (Sub) Sub->SetPaused(true);
		bPauseMenu = true;
		AerosPauseInput::SetFreeCursor(PC, true);
		PauseIndex = 0;
		return;
	}
	if (!PC->bShowMouseCursor) HandleMovement(PC, DeltaSeconds);
	HandleHotkeys(PC);
}

void AAerosDemoPawn::TickPauseMenu(APlayerController* PC)
{
	auto Pressed = [PC](std::initializer_list<FKey> Keys)
	{
		for (const FKey& K : Keys) if (PC->WasInputKeyJustPressed(K)) return true;
		return false;
	};
	UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this);
	if (Pressed({ EKeys::Up, EKeys::Z })) PauseIndex = (PauseIndex + 2) % 3;
	if (Pressed({ EKeys::Down, EKeys::S })) PauseIndex = (PauseIndex + 1) % 3;
	const bool bResume = Pressed({ EKeys::Escape }) || (PauseIndex == 0 && Pressed({ EKeys::Enter, EKeys::SpaceBar }));
	if (bResume)
	{
		bPauseMenu = false;
		if (Sub) Sub->SetPaused(bWasPausedBeforeMenu);
		AerosPauseInput::SetFreeCursor(PC, bWasPausedBeforeMenu);
		return;
	}
	if (!Pressed({ EKeys::Enter, EKeys::SpaceBar })) return;
	bPauseMenu = false;
	if (Sub) Sub->SetPaused(false);
	AerosPauseInput::SetFreeCursor(PC, false);
	if (PauseIndex == 1)
	{
		if (IsTourRunning()) StopTour();
		if (AAerosDemoGameMode* GM = GetWorld()->GetAuthGameMode<AAerosDemoGameMode>()) GM->SwitchDemo(PC, false);
	}
	else
	{
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
	}
}

void AAerosDemoPawn::HandleMovement(APlayerController* PC, float DeltaSeconds)
{
	float MX = 0.f, MY = 0.f;
	PC->GetInputMouseDelta(MX, MY);
	AddControllerYawInput(MX * MouseSensitivity * 10.f);
	AddControllerPitchInput(-MY * MouseSensitivity * 10.f);

	float Mult = 1.f;
	if (PC->IsInputKeyDown(EKeys::LeftShift)) Mult = 10.f;
	if (PC->IsInputKeyDown(EKeys::LeftControl)) Mult = 100.f;
	Movement->MaxSpeed = BaseSpeed * Mult;
	Movement->Acceleration = Movement->MaxSpeed * 8.f;
	Movement->Deceleration = Movement->MaxSpeed * 8.f;

	// AZERTY: Z Q S D (+ arrows). Up: Space / E, down: A / C
	const FRotator Rot = PC->GetControlRotation();
	const FVector Fwd = Rot.Vector();
	const FVector Right = FRotationMatrix(Rot).GetScaledAxis(EAxis::Y);
	auto Down = [PC](const FKey& A, const FKey& B) { return PC->IsInputKeyDown(A) || PC->IsInputKeyDown(B); };
	if (Down(EKeys::Z, EKeys::Up)) AddMovementInput(Fwd, 1.f);
	if (Down(EKeys::S, EKeys::Down)) AddMovementInput(Fwd, -1.f);
	if (Down(EKeys::D, EKeys::Right)) AddMovementInput(Right, 1.f);
	if (Down(EKeys::Q, EKeys::Left)) AddMovementInput(Right, -1.f);
	if (Down(EKeys::E, EKeys::SpaceBar)) AddMovementInput(FVector::UpVector, 1.f);
	if (Down(EKeys::A, EKeys::C)) AddMovementInput(FVector::UpVector, -1.f);
}

namespace
{
	struct FCity { const TCHAR* Name; float Lat; float Lon; };
	const FCity Cities[] = {
		{ TEXT("Paris"), 48.857f, 2.352f },
		{ TEXT("Oklahoma City"), 35.468f, -97.516f },
		{ TEXT("Miami"), 25.762f, -80.192f },
		{ TEXT("Tokyo"), 35.676f, 139.650f },
		{ TEXT("Reykjavik"), 64.147f, -21.943f },
		{ TEXT("Phoenix"), 33.448f, -112.074f },
		{ TEXT("Mumbai"), 19.076f, 72.878f },
		{ TEXT("Montreal"), 45.502f, -73.567f },
		{ TEXT("Dakar"), 14.716f, -17.467f },
		{ TEXT("Sydney"), -33.869f, 151.209f },
	};
}

void AAerosDemoPawn::HandleHotkeys(APlayerController* PC)
{
	UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this);
	if (!Sub) return;
	auto Pressed = [PC](std::initializer_list<FKey> Keys)
	{
		for (const FKey& K : Keys) if (PC->WasInputKeyJustPressed(K)) return true;
		return false;
	};

	// Scenarios on the AZERTY number row (& e " ' ( - e _ c a), QWERTY digits work too
	struct FScenarioKey { FKey Azerty; FKey Qwerty; EAerosScenario Scenario; };
	const FScenarioKey ScenarioKeys[] = {
		{ EKeys::Ampersand, EKeys::One, EAerosScenario::Climate },
		{ EKeys::E_AccentAigu, EKeys::Two, EAerosScenario::FairWeather },
		{ EKeys::Quote, EKeys::Three, EAerosScenario::SummerThunderstorms },
		{ EKeys::Apostrophe, EKeys::Four, EAerosScenario::SupercellOutbreak },
		{ EKeys::LeftParantheses, EKeys::Five, EAerosScenario::WinterStorm },
		{ EKeys::Hyphen, EKeys::Six, EAerosScenario::TropicalSeason },
		{ EKeys::E_AccentGrave, EKeys::Seven, EAerosScenario::FrontalRain },
		{ EKeys::Underscore, EKeys::Eight, EAerosScenario::Blizzard },
		{ EKeys::C_Cedille, EKeys::Nine, EAerosScenario::DesertDust },
		{ EKeys::A_AccentGrave, EKeys::Zero, EAerosScenario::Monsoon },
	};
	for (const FScenarioKey& K : ScenarioKeys)
	{
		if (Pressed({ K.Azerty, K.Qwerty }))
		{
			Sub->SetScenario(K.Scenario);
			Notify(FString::Printf(TEXT("Scenario: %s (the atmosphere adjusts over the next hours)"), *UAerosWeatherLibrary::ScenarioToText(K.Scenario).ToString()));
		}
	}

	const FVector Here = GetActorLocation();
	const FVector Ahead = Here + PC->GetControlRotation().Vector().GetSafeNormal2D() * 1500000.0;

	// ---- Weather ----------------------------------------------------------------------
	if (Pressed({ EKeys::B }))
	{
		Sub->InjectThermalBubble(Ahead, 6.f, 4.f, 3.f);
		Notify(TEXT("Thermal bubble 15 km ahead (+4 K, +3 g/kg)."));
	}
	if (Pressed({ EKeys::T }))
	{
		if (AAerosTornado* T = Sub->ForceTornado(-1))
			Notify(FString::Printf(TEXT("Tornado EF%d (%.0f km away)."), T->GetEFRating(), FVector::Dist2D(T->GetActorLocation(), Here) * 1e-5));
	}
	if (Pressed({ EKeys::H }))
	{
		FVector Coast, Offshore;
		if (Sub->FindNearestOcean(Here, Coast, Offshore, 150.f)) Sub->SpawnHurricane(Offshore, 950.f, 35.f);
		else Sub->SpawnHurricane(Here + FVector(25000000.0, 0, 0), 950.f, 35.f);
		Notify(TEXT("Hurricane seeded over the ocean (storm surge on the coast)."));
	}

	// ---- Disasters --------------------------------------------------------------------
	if (Pressed({ EKeys::G }))
	{
		Sub->TriggerEarthquake(Ahead, 6.6f, 10.f);
		Notify(TEXT("Earthquake M6.6, 15 km ahead, 10 km deep."));
	}
	if (Pressed({ EKeys::Y }))
	{
		FVector Coast, Offshore;
		if (Sub->FindNearestOcean(Here, Coast, Offshore, 70.f))
		{
			Sub->TriggerEarthquake(Offshore, 9.0f, 20.f);
			Notify(FString::Printf(TEXT("Submarine earthquake M9.0, %.0f km away: TSUNAMI. Go to the coast (key I)."), FVector::Dist2D(Offshore, Here) * 1e-5));
		}
		else Notify(TEXT("No ocean in the simulated area."));
	}
	if (Pressed({ EKeys::U }))
	{
		AAerosVolcano* Best = nullptr;
		for (AAerosVolcano* V : Sub->GetVolcanoes())
			if (!Best || FVector::DistSquared(V->GetActorLocation(), Here) < FVector::DistSquared(Best->GetActorLocation(), Here)) Best = V;
		if (Best)
		{
			VolcanoVEI = VolcanoVEI % 5 + 2; // 3, 4, 5, 6, 2, ...
			Best->StartEruption(VolcanoVEI);
			Notify(FString::Printf(TEXT("Volcano: unrest, then VEI %d eruption (%.0f km away). Key V to go there."), VolcanoVEI, FVector::Dist2D(Best->GetActorLocation(), Here) * 1e-5));
		}
	}
	if (Pressed({ EKeys::O }))
	{
		Sub->InjectRain(Here, 15.f, 250.f);
		Notify(TEXT("Cloudburst: 250 mm over 15 km. Flash flood incoming."));
	}
	if (Pressed({ EKeys::L }))
	{
		Sub->InjectOutflow(Ahead, 25.f, -12.f);
		Notify(TEXT("Downburst 15 km ahead: haboob over dry ground (try scenario 9 / c-cedilla)."));
	}
	if (Pressed({ EKeys::W }))
	{
		const FCity& City = Cities[CityIndex % UE_ARRAY_COUNT(Cities)];
		++CityIndex;
		Sub->RequestRealWeather(City.Lat, City.Lon, City.Name, true, true);
		Notify(FString::Printf(TEXT("Real weather: %s (%.2f, %.2f), Open-Meteo..."), City.Name, City.Lat, City.Lon));
	}

	// ---- Travel ------------------------------------------------------------------------
	if (Pressed({ EKeys::F })) FlyToNearestStorm();
	// Back to the start menu (the storm chaser's)
	if (Pressed({ EKeys::BackSpace }) && !IsTourRunning())
	{
		if (AAerosDemoGameMode* GM = GetWorld()->GetAuthGameMode<AAerosDemoGameMode>()) { GM->SwitchDemo(PC, false); return; }
	}
	if (Pressed({ EKeys::V }))
	{
		for (AAerosVolcano* V : Sub->GetVolcanoes())
		{
			SetActorLocation(V->GetActorLocation() + FVector(1500000.0, 1500000.0, 150000.0));
			if (AController* C = GetController()) C->SetControlRotation((V->GetVentLocation() - GetActorLocation()).Rotation());
			Notify(TEXT("Teleported 20 km from the volcano."));
			break;
		}
	}
	if (Pressed({ EKeys::I }))
	{
		FVector Coast, Offshore;
		if (Sub->FindNearestOcean(Here, Coast, Offshore, 50.f))
		{
			const FVector Inland = Coast - (Offshore - Coast).GetSafeNormal2D() * 300000.0;
			SetActorLocation(FVector(Inland.X, Inland.Y, 3000.0));
			if (AController* C = GetController()) C->SetControlRotation((Offshore - Inland).Rotation());
			Notify(TEXT("Teleported 3 km inland, facing the sea."));
		}
	}

	// ---- Time ----------------------------------------------------------------------------
	if (Pressed({ EKeys::Equals, EKeys::Add, EKeys::PageUp }))
	{
		Sub->SetTimeScale(FMath::Min(Sub->GetTimeScale() * 2.f, 7680.f));
		Notify(FString::Printf(TEXT("Time scale x%.0f"), Sub->GetTimeScale()));
	}
	if (Pressed({ EKeys::RightParantheses, EKeys::Subtract, EKeys::PageDown }))
	{
		Sub->SetTimeScale(FMath::Max(Sub->GetTimeScale() * 0.5f, 1.f));
		Notify(FString::Printf(TEXT("Time scale x%.0f"), Sub->GetTimeScale()));
	}
	if (Pressed({ EKeys::P }))
	{
		Sub->SetPaused(!Sub->IsPaused());
		AerosPauseInput::SetFreeCursor(PC, Sub->IsPaused());
		Notify(Sub->IsPaused() ? TEXT("Weather paused") : TEXT("Weather running"));
	}
	const FAerosDateTime Now = Sub->GetDateTime();
	if (Pressed({ EKeys::N })) { Sub->SetDateTime(Now.DayOfYear, FMath::Fmod(Now.Hour + 23.f, 24.f)); Notify(TEXT("-1 hour")); }
	if (Pressed({ EKeys::M })) { Sub->SetDateTime(Now.DayOfYear, FMath::Fmod(Now.Hour + 1.f, 24.f)); Notify(TEXT("+1 hour")); }
	if (Pressed({ EKeys::J })) { Sub->SetDateTime((Now.DayOfYear + 365 - 31) % 365 + 1, Now.Hour); Notify(TEXT("-1 month")); }
	if (Pressed({ EKeys::K })) { Sub->SetDateTime((Now.DayOfYear + 30) % 365 + 1, Now.Hour); Notify(TEXT("+1 month")); }

	// ---- Display ----------------------------------------------------------------------------
	if (Pressed({ EKeys::R }))
	{
		for (TActorIterator<AAerosWeatherRadar> It(GetWorld()); It; ++It)
		{
			const EAerosRadarProduct Next = static_cast<EAerosRadarProduct>((int32(It->Product) + 1) % (int32(EAerosRadarProduct::Outflow) + 1));
			It->SetProduct(Next);
			Notify(FString::Printf(TEXT("Radar: %s"), *StaticEnum<EAerosRadarProduct>()->GetDisplayNameTextByValue(int64(Next)).ToString()));
		}
	}
	if (Pressed({ EKeys::X }))
	{
		DebugLevel = (DebugLevel + 1) % 3;
		UKismetSystemLibrary::ExecuteConsoleCommand(this, FString::Printf(TEXT("aeros.Debug %d"), DebugLevel), PC);
		Notify(FString::Printf(TEXT("Debug draw %d"), DebugLevel));
	}
	if (Pressed({ EKeys::F2 }))
	{
		if (IsTourRunning()) StopTour(); else StartTour();
	}
	if (Pressed({ EKeys::F1, EKeys::Tab }))
	{
		if (AAerosDemoHUD* HUD = Cast<AAerosDemoHUD>(PC->GetHUD())) HUD->CycleMode();
	}
}

void AAerosDemoPawn::FlyToNearestStorm()
{
	UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this);
	FAerosStormData Storm;
	if (!Sub || !Sub->GetNearestStorm(GetActorLocation(), Storm, 1000.f))
	{
		Notify(TEXT("No storm in the domain yet. Try scenario 4 (supercells) or key B."));
		return;
	}
	// Park 20 km south-east of the core, looking at it: classic chaser position
	const FVector Target = Storm.UpdraftLocation + FVector(1400000.0, 1400000.0, 0.0);
	SetActorLocation(FVector(Target.X, Target.Y, GetActorLocation().Z));
	if (AController* C = GetController())
	{
		C->SetControlRotation((Storm.UpdraftLocation + FVector(0, 0, 300000.0) - GetActorLocation()).Rotation());
	}
	Notify(FString::Printf(TEXT("Teleported near storm %d (%s, %.0f dBZ, hail %.0f mm)"), Storm.Id,
		*StaticEnum<EAerosStormType>()->GetDisplayNameTextByValue(int64(Storm.Type)).ToString(), Storm.MaxReflectivity, Storm.MaxHail));
}

// =====================================================================
//  Guided tour
// =====================================================================

void AAerosDemoPawn::TeleportLookAt(const FVector& InLocation, const FVector& InTarget, bool bWorldHeight)
{
	// Tour heights are meant above flat ground: on the landscape, keep the camera (and its target) at
	// least that high above the relief
	FVector Location = InLocation, Target = InTarget;
	for (TActorIterator<AAerosDemoTerrain> It(GetWorld()); It; ++It)
	{
		const double Ground = It->GetGroundZ(Location.X, Location.Y);
		const double Lift = FMath::Max(Ground + (bWorldHeight ? 2000.0 : FMath::Max(InLocation.Z, 2000.0)) - Location.Z, 0.0);
		if (Lift > 0.0 && InLocation.Z < 1000000.0) // not for the high views (15 km)
		{
			Location.Z += Lift;
			if (!bWorldHeight) Target.Z += Lift;
		}
		break;
	}
	SetActorLocation(Location);
	if (AController* C = GetController()) C->SetControlRotation((Target - Location).Rotation());
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AerosTourGround), false, this);
	const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Location, Location - FVector(0, 0, 5000000.0), ECC_WorldStatic, Params);
	UE_LOG(LogTemp, Display, TEXT("Aeros tour: camera at (%.0f, %.0f, %.0f), below: %s at Z=%.0f"), Location.X, Location.Y, Location.Z,
		bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("nothing"), bHit ? Hit.ImpactPoint.Z : 0.0);
}

void AAerosDemoPawn::StartTour()
{
	BuildTour();
	// -AerosTourOnly=1,3 keeps only those steps (1-based): faster visual checks
	FString Only;
	if (FParse::Value(FCommandLine::Get(), TEXT("AerosTourOnly="), Only, false)) // false: do not stop at the commas
	{
		TArray<FString> Parts;
		Only.ParseIntoArray(Parts, TEXT(","));
		TArray<FTourStep> Kept;
		for (const FString& P : Parts)
		{
			const int32 Index = FCString::Atoi(*P) - 1;
			if (Tour.IsValidIndex(Index)) Kept.Add(Tour[Index]);
		}
		Tour = MoveTemp(Kept);
	}
	if (Tour.Num() == 0) return;
	TourStep = 0;
	TourTime = 0.f;
	bTourShotTaken = false;
	bTourShotBTaken = false;
	TourSwapCount = -1;
	TourTitle = Tour[0].Title;
	TourCaption = Tour[0].Caption;
	if (Tour[0].Enter) Tour[0].Enter();
}

void AAerosDemoPawn::StopTour()
{
	TourStep = -1;
	TourTitle.Empty();
	TourCaption.Empty();
	if (UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this)) Sub->SetTimeScale(60.f);
	Notify(TEXT("Visite termin\u00E9e."));
}

void AAerosDemoPawn::WaitForShaders(bool bWait)
{
	// The weather is paused too, so the tour sees the same weather on every run
	if (bWait == bPausedForShaders) return;
	bPausedForShaders = bWait;
	if (UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this)) Sub->SetPaused(bWait);
}

void AAerosDemoPawn::TickTour(float DeltaSeconds)
{
	if (TourStep < 0 || !Tour.IsValidIndex(TourStep)) return;
	// Freeze the step while shaders compile (a new effect appeared): no screenshot of default materials
	const int32 Pending = AerosDemoPawnInternal::PendingShaderJobs();
	WaitForShaders(Pending > 0);
	if (Pending > 0)
	{
		Notify(FString::Printf(TEXT("Compilation des shaders : %d restants (la visite et la m\u00E9t\u00E9o sont en pause)"), Pending));
		return;
	}
	TourTime += DeltaSeconds;
	const FTourStep& Step = Tour[TourStep];
	// -AerosTourStepSeconds=N: the steps after the first last N s (e.g. 70 to see several voxel grid
	// swaps at x1); the first one keeps its length, it grows the storms at x600
	float StepSeconds = Step.Duration;
	float ForcedSeconds = 0.f;
	if (TourStep > 0 && FParse::Value(FCommandLine::Get(), TEXT("AerosTourStepSeconds="), ForcedSeconds) && ForcedSeconds > 0.f) StepSeconds = ForcedSeconds;
	// -AerosTourMove=V (m/s, sideways) and -AerosTourYaw=D (deg/s): the camera keeps moving during the steps
	// after the first, so the shots show the clouds in motion (blur, wobble of the reprojection)
	if (TourStep > 0)
	{
		float MoveMs = 0.f, YawDs = 0.f;
		FParse::Value(FCommandLine::Get(), TEXT("AerosTourMove="), MoveMs);
		FParse::Value(FCommandLine::Get(), TEXT("AerosTourYaw="), YawDs);
		if (MoveMs != 0.f) SetActorLocation(GetActorLocation() + GetControlRotation().RotateVector(FVector::RightVector) * MoveMs * 100.f * DeltaSeconds);
		if (YawDs != 0.f)
		{
			if (AController* MoveC = GetController()) MoveC->SetControlRotation(MoveC->GetControlRotation() + FRotator(0.f, YawDs * DeltaSeconds, 0.f));
		}
	}
	// -AerosTourShotEvery=N: an extra shot <Shot>_tNN.png every N seconds of the steps after the first
	float ShotEvery = 0.f;
	if (TourStep > 0 && FParse::Value(FCommandLine::Get(), TEXT("AerosTourShotEvery="), ShotEvery) && ShotEvery > 0.f)
	{
		if (TourNextExtraShot <= 0.f) TourNextExtraShot = ShotEvery;
		if (TourTime >= TourNextExtraShot)
		{
			const FString Extra = FString::Printf(TEXT("%s_t%03d.png"), *Step.Shot, FMath::RoundToInt(TourNextExtraShot));
			FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir() / TEXT("AerosTour") / Extra, true, false);
			TourNextExtraShot += ShotEvery;
		}
	}
	// -AerosFlickerOnSwap: the flicker pair is taken when a new voxel grid replaces the old one (after 3 s)
	const bool bSwapShots = FParse::Param(FCommandLine::Get(), TEXT("AerosFlickerOnSwap"));
	bool bSwapNow = false;
	if (bSwapShots && !bTourShotTaken)
	{
		UAerosWeatherSubsystem* SwapSub = UAerosWeatherSubsystem::Get(this);
		const int32 Swaps = SwapSub && SwapSub->GetCloudManager() ? SwapSub->GetCloudManager()->GetCloudVolumeSwaps() : 0;
		if (TourSwapCount < 0 || TourTime < 3.f) TourSwapCount = Swaps;
		else bSwapNow = Swaps != TourSwapCount;
	}
	// -AerosTourTimeScale=N: force the time scale after the first step (which needs x600 to grow storms),
	// e.g. 1 to judge cloud flicker at real speed
	float ForcedScale = 0.f;
	// -AerosTourSettle=S: the last S seconds of the first step at that scale too (clouds grown at x600, then
	// photographed still: at x600 the temporal filter smears them into grain)
	float Settle = 0.f;
	FParse::Value(FCommandLine::Get(), TEXT("AerosTourSettle="), Settle);
	const bool bSettling = TourStep == 0 && Settle > 0.f && TourTime >= StepSeconds - Settle;
	if ((TourStep > 0 || bSettling) && FParse::Value(FCommandLine::Get(), TEXT("AerosTourTimeScale="), ForcedScale) && ForcedScale > 0.f)
	{
		if (UAerosWeatherSubsystem* ScaleSub = UAerosWeatherSubsystem::Get(this)) ScaleSub->SetTimeScale(ForcedScale);
	}
	// -AerosFlickerShots: a second picture 0.2 s after the first (<Shot>_b.png); their difference measures flicker
	if (bTourShotTaken && !bTourShotBTaken && TourTime >= TourShotATime + 0.2f && FParse::Param(FCommandLine::Get(), TEXT("AerosFlickerShots")))
	{
		bTourShotBTaken = true;
		FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir() / TEXT("AerosTour") / (Step.Shot + TEXT("_b.png")), true, false);
	}

	// One screenshot near the end of each step (HUD included, so the explanation is in the picture)
	bool bLightningNow = false;
	// Optional repeatable cloud-to-ground strike after night exposure settles.
	if (Step.bShotOnLightning && TourTime >= 3.f && TourTime - DeltaSeconds < 3.f &&
		FParse::Param(FCommandLine::Get(), TEXT("AerosTourStrike")))
	{
		FAerosLightningStrike Strike;
		Strike.Sequence = 42;
		Strike.Location = GetActorLocation() + GetControlRotation().Vector().GetSafeNormal2D() * 650000.0;
		FAerosStormData Parent;
		if (UAerosWeatherSubsystem* Weather = UAerosWeatherSubsystem::Get(this);
			Weather && Weather->GetNearestStorm(Strike.Location, Parent, 25.f))
		{
			Strike.StormId = Parent.Id;
			Strike.Location = Parent.UpdraftLocation + (Strike.Location - Parent.UpdraftLocation).GetClampedToMaxSize(250000.0);
		}
		if (AAerosLightningFlash* Flash = GetWorld()->SpawnActor<AAerosLightningFlash>())
			Flash->Fire(Strike, GetActorLocation());
	}
	if (Step.bShotOnLightning && !bTourShotTaken && TourTime > 2.f)
	{
		for (TActorIterator<AAerosLightningFlash> It(GetWorld()); It; ++It)
		{
			const FVector To = (It->GetActorLocation() - GetActorLocation()).GetSafeNormal();
			const bool bInView = FVector::DotProduct(To, GetControlRotation().Vector()) > 0.6f;
			if (bInView && It->GetLightningType() != EAerosLightningType::IntraCloud && It->GetBrightness() > 0.5f
				&& FVector::Dist2D(It->GetActorLocation(), GetActorLocation()) < 4000000.0) { bLightningNow = true; break; }
		}
	}
	if (!bTourShotTaken && (bLightningNow || bSwapNow || TourTime >= StepSeconds - 0.5f))
	{
		bTourShotTaken = true;
		TourShotATime = TourTime;
		UE_LOG(LogTemp, Display, TEXT("Aeros tour: shot %s %s"), *Step.Shot,
			bLightningNow ? TEXT("on a lightning flash") : (bSwapNow ? TEXT("on a voxel grid swap") : TEXT("at the end of the step")));
		const FString File = FPaths::ScreenShotDir() / TEXT("AerosTour") / (Step.Shot + TEXT(".png"));
		FScreenshotRequest::RequestScreenshot(File, true, false);
		// -AerosTourExec=cmd: a console command at each shot (e.g. profilegpu: the GPU timings go to the log)
		FString TourExec;
		if (FParse::Value(FCommandLine::Get(), TEXT("AerosTourExec="), TourExec, false) && !TourExec.IsEmpty())
		{
			if (APlayerController* ExecPC = Cast<APlayerController>(GetController())) ExecPC->ConsoleCommand(TourExec);
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("AerosDumpMaps")))
		{
			if (UAerosWeatherSubsystem* DumpSub = UAerosWeatherSubsystem::Get(this))
			{
				if (DumpSub->GetCloudManager())
				{
					DumpSub->GetCloudManager()->DumpMaps(Step.Shot);
					DumpSub->GetCloudManager()->DumpVolumeSlices(Step.Shot);
				}
			}
		}
	}
	if (TourTime < StepSeconds) return;

	++TourStep;
	TourTime = 0.f;
	bTourShotTaken = false;
	bTourShotBTaken = false;
	TourSwapCount = -1;
	TourNextExtraShot = 0.f;
	if (!Tour.IsValidIndex(TourStep))
	{
		StopTour();
		if (bQuitAfterTour)
		{
			if (APlayerController* PC = Cast<APlayerController>(GetController())) PC->ConsoleCommand(TEXT("quit"));
		}
		return;
	}
	TourTitle = Tour[TourStep].Title;
	TourCaption = Tour[TourStep].Caption;
	if (Tour[TourStep].Enter) Tour[TourStep].Enter();
	// Apply the forced scale on the transition frame too. Otherwise the
	// preset's default x60 causes a one-frame jump during slow-motion tests.
	if (TourStep > 0 && FParse::Value(FCommandLine::Get(), TEXT("AerosTourTimeScale="), ForcedScale) && ForcedScale > 0.f)
		if (auto* Weather = UAerosWeatherSubsystem::Get(this)) Weather->SetTimeScale(ForcedScale);
}

void AAerosDemoPawn::BuildTour()
{
	Tour.Reset();
	UAerosWeatherSubsystem* Sub = UAerosWeatherSubsystem::Get(this);
	if (!Sub) return;
	// Reproducible, isolated screenshots for the shader profiles (no interactive changes).
	if (bQuitAfterTour && FParse::Param(FCommandLine::Get(), TEXT("AerosCloudGallery")))
	{
		for (int32 Profile = 1; Profile <= 13; ++Profile)
		{
			FTourStep& Shot = Tour.AddDefaulted_GetRef();
			Shot.Duration = 3.f;
			Shot.Shot = FString::Printf(TEXT("Cloud_%02d"), Profile);
			Shot.Title = Shot.Shot;
			Shot.Enter = [this, Sub, Profile]()
			{
				Sub->SetTimeScale(1.f);
				if (APlayerController* PC = Cast<APlayerController>(GetController()))
					PC->ConsoleCommand(FString::Printf(TEXT("r.AerosClouds.Preview %d"), Profile));
				const double LookKm = Profile == 8 ? 16.0 : (Profile >= 4 && Profile <= 6) || Profile >= 12 ? 9.0 : 5.0;
				TeleportLookAt(FVector(0, 0, 40000), FVector(1000000, 0, LookKm * 100000));
			};
		}
		return;
	}
	const int32 NumSteps = 12;
	auto Title = [NumSteps](int32 K, const TCHAR* Name) { return FString::Printf(TEXT("Visite %d/%d : %s"), K, NumSteps, Name); };
	auto Forward = [this]() { return GetControlRotation().Vector().GetSafeNormal2D(); };

	FTourStep S;

	S.Title = Title(1, TEXT("une vraie atmosph\u00E8re"));
	S.Caption = TEXT("Aeros calcule l'air sur 320 x 320 km : temp\u00E9rature, humidit\u00E9, vent et pression, \u00E0 3 altitudes. Rien n'est script\u00E9 : nuages, orages et catastrophes naissent de ces calculs. Le temps passe ici 600 fois plus vite pour que les orages se forment.");
	S.Shot = TEXT("01_atmosphere");
	S.Duration = 14.f;
	S.Enter = [this, Sub]()
	{
		// Test options (cloud genera): -AerosTourScenario=N (EAerosScenario index), -AerosTourHour=H,
		// -AerosTourLookAlt=km (height of the point looked at, 10 km away; 2 by default)
		int32 ScenarioIndex = int32(EAerosScenario::SupercellOutbreak);
		FParse::Value(FCommandLine::Get(), TEXT("AerosStartScenario="), ScenarioIndex);
		FParse::Value(FCommandLine::Get(), TEXT("AerosTourScenario="), ScenarioIndex);
		Sub->SetScenario(static_cast<EAerosScenario>(FMath::Clamp(ScenarioIndex, 0, int32(EAerosScenario::Monsoon))));
		float Hour = -1.f;
		if (FParse::Value(FCommandLine::Get(), TEXT("AerosTourHour="), Hour)) Sub->SetDateTime(Sub->GetDateTime().DayOfYear, Hour);
		float Step1Scale = 600.f;   // -AerosTourScale1=N: judge the clouds at another speed (x600 smears them)
		FParse::Value(FCommandLine::Get(), TEXT("AerosTourScale1="), Step1Scale);
		Sub->SetTimeScale(Step1Scale);
		float LookAltKm = 2.f;
		FParse::Value(FCommandLine::Get(), TEXT("AerosTourLookAlt="), LookAltKm);
		TeleportLookAt(FVector(0, 0, 40000.0), FVector(1000000.0, 0, LookAltKm * 100000.0));
	};
	Tour.Add(S);

	S.Title = Title(2, TEXT("un orage"));
	S.Caption = TEXT("L'air chaud et humide du sol monte, se refroidit et condense : une tour de nuage grimpe jusqu'\u00E0 10-15 km. La colonne sombre sous la base, c'est la pluie (blanch\u00E2tre s'il y a de la gr\u00EAle). Le losange au-dessus dit quel type d'orage c'est et \u00E0 quelle distance.");
	S.Shot = TEXT("02_orage");
	S.Duration = 10.f;
	S.Enter = [this, Sub]()
	{
		Sub->SetTimeScale(60.f);
		FAerosStormData Storm;
		if (!Sub->GetNearestStorm(GetActorLocation(), Storm, 1000.f))
		{
			Sub->InjectThermalBubble(GetActorLocation() + FVector(1500000.0, 0, 0), 8.f, 5.f, 3.f);
			return;
		}
		TeleportLookAt(Storm.UpdraftLocation + FVector(1800000.0, 1800000.0, 30000.0), Storm.UpdraftLocation + FVector(0, 0, 400000.0));
	};
	Tour.Add(S);

	S.Title = Title(3, TEXT("une supercellule"));
	S.Caption = TEXT("Vue de c\u00F4t\u00E9, \u00E0 25 km. La tour monte jusqu'au sommet de la troposph\u00E8re et penche avec le vent d'altitude ; l\u00E0-haut elle s'\u00E9tale en enclume. Sous la base : le c\u0153ur de pluie sombre, le nuage-mur d'o\u00F9 naissent les tornades, et sur le flanc une ligne de tours plus petites.");
	S.Shot = TEXT("03_supercellule");
	S.Duration = 9.f;
	S.Enter = [this, Sub]()
	{
		Sub->SetTimeScale(60.f);
		FAerosStormData Storm;
		if (!Sub->GetNearestStorm(GetActorLocation(), Storm, 1000.f)) return;
		// Side view: perpendicular to the upper wind so the anvil spreads across the picture
		const FAerosSynopticState Syn = Sub->GetSynopticState();
		FVector Wind(Syn.Wind500.X, -Syn.Wind500.Y, 0.0);
		Wind = Wind.GetSafeNormal2D();
		if (Wind.IsNearlyZero()) Wind = FVector(1, 0, 0);
		const FVector Side(-Wind.Y, Wind.X, 0.0);
		// 25 km: well inside the voxel grid around the camera (it fades out from 44 km);
		// 4 km up: above the fair-weather cumulus tops, which hide the tower from the ground
		double DistKm = 25.0, AltKm = 4.0, LookAltKm = 6.0, LookAlongKm = 0.0;
		// Debug framing: -AerosSupercellCam=Dist,Alt,LookAlt,LookAlong (km; LookAlong = downwind offset of the target)
		FString Cam;
		if (FParse::Value(FCommandLine::Get(), TEXT("AerosSupercellCam="), Cam, false))
		{
			TArray<FString> Parts;
			Cam.ParseIntoArray(Parts, TEXT(","));
			if (Parts.Num() > 0) DistKm = FCString::Atod(*Parts[0]);
			if (Parts.Num() > 1) AltKm = FCString::Atod(*Parts[1]);
			if (Parts.Num() > 2) LookAltKm = FCString::Atod(*Parts[2]);
			if (Parts.Num() > 3) LookAlongKm = FCString::Atod(*Parts[3]);
		}
		TeleportLookAt(Storm.UpdraftLocation + Side * DistKm * 100000.0 + FVector(0, 0, AltKm * 100000.0),
			Storm.UpdraftLocation + Wind * LookAlongKm * 100000.0 + FVector(0, 0, LookAltKm * 100000.0));
	};
	Tour.Add(S);

	S.Title = Title(4, TEXT("les \u00E9clairs"));
	S.Caption = TEXT("La nuit, on voit les \u00E9clairs. Le plus courant part du nuage vers le sol (n\u00E9gatif) : un traceur descend en se ramifiant, puis 3 \u00E0 5 arcs repassent dans le m\u00EAme canal, d'o\u00F9 le scintillement. Plus rare, l'\u00E9clair positif tombe de l'enclume, loin de l'orage, avec un seul arc tr\u00E8s puissant. Beaucoup restent dans le nuage et l'illuminent seulement.");
	S.Shot = TEXT("04_eclairs");
	S.Duration = 14.f;
	S.bShotOnLightning = true;
	S.Enter = [this, Sub]()
	{
		const FAerosDateTime Now = Sub->GetDateTime();
		Sub->SetDateTime(Now.DayOfYear, 22.5f);
		Sub->SetTimeScale(60.f);
		FAerosStormData Storm;
		if (Sub->GetNearestStorm(GetActorLocation(), Storm, 1000.f))
		{
			TeleportLookAt(Storm.UpdraftLocation + FVector(1200000.0, 1200000.0, 30000.0), Storm.UpdraftLocation + FVector(0, 0, 150000.0));
		}
	};
	Tour.Add(S);
	S.bShotOnLightning = false;

	S.Title = Title(5, TEXT("vue d'ensemble"));
	S.Caption = TEXT("Vu de haut. Le radar (en haut \u00E0 droite) montre la pluie : vert = faible, rouge = forte, violet = gr\u00EAle. Les X jaunes marquent les orages qui tournent sur eux-m\u00EAmes (m\u00E9socyclones) : ce sont eux qui font les tornades.");
	S.Shot = TEXT("05_vue_ensemble");
	S.Duration = 7.f;
	S.Enter = [this, Sub, Forward]()
	{
		Sub->SetDateTime(Sub->GetDateTime().DayOfYear, 15.f);
		const FVector Here = GetActorLocation();
		TeleportLookAt(FVector(Here.X, Here.Y, 1500000.0), FVector(Here.X, Here.Y, 0.0) + Forward() * 3000000.0);
	};
	Tour.Add(S);

	S.Title = Title(6, TEXT("une tornade"));
	S.Caption = TEXT("Quand l'orage tourne et que la base du nuage est basse, la rotation peut descendre jusqu'au sol : c'est la tornade. Le vent y d\u00E9passe 200 km/h et aspire les caisses. Sa force est not\u00E9e de EF0 \u00E0 EF5.");
	S.Shot = TEXT("06_tornade");
	S.Duration = 10.f;
	S.Enter = [this, Sub]()
	{
		Sub->SetTimeScale(60.f);
		// Prefer a lowland inflow for the tour. A camera on a ridge can be
		// inside the updraft even when the tornado itself is in the valley.
		float BestScore = -1.e9f;
		int32 StormId = -1;
		for (const FAerosStormData& Candidate : Sub->GetStorms())
		{
			const float Elevation = Sub->GetWeatherAtLocation(Candidate.UpdraftLocation).Elevation;
			const float Score = Candidate.Intensity + Candidate.Mesocyclone - FMath::Max(Elevation, 0.f) * 0.0015f;
			if (Score > BestScore) { BestScore = Score; StormId = Candidate.Id; }
		}
		if (AAerosTornado* T = Sub->ForceTornado(StormId))
		{
			// The funnel grows down over the first ~12 % of the life (half a minute): the 10 s step shows a
			// mature tornado unless -AerosTornadoAge asks for another stage
			if (!FParse::Param(FCommandLine::Get(), TEXT("AerosTornadoAge")) && !FString(FCommandLine::Get()).Contains(TEXT("AerosTornadoAge=")))
			{
				T->Age = T->Lifetime * 0.5f;   // at its peak (Aeros::Funnel::LifeWindMs)
			}
			const FVector At = T->GetActorLocation();
			// Gallery framing: -AerosTornadoCam=DistKm,AltM,LookAltM (camera that far from the tornado, on the
			// side away from the storm motion; negative distance = the opposite side, for backlit views)
			// Default: 2 km away, at 60 m, looking 250 m up (outside the rain, close enough to see the funnel)
			FString CamArg = TEXT("2,60,250");
			FParse::Value(FCommandLine::Get(), TEXT("AerosTornadoCam="), CamArg, false);
			{
				TArray<FString> Parts;
				CamArg.ParseIntoArray(Parts, TEXT(","));
				const double DistCm = Parts.Num() > 0 ? FCString::Atod(*Parts[0]) * 100000.0 : 400000.0;
				const double AltCm = Parts.Num() > 1 ? FCString::Atod(*Parts[1]) * 100.0 : 15000.0;
				const double LookCm = Parts.Num() > 2 ? FCString::Atod(*Parts[2]) * 100.0 : 50000.0;
				const double SeaZ = Sub->GetSimulationSettings().SeaLevelZ;
				const double Base = FMath::Max(At.Z, SeaZ);
				FVector Side = FVector(T->TrackVelocity.Y, -T->TrackVelocity.X, 0.0).GetSafeNormal();
				if (Side.IsNearlyZero()) Side = FVector(1, 0, 0);
				TeleportLookAt(FVector(At.X, At.Y, Base) + Side * DistCm + FVector(0, 0, AltCm), FVector(At.X, At.Y, Base + LookCm), true);
			}
		}
	};
	Tour.Add(S);

	S.Title = Title(7, TEXT("un volcan"));
	S.Caption = TEXT("Le volcan se r\u00E9veille (petits s\u00E9ismes), puis entre en \u00E9ruption. La colonne de cendres monte jusqu'\u00E0 20-30 km, le vent d'altitude l'emporte et la cendre retombe loin. Coul\u00E9es de lave et bombes volcaniques autour du crat\u00E8re.");
	S.Shot = TEXT("07_volcan");
	S.Duration = 22.f;
	S.Enter = [this, Sub]()
	{
		Sub->SetTimeScale(120.f);
		for (AAerosVolcano* V : Sub->GetVolcanoes())
		{
			V->UnrestSeconds = 6.f; // short warning phase so the tour sees the eruption
			V->StartEruption(5);
			TeleportLookAt(V->GetActorLocation() + FVector(900000.0, 900000.0, 80000.0), V->GetVentLocation() + FVector(0, 0, 300000.0));
			break;
		}
	};
	Tour.Add(S);

	S.Title = Title(8, TEXT("un s\u00E9isme"));
	S.Caption = TEXT("Une faille casse \u00E0 10 km sous terre. Les ondes P (6 km/s) arrivent d'abord, puis les ondes S, plus fortes : la cam\u00E9ra tremble et les caisses tombent. La jauge Secousse donne l'intensit\u00E9 ressentie ici.");
	S.Shot = TEXT("08_seisme");
	S.Duration = 7.f;
	S.Enter = [this, Sub, Forward]()
	{
		Sub->SetTimeScale(60.f);
		TeleportLookAt(FVector(0, 0, 3000.0), FVector(800000.0, 0, 3000.0));
		Sub->TriggerEarthquake(GetActorLocation() + Forward() * 1200000.0, 6.8f, 10.f);
	};
	Tour.Add(S);

	S.Title = Title(9, TEXT("un tsunami"));
	S.Caption = TEXT("Un s\u00E9isme M9 soul\u00E8ve le fond de la mer au large. La vague file \u00E0 700 km/h en eau profonde, puis ralentit et grandit en arrivant sur la c\u00F4te. Souvent la mer se retire d'abord : c'est le signal pour fuir.");
	S.Shot = TEXT("09_tsunami");
	S.Duration = 18.f;
	S.Enter = [this, Sub]()
	{
		FVector Coast, Offshore;
		if (!Sub->FindNearestOcean(GetActorLocation(), Coast, Offshore, 70.f)) return;
		Sub->TriggerEarthquake(Offshore, 9.f, 20.f);
		const FVector Inland = Coast - (Offshore - Coast).GetSafeNormal2D() * 300000.0;
		TeleportLookAt(FVector(Inland.X, Inland.Y, 5000.0), FVector(Offshore.X, Offshore.Y, 0.0));
	};
	Tour.Add(S);

	S.Title = Title(10, TEXT("une crue \u00E9clair"));
	S.Caption = TEXT("300 mm de pluie tombent d'un coup. Le sol ne peut pas tout absorber : l'eau ruisselle, suit la pente et s'accumule dans les creux. Le courant pousse les objets.");
	S.Shot = TEXT("10_crue");
	S.Duration = 14.f;
	S.Enter = [this, Sub, Forward]()
	{
		Sub->SetTimeScale(240.f);
		TeleportLookAt(FVector(-400000.0, 400000.0, 3000.0), FVector(-400000.0, 400000.0, 0.0) + Forward() * 400000.0);
		Sub->InjectRain(GetActorLocation(), 15.f, 300.f);
	};
	Tour.Add(S);

	S.Title = Title(11, TEXT("une temp\u00EAte de sable"));
	S.Caption = TEXT("Au-dessus du d\u00E9sert, la rafale froide qui sort d'un orage frappe le sol sec et soul\u00E8ve le sable : un mur de poussi\u00E8re (haboob) avance et la visibilit\u00E9 tombe \u00E0 quelques centaines de m\u00E8tres.");
	S.Shot = TEXT("11_haboob");
	S.Duration = 14.f;
	S.Enter = [this, Sub, Forward]()
	{
		Sub->SetScenario(EAerosScenario::DesertDust);
		Sub->SetTimeScale(60.f);
		TeleportLookAt(FVector(-12000000.0, 2000000.0, 20000.0), FVector(-10000000.0, 2000000.0, 20000.0));
		Sub->InjectOutflow(GetActorLocation() + Forward() * 1200000.0, 25.f, -12.f);
	};
	Tour.Add(S);

	S.Title = Title(12, TEXT("un blizzard"));
	S.Caption = TEXT("Air glac\u00E9 et vent fort : la neige tombe, puis le vent la soul\u00E8ve \u00E0 nouveau. Tout devient blanc, on ne voit plus l'horizon. Le froid ressenti est bien plus bas que la temp\u00E9rature.");
	S.Shot = TEXT("12_blizzard");
	S.Duration = 16.f;
	S.Enter = [this, Sub]()
	{
		Sub->SetScenario(EAerosScenario::Blizzard);
		Sub->SetTimeScale(900.f);
		TeleportLookAt(FVector(0, 0, 3000.0), FVector(1000000.0, 0, 3000.0));
	};
	Tour.Add(S);
}
