#include "Engine/UGameInstance.h"
#include "Engine/APlayerController.h"
#include "Engine/APlayerState.h"
#include "Engine/UWorld.h"
#include "CoreUObject/Reflection/UClass.h"

namespace Engine {

	UGameInstance::UGameInstance() = default;

	UGameInstance::~UGameInstance() {
		Shutdown();
	}

	void UGameInstance::Init() {
		if (mInitialized) {
			return;
		}

		mInitialized = true;
		mSubsystems.Initialize(*this, Engine::UGameInstanceSubsystem::StaticClass());
	}

	void UGameInstance::Shutdown() {
		if (!mInitialized) {
			return;
		}

		mSubsystems.Deinitialize();
		ClearPlayerStateForTravel();
		mCurrentWorld = nullptr;
		mInitialized = false;
	}

	void UGameInstance::Tick(float DeltaTime) {
		if (!mInitialized) {
			return;
		}

		mSubsystems.TickGameInstanceSubsystems(DeltaTime);
	}

	void UGameInstance::OnWorldChanged(Engine::UWorld* PreviousWorld, Engine::UWorld* NextWorld) {
		mCurrentWorld = NextWorld;

		if (!mInitialized) {
			return;
		}

		mSubsystems.NotifyWorldChanged(PreviousWorld, NextWorld);
	}

	Engine::UWorld* UGameInstance::GetWorld() const {
		return mCurrentWorld;
	}

	void UGameInstance::SetCurrentWorld(Engine::UWorld* World) {
		mCurrentWorld = World;
	}

	bool UGameInstance::IsInitialized() const {
		return mInitialized;
	}

	const Core::FString& UGameInstance::GetSelectedPlayerPawnClassName() const {
		return mSelectedPlayerPawnClassName;
	}

	bool UGameInstance::SetSelectedPlayerPawnClassName(const Core::FString& ClassName) {
		if (ClassName.find('\0') != Core::FString::npos) {
			return false;
		}

		mSelectedPlayerPawnClassName = ClassName;

		return true;
	}

	const Core::FString& UGameInstance::GetPlayerStartTagOverride() const {
		return mPlayerStartTagOverride;
	}

	bool UGameInstance::SetPlayerStartTagOverride(const Core::FString& Tag) {
		if (Tag.find('\0') != Core::FString::npos) {
			return false;
		}

		mPlayerStartTagOverride = Tag;

		return true;
	}

	const Core::FString& UGameInstance::GetLastLevelTransitionError() const {
		return mLastLevelTransitionError;
	}

	void UGameInstance::SetLastLevelTransitionError(const Core::FString& Error) {
		mLastLevelTransitionError = Error;
	}

	void UGameInstance::CapturePlayerStateForTravel() {
		const APlayerController* Controller{mCurrentWorld != nullptr ? mCurrentWorld->GetFirstPlayerController() : nullptr};
		const APlayerState* Source{Controller != nullptr ? Controller->GetPlayerState() : nullptr};
		if (Source == nullptr) {
			ClearPlayerStateForTravel();
			return;
		}

		// 출발 액터와 같은 구체 클래스로 생성해 파생 상태의 CopyProperties도 양쪽 복사에서 호출
		// 레벨에는 등록하지 않고 기본 컴포넌트만 생성. 로딩 도중에는 사본 ASC가 Tick되지 않아 남은 쿨다운 보존
		auto Object{Source->GetClass()->CreateInstance()};
		mTravelPlayerState.reset(static_cast<APlayerState*>(Object.release()));
		if (mTravelPlayerState != nullptr && mTravelPlayerState->InitializeDefaultComponents()) {
			Source->CopyProperties(*mTravelPlayerState);
		}
	}

	void UGameInstance::RestorePlayerStateForTravel(APlayerState& Target) const {
		// 초기화 중인 목적지가 자기 상태를 변경한 뒤 실패하더라도 복구 월드는 동일한 출발 사본에서 시작
		if (mTravelPlayerState != nullptr) {
			mTravelPlayerState->CopyProperties(Target);
		}
	}

	void UGameInstance::ClearPlayerStateForTravel() {
		mTravelPlayerState.reset();
	}

	bool UGameInstance::SetSessionValue(const Core::FString& Key, const Core::FString& Value) {
		if (Key.empty() || Key.find('\0') != Core::FString::npos || Value.find('\0') != Core::FString::npos) {
			return false;
		}

		mSessionValues[Key] = Value;

		return true;
	}

	bool UGameInstance::TryGetSessionValue(const Core::FString& Key, Core::FString& OutValue) const {
		const Core::TMap<Core::FString, Core::FString>::const_iterator Found{mSessionValues.find(Key)};

		if (Found == mSessionValues.end()) {
			return false;
		}

		OutValue = Found->second;

		return true;
	}

	void UGameInstance::RemoveSessionValue(const Core::FString& Key) {
		mSessionValues.erase(Key);
	}

	void UGameInstance::ClearSessionValues() {
		mSessionValues.clear();
	}

}
