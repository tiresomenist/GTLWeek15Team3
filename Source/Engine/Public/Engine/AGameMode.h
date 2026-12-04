#pragma once

#include "Core/Math/FTransform.h"
#include "Core/ReflectionMacros.h"
#include "Core/Types.h"
#include "Engine/AActor.h"
#include "AGameMode.generated.h"

namespace Engine {

	class APlayerController;
	class APlayerStart;
	class APawn;
	class AHUD;

	// 레벨별 기본 폰, 플레이어 컨트롤러, HUD 스폰과 PlayerStart 배치를 주관하는 게임 모드 액터
	UCLASS()
	class AGameMode : public Engine::AActor {
		GENERATED_BODY()

	public:
		AGameMode();
		~AGameMode() override;

	public:
		// 월드 BeginPlay 시점에 컨트롤러, HUD, 플레이어 폰을 구성
		virtual void InitGame(const Core::FString& IncomingPlayerStartTag);

		// 태그에 맞는 PlayerStart를 선택
		virtual Engine::APlayerStart* ChoosePlayerStart(const Core::FString& IncomingPlayerStartTag) const;

		// 지정한 변환에 기본 폰 스폰
		virtual Engine::APawn* SpawnDefaultPawnAtTransform(const FTransform& SpawnTransform);

		// 플레이어를 선택된 PlayerStart 위치에 배치하고 컨트롤러로 빙의
		virtual bool RestartPlayer(Engine::APlayerController* Controller, const Core::FString& IncomingPlayerStartTag);

		const Core::FString& GetDefaultPawnClassName() const;
		bool SetDefaultPawnClassName(const Core::FString& ClassName);

		const Core::FString& GetPlayerControllerClassName() const;
		bool SetPlayerControllerClassName(const Core::FString& ClassName);

		// 이 맵의 로컬 컨트롤러가 사용할 상태 클래스 이름. 미지정 시 기본 APlayerState 사용
		const Core::FString& GetPlayerStateClassName() const;
		bool SetPlayerStateClassName(const Core::FString& ClassName);

		const Core::FString& GetHUDClassName() const;
		bool SetHUDClassName(const Core::FString& ClassName);

		bool ShouldRespectGameInstancePawnSelection() const;
		bool SetRespectGameInstancePawnSelection(bool RespectSelection);

	protected:
		Core::FString ResolvePawnClassName() const;
		Engine::APlayerController* EnsurePlayerController();
		Engine::AHUD* EnsureHUD(Engine::APlayerController* Controller);

	private:
		UPROPERTY(Edit, Serialize, Category = "Classes", Getter = GetDefaultPawnClassName, Setter = SetDefaultPawnClassName)
		Core::FString mDefaultPawnClassName{"ACharacter"};

		UPROPERTY(Edit, Serialize, Category = "Classes", Getter = GetPlayerControllerClassName, Setter = SetPlayerControllerClassName)
		Core::FString mPlayerControllerClassName{"APlayerController"};

		UPROPERTY(Edit, Serialize, Category = "Classes", Getter = GetPlayerStateClassName, Setter = SetPlayerStateClassName)
		Core::FString mPlayerStateClassName{"APlayerState"};

		UPROPERTY(Edit, Serialize, Category = "Classes", Getter = GetHUDClassName, Setter = SetHUDClassName)
		Core::FString mHUDClassName{"AGameHUD"};

		UPROPERTY(Edit, Serialize, Category = "Classes", Getter = ShouldRespectGameInstancePawnSelection, Setter = SetRespectGameInstancePawnSelection)
		bool mRespectGameInstancePawnSelection{true};
	};

}
