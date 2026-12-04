/**
 * @file APawn.cpp
 * @brief Pawn 이동 입력의 누적과 소비를 처리합니다.
 * @ingroup Engine
 */

#include "Engine/APawn.h"
#include "Engine/APlayerController.h"

namespace Engine {

    void APawn::AddMovementInput(const FVector& WorldDirection, float ScaleValue) {
        const FVector Sum{mPendingMovementInput + WorldDirection * ScaleValue};

        if (Sum.IsFinite()) {
            mPendingMovementInput = Sum;
        }
    }

    FVector APawn::GetPendingMovementInputVector() const {
        return mPendingMovementInput;
    }

    FVector APawn::GetLastMovementInputVector() const {
        return mLastMovementInput;
    }

    FVector APawn::ConsumeMovementInputVector() {
        mLastMovementInput = mPendingMovementInput;
        mPendingMovementInput = {};

        return mLastMovementInput;
    }

	bool APawn::ShouldAutoPossessPlayer() const {
		return mAutoPossessPlayer;
	}

	void APawn::SetAutoPossessPlayer(bool AutoPossess) {
		mAutoPossessPlayer = AutoPossess;
	}

	Engine::APlayerController* APawn::GetController() const {
		Engine::APlayerController* Controller{mController.Get()};
		return Controller != nullptr && !Controller->IsPendingDestroy() ? Controller : nullptr;
	}

	Engine::APlayerState* APawn::GetPlayerState() const {
		Engine::APlayerController* Controller{GetController()};
		// 삭제 대기로 컨트롤러의 유효한 폰에서 빠진 직후에도 플레이어 상태 노출 방지
		return Controller != nullptr && Controller->GetPawn() == this ? Controller->GetPlayerState() : nullptr;
	}

    void APawn::EndPlay() {
		// 폰이 컨트롤러보다 먼저 레벨에서 제거될 때도 빙의 양쪽의 참조 해제
		if (Engine::APlayerController* Controller{GetController()}) {
			Controller->UnPossess();
		}
        mPendingMovementInput = {};
        mLastMovementInput = {};

        Engine::AActor::EndPlay();
    }

}
