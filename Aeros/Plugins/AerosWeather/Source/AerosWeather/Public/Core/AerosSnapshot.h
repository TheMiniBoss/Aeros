// Copyright Aeros. All Rights Reserved.
// Immutable, read-only copy of the simulation published by the sim thread.
// The game thread holds a TSharedPtr to it: no lock, no tearing, no race.

#pragma once

#include "CoreMinimal.h"
#include "AerosTypes.h"

/** Slim per-cell render/query data (~150 bytes). */
struct FAerosSnapCell
{
	float T = 15.f, Td = 5.f, RH = 0.5f, P = 1013.f, Tg = 15.f;
	float Us = 0.f, Vs = 0.f, U850 = 0.f, V850 = 0.f;
	float Visibility = 20000.f;
	float CloudCover = 0.f, CloudBase = 1500.f, CloudTop = 2000.f, CloudWater = 0.f;   // low / vertical layer
	float LowForm = 1.f;
	float MidCover = 0.f, MidBase = 3000.f, MidTop = 3500.f, MidForm = 0.f;
	float HighCover = 0.f, HighBase = 8000.f, HighTop = 9000.f, HighForm = 0.5f;
	float Lens = 0.f, Turrets = 0.f, Tufts = 0.f, Hooks = 0.f;
	float PrecipRate = 0.f, Hail = 0.f, DBZ = -32.f, Lightning = 0.f;
	float EvaporatedRate = 0.f; // mm/h lost below cloud base
	float Conv = 0.f, W = 0.f, Meso = 0.f;
	float CAPE = 0.f, CIN = 0.f, LCL = 0.f, LFC = 0.f, EL = 0.f, FZL = 3000.f, LI = 0.f;
	float SRH01 = 0.f, SRH03 = 0.f, Shear06 = 0.f, STP = 0.f, SCP = 0.f, SHIP = 0.f;
	float Wet = 0.f, Snow = 0.f, HailCover = 0.f;
	float Soil = 0.4f, Elev = 0.f, Flood = 0.f, FlowU = 0.f, FlowV = 0.f, Eta = 0.f;
	float Dust = 0.f, AshFall = 0.f, AshDepth = 0.f, Blow = 0.f, FeelsLike = 15.f;
	float Fire = 0.f, Burn = 0.f, Smoke = 0.f, Slide = 0.f;
	uint8 bWater = 0;
	uint8 PType = 0, Phen = 0;
};

class AEROSWEATHER_API FAerosSnapshot
{
public:
	FAerosSimulationSettings Settings;   // grid + domain centre at publish time
	double SimTime = 0.0;
	double StormSimTime = 0.0;   // when Storms were last tracked (once a simulated minute): their positions are that old

	/** Storm Index moved on from its tracking to AtSimTime by its velocity (location, updraft, hail core;
	 *  0-180 s): read raw, storms jumped once a simulated minute. */
	/** Storms between two published states (Alpha 0 = A, 1 = B), matched by id: what the display shows
	 *  while it runs from one state to the next. A storm new in B is shown as it is in B; one gone from B
	 *  is dropped. Positions, velocity and the main measures are blended; the rest is B's. */
	// Cubic Hermite with tangents in world cm. Limit both slopes to twice the
	// secant so a tracking correction can never overshoot or reverse direction.
	static FVector TrackPoint(const FVector& A, const FVector& B, const FVector& VA, const FVector& VB, double Seconds, double T)
	{
		if (Seconds <= 0.0) return A + (B - A) * T;
		auto Axis = [=](double X, double Y, double U, double V)
		{
			const double D = Y - X;
			if (FMath::Abs(D) < 1.e-6) return X;
			const double Scale = 100.0 * Seconds / D;
			const double M = FMath::Clamp(U * Scale, 0.0, 2.0);
			const double N = FMath::Clamp(V * Scale, 0.0, 2.0);
			return X + D * T * (M + T * (3.0 - 2.0 * M - N + T * (M + N - 2.0)));
		};
		return FVector(Axis(A.X, B.X, VA.X, VB.X), Axis(A.Y, B.Y, VA.Y, VB.Y), A.Z + (B.Z - A.Z) * T);
	}

	static TArray<FAerosStormData> InterpolateStorms(const FAerosSnapshot& A, const FAerosSnapshot& B, float Alpha)
	{
		const float T = Alpha < 0.f ? 0.f : (Alpha > 1.f ? 1.f : Alpha);
		auto L = [T](const FVector& X, const FVector& Y) { return X + (Y - X) * double(T); };
		auto F = [T](float X, float Y) { return X + (Y - X) * T; };
		TArray<FAerosStormData> Out;
		for (const FAerosStormData& SB : B.Storms)
		{
			FAerosStormData S = SB;
			for (const FAerosStormData& SA : A.Storms)
			{
				if (SA.Id != SB.Id) continue;
				auto Track = [&](const FVector& X, const FVector& Y) { return TrackPoint(X, Y, SA.Velocity, SB.Velocity, B.SimTime - A.SimTime, T); };
				S.Location = Track(SA.Location, SB.Location);
				S.UpdraftLocation = Track(SA.UpdraftLocation, SB.UpdraftLocation);
				if (!SA.HailCoreLocation.IsZero() && !SB.HailCoreLocation.IsZero()) S.HailCoreLocation = Track(SA.HailCoreLocation, SB.HailCoreLocation);
				S.Velocity = L(SA.Velocity, SB.Velocity);
				S.Intensity = F(SA.Intensity, SB.Intensity);
				S.Mesocyclone = F(SA.Mesocyclone, SB.Mesocyclone);
				S.CloudTop = F(SA.CloudTop, SB.CloudTop);
				S.RadiusKm = F(SA.RadiusKm, SB.RadiusKm);
				S.LCL = F(SA.LCL, SB.LCL);
				S.MaxUpdraft = F(SA.MaxUpdraft, SB.MaxUpdraft);
				S.MaxReflectivity = F(SA.MaxReflectivity, SB.MaxReflectivity);
				S.MaxRainRate = F(SA.MaxRainRate, SB.MaxRainRate);
				S.DownburstMs = F(SA.DownburstMs, SB.DownburstMs);
				S.MaxHail = F(SA.MaxHail, SB.MaxHail);
				S.PrecipLoad = F(SA.PrecipLoad, SB.PrecipLoad);
				S.Anvil = F(SA.Anvil, SB.Anvil);
				S.AnvilTop = F(SA.AnvilTop, SB.AnvilTop);
				// A storm dying between the two states: its tower collapses over the interval, not at once
				if (SA.IsActive() && !SB.IsActive()) { S.CloudTop = SA.CloudTop * (1.f - T); S.LCL = SA.LCL; S.RadiusKm = SA.RadiusKm; }
				break;
			}
			Out.Add(S);
		}
		return Out;
	}

	FAerosStormData StormAt(int32 Index, double AtSimTime) const
	{
		FAerosStormData S = Storms[Index];
		const double Age = AtSimTime - StormSimTime;
		const double T = Age < 0.0 ? 0.0 : (Age > 180.0 ? 180.0 : Age);
		const FVector Shift(S.Velocity.X * 100.0 * T, S.Velocity.Y * 100.0 * T, 0.0);
		S.Location = S.Location + Shift;
		S.UpdraftLocation = S.UpdraftLocation + Shift;
		if (!S.HailCoreLocation.IsZero()) S.HailCoreLocation = S.HailCoreLocation + Shift;
		return S;
	}
	uint64 Generation = 0;
	int32 NX = 0, NY = 0;
	float CellM = 2000.f;
	FVector DomainCenter = FVector::ZeroVector;

	TArray<FAerosSnapCell>        Cells;
	TArray<FAerosStormData>       Storms;
	TArray<FAerosCycloneData>     Cyclones;
	TArray<FAerosLightningStrike> Lightning;  // strikes of the last ~2 sim minutes
	FAerosDateTime                Clock;
	FAerosSynopticState           Synoptic;
	FAerosSimStats                Stats;

	bool IsValid() const { return NX > 0 && NY > 0 && Cells.Num() == NX * NY; }

	/** World (cm) -> continuous grid coords. Cell (i,j) spans [i, i+1). Returns false if outside. */
	bool WorldToGrid(const FVector& World, float& OutGX, float& OutGY) const;
	/** Continuous grid coords -> world (cm), Z = 0. */
	FVector GridToWorld(float GX, float GY) const;

	FORCEINLINE const FAerosSnapCell& At(int32 I, int32 J) const
	{
		I = FMath::Clamp(I, 0, NX - 1);
		J = FMath::Clamp(J, 0, NY - 1);
		return Cells[I + J * NX];
	}

	/** Bilinear sample at world location. Outside domain -> nearest edge cell. */
	FAerosWeatherSample Sample(const FVector& World) const;

	/** Blend two samples (temporal interpolation between snapshots). */
	static FAerosWeatherSample LerpSample(const FAerosWeatherSample& A, const FAerosWeatherSample& B, float T);

	/** Nearest-cell read (cheap). */
	const FAerosSnapCell* CellAtWorld(const FVector& World) const;

	static FVector SimToWorldDir(float X, float Y, float Z = 0.f) { return FVector(X, -Y, Z); }
	static FVector2D WorldToSimDir(const FVector& V) { return FVector2D(V.X, -V.Y); }
};

using FAerosSnapshotPtr = TSharedPtr<const FAerosSnapshot, ESPMode::ThreadSafe>;
