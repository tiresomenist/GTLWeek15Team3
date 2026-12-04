#include "Engine/AGameMode.h"
#include "CoreUObject/Reflection/Cast.h"
#include "CoreUObject/Reflection/FReflectionRegistry.h"
#include "CoreUObject/Reflection/NewObject.h"
#include "Engine/AHUD.h"
#include "Engine/APawn.h"
#include "Engine/APlayerCameraManager.h"
#include "Engine/APlayerController.h"
#include "Engine/APlayerStart.h"
#include "Engine/APlayerState.h"
#include "Engine/UGameInstance.h"
#include "Engine/ULevel.h"
#include "Engine/UWorld.h"

namespace Engine {

	namespace {
		const CoreUObject::UClass* FindActorClassByName(const Core::FString& ClassName, const CoreUObject::UClass* ExpectedBase) {
			if (ClassName.empty() || ExpectedBase == nullptr) {
				return nullptr;
			}

			const CoreUObject::UClass* Class{CoreUObject::FReflectionRegistry::FindClass(ClassName)};

			if (Class == nullptr && ClassName.find("::") == Core::FString::npos) {
				Class = CoreUObject::FReflectionRegistry::FindClass("Engine::" + ClassName);
			}

			if (Class == nullptr || !Class->CanCreate() || !Class->IsChildOf(ExpectedBase)) {
				return nullptr;
			}

			return Class;
		}
	}

	AGameMode::AGameMode() = default;

	AGameMode::~AGameMode() = default;

	void AGameMode::InitGame(const Core::FString& IncomingPlayerStartTag) {
		Engine::UWorld* World{GetWorld()};

		if (World == nullptr) {
			return;
		}

		Engine::APlayerController* Controller{EnsurePlayerController()};

		if (Controller == nullptr) {
			return;
		}

		Controller->SetPlayerCameraManager(World->GetPlayerCameraManager());
		// 생성 가능한 APlayerState 파생 클래스만 선택. 클래스 설정이 비었거나 유효하지 않으면 기본 상태 사용
		// 새 폰의 첫 빙의 시점부터 전환 전 값을 조회할 수 있도록 RestartPlayer 전에 생성 및 복원
		Controller->InitPlayerState(FindActorClassByName(mPlayerStateClassName, Engine::APlayerState::StaticClass()));

		Engine::AHUD* Hud{EnsureHUD(Controller)};

		if (Hud != nullptr) {
			Controller->SetHUD(Hud);
		}

		RestartPlayer(Controller, IncomingPlayerStartTag);
	}

	Engine::APlayerStart* AGameMode::ChoosePlayerStart(const Core::FString& IncomingPlayerStartTag) const {
		Engine::UWorld* World{GetWorld()};

		if (World == nullptr || World->GetPersistentLevel() == nullptr) {
			return nullptr;
		}

		Core::FString EffectiveTag{IncomingPlayerStartTag};

		if (EffectiveTag.empty()) {
			if (const Engine::UGameInstance* GameInstance{GetGameInstance()}) {
				EffectiveTag = GameInstance->GetPlayerStartTagOverride();
			}
		}

		Engine::APlayerStart* FirstStart{};
		Engine::APlayerStart* MatchedStart{};

		for (const auto& Actor : World->GetPersistentLevel()->GetActors()) {
			Engine::APlayerStart* Start{CoreUObject::Cast<Engine::APlayerStart>(Actor.get())};

			if (Start == nullptr || Start->IsPendingDestroy()) {
				continue;
			}

			if (FirstStart == nullptr) {
				FirstStart = Start;
			}

			if (!EffectiveTag.empty() && Start->GetPlayerStartTag() == EffectiveTag) {
				MatchedStart = Start;
				break;
			}
		}

		return MatchedStart != nullptr ? MatchedStart : FirstStart;
	}

	Engine::APawn* AGameMode::SpawnDefaultPawnAtTransform(const FTransform& SpawnTransform) {
		Engine::UWorld* World{GetWorld()};

		if (World == nullptr || World->GetPersistentLevel() == nullptr) {
			return nullptr;
		}

		const Core::FString ClassName{ResolvePawnClassName()};
		const CoreUObject::UClass* PawnClass{FindActorClassByName(ClassName, Engine::APawn::StaticClass())};

		if (PawnClass == nullptr) {
			return nullptr;
		}

		std::unique_ptr<CoreUObject::UObject> Object{PawnClass->CreateInstance()};
		Engine::APawn* RawPawn{CoreUObject::Cast<Engine::APawn>(Object.get())};

		if (RawPawn == nullptr) {
			return nullptr;
		}

		std::unique_ptr<Engine::AActor> Actor{static_cast<Engine::AActor*>(Object.release())};
		Actor->SetName(PawnClass->GetName());
		Actor->InitializeDefaultComponents();
		Actor->SetActorTransform(SpawnTransform);

		if (!World->GetPersistentLevel()->AddActor(std::move(Actor))) {
			return nullptr;
		}

		if (Engine::UGameInstance* GameInstance{GetGameInstance()}) {
			if (GameInstance->GetSelectedPlayerPawnClassName().empty()) {
				GameInstance->SetSelectedPlayerPawnClassName(PawnClass->GetName());
			}
		}

		return RawPawn;
	}

	bool AGameMode::RestartPlayer(Engine::APlayerController* Controller, const Core::FString& IncomingPlayerStartTag) {
		Engine::UWorld* World{GetWorld()};

		if (World == nullptr || Controller == nullptr || World->GetPersistentLevel() == nullptr) {
			return false;
		}

		Engine::APlayerStart* StartSpot{ChoosePlayerStart(IncomingPlayerStartTag)};
		const FTransform SpawnTransform{StartSpot != nullptr ? StartSpot->GetActorTransform() : FTransform{}};

		// 레벨에 이미 배치된 폰이 있으면 재사용하고 없으면 기본 폰 스폰
		Engine::APawn* Pawn{CoreUObject::Cast<Engine::APawn>(World->GetInputTarget())};

		if (Pawn == nullptr) {
			for (const auto& Actor : World->GetPersistentLevel()->GetActors()) {
				Engine::APawn* Candidate{CoreUObject::Cast<Engine::APawn>(Actor.get())};

				// 자동 빙의가 명시적으로 켜진 폰만 플레이어 폰으로 재사용
				if (Candidate != nullptr && !Candidate->IsPendingDestroy() && Candidate->ShouldAutoPossessPlayer()) {
					Pawn = Candidate;
					break;
				}
			}
		}

		if (Pawn == nullptr) {
			Pawn = SpawnDefaultPawnAtTransform(SpawnTransform);
		} else if (StartSpot != nullptr) {
			FTransform TargetTransform{SpawnTransform};
			TargetTransform.mScale = Pawn->GetActorTransform().mScale;
			Pawn->SetActorTransform(TargetTransform);
		}

		if (Pawn == nullptr) {
			return false;
		}

		if (Engine::UGameInstance* GameInstance{GetGameInstance()}) {
			if (GameInstance->GetSelectedPlayerPawnClassName().empty()) {
				GameInstance->SetSelectedPlayerPawnClassName(Pawn->GetClass()->GetName());
			}
		}

		return Controller->Possess(Pawn);
	}

	const Core::FString& AGameMode::GetDefaultPawnClassName() const {
		return mDefaultPawnClassName;
	}

	bool AGameMode::SetDefaultPawnClassName(const Core::FString& ClassName) {
		if (ClassName.find('\0') != Core::FString::npos) {
			return false;
		}

		mDefaultPawnClassName = ClassName;

		return true;
	}

	const Core::FString& AGameMode::GetPlayerControllerClassName() const {
		return mPlayerControllerClassName;
	}

	bool AGameMode::SetPlayerControllerClassName(const Core::FString& ClassName) {
		if (ClassName.find('\0') != Core::FString::npos) {
			return false;
		}

		mPlayerControllerClassName = ClassName;

		return true;
	}

	const Core::FString& AGameMode::GetPlayerStateClassName() const {
		return mPlayerStateClassName;
	}

	bool AGameMode::SetPlayerStateClassName(const Core::FString& ClassName) {
		if (ClassName.find('\0') != Core::FString::npos) {
			return false;
		}
		mPlayerStateClassName = ClassName;

		return true;
	}

	const Core::FString& AGameMode::GetHUDClassName() const {
		return mHUDClassName;
	}

	bool AGameMode::SetHUDClassName(const Core::FString& ClassName) {
		if (ClassName.find('\0') != Core::FString::npos) {
			return false;
		}

		mHUDClassName = ClassName;

		return true;
	}

	bool AGameMode::ShouldRespectGameInstancePawnSelection() const {
		return mRespectGameInstancePawnSelection;
	}

	bool AGameMode::SetRespectGameInstancePawnSelection(bool RespectSelection) {
		mRespectGameInstancePawnSelection = RespectSelection;

		return true;
	}

	Core::FString AGameMode::ResolvePawnClassName() const {
		if (mRespectGameInstancePawnSelection) {
			if (const Engine::UGameInstance* GameInstance{GetGameInstance()}) {
				if (!GameInstance->GetSelectedPlayerPawnClassName().empty()) {
					return GameInstance->GetSelectedPlayerPawnClassName();
				}
			}
		}

		return mDefaultPawnClassName;
	}

	Engine::APlayerController* AGameMode::EnsurePlayerController() {
		Engine::UWorld* World{GetWorld()};

		if (World == nullptr || World->GetPersistentLevel() == nullptr) {
			return nullptr;
		}

		for (const auto& Actor : World->GetPersistentLevel()->GetActors()) {
			Engine::APlayerController* Existing{CoreUObject::Cast<Engine::APlayerController>(Actor.get())};

			if (Existing != nullptr && !Existing->IsPendingDestroy()) {
				return Existing;
			}
		}

		const CoreUObject::UClass* ControllerClass{FindActorClassByName(mPlayerControllerClassName, Engine::APlayerController::StaticClass())};

		if (ControllerClass == nullptr) {
			ControllerClass = Engine::APlayerController::StaticClass();
		}

		std::unique_ptr<CoreUObject::UObject> Object{ControllerClass->CreateInstance()};
		Engine::APlayerController* RawController{CoreUObject::Cast<Engine::APlayerController>(Object.get())};

		if (RawController == nullptr) {
			return nullptr;
		}

		std::unique_ptr<Engine::AActor> Actor{static_cast<Engine::AActor*>(Object.release())};
		Actor->SetName(ControllerClass->GetName());
		Actor->InitializeDefaultComponents();

		if (!World->GetPersistentLevel()->AddActor(std::move(Actor))) {
			return nullptr;
		}

		return RawController;
	}

	Engine::AHUD* AGameMode::EnsureHUD(Engine::APlayerController* Controller) {
		Engine::UWorld* World{GetWorld()};

		if (World == nullptr || World->GetPersistentLevel() == nullptr) {
			return nullptr;
		}

		for (const auto& Actor : World->GetPersistentLevel()->GetActors()) {
			Engine::AHUD* Existing{CoreUObject::Cast<Engine::AHUD>(Actor.get())};

			if (Existing != nullptr && !Existing->IsPendingDestroy()) {
				Existing->SetOwningPlayerController(Controller);

				return Existing;
			}
		}

		const CoreUObject::UClass* HudClass{FindActorClassByName(mHUDClassName, Engine::AHUD::StaticClass())};

		if (HudClass == nullptr) {
			HudClass = Engine::AHUD::StaticClass();
		}

		std::unique_ptr<CoreUObject::UObject> Object{HudClass->CreateInstance()};
		Engine::AHUD* RawHud{CoreUObject::Cast<Engine::AHUD>(Object.get())};

		if (RawHud == nullptr) {
			return nullptr;
		}

		std::unique_ptr<Engine::AActor> Actor{static_cast<Engine::AActor*>(Object.release())};
		Actor->SetName(HudClass->GetName());
		Actor->InitializeDefaultComponents();

		if (!World->GetPersistentLevel()->AddActor(std::move(Actor))) {
			return nullptr;
		}

		RawHud->SetOwningPlayerController(Controller);

		return RawHud;
	}

}
