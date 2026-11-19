# プロジェクト引き継ぎ書：LightingSimulation (DX11)

## 1. プロジェクト概要・目的
- **目的**: 就活プレゼン向けの「光の実験サンドボックス」。ガチPBR（バイオ7級のリアル表現）と2.5DセルルックPBRを自由な組み合わせで試せるツール。
- **解決したい課題（旧環境からの刷新理由）**:
  - アニメ調固定でPBRをねじ込めない問題を解消する。
  - ポストエフェクト（ワールドスタイル）が強すぎてマテリアル・ライト差が潰れる問題を、HDRリニアワークフローと責務分離で解消する。
- **進め方**: ユーザーは Microsoft Visual Studio (`.slnx`/`.vcxproj`) で作業するスタイルを希望。設計や実装は段階的・対話的に進めたい。

---

## 2. 環境・現在の実装状況
- **プロジェクトパス**: `C:\Users\hide\source\repos\Lightingsimulation`
- **IDE / ツールセット**: Visual Studio 2026 (`VCProjectVersion` 18.0 / `v145` / `C++20` / `Unicode` / `/utf-8` 設定済み)
- **実装済み**:
  - `Lightingsimulation/src/main.cpp`: Win32 ウィンドウ生成、DX11 初期化（`ComPtr`、`_DEBUG` 時デバッグレイヤー有効、`WM_SIZE` リサイズ対応）、濃紺での画面クリア＋`Present` まで実装済み。
  - `CL.exe` でのコンパイルは警告・エラー 0 を確認済み（MVS上での x64 / Debug F5 起動確認待ち）。
- **未実装**: ImGui 組み込み、各レンダリングパス、シェーダー実装。

---

## 3. 確定済みの描画パイプライン設計図

### 全体アーキテクチャ
- **ベース方式**: **Deferred Rendering (Pixel Shader)**
  - 将来 Clustered Shading を載せる場合は Lighting Pass のみ Compute Shader に差し替える。
- **C++ 構造**:
  - `RenderContext`: G-Buffer、Shadow/SSAO/SSR、HDR Ping-Pong バッファ (`hdrA`/`hdrB`, `SwapHDR()`)、ライト・カメラ情報を保持。
  - `RenderPass`: `bool enabled` と `Execute(RenderContext& ctx)` を持ち、各パス終了時に `ClearBindings()`（SRV/RTV アンバインド）を必ず実行する。
  - `ShaderHotReload`: `std::filesystem::last_write_time` で監視。仮コンパイル成功時のみ `ComPtr` を差し替え、失敗時は旧シェーダーを維持し ImGui にエラーを表示。

### G-Buffer 構成（3枚 + Depth）
- **RT0 (`R8G8B8A8_UNORM_SRGB`)**: Albedo (RGB) / Metallic (A) ※リニア空間計算
- **RT1 (`R16G16B16A16_FLOAT`)**: World Normal (RGB, カプセル法線ブレンド済み) / Roughness (A)
- **RT2 (`R8G8B8A8_UINT`)**: MaterialID (R) / LightingID (G) / OutlineMask (B) / 予備 (A)
- **Depth (`R24G8_TYPELESS`)**: 深度（ワールド座標は逆行列で復元し帯域節約。SSAO/SSR/アウトライン/リムでも使用）

### 実行パス順
1. **Shadow Pass**: ライトごと深度マップ (`R32_TYPELESS`)、影 ON/OFF 対応
2. **G-Buffer Pass**: 上記 MRT 3枚 + Depth 出力
3. **SSAO Pass** (ON/OFF可): `R8_UNORM` + Bilateral Blur（2.5Dでは影色マスクにも応用）
4. **Lighting Pass** (`R16G16B16A16_FLOAT` HDR出力・1.0以上をクランプせず保持):
   - `StructuredBuffer<LightData>` 1本に統一（平行・点・スポット + IESプロファイル + `shadowIndex` + `lightingID`）。
   - **PBR**: GGX + Smith-GGX + Fresnel-Schlick + Split-Sum IBL。
   - **2.5D融合**: `NdotL`（直接光Diffuse）と間接光Diffuseのみ階調化カーブ＋間接光彩度調整。SpecularはPBRを活かす。`LightingID` でキャラのみライト仰角を寝かせる。
5. **SSR Pass** (ON/OFF可): Lighting 直後の HDR バッファを参照してレイマーチングし、IBL Specular とブレンド。
6. **PostProcess / World Style Pass** (HDR Ping-Pong):
   - ① **アウトライン**（リニア深度＋法線エッジ検出、`OutlineMask` 適用）＋ **スクリーンスペース・リムライト**（深度差で輪郭内側にHDR加算）
   - ② **Bloom ＋ ディフュージョンフィルター**（縮小ブラー共用、Bloomは加算、ディフュージョンはScreen合成）
   - ③ **Tone Mapping (ACES等) ＋ ガンマ補正**（`0〜1` sRGB へ圧縮）
   - ④ **カラーグレーディング / ビネット / 色収差**
7. **ImGui Pass**: 全パラメータ調整、G-Buffer/中間テクスチャプレビュー、プリセット保存。

---

## 4. 次のステップ
1. MVS で `x64 / Debug` を選択して F5 起動（濃紺ウィンドウが出るか確認）
2. `ImGui` の組み込み（vcpkg または `external/imgui/`）
3. `RenderTarget` / `RenderPass` / `ShaderHotReload` の実装と、プリミティブ球体＋床の描画
