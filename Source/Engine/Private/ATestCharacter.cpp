#include "Engine/ATestCharacter.h"
#include "Core/Input.h"
#include "Core/Log/Log.h"
#include "Core/Math/FQuat.h"
#include "Core/Math/FRotator.h"
#include "Core/Math/FTransform.h"
#include "Core/Math/FVector2.h"
#include "CoreUObject/Reflection/Cast.h"
#include "CoreUObject/Reflection/NewObject.h"
#include "Engine/APlayerCameraManager.h"
#include "Engine/APlayerController.h"
#include "Engine/AbilitySystem/Examples/DemoPlayerLab.h"
#include "Engine/AbilitySystem/Examples/GA_Demo_Death.h"
#include "Engine/AbilitySystem/Examples/GA_Demo_MeleeSlash.h"
#include "Engine/AbilitySystem/Examples/GA_FieldJab.h"
#include "Engine/AbilitySystem/Examples/UDemoAttributeSet.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/Animation/UAnimGraphInstance.h"
#include "Engine/Component/UCameraComponent.h"
#include "Engine/Component/UCapsuleComponent.h"
#include "Engine/Component/UCharacterMovementComponent.h"
#include "Engine/Component/USkeletalMeshComponent.h"
#include "Engine/Component/USpringArmComponent.h"
#include "Engine/UWorld.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Engine {

	namespace {
		DEFINE_LOG_CATEGORY_STATIC(LogCharacterAbilities, Log, All);
		constexpr float DegreesToRadians = 3.14159265358979323846f / 180.0f;
	}

	ATestCharacter::ATestCharacter() = default;

	ATestCharacter::~ATestCharacter() = default;

	bool ATestCharacter::InitializeDefaultComponents() {
		if (!Engine::ACharacter::InitializeDefaultComponents()) {
			return false;
		}

		if (Engine::USkeletalMeshComponent* Mesh{GetMesh()}) {
			// 캐릭터 메시의 정면이 캡슐의 전방 축과 일치하도록 회전 보정
			Mesh->SetTransform(FTransform{FVector{0.0f, 0.0f, -0.90f}, FQuat{FRotator{0.0f, 90.0f, 0.0f}}, FVector{1.0f, 1.0f, 1.0f}});
		}

		if (Engine::UCharacterMovementComponent* Movement{GetCharacterMovement()}) {
			Movement->SetMaxWalkSpeed(mJogSpeed);
			Movement->SetMaxAcceleration(24.0f);
			Movement->SetBrakingDecelerationWalking(24.0f);
			Movement->SetJumpZVelocity(6.0f);
			Movement->SetGravityScale(1.5f);
			Movement->SetOrientRotationToMovement(true);
			Movement->SetRotationRateYaw(540.0f);
		}

		if (Engine::USpringArmComponent* Boom{GetCameraBoom()}) {
			Boom->SetTargetArmLength(mCameraDistance);
			Boom->SetTargetOffset({0.0f, 0.0f, mCameraTargetHeight});
		}

		ApplyDefaultCharacterAssets();

		return true;
	}

	void ATestCharacter::BeginPlay() {
		Engine::ACharacter::BeginPlay();

		mCrouching = false;
		mDancing = false;

		ApplyDefaultCharacterAssets();

		if (Engine::USpringArmComponent* Boom{GetCameraBoom()}) {
			Boom->SetTargetArmLength(mCameraDistance);
			Boom->SetTargetOffset({0.0f, 0.0f, mCameraTargetHeight});
			Boom->SetControlRotation(FRotator{-12.0f, FRotator{GetActorTransform().mRotation}.yaw, 0.0f});
			Boom->UpdateDesiredArmLocation(0.0f);
		}

		if (Engine::UWorld* World{GetWorld()}) {
			// 플레이어 컨트롤러가 있으면 실제로 빙의된 폰만 입력과 카메라를 소유
			const Engine::APlayerController* Controller{World->GetFirstPlayerController()};
			bool ShouldActivateCamera{};

			if (Controller != nullptr) {
				ShouldActivateCamera = (Controller->GetPawn() == this);
			} else {
				if (World->GetInputTarget() == nullptr) {
					World->SetInputTarget(this);
				}

				ShouldActivateCamera = (World->GetInputTarget() == this);
			}

			if (mAutoActivateCamera && ShouldActivateCamera) {
				if (Engine::UCameraComponent* Camera{GetFollowCamera()}) {
					World->SetActiveCamera(Camera);

					if (Engine::APlayerCameraManager* CameraManager{World->GetPlayerCameraManager()}) {
						CameraManager->SetViewTarget(this);
					}
				}
			}
		}

		// 빙의된 플레이어는 컨트롤러가 상태 ASC를 이미 구성. 독립된 데모 캐릭터만 자체 ASC 생성
		if (GetPlayerState() == nullptr) {
			auto* Local = GetComponentByClass<UAbilitySystemComponent>();
			if (Local == nullptr && AddComponent(CoreUObject::NewObject<UAbilitySystemComponent>())) {
				Local = GetComponentByClass<UAbilitySystemComponent>();
			}
			if (Local != nullptr) {
				InitializePlayerAbilities(*Local);
			}
		}

		UpdateAnimationParameters();
	}

	void ATestCharacter::InitializePlayerAbilities(UAbilitySystemComponent& AbilitySystem) {
		// 필드와 보스방의 목업은 같은 체력·마나 세트 사용. 새 맵에서 이미 복원한 속성값은 그대로 재사용
		if (AbilitySystem.HasAttributeSets() && AbilitySystem.GetAttributeSet<UDemoAttributeSet>() == nullptr) {
			return;
		}
		auto* Stats = AbilitySystem.InitAttributeSet<UDemoAttributeSet>();
		if (Stats == nullptr) {
			return;
		}
		const auto* AttackClass = mEnableFieldJab ? GA_FieldJab::StaticClass() : GA_Demo_MeleeSlash::StaticClass();
		if (const auto* Old = AbilitySystem.FindAbilitySpecByTag(TAG_Demo_Ability_Attack_Melee); Old != nullptr && Old->AbilityClass != AttackClass) {
			AbilitySystem.ClearAbility(Old->Handle);
		}
		AbilitySystem.GiveAbility(AttackClass);
		const auto Death = AbilitySystem.GiveAbility(GA_Demo_Death::StaticClass());
		// 사망 능력 인스턴스는 새 월드에서 다시 부여. 체력 0인 새 아바타에도 사망 태그와 공격 차단 연결
		if (Stats->GetHealth() <= 0.f && !AbilitySystem.HasMatchingGameplayTag(TAG_Demo_State_Dead)) {
			AbilitySystem.TryActivateAbility(Death);
		}
		if (mEnableGASPlayerLab) {
			SetupDemoPlayerLab(AbilitySystem);
		}
	}

	void ATestCharacter::Tick(float DeltaTime) {
		Engine::ACharacter::Tick(DeltaTime);

		if (!HasBegunPlay()) {
			return;
		}

		if (Engine::USpringArmComponent* Boom{GetCameraBoom()}) {
			const float TargetZ{mCrouching ? (mCameraTargetHeight * 0.45f) : mCameraTargetHeight};
			Boom->SetTargetOffset({0.0f, 0.0f, TargetZ});
		}

		UpdateAnimationParameters();
	}

	void ATestCharacter::Input(const Core::FInput& Input, float DeltaTime) {
		Engine::APawn::Input(Input, DeltaTime);

		if (auto* ASC = UAbilitySystemComponent::Find(this)) {
			if (mEnableGASPlayerLab) InputDemoPlayerLab(*ASC, Input);
			if (Input.WasPressed(Core::EKey::F, Core::EInputRoute::Game)) {
				// 입력 시점에는 능력만 시작. 빗맞음과 명중은 손이 뻗는 타격 알림 시점에 판정하므로 아래 로그는 활성화 결과
				const auto Result = ASC->TryActivateAbilityByTag(TAG_Demo_Ability_Attack_Melee);
				if (Result == EAbilityActivationResult::CannotAffordCost) {
					MACAW_LOG(LogCharacterAbilities, Log, "GA_Demo_MeleeSlash: CannotAffordCost (insufficient mana)");
				} else {
					MACAW_LOG(LogCharacterAbilities, Log, "{}: {}", mEnableFieldJab ? "GA_FieldJab" : "GA_Demo_MeleeSlash", ToString(Result));
				}
				if (mEnableGASPlayerLab) LogDemoPlayerLabStats(ASC, "F");
			}
		}

		Engine::USpringArmComponent* Boom{GetCameraBoom()};
		const FVector2 MouseDelta{Input.GetMouseDelta(Core::EInputRoute::Game)};

		if (Boom != nullptr) {
			if (std::fabs(MouseDelta.x) > 0.0001f) {
				Boom->AddControlYawInput(MouseDelta.x * mLookSensitivity);
			}

			if (std::fabs(MouseDelta.y) > 0.0001f) {
				Boom->AddControlPitchInput(-MouseDelta.y * mLookSensitivity);
			}
		}

		if (Input.WasPressed(Core::EKey::C, Core::EInputRoute::Game)) {
			mCrouching = !mCrouching;

			if (mCrouching) {
				mDancing = false;
			}
		}

		if (Input.WasPressed(Core::EKey::G, Core::EInputRoute::Game)) {
			mDancing = !mDancing;

			if (mDancing) {
				mCrouching = false;
			}
		}

		float ForwardInput{};
		float RightInput{};

		if (Input.IsDown(Core::EKey::W, Core::EInputRoute::Game)) {
			ForwardInput += 1.0f;
		}

		if (Input.IsDown(Core::EKey::S, Core::EInputRoute::Game)) {
			ForwardInput -= 1.0f;
		}

		if (Input.IsDown(Core::EKey::D, Core::EInputRoute::Game)) {
			RightInput += 1.0f;
		}

		if (Input.IsDown(Core::EKey::A, Core::EInputRoute::Game)) {
			RightInput -= 1.0f;
		}

		const bool HasMoveInput{std::fabs(ForwardInput) > 0.0001f || std::fabs(RightInput) > 0.0001f};

		if (HasMoveInput) {
			mDancing = false;
		}

		const bool Sprinting{Input.IsDown(Core::EKey::Shift, Core::EInputRoute::Game) || Input.IsDown(Core::EKey::LeftShift, Core::EInputRoute::Game) || Input.IsDown(Core::EKey::RightShift, Core::EInputRoute::Game)};

		if (Engine::UCharacterMovementComponent* Movement{GetCharacterMovement()}) {
			const float TargetSpeed{mCrouching ? mCrouchSpeed : (Sprinting ? mSprintSpeed : mJogSpeed)};
			Movement->SetMaxWalkSpeed(TargetSpeed);
		}

		if (HasMoveInput && !mDancing) {
			const float CameraYaw{Boom != nullptr ? Boom->GetControlRotation().yaw : FRotator{GetActorTransform().mRotation}.yaw};
			const float YawRadians{CameraYaw * DegreesToRadians};
			const FVector Forward{std::cos(YawRadians), std::sin(YawRadians), 0.0f};
			const FVector Right{-Forward.y, Forward.x, 0.0f};
			FVector MoveDirection{Forward * ForwardInput + Right * RightInput};

			if (MoveDirection.LengthSquared() > 1.0f) {
				MoveDirection = MoveDirection.Normalized();
			}

			AddMovementInput(MoveDirection, 1.0f);
		}

		if (Input.WasPressed(Core::EKey::Space, Core::EInputRoute::Game)) {
			mCrouching = false;
			mDancing = false;
			Jump();
		}

		if (Input.WasReleased(Core::EKey::Space, Core::EInputRoute::Game)) {
			StopJumping();
		}
	}

	void ATestCharacter::EndPlay() {
		mCrouching = false;
		mDancing = false;
		Engine::ACharacter::EndPlay();
	}

	const Core::FString& ATestCharacter::GetDefaultMeshPath() const {
		return mDefaultMeshPath;
	}

	bool ATestCharacter::SetDefaultMeshPath(const Core::FString& Path) {
		if (Path.find('\0') != Core::FString::npos) {
			return false;
		}

		mDefaultMeshPath = Path;

		if (Engine::USkeletalMeshComponent* Mesh{GetMesh()}) {
			Mesh->SetMeshPath(mDefaultMeshPath);
		}

		return true;
	}

	const Core::FString& ATestCharacter::GetDefaultSkeletonPath() const {
		return mDefaultSkeletonPath;
	}

	bool ATestCharacter::SetDefaultSkeletonPath(const Core::FString& Path) {
		if (Path.find('\0') != Core::FString::npos) {
			return false;
		}

		mDefaultSkeletonPath = Path;

		if (Engine::USkeletalMeshComponent* Mesh{GetMesh()}) {
			Mesh->SetSkeletonPath(mDefaultSkeletonPath);
		}

		return true;
	}

	const Core::FString& ATestCharacter::GetDefaultAnimGraphPath() const {
		return mDefaultAnimGraphPath;
	}

	bool ATestCharacter::SetDefaultAnimGraphPath(const Core::FString& Path) {
		if (Path.find('\0') != Core::FString::npos) {
			return false;
		}

		mDefaultAnimGraphPath = Path;

		if (Engine::USkeletalMeshComponent* Mesh{GetMesh()}) {
			if (!mDefaultAnimGraphPath.empty()) {
				Mesh->SetAnimClass("UAnimGraphInstance");

				if (Engine::UAnimGraphInstance* Graph{CoreUObject::Cast<Engine::UAnimGraphInstance>(Mesh->GetAnimInstance())}) {
					Graph->SetAnimGraph(mDefaultAnimGraphPath);
				}
			}
		}

		return true;
	}

	float ATestCharacter::GetJogSpeed() const {
		return mJogSpeed;
	}

	bool ATestCharacter::SetJogSpeed(float Speed) {
		if (!std::isfinite(Speed) || Speed <= 0.0f) {
			return false;
		}

		mJogSpeed = Speed;

		return true;
	}

	float ATestCharacter::GetSprintSpeed() const {
		return mSprintSpeed;
	}

	bool ATestCharacter::SetSprintSpeed(float Speed) {
		if (!std::isfinite(Speed) || Speed <= 0.0f) {
			return false;
		}

		mSprintSpeed = Speed;

		return true;
	}

	float ATestCharacter::GetCrouchSpeed() const {
		return mCrouchSpeed;
	}

	bool ATestCharacter::SetCrouchSpeed(float Speed) {
		if (!std::isfinite(Speed) || Speed <= 0.0f) {
			return false;
		}

		mCrouchSpeed = Speed;

		return true;
	}

	float ATestCharacter::GetCameraDistance() const {
		return mCameraDistance;
	}

	bool ATestCharacter::SetCameraDistance(float Distance) {
		if (!std::isfinite(Distance) || Distance < 0.5f) {
			return false;
		}

		mCameraDistance = Distance;

		if (Engine::USpringArmComponent* Boom{GetCameraBoom()}) {
			Boom->SetTargetArmLength(mCameraDistance);
		}

		return true;
	}

	float ATestCharacter::GetCameraTargetHeight() const {
		return mCameraTargetHeight;
	}

	bool ATestCharacter::SetCameraTargetHeight(float Height) {
		if (!std::isfinite(Height)) {
			return false;
		}

		mCameraTargetHeight = Height;

		if (Engine::USpringArmComponent* Boom{GetCameraBoom()}) {
			Boom->SetTargetOffset({0.0f, 0.0f, mCameraTargetHeight});
		}

		return true;
	}

	float ATestCharacter::GetLookSensitivity() const {
		return mLookSensitivity;
	}

	bool ATestCharacter::SetLookSensitivity(float Sensitivity) {
		if (!std::isfinite(Sensitivity) || Sensitivity < 0.0f) {
			return false;
		}

		mLookSensitivity = Sensitivity;

		return true;
	}

	bool ATestCharacter::ShouldAutoActivateCamera() const {
		return mAutoActivateCamera;
	}

	bool ATestCharacter::SetAutoActivateCamera(bool AutoActivate) {
		mAutoActivateCamera = AutoActivate;

		return true;
	}

	void ATestCharacter::ApplyDefaultCharacterAssets() {
		Engine::USkeletalMeshComponent* Mesh{GetMesh()};

		if (Mesh == nullptr) {
			return;
		}

		if (Mesh->GetMeshPath().empty() && !mDefaultMeshPath.empty()) {
			Mesh->SetMeshPath(mDefaultMeshPath);
		}

		if (Mesh->GetSkeletonPath().empty() && !mDefaultSkeletonPath.empty()) {
			Mesh->SetSkeletonPath(mDefaultSkeletonPath);
		}

		if (!mDefaultAnimGraphPath.empty()) {
			if (Mesh->GetAnimClass().empty()) {
				Mesh->SetAnimClass("UAnimGraphInstance");
			}

			if (Engine::UAnimGraphInstance* Graph{CoreUObject::Cast<Engine::UAnimGraphInstance>(Mesh->GetAnimInstance())}) {
				if (Graph->GetAnimGraph().empty()) {
					Graph->SetAnimGraph(mDefaultAnimGraphPath);
				}
			}
		}
	}

	void ATestCharacter::UpdateAnimationParameters() {
		Engine::USkeletalMeshComponent* Mesh{GetMesh()};
		const Engine::UCharacterMovementComponent* Movement{GetCharacterMovement()};

		if (Mesh == nullptr || Movement == nullptr) {
			return;
		}

		const FVector& Velocity{Movement->GetVelocity()};
		const float HorizontalSpeed{std::hypot(Velocity.x, Velocity.y)};
		const bool IsInAir{Movement->IsFalling()};
		const Engine::USpringArmComponent* Boom{GetCameraBoom()};
		const float PitchDegrees{Boom != nullptr ? Boom->GetControlRotation().pitch : 0.0f};

		Mesh->SetAnimGraphFloat("Speed", HorizontalSpeed);
		Mesh->SetAnimGraphFloat("VerticalSpeed", Velocity.z);
		Mesh->SetAnimGraphFloat("AimPitch", std::clamp(PitchDegrees / 35.0f, -1.0f, 1.0f));
		Mesh->SetAnimGraphFloat("AimWeight", std::clamp(1.0f - HorizontalSpeed / 5.0f, 0.45f, 1.0f));
		Mesh->SetAnimGraphBool("IsInAir", IsInAir);
		Mesh->SetAnimGraphBool("IsCrouching", mCrouching);
		Mesh->SetAnimGraphBool("IsSwimming", false);
		Mesh->SetAnimGraphBool("IsAiming", false);
		Mesh->SetAnimGraphBool("WantsAction", false);
		Mesh->SetAnimGraphBool("IsDancing", mDancing);
		const auto* ASC = UAbilitySystemComponent::Find(this);
		const bool Dead = ASC && ASC->HasMatchingGameplayTag(TAG_Demo_State_Dead);
		Mesh->SetAnimGraphBool("IsDead", Dead);
		Mesh->SetAnimGraphBool("WantsHit", !Dead && ASC && ASC->HasMatchingGameplayTag(TAG_Demo_State_Stunned));
	}

}
