# 作業ログ

## プロジェクト概要

`D3D12HelloWorldMod` は、Microsoft `DirectX-Graphics-Samples` の `HelloTexture` サンプルを起点に、
DirectX 12 でリアルタイム PBR ラスタライザを構築するプロジェクトです。

- ベースサンプル: `DirectX-Graphics-Samples` 最新版の `HelloTexture`
- ライセンス: MIT（元サンプルの MIT ライセンスを維持）
- ビルド: Visual Studio 2022 付属の CMake（Visual Studio 17 2022 ジェネレーター、x64）

## 確定した要件・方針

- 最終目標: **DirectX 12 のリアルタイム PBR ラスタライザ**
- ターゲット解像度: **1920x1080**
- ターゲットフレームレート: **60fps**
- アンチエイリアス／時間的再構成:
  - TAA は使用しない
  - **AMD FSR2 相当のアップスケーラー**を導入する
  - 候補: AMD FidelityFX SDK の FSR2 / FSR3 Upscaler（MIT ライセンス、DX12 対応）
- glTF サンプル: **Sponza** をロードして描画する
- テスト GPU: RTX 5050
- 対応 GPU 方針: **AMD の最新 GPU でも動作すること**
  - NVIDIA 固有拡張に依存しない
  - D3D12 / HLSL / Compute の標準機能中心で構成する
  - 必要に応じてシェーダーモデル要件を確認し、AMD 最新 GPU でサポートされる機能に限定する
- カラーマネジメント:
  - 描画は HDR を前提とする
  - Color Buffer は `DXGI_FORMAT_R16G16B16A16_FLOAT`
  - Color Buffer は **Rec.709 色域の Scene Linear 輝度**を保持する
  - 最終的な Render Buffer の輝度スケールは **80 nits = 1.0** とする
    - 例: 1.0 = 80 cd/m²、10.0 = 800 cd/m²
  - 表示出力は常に scRGB の float16 RGBA 画像を SwapChain に送る方式とする
  - SwapChain: `DXGI_FORMAT_R16G16B16A16_FLOAT`
  - 色空間: `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`
  - HDR / SDR ディスプレイの検出は必須としない
  - SDR ディスプレイでは 1.0 を超える輝度が飽和するが、許容する
  - Rec.709 リニア・80 nits = 1.0 の画像をそのまま出力し、
    Windows の色管理・ディスプレイ／ドライバー側で表示デバイスに応じた変換を行う
  - HDR10/PQ パスは将来必要になった場合の拡張候補として残す
- 描画ループ:
  - `WM_PAINT` 依存の描画から、標準的なゲームループ（PeekMessage + 毎フレーム OnUpdate/OnRender）に変更する
- ジッター:
  - **Halton32** を使用する
  - base 2 / base 3 の Halton 数列を 32 フレーム周期で使用
  - ピクセル単位のオフセット `[-0.5, 0.5]` を投影行列に適用し、FSR2 にも同じ値を渡す
- 必要なバッファ:
  - Depth Buffer（**Reverse-Z 確定**、`DXGI_FORMAT_D32_FLOAT`）
    - クリア値 0.0、深度比較は `D3D12_COMPARISON_FUNC_GREATER_EQUAL`
    - Near = 1.0、Far = 0.0（無限遠 Far も可）
  - Motion Vector Buffer（FSR2 入力として使用）
  - Color Buffer（Scene Linear、HDR、Rec.709、R16G16B16A16_FLOAT）

## 作業履歴

### 2026-12-25: HelloTextureMod の作成

- `D3D12HelloWorldMod/HelloTextureMod` フォルダを作成
- `DirectX-Graphics-Samples` の最新 `HelloTexture` から必要ファイルをコピー
  - `D3D12HelloTexture.cpp` / `.h`
  - `DXSample.cpp` / `.h`
  - `DXSampleHelper.h`
  - `Main.cpp`
  - `Win32Application.cpp` / `.h`
  - `shaders.hlsl`
  - `stdafx.cpp` / `.h`（のちに削除）
- `CMakeLists.txt` を作成
  - Visual Studio 付属 CMake を使用
  - NuGet の `Microsoft.Direct3D.D3D12` 1.618.3 と `Microsoft.Direct3D.DXC` 1.8.2505.32 をローカルキャッシュから参照
  - `dxc.exe` で `shaders.hlsl` をビルド後にコンパイルし、`shaders_VSMain.cso` / `shaders_PSMain.cso` を出力
  - `D3D12Core.dll` / `d3d12SDKLayers.dll` を出力先の `D3D12\` にコピー
  - `.hlsl` を Visual Studio の FXC 項目として扱わないよう `VS_TOOL_OVERRIDE "None"` を設定
- `.gitignore` に `out/` を追加

ビルドコマンド:

```powershell
cd E:\work\D3D12HelloWorldMod\HelloTextureMod

& "C:\Program Files\Microsoft Visual Studio\2022\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" `
  -S . -B out/build -G "Visual Studio 17 2022" -A x64

& "C:\Program Files\Microsoft Visual Studio\2022\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" `
  --build out/build --config Debug
```

結果: Debug x64 ビルド成功。`HelloTextureMod.exe`、シェーダー `.cso`、D3D12 ランタイム DLL が生成された。

### 2026-12-25: ライセンス確認

- リポジトリの `LICENSE` およびコピー元サンプルは MIT ライセンス
- MIT のまま GitHub に公開する方針で確定
- NuGet パッケージの DLL はビルド出力先にコピーされるが、`out/` は Git 管理外のためリポジトリには含めない方針

### 2026-12-25: stdafx.cpp / stdafx.h の削除と PCH 無効化

- `HelloTextureMod/stdafx.cpp` と `HelloTextureMod/stdafx.h` を削除
- 各 `.cpp` の `#include "stdafx.h"` を削除し、必要なヘッダーを直接インクルードするよう変更
- `CMakeLists.txt` から `stdafx.*` を除去
- `DISABLE_PRECOMPILE_HEADERS ON` を設定してプリコンパイルヘッダーを無効化
- `WIN32_LEAN_AND_MEAN` をコンパイル定義に追加
- クリーンビルド（Debug x64）成功を確認

### 2026-12-25: PBR / glTF ロードマップ策定

- PBR Book 4ed の「Wavefront Rendering on GPUs」を参照
- まずリアルタイム PBR ラスタライザを構築し、将来必要なら Wavefront パストレーシングへ拡張する方針
- フェーズ分割:
  1. D3D12 基盤整備（フレーム多重化、デスクリプタ管理、アップロード管理）
  2. 数学・座標系・カラーマネジメント規約の固定
  3. glTF ローダと GPU アセットパイプライン
  4. リアルタイム PBR シェーディング
  5. Depth Buffer / Motion Vector Buffer
  6. レンダーパス整理とポスト処理
  7. FSR2 相当のアップスケーラー統合
  8. 必要に応じて Wavefront パストレーシング

### 2026-12-25: ターゲット要件の確定

- 最終目標を「DirectX 12 のリアルタイム PBR ラスタライザ」に確定
- 1920x1080 / 60fps を目標に設定
- TAA ではなく FSR2 相当のアップスケーラーを採用
- 最初の glTF サンプルとして Sponza をロードする
- RTX 5050 でテストしつつ、AMD 最新 GPU でも動作するベンダー非依存の構成を目指す

### 2026-12-25: Sponza アセットの Git Submodule 化

- Sponza を `HelloTextureMod/assets/glTF-Sample-Assets` に Git Submodule として追加
  - URL: `https://github.com/KhronosGroup/glTF-Sample-Assets.git`
  - コミット: `6927e3f720516e33929f0361d564a2c075f4b3d2`
  - `.gitmodules` に `shallow = true` を設定
- リポジトリ全体は約 1.8 GB と大きいため、ローカルでは partial clone + sparse-checkout で
  `Models/Sponza/glTF` と `LICENSES` のみ展開している
  - 展開サイズ: 約 52 MB（71 ファイル）
- ライセンス確認:
  - Sponza のモデル・テクスチャは Cryengine Limited License Agreement
  - プロジェクト本体の MIT ライセンスとは別扱いであり、Submodule 参照として扱う
  - リポジトリ本体には Sponza のバイナリを含めない
- 注意: 通常の `git submodule update --init` では全モデルを取得してしまうため、
  新規クローン時は sparse-checkout 手順を別途用意する必要がある

### 2026-12-25: Phase 4 / Phase 5（Motion Vector + FSR2 統合）実装開始

実装前に今回の作業内容を記録する。

- AMD FidelityFX FSR2 を Git Submodule として追加
  - `HelloTextureMod/third_party/FidelityFX-FSR2`
  - URL: `https://github.com/GPUOpen-Effects/FidelityFX-FSR2.git`（MIT）
  - DX12 バックエンドと FSR2 2.2 のソース、シェーダーパーミュテーション生成ツールを含む
- 内部解像度と出力解像度を分離
  - 出力（SwapChain / Present）: 1920x1080
  - 内部（Scene / Depth / MotionVector）: 1280x720（Quality 相当、1.5x）
  - FSR2 出力用の `R16G16B16A16_FLOAT` 中間テクスチャを 1920x1080 で追加
- Motion Vector 生成
  - Scene シェーダーで現在フレームと前フレームの ViewProjection から
    スクリーン空間モーションベクトルを計算して `R16G16_FLOAT` に出力
  - ジッターは Motion Vector に含めない（`FFX_FSR2_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION` は使わない）
  - 前フレームの ViewProjection を保持して毎フレーム更新
  - 背景（深度 0.0）は Motion Vector 0
- FSR2 統合
  - `FFX_FSR2_ENABLE_HIGH_DYNAMIC_RANGE | FFX_FSR2_ENABLE_DEPTH_INVERTED | FFX_FSR2_ENABLE_AUTO_EXPOSURE`
  - 入力: Render 解像度の HDR Color、Reverse-Z Depth、Motion Vector
  - 出力: 1920x1080 の upscaled HDR テクスチャ
  - Present パスは FSR2 出力を scRGB SwapChain にコピー
  - `ffxFsr2GetJitterPhaseCount` / `ffxFsr2GetJitterOffset` に合わせ、Halton32 の
    位相・符号・`jitterOffset` の受け渡しを FSR2 仕様に整合させる
- FSR2 のシェーダーパーミュテーションは CMake のカスタムコマンドで
  `FidelityFX_SC.exe` によりビルドディレクトリ内へ生成
- 実行確認と work_logs への結果追記

#### 実装結果（Phase 4 / Phase 5 完了）

- `CMakeLists.txt` に FSR2 の `add_subdirectory` を追加
  - `FFX_FSR2_API_DX12 ON` / `FFX_FSR2_API_VK OFF` / `FSR2_AUTO_COMPILE_SHADERS ON`
  - `ffx_fsr2_api_x64` / `ffx_fsr2_api_dx12_x64` をリンク
  - シェーダーパーミュテーションは `FidelityFX_SC.exe` によりビルドディレクトリ内へ自動生成
- 内部解像度を 1280x720（出力 1920x1080 の 2/3）、FSR2 Quality 相当に分離
  - Scene Color / Depth / Motion Vector を内部解像度で作成
  - FSR2 出力用 `R16G16B16A16_FLOAT`（UAV + SRV）を 1920x1080 でフレームごとに作成
  - Present パスは FSR2 出力を scRGB SwapChain へコピー
- Motion Vector を生成
  - ScenePS が `SV_TARGET1` に UV 空間の前フレーム差分（`(prevNdc - curNdc) * (0.5, -0.5)`）を出力
  - ジッターは含めず、`motionVectorScale = renderSize` で FSR2 へ渡す
  - 背景は 0 クリア
  - カメラ操作（矢印キーで回転、WASD/QE で移動）と前フレーム ViewProjection を追加
- FSR2 コンテキストを統合
  - `FFX_FSR2_ENABLE_HIGH_DYNAMIC_RANGE | FFX_FSR2_ENABLE_DEPTH_INVERTED | FFX_FSR2_ENABLE_AUTO_EXPOSURE`
  - Debug 時は `FFX_FSR2_ENABLE_DEBUG_CHECKING` とメッセージコールバックを有効化
  - Reverse-Z に合わせて `cameraNear = FarZ` / `cameraFar = NearZ` を渡す
  - Halton32 ジッターを `jitterOffset` として渡す
  - FSR2 前後でリソースステートを明示的に遷移（NON_PIXEL_SHADER_RESOURCE / UNORDERED_ACCESS）
- 実行確認: 1280x720 → 1920x1080 で Sponza が表示され、静止画・カメラ移動後の
  両方で破綻なく描画されることをスクリーンショットで確認
- ウィンドウタイトルに FPS と解像度を表示（60.0 FPS、1280x720 -> 1920x1080 FSR2）

### 2026-12-25: シェーディング強化（Shadow Map）実装開始

実装前に今回の作業内容を記録する。

- Directional Light の Shadow Map を追加
  - `D32_FLOAT`（実体は `R32_TYPELESS` + DSV `D32_FLOAT` + SRV `R32_FLOAT`）、2048x2048
  - ライトの Orthographic 射影も Reverse-Z（Near=1.0 / Far=0.0、クリア 0.0、比較 `GREATER_EQUAL`）
  - シーン頂点からバウンズを計算し、ライトの View-Projection を毎フレーム定数バッファへ渡す
  - Shadow パスは Alpha MASK を考慮した Depth-only 描画（`ShadowVS` / `ShadowPS`）
  - Scene パスで 3x3 PCF + 法線依存バイアスにより影を適用
  - Shadow Map はフレーム内で完結するためフレーム間で共有
- Debug x64 ビルド、実行確認、work_logs への結果追記

#### 実装結果（Shadow Map 完了）

- `ShadowVS` / `ShadowPS` を追加し、CMake の DXC ビルド対象に追加
- Shadow Map（`R32_TYPELESS` 2048x2048、DSV `D32_FLOAT`、SRV `R32_FLOAT`）を追加
  - Shadow パスは Reverse-Z（クリア 0.0、`GREATER_EQUAL`）
  - `ShadowPS` で Alpha MASK を discard し、Alpha テクスチャ付きの植物などが正しく影を落とすよう対応
- ライトの Orthographic View-Projection を Reverse-Z で構築
  - シーン頂点の AABB から中心と半径を算出し、Ortho 範囲を自動設定
- Scene パスで 3x3 PCF + 法線依存バイアスを適用
  - 当初 Reverse-Z の比較方向を誤り全体が暗くなる問題を確認・修正
    （`fragmentDepth + bias >= storedDepth` が正しい）
- 実行確認: 影が適用され、上空視点でも日向と影の領域が分かれて描画されることを確認
  - 60.0 FPS（1280x720 -> 1920x1080 FSR2）

### 2026-12-26: Phase 6（GPU タイムスタンプ計測 + Nsight GPU Trace 調査）開始

実装前に今回の作業内容を記録する。

- GPU タイムスタンプ計測をアプリ側に追加
  - `D3D12_QUERY_HEAP_TYPE_TIMESTAMP` の QueryHeap をフレームごとに 5 点取得
    （Frame 開始 / Shadow 終了 / Scene 終了 / FSR2 終了 / Present 終了）
  - Readback バッファへ `ResolveQueryData` し、フレーム再利用時に GPU 完了を待って読み取り
  - 各パスのミリ秒とフレーム合計をウィンドウタイトルに表示
- Nsight GPU Trace でステージを識別できるよう `D3DPERF_BeginEvent` / `EndEvent` マーカーを追加
  - `Shadow Pass` / `Scene Pass` / `FSR2 Upscale` / `Present Pass`
  - `d3d9.dll` から動的に取得し、未対応環境では no-op
- `nsight-graphics-analyzer` skill（`E:\work\nsight-graphics-analyzer`）を
  `C:\miniforge3\envs\nsight\python.exe` で使用
  - `doctor` で Nsight Graphics 2026.4.1 を検出済み
  - Release ビルドで `gputrace-capture` を実行し、summary / stages / actions と
    診断コマンド（stalls / bandwidth / shader-bound / overdraw / geometry / draws）を確認
- 計測結果とボトルネック考察を work_logs に追記

#### 計測結果（最適化前）

- アプリ側 GPU タイムスタンプ（Release、実時間）
  - GPU 合計 約 8.4 ms（Shadow 約 3.0 ms / Scene 約 3.2 ms / FSR2 約 2.2 ms / Present 約 0.1 ms）
  - 60 FPS のフレーム予算 16.67 ms に対して GPU 処理は半分以下
- Nsight GPU Trace（`sponza_pix.ngfx-gputrace`、36 フレーム、PIX マーカー 4 ステージ）
  - 平均フレーム間隔 16.46 ms（vsync 60fps ペーシング）
  - マーカー別 GPU 時間: Scene 4.32 ms / Shadow 3.46 ms / FSR2 0.79 ms / Present 0.093 ms
    （合計 約 8.66 ms）
  - Scene Pass: PS 支配（PS warp active 52.5%）、L1 hit 47.8%、L2 hit 7.5%、
    DRAM ミス率 48.3%
  - Shadow Pass: オーバードロー 11.6x、L1 hit 12.9%、DRAM ミス率 78.5%、
    SM throughput 0.7%（Alpha テスト用テクスチャサンプリングによるメモリ待ち）
  - FSR2 Upscale: SM throughput 69.1%（compute-bound、0.79 ms）
  - グローバル: L1 hit 63.0%、L2 hit 6.6%、DRAM ミス率 34.5%
  - ボトルネック: テクスチャが 1 mip のみでミップチェーンが無いため、
    縮小描画で高解像度テクセルを大量にサンプリングしてキャッシュを圧迫
- 最適化方針
  1. テクスチャに CPU ボックスフィルタでミップチェーンを生成（sRGB はリニア空間で平均）
  2. Shadow Map は静的シーン・静的ライトのため初回のみ描画してキャッシュ
  3. ShadowPS の Alpha テスト用サンプリングを Alpha MASK マテリアルのみに限定
  4. 再ビルド後に GPU タイムスタンプと Nsight GPU Trace で再計測

#### 計測結果（最適化後）

- マーカー: `D3DPERF_BeginEvent` は Nsight で 0 件だったため、`WinPixEventRuntime`
  （`pix3.h` の `PIXBeginEvent` / `PIXEndEvent`）へ切り替え。GPU Trace でステージを認識できた。
- テクスチャ: CPU ボックスフィルタでフルミップチェーンを生成（sRGB はリニア空間で平均）。
  `MipLevels` と SRV の `MipLevels` を全ミップに設定。
- Shadow Map: 静的シーン・静的ライトのため初回フレームのみ描画してキャッシュ。
  ShadowPS は Alpha MASK マテリアルのみテクスチャをサンプリング。
- アプリ側 GPU タイムスタンプ（Release、実時間）:
  - 合計 約 4.15 ms（Shadow 0.00 / Scene 2.99 / FSR2 1.06 / Present 0.09）
  - 最適化前の約 8.4 ms から約半減
- Nsight GPU Trace（`sponza_opt.ngfx-gputrace`、36 フレーム）:
  - 平均フレーム間隔 16.33 ms、判定 `60fps`
  - Scene Pass: 平均 4.10 ms、SM 8.7%、L1TEX 7.2%、L1 hit 86.3%（以前 47.8%）、
    L2 hit 7.6%、PS warp active 53.1%、オーバードロー 0.92x
  - FSR2 Upscale: 平均 1.05 ms、SM 64.1%、compute sync 78.3%（compute-bound）、
    L1TEX 31.8%、L1 hit 79.9%
  - Present Pass: 平均 0.071 ms
  - グローバル: L1 hit 82.2%、L2 hit 3.9%、PCIe throughput が最上位（12.5%）
  - Shadow Pass はキャッシュにより定常フレームのトレースから消失
- 考察:
  - ミップチェーン追加で Scene の L1 hit が 47.8% → 86.3% へ大幅改善し、
    DRAM ミス率も 48.3% → 12.7% へ低下
  - Scene Pass が依然最大（約 4.1 ms）。PS 支配で、L1+L2 両ミスが約 12.7% 残る。
    Sponza テクスチャのワーキングセットが L2 に収まり切らないことと、
    ZCull 却下率 25.7%（Alpha テスト・描画順）が改善余地
  - FSR2 は 1280x720 → 1920x1080 で compute-bound 約 1.05 ms と妥当
  - GPU 合計 約 4.2 ms は 1920x1080 / 60fps の予算 16.67 ms に対して十分な余裕
    （VSync 60fps キャップのため FPS 表示は 60 のまま）
- 次の最適化候補:
  1. 描画順をカメラ距離で前→後へソートし early-Z / ZCull を改善
  2. テクスチャを BC7/BC5 圧縮して VRAM 帯域と DRAM ミスを削減
  3. 光源やシーンが動的に変わる場合の Shadow Map 再描画トリガー
  4. 内部解像度や FSR2 モードの調整による画質・負荷のバランス検証

### 2026-12-25: Phase 2 / Phase 3（glTF ロード + PBR）実装開始

実装前に今回の作業内容を記録する。

- glTF ローダ
  - `cgltf`（MIT、単一ヘッダー）を `HelloTextureMod/third_party/cgltf` に追加
  - Sponza.gltf（103 primitives / 25 materials / 69 images）をロード
  - ノードのワールド変換（Sponza は uniform scale 0.008）を頂点へ適用してベイク
  - POSITION / NORMAL / TANGENT / TEXCOORD_0 を単一の頂点バッファへ展開
  - インデックスを単一のインデックスバッファへ展開
  - マテリアル情報（baseColorFactor、metallic/roughness、normalScale、alphaMode、テクスチャ参照）を取得
  - 画像は WIC（Windows Imaging Component）で PNG/JPEG を RGBA8 にデコード
  - BaseColor / Emissive は `R8G8B8A8_UNORM_SRGB`、Normal / MetallicRoughness は `R8G8B8A8_UNORM`
  - 欠損テクスチャ用にフォールバック（白 sRGB / 白 Linear / フラット法線）を用意
  - マテリアルごとに BaseColor / Normal / MetallicRoughness の SRV を 3 枚ずつ連続配置
- PBR シェーディング
  - Cook-Torrance BRDF（GGX NDF、Smith Height-Correlated Visibility、Schlick Fresnel）
  - Metallic / Roughness ワークフロー
  - 法線マップ（TBN は glTF の TANGENT.xyz と w 符号から構築）
  - Alpha MASK（alphaCutoff 未満を discard）
  - まずは Directional Light + Ambient の直接光のみ
  - 出力は Rec.709 Scene Linear、80 nits = 1.0 を維持
- カメラ
  - Sponza 屋内用に位置・FOV を調整
  - Reverse-Z は維持
- デバッグ用の HDR 三角形は削除し、Sponza シーン描画に置き換える
- 実行確認と work_logs への結果追記

#### 実装結果（Phase 2 / Phase 3 完了）

- `GltfLoader.h` / `GltfLoader.cpp` を追加し、`cgltf` で Sponza を読み込み
  - 103 draw items、25 materials、69 textures、約 5.3 万三角形を読み込み
  - ノードのワールド変換（scale 0.008）を頂点位置・法線・接線へベイク
  - 単一の頂点バッファ／インデックスバッファへ展開
- WIC で全テクスチャを RGBA8 にデコードしてアップロード
  - BaseColor は `R8G8B8A8_UNORM_SRGB`、Normal / MetallicRoughness は `R8G8B8A8_UNORM`
  - 欠損用フォールバックテクスチャを用意
- `shaders.hlsl` を PBR シェーダーへ更新
  - Cook-Torrance BRDF（GGX / Smith Height-Correlated / Schlick Fresnel）
  - Metallic / Roughness ワークフロー、法線マップ、Alpha MASK
  - Directional Light + Ambient + Emissive
  - HDR Scene Linear（80 nits = 1.0）を維持
- マテリアルごとに 3 枚の SRV（BaseColor / Normal / MetallicRoughness）を連続配置し、
  root constants でマテリアル定数を更新
- デバッグ用 HDR 三角形を削除し、Sponza 描画へ置き換え
- カメラを Sponza の中庭（X 軸方向）を望む位置へ調整
  - Position: (-7.0, 1.6, 0.0)、Target: (3.0, 2.3, 0.0)、FOV 60°
- 実行確認: ウィンドウ表示・テクスチャ・法線マップ・アルファマスク・Reverse-Z が
  正常に描画されることをスクリーンショットで確認
- 次の作業: Motion Vector 生成、FSR2 統合、シェーディング強化（影・IBL）、性能計測

### 2026-12-25: Phase 0 / Phase 1 基盤実装（作業開始）

実装前に今回の作業内容を記録する。

- `Win32Application` の描画ループを `WM_PAINT` 依存から標準ゲームループへ変更
  - `PeekMessage` でメッセージ処理
  - メッセージが無い場合に `OnUpdate()` / `OnRender()` を呼び出す
  - `WM_PAINT` は `BeginPaint` / `EndPaint` で適切に validate する
- フレーム多重化
  - `FrameCount = 2`
  - フレームごとの `ID3D12CommandAllocator` / Fence / 定数バッファ / Render Target
  - フレームスロット再利用前に Fence 待機
  - 終了時に GPU 完了待ち
- Render Target / Depth / Motion Vector の準備
  - Scene HDR Color: `DXGI_FORMAT_R16G16B16A16_FLOAT`、Rec.709 Scene Linear、80 nits = 1.0
  - Depth: `DXGI_FORMAT_D32_FLOAT`、Reverse-Z（クリア 0.0、比較 `GREATER_EQUAL`）
  - Motion Vector: `DXGI_FORMAT_R16G16_FLOAT` をフレームごとに作成しクリア
- SwapChain を scRGB 固定にする
  - `DXGI_FORMAT_R16G16B16A16_FLOAT`
  - `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`
  - HDR / SDR 検出は行わず、常に scRGB float16 を出力
- Halton32 ジッター
  - base 2 / base 3、32 フレーム周期
  - ピクセルオフセット `[-0.5, 0.5]`
  - NDC オフセットに変換して Scene 用の ViewProjection に適用
- シェーダーと描画パス
  - Scene Pass: 逆 Z 射影 + Halton32 ジッターで HDR 三角形 2 枚を深度テスト付きで描画
  - Present Pass: Scene HDR をフルスクリーン三角形で scRGB SwapChain にコピー（色変換なし）
  - `shaders.hlsl` に SceneVS / ScenePS / PresentVS / PresentPS を実装
  - CMake の DXC ビルドを 4 エントリーポイントに更新
- クリーンビルドで Debug x64 のビルド成功を確認する

#### 実装結果（完了）

- 上記すべてを実装
- `Win32Application.cpp` の描画ループを標準ゲームループに変更
  - `PeekMessage` でメッセージ処理後、毎フレーム `OnUpdate()` / `OnRender()` を呼び出す
  - `WM_PAINT` は `BeginPaint` / `EndPaint` で validate のみ行う
- `D3D12HelloTexture` を 2 frames in flight に変更
  - フレームごとに CommandAllocator / Fence / SceneColor / Depth / MotionVector / 定数バッファを保持
  - フレームスロット再利用前に Fence 待機、終了時は GPU 完了待ち
- Scene Color を `DXGI_FORMAT_R16G16B16A16_FLOAT`（Rec.709 Scene Linear、80 nits = 1.0）に変更
- Depth を `DXGI_FORMAT_D32_FLOAT` の Reverse-Z に変更
  - クリア値 0.0、PSO の DepthFunc は `D3D12_COMPARISON_FUNC_GREATER_EQUAL`
  - 射影行列は Near=1.0 / Far=0.0 になるよう実装
- Motion Vector バッファを `DXGI_FORMAT_R16G16_FLOAT` でフレームごとに作成し、毎フレーム 0 でクリア
- SwapChain を `R16G16B16A16_FLOAT` + `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`（scRGB）に変更
- `Halton.h` を追加
  - Halton(2,3) を 32 フレーム周期で生成し、`[-0.5, 0.5]` ピクセルのジッターを返す
  - NDC オフセットに変換して Scene シェーダーのクリップ座標に適用
- `shaders.hlsl` を更新
  - `SceneVS` / `ScenePS`: Reverse-Z ViewProjection + Halton32 ジッター + HDR カラー三角形描画
  - `PresentVS` / `PresentPS`: フルスクリーン三角形で Scene HDR を scRGB SwapChain へコピー
- デモ描画として深度の異なる HDR 三角形 2 枚を描画
  - Near: 赤 (R=2.5, 80 nits 基準で 200 nits)
  - Far: 緑 (G=1.5, 80 nits 基準で 120 nits)
  - 深度テスト（Reverse-Z）で Near が Far に正しく勝つことを確認する構成
- ウィンドウ解像度を 1920x1080 に変更
- CMake の DXC コンパイルを 4 エントリーポイント（SceneVS / ScenePS / PresentVS / PresentPS）に更新
- Debug x64 クリーンビルド成功
  - `shaders_SceneVS.cso`, `shaders_ScenePS.cso`, `shaders_PresentVS.cso`, `shaders_PresentPS.cso` を生成
  - 実行して 3 秒以上安定動作することを確認（異常終了なし）

### 2026-12-25: HDR カラーパイプラインとジッター方式の確定

- Scene HDR Color Buffer を `R16G16B16A16_FLOAT`、Rec.709 Scene Linear 輝度に確定
- 表示出力は以下の 3 パスを用意し、ディスプレイ／DXGI のサポートに応じて選択する設計とした
  - scRGB: `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`、float SwapChain
  - HDR10/PQ: `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`、Rec.2020 + ST.2084
  - SDR/sRGB: `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709`、Tonemap + sRGB OETF
- D3D12/DXGI が任意のリニア Rec.709 float バッファから自動的に PQ 変換するわけではないため、
  SwapChain の色空間設定と、scRGB 以外ではアプリ側の変換が必要であることを設計に明記
- FSR2 は色域変換・PQ 変換の前（Rec.709 Scene Linear の段階）で適用する
- ジッターは Halton32（base 2/3、32 フレーム周期、`[-0.5, 0.5]` ピクセルオフセット）を採用

### 2026-12-25: Reverse-Z と輝度スケールの確定

- Depth Buffer は Reverse-Z を採用（`D32_FLOAT`、Near=1.0 / Far=0.0、クリア値 0.0、比較は GreaterEqual）
- Render Buffer の輝度は **80 nits = 1.0** とする絶対輝度スケールに確定
  - scRGB の 1.0 = 80 nits の規約に一致するため、scRGB パスではスケール変換なしで提示可能
  - HDR10/PQ パスでは `nits = value * 80` として ST.2084 へ入力する
  - SDR パスでは 80 nits = 1.0 を基準に Tonemap して sRGB 出力する

## 更新後のロードマップ（リアルタイム PBR ラスタライザ向け）

### Phase 0: D3D12 基盤

- フレーム多重化（2〜3 frames in flight）
- フレームごとの CommandAllocator / Fence 同期
- デスクリプタヒープ管理（RTV / DSV / SRV / CBV / Sampler）
- アップロード用リングバッファ
- リソースステート管理
- Debug Layer / DRED / PIX マーカー

### Phase 1: レンダーターゲット設計

- Scene Linear HDR Color Buffer
  - `DXGI_FORMAT_R16G16B16A16_FLOAT`
  - Rec.709 色域の Scene Linear 輝度を保持
  - **80 nits = 1.0** の絶対輝度スケール
- Depth Buffer
  - `DXGI_FORMAT_D32_FLOAT`
  - **Reverse-Z**（Near=1.0 / Far=0.0、クリア 0.0、比較 GreaterEqual）
- Motion Vector Buffer
  - 例: `DXGI_FORMAT_R16G16_FLOAT`
- 内部解像度と出力解像度を分離
  - 出力: 1920x1080
  - 内部解像度: FSR2 の品質モードに応じて設定（例: Quality で 1280x720 前後）
- 表示出力パス（SwapChain の色空間サポートをクエリして選択）
  - scRGB: `R16G16B16A16_FLOAT` + `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`
    - 80 nits = 1.0 の Rec.709 リニアのまま出力し、Windows / ディスプレイ / ドライバー側の色変換に委ねる
  - HDR10/PQ: `R10G10B10A2_UNORM` + `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`
    - Rec.709 → Rec.2020 色域変換 + `nits = value * 80` の輝度スケーリング + ST.2084 PQ OETF
    - `SetHDRMetaData` で ST.2086 メタデータを設定
  - SDR: `R8G8B8A8_UNORM` + `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709`
    - 80 nits = 1.0 を基準に Tonemap → sRGB OETF
- FSR2 は表示変換前の Rec.709 Scene Linear に対して適用する
- ジッターは Halton32（base 2/3、32 フレーム周期）を使用し、投影行列と FSR2 の jitter 入力に反映する

### Phase 2: glTF ローダ（Sponza 対応）

- `cgltf` または `tinygltf` で `.gltf` / `.glb` をロード
- Sponza の大規模シーンを想定した設計
  - 多数のメッシュ・マテリアル・テクスチャへの対応
  - テクスチャキャッシュと重複排除
  - 効率的なデスクリプタ管理（ディスクリプタテーブル方式を基本とし、必要なら Bindless を検討）
- glTF 仕様に沿った色空間設定
  - BaseColor / Emissive: sRGB
  - Metallic-Roughness / Normal / Occlusion: Linear
- 画像デコードとミップ生成（DirectXTex を想定）
- ノード階層、ワールド変換、材質情報の GPU 展開
- 法線マップ用の接線生成（MikkTSpace など）

### Phase 3: PBR シェーディング

- Cook-Torrance BRDF
  - GGX NDF
  - Smith Height-Correlated Visibility
  - Schlick Fresnel
  - Lambert / Burley Diffuse
- Metallic / Roughness ワークフロー
- 直接光（Directional / Point / Spot）
- 法線マッピング
- Alpha MASK / BLEND
- Double Sided 対応
- Shadow Map
- IBL（Prefiltered Environment Map + BRDF LUT）
- Forward で実装し、性能・機能要件に応じて Deferred 化を検討

### Phase 4: Depth / Motion Vector パス

- Depth Prepass（必要性を計測して判断）
- Motion Vector の生成
  - 前フレームの ViewProj とオブジェクト変換を使用
  - 動的オブジェクトは前フレームの World 行列を保持
  - ジッタを考慮
  - 背景・半透明・Alpha Mask の扱いを定義
- FSR2 が要求する入力形式・符号規約に合わせる
  - Motion Vector の単位・向きは FidelityFX SDK の仕様を確認して統一する

### Phase 5: FSR2 相当アップスケーラー統合

- AMD FidelityFX SDK の FSR2 / FSR3 Upscaler を利用
  - MIT ライセンス
  - NVIDIA / AMD の DX12 GPU で動作
- 入力
  - Color（Scene Linear HDR）
  - Depth
  - Motion Vector
  - Jitter
  - Exposure
  - Reactive Mask / Transparency Mask（必要に応じて）
- 処理順
  1. 内部解像度でシーンを描画
  2. FSR2 入力バッファを準備
  3. FSR2 で 1920x1080 にアップスケール
  4. Tonemap / sRGB 変換
  5. UI 描画・Present
- FSR2 の要件（シェーダーモデル、深度・モーションの規約）を確認し、AMD 最新 GPU でも問題ない構成にする

### Phase 6: 性能・品質調整（1920x1080 / 60fps）

- GPU タイムスタンプによるパス別計測
- Sponza での描画負荷測定（RTX 5050 / AMD GPU）
- ボトルネックに応じて以下を検討
  - バッチング・インスタンス化
  - フラスタムカリング
  - Depth Prepass
  - テクスチャ圧縮・ミップ
  - シェーダー最適化
- FSR2 の品質モードと内部解像度の調整

## 現在のファイル構成

```text
D3D12HelloWorldMod/
├── D3D12HelloWorld/          # オリジナルサンプル群（既存）
├── HelloWin32/               # 既存プロジェクト
├── HelloTextureMod/
│   ├── CMakeLists.txt
│   ├── D3D12HelloTexture.cpp
│   ├── D3D12HelloTexture.h
│   ├── DXSample.cpp
│   ├── DXSample.h
│   ├── DXSampleHelper.h
│   ├── Halton.h
│   ├── Main.cpp
│   ├── Win32Application.cpp
│   ├── Win32Application.h
│   └── shaders.hlsl
├── work_logs.md
├── LICENSE
└── .gitignore
```

## 次の作業候補

1. HelloTextureMod の描画基盤をフレーム多重化・デスクリプタ管理対応にリファクタリング
2. HDR Color / Depth / Motion Vector バッファの追加
3. `cgltf` または `tinygltf` と `DirectXTex` の導入
4. Sponza glTF のロードと基本メッシュ描画
5. PBR シェーディングの実装
6. FidelityFX FSR2 の統合と Motion Vector の仕様合わせ込み
7. RTX 5050 / AMD GPU での 1920x1080 60fps 計測

## 未決事項

- 内部解像度と FSR2 品質モードの初期値
- Forward / Deferred の最終選択
- glTF ローダの最終選定（`cgltf` / `tinygltf`）
- Sponza の配布元とライセンス確認
- FSR2 と FSR3 Upscaler のどちらを採用するか
- 使用する D3D12 Agility SDK / シェーダーモデルの最低要件
- HDR 表示時のトーンマッピング方式とピーク輝度の扱い（ディスプレイの MaxLuminance 取得方法を含む）
- Reverse-Z と FSR2 の Depth 入力規約の整合確認
