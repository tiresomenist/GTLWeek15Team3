#include "Engine/APlayerState.h"
#include "Engine/APawn.h"
#include "Engine/AbilitySystem/CharacterBase/UCharacterBaseAttributeSet.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"

namespace Engine {

	APlayerState::APlayerState() {
		// 지속 효과의 시간 갱신은 ASC의 컴포넌트 Tick이 담당하므로 상태 액터의 중복 Tick 생략
		GetPrimaryActorTick().SetCanEverTick(false);
	}

	bool APlayerState::InitializeDefaultComponents() {
		// 파생 클래스나 직렬화된 상태에 이미 ASC가 있을 때에도 플레이어당 단일 컴포넌트 유지
		if (GetAbilitySystemComponent() != nullptr) {
			return true;
		}
		auto AbilitySystem{CoreUObject::NewObject<UAbilitySystemComponent>()};
		AbilitySystem->SetName("AbilitySystemComponent");
		return AddComponent(std::move(AbilitySystem));
	}

	UAbilitySystemComponent* APlayerState::GetAbilitySystemComponent() const {
		return GetComponentByClass<UAbilitySystemComponent>();
	}

	void APlayerState::InitializeForPawn(APawn& Pawn) {
		auto* AbilitySystem{GetAbilitySystemComponent()};
		AbilitySystem->SetAvatarActor(&Pawn);

		// 목업이나 전용 캐릭터가 선택한 세트·능력을 상태 소유 ASC에 등록할 기회 제공
		Pawn.InitializePlayerAbilities(*AbilitySystem);
		if (!AbilitySystem->HasAttributeSets()) {
			// 전용 세트가 없는 일반 플레이어의 첫 생성에만 공용 세트 등록. 복원된 체력 0도 유효한 전투 결과
			if (auto* Attributes{AbilitySystem->InitAttributeSet<UCharacterBaseAttributeSet>()}) {
				Attributes->InitMaxHealth(100.f);
				Attributes->InitHealth(100.f);
			}
		}
	}

	void APlayerState::CopyProperties(APlayerState& Target) const {
		// Actor 참조 대신 GAS의 등록 세트와 남은 쿨다운을 대상 상태의 ASC에 인계
		const auto* SourceASC{GetAbilitySystemComponent()};
		auto* TargetASC{Target.GetAbilitySystemComponent()};
		if (SourceASC != nullptr && TargetASC != nullptr) {
			SourceASC->CopyTravelStateTo(*TargetASC);
		}
	}

}
