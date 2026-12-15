# DualIC4VarjoApp_AdaptiveGazeGuidance

IC4Extで2台のIC4カメラをD3D12テクスチャとして取得し、同期してVarjoXRのPlaneへ左右眼別に表示する実験用アプリケーションです。

このブランチではIC4Ext v2のReadOnly共有フレーム方式へ移行しています。カメラごとに出力先の数だけGPUテクスチャを複製するのではなく、左右カメラは1本の中央ingressへフレームを発行し、1本の中央`FrameSyncThread`が同期済み`ReadOnlyFrameSet`を複数consumerへfan-outします。

カメラの指定は**シリアルIDのみ**です。カメラインデックスやunique nameによるカメラ選択は使用できません。

## Varjo 表示の色調比較

ImGui の **Varjo display correction** で方式を選び、**Enable correction** で元の映像と比較します。起動時はオフです。各方式の値は切り替えても保持され、**Reset values** は全方式の値を下表の試用値に戻します。設定はアプリ終了時に破棄されます。

| 方式 | 試用値 | 効果と無補正の値 |
|---|---|---|
| Exposure | −0.5 EV | RGB に 2 の EV 乗を掛ける。0 EV で無補正 |
| Gamma | 1.2 | RGB に指定した指数を適用。1 より大きいと中間調が暗くなり、1 で無補正 |
| Highlight compression | Threshold 0.8、Strength 0.5 | RGB 最大成分がしきい値を超えた部分を滑らかに圧縮。Strength 0 で無補正 |
| Contrast | 0.9 | 0.5 を中心にコントラストを調整。1 で無補正 |
| White level | 0.9 | 黒付近の傾きを保ち、入力の白を指定値に圧縮。1 で無補正 |
| Combined | 各方式で設定した値 | Exposure → Gamma → Contrast → Highlight compression → White level の順で適用 |

まず condition を none にして、明るいガーゼの繊維、ピンセットの反射、暗い糸の見え方を比較してください。Combined では全項目が効きます。単独比較には各方式を選んでください。

ステレオ補正後のサンプルに、視線誘導フィルタより先に両眼共通で適用します。片眼モードや Apply オフでも有効です。録画、PC プレビューの映像、デバッグガイド、カメラ設定は変更しません。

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

## 接眼レンズへのカメラ取り付け確認

`python launch_experiment_ui.py` で左右のシリアル ID を指定し、`Camera setup` を押します。
コマンドラインでは `--mode camera-setup` を指定します。左右のカメラ設定、切り出し位置、
Line1 の立ち上がりトリガー、同期条件は実験時と同じです。実行時は Varjo セッションを開始しません。
ビルドは全モード共通のため、Varjo SDK などの依存関係は従来どおりです。

1. 左の光路を遮り、L の映像だけが暗くなることを確認します。右も R で同様に確認します。
   文字はシリアル ID の割り当てを示します。物理的な取り付け位置は自動判定しません。
2. 映像の中央に半透明の L・R だけを重ねます。カメラの傾きは、水平に置いた目盛りや
   チェッカーボードを左右の映像で見比べて調整します。回転や位置の補正は加えません。
3. Q、Esc、またはウィンドウを閉じて終了します。設定を調整した後、必要に応じて
   `Run calibration` で位置合わせをやり直してください。

セットアップでは同期出力を 1 本だけ使います。`--calib`、実験フォルダ、録画、CSV 出力は不要です。
初期表示は左右連結映像を最大 1800×1000 に収めます。以降は手動でサイズ変更できます。

## 実験前の位置合わせと記録

`python launch_experiment_ui.py` を起動します。`Calibration JSON` 欄は位置合わせの保存先と記録時の入力に共通です。
初期値はリポジトリ直下の `stereo_calibration.json` です。新規保存先は直接入力、保存済みファイルは
`Browse...` から選択できます。カメラの左右、解像度、切り出し位置を合わせてください。

1. 実験前に `Run calibration` を押します。OpenCV の画面で検出した角と補正後の水平線を確認します。
   UI の設定は内角 9×12、最低 12 組、取得間隔 500 ms、最小移動量 20 px です。
   R で観測をクリア、Q で有効な推定結果を保存して終了、Esc で保存せず終了します。
   保存が成功すると指定した JSON を置き換えます。実験フォルダ、録画、実験ログは作成しません。
2. 終了するとプロファイル一覧が更新されます。`Calibration profile` で使用する補正を選びます。
   初期値は JSON の `default_profile` です。今回の推定に成功したプロファイルだけが保存されます。
3. warmup、GoProCalib、pre-test、train1～3、post-test、practice はすべて記録モードです。
   GoProCalib も従来どおり記録区間です。チェッカーボードの確認画面や検出処理は起動しません。
   指定した JSON と最初のカメラ映像のサイズを照合し、左右映像と視線座標に同じ補正を使います。
   JSON がない場合、プロファイルが無効な場合、サイズが違う場合は記録開始前に終了します。

位置合わせと記録の各モードで使う共有出力は Varjo、ImGui と、選択したモード専用の出力の計 3 本です。
位置合わせでは 3 本目を OpenCV が読み、記録では NVENC が読みます。
ランチャーは `out/build/blur-wave` と `out/build/default` の Release 版のうち更新時刻が新しい方を使います。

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
  --mode record ^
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

モードを省略すると `record` です。使用するプロファイルを変更する場合は
`--calib-profile affine_full` などを指定します。指定はその起動中のみ有効で、JSON は書き換えません。
位置合わせ時は上記の `--mode record` を次の指定に変更します。`--dir` と `--project` は不要です。

```bat
  --mode calibration --calib-board-cols 9 --calib-board-rows 12 ^
```

記録と位置合わせの両モードでは `--calib` にファイルパスを指定します。従来の `--calib -` は使用できません。
位置合わせをキャンセルした場合は終了コード 3 を返します。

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
視線連動のブラー帯を表示します。両眼用の `blur-wave` と片眼用の `blur-wave-left`、
`blur-wave-right` は同じ距離設定を使います。

ROI 内は鮮明に保ち、ROI 外には σ=3 px の基本ブラーをかけます。視線が ROI 外にあるときだけ、
最大 3 本のブラー帯が ROI に向かって移動します。ROI 内・境界・視線無効時（100 ms を超えた
サンプルを含む）は帯を消して位相をリセットし、ROI 外の基本ブラーは残します。
帯の中心幅は片眼の画像幅の 5%、両端の滑らかな遷移を含む全幅は 10% です。

両眼版・片眼版とも、初期 ROI は `blur`、`highlight`、`blur-wave` 共通で、
画像中央を中心に短辺の **10%** を半径とする円です。Radius X と Radius Y は個別に調整できます。
帯の σ は ROI 境界のすぐ外側で約 5 px、ROI 中心から短辺の **20%** 以上離れると
13 px で一定になります。中心からの距離は片眼の
出力画像の短辺の両端の画素中心間で測ります。1536×1536 の映像なら初期値は 307 px です。

ImGui の Postprocess → Max sigma distance で最大強度に達する距離を 1～150% で調整できます。
最も遠い角までが上限です。`Use farthest corner` をオンにするとその角までの距離を使います。
指定距離が ROI 内に収まる方向では、視線が ROI を出た直後から最大強度になります。
速度は距離設定とは独立で、視線が ROI 境界から最遠の角まで離れるにつれ 5～30°/s に変化します。
角度換算は仮想画像幅 1 m・視距離 1 m を用います。

## 片眼の ROI 外ブラー

起動引数 `--postprocess blur-left` は左眼、`--postprocess blur-right` は右眼の ROI 外に
ブラーを適用します。対象眼の ROI 内部と境界、反対眼の映像は元の表示を保ちます。
ブラーには既存の Plane ブラーと同じ 9 点カーネルを使用し、境界のぼかしは ROI の外側だけにかけます。
視線位置による強度変化や移動リングはありません。

`launch_experiment_ui.py` では起動前に同名の condition を選び、train1～3 で使用します。
対象眼は起動時に固定され、ImGui の `Apply command-line postprocess` はオフで始まります。
チェックを入れると選択した眼の ROI 外にブラーがかかり、外すと両眼が通常表示に戻ります。
ImGui の ROI・ブラーのパラメータ調整は利用できます。

## フィルタの操作と記録

実験 UI の condition で種類と対象眼を指定します。トレーニング時は選んだ条件、
それ以外の区間は `none` で起動します。左右の指定は起動後に変更できません。
`none` ではモード名だけを表示します。他の条件では Apply、Show debug view、
ROI の中心 X/Y と半径 X/Y に加えて、次の項目を表示します。

| condition（片眼版は末尾に `-left` または `-right`） | 追加の調整項目 |
|---|---|
| `highlight` | Edge softness、Darken strength |
| `blur` | Edge softness、Blur radius px、Blur strength |
| `blur-wave` | Blur strength、Max sigma distance |

### Show debug view

ImGui の Postprocess で `Show debug view` をオンにすると、ImGui の左右のプレビューと
Varjo の両眼に次のガイドを重ねます。初期値はオフです。`-left` や `-right` でも
ガイドは両眼に表示され、フィルタの適用先は変わりません。Apply がオフの間も調整できます。

- 赤い点は ROI の中心です。
- 緑の線は ROI の境界です。Radius X と Radius Y が異なると楕円になります。
- オレンジの円は `blur-wave` の σ が最大になる距離です。初期値は短辺の 20% です。
  画像内の部分だけが見えるため、`Use farthest corner` ではほぼ全周が画面外になります。

ImGui では左右それぞれの校正行列を使い、補正前の画像上の対応位置にガイドを表示します。
視線が取得できない間も表示され、録画用のカメラ映像には描き込みません。

### フィルタの記録

記録開始時に実験ディレクトリへ `<project>_filter_state.csv` を追加します。
UTF-8 BOM 付きで、全条件で共通の列を使います。同じカメラ画像を再表示した場合も
描画ごとに 1 行です。`<project>_rendered_frames.csv` の `render_row_index` と結合できます。
時刻、同期グループ、左右のカメラフレーム番号も同じ値を記録します。

- `filter_name` は起動時の条件名です。両眼の CLI 名 `darken` は `highlight` として記録します。
  `left_filter` と `right_filter` は眼別の選択です。片眼版の反対眼は `none` です。
- `apply` はそのフレーム用に読み取ったチェック状態です。オフでも設定値を保持します。
  無関係な数値と取得できない値は `NaN`、真偽値は 1 または 0 です。
- `roi_center_x/y` は左上を原点とする UV 座標、`roi_radius_x/y` と `edge_softness` は
  画像短辺に対する比率です。`darken_strength` は 1 から ROI 外の明るさを引いた値です。
- `effective_*` は描画直前のシェーダー定数から取得します。両眼では共通、片眼では対象眼の値です。
  無効なフレームでは `NaN` です。通常の両眼 blur は既存の解除処理が強度を上書きするため、
  `blur_strength` と `effective_blur_strength` が異なる場合があります。
- `left_active` と `right_active` は各眼で Plane に映像があり、透明度がゼロでなく、
  有効な処理に正の強度が設定されたかを示します。ROI が画面全体を覆う場合など、
  実際に変化した画素数は判定しません。`plane_visible` は映像、`debug_dot_visible` は
  Varjo のデバッグ表示全体の状態です。既存ログとの互換性のため列名を維持しています。
  `transition_active` は Apply 切替中、`reveal_active` はキーによる一時解除動作中を示します。
- `base_blur_sigma_px` は波の背景ブラーの固定値です。`wave_*` は波の動作中に使った
  σ、角速度（度/秒）、位相（rad）、リング半径（px）、視線の有効性と UV、ROI の画素座標です。
  無効な視線では `wave_gaze_valid=0` になり、座標は `NaN` になります。
  基本ブラーだけのときは角速度と位相が 0、帯の σ と各リング半径が `NaN` になります。
- `wave_max_sigma_percent` は最大強度に達する距離の設定値（初期値 20、最遠の角を使用中は 0）、
  `effective_wave_max_sigma_distance_px` は描画に用いた距離です。対象外の値は `NaN` です。

CSV の書き込みは専用スレッドが担当し、終了時に残りの行を書き出します。
書き込みエラーやキュー超過はコンソールの `[FILTER]` で報告し、他の記録は継続します。
欠落の確認には行番号を使ってください。

### フィルタログの単体テスト

`tests/FilterStateTest.cpp` は C++17 の単体テストです。アサートを有効にし、
`src/FilterStateLogger.cpp`、`src/StereoCalibrationSupport.cpp`、VarjoXR の
`src/Core/XRPlane.cpp` と一緒にビルドします。インクルード先は本プロジェクトの
`src`、VarjoXR の `include`、GLM、nlohmann/json です。カメラや HMD は不要です。
