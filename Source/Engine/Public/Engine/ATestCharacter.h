#pragma once

#include "Core/ReflectionMacros.h"
#include "Core/Types.h"
#include "Engine/ACharacter.h"
#include "ATestCharacter.generated.h"

namespace Engine {

	// 스켈레탈 메시, 애님 그래프, 스프링 암 카메라가 기본 연결된 테스트 플레이어 캐릭터
	UCLASS()
	class ATestCharacter final : public Engine::ACharacter {
		GENERATED_BODY()

	public:
		UPROPERTY(Edit, Serialize, Category = "GAS")
		bool mEnableGASPlayerLab{false};

		// Field의 BlockoutPlayer에만 저장하는 임시 잽 선택값. 같은 클래스를 쓰는 보스방과 이 속성이 없는 기존 맵은 기본값 false로 데모 근접 공격 선택
		UPROPERTY(Edit, Serialize, Category = "GAS")
		bool mEnableFieldJab{false};

		ATestCharacter();
		~ATestCharacter() override;

	public:
		bool InitializeDefaultComponents() override;
		void BeginPlay() override;
		void Tick(float DeltaTime) override;
		void Input(const Core::FInput& Input, float DeltaTime) override;
		void EndPlay() override;

		const Core::FString& GetDefaultMeshPath() const;
		bool SetDefaultMeshPath(const Core::FString& Path);

		const Core::FString& GetDefaultSkeletonPath() const;
		bool SetDefaultSkeletonPath(const Core::FString& Path);

		const Core::FString& GetDefaultAnimGraphPath() const;
		bool SetDefaultAnimGraphPath(const Core::FString& Path);

		float GetJogSpeed() const;
		bool SetJogSpeed(float Speed);

		float GetSprintSpeed() const;
		bool SetSprintSpeed(float Speed);

		float GetCrouchSpeed() const;
		bool SetCrouchSpeed(float Speed);

		float GetCameraDistance() const;
		bool SetCameraDistance(float Distance);

		float GetCameraTargetHeight() const;
		bool SetCameraTargetHeight(float Height);

		float GetLookSensitivity() const;
		bool SetLookSensitivity(float Sensitivity);

		bool ShouldAutoActivateCamera() const;
		bool SetAutoActivateCamera(bool AutoActivate);

	protected:
		void InitializePlayerAbilities(Engine::UAbilitySystemComponent& AbilitySystem) override;

	private:
		void ApplyDefaultCharacterAssets();
		void UpdateAnimationParameters();

	private:
		UPROPERTY(Edit, Serialize, Category = "Character Assets", Meta = (AssetType = "SkeletalMesh"), Getter = GetDefaultMeshPath, Setter = SetDefaultMeshPath)
		Core::FString mDefaultMeshPath{"Characters/UAL1_Standard/UAL1_Standard.masset"};

		UPROPERTY(Edit, Serialize, Category = "Character Assets", Meta = (AssetType = "Skeleton"), Getter = GetDefaultSkeletonPath, Setter = SetDefaultSkeletonPath)
		Core::FString mDefaultSkeletonPath{"Characters/UAL1_Standard/UAL1_Standard_Skeleton.masset"};

		UPROPERTY(Edit, Serialize, Category = "Character Assets", Meta = (AssetType = "AnimGraph"), Getter = GetDefaultAnimGraphPath, Setter = SetDefaultAnimGraphPath)
		Core::FString mDefaultAnimGraphPath{"Animation/AG_ThirdPerson.masset"};

		UPROPERTY(Edit, Serialize, Category = "Character Movement", Getter = GetJogSpeed, Setter = SetJogSpeed)
		float mJogSpeed{3.5f};

		UPROPERTY(Edit, Serialize, Category = "Character Movement", Getter = GetSprintSpeed, Setter = SetSprintSpeed)
		float mSprintSpeed{6.0f};

		UPROPERTY(Edit, Serialize, Category = "Character Movement", Getter = GetCrouchSpeed, Setter = SetCrouchSpeed)
		float mCrouchSpeed{1.5f};

		UPROPERTY(Edit, Serialize, Category = "Camera", Getter = GetCameraDistance, Setter = SetCameraDistance)
		float mCameraDistance{4.0f};

		UPROPERTY(Edit, Serialize, Category = "Camera", Getter = GetCameraTargetHeight, Setter = SetCameraTargetHeight)
		float mCameraTargetHeight{0.5f};

		UPROPERTY(Edit, Serialize, Category = "Camera", Getter = GetLookSensitivity, Setter = SetLookSensitivity)
		float mLookSensitivity{0.18f};

		UPROPERTY(Edit, Serialize, Category = "Camera", Getter = ShouldAutoActivateCamera, Setter = SetAutoActivateCamera)
		bool mAutoActivateCamera{true};

		bool mCrouching{};
		bool mDancing{};
	};

}
