# 進度報告

> English: [Progress_Report.md](Progress_Report.md)。最新的在最上面。

## 2026-12-26：ComfyLive 可以調整做好的音樂（「曲線」分頁）

**摘要：** 打開一首做好的音樂，就能看到旋律和各種樂器，並調整音量、速度和音符。可以邊改邊聽，完成後匯出。
使用方法：[ComfyLive/README.md](../ComfyLive/README.md) 的「Curves」一節。計畫和進度：[Music_Curve_Editor_Plan.zh-TW.md](Music_Curve_Editor_Plan.zh-TW.md)。

| 部分 | 狀態 | 功能 |
|---|---|---|
| 整首的曲線 | 已完成 | 用曲線畫出音量和速度；現成的形狀（漸強、漸弱、突然停住、放慢）；可拖曳的大紅色標記；和原曲比較；匯出成遊戲用 OGG、OGG、MP3 或 WAV |
| 重新生成 | 已完成 | 用另一個種子重做歌曲，並保留曲線 |
| 每種樂器各有一列 | 已完成 | 各自的音量曲線、靜音、單獨聽、半速或倍速、選擇音色 |
| 拖曳音符 | 已完成 | 按樂器列的 ♪：改變旋律、新增或刪除音符、把音符移到另一種樂器 |
| 加快速度 | 已完成 | 見下表 |
| 更豐富的聲音（用 Stable Audio 3 處理結果） | 計畫中 | |
| 歌曲模式：把人聲、鼓、貝斯和其他聲音分開 | 計畫中 | 需要一個授權清楚的分離工具 |

**加快速度**（`battle_village.ogg`，和 4K 螢幕一樣大的隱藏視窗，Release 版）

| 動作 | 之前 | 現在 |
|---|---|---|
| 聽到修改後的音符 | 2.1 秒 | 0.4 秒（第一次 1.3 秒） |
| 拖曳樂器的曲線，每一步 | 26 毫秒 | 6 毫秒 |
| 標記在音符上移動 | 11 毫秒 | 0.2 毫秒 |

**限制**

- AI 錄音無法拆開。樂器列是依照電腦聽到的音符重新演奏的，所以聽起來和原錄音不同，也有一些音符是錯的或漏掉的（密集的頭目音樂最明顯）。
- 沒有合唱、太鼓和中鼓的錄音音色。
- 樂器功能需要兩樣不在這個儲存庫裡的東西：ComfyUI 資料夾裡的 Python 環境 `.venv-music`，以及免費的 VSCO 2 Community Edition 音色（CC0）。
  沒有它們時，整首的曲線仍然可以使用。

**已在 Windows 上檢查：** `--curve-test`、`--curve-parts-test`（兩首）、`--curve-speed` 和 `--song-test` 都通過，Visual Studio 的 Debug 版也正常。
加快速度之後，還沒有人在真正的視窗裡親手試過。

**其他變更**

- **模型清單**（`_pipeline/tools/DownloadModels/models.json`）：移除 Hunyuan3D-2；TRELLIS.2 做的 3D 模型更好。
- **建置腳本：** Visual Studio 更新後舊的編譯器不見時，`build.cmd` 和 `make_vs_solution.bat` 會自動從頭再試一次。
- **`ComfyLive/third_party` 的新程式庫：** miniaudio（公有領域或 MIT-0）、signalsmith-stretch 和 signalsmith-linear，都附有授權。

**下一步：** 親手試試音符，再決定先做更豐富的聲音還是歌曲模式。
