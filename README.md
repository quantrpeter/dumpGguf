# GGUF 檔案資訊傾印工具（C 語言）

這個專案提供一個簡單、可讀性高的 C 程式，用來解析 GGUF 檔案的「結構資訊」，包含：

- 檔頭（magic、version、KV 數量、tensor 數量）
- Metadata Key/Value 區段
- Tensor 描述表（名稱、維度、型別、offset）

程式目的偏向除錯與結構觀察，不是完整推論載入器。

![GGUF 解析器內部結構圖](architecture.svg)

## 專案檔案

- main.c：解析器主程式
- Makefile：編譯與執行指令
- R1-Distill-1.5B.gguf：範例 GGUF 模型檔

## 快速開始

### 1. 編譯

Download the model

```
hf download deepseek-ai/DeepSeek-R1-Distill-Qwen-1.5B --local-dir ./R1-Distill-1.5B
```

```bash
make
```

### 2. 執行

```bash
./dump_gguf R1-Distill-1.5B.gguf
```

若未提供路徑，程式預設會讀取目前目錄下的 `R1-Distill-1.5B.gguf`。

## 輸出內容說明

程式輸出分成三大段：

1. 檔頭資訊
2. Key/Value Metadata
3. Tensor Info

### 檔頭範例

- GGUF file：目標檔名
- File size：檔案大小（bytes）
- Version：GGUF 版本
- KV pairs：metadata 筆數
- Tensors：tensor 條目數

### Metadata 範例

每一筆會顯示：

- 索引
- key 名稱
- value 型別
- value 內容（陣列只預覽前 8 個元素）

例如：

- general.architecture (STRING) = "qwen2"
- tokenizer.ggml.token_type (ARRAY) = [INT32 x 151936] {1, 1, 1, ...}

### Tensor Info 範例

每個 tensor 會顯示：

- 名稱
- ggml 型別（例如 F16、Q4_K）
- 維度（例如 [1536 x 151936]）
- offset（相對於 tensor data 區段）

## 內部結構詳細解析

程式在 main.c 內可以分成 6 個層次。

### 1. 型別定義層

核心內容：

- `gguf_type` enum：對應 GGUF metadata value 的型別 ID
- `gguf_type_name`：把 enum 轉成可讀字串
- `ggml_type_name`：把 tensor 的量化/資料型別 ID 轉成名稱

這一層負責「編碼值到語意」的轉換，讓輸出更直觀。

### 2. 位元組讀取層（little-endian）

核心函式：

- `read_exact`
- `read_u8`, `read_u16_le`, `read_u32_le`, `read_u64_le`
- `read_i8`, `read_i16_le`, `read_i32_le`, `read_i64_le`
- `read_f32_le`, `read_f64_le`

設計重點：

- 明確手動組 little-endian 整數，避免平台端序差異
- float/double 先讀 bits 再 `memcpy` 到目標型別
- 所有讀取函式回傳 bool，讓上層統一做錯誤處理

### 3. 跳過資料層（skip）

核心函式：

- `skip_bytes`
- `skip_value_by_type`
- `skip_array`

用途：

- 當陣列過大或只需預覽時，快速跳過後續元素
- 支援 fallback 路徑：若 `fseek` 不可用，改用固定 buffer 串流讀取略過

這層是解析大檔案時維持效能與穩定性的關鍵。

### 4. GGUF 字串與 value 解碼層

核心函式：

- `read_gguf_string`
- `print_scalar_value`
- `print_array_value`

細節：

- GGUF 字串採用 `u64 length + bytes` 格式
- 字串會配置 `len + 1` 並補 `\0`
- 陣列型別會先讀 element type 與元素數量，再做「前 8 筆預覽 + 後續略過」

### 5. 主流程控制層（main）

執行順序：

1. 開啟檔案並取得大小
2. 讀 header 並驗證 magic = GGUF
3. 解析 KV metadata 區段
4. 解析 tensor 描述表
5. 印出目前檔案指標位置（parsed bytes）
6. 關閉檔案並回傳

### 6. 錯誤處理與資源管理層

策略：

- 每一步讀取都立即檢查，失敗即中止並輸出錯誤訊息
- 動態配置字串在每次使用後立刻 `free`
- 發生錯誤時確保 `fclose` 與已配置記憶體釋放

這使程式在面對毀損檔案或規格不符資料時，不會默默輸出錯誤結果。

## GGUF 解析邊界與限制

目前是「簡潔版觀察工具」，有幾個刻意保留的限制：

- 不做 nested array 深層輸出（偵測到會視為不支援）
- 不直接解析 tensor 原始數據區內容，只讀描述表
- tensor 維度上限暫設為 8 維（對主流 LLM 模型足夠）
- 大型字串（例如 chat template）會完整輸出，終端可能很長

## 後續可擴充方向

- 增加 CLI 參數：
  - `--kv-only`
  - `--tensor-only`
  - `--max-array-preview N`
  - `--json`
- 支援更多 GGML type 新增值
- 對超長字串加上截斷顯示選項
- 產生 machine-readable 報告（JSON/CSV）

## 建置需求

- C 編譯器（clang 或 gcc）
- 支援 C11
- macOS / Linux 皆可使用

Makefile 預設旗標：

- `-std=c11`
- `-O2`
- `-Wall -Wextra -pedantic`
