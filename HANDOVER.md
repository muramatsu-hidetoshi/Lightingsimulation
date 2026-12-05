# プロジェクト引き継ぎ書：LightingSimulation (DX11)

## 1. プロジェクト概要・目的
- **目的**: 就活プレゼン・検証向けの「ライティング実験サンドボックス」。ガチ PBR と 2.5D セルルック PBR を自由な組み合わせ・リアルタイム編集で試せる DirectX 11 ツール。
- **進め方**: ユーザーは理論解説や `/plan`、`/grill-me` を交えながら段階的に開発・実機確認を進めるスタイルを希望。説明はわかりやすく丁寧に。

---

## 2. 環境・ビルド手順
- **プロジェクトパス**: `C:\Users\hide\source\repos\Lightingsimulation`
- **IDE / ツールセット**: Visual Studio 2026 (`VCProjectVersion` 18.0 / `v145` / `C++20` / `Unicode` / `/utf-8`)
- **外部ライブラリ (`Lightingsimulation/external/`)**: `imgui` (Docking 対応), `imguizmo`, `assimp`, `stb`, `nlohmann/json`
- **MSBuild コマンド (`Debug | x64`)**:
  ```powershell
  & "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" Lightingsimulation\Lightingsimulation.vcxproj /p:Configuration=Debug /p:Platform=x64 /m /v:minimal
  ```
- **シェーダーコンパイル検証 (`fxc.exe`)**:
  ```powershell
  "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe"
  ```

---

## 3. 現在の実装済みアーキテクチャ

### 描画パイプライン実行順 (`Lightingsimulation/src/main.cpp`)
1. **`ShadowPass`** (`shaders/Shadow.hlsl`):
   - **`Texture2DArray` (最大 20 スライス, `R32_TYPELESS`)** による複数ライトシャドウ対応（`Scene::SyncLightsToContext` で自動割り当て、`Buffer Preview` 用 2D プレビュー SRV 保持）
   - メイン `Directional`（**CSM 3 カスケード** + Texel Snapping）、`Spot` / `Projector` / `IES` / 片面 `Area`（透視投影）、`Point` / `AreaSphere`（`±XYZ` 6 面全方向・FOV 90°）に対応
   - `Frustum.h`（Gribb-Hartmann 法）によるライト別フラスタムカリング対応
2. **`GBufferPass`** (`shaders/GBuffer.hlsl`):
   - MRT 4 枚 + Depth (`RT0`: Albedo/Metallic, `RT1`: Normal/Roughness, `RT2`: MaterialID/LightingID/OutlineMask, `RT3`: `EntityId` `R32_UINT`)
   - プリミティブ・Assimp モデル・スキニングアニメーション (`BoneCB`)・カメラフラスタムカリング対応（`transparent` マテリアルはスキップ）
3. **`SSAOPass`** (`shaders/SSAO.hlsl`): `R8_UNORM` + Bilateral Blur
4. **`LightingPass`** (`shaders/Lighting.hlsl` + `shaders/ClusterCull.hlsl`):
   - **Clustered Shading (Compute Shader)**: 16×9×24 クラスター分割＋球-AABB 交差判定（最大 256 灯、ヒートマップ可視化対応）
   - **統一 `LightData` (112 bytes, `StructuredBuffer<LightData>`) 全 11 種**:
     - `Directional (0)`, `Point (1)`, `Spot (2)`, `AreaRect (3)`, `Tube (4)`, `Hemisphere (5)`, `Projector (6)`
     - `AreaDisk (7)`, `AreaSphere (8)`, `AreaRing (9)`, `IES (10)`（`AreaRect` / `AreaDisk` は Textured Area Light にも対応）
   - **Split-Sum IBL (`IBLResources` + `shaders/IBLBake.hlsl`)**:
     - 512×512 Cubemap、`LoadFromHdr()`（`.hdr` Equirectangular → Cubemap + Irradiance/Prefilter 再ベイク）、`ResetToProcedural()`、Y 軸回転 (`iblRotation`)
   - **2.5D 階調化カーブ**:
     - `256×1` 動的テクスチャ (`R32G32_FLOAT`, `t16`) に Direct / Indirect カーブを格納（Step/Linear モード、`0.008` フェザー）
   - **Lighting Layers (ID 0..7)** & 各種シェーディングモデル（PBR / Clay / Hologram / AnimeRim / SSS / Painterly / Comic 等）
   - **複数シャドウ参照**: `gShadowViewProjs[20]` と `Texture2DArray`（CSM カスケード選択・`SelectPointShadowFace` 6 面判定・カスケード可視化対応）
5. **`ForwardTransparentPass`** (`shaders/ForwardTransparent.hlsl`): Back-to-Front ソート・G-Buffer 深度テスト（書込 OFF）・アルファブレンド＋フレネル透過
6. **`SSRPass`** (`shaders/SSR.hlsl`): スクリーンスペース反射
7. **`VolumetricFogPass`** (`shaders/VolumetricFog.hlsl`): 1/2 解像度レイマーチング（Sun + Spot/Projector/IES/Point/AreaSphere の Shadow 配列連動ゴッドレイ + Height Fog + Bilateral Blur）
8. **`EdgeRimPass`** (`shaders/EdgeRim.hlsl`): 深度・法線アウトライン + スクリーンスペース・リムライト
9. **`BloomPass`** (`shaders/Bloom.hlsl`): Bloom + ディフュージョンフィルター
10. **`ToneMapPass`** (`shaders/ToneMap.hlsl`): ACES トーンマップ + カラーグレーディング・ビネット・色収差（SMAA 有効時は `ctx.ldrColor` へ出力）
11. **`SMAAPass`** (`shaders/SMAA.hlsl`): 3 パス（Edge Detection / Blending Weight / Neighborhood Blending）でバックバッファへ出力（`Edges` / `Weights` デバッグ表示対応）

### エディタ UI・操作・シーン管理
- **ウィンドウ & DockSpace (`src/main.cpp`)**:
  - 最大化起動 (`SW_SHOWMAXIMIZED`)・リサイズ追従、`imgui_layout_v2.ini` + `DockBuilder` 初期構築（`Reset Layout` 対応）、上部メニューバー（`File`, `Edit`, `View Mode`, `Panels`, `Reset Layout`, `FPS/GPU`）。
  - Windows ショートカット（`Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+O`, `Ctrl+Z`, `Ctrl+Y`, `Ctrl+D`, `Delete`, `F`）、`UndoHistory`（最大 50 履歴）、未保存 `*` 検知と終了／切替確認モーダル。
  - `GpuProfiler`（3 フレーム非同期 Timestamp Query によるパス別 ms 計測）。
  - 中央 3D ビューポート左上に Unity 風 Gizmo ベクターアイコンバー（Move/Rotate/Scale/Local-World）を配置。
- **3D ビューポート・ピッキング**: `RenderContext::PickEntityAt()`（1×1 ステージングコピー、ライトアイコンクリック優先、ドラッグ < 4px の左クリック解放時）。
- **UI パネル**:
  - `ControlPanel.cpp`: 4 タブ構成（`Lighting` / `2.5D / Cel` / `Post & AA` / `System`）、Direct/Indirect 階調化カーブグラフエディタ、`Buffer Preview`、`GPU Profiler (ms)`、`Clustered Shading` / `Frustum Culling` / `CSM` 切替。
  - `HierarchyPanel.cpp`: 親子階層管理・複製・削除・プリミティブ/ライト/モデル追加。
  - `InspectorPanel.cpp`: Transform / MeshRenderer / Material（`Transparent (Forward)` / `Opacity` 含む） / LightComponent 全種（`Cast Shadow` 切替含む）・テクスチャ D&D / Animator 再生制御。
  - `ProjectPanel.cpp`: 上部 2 行ツールバー（1 行目: Import/Refresh/Search/Size、2 行目: ハイライト付き `Scene:` 入力 + `Save Scene` / `Load Scene...`）+ アセットグリッド。
- **検証用デモシーン (`Lightingsimulation/assets/Scenes/`)**:
  - `default.scene.json`
  - `volumetric_fog_demo.scene.json`（ゴッドレイ・霧散乱確認用）
  - `toon_curve_demo.scene.json`（直接光/間接光の多段階調確認用）
  - `multi_shadow_demo.scene.json`（Directional + Spot 2 灯 + Point 6 面の複数シャドウ確認用）
  - `volumetric_spot_shadow_demo.scene.json`（障害物で遮られる影付き Volumetric Spot 光条確認用）
  - `new_lights_demo.scene.json`（新規ライト 5 種：Textured Area / Disk / Sphere / Ring / IES 比較用）

---

## 4. 次のチャットでの引き継ぎ・拡張候補
1. **CSM カスケード境界ブレンド & PCSS（距離依存ソフトシャドウ）検討**: カスケード間のシームレス化や影のリアルさ向上。
2. **Forward 半透明パスの機能拡充**: 屈折（背景 HDR リフラクション）や Spot/Point シャドウ・Volumetric とのさらなる調和。
3. **アセット・マテリアルプリセット拡充**: ガラス・金属・肌などのワンクリックマテリアルプリセットや、`Forward` 半透明用デモシーンの追加。
