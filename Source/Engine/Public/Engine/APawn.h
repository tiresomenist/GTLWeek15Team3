/**
 * @file APawn.h
 * @brief 조작 입력을 누적하고 소비하는 액터입니다.
 * @ingroup Engine
 */

#pragma once

#include "Core/Math/FVector.h"
#include "Engine/AActor.h"
#include "APawn.generated.h"

namespace Engine {

	class APlayerController;
	class APlayerState;
	class UAbilitySystemComponent;

    /** @brief 이동 컴포넌트와 공유하는 런타임 입력을 보관합니다. */
    UCLASS()
    class APawn : public Engine::AActor {
        GENERATED_BODY()

    public:
        /** @brief 월드 방향에 배율을 곱해 대기 입력에 더합니다. 합계는 유한한 경우에만 저장합니다. */
        void AddMovementInput(const FVector& WorldDirection, float ScaleValue = 1.0f);

        /** @brief 아직 소비하지 않은 입력의 합을 반환합니다. */
        FVector GetPendingMovementInputVector() const;

        /** @brief 마지막 소비 시 반환한 입력을 조회합니다. */
        FVector GetLastMovementInputVector() const;

        /** @brief 대기 입력을 반환하고 마지막 입력으로 저장한 뒤 대기 입력을 비웁니다. */
        FVector ConsumeMovementInputVector();

		// 플레이어 시작 시 이 폰을 자동으로 빙의할지 반환
		bool ShouldAutoPossessPlayer() const;

		// 플레이어 시작 시 자동 빙의 여부를 설정
		void SetAutoPossessPlayer(bool AutoPossess);

		// 빙의한 컨트롤러와 그 플레이어 상태 조회. 배치 클래스가 같은 일반 적이나 해제된 폰은 빈 참조
		Engine::APlayerController* GetController() const;
		Engine::APlayerState* GetPlayerState() const;

        void EndPlay() override;

	protected:
		// PlayerState 소유 ASC에 이 폰의 전용 세트와 능력을 등록하는 확장점. 기본 폰은 상태의 공용 세트 사용
		virtual void InitializePlayerAbilities(Engine::UAbilitySystemComponent&) {}

    private:
		friend class APlayerController;
		friend class APlayerState;

		// Possess와 UnPossess가 양쪽을 함께 갱신하는 런타임 참조. 폰에는 플레이어 상태 사본을 두지 않는 구조
		CoreUObject::TObjectRef<Engine::APlayerController> mController{};

		UPROPERTY(Edit, Serialize, Category = "Pawn", Getter = ShouldAutoPossessPlayer, Setter = SetAutoPossessPlayer)
		bool mAutoPossessPlayer{};

        FVector mPendingMovementInput{};
        FVector mLastMovementInput{};
    };

}
