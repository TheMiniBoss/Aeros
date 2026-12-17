// Copyright Aeros. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "AerosTypes.h"
#include "AerosWeatherRecording.generated.h"

USTRUCT()
struct FAerosRecordedAction
{
	GENERATED_BODY()
	UPROPERTY() double At = 0;
	UPROPERTY() uint8 Type = 0;
	UPROPERTY() FVector Position = FVector::ZeroVector;
	UPROPERTY() FVector4 Args = FVector4(0,0,0,0);
	UPROPERTY() FAerosSynopticState Custom;
	UPROPERTY() TArray<FAerosWaterRegion> Water;
	UPROPERTY() TArray<FAerosDesertRegion> Desert;
	UPROPERTY() TArray<float> Heights;
};

UCLASS()
class AEROSWEATHER_API UAerosWeatherRecording : public USaveGame
{
	GENERATED_BODY()
public:
	UPROPERTY() int32 Version = 1;
	UPROPERTY() FAerosSimulationSettings Initial;
	UPROPERTY() TArray<FAerosRecordedAction> Actions;
	UPROPERTY() double Duration = 0;
	UPROPERTY() float Rate = 1;
};
