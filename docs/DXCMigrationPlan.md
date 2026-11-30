# 101Engine FXC → DXC 移行計画

- 調査日 2026-11-30（JST）
- 調査対象 作業ツリー（基点コミット `df37801`）

## 方針

ビルド時にすべての VS / PS を DXC で Shader Model 6.0 の DXIL に生成する。Renderer 組み込み用のシェーダーは生成したバイトコードを DLL に埋め込み、シェーダーの登録と VS / PS の接続検証は DXC のリフレクション API に切り替える。初回移行では `-HV 2018` を明示する案とする。HLSL の言語バージョンと Shader Model は別々に設定でき、今回のコンパイル確認はこの組み合わせで行った。 [DXC のコンパイルオプション](https://github.com/microsoft/DirectXShaderCompiler/blob/main/include/dxc/Support/HLSLOptions.td)

この案では、外部 `.cso` を読み込む呼び出し側の変更を抑え、組み込みシェーダーを外部アセットなしで登録できる。切り替え時は組み込みと外部アセットを同じ変更で更新する。DXIL と従来の DXBC はステージ間シグネチャのパッキングが異なり、世代をまたぐ VS / PS の接続はサポートされていない。 [DXIL 仕様のシグネチャパッキング](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst#signature-packing)

## 現行実装と変更箇所

| 箇所 | 現行実装 | 変更と理由 |
|---|---|---|
| [ルート CMake](../CMakeLists.txt#L20)、[Renderer の CMake](../Renderer/CMakeLists.txt#L60) | Renderer で `RENDERER_FXC` を検出し、他のターゲットも同じ変数を参照する。Renderer は `d3dcompiler` をリンクする。 | 共通の CMake スコープで x64 の DXC を検出する。SDK か公式 DXC 配布物のどちらかに由来をそろえ、採用バージョンを記録する。Renderer の内部依存として `dxcapi.h` と `dxcompiler.lib` を解決し、旧 API の削除後に `d3dcompiler` を外す。 |
| [RendererShaderAssets](../Renderer/CMakeLists.txt#L90) | `MeshVS`、`FullscreenVS` と PS 5 本を `main` でビルドする。 | `dxc.exe -T vs_6_0/ps_6_0 -E main -Fo …` に切り替える。出力名と `Common.hlsli`、`MaterialParams.hlsli`、`DisplayTransform.hlsli` への依存を引き継ぐ。 |
| [FrameworkShaderAssets](../FrameWork/cmake/FrameworkShaderAssets.cmake#L1) | `SkinnedMeshVS.cso` を生成する。Framework、Editor、Game、RendererSandbox がこの生成経路を利用する。 | `vs_6_0` に切り替える。Renderer の `Common.hlsli` への依存と、Engine 無効時にも Sandbox からビルドできる構成を維持する。 |
| [EditorShaderAssets](../Editor/CMakeLists.txt#L64) | Editor 専用の 9 エントリをビルドする。`Picking.hlsl` は `PickingVS`、`PickingSolidPS`、`PickingTexturePS` の 3 エントリを持つ。 | エントリ名、`SolidMask.cso` / `Outline.cso` への出力名変換、共有インクルードへの依存を引き継ぐ。[Editor が直接リンクする `d3dcompiler`](../Editor/CMakeLists.txt#L48) も削除対象。調査した Editor ソースと、実際に組み込む ImGui Win32 バックエンドには旧 API の呼び出しが見つからなかった。 |
| [RendererSandboxShaderAssets](../RendererSandbox/CMakeLists.txt#L18) | 三角形用の VS / PS を生成し、`SkinnedMeshVS.cso` と `LitPS.cso` も実行先へコピーする。 | 三角形の 2 本を SM 6.0 に切り替え、コピー元も DXIL にそろえる。通常の Engine ビルドと Sandbox 単独ビルドの両方を確認する。 |
| [組み込み HLSL の生成](../Renderer/CMakeLists.txt#L121)、[BuiltinShaderSources.h.in](../Renderer/src/BuiltinShaderSources.h.in)、[FallbackResources.cpp](../Renderer/src/FallbackResources.cpp#L13)、[SceneOutputResources.cpp](../Renderer/src/SceneOutputResources.cpp#L23) | フォールバック VS / PS は C++ 内の HLSL 文字列。表示用 `FullscreenVS` / `DisplayPS` と影用 `MeshVS` は CMake で include を展開して文字列化する。5 本とも Renderer 初期化中に `RegisterBuiltinShader` から `D3DCompile` を呼ぶ。 | フォールバックの HLSL を 2 ファイルへ移し、残り 3 本は既存 HLSL を共有する。DXC の `-Fh` / `-Vn` などで Renderer 専用ヘッダーを生成し、`101Renderer` 自体を生成物に依存させる。登録処理は生成されたバイト列を既存のシェーダー登録経路に渡す。これにより、初期化中のコンパイルと CMake による include の文字列置換を取り除ける。 |
| [ShaderData.cpp の ReflectShader](../Renderer/src/Resource/ShaderData.cpp#L538) | `D3DReflect` で `ID3D12ShaderReflection` を取得する。ステージを照合したうえで、バージョンが厳密に 5.0 であることを要求する。 | DXIL バイト列を `DxcBuffer` として `IDxcUtils::CreateReflection` に渡す。バージョン検査は初回ターゲットの 6.0 に変更する。ステージ検査と既存のメタデータ抽出処理を引き継ぐ。コンテナーのリフレクション情報が必要なため、`-Qstrip_reflect` は指定しない。 |
| [DrawSystem.cpp の ValidateShaderLink](../Renderer/src/DrawSystem.cpp#L73) | パイプライン登録時に VS / PS 両方を再度 `D3DReflect` し、使用される PS 入力についてセマンティクス名、インデックス、型、マスクを検査する。 | `ReflectShader` と同じ Renderer 内部のリフレクション取得処理を使う。ここも切り替えないと、シェーダー登録を通過してもパイプライン登録に失敗する。PS がない深度専用パイプラインの分岐も確認する。 |
| [Device.cpp の Device::Initialize](../Renderer/src/Backend/Device.cpp#L93) | アダプター 0 で Feature Level 12_1～11_0 の順にデバイス作成を試みる。シェーダーモデルの照会は行っていない。 | デバイス作成後、オブジェクトをメンバーへ移譲する前に `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, …)` を行う。6.0 を要求し、照会に失敗した場合や返却値が 6.0 未満の場合は初期化時に理由を返す。Feature Level だけでは SM 6.0 の可否を確認できない。 |
| [Game の CMake](../Game/CMakeLists.txt#L37)、[Editor のコピー処理](../Editor/CMakeLists.txt#L57)、[Sandbox のコピー処理](../RendererSandbox/CMakeLists.txt#L37)、[README](../README.md#L5) | 実行ファイルの近くへ `.cso` を配置し、README は FXC 入り SDK を要求する。 | `dxcompiler.dll` を Renderer を使う EXE とテストの実行先へ配置する。採用する DXC 一式でコンパイル時に利用する `dxil.dll` の場所も確認する。組み込みをビルド時に生成する場合は、実行時に `dxil.dll` が必要かを対象パッケージで確認する。README に DXC の取得元、SM 6.0 対応の要件、古い `.cso` の再生成手順を記載する。DXC を同梱する場合は採用配布物のライセンス表示も確認する。 |

リフレクション API は DXIL コンテナーから既存コードと同じ `ID3D12ShaderReflection` を取得できる。Shader Model の照会は、入力したバージョンを上限としてデバイスが対応する値を返す。 [CreateReflection](https://learn.microsoft.com/en-us/windows/win32/api/dxcapi/nf-dxcapi-idxcutils-createreflection) · [D3D12_FEATURE_DATA_SHADER_MODEL](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_shader_model) · [DXC の配布物](https://github.com/microsoft/DirectXShaderCompiler/releases) · [DXIL の検証と実行](https://github.com/microsoft/DirectXShaderCompiler/wiki/Running-Shaders)

### 既存のインターフェースを使える箇所

- [`ShaderDesc`](../Renderer/include/Renderer/DrawTypes.h#L147) はステージとバイト列を受け取る。`ReflectShader` は登録時にバイト列を `ShaderContent` へコピーするため、生成ヘッダーや呼び出し元の一時バッファから同じ登録経路を利用できる。
- [`RendererAssets::LoadShader`](../RendererAssets/src/AssetFiles.cpp#L594) と [Framework](../FrameWork/src/Engine/Resource/RenderAssetResources.cpp#L24)、[Editor](../Editor/src/Rendering/EditorShaderLoader.h)、[Sandbox](../RendererSandbox/src/main.cpp#L25) のローダーは、ファイルをバイト列として登録する。`.cso` を同名で再生成すれば、公開 API やファイル名の変更は不要。
- [`PipelineGpu.cpp`](../Renderer/src/Backend/PipelineGpu.cpp#L306) は VS / PS のポインターとサイズを D3D12 の PSO 作成に渡す。ルートシグネチャは既存のメタデータから構築する。`D3D12SerializeRootSignature` が返す `ID3DBlob` はルートシグネチャのシリアライズ用なので、DXC の Blob への置換対象から外れる。

## 実装順序

1. **DXC の取得元と対象環境を決める。** 初回は `vs_6_0` / `ps_6_0`、`-HV 2018` を候補とする。SDK と公式配布物のどちらを使うかを決め、構成時に CLI、ヘッダー、インポートライブラリ、DLL の欠落を診断できるようにする。製品として SM 5.0 環境を引き続き対象とする場合は、全シェーダーを同一世代で供給する互換経路が別途必要になる。調査時点でリポジトリ内に追跡された `.cso` は見つからず、外部利用者が所有する DXBC の有無は未確認。
2. **生成規則と組み込みシェーダーを切り替える。** 4 箇所の CMake 規則と組み込み用のヘッダー生成を更新する。再構成後は新しいビルドディレクトリで初回ビルドし、旧ビルドから切り替える場合は生成先と EXE 側の `.cso` を再生成する。HLSL や共有 include だけを変更したときも、各 EXE の `shaders` ディレクトリが更新されることを確認する。Renderer 共通シェーダーの一部は現行の EXE の `POST_BUILD` でコピーするため、EXE の再リンクが発生しない場合にコピーが更新されるかを確認し、必要ならコピーをシェーダー依存ターゲットへ移す。
3. **Renderer の読み取りと起動条件を切り替える。** 共通のリフレクション取得処理、バージョン検査、VS / PS 接続検査、SM 6.0 のデバイス照会、DLL 配置を適用する。リフレクション失敗時の `HRESULT` とシェーダーのステージを診断に含める。起動可能な状態として取り込む単位には、手順 2 と 3 の両方を含める。
4. **旧依存を削除して検証する。** 使用箇所の解消を確認したあと、Renderer と Editor の `d3dcompiler` リンク、FXC 検出コード、不要になった文字列埋め込みテンプレートを削除する。更新したビルド・配布手順で起動確認を行う。

ビルド生成の変更量を抑える案としては、組み込みソースの埋め込みを続けて、実行時コンパイルだけを `IDxcCompiler3::Compile` に置き換える方法がある。この場合は `IDxcResult::GetStatus`、`DXC_OUT_ERRORS` と `DXC_OUT_OBJECT` の処理が必要になり、起動時にもコンパイラによる検証・署名が必要になる。現行の組み込み HLSL は固定なので、実行時コンパイルを外せるビルド時生成を推奨する。 [IDxcCompiler3](https://learn.microsoft.com/en-us/windows/win32/api/dxcapi/ns-dxcapi-idxccompiler3) · [IDxcResult](https://learn.microsoft.com/en-us/windows/win32/api/dxcapi/ns-dxcapi-idxcresult)

## 検証

### 調査時に確認した結果

Windows SDK `10.0.26100.0` の x64 DXC `1.9.2602.17` で、既存のビルド対象 19 エントリ（Renderer 7、Framework 1、Editor 9、Sandbox 2）と C++ から抽出したフォールバック用 2 エントリを直接コンパイルした。全 21 エントリが、HLSL ソース修正なしで `-HV 2018` と SM 6.0 のコンパイルに成功した。組み込みシェーダーのうち `MeshVS`、`FullscreenVS`、`DisplayPS` は、この 19 エントリに含まれる元の HLSL を使った。

`MeshVS` では、同じ DXC 呼び出しで `-Fo` と `-Fh` / `-Vn` を併用し、外部 `.cso` と組み込み用のバイト配列ヘッダーを同時に生成できることも確認した。

独立した検証プログラムで、上記の組み込み 3 本と `SkinnedMeshVS`、`TriangleVS`、`TrianglePS` の計 6 本から `IDxcUtils::CreateReflection` でリフレクションを取得できた。バージョンはすべて 6.0 で、`D3D12_SHADER_INPUT_BIND_DESC::NumSamples` は `gBoneMatrices` が 64 バイト、`Positions` と `Color` が各 16 バイトだった。現行の [StructuredBuffer ストライド取得](../Renderer/src/Resource/ShaderData.cpp#L399) はこの 3 例で使える。

### 実装後の受け入れ条件

| 観点 | 確認内容 |
|---|---|
| クリーンビルドと差分ビルド | Debug / Release で `101Editor`、`101Game`、`RendererSandbox` をビルドする。`ENGINE101_BUILD_ENGINE=OFF` で Sandbox を、両オプションを OFF にして `101Renderer` を単独ビルドする。共通の `.hlsli` と `.hlsl` を変更し、再リンクの有無にかかわらず反映されることを確認する。 |
| リフレクション | 同じ HLSL を FXC と DXC で生成し、Renderer が消費する項目を比較する。定数バッファのサイズ・メンバーの型とオフセット・`D3D_SVF_USED`、SRV とサンプラーの名前・番号・`space0`、スキニングのストライド、頂点入力とカラー出力、VS / PS のセマンティクスとマスクを確認する。差があれば、`ShaderMetadata`、マテリアルのパッキング、ルートシグネチャまたは入力レイアウトへの影響を確認する。 |
| 初期化と初回描画 | [`Renderer.FrameSubmission`](../Renderer/CMakeLists.txt#L69) で Renderer の初期化・フレーム送信を確認する。各アプリで実際に描画し、遅延生成される PSO も確認する。Sandbox の三角形とスキニング、Game の Lit・テクスチャ・影・HDR 表示、Editor の ImGui・選択アウトライン・ピッキング・コライダー表示、欠損アセット時のフォールバックを確認する。 |
| エラー経路と配布 | 旧 SM 5.0 の `.cso`、破損したバイト列、ステージ不一致、VS / PS の入力出力不一致が登録時に失敗することを確認する。SM 6.0 非対応環境を用意できる場合は、初期化時の診断を確認する。Visual Studio や SDK の PATH に依存しない環境で配布先の EXE を起動する。 |

リポジトリに対する実装、切り替え後の CMake ビルド、メタデータの全項目比較、GPU 上の PSO 作成と描画は未検証。
