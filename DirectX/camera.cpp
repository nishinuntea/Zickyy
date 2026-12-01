#include "main.h"
#include "manager.h"
#include "input.h"
#include "renderer.h"
#include "camera.h"
#include "player.h"

#include <algorithm> // std::clamp：値を指定範囲に収める
#include <cmath>     // sin・cos・expなどの数学関数

// カメラの初期状態を設定する
void Camera::Init()
{
	// 他の物体より先にDraw()を呼び、描画に使うカメラの行列を設定する
	m_Layer = 0;

	// カメラの配置基準となる、プレイヤー付近の追従点
	m_Target = { 0.0f, 1.5f, -24.0f };

	// 注視点と、揺れを加えた最終注視点も同じ位置から開始する
	m_LookTarget = m_Target;
	m_FinalTarget = m_Target;

	// カメラ本体の初期位置
	m_Position = { 0.0f, 7.0f, -36.0f };
}

// カメラ終了時に位置情報をリセットする
void Camera::Uninit()
{
	m_Position = {};
	m_Target = {};
	m_LookTarget = {};
	m_FinalTarget = {};
}

// 入力やプレイヤーの状態からカメラの位置・向き・画角を更新する
// DeltaTime：今回の更新で経過する時間（秒）
void Camera::Update(float DeltaTime)
{
	// Managerに登録されているPlayerを探す
	Player* player = Manager::GetGameObject<Player>();

	// Playerが存在しなければ、追従処理は行わない
	if (player == nullptr)
	{
		return;
	}

	// マウスの移動量を回転角度へ変換する感度（角度の単位はラジアン）
	constexpr float MouseSensitivityX = 0.0026f;
	constexpr float MouseSensitivityY = 0.0022f;

	// マウスによる視点操作が有効な場合だけ回転させる
	if (Input::IsMouseLookActive())
	{
		// Yaw：左右の回転角度
		m_Yaw += Input::GetMouseDeltaX() * MouseSensitivityX;

		// Pitch：上下の角度
		m_Pitch += Input::GetMouseDeltaY() * MouseSensitivityY;
	}

	// 矢印キーでも左右の回転を操作する
	// キーは押し続ける入力なので、DeltaTimeを掛けて毎秒の回転量にする
	if (Input::GetKeyPress(VK_RIGHT))
	{
		m_Yaw += 2.4f * DeltaTime;
	}
	if (Input::GetKeyPress(VK_LEFT))
	{
		m_Yaw -= 2.4f * DeltaTime;
	}

	// 上キーでカメラの仰角を小さくし、下キーで大きくする
	if (Input::GetKeyPress(VK_UP))
	{
		m_Pitch -= 1.2f * DeltaTime;
	}
	if (Input::GetKeyPress(VK_DOWN))
	{
		m_Pitch += 1.2f * DeltaTime;
	}

	// 上下の角度を制限し、真上や地面の下へ回り込むのを防ぐ
	m_Pitch = std::clamp(m_Pitch, 0.12f, 0.95f);

	// プレイヤーの速度の大きさを取得する
	const float speed = player->GetSpeed();

	// 速度を0～1の割合に変換する。速度60以上では1として扱う
	const float speedRatio = std::clamp(speed / 60.0f, 0.0f, 1.0f);

	// 追従したい位置を計算する
	// プレイヤー位置から1.5上を基準に、速度方向へ少し先読みする
	const Vector3 desiredTarget =
		player->GetPosition() +
		Vector3(0.0f, 1.5f, 0.0f) +
		player->GetVelocity() * 0.055f;

	// 目標へ近づく割合を経過時間から計算する
	// 8.0を大きくすると、より素早く追従する
	const float followResponse = 1.0f - expf(-8.0f * DeltaTime);

	// 追従点を瞬間移動させず、目標位置へ滑らかに近づける
	m_Target += (desiredTarget - m_Target) * followResponse;

	// 速度に応じて追従点からカメラまでの距離を12～17に変える
	const float cameraDistance = 12.0f + speedRatio * 5.0f;

	// 上下角度から、水平距離と高さへ分解する
	const float horizontalDistance = cosf(m_Pitch) * cameraDistance;
	const float verticalDistance = sinf(m_Pitch) * cameraDistance;

	// 左右の角度も使い、追従点の周囲を回るカメラ位置を求める
	// Yawが0なら、追従点よりZマイナス側・上側に配置される
	m_Position = m_Target + Vector3(
		-sinf(m_Yaw) * horizontalDistance,
		verticalDistance,
		-cosf(m_Yaw) * horizontalDistance);

	// 通常はプレイヤー付近の追従点を見る
	Vector3 desiredLookTarget = m_Target;

	// ワイヤー接続中は、接続先までの距離に応じて注視点を接続先へ寄せる
	if (player->IsGrappling())
	{
		// 距離15以下では接続先への注視補正をなくす
		constexpr float ReleaseLockDistance = 15.0f;

		// 距離18以上では接続先を完全に注視する
		constexpr float FullLockDistance = 18.0f;

		// ワイヤーの接続先座標
		const Vector3 grapplePoint = player->GetGrapplePoint();

		// 距離測定の基準となるプレイヤー中心付近の座標
		const Vector3 playerCenter =
			player->GetPosition() + Vector3(0.0f, 1.0f, 0.0f);

		// プレイヤー中心から接続先までの距離
		const float grappleDistance =
			(grapplePoint - playerCenter).length();

		// 距離15～18を0～1へ変換する
		// 15以下は0、18以上は1に収める
		const float normalizedDistance = std::clamp(
			(grappleDistance - ReleaseLockDistance) /
			(FullLockDistance - ReleaseLockDistance),
			0.0f,
			1.0f);

		// t²(3−2t)で補間する割合を滑らかにする
		// 距離15・18付近で注視点の変化が急にならないようにする
		const float anchorLockWeight =
			normalizedDistance * normalizedDistance *
			(3.0f - 2.0f * normalizedDistance);

		// 割合0なら元の追従点、1なら接続先を目標注視点にする
		desiredLookTarget +=
			(grapplePoint - desiredLookTarget) * anchorLockWeight;
	}

	// 接続中は注視点を速めに追従させる
	const float lookResponseSpeed =
		player->IsGrappling() ? 12.0f : 9.0f;

	// 注視点が目標へ近づく割合
	const float lookResponse =
		1.0f - expf(-lookResponseSpeed * DeltaTime);

	// 接続や解除で視線が急に切り替わらないよう、注視点を滑らかに移動する
	m_LookTarget +=
		(desiredLookTarget - m_LookTarget) * lookResponse;

	// 揺れ開始からの経過時間を進める
	m_ShakeTime += DeltaTime;

	// cosで正負に振動するずれを作る
	const Vector3 shakeOffset =
		m_Shake * cosf(m_ShakeTime * 80.0f);

	// 揺れの強さを時間とともに減らす
	m_Shake *= expf(-12.0f * DeltaTime);

	// 注視点へずれを足して視線を揺らす
	// カメラ本体の位置ではなく、見る先を動かしている
	m_FinalTarget = m_LookTarget + shakeOffset;

	// 速度が上がるほど画角を広げる（1.0～1.3ラジアン）
	const float desiredFieldOfView = 1.0f + speedRatio * 0.3f;

	// 画角も急に変えず、目標値へ滑らかに近づける
	const float fovResponse = 1.0f - expf(-6.0f * DeltaTime);
	m_FieldOfView +=
		(desiredFieldOfView - m_FieldOfView) * fovResponse;
}

// 計算したカメラ情報を描画システムへ渡す
// カメラ自身のモデルを描く処理ではない
void Camera::Draw()
{
	// 遠近感を付ける透視投影行列を作る
	const XMMATRIX projection = XMMatrixPerspectiveFovLH(
		m_FieldOfView, // 縦方向の画角（ラジアン）
		static_cast<float>(SCREEN_WIDTH) / SCREEN_HEIGHT, // 画面の縦横比
		0.3f,         // 描画範囲の手前側
		1000.0f);     // 描画範囲の奥側

	// 投影行列をRendererへ渡す
	Renderer::SetProjectionMatrix(projection);

	// 世界の上方向はYプラス
	const XMFLOAT3 up = { 0.0f, 1.0f, 0.0f };

	// カメラ位置から最終注視点を見るビュー行列を作る
	// Vector3をXMFLOAT3として参照し、DirectXMathのベクトルへ読み込む
	m_ViewMatrix = XMMatrixLookAtLH(
		XMLoadFloat3(reinterpret_cast<XMFLOAT3*>(&m_Position)),
		XMLoadFloat3(reinterpret_cast<XMFLOAT3*>(&m_FinalTarget)),
		XMLoadFloat3(&up));

	// ビュー行列をRendererへ渡す
	Renderer::SetViewMatrix(m_ViewMatrix);
}

// 外部から呼び出してカメラの揺れを開始する
void Camera::Shake(Vector3 ShakeAmount)
{
	// 各方向の揺れの強さを設定する
	// 現在の揺れへの加算ではなく、新しい値で置き換える
	m_Shake = ShakeAmount;

	// 振動の経過時間を最初へ戻す
	m_ShakeTime = 0.0f;
}