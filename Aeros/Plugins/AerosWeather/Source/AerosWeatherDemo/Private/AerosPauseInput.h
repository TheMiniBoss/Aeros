// Copyright Aeros. All Rights Reserved.
#pragma once

#include "GameFramework/PlayerController.h"

namespace AerosPauseInput
{
	inline void SetFreeCursor(APlayerController* PC, bool bFree)
	{
		PC->bShowMouseCursor = bFree;
		if (bFree)
		{
			FInputModeGameAndUI Mode;
			Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			Mode.SetHideCursorDuringCapture(false);
			PC->SetInputMode(Mode);
		}
		else
		{
			PC->SetInputMode(FInputModeGameOnly());
		}
	}
}
