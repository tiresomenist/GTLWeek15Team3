#pragma once

#include "Engine/AActor.h"

#include "APlayerState.generated.h"

namespace Engine {

	class UAbilitySystemComponent;
	class APawn;

	// 플레이어의 GAS 소유 액터. 몸체가 바뀌어도 같은 월드에서는 ASC·AttributeSet·쿨다운을 함께 유지
	UCLASS()
	class APlayerState : public Engine::AActor {
		GENERATED_BODY()

	public:
		APlayerState();

		// 레벨의 상태 액터와 월드 없는 전환 사본에서 동일한 ASC 생성 경로 사용
		bool InitializeDefaultComponents() override;
		UAbilitySystemComponent* GetAbilitySystemComponent() const;

		// 이 상태의 ASC로 실제 Pawn을 조종하고, 첫 빙의 시 캐릭터에 맞는 AttributeSet·능력 구성
		void InitializeForPawn(APawn& Pawn);

		// 새 월드로 가져갈 AttributeSet과 쿨다운 효과 복사. 추가 상태를 가진 파생 클래스는 부모 구현부터 호출
		virtual void CopyProperties(APlayerState& Target) const;
	};

}
