// Copyright Aeros. All Rights Reserved.

#include "AerosCloudManager.h"
#include "AerosWeatherSubsystem.h"
#include "AerosTornado.h"
#include "AerosWeatherSettings.h"
#include "AerosWeatherModule.h"
#include "Core/AerosSnapshot.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "RenderUtils.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ImageUtils.h"
#include "Engine/VolumeTexture.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

DECLARE_CYCLE_STAT(TEXT("Aeros Cloud Textures"), STAT_AerosCloudTextures, STATGROUP_Aeros);

void UAerosCloudManager::Initialize(UAerosWeatherSubsystem* InOwner)
{
	Owner = InOwner;
	const TSoftObjectPtr<UMaterialParameterCollection>& Soft = UAerosWeatherSettings::Get()->WeatherParameterCollection;
	const FSoftObjectPath Path = Soft.ToSoftObjectPath();
	if (Path.IsValid() && FPackageName::DoesPackageExist(Path.GetLongPackageName()))
	{
		Collection = Soft.LoadSynchronous();
	}
}

void UAerosCloudManager::Shutdown()
{
	Owner = nullptr;
	WeatherMap = nullptr;
	SurfaceMap = nullptr;
}

void UAerosCloudManager::EnsureTextures(int32 NX, int32 NY)
{
	if (WeatherMap && TexW == NX && TexH == NY) return;
	TexW = NX;
	TexH = NY;
	auto Make = [NX, NY](const TCHAR* Name)
	{
		UTexture2D* T = UTexture2D::CreateTransient(NX, NY, PF_B8G8R8A8, FName(Name));
		T->SRGB = false;
		T->Filter = TF_Bilinear;
		T->AddressX = TA_Clamp;
		T->AddressY = TA_Clamp;
		T->CompressionSettings = TC_VectorDisplacementmap;
		T->UpdateResource();
		return T;
	};
	WeatherMap = Make(TEXT("AerosWeatherMap"));
	SurfaceMap = Make(TEXT("AerosSurfaceMap"));
	ImpactMap = Make(TEXT("AerosImpactMap"));
	ImpactPixels.SetNumZeroed(NX * NY);
	HazardMap = Make(TEXT("AerosHazardMap"));
	ShapeMap = Make(TEXT("AerosCloudShapeMap"));
	LayerMapA = Make(TEXT("AerosCloudLayerMapA"));
	LayerMapB = Make(TEXT("AerosCloudLayerMapB"));
	SpeciesMap = Make(TEXT("AerosCloudSpeciesMap"));
	FallMap = Make(TEXT("AerosFallMap"));
	LayerPixelsA.SetNumZeroed(NX * NY);
	LayerPixelsB.SetNumZeroed(NX * NY);
	SpeciesPixels.SetNumZeroed(NX * NY);
	FallPixels.SetNumZeroed(NX * NY);
	WeatherPixels.SetNumZeroed(NX * NY);
	SurfacePixels.SetNumZeroed(NX * NY);
	HazardPixels.SetNumZeroed(NX * NY);
	ShapePixels.SetNumZeroed(NX * NY);
	AnvilAcc.SetNumZeroed(NX * NY);
	ShapeGeneration = MAX_uint64;
}

void UAerosCloudManager::Upload(UTexture2D* Texture, const TArray<FColor>& Pixels, int32 W, int32 H)
{
	if (!Texture) return;
	const int32 Bytes = W * H * 4;
	uint8* Data = static_cast<uint8*>(FMemory::Malloc(Bytes));
	FMemory::Memcpy(Data, Pixels.GetData(), Bytes);
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
	Texture->UpdateTextureRegions(0, 1, Region, W * 4, 4, Data,
		[](uint8* SrcData, const FUpdateTextureRegion2D* Regions)
		{
			FMemory::Free(SrcData);
			delete Regions;
		});
}

void UAerosCloudManager::Tick(float DeltaTime)
{
	if (!Owner) return;
	Timer += DeltaTime;
	ShapeTimer += DeltaTime;

	// Cloud noise drifts with the clouds it carves (simulated time): the storms' mean motion, which is
	// the steering wind when there is no storm (FAerosCloudVolumeDesc::MotionCmS). With the wind alone
	// the billows slid through the storms (moving at their own speed) in a x60 time-lapse.
	if (FAerosSnapshotPtr Snap = Owner->GetSnapshot())
	{
		FVector MotionCmS = VolumeDescs[CurVolume].MotionCmS;
		if (MotionCmS.IsNearlyZero())
		{
			const FVector2D W = (Snap->Synoptic.Wind850 + Snap->Synoptic.Wind500) * 0.5f;   // m/s, sim frame
			MotionCmS = FVector(W.X, -W.Y, 0.0) * 100.0;                                        // Unreal: -Y = north
		}
		const float SimSeconds = Owner->IsPaused() ? 0.f : DeltaTime * FMath::Min(Owner->GetTimeScale(), MaxNoiseDriftTimeScale);
		// Shared, periodic lift for tileable noise. Limit accelerated weather to
		// prevent surface details crossing multiple pixels in a single frame.
		LiftPhase = FMath::Fmod(LiftPhase + FMath::Min(SimSeconds, DeltaTime * 8.f) / 960.f, 1.f);
		NoiseOffsetKm += FVector(MotionCmS.X, MotionCmS.Y, 0.0) * 1e-5 * SimSeconds;
		NoiseOffsetKm.X = FMath::Fmod(NoiseOffsetKm.X, 10000.0);
		NoiseOffsetKm.Y = FMath::Fmod(NoiseOffsetKm.Y, 10000.0);
	}
	if (Timer >= 1.f / FMath::Max(TextureUpdateRate, 1.f))
	{
		Timer = 0.f;
		UpdateTextures();
	}
	UpdateParameterCollection(DeltaTime);
	UpdateCloudVolume(DeltaTime);
}

float UAerosCloudManager::DisplayedDensity(const FVector& P) const
{
	if (!Owner || !CurVolumeData || VolumeWeight <= 0.f) return -1.f;
	auto Sample = [&](int32 Index, const TArray<uint8>& Data)
	{
		const auto& D = VolumeDescs[Index ? CurVolume : 1 - CurVolume];
		const FVector4 R = GetCloudVolumeRect(Index);
		return FAerosCloudVolume::DensityAt(Data, D, P - FVector(R.X - D.Center.X, R.Y - D.Center.Y, 0.0));
	};
	const float Now = Sample(1, *CurVolumeData);
	if (Now < 0.f || !PrevVolumeData || VolumeBlend >= 1.f) return Now;
	const float Prev = Sample(0, *PrevVolumeData);
	return Prev < 0.f ? Now : FMath::Lerp(Prev, Now, GetCloudVolumeBlend());
}

bool UAerosCloudManager::FindStormPoint(const FAerosStormData& S, const FVector& Preferred, float Fraction,
	float AnvilKm, FVector& Out) const
{
	if (!Owner || !S.IsActive()) return false;
	const auto Snap = Owner->GetSnapshot();
	if (!Snap) return false;
	const float Ground = FMath::Max(0.f, Owner->GetWeatherAtLocation(S.UpdraftLocation).Elevation);
	const float Base = Ground + FMath::Clamp(S.LCL, 300.f, 3000.f);
	const float Top = FMath::Min(15000.f, FMath::Max(Base + 1000.f, Ground + S.CloudTop));
	if (Top <= Base + 500.f) return false;
	FVector Wind = FAerosSnapshot::SimToWorldDir(Snap->Synoptic.Wind500.X, Snap->Synoptic.Wind500.Y).GetSafeNormal2D();
	if (Wind.IsNearlyZero()) Wind = FVector::ForwardVector;
	// Follow the same leaning column and bent outflow as FAerosCloudVolume.
	// Keep probes within this parent's core, even where storm volumes overlap.
	if (AnvilKm > 0.f && S.Anvil > 0.15f)
	{
		float Angle = 0.f, Turn = 0.f;
		FAerosCloudVolume::AnvilBend(S.UpdraftLocation, Angle, Turn);
		const FVector Outflow = Wind.RotateAngleAxis(-FMath::RadiansToDegrees(Angle + 0.1f * Turn), FVector::UpVector);
		const FVector Head = S.UpdraftLocation + Wind * (25.0 * (Top - Base));
		for (float Scale : {1.f, 0.72f, 0.45f})
		{
			FVector Point = Head + Outflow * (AnvilKm * Scale * 100000.0);
			Point.Z = FMath::Min(15000.f, FMath::Max(Top, Ground + S.AnvilTop)) * 100.0 - 75000.0;
			if (DisplayedDensity(Point) >= 0.54f) { Out = Point; return true; }
		}
	}
	FVector Offset = Preferred - S.UpdraftLocation;
	Offset.Z = 0.0;
	const double Radius = FMath::Clamp(S.RadiusKm * 0.35, 2.0, 6.0) * (S.SupercellType == EAerosSupercellType::LowTopped ? 0.75 : 1.0);
	Offset = Offset.GetClampedToMaxSize(Radius * 52000.0);
	for (float Rise : {0.f, 240.f, 480.f})
	{
		const float H = FMath::Min(Top - 400.f, Base + FMath::Max(320.f, Fraction * (Top - Base)) + Rise);
		FVector Axis = S.UpdraftLocation + Wind * (25.0 * (H - Base));
		Axis.Z = H * 100.0;
		for (double Scale : {1.0, 0.55, 0.0})
		{
			const FVector Point = Axis + Offset * Scale;
			if (DisplayedDensity(Point) >= 0.62f) { Out = Point; return true; }
		}
	}
	return false;
}

float UAerosCloudManager::DebugSampleVolume(const FVector& World, float AltKm) const
{
	if (!CurVolumeData.IsValid()) return -1.f;
	// The grid content moved with the storms since it was built: sample where the point was then
	const FVector4 R = GetCloudVolumeRect(1);
	const FAerosCloudVolumeDesc& D = VolumeDescs[CurVolume];
	const FVector Shift(R.X - D.Center.X, R.Y - D.Center.Y, 0.0);
	return FAerosCloudVolume::SampleDensity(*CurVolumeData, D, World - Shift, AltKm);
}

FVector4 UAerosCloudManager::GetCloudVolumeRect(int32 Index) const
{
	const FAerosCloudVolumeDesc& D = VolumeDescs[Index == 0 ? 1 - CurVolume : CurVolume];
	// Storms move continuously between snapshots (~30 s apart): shift the grid with their mean motion,
	// otherwise each new snapshot made them jump by a few hundred metres
	const double Dt = FMath::Clamp(double(Owner->GetSimulationTime()) - D.SimTime, -120.0, 120.0);
	const FVector C = D.Center + D.MotionCmS * Dt;
	return FVector4(C.X, C.Y, D.SizeKm * 100000.0, D.HeightKm);
}

void UAerosCloudManager::UpdateCloudVolume(float DeltaTime)
{
	// Never overwrite the older grid while it still contributes to the image.
	const float FadeDt = FMath::Clamp(DeltaTime, 0.f, 0.08f);
	VolumeBlend = FMath::Min(VolumeBlend + FadeDt, 1.f);
	if (VolumeWeight > 0.f) VolumeWeight = FMath::Min(VolumeWeight + FadeDt * 1.6f, 1.f);
	if (VolumeBlend >= 1.f) PrevVolumeData.Reset();
	VolumeTimer += DeltaTime;

	// A finished build: upload into the older texture, which becomes the current one
	if (bVolumeBuilding && VolumeBlend >= 1.f && VolumeTask.IsCompleted())
	{
		bVolumeBuilding = false;
		const int32 Target = 1 - CurVolume;
		if (!CloudVolumes[Target])
		{
			for (int32 K = 0; K < 2; ++K)
			{
				UVolumeTexture* T = UVolumeTexture::CreateTransient(BuildingDesc.NX, BuildingDesc.NY, BuildingDesc.NZ, PF_R8G8, FName(K == 0 ? TEXT("AerosCloudVolumeA") : TEXT("AerosCloudVolumeB")));
				T->SRGB = false;
				T->Filter = TF_Bilinear;
				T->UpdateResource();
				CloudVolumes[K] = T;
			}
		}
		if (FTextureResource* Resource = CloudVolumes[Target]->GetResource())
		{
			TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> Data = BuildingData;
			const FAerosCloudVolumeDesc Desc = BuildingDesc;
			ENQUEUE_RENDER_COMMAND(AerosUploadCloudVolume)([Resource, Data, Desc](FRHICommandListImmediate& RHICmdList)
			{
				if (!Resource->TextureRHI) return;
				const FUpdateTextureRegion3D Region(0, 0, 0, 0, 0, 0, Desc.NX, Desc.NY, Desc.NZ);
				RHICmdList.UpdateTexture3D(Resource->TextureRHI, 0, Region, Desc.NX * 2, Desc.NX * Desc.NY * 2, Data->GetData());
			});
			VolumeDescs[Target] = Desc;
			CurVolume = Target;
			PrevVolumeData = MoveTemp(CurVolumeData);
			CurVolumeData = Data;
			// After a jump fade from the analytical field, never from a stale location.
			VolumeBlend = VolumeWeight > 0.f ? 0.f : 1.f;
			VolumeWeight = FMath::Max(VolumeWeight, 0.001f);
			++VolumeSwaps;
			LastSwapRealTime = FPlatformTime::Seconds();
			UE_LOG(LogTemp, Verbose, TEXT("Aeros clouds: voxel grid swap %d (blend %s)"), VolumeSwaps, VolumeBlend > 0.5f ? TEXT("instant") : TEXT("1 s"));
		}
	}

	// Start a new build: at most once per second, only when the weather or the place changed
	FAerosSnapshotPtr Snap = Owner->GetSnapshot();
	if (bVolumeBuilding || !Snap || !Snap->IsValid()) return;
	const FVector Center = FAerosCloudVolume::SnapCenter(Owner->GetViewerLocation());
	const bool bMoved = !Center.Equals(VolumeDescs[CurVolume].Center, 1.0);
	if (FVector::Dist2D(Center, VolumeDescs[CurVolume].Center) > 4000000.0) VolumeWeight = 0.f; // > 40 km: hide the stale grid
	// Rebuilt every second while storms move (from their interpolated positions), else on a new state
	if (VolumeTimer < 1.f || (!bMoved && Snap->Generation == VolumeGeneration && Snap->Storms.Num() == 0)) return;

	VolumeTimer = 0.f;
	VolumeGeneration = Snap->Generation;
	BuildingDesc = FAerosCloudVolumeDesc();
	BuildingDesc.Center = Center;
	BuildingDesc.SimTime = Owner->GetSimulationTime();   // the displayed time the storms are interpolated to
	{
		// Mean motion of the storms in and around the grid (weighted by intensity), else the steering wind
		FVector Sum = FVector::ZeroVector;
		double W = 0.0;
		for (const FAerosStormData& S : Owner->DisplayedStorms())
		{
			if (FVector::Dist2D(S.UpdraftLocation, Center) > 7000000.0) continue;
			const double K = 0.2 + S.Intensity;
			Sum += S.Velocity * K;
			W += K;
		}
		const FVector2D Steer = (Snap->Synoptic.Wind850 + Snap->Synoptic.Wind500) * 0.5f;
		const FVector Motion = W > 0.0 ? Sum / W : FAerosSnapshot::SimToWorldDir(float(Steer.X), float(Steer.Y));
		BuildingDesc.MotionCmS = FVector(Motion.X, Motion.Y, 0.0) * 100.0;
	}
	BuildingData = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
	bVolumeBuilding = true;
	TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> Out = BuildingData;
	const FAerosCloudVolumeDesc Desc = BuildingDesc;
	// The storms as they are shown (interpolated between two states, like the markers and tornadoes),
	// at the displayed time: Build does not move them
	TArray<FAerosStormData> Shown = Owner->GetStorms(true);   // dead storms' anvils too
	// The cells' clouds too (the convective columns): blended between the two states like the weather map
	FAerosSnapshotPtr PrevSnap = Owner->GetPreviousSnapshot();
	const float Alpha = Owner->GetSnapshotAlpha();
	VolumeTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Snap, PrevSnap, Alpha, Desc, Out, Shown = MoveTemp(Shown)]()
	{
		FAerosSnapshot Copy = *Snap;
		Copy.Storms = Shown;
		Copy.StormSimTime = Copy.SimTime;
		if (PrevSnap && PrevSnap.Get() != Snap.Get() && PrevSnap->NX == Snap->NX && PrevSnap->NY == Snap->NY
			&& PrevSnap->DomainCenter == Snap->DomainCenter && Alpha < 1.f)
		{
			for (int32 K = 0; K < Copy.Cells.Num(); ++K)
			{
				const FAerosSnapCell& P = PrevSnap->Cells[K];
				FAerosSnapCell& C = Copy.Cells[K];
				auto L = [Alpha](float A, float B) { return A + (B - A) * Alpha; };
				C.Conv = L(P.Conv, C.Conv);
				C.CloudCover = L(P.CloudCover, C.CloudCover);
				C.CloudBase = L(P.CloudBase, C.CloudBase);
				C.CloudTop = L(P.CloudTop, C.CloudTop);
				C.PrecipRate = L(P.PrecipRate, C.PrecipRate);
				C.EvaporatedRate = L(P.EvaporatedRate, C.EvaporatedRate);
			}
		}
		FAerosCloudVolume::Build(Copy, Desc, *Out);
	});
}

void UAerosCloudManager::DumpVolumeSlices(const FString& Prefix) const
{
	if (!CurVolumeData.IsValid()) return;
	const FAerosCloudVolumeDesc& D = VolumeDescs[CurVolume];
	const TArray<uint8>& G = *CurVolumeData;
	auto Save = [&Prefix](const TCHAR* Name, int32 W, int32 H, const TArray<FColor>& Pixels)
	{
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(W, H, Pixels, Png);
		FFileHelper::SaveArrayToFile(Png, *(FPaths::ProjectSavedDir() / TEXT("AerosDebug") / (Prefix + TEXT("_vox_") + Name + TEXT(".png"))));
	};
	auto Voxel = [&G, &D](int32 X, int32 Y, int32 Z) { return G[2 * (X + Y * D.NX + Z * D.NX * D.NY)]; };
	for (const float AltKm : { 2.f, 10.f })
	{
		const int32 Z = FMath::Clamp(int32(AltKm / D.VoxelKmZ()), 0, D.NZ - 1);
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(D.NX * D.NY);
		for (int32 Y = 0; Y < D.NY; ++Y)
			for (int32 X = 0; X < D.NX; ++X) { const uint8 V = Voxel(X, Y, Z); Pixels[X + Y * D.NX] = FColor(V, V, V, 255); }
		Save(AltKm < 5.f ? TEXT("h2km") : TEXT("h10km"), D.NX, D.NY, Pixels);
	}
	TArray<FColor> Side;
	Side.SetNumUninitialized(D.NX * D.NZ);
	for (int32 Z = 0; Z < D.NZ; ++Z)
		for (int32 X = 0; X < D.NX; ++X) { const uint8 V = Voxel(X, D.NY / 2, Z); Side[X + (D.NZ - 1 - Z) * D.NX] = FColor(V, V, V, 255); }
	Save(TEXT("side"), D.NX, D.NZ, Side);
}

void UAerosCloudManager::UpdateTracks(const FAerosSnapshot& Snap)
{
	// Bounded trail history in world metres. Refresh the viewer's 20 km
	// window only on a weather upload, never per vertex or per screen pixel.
	constexpr int32 N = 256;
	constexpr float Cell = 80.f;
	if (!TrackMap)
	{
		TrackMap = UTexture2D::CreateTransient(N,N,PF_B8G8R8A8,TEXT("AerosTracks"));
		TrackMap->SRGB = false;
		TrackMap->Filter = TF_Bilinear;
		TrackMap->AddressX = TrackMap->AddressY = TA_Clamp;
		TrackMap->UpdateResource();
	}
	for (const AAerosTornado* T : Owner->GetActiveTornadoes())
	{
		if (!IsValid(T) || Owner->IsPaused()) continue;
		const FVector P = T->GetActorLocation();
		const auto* Ground = Snap.CellAtWorld(P);
		if (!Ground || Ground->bWater) continue;
		const float Force = FMath::Clamp((T->MaxWind * T->GetStrength() - 34.f) / 46.f, 0.f, 1.f);
		if (Force <= 0.f) continue;
		const FVector2D Pos(P.X * 0.01,P.Y * 0.01);
		bool bCovered = false;
		for (int32 K = Damage.Num()-1; K >= FMath::Max(0,Damage.Num()-32); --K)
			if ((Damage[K].Center-Pos).SizeSquared() < 900.0 && Damage[K].Severity >= Force - 0.1f) { bCovered = true; break; }
		if (!bCovered) Damage.Add(FScar{Pos,FMath::Clamp(T->CoreRadius * 1.75f,90.f,600.f),Force});
	}
	if (Damage.Num() > 4096) Damage.RemoveAt(0,512,EAllowShrinking::No);
	const FVector V = Owner->GetViewerLocation();
	const FVector2D Center(FMath::GridSnap(V.X*0.01,400.0), FMath::GridSnap(V.Y*0.01,400.0));
	TrackRect = FVector4f(float(Center.X)*0.001f,float(Center.Y)*0.001f,N*Cell*0.001f,1.f);
	TrackPixels.SetNumUninitialized(N*N);
	FMemory::Memzero(TrackPixels.GetData(),N*N*sizeof(FColor));
	for (const FScar& Mark : Damage)
	{
		const FVector2D Pixel = (Mark.Center-Center)/Cell + FVector2D(N/2,N/2);
		const float R = Mark.Radius/Cell;
		if (Pixel.X < -R || Pixel.Y < -R || Pixel.X > N+R || Pixel.Y > N+R) continue;
		for (int32 J=FMath::Max(0,int32(Pixel.Y-R)); J<=FMath::Min(N-1,int32(Pixel.Y+R)); ++J)
		for (int32 I=FMath::Max(0,int32(Pixel.X-R)); I<=FMath::Min(N-1,int32(Pixel.X+R)); ++I)
		{
			const float Dist = float((Pixel-FVector2D(I+0.5,J+0.5)).SizeSquared());
			uint8& Red = TrackPixels[J*N+I].R;
			Red = FMath::Max(Red,uint8(255.f * Mark.Severity * FMath::Clamp(1.f-Dist/(R*R),0.f,1.f)));
		}
	}
	// Rasterise flowing runoff between neighbouring drainage centres. Width
	// follows discharge, without changing the CPU water balance.
	const double M = Snap.CellM;
	const FVector2D Origin(Snap.DomainCenter.X*0.01 - Snap.NX*M*0.5,
		Snap.DomainCenter.Y*0.01 + Snap.NY*M*0.5);
	const double Limit = N*Cell*0.5 + M;
	for (int32 J=0; J<Snap.NY; ++J)
	{
		const double Y = Origin.Y - (J+0.5)*M;
		if (FMath::Abs(Y-Center.Y) > Limit) continue;
		for (int32 I=0; I<Snap.NX; ++I)
		{
			const double X = Origin.X + (I+0.5)*M;
			if (FMath::Abs(X-Center.X) > Limit) continue;
			const auto& C = Snap.At(I,J);
			if (C.bWater || C.Flood < 0.008f) continue;
			const float Speed = FMath::Sqrt(C.FlowU*C.FlowU + C.FlowV*C.FlowV);
			if (Speed < 0.08f) continue;
			const int32 DI = FMath::Abs(C.FlowU) > 0.42f * Speed ? int32(FMath::Sign(C.FlowU)) : 0;
			const int32 DJ = FMath::Abs(C.FlowV) > 0.42f * Speed ? int32(FMath::Sign(C.FlowV)) : 0;
			const auto& Down = Snap.At(I+DI,J+DJ);
			if (Down.Elev + Down.Flood > C.Elev + C.Flood) continue;
			const FVector2D Start = (FVector2D(X,Y)-Center)/Cell + FVector2D(N/2,N/2);
			const FVector2D Span = FVector2D(DI,-DJ) * (M/Cell);
			const FVector2D Cross(-Span.Y,Span.X);
			const int32 Steps = FMath::Clamp(FMath::CeilToInt(Span.Size()*1.5), 2, 1024);
			const float Flow = FMath::Clamp(FMath::Sqrt(C.Flood*Speed),0.08f,1.f);
			for (int32 S=0; S<=Steps; ++S)
			{
				const double T = double(S)/Steps;
				const FVector2D P = Start + Span*T + Cross*(0.065*FMath::Sin(2.0*PI*T));
				const int32 U=FMath::FloorToInt(P.X), RowIndex=FMath::FloorToInt(P.Y);
				if (U>=0 && RowIndex>=0 && U<N && RowIndex<N)
				{
					uint8& G = TrackPixels[RowIndex*N+U].G;
					G = FMath::Max(G,uint8(255.f*Flow));
				}
			}
		}
	}
	Upload(TrackMap,TrackPixels,N,N);
}

void UAerosCloudManager::UpdateTextures()
{
	SCOPE_CYCLE_COUNTER(STAT_AerosCloudTextures);
	FAerosSnapshotPtr Cur = Owner->GetSnapshot();
	FAerosSnapshotPtr Prev = Owner->GetPreviousSnapshot();
	if (!Cur || !Cur->IsValid()) return;
	if (!Prev || !Prev->IsValid() || Prev->NX != Cur->NX || Prev->NY != Cur->NY || Prev->DomainCenter != Cur->DomainCenter) Prev = Cur;

	EnsureTextures(Cur->NX, Cur->NY);
	UpdateTracks(*Cur);
	const float A = Owner->GetSnapshotAlpha();
	const int32 NX = Cur->NX, NY = Cur->NY;
	auto Byte = [](float V) { return uint8(FMath::Clamp(V, 0.f, 1.f) * 255.f + 0.5f); };

	for (int32 J = 0; J < NY; ++J)
	{
		const int32 Row = (NY - 1 - J) * NX; // texture V grows with world +Y (= south)
		for (int32 I = 0; I < NX; ++I)
		{
			const FAerosSnapCell& P = Prev->Cells[I + J * NX];
			const FAerosSnapCell& C = Cur->Cells[I + J * NX];
			auto L = [A](float X, float Y) { return X + (Y - X) * A; };
			const float Cover = L(P.CloudCover, C.CloudCover);
			// Base and top are heights above the ground in the simulation; the renderer wants them above
			// sea level, so the clouds rise over hills and mountains (orographic) instead of sitting in them
			const float Ground = FMath::Max(L(P.Elev, C.Elev), 0.f);
			// A clear cell has no meaningful layer altitude. Fade its coverage
			// at the occupied endpoint's height instead of lifting a new deck
			// from zero or lowering a dissipating cloud through the terrain.
			auto LayerAlpha = [A](float Old, float Now)
			{
				if (Old <= 0.001f && Now > 0.001f) return 1.f;
				if (Now <= 0.001f && Old > 0.001f) return 0.f;
				return A;
			};
			const float Low = LayerAlpha(P.CloudCover, C.CloudCover);
			const float Mid = LayerAlpha(P.MidCover, C.MidCover);
			const float High = LayerAlpha(P.HighCover, C.HighCover);
			const float Base = Ground + FMath::Lerp(P.CloudBase, C.CloudBase, Low);
			const float Top = Ground + FMath::Lerp(P.CloudTop, C.CloudTop, Low);
			const float Rain = L(P.PrecipRate, C.PrecipRate);
			WeatherPixels[Row + I] = FColor(Byte(Cover), Byte(Base / 5000.f), Byte(Top / 16000.f), Byte(FMath::Sqrt(Rain / 100.f)));
			// Ground hail diameter (mm), humidity, terrain ASL and evaporated rain.
			// These only shade distant shafts. Gameplay precipitation is unchanged.
			FallPixels[Row + I] = FColor(Byte(L(P.Hail, C.Hail) / 60.f), Byte(L(P.RH, C.RH)),
				Byte(Ground / 8000.f), Byte(FMath::Sqrt(FMath::Max(L(P.EvaporatedRate, C.EvaporatedRate), 0.f) / 16.f)));
			// Middle and high layers, heights above sea level like the weather map
			LayerPixelsA[Row + I] = FColor(Byte(L(P.MidCover, C.MidCover)), Byte((Ground + FMath::Lerp(P.MidBase, C.MidBase, Mid)) / 10000.f),
				Byte(FMath::Lerp(P.MidForm, C.MidForm, Mid)), Byte(FMath::Lerp(P.LowForm, C.LowForm, Low)));
			LayerPixelsB[Row + I] = FColor(Byte(L(P.HighCover, C.HighCover)), Byte((Ground + FMath::Lerp(P.HighBase, C.HighBase, High)) / 16000.f),
				Byte(FMath::Lerp(P.HighForm, C.HighForm, High)), Byte((Ground + FMath::Lerp(P.MidTop, C.MidTop, Mid)) / 10000.f));
			SpeciesPixels[Row + I] = FColor(Byte(L(P.Lens, C.Lens)), Byte(L(P.Turrets, C.Turrets)),
				Byte(L(P.Tufts, C.Tufts)), Byte(L(P.Hooks, C.Hooks)));
			SurfacePixels[Row + I] = FColor(Byte(L(P.Wet, C.Wet)), Byte(L(P.Snow, C.Snow) / 50.f), Byte(L(P.HailCover, C.HailCover)), Byte((L(P.T, C.T) + 40.f) / 90.f));
			// Local aerosol load, active fire, accumulated damage, low fog potential.
			const float Valley = FMath::Clamp((Cur->At(I-1,J).Elev + Cur->At(I+1,J).Elev +
				Cur->At(I,J-1).Elev + Cur->At(I,J+1).Elev - 4.f * Ground) / 300.f, 0.f, 1.f);
			const float Fog = Valley * FMath::Clamp((C.RH - 0.88f) * 10.f, 0.f, 1.f)
				* FMath::Clamp(1.f - (C.Us*C.Us + C.Vs*C.Vs) / 49.f, 0.f, 1.f);
			ImpactPixels[Row + I] = FColor(Byte(L(P.Smoke,C.Smoke) / 4.f), Byte(L(P.Fire,C.Fire)),
				Byte(FMath::Max(C.Slide,C.Burn)), Byte(Fog));
			HazardPixels[Row + I] = FColor(Byte(FMath::Sqrt(L(P.Flood, C.Flood) / 5.f)), Byte(L(P.Dust, C.Dust) / 50.f),
				Byte(FMath::Sqrt(L(P.AshDepth, C.AshDepth) / 100.f)), Byte(0.5f + L(P.Eta, C.Eta) / 10.f));
		}
	}
	Upload(WeatherMap, WeatherPixels, NX, NY);
	Upload(LayerMapA, LayerPixelsA, NX, NY);
	Upload(LayerMapB, LayerPixelsB, NX, NY);
	Upload(SpeciesMap, SpeciesPixels, NX, NY);
	Upload(FallMap, FallPixels, NX, NY);
	Upload(SurfaceMap, SurfacePixels, NX, NY);
	Upload(ImpactMap, ImpactPixels, NX, NY);
	Upload(HazardMap, HazardPixels, NX, NY);

	// Shape map: rebuilt when a new snapshot arrived (anvil splatting costs), then crossfaded from the
	// previous one with the same alpha as the weather map (it jumped once per snapshot before)
	if (Cur->Generation != ShapeGeneration && ShapeTimer >= 0.25f)
	{
		ShapeTimer = 0.f;
		ShapeGeneration = Cur->Generation;
		ShapePrevPixels = ShapePixels.Num() == NX * NY ? ShapePixels : TArray<FColor>();
		UpdateShapeMap(*Cur);
		if (ShapePrevPixels.Num() != ShapePixels.Num()) ShapePrevPixels = ShapePixels;
	}
	if (ShapePixels.Num() == NX * NY && ShapePrevPixels.Num() == NX * NY)
	{
		ShapeBlendPixels.SetNumUninitialized(NX * NY);
		const int32 A256 = FMath::Clamp(int32(A * 256.f), 0, 256);
		for (int32 K = 0; K < NX * NY; ++K)
		{
			const FColor& P = ShapePrevPixels[K];
			const FColor& C = ShapePixels[K];
			ShapeBlendPixels[K] = FColor(uint8((P.R * (256 - A256) + C.R * A256) >> 8), uint8((P.G * (256 - A256) + C.G * A256) >> 8),
				uint8((P.B * (256 - A256) + C.B * A256) >> 8), uint8((P.A * (256 - A256) + C.A * A256) >> 8));
		}
		Upload(ShapeMap, ShapeBlendPixels, NX, NY);
	}
}

void UAerosCloudManager::DumpMaps(const FString& Prefix) const
{
	if (TexW <= 0 || TexH <= 0) return;
	struct FChannel { const TArray<FColor>* Pixels; int32 Index; const TCHAR* Name; };
	const FChannel Channels[] = {
		{ &WeatherPixels, 0, TEXT("cover") }, { &WeatherPixels, 1, TEXT("base") }, { &WeatherPixels, 2, TEXT("top") }, { &WeatherPixels, 3, TEXT("precip") },
		{ &ShapePixels, 0, TEXT("anvil") }, { &ShapePixels, 1, TEXT("updraft") }, { &ShapePixels, 2, TEXT("gust") }, { &ShapePixels, 3, TEXT("conv") },
	};
	for (const FChannel& C : Channels)
	{
		if (C.Pixels->Num() != TexW * TexH) continue;
		TArray<FColor> Grey;
		Grey.SetNumUninitialized(TexW * TexH);
		for (int32 K = 0; K < Grey.Num(); ++K)
		{
			const FColor& P = (*C.Pixels)[K];
			const uint8 V = C.Index == 0 ? P.R : (C.Index == 1 ? P.G : (C.Index == 2 ? P.B : P.A));
			Grey[K] = FColor(V, V, V, 255);
		}
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(TexW, TexH, Grey, Png);
		FFileHelper::SaveArrayToFile(Png, *(FPaths::ProjectSavedDir() / TEXT("AerosDebug") / (Prefix + TEXT("_") + C.Name + TEXT(".png"))));
	}
}

void UAerosCloudManager::UpdateShapeMap(const FAerosSnapshot& Snap)
{
	const int32 NX = Snap.NX, NY = Snap.NY;
	const float CellKm = Snap.CellM * 0.001f;
	auto Byte = [](float V) { return uint8(FMath::Clamp(V, 0.f, 1.f) * 255.f + 0.5f); };

	// --- Anvils: deep storms spread their top downwind (500 hPa wind), widening with distance
	FMemory::Memzero(AnvilAcc.GetData(), AnvilAcc.Num() * sizeof(float));
	FVector2D Dir(Snap.Synoptic.Wind500.X, Snap.Synoptic.Wind500.Y);   // sim frame: x east (I), y north (J)
	const float Upper = float(Dir.Size());
	Dir = Upper > 0.5f ? Dir / Upper : FVector2D(1.0, 0.0);
	int32 Sources = 0;
	for (int32 J = 0; J < NY && Sources < 600; ++J)
	{
		for (int32 I = 0; I < NX && Sources < 600; ++I)
		{
			const FAerosSnapCell& C = Snap.Cells[I + J * NX];
			if (C.CloudTop < 9000.f || C.Conv < 0.35f) continue; // only mature cumulonimbus reach the tropopause
			++Sources;
			const float Strength = FMath::Clamp((C.CloudTop - 9000.f) / 4000.f, 0.f, 1.f) * FMath::Clamp((C.Conv - 0.35f) * 2.5f, 0.f, 1.f);
			// Stronger upper wind and stronger storms = longer anvils (15-70 km)
			const float LengthKm = 15.f + 35.f * Strength + 0.8f * FMath::Min(Upper, 20.f);
			const int32 Steps = FMath::Max(2, int32(LengthKm / CellKm));
			// Fans out and curves like the voxel anvils (same AnvilBend): no parallel straight bands
			float Angle0 = 0.f, Turn = 0.f;
			FAerosCloudVolume::AnvilBend(Snap.GridToWorld(I + 0.5f, J + 0.5f), Angle0, Turn);
			const float BaseAngle = FMath::Atan2(float(Dir.Y), float(Dir.X));
			float PathX = I + 0.5f, PathY = J + 0.5f;
			for (int32 Step = -2; Step <= Steps; ++Step)
			{
				const float Along = float(Step) * CellKm;
				const float Fade = Step < 0 ? 0.6f : FMath::Sqrt(1.f - float(Step) / float(Steps + 1));
				const float RadiusCells = (3.f + 0.18f * FMath::Max(Along, 0.f)) / CellKm;
				const float Ang = BaseAngle + Angle0 + Turn * FMath::Max(Along, 0.f) / LengthKm;
				float CX = I + 0.5f + FMath::Cos(Ang) * Along / CellKm;
				float CY = J + 0.5f + FMath::Sin(Ang) * Along / CellKm;
				if (Step >= 0)
				{
					CX = PathX;
					CY = PathY;
					PathX += FMath::Cos(Ang);
					PathY += FMath::Sin(Ang);
				}
				const int32 R = FMath::CeilToInt(RadiusCells);
				for (int32 DY = -R; DY <= R; ++DY)
				{
					const int32 Y = int32(CY) + DY;
					if (Y < 0 || Y >= NY) continue;
					for (int32 DX = -R; DX <= R; ++DX)
					{
						const int32 X = int32(CX) + DX;
						if (X < 0 || X >= NX) continue;
						const float D2 = (FMath::Square(X + 0.5f - CX) + FMath::Square(Y + 0.5f - CY)) / FMath::Square(RadiusCells);
						if (D2 >= 1.f) continue;
						float& Acc = AnvilAcc[X + Y * NX];
						Acc = FMath::Max(Acc, Strength * Fade * (1.f - D2 * D2));
					}
				}
			}
		}
	}

	// --- Gust fronts (shelf clouds): surface convergence next to heavy rain (cold outflow edge)
	const float Inv2Dx = 1.f / (2.f * Snap.CellM);
	for (int32 J = 0; J < NY; ++J)
	{
		const int32 Row = (NY - 1 - J) * NX; // texture V grows with world +Y (= south), like the weather map
		for (int32 I = 0; I < NX; ++I)
		{
			const FAerosSnapCell& C = Snap.Cells[I + J * NX];
			const float Div = (Snap.At(I + 1, J).Us - Snap.At(I - 1, J).Us) * Inv2Dx + (Snap.At(I, J + 1).Vs - Snap.At(I, J - 1).Vs) * Inv2Dx;
			float RainNear = 0.f;
			for (int32 DY = -3; DY <= 3; ++DY)
				for (int32 DX = -3; DX <= 3; ++DX)
					RainNear = FMath::Max(RainNear, Snap.At(I + DX, J + DY).PrecipRate);
			const float Gust = FMath::Clamp(-Div * 1500.f, 0.f, 1.f) * FMath::Clamp(RainNear / 15.f, 0.f, 1.f) * (C.PrecipRate < 20.f ? 1.f : 0.3f);
			ShapePixels[Row + I] = FColor(Byte(AnvilAcc[I + J * NX]), Byte(C.W / 30.f), Byte(Gust), Byte(C.Conv));
		}
	}
}

void UAerosCloudManager::UpdateParameterCollection(float DeltaTime)
{
	// Lightning flash: driven by the lightning actors, stroke by stroke (they know the timing)
	if (PendingFlash > 0.f && PendingFlash >= Flash - DeltaTime * 12.f) FlashLocation = PendingLocation;
	Flash = FMath::Max(PendingFlash, Flash - DeltaTime * 12.f);
	PendingFlash = 0.f;
	Flashes = PendingFlashes;
	PendingFlashes.Reset();

	UWorld* World = Owner->GetWorld();
	if (!Collection || !World) return;
	UMaterialParameterCollectionInstance* MPC = World->GetParameterCollectionInstance(Collection);
	if (!MPC) return;

	const FAerosWeatherSample S = Owner->GetWeatherAtLocation(Owner->GetViewerLocation());
	const bool bSnow = S.PrecipitationType == EAerosPrecipType::Snow || S.PrecipitationType == EAerosPrecipType::Sleet;
	const bool bHail = S.PrecipitationType == EAerosPrecipType::Hail;
	const float Intensity = FMath::Clamp(FMath::Sqrt(S.PrecipitationRate / 50.f), 0.f, 1.f);

	const float Puddles = FMath::Clamp(S.FloodDepth * 100.f, 0.f, 1.f);
	MPC->SetScalarParameterValue(TEXT("AerosWetness"), FMath::Max(S.Wetness, Puddles));
	MPC->SetScalarParameterValue(TEXT("AerosSnowDepth"), S.SnowDepth);
	MPC->SetScalarParameterValue(TEXT("AerosHailCover"), S.HailCover);
	MPC->SetScalarParameterValue(TEXT("AerosRainIntensity"), bSnow ? 0.f : Intensity);
	MPC->SetScalarParameterValue(TEXT("AerosSnowIntensity"), bSnow ? Intensity : 0.f);
	MPC->SetScalarParameterValue(TEXT("AerosHailIntensity"), bHail ? Intensity : 0.f);
	MPC->SetScalarParameterValue(TEXT("AerosCloudCover"), S.CloudCover);
	MPC->SetScalarParameterValue(TEXT("AerosTemperature"), S.Temperature);
	MPC->SetScalarParameterValue(TEXT("AerosWindSpeed"), S.WindSpeed);
	MPC->SetScalarParameterValue(TEXT("AerosLightningFlash"), Flash);
	MPC->SetScalarParameterValue(TEXT("AerosFogDensity"), FMath::Clamp(1.f - S.Visibility / 20000.f, 0.f, 1.f));
	MPC->SetScalarParameterValue(TEXT("AerosFloodDepth"), S.FloodDepth);
	MPC->SetScalarParameterValue(TEXT("AerosDust"), S.Dust);
	MPC->SetScalarParameterValue(TEXT("AerosAshDepth"), S.AshDepth);
	MPC->SetScalarParameterValue(TEXT("AerosAshFall"), S.AshFall);
	MPC->SetScalarParameterValue(TEXT("AerosBlowingSnow"), S.BlowingSnow);
	MPC->SetScalarParameterValue(TEXT("AerosShake"), Owner->GetGroundShakingAt(Owner->GetViewerLocation()));
	MPC->SetScalarParameterValue(TEXT("AerosSeaLevel"), S.SeaLevelAnomaly);
	MPC->SetVectorParameterValue(TEXT("AerosWind"), FLinearColor(float(S.Wind.X), float(S.Wind.Y), float(S.Wind.Z), S.WindSpeed));
	const FVector4 D = Owner->GetDomainRect();
	MPC->SetVectorParameterValue(TEXT("AerosDomain"), FLinearColor(float(D.X), float(D.Y), float(D.Z), float(D.W)));
}
