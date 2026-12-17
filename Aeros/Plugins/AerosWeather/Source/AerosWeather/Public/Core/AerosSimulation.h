// Copyright Aeros. All Rights Reserved.
//
// FAerosSimulation - the thermodynamic engine (pure C++, no UObject, thread agnostic).
//
// 2.5D model (roadmap "Grille 2.5D"): a 2D grid of columns. Each column stores three
// atmospheric levels (surface/boundary layer, 850 hPa ~1.5 km, 500 hPa ~5.6 km) plus a
// ground layer. The vertical profile rebuilt from these levels gives CAPE/CIN/LCL/LFC/EL,
// freezing level, helicity and shear with a real parcel ascent.
//
// Per physics step:
//   1. Synoptic forcing (scenario or climate from latitude + date).
//   2. Dynamics: semi-Lagrangian advection, shallow-water pressure/wind adjustment,
//      Coriolis, friction, open boundaries fed by the synoptic state.
//   3. Column physics (parallel): sun + surface energy budget, boundary-layer fluxes,
//      parcel thermodynamics, convection trigger/growth/decay, bulk microphysics,
//      cold pools, hail growth/melt, lightning rate, precip type, ground accumulation.
//   4. Tropical cyclones (Holland vortex nudging), storm labelling + tracking, lightning.

#pragma once

#include "CoreMinimal.h"
#include "AerosTypes.h"

class FAerosSnapshot;

/** One grid column. Plain data, ~100 floats. */
struct FAerosCell
{
	// ---- Prognostic ------------------------------------------------------
	float T = 15.f;        // C   2 m / boundary layer temperature
	float Q = 0.008f;      // kg/kg boundary layer mixing ratio
	float T850 = 5.f;      // C
	float Q850 = 0.004f;   // kg/kg
	float T500 = -20.f;    // C
	float Us = 0.f, Vs = 0.f;       // m/s surface environmental wind (x east, y north)
	float Uo = 0.f, Vo = 0.f;       // m/s density-current wind (outflows, sea breezes); total = Us + Uo
	float U850 = 0.f, V850 = 0.f;   // m/s
	float U500 = 0.f, V500 = 0.f;   // m/s
	float P = 0.f;         // hPa MSLP anomaly from 1013
	float PForced = 0.f;   // hPa part of P imposed by cold pools / thermal lows
	float Cloud = 0.f;     // kg/m2 column condensate
	float Rain = 0.f;      // kg/m2 column precipitation-sized water/ice
	float Conv = 0.f;      // 0-1 convective activity
	float Meso = 0.f;      // 0-1 mesocyclone strength
	float UpperRH = 0.5f;  // relative humidity w.r.t. ice near 300 hPa (moves with the 500 hPa wind): cirrus
	float ColdPool = 0.f;  // K (<=0) outflow temperature anomaly
	float Tg = 15.f;       // C ground skin
	float Wet = 0.f;       // 0-1
	float Snow = 0.f;      // cm
	float HailCov = 0.f;   // 0-1

	// ---- Hydrology / hazards (prognostic) --------------------------------
	float Soil = 60.f;     // mm soil water (capacity 150)
	float Flood = 0.f;     // m surface water on land (runoff, floods, tsunami run-up)
	float Eta = 0.f;       // m sea level anomaly on ocean cells (tsunami, storm surge)
	float MU = 0.f, MV = 0.f; // m2/s ocean volume flux (tsunami / surge solver)
	float Dust = 0.f;      // g/m2 airborne mineral dust (boundary layer)
	float Fire = 0.f, Burn = 0.f, Smoke = 0.f, Slide = 0.f;
	float Ash = 0.f;       // g/m2 airborne volcanic ash (plume level, moves with 500 hPa wind)
	float AshDepth = 0.f;  // mm ash on the ground

	// ---- Static surface --------------------------------------------------
	float Water = 0.f;     // 0-1 open water fraction
	float Elev = 0.f;      // m terrain height above sea level (cell mean)
	float ElevDX = 0.f, ElevDY = 0.f; // terrain slope (m/m), east / north
	float Bathy = 0.f;     // m ocean depth (water cells)
	float Arid = 0.f;      // 0-1 desert regions

	// ---- Diagnostics -----------------------------------------------------
	float Psfc = 1013.f;
	float Td = 5.f, RH = 0.5f;
	float CAPE = 0.f, CIN = 0.f, LCL = 0.f, LFC = 0.f, EL = 0.f, FZL = 3000.f, LI = 0.f;
	float SRH01 = 0.f, SRH03 = 0.f, Shear06 = 0.f, STP = 0.f, SCP = 0.f, SHIP = 0.f;
	float LapseRate75 = 6.5f;
	float W = 0.f;             // m/s updraft core
	float PrecipRate = 0.f;    // mm/h at ground
	float EvaporatedRate = 0.f; // mm/h lost below cloud base
	float Hail = 0.f;          // mm at ground
	float DBZ = -32.f;
	float CloudCover = 0.f, CloudBase = 1500.f, CloudTop = 2000.f;   // low / vertical layer (Core/AerosCloudTypes.h)
	float LowForm = 1.f;                                              // 0 sheet (St, Ns) .. 0.5 Sc .. 1 cells (Cu)
	float MidCover = 0.f, MidBase = 3000.f, MidTop = 3500.f, MidForm = 0.f;      // As (0) .. Ac (1)
	float HighCover = 0.f, HighBase = 8000.f, HighTop = 9000.f, HighForm = 0.5f; // Cs (0) .. Ci (0.5) .. Cc (1)
	float Lens = 0.f, Turrets = 0.f, Tufts = 0.f, Hooks = 0.f;
	float Div = 0.f, Div850 = 0.f, Vort = 0.f;
	float Lightning = 0.f;     // flashes/min
	float Visibility = 20000.f;
	float StormU = 0.f, StormV = 0.f; // m/s Bunkers right-mover / steering
	float SensibleFlux = 0.f;  // W/m2
	float FlowU = 0.f, FlowV = 0.f; // m/s flood water velocity
	float FloodRise = 0.f;     // m/h flood depth tendency
	float AshFall = 0.f;       // mm/h
	float Blow = 0.f;          // 0-1 blowing snow
	float FeelsLike = 15.f;    // C
	uint8 TsunamiZone = 0;     // 1 = tsunami waves / run-up here
	float Prev2 = 0.f;         // ocean solver scratch
	uint8 PType = 0, Phen = 0;
	uint8 CycloneZone = 0;     // 0 none, 1 tropical storm, 2 hurricane
};

struct FAerosVortex
{
	int32 Id = 0;
	float X = 0.f, Y = 0.f;    // m, domain frame (origin = SW corner)
	float VelX = 0.f, VelY = 0.f;
	float DeltaP = 10.f;       // hPa central deficit
	float Rmax = 40000.f;      // m
	float HollandB = 1.7f;
	float Age = 0.f;
	float MaxWind() const;
};

/** Continuous source in the atmosphere (volcanic vent). */
struct FAerosEmitter
{
	int32 Id = 0;
	float X = 0.f, Y = 0.f;      // m, domain frame
	float MassRate = 1e5f;       // kg/s erupted mass (fine ash fraction is taken inside)
	float Heat = 1.f;            // 0-1, drives a pyro-convective column
	float Remaining = 3600.f;    // s
};

struct FAerosTrackedStorm
{
	FAerosStormData Data;
	float X = 0.f, Y = 0.f;    // m, domain frame
	float UX = 0.f, UY = 0.f;  // m, domain frame: updraft, sub-cell and filtered (UpdraftLocation)
	float HX = 0.f, HY = 0.f;  // m, domain frame: hail core, same
	float WSmooth = 0.f;       // m/s, updraft smoothed over the trackings (stage)
	bool bMatched = false;
};

class AEROSWEATHER_API FAerosSimulation
{
public:
	FAerosSimulation();
	~FAerosSimulation();

	void Initialize(const FAerosSimulationSettings& InSettings);
	bool IsInitialized() const { return NX > 0; }

	/** Advance one physics step of Dt simulated seconds. */
	void Step(float Dt);

	double GetSimTime() const { return SimTime; }
	int64 GetStepCount() const { return StepCount; }
	const FAerosSimulationSettings& GetSettings() const { return Settings; }
	int32 GetNX() const { return NX; }
	int32 GetNY() const { return NY; }
	const TArray<FAerosCell>& GetCells() const { return Cells; }
	const TArray<FAerosTrackedStorm>& GetStorms() const { return Storms; }
	const TArray<FAerosVortex>& GetVortices() const { return Vortices; }
	FAerosDateTime GetDateTime() const;
	const FAerosSynopticState& GetSynoptic() const { return Synoptic; }

	/** Copy into an immutable snapshot (reuses its memory). */
	void FillSnapshot(FAerosSnapshot& Out) const;

	// ---- Commands (call from the thread that owns the simulation) ---------
	void SetScenario(EAerosScenario Scenario, const FAerosSynopticState* Custom = nullptr);
	void SetTimeScaleHint(float InTimeScale) { Settings.TimeScale = InTimeScale; }
	void SetClock(int32 DayOfYear, float Hour);
	/** Warm/moist bubble: starts convection when the atmosphere allows it. */
	void InjectThermal(const FVector& World, float RadiusKm, float DeltaT, float DeltaQ);
	/** Scale of spontaneous storm initiation (1 = normal, 0 = storms start only from InjectThermal).
	 *  bClearConvection removes every running updraft, mesocyclone, cold pool, cloud and rain. */
	void SetConvectionControl(float NaturalInitiationScale, bool bClearConvection);
	float GetNaturalInitiation() const { return NaturalInitiation; }
	/** Spawn a tropical cyclone seed / mature storm at a world location. */
	int32 SpawnCyclone(const FVector& World, float CentralPressure, float RmaxKm);
	/** Shift the domain so that it is centred near World (whole cells). */
	void Recenter(const FVector& World);
	void SetWaterRegions(const TArray<FAerosWaterRegion>& Regions);
	void SetDesertRegions(const TArray<FAerosDesertRegion>& Regions);
	void SetLatitude(float LatitudeDeg);

	// ---- Hazards ----------------------------------------------------------
	/**
	 * Terrain height (m above sea level) per cell, row-major NX*NY, sampled for the domain centred on
	 * SampledCenter. Ignored if the domain moved since. Cells below sea level become ocean.
	 */
	void SetElevation(const TArray<float>& HeightsM, const FVector& SampledCenter);
	/** Extra rain (mm) dumped over an area: floods. */
	void InjectRain(const FVector& World, float RadiusKm, float Millimetres);
	/** Cold outflow (thunderstorm downburst / haboob front). DeltaT < 0. */
	void InjectOutflow(const FVector& World, float RadiusKm, float DeltaT);
	/** Sea-floor uplift from a submarine earthquake (Mw). Returns false if no ocean there. */
	bool TriggerTsunami(const FVector& World, float Magnitude);
	/** Volcanic vent: mass eruption rate (kg/s), duration (s). */
	int32 AddVolcanicEmitter(const FVector& World, float MassRate, float DurationSeconds);
	void StopEmitter(int32 Id);
	bool IsOceanActive() const { return bOceanActive; }

	// ---- Helpers ----------------------------------------------------------
	FVector DomainToWorld(float Xm, float Ym) const;
	void WorldToDomain(const FVector& World, float& OutXm, float& OutYm) const;
	static FAerosSynopticState MakeScenario(EAerosScenario Scenario, float LatitudeDeg, int32 DayOfYear);

	// ---- Storm life (pure, tested) ------------------------------------------------------------------------
	/** How much rain a supercell's structure carries (0 dry .. 1 very wet) from its updraft's environment:
	 *  boundary-layer mixing ratio (g/kg), cloud base (m), relative humidity at 850 hPa (0-1). */
	static float SupercellPrecipLoad(float MixingRatioGkg, float LCLm, float RH850);
	/** Flavour of a supercell from its precipitation load and its top (m above the ground). */
	static EAerosSupercellType ClassifySupercell(float PrecipLoad, float CloudTopM);
	/** Anvil over a tracking interval: builds over ~15 min while the top nears the tropopause, dissolves over
	 *  ~25 min once it has collapsed; its top stays where the ice spread, sinking slowly. */
	static void UpdateAnvil(float& InOutAnvil, float& InOutAnvilTopM, float CloudTopM, float IntervalS);

private:
	FAerosCell MakeBackgroundCell(float Xm, float Ym) const;
	void BackgroundAt(float Xm, float Ym, float& OutT, float& OutQ, float& OutT850, float& OutQ850, float& OutT500) const;
	void UpdateSynoptic();
	void UpdateSun();
	void ApplyStaticSurface(int32 I, int32 J, FAerosCell& C) const;

	void StepDynamics(float Dt);
	void StepColumnPhysics(float Dt);
	void ColumnDiagnostics(FAerosCell& C) const;
	float MesoscaleLift(uint32 GI, uint32 GJ) const;
	void ColumnPhysics(int32 I, int32 J, FAerosCell& C, float Dt) const;
	void StepCyclones(float Dt);
	void ApplyCycloneForcing(int32 I, int32 J, FAerosCell& C, float Dt) const;
	void DetectAndTrackStorms(float Interval);
	void GenerateLightning(float Interval);
	void TryCycloneGenesis();
	void StepEmitters(float Dt);
	void StepHydrology(float Dt);
	void StepOcean(float Dt);
	void RecomputeSlopes();
	float ShoreDistanceKm(const FVector& World) const;

	FAerosSimulationSettings Settings;
	FAerosSynopticState Synoptic;
	int32 NX = 0, NY = 0;
	float DX = 2000.f;     // m
	float Coriolis = 1e-4f;
	float NaturalInitiation = 1.f;   // see SetConvectionControl

	TArray<FAerosCell> Cells;
	TArray<FAerosCell> Prev; // dynamics scratch

	TArray<FAerosVortex> Vortices;
	TArray<FAerosEmitter> Emitters;
	TArray<FVector4f> FloodOut;   // hydrology scratch: outflow E, W, N, S (m this step)
	bool bOceanActive = false;
	float MaxFlood = 0.f;
	float OceanQuietTime = 0.f;
	int32 NextEmitterId = 1;
	TArray<FAerosTrackedStorm> Storms;
	TArray<int32> Labels;     // storm labelling scratch
	TArray<int32> CompCells;  // cell indices of every storm component
	TArray<FIntPoint> CompOfStorm; // (start, count) into CompCells, per entry of Storms
	TArray<FAerosLightningStrike> Lightning;
	int32 NextStormId = 1;
	int32 NextVortexId = 1;
	int32 NextStrikeSeq = 1;

	FVector GradientOrigin = FVector::ZeroVector;
	int32 CellOffsetX = 0, CellOffsetY = 0; // global cell offset after recentering (net-safe hashing)

	double SimTime = 0.0;
	int64 StepCount = 0;
	double ClockOffsetHours = 0.0;
	float StormTimer = 0.f;
	double StormTrackTime = 0.0;   // simulated time the tracked storms refer to
	float GenesisTimer = 0.f;
	float LastStepMs = 0.f;
	float ConvectiveFraction = 0.f; // domain fraction with active convection (previous step)

	// Sun (domain-wide)
	float SinSunElev = 0.f;
	float SunElevDeg = 0.f, SunAzimDeg = 0.f;
	FVector SunDirSim = FVector::UpVector;
};
