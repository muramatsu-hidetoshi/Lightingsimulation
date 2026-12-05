# LightingSimulation (DirectX 11)

DirectX 11 / HLSL で構築した、**物理ベースレンダリング（PBR）** と **2.5D セルルック表現** をリアルタイムに組み合わせ・比較検証できるライティング実験サンドボックスです。

---

## 開発環境・使用技術

- **言語 / グラフィックス API**: C++20 / DirectX 11 / HLSL (Shader Model 5.0)
- **IDE / ビルド**: Visual Studio 2026 (`v145` / x64)
- **外部ライブラリ (`Lightingsimulation/external/`)**:
  - **Dear ImGui (Docking)** — エディタ UI・グラフエディタ・バッファプレビュー
  - **ImGuizmo** — 3D ビューポート上の Move / Rotate / Scale ギズモ
  - **Assimp** — 3D モデル・ボーン・アニメーション読み込み
  - **stb** — テクスチャ・`.hdr` 環境マップ読み込み
  - **nlohmann/json** — シーン・プリセットのシリアライズ

---

## 描画パイプライン（11 パス構成）

```text
[1. ShadowPass]        ライト別シャドウマップ配列 (Texture2DArray, 最大20スライス / 太陽光CSM 3カスケード)
       ↓
[2. GBufferPass]       不透明オブジェクトの Albedo / Metallic / Normal / Roughness / ID / EntityId を MRT 4枚へ出力
       ↓
[3. SSAOPass]          深度・法線・4x4回転ノイズによる環境遮蔽計算 + Bilateral Blur
       ↓
[4. LightingPass]      Compute Shader (ClusterCull) + G-Buffer + Shadow配列 + Split-Sum IBL + 2.5Dカーブ
       ↓
[5. ForwardTransparent] 半透明マテリアルを Back-to-Front ソート・深度テスト付きでアルファブレンド描画
       ↓
[6. SSRPass]           ビュー空間レイマーチングによるスクリーンスペース反射
       ↓
[7. VolumetricFogPass] 1/2解像度レイマーチング (Sun + Spot/Point シャドウ連動) + Bilateral Blur
       ↓
[8. EdgeRimPass]       深度・法線差によるアウトライン + スクリーンスペース・リムライト
       ↓
[9. BloomPass]         縮小バッファ (1/2, 1/4) 分離ガウシアンブラーによる Bloom + ディフュージョン
       ↓
[10. ToneMapPass]      ACES トーンマップ + カラーグレーディング + ビネット + 色収差 + デバッグビュー
       ↓
[11. SMAAPass]         エッジ検出 (Edges) → ブレンド重み (Weights) → 近傍ブレンドによる空間的 AA
```

---

## 主な実装技術

### 1. ライティング & シャドウ
- **統一 `LightData` (112 bytes, `StructuredBuffer`) 全 11 種**:
  - `Directional`, `Point`, `Spot`, `Hemisphere`, `Tube`, `Projector`
  - `AreaRect` / `AreaDisk`（代表点法 + テクスチャ/プロシージャル投影）、`AreaSphere`、`AreaRing`、`IES`（内蔵 3 プロファイル + カスタム 1D テクスチャ）
- **複数ライトシャドウ (`Texture2DArray`) & CSM**:
  - `Directional`（**CSM 3 カスケード** + Texel Snapping）、`Spot` / `Projector` / `IES` / 片面 `Area`（透視投影）、`Point` / `AreaSphere`（`±XYZ` 6 面全方向・FOV 90°）— 最大 20 スライス
  - ハードウェア深度比較 `SampleCmpLevelZero` + 3×3 PCF ソフトシャドウ + カスケード可視化
- **Deferred + Forward ハイブリッド**:
  - 不透明は G-Buffer、半透明マテリアル（`Transparent (Forward)` / `Opacity`）は `ForwardTransparentPass` で Back-to-Front ソート・深度テスト付きアルファブレンド＋フレネル透過描画
- **Split-Sum IBL (`IBLResources` + `IBLBake.hlsl`)**:
  - `.hdr` Equirectangular 画像から 512×512 Cubemap・Irradiance・Prefilter・BRDF LUT を生成（Y 軸回転対応）

### 2. パフォーマンス最適化
- **Clustered Shading (Compute Shader)**:
  - `16 × 9 × 24`（3,456 クラスター）の対数深度スライス AABB 構築（`CSBuildClusters`）
  - ビュー空間での球-AABB 交差判定と `InterlockedAdd` によるライトインデックスリスト構築（`CSCullLights`, 最大 256 灯）
  - クラスター内ライト数の **ヒートマップ可視化** に対応
- **Frustum Culling**:
  - メッシュのローカル AABB と Gribb-Hartmann 法による 6 平面抽出で、`GBufferPass`・`ShadowPass`（平行投影 / 透視投影 / Point 6 面）の視錐台外オブジェクトをスキップ

### 3. PBR & 2.5D セルルック・スタイライズ表現
- **PBR ⇔ 2.5D セルルック融合**:
  - `256×1` 動的テクスチャ (`R32G32_FLOAT`) へ直接光・間接光の階調化カーブを焼き込み、`ToonBlend` で連続ブレンド
  - **Lighting Layers (ID 0..7)** によるレイヤー別 Direct/IBL/Shadow/ティント調整
- **シェーディングモデル**:
  - `Standard PBR`, `2.5D Toon`, `MatCap / Clay`, `Hologram` (Bayer ディザ透過 + 走査線), `RimAnime`, `Flat / Faceted`, `Subsurface Scattering`, `Painterly`, `ComicHalftone`

### 4. エディタ・ツール機能
- **GPU パス別プロファイラ (`GpuProfiler`)**:
  - 3 フレーム遅延非同期 Timestamp Query により、CPU ストールなしで各パスの処理時間（ms）と合計 GPU 時間をリアルタイム計測・表示
- **ミニ ECS & 親子階層**: `Transform` / `Hierarchy` / `MeshRenderer` / `Animator` / `Light`
- **Undo / Redo & 未保存確認**: `Ctrl+Z` / `Ctrl+Y`（最大 50 履歴）、タイトルバー `*` 表示、終了／シーン切替時の確認モーダル
- **シェーダーホットリロード (`ShaderHotReload`)**: VS / PS / CS の保存検知による自動再コンパイル・エラー表示
- **GPU ピッキング**: `1×1` ステージングコピーによるクリックオブジェクト選択
- **アセット管理 & シーン保存**: GUID ベースのアセットキャッシュ、`.scene.json` 保存・復元

---

## 検証用デモシーン (`Lightingsimulation/assets/Scenes/`)

| シーンファイル | 内容 |
| :--- | :--- |
| `default.scene.json` | 基本シーン（PBR / 2.5D 実験用） |
| `multi_shadow_demo.scene.json` | Directional + Spot 2 灯 + Point 6 面の複数シャドウ確認用 |
| `volumetric_spot_shadow_demo.scene.json` | 障害物で遮られる影付き Volumetric Spot 光条確認用 |
| `volumetric_fog_demo.scene.json` | 太陽光ゴッドレイ + 霧散乱確認用 |
| `toon_curve_demo.scene.json` | 直接光・間接光の多段階階調カーブ確認用 |
| `new_lights_demo.scene.json` | 新規ライト 5 種（Textured Area / Disk / Sphere / Ring / IES）比較用 |

---

## ビルド・操作方法

### ビルド (`Debug | x64`)
`Lightingsimulation.sln` を Visual Studio 2026 で開いてビルドするか、以下の MSBuild コマンドを実行します。

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" Lightingsimulation\Lightingsimulation.vcxproj /p:Configuration=Debug /p:Platform=x64 /m /v:minimal
```

### 主な操作・ショートカット
- **カメラ**: 左ドラッグ（回転）、右/中ドラッグ（パン）、ホイール（ズーム）、`WASD` + `QE`（移動、Shift で高速化）、`F`（選択オブジェクトへフォーカス）
- **ギズモ**: `1`（移動）、`2`（回転）、`3`（スケール）
- **ファイル / 編集**: `Ctrl+S`（上書き保存）、`Ctrl+Shift+S`（別名保存）、`Ctrl+O`（開く）、`Ctrl+Z` / `Ctrl+Y`（Undo / Redo）、`Ctrl+D`（複製）、`Delete`（削除）
