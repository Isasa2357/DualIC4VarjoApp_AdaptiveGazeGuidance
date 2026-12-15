# DualIC4VarjoApp_AdaptiveGazeGuidance

IC4Extで2台のIC4カメラをD3D12テクスチャとして取得し、同期してVarjoXRのPlaneへ左右眼別に表示する実験用アプリケーションです。

このブランチではIC4Ext v2のReadOnly共有フレーム方式へ移行しています。カメラごとに出力先の数だけGPUテクスチャを複製するのではなく、左右カメラは1本の中央ingressへフレームを発行し、1本の中央`FrameSyncThread`が同期済み`ReadOnlyFrameSet`を複数consumerへfan-outします。

カメラの指定は**シリアルIDのみ**です。カメラインデックスやunique nameによるカメラ選択は使用できません。

## 依存バージョン

- IC4Ext: v2 shared ReadOnly pipeline、commit `abb4488eeb63a06464a5859e1d488092f7e71789`
- VarjoXR: commit `d8ee031f7ecfea9d92c2b00d8e4b9d47880db5e4`
- VarjoToolkit: commit `8512ba418dc0e63c67b6e0518ef84dc2b53fb39d`
- D3D12Helper: `v1.13.1`
- OpenCV: vcpkg `x64-windows`

## IC4Ext v2の共有フレーム構成

```text
left IC4 camera  --\
                   +--> shared IndexedReadOnlyFrameQueue
right IC4 camera --/                 |
                                    v
                         central FrameSyncThread
                                    |
                   +----------------+----------------+
                   |                |                |
                   v                v                v
              Varjo output      ImGui output    calibration /
                                                recording output
```

各出力は同じIC4Ext FramePool上のimmutable GPUテクスチャを`ReadOnlyFrame`として参照します。同期出力を追加しても、IC4Ext側でカメラテクスチャの出力別コピーは作成しません。

`ReadOnlyFrame` / `ReadOnlyFrameSet`はconsumerがGPU処理を終えるまで保持し、IC4ExtのFramePoolが使用中テクスチャを再利用しないようにします。

## Varjoへの表示

通常レンダリングは`XRSpace`の専用レンダースレッドで実行します。

```text
central FrameSyncThread
        |
        v
Varjo ReadOnlyFrameSet queue
        |
        v
XRSpace render thread
  +-- 最新の同期済み左右フレームを取得
  +-- left camera  -> Varjo Eye::Left
  +-- right camera -> Varjo Eye::Right
  +-- HLSL constantsを反映
  +-- Plane render / Varjo submit
  +-- rendered_frames.csv用データをlogger queueへ投入
```

Varjo表示用の`StereoDisplayTextureRing`は、共有カメラテクスチャをconsumer所有の表示テクスチャへコピーします。このコピーはIC4Extのfan-out用コピーではなく、Varjoへ安定した表示リソースを渡すための表示consumer内部処理です。コピー元のIC4Ext共有テクスチャ自体は遷移させず、FramePool leaseをGPU完了まで保持します。

## ライブキャリブレーションの動的出力

IC4Ext v2では、ライブキャリブレーション開始時にカメラへ第2のコピー出力を追加しません。代わりに中央`FrameSyncThread`へ校正用の`ReadOnlyFrameSetQueue`を一時登録します。

```text
central FrameSyncThread
  +-- Varjo ReadOnly output
  +-- ImGui ReadOnly output
  +-- calibration ReadOnly output   <- calibration中だけ登録
```

校正終了時には校正用outputの供給を停止してchannelを閉じます。左右カメラのcapture workerとVarjo表示経路はそのまま動作します。

## HLSL定数の非同期共有

左右のHLSL user constantは同じrevisionへまとめ、`XRSpaceAsyncRenderState`としてpublishします。

```cpp
VarjoXR::XRSpaceAsyncRenderState state;
state.revision = nextRevision;
state.processingConstants.push_back(leftUpdate);
state.processingConstants.push_back(rightUpdate);
space.publishAsyncRenderState(std::move(state));
```

## 必要環境

- Windows 10 / 11 x64
- Visual Studio 2022
- CMake 3.25以上
- IC Imaging Control 4 SDK
- Varjo Native SDK / Varjo Runtime / Varjo HMD
- vcpkgのOpenCV `x64-windows`

## ビルド（CMD）

IC4Ext v2へ依存バージョンが変わっているため、以前のビルドディレクトリを削除してください。

```bat
set "IC4_SDK_ROOT=%LOCALAPPDATA%\Programs\The Imaging Source Europe GmbH\IC Imaging Control 4"
set "VARJO_SDK_ROOT=C:\personal\iwatake\Varjo_Experimental_SDK_for_Custom_Engines_4.11.0 (1)\varjo-sdk-experimental"
set "PATH=%IC4_SDK_ROOT%\bin\x64;%VARJO_SDK_ROOT%\bin;%PATH%"

rmdir /s /q out\build\default 2>nul

cmake -S . -B out\build\default -G "Visual Studio 17 2022" -A x64 ^
  "-DIC4_SDK_ROOT:PATH=%IC4_SDK_ROOT%" ^
  "-DVARJOXR_VARJO_SDK_ROOT:PATH=%VARJO_SDK_ROOT%" ^
  -DVARJOXR_FETCH_DEPENDENCIES:BOOL=ON ^
  -DVARJOXR_FETCH_DXC_RUNTIME:BOOL=ON

cmake --build out\build\default --config Release --parallel
```

## 実行例

左右カメラのシリアルIDは必須です。

```bat
out\build\default\Release\DualIC4VarjoApp.exe ^
  --dir "logs" ^
  --project experiment01 ^
  --left-serial "LEFT_CAMERA_SERIAL" ^
  --right-serial "RIGHT_CAMERA_SERIAL" ^
  --left-json "C:\Users\MiyafujiLab2\Downloads\gamma1.json" ^
  --right-json "C:\Users\MiyafujiLab2\Downloads\gamma1.json" ^
  --left-json-device-index 0 ^
  --right-json-device-index 0 ^
  --left-offset-x 236 ^
  --left-offset-y 0 ^
  --right-offset-x 236 ^
  --right-offset-y 0 ^
  --fps 160 ^
  --camera-start-delay-ms 2000 ^
  --sync-timestamp host ^
  --sync-tolerance-ms 5.0 ^
  --d3d12-debug 0 ^
  --calib "C:\Users\MiyafujiLab2\Downloads\stereo_calibration.json" ^
  --metadata-csv rendered_frames.csv
```

`--left-json-device-index` / `--right-json-device-index`はIC4 state JSON内部のエントリ選択用であり、物理カメラの選択には使用されません。物理カメラは常に`--left-serial` / `--right-serial`で選択します。

次の旧オプションはエラーになります。

```text
--left-device-index
--right-device-index
--left-unique-name
--right-unique-name
```

保存せずライブキャリブレーションする場合は、`--calib`を次へ変更します。

```bat
  --calib - ^
```

## 出力

```text
<resolved project directory>/
  rendered_frames.csv
```

## Planeのキー操作

| キー | 動作 |
|---|---|
| ← / → | 左右へ0.01 m |
| ↑ / ↓ | 上下へ0.01 m |
| Shift + ↑ / ↓ | 前後へ0.01 m |
| Shift + ← / → | Plane幅を0.01 m変更 |
| Esc / Ctrl+C | 終了 |


## HMDのフィルタ描画

カメラ映像の位置補正とフィルタを、眼ごとに1回の Compute Shader で実行します。
同じ眼の Context と Focus は処理結果を共有します。Plane の Pixel Shader は
各 View で処理済み画像をサンプリングし、表示色と透明度を反映します。

| 左右のカメラ映像の状態 | 4 View での1フレーム当たりの Dispatch 数 |
|---|---:|
| 補正あり（Apply の状態を問わず） | 2 |
| 補正なし、両眼フィルタ | 2 |
| 補正なし、片眼フィルタ | 1 |
| 補正なし、効果なし | 0 |

片眼フィルタでも、補正を有効にした場合は反対眼の位置補正を維持します。
ROI とブラー半径は補正後の画像を基準に計算します。以前は投影時に補間した画素に
フィルタをかけていたため、特に ROI の境界や拡大時に見え方がわずかに変わる可能性があります。
PC プレビュー、録画、VST の処理は上記の回数に含みません。

通常の CMake 構成は上記の VarjoXR コミットを取得します。
`FETCHCONTENT_SOURCE_DIR_VARJOXR` でローカルのソースを指定している場合は、
そのチェックアウトにも `d8ee031` の変更が必要です。

構成済みのビルドディレクトリで次のテストを実行できます。カメラや HMD は不要です。
左右別の設定、補正、Apply、Reveal、波形の定数を検証し、Windows では
`D3DCompile` で Compute Shader をコンパイルします。

```bat
cmake --build out\build\default --config Release --target FilterRenderingTest
out\build\default\Release\FilterRenderingTest.exe
```

## 視線連動のブラー波

通常の起動引数に `--postprocess blur-wave` を追加し、ImGui の
`Apply command-line postprocess` をオンにすると、HMD 上のカメラ映像に
DynSWave のブラー帯を表示します。既定は両眼です。描画側の `eyeModes` では
`StereoPostProcessMode::BlurWave` を片眼だけにも指定できます。

ROI 内は元の校正後映像を表示し、ROI 外には σ=3 px のガウシアンブラーをかけます。
フィルタの有効中は最大 3 本のブラー帯が ROI に向かって移動し続けます。
帯の中心の σ は有効化時の 5 px から 5 秒で 13 px に達し、次の 5 秒で 5 px に戻ります。
この 10 秒周期の余弦変化は両眼で同期します。
帯の中心幅は片眼の画像幅の 5%、両端の滑らかな遷移を含む全幅は 10% です。
角度の換算は Viewer と同じく仮想画像幅 1 m・視距離 1 m を用います。

初期 ROI は画像短辺の 10% を半径とする円で、既存の ROI スライダーで楕円にも設定できます。
視線が ROI 内にある場合や有効な視線がない場合（100 ms を超えたサンプルを含む）、帯は 5°/s で移動します。
視線が ROI 境界から外側へ離れるほど速度が上がり、最大 30°/s になります。

## 片眼の ROI 外ブラー

起動引数 `--postprocess blur-left` は左眼、`--postprocess blur-right` は右眼の ROI 外に
ブラーを適用します。対象眼の ROI 内部と境界、反対眼の映像は元の表示を保ちます。
ブラーには既存の Plane ブラーと同じ 9 点カーネルを使用し、境界のぼかしは ROI の外側だけにかけます。
視線位置による強度変化や移動リングはありません。

`launch_experiment_ui.py` では起動前に同名の condition を選び、train1～3 で使用します。
対象眼は起動時に固定され、ImGui の `Apply command-line postprocess` はオフで始まります。
チェックを入れると選択した眼の ROI 外にブラーがかかり、外すと両眼が通常表示に戻ります。
ImGui の ROI・ブラーのパラメータ調整は利用できます。
