#pragma once

#include "Core/ReflectionMacros.h"
#include "Core/Types.h"
#include "CoreUObject/UObject.h"
#include "Engine/Subsystem/FSubsystemCollection.h"
#include "Engine/Subsystem/UGameInstanceSubsystem.h"

#include <concepts>

#include "UGameInstance.generated.h"

namespace Engine {

	class UWorld;
	class APlayerState;

	// 레벨 전환을 가로질러 세션 전체 수명 동안 유지되는 게임 인스턴스
	UCLASS()
	class UGameInstance : public CoreUObject::UObject {
		GENERATED_BODY()

	public:
		UGameInstance();
		~UGameInstance() override;

	public:
		// 세션 시작 시 게임 인스턴스와 하위 서브시스템 초기화
		virtual void Init();

		// 세션 종료 시 하위 서브시스템과 상태 정리
		virtual void Shutdown();

		// 매 프레임 게임 인스턴스 및 서브시스템 갱신
		virtual void Tick(float DeltaTime);

		// 월드 교체 완료 시 현재 월드 갱신 및 서브시스템 통지
		virtual void OnWorldChanged(Engine::UWorld* PreviousWorld, Engine::UWorld* NextWorld);

		// 현재 연결된 활성 월드 반환
		Engine::UWorld* GetWorld() const;

		// 현재 연결된 월드 설정
		void SetCurrentWorld(Engine::UWorld* World);

		// 초기화 완료 여부 반환
		bool IsInitialized() const;

		// 세션에 기록된 선택 플레이어 폰 클래스 이름 조회 및 설정
		const Core::FString& GetSelectedPlayerPawnClassName() const;
		bool SetSelectedPlayerPawnClassName(const Core::FString& ClassName);

		// 다음 레벨 스폰에 사용할 플레이어 스타트 태그 재정의 조회 및 설정
		const Core::FString& GetPlayerStartTagOverride() const;
		bool SetPlayerStartTagOverride(const Core::FString& Tag);

		// 현재 세션의 레벨 전환 로더가 마지막으로 보고한 실패 사유 조회 및 기록
		const Core::FString& GetLastLevelTransitionError() const;
		void SetLastLevelTransitionError(const Core::FString& Error);

		// 출발 월드를 떼기 직전 로컬 컨트롤러의 상태를 복사하고 목적지 또는 복구 필드에 같은 값 전달
		void CapturePlayerStateForTravel();
		void RestorePlayerStateForTravel(Engine::APlayerState& Target) const;
		void ClearPlayerStateForTravel();

		// 레벨 간 유지할 범용 세션 키 값 저장 및 조회
		bool SetSessionValue(const Core::FString& Key, const Core::FString& Value);
		bool TryGetSessionValue(const Core::FString& Key, Core::FString& OutValue) const;
		void RemoveSessionValue(const Core::FString& Key);
		void ClearSessionValues();

		// 타입별 게임 인스턴스 서브시스템 조회
		template <typename T>
			requires std::derived_from<T, Engine::UGameInstanceSubsystem>
		T* GetSubsystem() const;

	private:
		Engine::FSubsystemCollection mSubsystems{};
		Engine::UWorld* mCurrentWorld{};
		Core::FString mSelectedPlayerPawnClassName{};
		Core::FString mPlayerStartTagOverride{};
		Core::FString mLastLevelTransitionError{};		// 월드 교체와 복구 후에도 조회할 수 있도록 실패 사유 보존
		// 레벨에 등록하지 않는 전환용 사본. 목적지 BeginPlay 이후에도 실패할 수 있어 복구 완료까지 보유
		std::unique_ptr<Engine::APlayerState> mTravelPlayerState{};
		Core::TMap<Core::FString, Core::FString> mSessionValues{};
		bool mInitialized{};
	};

	template <typename T>
		requires std::derived_from<T, Engine::UGameInstanceSubsystem>
	T* UGameInstance::GetSubsystem() const {
		return mSubsystems.Get<T>();
	}

}
