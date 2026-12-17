// Copyright Aeros. All Rights Reserved.
// Session Frontend > Automation > "Aeros" (or: UnrealEditor-Cmd ... -ExecCmds="Automation RunTests Aeros")

#include "Misc/AutomationTest.h"
#include "Core/AerosSimulation.h"
#include "Core/AerosSnapshot.h"
#include "Core/AerosPhysics.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosPhysicsTest, "Aeros.Physics.Thermodynamics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosPhysicsTest::RunTest(const FString& Parameters)
{
	using namespace Aeros::Phys;
	TestTrue(TEXT("Es(0C) ~ 6.11 hPa"), FMath::IsNearlyEqual(SatVaporPressure(0.f), 6.112f, 0.01f));
	TestTrue(TEXT("Es(30C) ~ 42.4 hPa"), FMath::IsNearlyEqual(SatVaporPressure(30.f), 42.4f, 0.5f));
	TestTrue(TEXT("Dew point round trip"), FMath::IsNearlyEqual(DewPoint(MixingRatioFromDewPoint(18.f, 1000.f), 1000.f), 18.f, 0.05f));
	TestTrue(TEXT("LCL Espy"), FMath::IsNearlyEqual(LCLHeight(30.f, 20.f), 1250.f, 1.f));
	TestTrue(TEXT("Hail 30 m/s updraft ~ 4.5 cm"), FMath::IsNearlyEqual(MaxHailForUpdraft(30.f), 45.f, 2.f));
	TestEqual(TEXT("EF2 at 55 m/s"), EFScale(55.f), 2);
	TestEqual(TEXT("Cat 4 at 65 m/s"), SaffirSimpson(65.f), 4);
	TestEqual(TEXT("No warm layer, no hail melt"), HailMeltMM(0.f, 15.f, 20.f), 0.f);
	TestTrue(TEXT("Larger hail melts less"), HailMeltMM(3000.f, 40.f, 20.f) < HailMeltMM(3000.f, 12.f, 20.f));
	TestTrue(TEXT("Hot layer increases melting"), HailMeltMM(3000.f, 20.f, 30.f) > HailMeltMM(3000.f, 20.f, 8.f));
	TestEqual(TEXT("Saturated column retains rain"), RainEvaporationFraction(1.f, 1.f, 1500.f, 1.f, 2.f), 0.f);
	const float LightLoss = RainEvaporationFraction(0.55f, 0.6f, 1500.f, 0.5f, 1.f);
	TestTrue(TEXT("Heavy rain loses a smaller fraction"), LightLoss > RainEvaporationFraction(0.55f, 0.6f, 1500.f, 0.5f, 30.f));
	TestTrue(TEXT("Lower base shortens exposure"), LightLoss > RainEvaporationFraction(0.55f, 0.6f, 500.f, 0.5f, 1.f));
	const float DryLoss = RainEvaporationFraction(0.f, 0.f, 4000.f, 1.f, 0.1f);
	TestTrue(TEXT("Dry virga bounded by available rain"), DryLoss > 0.98f && DryLoss <= 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosSupercellTest, "Aeros.Simulation.SupercellOutbreak",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosSupercellTest::RunTest(const FString& Parameters)
{
	FAerosSimulationSettings S;
	S.GridSizeX = S.GridSizeY = 96;
	S.Scenario = EAerosScenario::SupercellOutbreak;
	S.StartDayOfYear = 140;
	S.StartHour = 12.f;
	S.LatitudeDeg = 37.f;

	FAerosSimulation A, B;
	A.Initialize(S);
	B.Initialize(S);
	A.InjectThermal(FVector::ZeroVector, 6.f, 3.f, 0.002f);
	B.InjectThermal(FVector::ZeroVector, 6.f, 3.f, 0.002f);

	float MaxCAPE = 0.f, MaxW = 0.f, MaxDBZ = -32.f;
	for (int32 Step = 0; Step < 360; ++Step) // 3 hours
	{
		A.Step(30.f);
		B.Step(30.f);
	}
	bool bFinite = true, bSame = true;
	for (int32 K = 0; K < A.GetCells().Num(); ++K)
	{
		const FAerosCell& C = A.GetCells()[K];
		bFinite &= FMath::IsFinite(C.T) && FMath::IsFinite(C.Q) && FMath::IsFinite(C.P) && FMath::IsFinite(C.Us) && FMath::IsFinite(C.CAPE);
		bSame &= C.T == B.GetCells()[K].T && C.Conv == B.GetCells()[K].Conv;
		MaxCAPE = FMath::Max(MaxCAPE, C.CAPE);
		MaxW = FMath::Max(MaxW, C.W);
		MaxDBZ = FMath::Max(MaxDBZ, C.DBZ);
	}
	TestTrue(TEXT("All fields finite"), bFinite);
	TestTrue(TEXT("Deterministic (same seed -> same weather, needed for multiplayer)"), bSame);
	TestTrue(TEXT("Unstable environment (CAPE > 2000)"), MaxCAPE > 2000.f);
	TestTrue(TEXT("Deep convection developed (W > 20 m/s)"), MaxW > 20.f);
	TestTrue(TEXT("Radar echoes (> 45 dBZ)"), MaxDBZ > 45.f);
	TestTrue(TEXT("Storms tracked"), A.GetStorms().Num() > 0);

	FAerosSnapshot Snap;
	A.FillSnapshot(Snap);
	TestTrue(TEXT("Snapshot valid"), Snap.IsValid());
	TestTrue(TEXT("Snapshot sample valid"), Snap.Sample(FVector::ZeroVector).bValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosStormTrackTest, "Aeros.Simulation.SmoothStormTrack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosStormTrackTest::RunTest(const FString& Parameters)
{
	// The updraft and hail core move smoothly from one tracking to the next: they were the centre of the
	// strongest 2 km cell and jumped by a whole cell (2-2.8 km) when the maximum changed cell
	FAerosSimulationSettings S;
	S.GridSizeX = S.GridSizeY = 96;
	S.Scenario = EAerosScenario::SupercellOutbreak;
	S.StartDayOfYear = 140;
	S.StartHour = 12.f;
	S.LatitudeDeg = 37.f;
	FAerosSimulation Sim;
	Sim.Initialize(S);
	Sim.SetConvectionControl(0.f, true);
	Sim.InjectThermal(FVector::ZeroVector, 6.f, 3.f, 0.002f);
	for (int32 Step = 0; Step < 120; ++Step) Sim.Step(30.f);   // 1 h: a mature storm
	int32 Id = -1;
	FVector Prev = FVector::ZeroVector, PrevVel = FVector::ZeroVector;
	float WorstKm = 0.f;
	int32 Samples = 0;
	for (int32 Minute = 0; Minute < 40; ++Minute)
	{
		Sim.Step(30.f);
		Sim.Step(30.f);
		FAerosSnapshot Snap;
		Sim.FillSnapshot(Snap);
		const FAerosStormData* St = nullptr;
		for (const FAerosStormData& C : Snap.Storms) if (C.Id == Id || (Id < 0 && (!St || C.Intensity > St->Intensity))) St = &C;
		if (!St) { Id = -1; continue; }
		if (Id == St->Id)
		{
			// Error against the motion predicted from the previous tracking (what the renderer extrapolates)
			const FVector Pred = Prev + PrevVel * 100.0 * 60.0;
			WorstKm = FMath::Max(WorstKm, float(FVector::Dist2D(St->UpdraftLocation, Pred)) * 1e-5f);
			++Samples;
		}
		Id = St->Id;
		Prev = St->UpdraftLocation;
		PrevVel = St->Velocity;
	}
	TestTrue(TEXT("Updraft followed over 30+ minutes"), Samples >= 30);
	{
		// The domain follows the player (Recenter, whole cells): the tracked updraft must not move with it
		FAerosSnapshot Before, After;
		Sim.FillSnapshot(Before);
		const FAerosStormData* B0 = Before.Storms.Num() > 0 ? &Before.Storms[0] : nullptr;
		Sim.Recenter(Before.DomainCenter + FVector(400000.0, -200000.0, 0.0));   // 4 km east, 2 km north: under the filter's 8 km
		Sim.Step(30.f);
		Sim.FillSnapshot(After);
		const FAerosStormData* A0 = nullptr;
		for (const FAerosStormData& C : After.Storms) if (B0 && C.Id == B0->Id) A0 = &C;
		const double Moved = (B0 && A0) ? FVector::Dist2D(A0->UpdraftLocation, B0->UpdraftLocation + B0->Velocity * 100.0 * 30.0) : 1e9;
		TestTrue(TEXT("Recenter keeps the tracked updraft in place (< 1.5 km off its motion)"), Moved < 150000.0);
	}
	{
		// Every published state has its own tracking, so the display can interpolate t -> t+1
		FAerosSnapshot A, B;
		Sim.FillSnapshot(A);
		Sim.Step(30.f);
		Sim.FillSnapshot(B);
		TestTrue(TEXT("Storms tracked at every step (StormSimTime == SimTime)"), A.StormSimTime == A.SimTime && B.StormSimTime == B.SimTime);
		// Interpolation between two states: matched by id, new storms as they are, vanished ones dropped
		FAerosSnapshot P, Q;
		FAerosStormData S1; S1.Id = 1; S1.Location = FVector(0, 0, 0); S1.UpdraftLocation = FVector(1000, 0, 0); S1.Intensity = 0.2f;
		FAerosStormData S2 = S1; S2.Location = FVector(4000, 0, 0); S2.UpdraftLocation = FVector(5000, 800, 0); S2.Intensity = 0.6f;
		FAerosStormData Gone; Gone.Id = 7;
		FAerosStormData Born; Born.Id = 9; Born.Location = FVector(100, 200, 0);
		P.Storms.Add(S1); P.Storms.Add(Gone);
		Q.Storms.Add(S2); Q.Storms.Add(Born);
		const TArray<FAerosStormData> Mid = FAerosSnapshot::InterpolateStorms(P, Q, 0.25f);
		const FAerosStormData* M1 = nullptr;
		const FAerosStormData* M9 = nullptr;
		bool bGone = false;
		for (const FAerosStormData& M : Mid) { if (M.Id == 1) M1 = &M; if (M.Id == 9) M9 = &M; bGone |= M.Id == 7; }
		TestTrue(TEXT("Interpolated storm sits a quarter of the way"), M1 && FVector::Dist2D(M1->Location, FVector(1000, 0, 0)) < 1.0
			&& FVector::Dist2D(M1->UpdraftLocation, FVector(2000, 200, 0)) < 1.0 && FMath::Abs(M1->Intensity - 0.3f) < 1e-4f);
		TestTrue(TEXT("New storm shown as it is, vanished one dropped"), M9 && FVector::Dist2D(M9->Location, Born.Location) < 1.0 && !bGone);
		const FVector V(12, -3, 0), End(36000, -9000, 0);
		bool bBounded = true, bConstant = true;
		double LastX = 0.0;
		for (int32 I = 0; I <= 100; ++I)
		{
			const double T = I / 100.0;
			const FVector At = FAerosSnapshot::TrackPoint(FVector::ZeroVector, End, V, V, 30., T);
			bConstant &= FVector::Dist2D(At, End * T) < 0.01;
			const double X = FAerosSnapshot::TrackPoint(FVector::ZeroVector, End, V * -5., V * 20., 30., T).X;
			bBounded &= X >= LastX && X <= End.X;
			LastX = X;
		}
		TestTrue(TEXT("Constant storm velocity across frames"), bConstant);
		TestTrue(TEXT("Tracking corrections never reverse or overshoot"), bBounded && LastX == End.X);
	}
	// The rest (an updraft pulsing between cells) is glided out on display by UAerosWeatherSubsystem
	TestTrue(TEXT("Updraft moves smoothly (error vs predicted motion < 1.5 km per minute, was > 12)"), WorstKm < 1.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosSingleStormTest, "Aeros.Simulation.SingleStorm",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosSingleStormTest::RunTest(const FString& Parameters)
{
	// A game can ask for one storm only: natural initiation off, running convection cleared, then a
	// single warm bubble. Without the bubble the outbreak stays quiet.
	FAerosSimulationSettings S;
	S.GridSizeX = S.GridSizeY = 96;
	S.Scenario = EAerosScenario::SupercellOutbreak;
	S.StartDayOfYear = 140;
	S.StartHour = 12.f;
	S.LatitudeDeg = 37.f;

	FAerosSimulation Free, Quiet, One;
	Free.Initialize(S);
	Quiet.Initialize(S);
	One.Initialize(S);
	for (int32 Step = 0; Step < 120; ++Step) { Free.Step(30.f); Quiet.Step(30.f); One.Step(30.f); } // 1 h: storms start
	float ConvBefore = 0.f;
	for (const FAerosCell& C : Quiet.GetCells()) ConvBefore = FMath::Max(ConvBefore, C.Conv);

	Quiet.SetConvectionControl(0.f, true);
	One.SetConvectionControl(0.f, true);
	float ConvAfterClear = 0.f;
	for (const FAerosCell& C : Quiet.GetCells()) ConvAfterClear = FMath::Max(ConvAfterClear, C.Conv);
	One.InjectThermal(FVector::ZeroVector, 6.f, 3.f, 0.002f);

	for (int32 Step = 0; Step < 240; ++Step) { Free.Step(30.f); Quiet.Step(30.f); One.Step(30.f); } // 2 h
	float QuietConv = 0.f, OneW = 0.f;
	for (const FAerosCell& C : Quiet.GetCells()) QuietConv = FMath::Max(QuietConv, C.Conv);
	for (const FAerosCell& C : One.GetCells()) OneW = FMath::Max(OneW, C.W);
	TestTrue(TEXT("The outbreak starts storms on its own"), ConvBefore > 0.1f && Free.GetStorms().Num() > 2);
	TestTrue(TEXT("Clearing removes running convection"), ConvAfterClear == 0.f && Quiet.GetStorms().Num() == 0);
	TestTrue(TEXT("Natural initiation off: no new storm"), QuietConv < 0.05f && Quiet.GetStorms().Num() == 0);
	TestTrue(TEXT("One bubble: deep convection"), OneW > 20.f);
	TestTrue(TEXT("One bubble: one storm (a split may add one)"), One.GetStorms().Num() >= 1 && One.GetStorms().Num() <= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosStormLifeTest, "Aeros.Simulation.StormLife",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosStormLifeTest::RunTest(const FString& Parameters)
{
	// Supercell flavours from the environment of the updraft (Keraunos): LP in dry air with a high base,
	// classic in moist air, HP in very moist air with a low base, LT under a low tropopause (< 10 km)
	{
		using F = FAerosSimulation;
		const float Dry = F::SupercellPrecipLoad(9.f, 1900.f, 0.4f);
		const float Moist = F::SupercellPrecipLoad(13.5f, 1000.f, 0.65f);
		const float Wet = F::SupercellPrecipLoad(18.f, 500.f, 0.9f);
		TestTrue(TEXT("Precipitation load grows with moisture (dry < moist < very moist)"), Dry < Moist && Moist < Wet && Dry >= 0.f && Wet <= 1.f);
		TestTrue(TEXT("Dry air, high base: LP supercell"), F::ClassifySupercell(Dry, 12000.f) == EAerosSupercellType::LowPrecip);
		TestTrue(TEXT("Moist air: classic supercell"), F::ClassifySupercell(Moist, 12000.f) == EAerosSupercellType::Classic);
		TestTrue(TEXT("Very moist air, low base: HP supercell"), F::ClassifySupercell(Wet, 13000.f) == EAerosSupercellType::HighPrecip);
		TestTrue(TEXT("Top under 10 km: low-topped supercell"), F::ClassifySupercell(Moist, 8500.f) == EAerosSupercellType::LowTopped);
	}

	// One storm from birth to death: it grows (developing, no anvil), matures (anvil built over minutes, not at
	// once), and when its fuel is cut it collapses (dissipating); its anvil outlives the updraft and dissolves
	FAerosSimulationSettings S;
	S.GridSizeX = S.GridSizeY = 96;
	S.Scenario = EAerosScenario::SupercellOutbreak;
	S.StartDayOfYear = 140;
	S.StartHour = 12.f;
	S.LatitudeDeg = 37.f;
	FAerosSimulation Sim;
	Sim.Initialize(S);
	Sim.SetConvectionControl(0.f, true);
	Sim.InjectThermal(FVector::ZeroVector, 6.f, 3.f, 0.002f);
	int32 Id = -1;
	TArray<EAerosStormStage> Stages;
	float PrevAnvil = 0.f, WorstAnvilJump = 0.f, MaxAnvil = 0.f;
	bool bTypedSupercell = true, bSawSupercell = false, bMature = false;
	auto Find = [&Sim, &Id]() -> const FAerosStormData*
	{
		const FAerosStormData* Best = nullptr;
		for (const FAerosTrackedStorm& T : Sim.GetStorms())
		{
			if (T.Data.Id == Id) return &T.Data;
			if (Id < 0 && T.Data.IsActive() && (!Best || T.Data.Intensity > Best->Intensity)) Best = &T.Data;
		}
		return Id < 0 ? Best : nullptr;
	};
	FVector Where = FVector::ZeroVector;
	for (int32 Minute = 0; Minute < 150; ++Minute)
	{
		Sim.Step(30.f);
		Sim.Step(30.f);
		const FAerosStormData* St = Find();
		if (!St) continue;
		Id = St->Id;
		Where = St->UpdraftLocation;
		if (Stages.Num() == 0 || Stages[Stages.Num() - 1] != St->Stage) Stages.Add(St->Stage);
		bMature |= St->Stage == EAerosStormStage::Mature;
		WorstAnvilJump = FMath::Max(WorstAnvilJump, St->Anvil - PrevAnvil);
		PrevAnvil = St->Anvil;
		MaxAnvil = FMath::Max(MaxAnvil, St->Anvil);
		if (St->Type == EAerosStormType::Supercell) { bSawSupercell = true; bTypedSupercell &= St->SupercellType != EAerosSupercellType::None; }
		else bTypedSupercell &= St->SupercellType == EAerosSupercellType::None;
	}
	TestTrue(TEXT("Storm followed"), Id >= 0);
	TestTrue(TEXT("Born developing (no anvil), then mature"), Stages.Num() >= 2 && Stages[0] == EAerosStormStage::Developing && bMature);
	TestTrue(TEXT("Anvil builds over minutes (< 0.15 per minute) up to > 0.6"), WorstAnvilJump < 0.15f && MaxAnvil > 0.6f);
	TestTrue(TEXT("A supercell has a flavour, other storms none"), bSawSupercell && bTypedSupercell);

	// Cut the fuel: cold, dry air over the storm
	Sim.InjectThermal(Where, 30.f, -6.f, -0.009f);
	bool bDissipating = false, bRemnant = false, bAnvilFades = true, bGone = false;
	float RemnantAnvil = 2.f;
	for (int32 Minute = 0; Minute < 240 && !bGone; ++Minute)
	{
		Sim.Step(30.f);
		Sim.Step(30.f);
		const FAerosStormData* St = Find();
		if (!St) { bGone = bRemnant; continue; }
		bDissipating |= St->Stage == EAerosStormStage::Dissipating;
		if (!St->IsActive())
		{
			bRemnant = true;
			bAnvilFades &= St->Anvil <= RemnantAnvil + 1e-4f && St->Mesocyclone == 0.f && St->LightningRate == 0.f;
			RemnantAnvil = St->Anvil;
		}
	}
	TestTrue(TEXT("Collapsing storm is dissipating"), bDissipating);
	TestTrue(TEXT("Its anvil outlives the updraft (no cell, anvil fading, no rotation, no lightning)"), bRemnant && bAnvilFades);
	TestTrue(TEXT("Then it is gone"), bGone);
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace AerosTests
{
	FAerosSimulationSettings Small(EAerosScenario Scenario)
	{
		FAerosSimulationSettings S;
		S.GridSizeX = S.GridSizeY = 64;
		S.Scenario = Scenario;
		S.StartDayOfYear = 180;
		S.StartHour = 11.f;
		return S;
	}
	void Flat(FAerosSimulation& Sim, float Height)
	{
		TArray<float> H;
		H.Init(Height, Sim.GetNX() * Sim.GetNY());
		Sim.SetElevation(H, Sim.GetSettings().DomainCenter);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosHazardTest, "Aeros.Simulation.Disasters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosHazardTest::RunTest(const FString& Parameters)
{
	using namespace AerosTests;
	// Flood: a 250 mm cloudburst leaves standing water
	{
		FAerosSimulation Sim;
		Sim.Initialize(Small(EAerosScenario::FairWeather));
		Flat(Sim, 10.f);
		Sim.InjectRain(FVector::ZeroVector, 10.f, 250.f);
		for (int32 K = 0; K < 60; ++K) Sim.Step(30.f);
		float MaxFlood = 0.f;
		for (const FAerosCell& C : Sim.GetCells()) MaxFlood = FMath::Max(MaxFlood, C.Flood);
		TestTrue(TEXT("Cloudburst floods (> 10 cm)"), MaxFlood > 0.1f);
	}
	// Tsunami: M9 offshore floods the coast
	{
		FAerosSimulationSettings S = Small(EAerosScenario::FairWeather);
		FAerosWaterRegion Ocean;
		Ocean.Center = FVector(6000000.0, 0, 0); // coast 20 km east
		Ocean.RadiusKm = 40.f;
		S.WaterRegions.Add(Ocean);
		FAerosSimulation Sim;
		Sim.Initialize(S);
		Flat(Sim, 2.f);
		TestTrue(TEXT("Tsunami triggered over the ocean"), Sim.TriggerTsunami(FVector(4500000.0, 0, 0), 9.f));
		float MaxRunup = 0.f;
		for (int32 K = 0; K < 60; ++K)
		{
			Sim.Step(30.f);
			for (const FAerosCell& C : Sim.GetCells()) if (C.Water < 0.5f) MaxRunup = FMath::Max(MaxRunup, C.Flood);
		}
		TestTrue(TEXT("Coast inundated (> 30 cm)"), MaxRunup > 0.3f);
	}
	// Dust: a gust front over the desert raises sand
	{
		FAerosSimulation Sim;
		Sim.Initialize(Small(EAerosScenario::DesertDust));
		Sim.InjectOutflow(FVector::ZeroVector, 15.f, -12.f);
		float MaxDust = 0.f;
		for (int32 K = 0; K < 60; ++K)
		{
			Sim.Step(30.f);
			for (const FAerosCell& C : Sim.GetCells()) MaxDust = FMath::Max(MaxDust, C.Dust);
		}
		TestTrue(TEXT("Haboob lifts dust (> 2 g/m2)"), MaxDust > 2.f);
	}
	// Volcano: ash falls downwind
	{
		FAerosSimulation Sim;
		Sim.Initialize(Small(EAerosScenario::FairWeather));
		Sim.AddVolcanicEmitter(FVector(-3000000.0, 0, 0), 1e6f, 7200.f);
		for (int32 K = 0; K < 120; ++K) Sim.Step(30.f);
		float MaxAsh = 0.f;
		for (const FAerosCell& C : Sim.GetCells()) MaxAsh = FMath::Max(MaxAsh, C.AshDepth);
		TestTrue(TEXT("Ash deposit (> 0.5 mm)"), MaxAsh > 0.5f);
	}
	// Blizzard: snowpack + gale = whiteout
	{
		FAerosSimulation Sim;
		Sim.Initialize(Small(EAerosScenario::Blizzard));
		for (int32 K = 0; K < 60; ++K) Sim.Step(30.f);
		int32 Blizzard = 0;
		for (const FAerosCell& C : Sim.GetCells()) Blizzard += C.Phen == uint8(EAerosPhenomenon::Blizzard) ? 1 : 0;
		TestTrue(TEXT("Blizzard conditions"), Blizzard > 0);
	}
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/AerosCloudVolume.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAerosCloudVolumeTest, "Aeros.Clouds.VoxelAnatomy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAerosCloudVolumeTest::RunTest(const FString& Parameters)
{
	// --- A mature supercell: tower, anvil downwind, nothing above the EL, clear air upwind
	FAerosSimulationSettings S;
	S.GridSizeX = S.GridSizeY = 96;
	S.Scenario = EAerosScenario::SupercellOutbreak;
	S.StartDayOfYear = 140;
	S.StartHour = 12.f;
	S.LatitudeDeg = 37.f;
	FAerosSimulation Sim;
	Sim.Initialize(S);
	Sim.InjectThermal(FVector::ZeroVector, 6.f, 3.f, 0.002f);
	for (int32 Step = 0; Step < 360; ++Step) Sim.Step(30.f);
	FAerosSnapshot Snap;
	Sim.FillSnapshot(Snap);

	const FAerosStormData* Strongest = nullptr;
	for (const FAerosStormData& St : Snap.Storms)
		if (!Strongest || St.CloudTop > Strongest->CloudTop) Strongest = &St;
	TestTrue(TEXT("A storm exists"), Strongest != nullptr);
	if (!Strongest) return true;
	const FAerosStormData& St = *Strongest;

	// --- Lightning: the busiest storm flashes at its rate over the last 30 s step (a per-step cap of 10 kept
	// supercells at 20 flashes / min whatever their 60-120 / min rate)
	{
		const FAerosStormData* Busiest = nullptr;
		for (const FAerosStormData& B : Snap.Storms)
			if (!Busiest || B.LightningRate > Busiest->LightningRate) Busiest = &B;
		if (Busiest && Busiest->LightningRate >= 40.f)
		{
			// Strikes are generated once a minute and kept 2 minutes: at least one minute's worth is listed
			int32 Flashes = 0;
			for (const FAerosLightningStrike& L : Snap.Lightning)
				if (L.StormId == Busiest->Id) ++Flashes;
			TestTrue(TEXT("Busiest storm flashes at its rate (>= 60 % of one minute)"), Flashes >= int32(0.6f * Busiest->LightningRate));
		}
		else
		{
			TestTrue(TEXT("Outbreak has a storm with >= 40 flashes / min"), false);
		}
	}

	FAerosCloudVolumeDesc Desc;
	Desc.Center = FAerosCloudVolume::SnapCenter(St.UpdraftLocation);
	TArray<uint8> Grid;
	FAerosCloudVolume::Build(Snap, Desc, Grid);
	TestEqual(TEXT("Grid size RG8"), Grid.Num(), Desc.NX * Desc.NY * Desc.NZ * 2);

	const float ELkm = St.CloudTop * 0.001f, LCLkm = FMath::Max(St.LCL, 300.f) * 0.001f;
	const FVector Dir500 = FAerosSnapshot::SimToWorldDir(Snap.Synoptic.Wind500.X, Snap.Synoptic.Wind500.Y).GetSafeNormal2D();
	// Anvils leave along the 500 hPa wind turned by AnvilBend (sim frame counter-clockwise = world clockwise)
	float Bend0 = 0.f, BendTurn = 0.f;
	FAerosCloudVolume::AnvilBend(St.UpdraftLocation, Bend0, BendTurn);
	const double BendAng = FMath::Atan2(Dir500.Y, Dir500.X) - (Bend0 + 0.2f * BendTurn);
	const FVector Downwind = St.UpdraftLocation + FVector(FMath::Cos(BendAng), FMath::Sin(BendAng), 0.0) * 2500000.0;
	const FVector Upwind = St.UpdraftLocation - Dir500 * 3500000.0;
	TestTrue(TEXT("Tower is dense at mid height"), FAerosCloudVolume::SampleDensity(Grid, Desc, St.UpdraftLocation, 0.5f * (LCLkm + ELkm)) > 0.5f);
	TestTrue(TEXT("Nothing 2.5 km above the EL"), FAerosCloudVolume::SampleDensity(Grid, Desc, St.UpdraftLocation, ELkm + 2.5f) < 0.05f);
	TestTrue(TEXT("Anvil downwind near the EL"), FAerosCloudVolume::SampleDensity(Grid, Desc, Downwind, ELkm - 0.8f) > 0.2f);
	// The anvil top fades over more than one voxel layer (333 m): a sharper top fell into one layer or the
	// next, and seen from above the anvil showed terraces like contour lines
	{
		float Peak = 0.f;
		for (float Z = ELkm - 3.f; Z <= ELkm + 2.f; Z += 0.05f) Peak = FMath::Max(Peak, FAerosCloudVolume::SampleDensity(Grid, Desc, Downwind, Z));
		float Z90 = -1.f, Z10 = -1.f;
		for (float Z = ELkm + 2.f; Z >= ELkm - 3.f; Z -= 0.05f)
		{
			const float D = FAerosCloudVolume::SampleDensity(Grid, Desc, Downwind, Z);
			if (Z10 < 0.f && D >= 0.1f * Peak) Z10 = Z;
			if (Z90 < 0.f && D >= 0.9f * Peak) { Z90 = Z; break; }
		}
		TestTrue(TEXT("Anvil top fades over >= 0.5 km (no terraces)"), Peak > 0.2f && Z10 > 0.f && Z90 > 0.f && Z10 - Z90 >= 0.5f);
	}
	// Storms read at any time are moved on from their tracking by their velocity (markers, tornadoes, chase):
	// read raw, they jumped once a simulated minute
	{
		FAerosSnapshot Moved = Snap;
		Moved.Storms.Reset();
		FAerosStormData M = St;
		M.Velocity = FVector(10.0, -5.0, 0.0);   // m/s, world
		Moved.Storms.Add(M);
		Moved.StormSimTime = 1000.0;
		const FAerosStormData At = Moved.StormAt(0, 1030.0);
		const FAerosStormData Before = Moved.StormAt(0, 900.0);   // older than the tracking: not moved back
		const FAerosStormData Far = Moved.StormAt(0, 5000.0);     // capped: a stale snapshot does not fling storms away
		TestTrue(TEXT("StormAt moves location, updraft and core by velocity x age"),
			FVector::Dist2D(At.Location, M.Location + FVector(30000.0, -15000.0, 0.0)) < 1.0
			&& FVector::Dist2D(At.UpdraftLocation, M.UpdraftLocation + FVector(30000.0, -15000.0, 0.0)) < 1.0
			&& FVector::Dist2D(Before.Location, M.Location) < 1.0
			&& FVector::Dist2D(Far.Location, M.Location) < 180.0 * 11.2 * 100.0 + 1.0);
	}
	// Storms are tracked once a simulated minute but the grid is rebuilt at every snapshot (~30 s): their
	// positions are moved on by their velocity x the age of the tracking, or the clouds jumped ~1 km at
	// each tracking (every minute of the clock)
	{
		FAerosSnapshot Fresh = Snap;
		Fresh.Storms.Reset();
		FAerosStormData Moving = St;
		Moving.Velocity = FVector(20.0, 0.0, 0.0);   // m/s, world
		Fresh.Storms.Add(Moving);
		Fresh.StormSimTime = Fresh.SimTime;
		for (FAerosSnapCell& C : Fresh.Cells) { C.Conv = 0.f; C.CloudCover = 0.f; }   // the storm shape alone (the cells' clouds do not move)
		FAerosSnapshot Stale = Fresh;
		Stale.StormSimTime = Stale.SimTime - 60.0;   // positions one minute old: 1.2 km behind
		TArray<uint8> FreshGrid, StaleGrid;
		FAerosCloudVolume::Build(Fresh, Desc, FreshGrid);
		FAerosCloudVolume::Build(Stale, Desc, StaleGrid);
		auto CentroidKm = [&](const TArray<uint8>& G)
		{
			double Sum = 0.0, W = 0.0;
			const float Mid = 0.5f * (LCLkm + ELkm);
			for (float X = -12.f; X <= 12.f; X += 0.1f)
			{
				const float D = FAerosCloudVolume::SampleDensity(G, Desc, St.UpdraftLocation + FVector(X * 100000.0, 0.0, 0.0), Mid);
				Sum += D * X;
				W += D;
			}
			return W > 0.0 ? float(Sum / W) : 0.f;
		};
		const float Shift = CentroidKm(StaleGrid) - CentroidKm(FreshGrid);
		TestTrue(TEXT("Stale storm positions are moved on by velocity x age (1.2 km +- 0.4)"), FMath::Abs(Shift - 1.2f) < 0.4f);
	}
	// Upwind checks on this storm alone: in an outbreak another storm upwind legitimately spreads its anvil there
	FAerosSnapshot Single = Snap;
	Single.Storms.Reset();
	Single.Storms.Add(St);
	TArray<uint8> SingleGrid;
	FAerosCloudVolume::Build(Single, Desc, SingleGrid);
	TestTrue(TEXT("No anvil far upwind"), FAerosCloudVolume::SampleDensity(SingleGrid, Desc, Upwind, ELkm - 0.8f) < 0.05f);
	// Wherever the simulation convects, the grid has cloud, tracked storm or not: a convective area away from
	// the towers was drawn as clear sky (the HUD said violent storm, 100 % cloud, under a blue sky)
	{
		FAerosSnapshot Conv = Single;
		Conv.Storms.Reset();
		for (FAerosSnapCell& C : Conv.Cells) { C.Conv = 0.f; C.CloudCover = 0.f; C.Elev = 0.f; }
		int32 CI = 0, CJ = 0;
		float GX = 0.f, GY = 0.f;
		const FVector Spot = Upwind;
		if (Conv.WorldToGrid(Spot, GX, GY)) { CI = int32(GX); CJ = int32(GY); }
		for (int32 J = CJ - 2; J <= CJ + 2; ++J)
			for (int32 I = CI - 2; I <= CI + 2; ++I)
			{
				FAerosSnapCell& C = Conv.Cells[I + J * Conv.NX];
				C.Conv = 0.8f; C.CloudCover = 1.f; C.CloudBase = 1000.f; C.CloudTop = 10000.f;
			}
		TArray<uint8> ConvGrid;
		FAerosCloudVolume::Build(Conv, Desc, ConvGrid);
		TestTrue(TEXT("Convective cells get cloud in the grid (no tracked storm)"), FAerosCloudVolume::SampleDensity(ConvGrid, Desc, Spot, 5.f) > 0.5f);
		TestTrue(TEXT("Not below their base"), FAerosCloudVolume::SampleDensity(ConvGrid, Desc, Spot, 0.5f) < 0.05f);
		TestTrue(TEXT("Clear 30 km away"), FAerosCloudVolume::SampleDensity(ConvGrid, Desc, Spot + FVector(3000000.0, 0.0, 0.0), 5.f) < 0.05f);
	}
	// Over mountains the cloud base stands on the ground: LCL is a height above the ground (it was drawn
	// above sea level, inside the mountain)
	{
		FAerosSnapshot High = Single;
		for (FAerosSnapCell& C : High.Cells) C.Elev = 2500.f;
		TArray<uint8> HighGrid;
		FAerosCloudVolume::Build(High, Desc, HighGrid);
		const float Below = FAerosCloudVolume::SampleDensity(HighGrid, Desc, St.UpdraftLocation, LCLkm + 0.6f);
		const float Above = FAerosCloudVolume::SampleDensity(HighGrid, Desc, St.UpdraftLocation, 2.5f + LCLkm + 1.5f);
		TestTrue(TEXT("Storm base raised by the ground height (none at LCL above sea, dense at ground + LCL)"), Below < 0.05f && Above > 0.5f);
	}
	TestTrue(TEXT("Clear below the cloud base away from storms"), FAerosCloudVolume::SampleDensity(SingleGrid, Desc, Upwind, 0.3f) < 0.05f);
	{
		FAerosCloudVolumeDesc D;
		D.NX = D.NY = D.NZ = 2;
		D.SizeKm = D.HeightKm = 2.f;
		TArray<uint8> G;
		G.SetNumZeroed(16);
		G[0] = 255;
		TestTrue(TEXT("Volume attachment samples all eight density corners"),
			FMath::Abs(FAerosCloudVolume::DensityAt(G, D, FVector(0,0,100000)) - 0.125f) < 1.e-5f);
		TestTrue(TEXT("Volume attachment rejects outside positions"),
			FAerosCloudVolume::DensityAt(G, D, FVector(200000,0,100000)) < 0.f);
	}
	// --- Life and flavour of a storm, on its shape alone (cells cleared): a storm moving east
	{
		FAerosSnapshot Bare = Single;
		for (FAerosSnapCell& C : Bare.Cells) { C.Conv = 0.f; C.CloudCover = 0.f; C.Elev = 0.f; C.PrecipRate = 0.f; }
		FAerosStormData Base = St;
		Base.Velocity = FVector(12.0, 0.0, 0.0);
		Base.HailCoreLocation = Base.UpdraftLocation + FVector(300000.0, -300000.0, 0.0);
		Base.CloudTop = Base.AnvilTop = 12000.f;
		Base.LCL = 1000.f;
		Base.RadiusKm = 15.f;
		Base.MaxRainRate = 80.f;
		Base.MaxUpdraft = Base.PeakUpdraft = 40.f;
		Base.NumCells = 60;
		Base.Anvil = 1.f;
		Base.Stage = EAerosStormStage::Mature;
		const FVector U = Base.UpdraftLocation;
		const FVector M(100000.0, 0.0, 0.0), R(0.0, 100000.0, 0.0);   // 1 km ahead (east), 1 km right (south)
		const FVector Meso = U - M + R * 0.5;                            // where the tornado stands (AnchorFor)
		auto Build = [&](const FAerosStormData& Storm, float Lat, TArray<uint8>& Out)
		{
			FAerosSnapshot One = Bare;
			One.Settings.LatitudeDeg = Lat;
			One.Storms.Reset();
			One.Storms.Add(Storm);
			One.StormSimTime = One.SimTime;
			FAerosCloudVolume::Build(One, Desc, Out);
		};
		auto Rain = [&](const TArray<uint8>& G, const FVector& At) { return FAerosCloudVolume::SampleRain(G, Desc, At, 0.3f); };
		auto MaxRain = [&](const TArray<uint8>& G)
		{
			float Best = 0.f;
			for (float X = -15.f; X <= 15.f; X += 0.5f)
				for (float Y = -15.f; Y <= 15.f; Y += 0.5f)
					Best = FMath::Max(Best, Rain(G, U + M * X + R * Y));
			return Best;
		};

		// Remnant: the updraft is gone, the anvil stays alone
		{
			FAerosStormData Dead = Base;
			Dead.NumCells = 0; Dead.CloudTop = 0.f; Dead.MaxUpdraft = 0.f; Dead.Mesocyclone = 0.f; Dead.Anvil = 0.8f;
			Dead.Stage = EAerosStormStage::Dissipating;
			TArray<uint8> G, GA;
			Build(Dead, 37.f, G);
			Build(Base, 37.f, GA);
			TestTrue(TEXT("Dead storm: no tower left"), FAerosCloudVolume::SampleDensity(G, Desc, U, 5.f) < 0.05f);
			TestTrue(TEXT("Dead storm: its anvil stays"), FAerosCloudVolume::SampleDensity(G, Desc, Downwind, 11.2f) > 0.15f);
		}
		// Developing: a tower, no anvil yet; then the anvil grows with the storm
		{
			FAerosStormData Young = Base;
			Young.CloudTop = Young.AnvilTop = 7000.f; Young.Anvil = 0.f; Young.Stage = EAerosStormStage::Developing; Young.Mesocyclone = 0.f;
			FAerosStormData Half = Base;
			Half.Anvil = 0.3f;
			TArray<uint8> G, GH, GF;
			Build(Young, 37.f, G);
			Build(Half, 37.f, GH);
			Build(Base, 37.f, GF);
			const FVector Far = St.UpdraftLocation + (Downwind - St.UpdraftLocation) * 1.4;   // 35 km downwind
			TestTrue(TEXT("Developing storm: tower, no anvil"), FAerosCloudVolume::SampleDensity(G, Desc, U, 4.f) > 0.5f
				&& FAerosCloudVolume::SampleDensity(G, Desc, Downwind, 6.2f) < 0.05f);
			TestTrue(TEXT("Anvil grows with the storm (a young anvil does not reach 35 km)"),
				FAerosCloudVolume::SampleDensity(GH, Desc, Far, 11.2f) < 0.5f * FAerosCloudVolume::SampleDensity(GF, Desc, Far, 11.2f));
		}
		// Collapsing: the tower thins
		{
			FAerosStormData Dying = Base;
			Dying.Stage = EAerosStormStage::Dissipating; Dying.MaxUpdraft = 10.f;
			TArray<uint8> G, GM;
			Build(Dying, 37.f, G);
			Build(Base, 37.f, GM);
			auto Width = [&](const TArray<uint8>& Grid) { int32 N = 0; for (float X = -8.f; X <= 8.f; X += 0.25f) N += FAerosCloudVolume::SampleDensity(Grid, Desc, U + R * X, 6.f) > 0.5f ? 1 : 0; return N; };
			TestTrue(TEXT("Collapsing tower is thinner"), Width(G) < Width(GM) && Width(G) > 0);
		}
		// Supercell flavours (Keraunos cross-sections): classic rain forward-left with a hook round the
		// mesocyclone and a dry inflow ahead-right; HP rain wrapping the mesocyclone; LP little rain
		{
			FAerosStormData Classic = Base, HP = Base, LP = Base;
			Classic.Mesocyclone = HP.Mesocyclone = LP.Mesocyclone = 0.9f;
			Classic.Type = HP.Type = LP.Type = EAerosStormType::Supercell;
			Classic.PrecipLoad = 0.55f; Classic.SupercellType = EAerosSupercellType::Classic;
			HP.PrecipLoad = 0.9f; HP.SupercellType = EAerosSupercellType::HighPrecip;
			LP.PrecipLoad = 0.15f; LP.SupercellType = EAerosSupercellType::LowPrecip;
			TArray<uint8> GC, GH, GL, GS;
			Build(Classic, 37.f, GC);
			Build(HP, 37.f, GH);
			Build(LP, 37.f, GL);
			Build(Classic, -37.f, GS);
			const FVector Forward = U + M * 3.5 - R * 3.5, Hook = Meso - M * 2.7, Inflow = U + M * 4.0 + R * 4.0, AheadRight = Meso + R * 3.2;
			TestTrue(TEXT("Classic: rain forward-left"), Rain(GC, Forward) > 0.3f);
			TestTrue(TEXT("Classic: rain hook behind the mesocyclone"), Rain(GC, Hook) > 0.1f);
			TestTrue(TEXT("Classic: dry inflow ahead-right"), Rain(GC, Inflow) < 0.05f);
			TestTrue(TEXT("HP: rain wraps the mesocyclone (also on its right)"), Rain(GH, AheadRight) > 0.1f && Rain(GC, AheadRight) < Rain(GH, AheadRight));
			TestTrue(TEXT("LP: little rain (< 60 % of the classic), no hook"), MaxRain(GL) < 0.6f * MaxRain(GC) && Rain(GL, Hook) < 0.05f);
			TestTrue(TEXT("Southern hemisphere: mirrored (rain forward-right, inflow left dry)"),
				Rain(GS, U + M * 3.5 + R * 3.5) > 0.3f && Rain(GS, U + M * 4.0 - R * 4.0) < 0.05f);
		}
	}
	// Rain shaft under the precipitation core: no cloud density (R) below the base, rain amount in G
	{
		const FAerosStormData* Rainiest = nullptr;
		for (const FAerosStormData& R : Snap.Storms)
			if (!Rainiest || R.MaxRainRate > Rainiest->MaxRainRate) Rainiest = &R;
		TestTrue(TEXT("A storm rains (> 5 mm/h)"), Rainiest && Rainiest->MaxRainRate > 5.f);
		if (!Rainiest) return true;
		FAerosSnapshot RainSnap = Snap;
		RainSnap.Storms.Reset();
		RainSnap.Storms.Add(*Rainiest);
		FAerosCloudVolumeDesc RainDesc;
		RainDesc.Center = FAerosCloudVolume::SnapCenter(Rainiest->UpdraftLocation);
		TArray<uint8> RainGrid;
		FAerosCloudVolume::Build(RainSnap, RainDesc, RainGrid);
		const FVector Core = Rainiest->HailCoreLocation.IsZero() ? Rainiest->UpdraftLocation : Rainiest->HailCoreLocation;
		const double Half = RainDesc.SizeKm * 0.5 * 100000.0;
		const int32 RX = FMath::FloorToInt(float((Core.X - (RainDesc.Center.X - Half)) / (RainDesc.SizeKm * 100000.0) * RainDesc.NX));
		const int32 RY = FMath::FloorToInt(float((Core.Y - (RainDesc.Center.Y - Half)) / (RainDesc.SizeKm * 100000.0) * RainDesc.NY));
		const int32 RZ = 0; // lowest layer: below the wall cloud (LCL - 0.4 km to LCL) as well
		const int32 RI = 2 * (RX + RY * RainDesc.NX + RZ * RainDesc.NX * RainDesc.NY);
		TestTrue(TEXT("Rain shaft: rain amount in G below the base"), RainGrid.IsValidIndex(RI + 1) && RainGrid[RI + 1] > 40);
		TestTrue(TEXT("Rain shaft: no cloud density below the base"), RainGrid.IsValidIndex(RI) && RainGrid[RI] < 13);
	}

	// --- Two overlapping anvils with different tops (11 and 13 km): the anvil top must stay continuous
	// across the overlap (no 2 km step where one anvil takes over from the other)
	{
		FAerosSnapshot Pair = Snap;
		Pair.Storms.Reset();
		const FVector Side(-Dir500.Y, Dir500.X, 0.0);
		FAerosStormData Low = St, High = St;
		Low.CloudTop = Low.AnvilTop = 11000.f;
		High.CloudTop = High.AnvilTop = 13000.f;
		Low.Anvil = High.Anvil = 1.f;
		High.UpdraftLocation = High.UpdraftLocation + Side * 600000.0;
		if (!High.HailCoreLocation.IsZero()) High.HailCoreLocation = High.HailCoreLocation + Side * 600000.0;
		Pair.Storms.Add(Low);
		Pair.Storms.Add(High);
		TArray<uint8> PairGrid;
		FAerosCloudVolume::Build(Pair, Desc, PairGrid);
		auto AnvilTop = [&](const FVector& At)
		{
			for (float Alt = Desc.HeightKm - 0.5f * Desc.VoxelKmZ(); Alt > 6.f; Alt -= Desc.VoxelKmZ())
				if (FAerosCloudVolume::SampleDensity(PairGrid, Desc, At, Alt) > 0.1f) return Alt;
			return 0.f;
		};
		float MaxStep = 0.f, Prev = -1.f;
		for (double Off = -300000.0; Off <= 900000.0; Off += 30000.0)
		{
			const float Top = AnvilTop(St.UpdraftLocation + Dir500 * 2000000.0 + Side * Off);
			if (Top > 0.f && Prev > 0.f) MaxStep = FMath::Max(MaxStep, FMath::Abs(Top - Prev));
			Prev = Top;
		}
		TestTrue(TEXT("Overlapping anvils: top has no step (< 0.7 km between columns 300 m apart)"), MaxStep < 0.7f);
	}

	// --- Anvil bend: within +-10 deg / +-25 deg, smooth (two cells of one storm agree), varied (storms differ)
	{
		float A0 = 0.f, T0 = 0.f, A1 = 0.f, T1 = 0.f, MaxA = 0.f, MinA = 0.f;
		bool bInRange = true;
		for (int32 K = 0; K < 64; ++K)
		{
			const FVector P(K * 3700000.0, K * -2300000.0, 0.0);
			FAerosCloudVolume::AnvilBend(P, A0, T0);
			bInRange &= FMath::Abs(A0) <= FMath::DegreesToRadians(10.01f) && FMath::Abs(T0) <= FMath::DegreesToRadians(25.01f);
			MaxA = FMath::Max(MaxA, A0);
			MinA = FMath::Min(MinA, A0);
		}
		TestTrue(TEXT("Anvil bend within range"), bInRange);
		TestTrue(TEXT("Anvil bend varies between storms (> 8 deg spread)"), MaxA - MinA > FMath::DegreesToRadians(8.f));
		FAerosCloudVolume::AnvilBend(FVector(5000000.0, 3000000.0, 0.0), A0, T0);
		FAerosCloudVolume::AnvilBend(FVector(5200000.0, 3000000.0, 0.0), A1, T1);
		TestTrue(TEXT("Anvil bend smooth over 2 km (< 2 deg)"), FMath::Abs(A1 - A0) < FMath::DegreesToRadians(2.f));
	}

	// --- Storm outside the grid: nothing drawn, no wrap-around
	FAerosCloudVolumeDesc Far = Desc;
	Far.Center = FAerosCloudVolume::SnapCenter(St.UpdraftLocation + FVector(20000000.0, 0.0, 0.0));
	TArray<uint8> FarGrid;
	FAerosCloudVolume::Build(Snap, Far, FarGrid);
	uint8 FarMax = 0;
	for (int32 K = 0; K < FarGrid.Num(); K += 2) FarMax = FMath::Max(FarMax, FarGrid[K]);
	TestTrue(TEXT("Grid 200 km away from every storm stays empty"), FarMax < 13);

	// --- Fair weather: no storm, no stratiform deck -> empty grid (cumulus come from the shader)
	FAerosSimulation Fair;
	FAerosSimulationSettings FS = S;
	FS.Scenario = EAerosScenario::FairWeather;
	Fair.Initialize(FS);
	for (int32 Step = 0; Step < 120; ++Step) Fair.Step(30.f);
	FAerosSnapshot FairSnap;
	Fair.FillSnapshot(FairSnap);
	FAerosCloudVolumeDesc FairDesc;
	TArray<uint8> FairGrid;
	FAerosCloudVolume::Build(FairSnap, FairDesc, FairGrid);
	uint8 FairMax = 0;
	for (int32 K = 0; K < FairGrid.Num(); K += 2) FairMax = FMath::Max(FairMax, FairGrid[K]);
	TestTrue(TEXT("Fair weather grid is empty"), FairMax < 13);

	// --- Recentring snaps to 10 km
	TestTrue(TEXT("SnapCenter rounds to 10 km"), FAerosCloudVolume::SnapCenter(FVector(1234567.0, -987654.0, 0.0)).Equals(FVector(1000000.0, -1000000.0, 0.0)));
	return true;
}

#endif
