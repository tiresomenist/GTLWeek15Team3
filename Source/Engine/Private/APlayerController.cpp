#include "Engine/APlayerController.h"
#include "Core/Input.h"
#include "Core/Math/FVector2.h"
#include "CoreUObject/Reflection/Cast.h"
#include "Engine/ACharacter.h"
#include "Engine/AHUD.h"
#include "Engine/APawn.h"
#include "Engine/APlayerCameraManager.h"
#include "Engine/APlayerState.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/Component/UCameraComponent.h"
#include "Engine/UGameInstance.h"
#include "Engine/UWorld.h"

#include <algorithm>
#include <cmath>

namespace Engine {

	APlayerController::APlayerController() = default;

	APlayerController::~APlayerController() = default;

	void APlayerController::BeginPlay() {
		Engine::AActor::BeginPlay();

		if (Engine::UWorld* World{GetWorld()}) {
			if (mPlayerCameraManager.Get() == nullptr) {
				mPlayerCameraManager = World->GetPlayerCameraManager();
			}
		}
	}

	void APlayerController::Input(const Core::FInput& Input, float DeltaTime) {
		Engine::AActor::Input(Input, DeltaTime);

		if (mInputMode == Engine::EPlayerInputMode::UIOnly) {
			return;
		}

		if (mUseMouseLook && !mShowMouseCursor) {
			const FVector2 MouseDelta{Input.GetMouseDelta(Core::EInputRoute::Game)};

			if (std::fabs(MouseDelta.x) > 0.0001f) {
				AddYawInput(MouseDelta.x * mMouseLookSensitivity);
			}

			if (std::fabs(MouseDelta.y) > 0.0001f) {
				AddPitchInput(-MouseDelta.y * mMouseLookSensitivity);
			}
		}

		if (Engine::APawn* Pawn{GetPawn()}) {
			if (Pawn->HasBegunPlay() && !Pawn->IsPendingDestroy()) {
				Pawn->Input(Input, DeltaTime);
			}
		}
	}

	void APlayerController::EndPlay() {
		UnPossess();
		// 컨트롤러 제거 또는 같은 월드의 재시작 때 이전 플레이의 상태 액터가 레벨에 남는 현상 방지
		if (Engine::UWorld* World{GetWorld()}; World != nullptr && GetPlayerState() != nullptr) {
			World->DestroyActor(mPlayerState);
		}
		mPlayerState = {};
		mPlayerCameraManager = {};
		mHUD = {};
		Engine::AActor::EndPlay();
	}

	bool APlayerController::Possess(Engine::APawn* InPawn) {
		if (InPawn == nullptr || InPawn->IsPendingDestroy()) {
			return false;
		}

		Engine::UWorld* World{GetWorld()};

		if (World != nullptr && InPawn->GetWorld() != World) {
			return false;
		}

		// 다른 컨트롤러가 조종하던 폰과 이 컨트롤러의 이전 폰 양쪽에서 낡은 빙의 참조 해제
		if (Engine::APlayerController* Previous{InPawn->GetController()}; Previous != nullptr && Previous != this) {
			Previous->UnPossess();
		}
		if (GetPawn() != InPawn) {
			UnPossess();
			mPawn = InPawn;
			InPawn->mController = this;
			BindPlayerStateToPawn(*InPawn);
		}
		mControlRotation = FRotator{InPawn->GetActorTransform().mRotation};

		if (World != nullptr) {
			World->SetInputTarget(InPawn);
		}

		// 빙의한 폰에 카메라 컴포넌트가 있으면 뷰 타깃으로 자동 연결
		for (const auto& Component : InPawn->GetComponents()) {
			if (Engine::UCameraComponent* Camera{CoreUObject::Cast<Engine::UCameraComponent>(Component.get())}) {
				if (World != nullptr) {
					World->SetActiveCamera(Camera);
				}

				SetViewTarget(InPawn);
				break;
			}
		}

		return true;
	}

	void APlayerController::UnPossess() {
		// 폰만 해제하므로 다음에 빙의하는 폰도 같은 컨트롤러의 플레이어 상태에 접근
		if (Engine::APawn* Pawn{mPawn.Get()}) {
			if (APlayerState* State = GetPlayerState()) {
				State->GetAbilitySystemComponent()->SetAvatarActor(nullptr);
			}
			Pawn->mController = {};
			// 계속 월드에 남아 NPC로 동작할 폰은 원래 로컬 ASC의 애니메이션 알림 연결 복구
			if (Pawn->HasBegunPlay() && !Pawn->IsPendingDestroy()) {
				if (auto* Local = Pawn->GetComponentByClass<UAbilitySystemComponent>()) {
					Local->SetAvatarActor(Pawn);
				}
			}
		}
		mPawn = {};
	}

	Engine::APawn* APlayerController::GetPawn() const {
		Engine::APawn* Pawn{CoreUObject::Cast<Engine::APawn>(mPawn.Get())};

		return Pawn != nullptr && !Pawn->IsPendingDestroy() ? Pawn : nullptr;
	}

	Engine::ACharacter* APlayerController::GetCharacter() const {
		return CoreUObject::Cast<Engine::ACharacter>(GetPawn());
	}

	void APlayerController::InitPlayerState(const CoreUObject::UClass* StateClass) {
		Engine::UWorld* World{GetWorld()};
		if (World == nullptr || GetPlayerState() != nullptr) {
			return;
		}

		// 현재 레벨에 독립된 상태 액터를 배치한 뒤, 출발 월드에서 보관한 값만 새 액터에 복원
		// 같은 컨트롤러의 재초기화 때 전환 직후의 값이 현재 플레이 중 변경된 값을 덮어쓰는 현상 방지
		Engine::APlayerState* State{CoreUObject::Cast<Engine::APlayerState>(World->SpawnActor(StateClass != nullptr ? StateClass : Engine::APlayerState::StaticClass()))};
		if (State != nullptr) {
			mPlayerState = State;
			if (const Engine::UGameInstance* Instance{GetGameInstance()}) {
				Instance->RestorePlayerStateForTravel(*State);
			}
			// 게임 모드가 없는 월드에서 배치된 컨트롤러가 먼저 빙의한 순서도 동일한 ASC 연결 사용
			if (APawn* Pawn = GetPawn()) {
				BindPlayerStateToPawn(*Pawn);
			}
		}
	}

	void APlayerController::BindPlayerStateToPawn(APawn& Pawn) {
		APlayerState* State = GetPlayerState();
		if (State == nullptr) {
			return;
		}
		// 기존 NPC나 독립 실행용 폰의 로컬 ASC는 타격 노티파이를 중복 수신하지 않도록 일시 분리
		if (auto* Local = Pawn.GetComponentByClass<UAbilitySystemComponent>()) {
			Local->SetAvatarActor(nullptr);
		}
		State->InitializeForPawn(Pawn);
	}

	Engine::APlayerState* APlayerController::GetPlayerState() const {
		Engine::APlayerState* State{mPlayerState.Get()};
		return State != nullptr && !State->IsPendingDestroy() ? State : nullptr;
	}

	const FRotator& APlayerController::GetControlRotation() const {
		return mControlRotation;
	}

	bool APlayerController::SetControlRotation(const FRotator& Rotation) {
		if (!std::isfinite(Rotation.pitch) || !std::isfinite(Rotation.yaw) || !std::isfinite(Rotation.roll)) {
			return false;
		}

		mControlRotation = Rotation;

		return true;
	}

	void APlayerController::AddYawInput(float ValueDegrees) {
		if (!std::isfinite(ValueDegrees)) {
			return;
		}

		mControlRotation.yaw += ValueDegrees;
	}

	void APlayerController::AddPitchInput(float ValueDegrees) {
		if (!std::isfinite(ValueDegrees)) {
			return;
		}

		mControlRotation.pitch = std::clamp(mControlRotation.pitch + ValueDegrees, -89.0f, 89.0f);
	}

	Engine::EPlayerInputMode APlayerController::GetInputMode() const {
		return mInputMode;
	}

	bool APlayerController::SetInputMode(Engine::EPlayerInputMode Mode) {
		mInputMode = Mode;

		return true;
	}

	bool APlayerController::ShouldShowMouseCursor() const {
		return mShowMouseCursor;
	}

	bool APlayerController::SetShowMouseCursor(bool ShowCursor) {
		mShowMouseCursor = ShowCursor;

		return true;
	}

	bool APlayerController::ShouldUseMouseLook() const {
		return mUseMouseLook;
	}

	bool APlayerController::SetUseMouseLook(bool UseMouseLook) {
		mUseMouseLook = UseMouseLook;

		return true;
	}

	float APlayerController::GetMouseLookSensitivity() const {
		return mMouseLookSensitivity;
	}

	bool APlayerController::SetMouseLookSensitivity(float Sensitivity) {
		if (!std::isfinite(Sensitivity) || Sensitivity < 0.0f) {
			return false;
		}

		mMouseLookSensitivity = Sensitivity;

		return true;
	}

	Engine::APlayerCameraManager* APlayerController::GetPlayerCameraManager() const {
		Engine::APlayerCameraManager* Manager{CoreUObject::Cast<Engine::APlayerCameraManager>(mPlayerCameraManager.Get())};

		if (Manager != nullptr && !Manager->IsPendingDestroy()) {
			return Manager;
		}

		Engine::UWorld* World{GetWorld()};

		return World != nullptr ? World->GetPlayerCameraManager() : nullptr;
	}

	void APlayerController::SetPlayerCameraManager(Engine::APlayerCameraManager* CameraManager) {
		mPlayerCameraManager = CameraManager;
	}

	Engine::AHUD* APlayerController::GetHUD() const {
		Engine::AHUD* Hud{CoreUObject::Cast<Engine::AHUD>(mHUD.Get())};

		return Hud != nullptr && !Hud->IsPendingDestroy() ? Hud : nullptr;
	}

	void APlayerController::SetHUD(Engine::AHUD* Hud) {
		mHUD = Hud;

		if (Hud != nullptr) {
			Hud->SetOwningPlayerController(this);
		}
	}

	bool APlayerController::SetViewTarget(Engine::AActor* NewViewTarget) {
		Engine::APlayerCameraManager* Manager{GetPlayerCameraManager()};

		return Manager != nullptr && Manager->SetViewTarget(NewViewTarget);
	}

}
